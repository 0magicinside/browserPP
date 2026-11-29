// Dedicated Web Worker running real bf_worker.wasm (PSA TEA & Renault Hitag2)

let runtimePromise = null;

async function getWorkerRuntime() {
  if (!runtimePromise) {
    runtimePromise = (async () => {
      try {
        const wasmUrl = new URL("./bf_worker.wasm", self.location.href);
        const resp = await fetch(wasmUrl);
        if (!resp.ok) {
          throw new Error(`Failed to fetch bf_worker.wasm: HTTP ${resp.status}`);
        }
        const buf = await resp.arrayBuffer();
        const mod = await WebAssembly.compile(buf);
        return { kind: "wasm", mod };
      } catch {
        const jsUrl = new URL("./bf_worker_js.mjs", self.location.href);
        const exportsObj = await import(jsUrl.href);
        return { kind: "js", exports: exportsObj };
      }
    })();
  }
  return runtimePromise;
}

self.addEventListener("message", async (ev) => {
  const msg = ev.data;
  if (!msg || msg.type !== "run") return;

  const { jobId, kind, payloadBytes } = msg;
  try {
    const rt = await getWorkerRuntime();
    const ex =
      rt.kind === "wasm" ? (await WebAssembly.instantiate(rt.mod, {})).exports : rt.exports;

    const isPsa = kind === 1;
    const isHitag2 = kind === 2;
    if (!isPsa && !isHitag2) {
      throw new Error(`Unsupported bruteforce kind: ${kind}`);
    }

    const statePtr = isPsa ? ex.bf_get_psa_state_ptr() : ex.bf_get_hitag2_state_ptr();
    const stateSize = isPsa ? ex.bf_get_psa_state_size() : ex.bf_get_hitag2_state_size();

    const memBytes = new Uint8Array(ex.memory.buffer);
    memBytes.fill(0, statePtr, statePtr + stateSize);

    const src = payloadBytes instanceof Uint8Array ? payloadBytes : new Uint8Array(payloadBytes);
    const copyLen = Math.min(src.length, stateSize);
    memBytes.set(src.subarray(0, copyLen), statePtr);

    const dvBefore = new DataView(ex.memory.buffer);
    const initialTotal = dvBefore.getUint32(statePtr + 12, true);
    self.postMessage({ type: "started", jobId, kind, total: initialTotal });

    const t0 = performance.now();
    const status = (isPsa ? ex.bf_run_psa() : ex.bf_run_hitag2()) >>> 0;
    const elapsedMs = Math.round(performance.now() - t0);

    const dvAfter = new DataView(ex.memory.buffer);
    const cur = dvAfter.getUint32(statePtr + 8, true);
    const total = dvAfter.getUint32(statePtr + 12, true);
    const resultBytes = new Uint8Array(ex.memory.buffer, statePtr, stateSize).slice();

    self.postMessage(
      {
        type: "done",
        jobId,
        kind,
        status,
        cur,
        total,
        elapsedMs,
        resultBytes,
      },
      [resultBytes.buffer]
    );
  } catch (err) {
    self.postMessage({
      type: "error",
      jobId,
      kind,
      error: err && err.message ? err.message : String(err),
    });
  }
});
