// ProtoPirates WebAssembly Host Runtime & Hardware Workbench
import {
  formatRawSubText,
  getBridgeFapVariantById,
  selectBridgeFapVariant,
} from "./flipper_serial.js";
import {
  FlipperSerialRadioBackend,
  HackRfWebUsbBackend,
  HardwareRadioManager,
} from "./hardware_radio.js";

const KEY_UP = 0;
const KEY_DOWN = 1;
const KEY_RIGHT = 2;
const KEY_LEFT = 3;
const KEY_OK = 4;
const KEY_BACK = 5;

const TYPE_PRESS = 0;
const TYPE_RELEASE = 1;
const TYPE_SHORT = 2;
const TYPE_LONG = 3;
const TYPE_REPEAT = 4;

const PROTOCOL_DEFS = {
  "Subaru": {
    bits: 64,
    preset: "FuriHalSubGhzPresetOok650Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x41,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x00,
    ],
  },
  "Kia V0": {
    bits: 61,
    preset: "FuriHalSubGhzPresetOok650Async",
    freq: "433920000",
    buildKey: () => [0, 0, 0, 0, 0, 0, 0, 0],
  },
  "Kia V1": {
    bits: 57,
    preset: "FuriHalSubGhzPreset2FSKDev238Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x01,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0xe0,
    ],
  },
  "Kia V2": {
    bits: 53,
    preset: "FuriHalSubGhzPreset2FSKDev476Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x00,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x04,
    ],
  },
  "Kia V7": {
    bits: 64,
    preset: "FuriHalSubGhzPresetOok650Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x4c,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0xf1,
    ],
  },
  "Fiat V0": {
    bits: 64,
    preset: "FuriHalSubGhzPreset2FSKDev238Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x12,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x01,
    ],
  },
  "Ford V0": {
    bits: 64,
    preset: "FuriHalSubGhzPreset2FSKDev238Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x12,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x01,
    ],
  },
  "Honda Static": {
    bits: 64,
    preset: "FuriHalSubGhzPresetOok650Async",
    freq: "433920000",
    buildKey: (serial, btn) => [
      0xaa,
      0x55,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      0x78,
      0x9a,
      btn & 0xff,
    ],
  },
  "Honda V1": {
    bits: 68,
    preset: "FuriHalSubGhzPreset2FSKDev476Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x12,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x01,
    ],
  },
  "Honda V2": {
    bits: 81,
    preset: "FuriHalSubGhzPreset2FSKDev476Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x12,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x01,
    ],
  },
  "Mazda V0": {
    bits: 64,
    preset: "FuriHalSubGhzPreset2FSKDev476Async",
    freq: "433920000",
    buildKey: (serial, btn, cnt) => [
      0x12,
      (serial >>> 16) & 0xff,
      (serial >>> 8) & 0xff,
      serial & 0xff,
      (cnt >>> 8) & 0xff,
      cnt & 0xff,
      btn & 0x0f,
      0x01,
    ],
  },
};

const utf8Enc = new TextEncoder();
const utf8Dec = new TextDecoder("utf-8", { fatal: false });

// ---------- IndexedDB Persistent /ext Store ----------
const IDB_NAME = "protopirate_vfs_v1";
const IDB_STORE = "ext_files";

function openVfsDb() {
  return new Promise((resolve) => {
    if (!("indexedDB" in window)) {
      resolve(null);
      return;
    }
    let settled = false;
    const finish = (val) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      resolve(val);
    };
    const timer = setTimeout(() => finish(null), 800);
    try {
      const req = indexedDB.open(IDB_NAME, 1);
      req.onupgradeneeded = () => {
        const db = req.result;
        if (!db.objectStoreNames.contains(IDB_STORE)) {
          db.createObjectStore(IDB_STORE, { keyPath: "path" });
        }
      };
      req.onsuccess = () => finish(req.result);
      req.onerror = () => finish(null);
      req.onblocked = () => finish(null);
    } catch {
      finish(null);
    }
  });
}

async function idbLoadAll(db) {
  if (!db) return [];
  return new Promise((resolve) => {
    let settled = false;
    const finish = (val) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      resolve(val);
    };
    const timer = setTimeout(() => finish([]), 800);
    try {
      const tx = db.transaction(IDB_STORE, "readonly");
      const req = tx.objectStore(IDB_STORE).getAll();
      req.onsuccess = () => finish(Array.isArray(req.result) ? req.result : []);
      req.onerror = () => finish([]);
    } catch {
      finish([]);
    }
  });
}

async function idbReplaceAll(db, entries) {
  if (!db) return;
  return new Promise((resolve) => {
    try {
      const tx = db.transaction(IDB_STORE, "readwrite");
      const st = tx.objectStore(IDB_STORE);
      st.clear();
      for (const item of entries) {
        st.put({ path: item.path, bytes: item.bytes });
      }
      tx.oncomplete = () => resolve(true);
      tx.onerror = () => resolve(false);
    } catch {
      resolve(false);
    }
  });
}

// ---------- Main Application Controller ----------
class ProtoPiratesHost {
  constructor() {
    this.ex = null;
    this.db = null;
    this.audioCtx = null;
    this.audioEnabled = true;
    this.speakerOsc = null;
    this.speakerGain = null;
    this.lastToneSeq = 0;

    this.lcdCanvas = document.getElementById("flipper-lcd");
    this.lcdCtx = this.lcdCanvas.getContext("2d");
    this.lcdImg = this.lcdCtx.createImageData(128, 64);

    this.txScope = document.getElementById("tx-scope");
    this.txScopeCtx = this.txScope.getContext("2d");
    this.txTooltip = document.getElementById("tx-tooltip");
    this.lastTxGen = -1;
    this.txData = null; // { levels: Uint8Array, durs: Uint32Array, starts: Float64Array, totalUs: number, freq: number }

    this.vfsFilter = "all";
    this.syncTimer = null;
    this.lastVfsRefreshAt = 0;

    this.bfScratchPayload = 0;
    this.bfScratchKind = 0;
    this.bfActiveJobId = 0;
    this.bfWorker = null;
    this.bfStartMs = 0;
    this.bfKind = 0;

    this.textInputActive = false;
    this.logLines = "";
    this.lastStatusPoll = 0;
    this.lastCarrierFreq = 433920000;
    this.lastRxActive = false;
    this.lastRadioFreq = 433920000;
    this.lastRadioPreset = "AM270";
    this.lastRadioHopping = false;
    this.lastTxPreset = "FuriHalSubGhzPresetOok650Async";
    this.lastKsCount = 0;
    this.lastVagKeysCount = 0;
    this.idbPersistOk = true;

    this.serialPulsePtr = 0;
    this.serialPulseCapInts = 0;
    this.hwRadio = null;
    this.flipperBackend = null;
    this.hackrfBackend = null;
    this.serialTxInFlight = false;
    this.serialBridgeBusy = false;
    this.serialKsBusy = false;
    this.hwRadioState = {
      backendId: "flipper-serial",
      backendLabel: "Flipper Zero (Web Serial / Bridge .fap)",
      supported: FlipperSerialRadioBackend.isSupported(),
      connected: false,
      mode: "idle",
      deviceName: "—",
      detailLabel: "—",
      rxFreq: 433920000,
      pulseCount: 0,
      overrunCount: 0,
      lastRssi: -108.0,
      lastPresetLabel: "",
      capabilities: {},
      deviceInfo: {},
      bridgeActive: false,
      bridgeVersion: 0,
      bridgeVariant: "",
      bridgeKsAbi: "",
      sessionActive: false,
    };
  }

  getActivePresetRegsHex() {
    if (!this.ex || !this.ex.pp_get_preset_regs_hex) return "";
    const cap = 260;
    const ptr = this.ex.pp_malloc(cap);
    const n = this.ex.pp_get_preset_regs_hex(ptr, cap);
    const hex = n > 0 ? this.readCString(ptr, n) : "";
    this.ex.pp_free(ptr);
    return hex;
  }

  getLastTxCustomHex() {
    if (!this.ex || !this.ex.pp_get_tx_custom_preset_hex) return "";
    const cap = 260;
    const ptr = this.ex.pp_malloc(cap);
    const n = this.ex.pp_get_tx_custom_preset_hex(ptr, cap);
    const hex = n > 0 ? this.readCString(ptr, n) : "";
    this.ex.pp_free(ptr);
    return hex;
  }

  mem8() {
    return new Uint8Array(this.ex.memory.buffer);
  }

  dv() {
    return new DataView(this.ex.memory.buffer);
  }

  allocCString(str) {
    const b = utf8Enc.encode(str);
    const p = this.ex.pp_malloc(b.length + 1);
    const m = this.mem8();
    m.set(b, p);
    m[p + b.length] = 0;
    return p;
  }

  readCString(ptr, byteLen) {
    return utf8Dec.decode(this.mem8().subarray(ptr, ptr + byteLen));
  }

  vfsWrite(path, dataBytes) {
    const pp = this.allocCString(path);
    const len = dataBytes.length;
    const dp = this.ex.pp_malloc(Math.max(1, len));
    if (len > 0) this.mem8().set(dataBytes, dp);
    const rc = this.ex.pp_vfs_write_file(pp, dp, len);
    this.ex.pp_free(pp);
    this.ex.pp_free(dp);
    return rc === 1;
  }

  vfsRead(path) {
    const pp = this.allocCString(path);
    const sz = this.ex.pp_vfs_file_size(pp);
    if (sz === 0) {
      this.ex.pp_free(pp);
      return new Uint8Array(0);
    }
    const out = this.ex.pp_malloc(sz);
    const got = this.ex.pp_vfs_read_file(pp, out, sz);
    const copy = this.mem8().slice(out, out + got);
    this.ex.pp_free(pp);
    this.ex.pp_free(out);
    return copy;
  }

  vfsList(prefix = "/") {
    const pp = this.allocCString(prefix);
    const cap = 65536;
    const op = this.ex.pp_malloc(cap);
    const n = this.ex.pp_vfs_list(pp, op, cap);
    const s = n > 0 ? this.readCString(op, n) : "[]";
    this.ex.pp_free(pp);
    this.ex.pp_free(op);
    try {
      return JSON.parse(s);
    } catch {
      return [];
    }
  }

  vfsDelete(path) {
    const pp = this.allocCString(path);
    const rc = this.ex.pp_vfs_delete_file(pp);
    this.ex.pp_free(pp);
    return rc === 1;
  }

  appendConsole(chunk) {
    if (!chunk) return;
    this.logLines += chunk;
    if (this.logLines.length > 40000) {
      this.logLines = this.logLines.slice(-30000);
    }
    const el = document.getElementById("console-output");
    const nearBottom = el.scrollTop + el.clientHeight >= el.scrollHeight - 28;
    el.textContent = this.logLines;
    if (nearBottom) {
      el.scrollTop = el.scrollHeight;
    }
  }

  paintLcdStatus(title, subtitle = "") {
    if (!this.lcdCtx) return;
    const ctx = this.lcdCtx;
    ctx.fillStyle = "#ff8c1a";
    ctx.fillRect(0, 0, 128, 64);
    ctx.fillStyle = "#1a0d02";
    ctx.font = "bold 9px monospace";
    ctx.fillText(String(title || "").slice(0, 20), 4, 16);
    if (subtitle) {
      ctx.font = "8px monospace";
      const msg = String(subtitle);
      for (let lineIdx = 0; lineIdx < 4; lineIdx++) {
        const part = msg.slice(lineIdx * 23, (lineIdx + 1) * 23);
        if (!part) break;
        ctx.fillText(part, 4, 28 + lineIdx * 10);
      }
    }
  }

  async init() {
    this.paintLcdStatus("ProtoPirates WASM", "Loading firmware...");
    this.db = await openVfsDb();
    this.idbPersistOk = Boolean(this.db);

    let loadedExports = null;
    try {
      const wasmUrl = new URL("./protopirate.wasm", import.meta.url);
      const resp = await fetch(wasmUrl);
      if (!resp.ok) {
        throw new Error(`Failed to fetch protopirate.wasm: HTTP ${resp.status}`);
      }
      const buf = await resp.arrayBuffer();
      const { instance } = await WebAssembly.instantiate(buf, {});
      loadedExports = instance.exports;
    } catch (wasmErr) {
      const reason = wasmErr && wasmErr.message ? wasmErr.message : String(wasmErr);
      this.paintLcdStatus("Loading JS Core...", "WASM CSP fallback");
      this.appendConsole(
        `[W][WASM] Native WebAssembly unavailable (${reason}) — loading pure-JS (wasm2js) runtime\n`
      );
      const jsUrl = new URL("./protopirate_js.mjs", import.meta.url);
      loadedExports = await import(jsUrl.href);
    }
    this.ex = loadedExports;

    this.ex.pp_vfs_boot();
    const savedEntries = await idbLoadAll(this.db);
    for (const item of savedEntries) {
      if (item && item.path && item.bytes) {
        const bytes = item.bytes instanceof Uint8Array ? item.bytes : new Uint8Array(item.bytes);
        this.vfsWrite(item.path, bytes);
      }
    }
    this.ex.pp_vfs_clear_dirty();

    const ok = this.ex.pp_init(Math.floor(performance.now()), Date.now());
    if (!ok) {
      throw new Error("pp_init returned 0");
    }

    const customKsPtrBytes = this.vfsRead("/ext/apps_data/proto_pirate/custom_keystore.txt");
    if (customKsPtrBytes.length > 0) {
      const savedKsPath = utf8Dec.decode(customKsPtrBytes).trim();
      if (savedKsPath) {
        const pp = this.allocCString(savedKsPath);
        this.ex.pp_vfs_reload_keystore(pp);
        this.ex.pp_free(pp);
      }
    }

    this.bfScratchKind = this.ex.pp_malloc(4);
    const maxPayload = Math.max(this.ex.pp_bf_psa_state_size(), this.ex.pp_bf_hitag2_state_size());
    this.bfScratchPayload = this.ex.pp_malloc(Math.max(64, maxPayload));

    this.bindUI();
    if (!this.db) {
      this.appendConsole("[W][VFS] IndexedDB unavailable — files are stored in volatile RAM only.\n");
    }
    this.updateVfsStorageWarning();
    this.renderFrame();
    this.refreshVfsList();
    this.pollTelemetry(true);
    this.flushLogs();

    const loop = () => {
      const now = Math.floor(performance.now());
      this.ex.pp_tick(now);
      this.renderFrame();
      this.syncHardwareIndicators();
      this.pumpAudio();
      this.pumpBruteforce();
      this.flushLogs();

      if (this.ex.pp_vfs_is_dirty()) {
        this.ex.pp_vfs_clear_dirty();
        this.scheduleIdbSync();
      }

      if (now - this.lastStatusPoll > 150) {
        this.lastStatusPoll = now;
        this.pollTelemetry(false);
      }
      requestAnimationFrame(loop);
    };
    requestAnimationFrame(loop);
  }

  renderFrame() {
    const ptr = this.ex.pp_get_framebuffer();
    const fb = this.mem8().subarray(ptr, ptr + 128 * 64);
    const px = this.lcdImg.data;
    for (let i = 0; i < 8192; i++) {
      const p = i * 4;
      if (fb[i]) {
        px[p] = 26;
        px[p + 1] = 13;
        px[p + 2] = 2;
        px[p + 3] = 255;
      } else {
        px[p] = 255;
        px[p + 1] = 140;
        px[p + 2] = 26;
        px[p + 3] = 255;
      }
    }
    this.lcdCtx.putImageData(this.lcdImg, 0, 0);
  }

  syncHardwareIndicators() {
    // RGB Status LED
    const led = this.ex.pp_get_led_state() >>> 0;
    const mode = (led >>> 24) & 0xff;
    const r = (led >>> 16) & 0xff;
    const g = (led >>> 8) & 0xff;
    const b = led & 0xff;
    const ledEl = document.getElementById("hw-led");
    const ledLbl = document.getElementById("hw-led-label");
    if (r === 0 && g === 0 && b === 0) {
      ledEl.style.backgroundColor = "#3d3b37";
      ledEl.style.boxShadow = "inset 0 1px 2px rgba(255,255,255,0.35)";
      ledLbl.textContent = "IDLE";
    } else {
      const col = `rgb(${r}, ${g}, ${b})`;
      ledEl.style.backgroundColor = col;
      ledEl.style.boxShadow = `0 0 10px ${col}, inset 0 1px 2px rgba(255,255,255,0.5)`;
      ledLbl.textContent = mode === 1 ? "RX" : mode === 2 ? "TX" : "ACT";
    }

    // Haptic vibration motor
    const shell = document.getElementById("flipper-shell");
    const vibro = this.ex.pp_is_vibro_active() === 1;
    shell.classList.toggle("is-vibro", vibro);

    // Direct TextInput bar
    const tiNow = this.ex.pp_text_input_active() === 1;
    if (tiNow !== this.textInputActive) {
      this.textInputActive = tiNow;
      document.getElementById("text-input-bar").classList.toggle("hidden", !tiNow);
    }
  }

  ensureAudio() {
    if (!this.audioEnabled) return null;
    if (!this.audioCtx) {
      const Ctx = window.AudioContext || window.webkitAudioContext;
      if (!Ctx) return null;
      this.audioCtx = new Ctx();
    }
    if (this.audioCtx.state === "suspended") {
      this.audioCtx.resume().catch(() => {});
    }
    return this.audioCtx;
  }

  playTone(freqHz, durationSec = 0.055, vol = 0.06) {
    const ctx = this.audioCtx;
    if (!ctx || !this.audioEnabled || ctx.state !== "running") return;
    if (!Number.isFinite(freqHz) || freqHz < 40 || freqHz > 16000) return;

    const now = ctx.currentTime;
    const osc = ctx.createOscillator();
    const gain = ctx.createGain();
    osc.type = "triangle";
    osc.frequency.setValueAtTime(freqHz, now);
    gain.gain.setValueAtTime(0.0001, now);
    gain.gain.exponentialRampToValueAtTime(Math.max(0.005, Math.min(0.14, vol)), now + 0.008);
    gain.gain.exponentialRampToValueAtTime(0.0001, now + durationSec);
    osc.connect(gain);
    gain.connect(ctx.destination);
    osc.start(now);
    osc.stop(now + durationSec + 0.01);
  }

  pumpAudio() {
    const ptr = this.ex.pp_get_audio_ptr();
    const d = this.dv();
    const spkActive = this.mem8()[ptr] !== 0;
    const spkFreq = d.getFloat32(ptr + 4, true);
    const spkVol = d.getFloat32(ptr + 8, true);
    const toneFreq = d.getFloat32(ptr + 12, true);
    const toneSeq = d.getUint32(ptr + 16, true);

    if (toneSeq !== this.lastToneSeq) {
      this.lastToneSeq = toneSeq;
      if (toneFreq > 20) {
        this.playTone(toneFreq, 0.06, 0.06);
      }
    }

    if (spkActive && this.audioEnabled && this.audioCtx && this.audioCtx.state === "running") {
      if (!this.speakerOsc) {
        this.speakerOsc = this.audioCtx.createOscillator();
        this.speakerGain = this.audioCtx.createGain();
        this.speakerOsc.type = "square";
        this.speakerGain.gain.value = Math.max(0.01, Math.min(0.08, spkVol * 0.08));
        this.speakerOsc.connect(this.speakerGain);
        this.speakerGain.connect(this.audioCtx.destination);
        this.speakerOsc.start();
      }
      if (spkFreq > 20 && spkFreq < 16000) {
        this.speakerOsc.frequency.setTargetAtTime(spkFreq, this.audioCtx.currentTime, 0.01);
      }
    } else if (this.speakerOsc) {
      try {
        this.speakerOsc.stop();
        this.speakerOsc.disconnect();
        this.speakerGain.disconnect();
      } catch {
        // ignore stop errors
      }
      this.speakerOsc = null;
      this.speakerGain = null;
    }
  }

  flushLogs() {
    const cap = 8192;
    const lp = this.ex.pp_malloc(cap);
    const n = this.ex.pp_logs_read(lp, cap);
    if (n > 0) {
      this.appendConsole(this.readCString(lp, n));
    }
    this.ex.pp_free(lp);
  }

  updateVfsStorageWarning() {
    const el = document.getElementById("vfs-storage-warn");
    if (!el) return;
    if (!this.db || !this.idbPersistOk) {
      el.textContent =
        "IndexedDB persistence unavailable (e.g. private browsing or storage blocked): /ext files stay in volatile RAM and will be lost on reload.";
      el.classList.remove("hidden");
    } else {
      el.textContent = "";
      el.classList.add("hidden");
    }
  }

  scheduleIdbSync() {
    clearTimeout(this.syncTimer);
    this.syncTimer = setTimeout(async () => {
      if (!this.db) {
        this.idbPersistOk = false;
        this.updateVfsStorageWarning();
        return;
      }
      const items = this.vfsList("/ext").filter((it) => !it.dir && !it.ro);
      const snapshot = items.map((it) => ({
        path: it.path,
        bytes: this.vfsRead(it.path),
      }));
      const ok = await idbReplaceAll(this.db, snapshot);
      if (!ok) {
        this.idbPersistOk = false;
        this.appendConsole("[W][VFS] IndexedDB write failed — storage may not persist.\n");
      } else {
        this.idbPersistOk = true;
      }
      this.updateVfsStorageWarning();
      this.refreshVfsList();
    }, 220);
  }

  pollTelemetry(forceRefresh) {
    const cap = 2048;
    const jp = this.ex.pp_malloc(cap);
    const n = this.ex.pp_get_radio_status_json(jp, cap);
    const raw = n > 0 ? this.readCString(jp, n) : "{}";
    this.ex.pp_free(jp);

    let st;
    try {
      st = JSON.parse(raw);
    } catch {
      return;
    }
    if (!st.ready) return;
    const prevRxActive = this.lastRxActive;
    const prevFreq = this.lastRadioFreq;
    const prevHopping = this.lastRadioHopping;
    const prevPreset = this.lastRadioPreset;
    this.lastRxActive = Boolean(st.rx_active);
    if (st.frequency) this.lastRadioFreq = Number(st.frequency);
    this.lastRadioPreset = st.preset || "AM270";
    this.lastRadioHopping = Boolean(st.hopping);
    if (st.tx_preset) this.lastTxPreset = String(st.tx_preset);
    this.lastKsCount = Number(st.keystore_keys || 0);
    this.lastVagKeysCount = Number(st.vag_keys || 0);

    const radioEl = document.getElementById("stat-radio");
    if (st.rx_active) {
      radioEl.textContent = st.hopping ? `Hopping (${st.history_count})` : `RX Active (${st.history_count})`;
      radioEl.classList.add("is-active");
    } else {
      radioEl.textContent = st.history_count > 0 ? `Idle (${st.history_count} cap)` : "Idle";
      radioEl.classList.remove("is-active");
    }

    document.getElementById("stat-freq").textContent = `${(st.frequency / 1e6).toFixed(3)} MHz`;
    document.getElementById("stat-preset").textContent = st.preset || "—";
    document.getElementById("stat-rssi").textContent = `${Number(st.rssi).toFixed(1)} dBm`;

    const emuEl = document.getElementById("stat-emulate");
    emuEl.textContent = st.emulate_unlocked ? "Unlocked" : "Locked";
    emuEl.classList.toggle("is-unlocked", Boolean(st.emulate_unlocked));

    const ksSrc = st.keystore_source || "none";
    const vagPart = this.lastVagKeysCount > 0 ? ` + ${this.lastVagKeysCount} vag` : "";
    const srcTag = ksSrc === "flipper-ram" ? " (RAM)" : ksSrc === "vfs-plain" ? " (Plain)" : "";
    const ksEl = document.getElementById("stat-keystore");
    ksEl.textContent =
      this.lastKsCount > 0 || this.lastVagKeysCount > 0
        ? `${this.lastKsCount} std${vagPart}${srcTag}`
        : st.keystore_hw_encrypted
          ? "0 keys (HW Enclave)"
          : "0 keys";

    // Keystore tab metrics
    document.getElementById("ks-loaded-count").textContent = String(this.lastKsCount);
    const vagCountEl = document.getElementById("ks-vag-count");
    if (vagCountEl) vagCountEl.textContent = String(this.lastVagKeysCount);
    const srcEl = document.getElementById("ks-source");
    if (srcEl) srcEl.textContent = ksSrc;
    document.getElementById("ks-hw-flag").textContent = String(Boolean(st.keystore_hw_encrypted));
    document.getElementById("ks-last-path").textContent = st.keystore_path || "—";
    const ksBadge = document.getElementById("ks-badge");
    if (this.lastKsCount > 0 || this.lastVagKeysCount > 0) {
      ksBadge.textContent =
        ksSrc === "flipper-ram"
          ? `RAM Unlocked (${this.lastKsCount} std + ${this.lastVagKeysCount} VAG)`
          : `${this.lastKsCount} std + ${this.lastVagKeysCount} VAG active`;
      ksBadge.classList.add("is-live");
    } else if (st.keystore_hw_encrypted) {
      ksBadge.textContent = "Encryption:1 Enclave Locked";
      ksBadge.classList.remove("is-live");
    } else {
      ksBadge.textContent = "Standby (Opens in Receive / SubDecode)";
      ksBadge.classList.remove("is-live");
    }
    const clearRamBtn = document.getElementById("btn-ks-clear-ram");
    if (clearRamBtn) {
      clearRamBtn.disabled = !(ksSrc === "flipper-ram" || this.lastVagKeysCount > 0);
    }

    // TX Waveform Update
    const txChanged =
      !forceRefresh &&
      this.lastTxGen >= 0 &&
      st.tx_generation > 0 &&
      st.tx_generation !== this.lastTxGen;
    if (forceRefresh || st.tx_generation !== this.lastTxGen) {
      this.lastTxGen = st.tx_generation;
      this.captureTxPulses();
    }
    this.syncSerialWithTelemetry(st, prevRxActive, prevFreq, prevHopping, prevPreset, txChanged);
  }

  captureTxPulses() {
    const cnt = this.ex.pp_get_tx_pulses_count();
    const freq = this.ex.pp_get_tx_frequency();
    if (!cnt) {
      this.txData = null;
      document.getElementById("tx-summary").textContent = "No TX captured yet";
      document.getElementById("btn-loopback-tx").disabled = true;
      document.getElementById("btn-serial-tx").disabled = true;
      document.getElementById("btn-export-raw").disabled = true;
      this.drawTxScope();
      return;
    }

    const ptr = this.ex.pp_get_tx_pulses_ptr();
    const m = this.mem8();
    const d = this.dv();
    const levels = new Uint8Array(cnt);
    const durs = new Uint32Array(cnt);
    const starts = new Float64Array(cnt);
    let t = 0;
    for (let i = 0; i < cnt; i++) {
      const off = ptr + i * 8;
      levels[i] = m[off];
      const dur = d.getUint32(off + 4, true);
      durs[i] = dur;
      starts[i] = t;
      t += dur;
    }

    const customPresetHex = this.getLastTxCustomHex();
    this.txData = {
      levels,
      durs,
      starts,
      totalUs: t,
      freq,
      preset: this.lastTxPreset || "FuriHalSubGhzPresetOok650Async",
      customPresetHex,
    };
    const totalMs = (t / 1000).toFixed(2);
    document.getElementById("tx-summary").textContent =
      `Gen #${this.lastTxGen} · ${cnt.toLocaleString()} pulses · ${(freq / 1e6).toFixed(2)} MHz · ${totalMs} ms`;
    document.getElementById("tx-summary").classList.add("is-live");
    document.getElementById("btn-loopback-tx").disabled = false;
    document.getElementById("btn-serial-tx").disabled = !(
      this.hwRadioState?.connected &&
      this.hwRadio?.hasCapability("tx") &&
      !this.serialTxInFlight
    );
    document.getElementById("btn-export-raw").disabled = false;
    this.drawTxScope();
  }

  drawTxScope() {
    const canvas = this.txScope;
    const rect = canvas.getBoundingClientRect();
    const dpr = Math.max(1, window.devicePixelRatio || 1);
    const cssW = Math.max(320, Math.floor(rect.width || 620));
    const cssH = 150;
    if (canvas.width !== cssW * dpr || canvas.height !== cssH * dpr) {
      canvas.width = cssW * dpr;
      canvas.height = cssH * dpr;
    }
    const ctx = this.txScopeCtx;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    ctx.fillStyle = "#0e1014";
    ctx.fillRect(0, 0, cssW, cssH);

    const plotX = 40;
    const plotW = Math.max(100, cssW - plotX - 10);
    const yHigh = 28;
    const yLow = cssH - 34;

    // Subtle baseline ruler
    ctx.strokeStyle = "rgba(255, 255, 255, 0.08)";
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(plotX, yLow);
    ctx.lineTo(plotX + plotW, yLow);
    ctx.moveTo(plotX, yHigh);
    ctx.lineTo(plotX + plotW, yHigh);
    ctx.stroke();

    ctx.fillStyle = "#6c7584";
    ctx.font = '10px "JetBrains Mono", monospace';
    ctx.fillText("HIGH", 8, yHigh + 4);
    ctx.fillText("LOW", 8, yLow + 4);

    if (!this.txData || this.txData.totalUs <= 0) {
      ctx.font = '12px "JetBrains Mono", monospace';
      ctx.fillText("Emulate a saved or decoded key to capture real RF pulse timings here.", plotX + 8, 82);
      return;
    }

    const zoom = Number(document.getElementById("tx-zoom").value) || 1;
    const panPct = (Number(document.getElementById("tx-pan").value) || 0) / 100;
    const { levels, durs, starts, totalUs } = this.txData;

    const winUs = Math.max(2000, totalUs / zoom);
    const maxStart = Math.max(0, totalUs - winUs);
    const startUs = panPct * maxStart;
    const endUs = startUs + winUs;

    ctx.strokeStyle = "#ff8200";
    ctx.lineWidth = 1.6;
    ctx.beginPath();

    let started = false;
    let prevY = yLow;
    for (let i = 0; i < durs.length; i++) {
      const s = starts[i];
      const e = s + durs[i];
      if (e < startUs) continue;
      if (s > endUs) break;

      const x0 = plotX + Math.max(0, ((s - startUs) / winUs) * plotW);
      const x1 = plotX + Math.min(plotW, ((e - startUs) / winUs) * plotW);
      const y = levels[i] ? yHigh : yLow;

      if (!started) {
        ctx.moveTo(x0, y);
        started = true;
      } else {
        if (y !== prevY) ctx.lineTo(x0, y);
      }
      ctx.lineTo(x1, y);
      prevY = y;
    }
    ctx.stroke();

    ctx.fillStyle = "#8a94a6";
    ctx.font = '10.5px "JetBrains Mono", monospace';
    ctx.fillText(`Window: ${(startUs / 1000).toFixed(2)} – ${(endUs / 1000).toFixed(2)} ms (${zoom}x)`, plotX, cssH - 8);
  }

  pumpBruteforce() {
    const kindArrPtr = this.bfScratchKind;
    const payloadPtr = this.bfScratchPayload;
    const maxLen = Math.max(this.ex.pp_bf_psa_state_size(), this.ex.pp_bf_hitag2_state_size());
    const poll = this.ex.pp_bf_poll_job(kindArrPtr, payloadPtr, maxLen);

    if (poll === -1) {
      if (this.bfWorker) {
        this.stopActiveBfWorker("Cancelled", "Worker terminated after cancellation.", false);
      }
      return;
    }

    if (poll > 0 && poll !== this.bfActiveJobId) {
      const kind = this.dv().getUint32(kindArrPtr, true);
      const sz = kind === 1 ? this.ex.pp_bf_psa_state_size() : this.ex.pp_bf_hitag2_state_size();
      const payloadBytes = this.mem8().slice(payloadPtr, payloadPtr + sz);
      this.startBruteforceWorker(poll, kind, payloadBytes);
    }

    if (this.bfWorker) {
      const elapsedSec = ((performance.now() - this.bfStartMs) / 1000).toFixed(1);
      const label = this.bfKind === 1 ? "PSA TEA (33.5M space)" : "Renault Hitag2 (262k space)";
      document.getElementById("bf-details").textContent = `Running Job #${this.bfActiveJobId}: ${label} — ${elapsedSec}s elapsed...`;
    }
  }

  stopActiveBfWorker(badgeText = "Cancelled", detailsText = "Worker terminated.", cancelInC = true) {
    if (!this.bfWorker) return;
    const cancelledId = this.bfActiveJobId;
    this.bfWorker.terminate();
    this.bfWorker = null;
    this.bfActiveJobId = 0;
    if (cancelInC && this.ex && this.ex.pp_bf_cancel) {
      this.ex.pp_bf_cancel(cancelledId);
    }
    const badge = document.getElementById("bf-badge");
    if (badge) {
      badge.textContent = badgeText;
      badge.classList.remove("is-live");
    }
    const details = document.getElementById("bf-details");
    if (details) details.textContent = detailsText;
    const btn = document.getElementById("btn-bf-cancel");
    if (btn) btn.disabled = true;
  }

  startBruteforceWorker(jobId, kind, payloadBytes) {
    if (this.bfWorker) {
      this.bfWorker.terminate();
    }
    this.bfActiveJobId = jobId;
    this.bfKind = kind;
    this.bfStartMs = performance.now();

    const worker = new Worker(new URL("./bf_worker.js", import.meta.url), { type: "module" });
    this.bfWorker = worker;

    document.getElementById("bf-badge").textContent = "Running in Worker";
    document.getElementById("bf-badge").classList.add("is-live");
    document.getElementById("btn-bf-cancel").disabled = false;

    const failWorker = (errMsg) => {
      if (this.bfWorker !== worker) return;
      const failedJobId = this.bfActiveJobId;
      worker.terminate();
      this.bfWorker = null;
      this.bfActiveJobId = 0;
      if (this.ex && this.ex.pp_bf_cancel && failedJobId) {
        this.ex.pp_bf_cancel(failedJobId);
      }
      document.getElementById("bf-badge").textContent = "Error";
      document.getElementById("bf-badge").classList.remove("is-live");
      document.getElementById("bf-details").textContent = `Worker error: ${errMsg}`;
      document.getElementById("btn-bf-cancel").disabled = true;
    };

    worker.addEventListener("error", (ev) => {
      failWorker(ev?.message || "Uncaught worker error");
    });

    worker.addEventListener("messageerror", () => {
      failWorker("Worker message deserialization failed");
    });

    worker.addEventListener("message", (ev) => {
      const m = ev.data;
      if (!m || m.jobId !== this.bfActiveJobId) return;
      if (m.type === "done") {
        const resBytes = m.resultBytes instanceof Uint8Array ? m.resultBytes : new Uint8Array(m.resultBytes);
        const rp = this.ex.pp_malloc(resBytes.length);
        this.mem8().set(resBytes, rp);
        this.ex.pp_bf_push_result(m.jobId, m.cur, m.total, m.status, rp, resBytes.length);
        this.ex.pp_free(rp);

        const statusWord = m.status === 2 ? "FOUND" : m.status === 3 ? "NOT_FOUND" : `STATUS_${m.status}`;
        document.getElementById("bf-badge").textContent = statusWord;
        document.getElementById("bf-badge").classList.remove("is-live");
        document.getElementById("bf-details").textContent =
          `Job #${m.jobId} finished (${statusWord}) in ${m.elapsedMs} ms (${m.cur.toLocaleString()} / ${m.total.toLocaleString()} tested).`;
        document.getElementById("btn-bf-cancel").disabled = true;

        worker.terminate();
        this.bfWorker = null;
        this.bfActiveJobId = 0;
      } else if (m.type === "error") {
        failWorker(m.error || "Unknown error");
      }
    });

    worker.postMessage({ type: "run", jobId, kind, payloadBytes }, [payloadBytes.buffer]);
  }

  refreshVfsList() {
    const all = this.vfsList("/").filter((it) => !it.dir);
    document.getElementById("vfs-count-badge").textContent = `${all.length} files`;

    const filtered = all.filter((it) => {
      if (this.vfsFilter === "all") return true;
      return it.path.startsWith(this.vfsFilter);
    });

    const listEl = document.getElementById("vfs-list");
    listEl.innerHTML = "";
    if (filtered.length === 0) {
      const empty = document.createElement("div");
      empty.className = "vfs-info";
      empty.textContent = "No files in this directory filter yet.";
      listEl.appendChild(empty);
      return;
    }

    for (const item of filtered) {
      const row = document.createElement("div");
      row.className = "vfs-row";

      const meta = document.createElement("div");
      meta.className = "vfs-meta";
      const pathEl = document.createElement("div");
      pathEl.className = "vfs-path mono";
      pathEl.textContent = item.path;
      const infoEl = document.createElement("div");
      infoEl.className = "vfs-info mono";
      infoEl.textContent = `${item.size} B${item.ro ? " · embedded RO" : " · persistent"}`;
      meta.append(pathEl, infoEl);

      const actions = document.createElement("div");
      actions.className = "vfs-actions";

      if (item.path.endsWith(".sub") || item.path.endsWith(".psf")) {
        const inj = document.createElement("button");
        inj.type = "button";
        inj.className = "btn btn-subtle btn-xs";
        inj.textContent = "Inject RX";
        inj.addEventListener("click", () => {
          const pp = this.allocCString(item.path);
          const pulses = this.ex.pp_inject_sub_file(pp);
          this.ex.pp_free(pp);
          this.appendConsole(`[I][VRF] Injected ${item.path} -> ${pulses} pulses queued\n`);
          this.setFeedback("gen-status", `Injected ${pulses} pulses from ${item.path.split("/").pop()}`, pulses <= 0);
        });
        actions.appendChild(inj);
      }

      if (
        !item.ro &&
        !item.path.endsWith("/settings.txt") &&
        (item.path.endsWith(".ks") || item.path.endsWith(".txt") || item.path.includes("keystore"))
      ) {
        const loadKs = document.createElement("button");
        loadKs.type = "button";
        loadKs.className = "btn btn-subtle btn-xs";
        loadKs.textContent = "Load Keystore";
        loadKs.addEventListener("click", () => {
          const pp = this.allocCString(item.path);
          const ok = this.ex.pp_vfs_reload_keystore(pp) === 1;
          this.ex.pp_free(pp);
          if (ok) {
            this.vfsWrite("/ext/apps_data/proto_pirate/custom_keystore.txt", utf8Enc.encode(item.path));
            this.scheduleIdbSync();
          }
          this.pollTelemetry(false);
          this.setFeedback(
            "ks-upload-status",
            ok
              ? `Loaded keystore ${item.path} (${this.lastKsCount} keys)`
              : `Rejected ${item.path} (must be Encryption: 0)`,
            !ok
          );
        });
        actions.appendChild(loadKs);
      }

      const inspectBtn = document.createElement("button");
      inspectBtn.type = "button";
      inspectBtn.className = "btn btn-subtle btn-xs";
      inspectBtn.textContent = "View";
      inspectBtn.addEventListener("click", () => {
        const bytes = this.vfsRead(item.path);
        const text = utf8Dec.decode(bytes.subarray(0, 16384));
        document.getElementById("vfs-inspect-path").textContent = item.path;
        document.getElementById("vfs-inspect-content").textContent =
          text + (bytes.length > 16384 ? `\n... (${bytes.length - 16384} more bytes)` : "");
        document.getElementById("vfs-inspector").classList.remove("hidden");
      });
      actions.appendChild(inspectBtn);

      const dlBtn = document.createElement("button");
      dlBtn.type = "button";
      dlBtn.className = "btn btn-subtle btn-xs";
      dlBtn.textContent = "Download";
      dlBtn.addEventListener("click", () => {
        const bytes = this.vfsRead(item.path);
        this.downloadBlob(bytes, item.path.split("/").pop() || "file.bin", "application/octet-stream");
      });
      actions.appendChild(dlBtn);

      if (!item.ro) {
        const delBtn = document.createElement("button");
        delBtn.type = "button";
        delBtn.className = "btn btn-subtle btn-xs";
        delBtn.textContent = "Delete";
        delBtn.addEventListener("click", () => {
          this.vfsDelete(item.path);
          this.scheduleIdbSync();
          this.refreshVfsList();
        });
        actions.appendChild(delBtn);
      }

      row.append(meta, actions);
      listEl.appendChild(row);
    }
  }

  downloadBlob(uint8Arr, filename, mime) {
    const blob = new Blob([uint8Arr], { type: mime });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  }

  setFeedback(elId, msg, isErr = false) {
    const el = document.getElementById(elId);
    if (!el) return;
    el.textContent = msg;
    el.classList.toggle("is-error", isErr);
  }

  buildGeneratedSub() {
    const proto = document.getElementById("gen-proto").value;
    const def = PROTOCOL_DEFS[proto] || PROTOCOL_DEFS["Subaru"];
    const freq = document.getElementById("gen-freq").value || def.freq;
    const preset = document.getElementById("gen-preset").value || def.preset;

    const serialHex = document.getElementById("gen-serial").value.replace(/[^0-9a-fA-F]/g, "") || "123456";
    const btnHex = document.getElementById("gen-btn").value.replace(/[^0-9a-fA-F]/g, "") || "01";
    const cntHex = document.getElementById("gen-cnt").value.replace(/[^0-9a-fA-F]/g, "") || "0005";

    const serial = parseInt(serialHex, 16) >>> 0;
    const btn = parseInt(btnHex, 16) & 0xff;
    const cnt = parseInt(cntHex, 16) >>> 0;

    const keyBytes = def.buildKey(serial, btn, cnt);
    const keyFormatted = keyBytes.map((b) => b.toString(16).toUpperCase().padStart(2, "0")).join(" ");

    const content = [
      "Filetype: Flipper SubGhz Key File",
      "Version: 1",
      `Frequency: ${freq}`,
      `Preset: ${preset}`,
      `Protocol: ${proto}`,
      `Bit: ${def.bits}`,
      `Key: ${keyFormatted}`,
      `Serial: ${serial}`,
      `Btn: ${btn}`,
      `Cnt: ${cnt}`,
      "",
    ].join("\n");

    const slug = proto.replace(/[^A-Za-z0-9]+/g, "_");
    const vfsPath = `/ext/subghz/${slug}_${serial.toString(16).toUpperCase()}.sub`;
    return { vfsPath, content, proto };
  }

  getHardwareRadioOptions(radioPresetOverride = null) {
    this.initHardwareRadio();
    const extDevice = document.getElementById("serial-ext-dev").value === "1";
    const sel = document.getElementById("serial-rx-preset").value;
    return this.hwRadio.resolveRxOptions({
      telemetryPreset: radioPresetOverride || this.lastRadioPreset || "AM650",
      selectedPreset: sel,
      extDevice,
      getCustomPresetHex: () => this.getActivePresetRegsHex(),
    });
  }

  getFlipperBackend() {
    this.initHardwareRadio();
    const active = this.hwRadio.getActiveBackend();
    if (active && active.id === "flipper-serial") {
      return active;
    }
    return null;
  }

  initHardwareRadio() {
    if (this.hwRadio) return;
    this.hwRadio = new HardwareRadioManager({
      onPulses: (int32Arr, freqHz) => this.streamSerialPulses(int32Arr, freqHz),
      onRssi: (rssiDbm) => {
        if (this.ex && this.ex.pp_set_hw_rssi) {
          this.ex.pp_set_hw_rssi(rssiDbm, 1);
        }
        const el = document.getElementById("serial-hw-rssi");
        if (el) el.textContent = `${Number(rssiDbm).toFixed(1)} dBm`;
      },
      onLog: (msg, isError, src) => {
        const tag = src?.shortLabel || src?.id || "RADIO";
        this.appendConsole(`[${isError ? "E" : "I"}][${tag}] ${msg}\n`);
        this.setFeedback("serial-status", msg, isError);
      },
      onState: (st) => {
        this.hwRadioState = st;
        const caps = st?.capabilities || this.hwRadio.getCapabilities();
        if (
          this.ex &&
          this.ex.pp_set_hw_rssi &&
          (!st.connected || !caps.rssi || !this.hwRadio.isRxActive())
        ) {
          this.ex.pp_set_hw_rssi(-108.0, 0);
        }
        this.updateSerialUI();
      },
    });
    this.flipperBackend = new FlipperSerialRadioBackend();
    this.hackrfBackend = new HackRfWebUsbBackend();
    this.hwRadio.registerBackend(this.flipperBackend);
    this.hwRadio.registerBackend(this.hackrfBackend);
    this.hwRadioState = this.hwRadio.getState();

    const backendSel = document.getElementById("hw-radio-backend");
    if (backendSel) {
      backendSel.innerHTML = "";
      for (const b of this.hwRadio.listBackends()) {
        const opt = document.createElement("option");
        opt.value = b.id;
        opt.textContent = b.label;
        opt.selected = b.id === this.hwRadio.activeBackendId;
        backendSel.appendChild(opt);
      }
      backendSel.disabled = this.hwRadio.listBackends().length <= 0;
    }

    this.updateSerialUI();
  }

  async applyHackRfGainControls() {
    if (!this.hackrfBackend) return;
    const lnaGain = Number(document.getElementById("hackrf-lna-gain")?.value ?? 24);
    const vgaGain = Number(document.getElementById("hackrf-vga-gain")?.value ?? 30);
    const txVgaGain = Number(document.getElementById("hackrf-txvga-gain")?.value ?? 28);
    const ampEnabled = Boolean(document.getElementById("hackrf-amp-enable")?.checked);
    const antennaPower = Boolean(document.getElementById("hackrf-ant-enable")?.checked);

    const vgaValEl = document.getElementById("hackrf-vga-val");
    if (vgaValEl) vgaValEl.textContent = `${vgaGain} dB`;
    const txValEl = document.getElementById("hackrf-txvga-val");
    if (txValEl) txValEl.textContent = `${txVgaGain} dB`;

    try {
      await this.hackrfBackend.setGainConfig({
        lnaGain,
        vgaGain,
        txVgaGain,
        ampEnabled,
        antennaPower,
      });
    } catch (err) {
      const antennaEl = document.getElementById("hackrf-ant-enable");
      if (antennaEl && this.hackrfBackend?.radio) {
        antennaEl.checked = Boolean(this.hackrfBackend.radio.antennaPower);
      }
      this.setFeedback("serial-status", err?.message || String(err), true);
    }
  }

  getSelectedBridgeTarget() {
    const selEl = document.getElementById("serial-fap-target");
    const chosenId = selEl ? selEl.value : "auto";
    if (chosenId && chosenId !== "auto") {
      const v = getBridgeFapVariantById(chosenId);
      return {
        ...v,
        exactMatch: true,
        supported: true,
        warning: "",
        detectedSummary: `Manual override -> ${v.id}`,
      };
    }
    const flipper = this.getFlipperBackend();
    const info = flipper?.serial?.deviceInfo || this.hwRadioState?.deviceInfo || {};
    if (flipper?.getState().connected && Object.keys(info).length > 0) {
      return selectBridgeFapVariant(info);
    }
    const def = getBridgeFapVariantById("ofw_api88");
    return {
      ...def,
      exactMatch: false,
      supported: true,
      warning: "",
      detectedSummary: "Default OFW API 88 (connect USB to auto-detect firmware)",
    };
  }

  async installAndStartBridge(forceReupload = false) {
    this.initHardwareRadio();
    const flipper = this.getFlipperBackend();
    if (!flipper || !this.hwRadio.hasCapability("bridge") || !flipper.getState().connected || this.serialBridgeBusy) {
      return;
    }
    this.serialBridgeBusy = true;
    this.updateSerialUI();
    try {
      const target = this.getSelectedBridgeTarget();
      if (!target.supported && target.warning) {
        throw new Error(target.warning);
      }
      this.setFeedback(
        "serial-status",
        `Checking / installing ${target.id} (${target.label}) on Flipper...`,
        false
      );
      const fapUrl = new URL(target.file, import.meta.url).href;
      const res = await flipper.installAndLaunchBridge(
        { url: fapUrl, variant: target.id },
        {
          force: forceReupload,
          onProgress: (wr, tot) => {
            const pct = Math.min(100, Math.round((wr * 100) / Math.max(1, tot)));
            this.setFeedback("serial-status", `Uploading ${target.id} pp_bridge.fap: ${pct}%`, false);
          },
        }
      );
      this.setFeedback(
        "serial-status",
        `Bridge v${res.bridgeVersion} [${res.variant || target.id}] running (${res.installed ? "installed & started" : "active"}). FM/2-FSK/Custom/Keystores ready.`,
        false
      );
      if (
        document.getElementById("serial-auto-rx").checked &&
        this.lastRxActive &&
        this.lastRadioFreq > 0
      ) {
        await this.hwRadio.startRx(this.lastRadioFreq, this.getHardwareRadioOptions());
      }
      this.updateSerialWarning();
    } catch (err) {
      this.setFeedback("serial-status", err?.message || String(err), true);
    } finally {
      this.serialBridgeBusy = false;
      this.updateSerialUI();
    }
  }

  async unlockKeystoresViaFlipper() {
    this.initHardwareRadio();
    const flipper = this.getFlipperBackend();
    if (
      !this.hwRadio.hasCapability("keystoreEnclave") ||
      !flipper ||
      !this.hwRadio.isConnected() ||
      this.serialKsBusy
    ) {
      return;
    }
    this.serialKsBusy = true;
    this.updateSerialUI();
    try {
      const target = this.getSelectedBridgeTarget();
      if (!target.supported && target.warning) {
        throw new Error(target.warning);
      }
      const serial = flipper.serial;
      const expectedKsAbi = target.ksAbi || (target.id === "doctor_005_api90" ? "cstr" : "furi");
      const needUpgrade =
        !serial.bridgeActive ||
        (serial.bridgeVersion > 0 && serial.bridgeVersion < 2) ||
        (target.exactMatch && serial.bridgeKsAbi && serial.bridgeKsAbi !== expectedKsAbi);

      if (needUpgrade) {
        this.setFeedback("ks-upload-status", `Starting compatible Bridge .fap (${target.id}) on Flipper...`, false);
        await this.installAndStartBridge(serial.bridgeActive);
        if (!serial.bridgeActive) {
          throw new Error("Bridge .fap did not start");
        }
      }

      const vfsFiles = this.vfsList("/");
      const stdEntry = vfsFiles.find((it) => !it.dir && it.path.endsWith("/keystore/encrypted"));
      const vagEntry = vfsFiles.find((it) => !it.dir && it.path.endsWith("/keystore/vag"));
      const stdAssetsBytes = stdEntry ? this.vfsRead(stdEntry.path) : this.vfsRead("/app/assets/keystore/encrypted");
      const vagAssetsBytes = vagEntry ? this.vfsRead(vagEntry.path) : this.vfsRead("/app/assets/keystore/vag");

      this.setFeedback("ks-upload-status", "Decrypting keystores via Flipper STM32WB55 enclave...", false);
      let unlocked = await flipper.unlockKeystores({
        stdAssetsBytes: stdAssetsBytes.length ? stdAssetsBytes : null,
        vagAssetsBytes: vagAssetsBytes.length ? vagAssetsBytes : null,
      });

      const stdBytes = unlocked.stdPlaintextBytes;
      const vagBytes = unlocked.vagBytes;
      const stdLen = stdBytes ? stdBytes.length : 0;
      const vagLen = vagBytes ? vagBytes.length : 0;
      const stdPtr = stdLen > 0 ? this.ex.pp_malloc(stdLen) : 0;
      const vagPtr = vagLen > 0 ? this.ex.pp_malloc(vagLen) : 0;

      let totalLoaded = 0;
      try {
        if (stdPtr && stdLen > 0) this.mem8().set(stdBytes, stdPtr);
        if (vagPtr && vagLen > 0) this.mem8().set(vagBytes, vagPtr);
        totalLoaded = this.ex.pp_keystore_load_ram(stdPtr, stdLen, vagPtr, vagLen);
      } finally {
        if (stdPtr) this.ex.pp_free(stdPtr);
        if (vagPtr) this.ex.pp_free(vagPtr);
        if (stdBytes) stdBytes.fill(0);
        if (vagBytes) vagBytes.fill(0);
        unlocked = null;
      }

      this.pollTelemetry(false);
      this.setFeedback(
        "ks-upload-status",
        `Loaded ${this.lastKsCount} std + ${this.lastVagKeysCount} VAG keys into volatile Browser RAM (total=${totalLoaded})`,
        totalLoaded <= 0
      );
    } catch (err) {
      this.setFeedback("ks-upload-status", err?.message || String(err), true);
    } finally {
      this.serialKsBusy = false;
      this.updateSerialUI();
    }
  }

  streamSerialPulses(int32Arr, freqHz) {
    if (!this.ex || !int32Arr || !int32Arr.length) return;
    const need = int32Arr.length;
    if (need > this.serialPulseCapInts || !this.serialPulsePtr) {
      if (this.serialPulsePtr) this.ex.pp_free(this.serialPulsePtr);
      const cap = Math.max(need, 2048);
      this.serialPulsePtr = this.ex.pp_malloc(cap * 4);
      this.serialPulseCapInts = cap;
    }
    const ptr = this.serialPulsePtr;
    if (!ptr) return;
    if ((ptr & 3) === 0) {
      new Int32Array(this.ex.memory.buffer, ptr, need).set(int32Arr);
    } else {
      const dv = this.dv();
      for (let i = 0; i < need; i++) dv.setInt32(ptr + i * 4, int32Arr[i], true);
    }
    this.ex.pp_stream_raw_pulses(ptr, need, (freqHz || 433920000) >>> 0);
  }

  updateSerialUI() {
    if (!this.hwRadio) {
      this.initHardwareRadio();
      return;
    }
    const st = this.hwRadioState || this.hwRadio.getState();
    const caps = st.capabilities || this.hwRadio.getCapabilities();
    const activeBackend = this.hwRadio.getActiveBackend();
    const target = caps.bridge ? this.getSelectedBridgeTarget() : null;

    const btn = document.getElementById("btn-serial-connect");
    const bridgeGroup = document.getElementById("flipper-bridge-controls");
    const bridgeBtn = document.getElementById("btn-serial-bridge");
    const dlLink = document.getElementById("link-download-fap");
    const badge = document.getElementById("serial-badge");
    const statusEl = document.getElementById("serial-status");
    const backendSel = document.getElementById("hw-radio-backend");
    if (!btn || !badge) return;

    const opBusy = Boolean(this.serialTxInFlight || this.serialBridgeBusy || this.serialKsBusy);
    if (backendSel) {
      if (backendSel.value !== this.hwRadio.activeBackendId) {
        backendSel.value = this.hwRadio.activeBackendId;
      }
      backendSel.disabled = opBusy || this.hwRadio.listBackends().length <= 0;
    }
    const fapTargetSel = document.getElementById("serial-fap-target");
    if (fapTargetSel) {
      fapTargetSel.disabled = opBusy;
    }
    if (bridgeGroup) {
      bridgeGroup.classList.toggle("hidden", !caps.bridge);
    }
    const antField = document.getElementById("field-hw-antenna");
    if (antField) {
      antField.classList.toggle("hidden", !caps.externalAntenna);
    }
    const extDevEl = document.getElementById("serial-ext-dev");
    if (extDevEl) {
      extDevEl.disabled = !caps.externalAntenna;
    }
    const sdrPanel = document.getElementById("hackrf-sdr-controls");
    if (sdrPanel) {
      sdrPanel.classList.toggle("hidden", !caps.sdrGain);
      if (caps.sdrGain) {
        const lnaSel = document.getElementById("hackrf-lna-gain");
        const vgaSlider = document.getElementById("hackrf-vga-gain");
        const vgaValEl = document.getElementById("hackrf-vga-val");
        const txSlider = document.getElementById("hackrf-txvga-gain");
        const txValEl = document.getElementById("hackrf-txvga-val");
        const ampCb = document.getElementById("hackrf-amp-enable");
        const antCb = document.getElementById("hackrf-ant-enable");
        if (lnaSel) lnaSel.value = String(st.lnaGain ?? 24);
        if (vgaSlider) vgaSlider.value = String(st.vgaGain ?? 30);
        if (vgaValEl) vgaValEl.textContent = `${st.vgaGain ?? 30} dB`;
        if (txSlider) txSlider.value = String(st.txVgaGain ?? 28);
        if (txValEl) txValEl.textContent = `${st.txVgaGain ?? 28} dB`;
        if (ampCb) ampCb.checked = Boolean(st.ampEnabled);
        if (antCb) antCb.checked = Boolean(st.antennaPower);
      }
    }
    const presetSel = document.getElementById("serial-rx-preset");
    if (presetSel) {
      const legacyOpt = presetSel.querySelector('option[value=""]');
      if (legacyOpt) {
        legacyOpt.hidden = !caps.bridge;
        legacyOpt.disabled = !caps.bridge;
        if (!caps.bridge && presetSel.value === "") {
          presetSel.value = "AUTO";
        }
      }
    }

    if (caps.bridge && target && dlLink) {
      dlLink.href = target.file;
      dlLink.download = "pp_bridge.fap";
      dlLink.title = `Download ${target.label} as pp_bridge.fap`;
    }

    if (st.connected) {
      btn.textContent = activeBackend?.disconnectLabel || "Disconnect Radio";
      btn.disabled = false;
      badge.textContent = caps.bridge
        ? st.bridgeActive
          ? `Bridge v${st.bridgeVersion || 2} · ${st.mode}`
          : `CLI Legacy · ${st.mode}`
        : `${activeBackend?.shortLabel || st.backendLabel} · ${st.mode}`;
      badge.classList.add("is-live");
    } else if (st.supported) {
      btn.textContent = activeBackend?.connectLabel || "Connect Radio USB";
      btn.disabled = false;
      badge.textContent = "Disconnected";
      badge.classList.remove("is-live");
    } else {
      btn.textContent =
        st.backendId === "flipper-serial"
          ? "Web Serial Unavailable"
          : st.backendId === "hackrf-webusb"
            ? "WebUSB Unavailable"
            : "USB API Unavailable";
      btn.disabled = true;
      badge.textContent = "Unsupported Browser";
      badge.classList.remove("is-live");
      if (statusEl && !statusEl.textContent) {
        this.setFeedback(
          "serial-status",
          "Requires Chrome/Edge over HTTPS or localhost (unsupported in this browser).",
          false
        );
      }
    }

    if (bridgeBtn) {
      bridgeBtn.disabled = !caps.bridge || !st.connected || this.serialBridgeBusy;
      bridgeBtn.textContent = st.bridgeActive
        ? `Bridge v${st.bridgeVersion || 2} Active`
        : "Install & Start Bridge .fap";
    }
    const ksFlipperBtn = document.getElementById("btn-ks-flipper");
    if (ksFlipperBtn) {
      ksFlipperBtn.classList.toggle("hidden", !caps.keystoreEnclave);
      ksFlipperBtn.disabled = !caps.keystoreEnclave || !st.connected || this.serialKsBusy;
    }

    const devNameEl = document.getElementById("serial-dev-name");
    if (devNameEl) {
      if (st.connected && caps.bridge && target) {
        const baseName =
          st.deviceInfo?.hardware_name ||
          st.deviceInfo?.hardware_model ||
          activeBackend?.shortLabel ||
          "Flipper Zero";
        devNameEl.textContent = `${baseName} (${target.id})`;
      } else {
        devNameEl.textContent = st.deviceName || "—";
      }
    }

    const bridgeLabelEl = document.getElementById("serial-bridge-label");
    if (bridgeLabelEl) {
      bridgeLabelEl.textContent = caps.bridge ? "Bridge:" : "Radio State:";
    }
    const bridgeEl = document.getElementById("serial-bridge-state");
    if (bridgeEl) {
      if (caps.bridge && target) {
        bridgeEl.textContent = st.connected
          ? st.bridgeActive
            ? `Bridge v${st.bridgeVersion || 2} ON (${st.bridgeVariant || target.id})`
            : target.supported
              ? `CLI Legacy (${target.id})`
              : "Unsupported ABI"
          : target.id;
      } else {
        bridgeEl.textContent = st.detailLabel || (st.connected ? "Connected" : "—");
      }
    }

    const rssiEl = document.getElementById("serial-hw-rssi");
    if (rssiEl) {
      rssiEl.textContent =
        st.connected && caps.rssi && this.hwRadio.isRxActive()
          ? `${Number(st.lastRssi ?? -108).toFixed(1)} dBm`
          : "—";
    }
    document.getElementById("serial-mode").textContent = st.mode || "idle";
    document.getElementById("serial-pulse-count").textContent = Number(st.pulseCount || 0).toLocaleString();
    document.getElementById("serial-overrun-count").textContent = Number(st.overrunCount || 0).toLocaleString();

    const txBtn = document.getElementById("btn-serial-tx");
    if (txBtn) {
      txBtn.disabled = !(
        st.connected &&
        caps.tx &&
        Boolean(this.txData) &&
        !this.serialTxInFlight
      );
      if (st.connected && !caps.tx) {
        txBtn.title = `Selected backend (${activeBackend?.shortLabel || st.backendId}) is RX-only`;
      } else {
        txBtn.title = `Send encoded TX waveform via ${activeBackend?.shortLabel || "Hardware Radio"}`;
      }
    }
    this.updateSerialWarning();
  }

  updateSerialWarning() {
    const warnEl = document.getElementById("serial-warn");
    if (!warnEl) return;
    if (!this.hwRadio || !this.hwRadio.isConnected()) {
      warnEl.textContent = "";
      warnEl.classList.add("hidden");
      return;
    }

    const caps = this.hwRadio.getCapabilities();
    const sel = document.getElementById("serial-rx-preset")?.value || "AUTO";
    const msgs = this.hwRadio.getWarnings({
      bridgeTarget: caps.bridge ? this.getSelectedBridgeTarget() : null,
      autoRx: Boolean(document.getElementById("serial-auto-rx")?.checked),
      rxActive: Boolean(this.lastRxActive),
      radioPreset: this.lastRadioPreset || "",
      radioHopping: Boolean(this.lastRadioHopping),
      selectedPresetOpt: sel,
      resolvedOpts: this.getHardwareRadioOptions(),
    });
    if (msgs.length > 0) {
      warnEl.textContent = msgs.join(" ");
      warnEl.classList.remove("hidden");
    } else {
      warnEl.textContent = "";
      warnEl.classList.add("hidden");
    }
  }

  syncSerialWithTelemetry(st, prevRxActive, prevFreq, prevHopping, prevPreset, txChanged) {
    if (!this.hwRadio || !this.hwRadio.isConnected()) {
      this.updateSerialWarning();
      return;
    }
    const autoRx = document.getElementById("serial-auto-rx").checked;
    const autoTx = document.getElementById("serial-auto-tx").checked;
    const sel = document.getElementById("serial-rx-preset").value;
    const rxOpts = this.getHardwareRadioOptions(st.preset);

    this.hwRadio.syncWithTelemetry(st, {
      prevRxActive,
      prevFreq,
      prevHopping,
      prevPreset,
      txChanged,
      autoRx,
      autoTx,
      selectedPreset: sel,
      rxOpts,
      onError: (err) => {
        this.setFeedback("serial-status", err?.message || String(err), true);
      },
      onTxForward: () => {
        if (this.txData && this.hwRadio.hasCapability("tx")) {
          this.transmitTxOverSerial();
        }
      },
    });
    this.updateSerialWarning();
  }

  async transmitTxOverSerial() {
    this.initHardwareRadio();
    if (!this.hwRadio.isConnected() || !this.txData || this.serialTxInFlight) {
      return;
    }
    if (!this.hwRadio.hasCapability("tx")) {
      const label = this.hwRadio.getActiveBackend()?.shortLabel || this.hwRadioState?.backendId || "Backend";
      this.setFeedback("serial-status", `${label} does not support TX.`, true);
      return;
    }
    this.serialTxInFlight = true;
    this.updateSerialUI();
    const { levels, durs, freq, preset, customPresetHex } = this.txData;
    const { extDevice } = this.getHardwareRadioOptions();
    const backendLabel = this.hwRadio.getActiveBackend()?.shortLabel || "Hardware Radio";
    try {
      this.setFeedback(
        "serial-status",
        `Transmitting ${(freq / 1e6).toFixed(2)} MHz (${preset}) via ${backendLabel}...`,
        false
      );
      await this.hwRadio.transmitSub({
        freqHz: freq,
        presetName: preset,
        customPresetHex: customPresetHex || "",
        levels,
        durs,
        repeat: 1,
        extDevice,
      });
      this.setFeedback(
        "serial-status",
        `${backendLabel} TX complete: ${(freq / 1e6).toFixed(2)} MHz (${preset})`,
        false
      );
    } catch (err) {
      this.setFeedback("serial-status", err?.message || String(err), true);
    } finally {
      this.serialTxInFlight = false;
      this.updateSerialUI();
    }
  }

  bindUI() {
    this.initHardwareRadio();
    // Tabs
    document.querySelectorAll(".tab-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        const target = btn.dataset.tab;
        document.querySelectorAll(".tab-btn").forEach((b) => {
          const active = b === btn;
          b.classList.toggle("active", active);
          b.setAttribute("aria-selected", active ? "true" : "false");
        });
        document.querySelectorAll(".tab-panel").forEach((p) => {
          p.classList.toggle("active", p.id === target);
        });
        if (target === "tab-vfs") this.refreshVfsList();
        if (target === "tab-rf") this.drawTxScope();
      });
    });

    // Audio toggle
    const audioBtn = document.getElementById("btn-audio-toggle");
    audioBtn.addEventListener("click", () => {
      this.audioEnabled = !this.audioEnabled;
      audioBtn.textContent = `Audio: ${this.audioEnabled ? "On" : "Off"}`;
      audioBtn.setAttribute("aria-pressed", String(this.audioEnabled));
      if (this.audioEnabled) this.ensureAudio();
    });

    // Reboot firmware cleanly without losing VFS
    document.getElementById("btn-reset-app").addEventListener("click", () => {
      this.stopActiveBfWorker("Idle", "No active bruteforce job.", false);
      this.lastTxGen = -1;
      if (this.serialPulsePtr && this.ex && this.ex.pp_free) {
        this.ex.pp_free(this.serialPulsePtr);
      }
      this.serialPulsePtr = 0;
      this.serialPulseCapInts = 0;
      this.ex.pp_init(Math.floor(performance.now()), Date.now());
      this.appendConsole("[I][WASM] Rebooted ProtoPirates firmware cleanly\n");
      this.pollTelemetry(true);
    });

    // Hardware Flipper Buttons (Press -> Long/Repeat -> Short/Release)
    document.querySelectorAll(".hw-btn[data-key]").forEach((btn) => {
      const key = Number(btn.dataset.key);
      let holdTimer = null;
      let repeatTimer = null;
      let activePointer = null;
      let longSent = false;

      const releasePress = (shouldEmitShort) => {
        if (activePointer === null) return;
        activePointer = null;
        clearTimeout(holdTimer);
        clearInterval(repeatTimer);
        btn.classList.remove("is-pressed");
        if (shouldEmitShort && !longSent) {
          this.ex.pp_input(key, TYPE_SHORT);
        }
        this.ex.pp_input(key, TYPE_RELEASE);
        btn.blur();
      };

      btn.addEventListener("pointerdown", (ev) => {
        ev.preventDefault();
        this.ensureAudio();
        if (activePointer !== null) return;
        activePointer = ev.pointerId;
        longSent = false;
        btn.classList.add("is-pressed");
        try {
          btn.setPointerCapture(ev.pointerId);
        } catch {
          // ignore if synthetic
        }
        this.ex.pp_input(key, TYPE_PRESS);
        holdTimer = setTimeout(() => {
          if (activePointer === null) return;
          longSent = true;
          this.ex.pp_input(key, TYPE_LONG);
          repeatTimer = setInterval(() => {
            if (activePointer !== null) {
              this.ex.pp_input(key, TYPE_REPEAT);
            }
          }, 120);
        }, 480);
      });

      btn.addEventListener("pointerup", (ev) => {
        if (ev.pointerId !== activePointer) return;
        releasePress(true);
      });
      btn.addEventListener("pointercancel", (ev) => {
        if (ev.pointerId !== activePointer) return;
        releasePress(false);
      });
      window.addEventListener("blur", () => releasePress(false));
    });

    // Global Keyboard Mapping + Direct TextInput
    const keyMap = {
      ArrowUp: KEY_UP,
      ArrowDown: KEY_DOWN,
      ArrowRight: KEY_RIGHT,
      ArrowLeft: KEY_LEFT,
      Enter: KEY_OK,
      " ": KEY_OK,
      Backspace: KEY_BACK,
      Escape: KEY_BACK,
    };
    const heldKeys = new Map();
    const releaseAllHeldKeys = () => {
      for (const state of heldKeys.values()) {
        clearTimeout(state.holdTimer);
        clearInterval(state.repeatTimer);
        this.ex.pp_input(state.key, TYPE_RELEASE);
      }
      heldKeys.clear();
    };
    window.addEventListener("blur", releaseAllHeldKeys);
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) releaseAllHeldKeys();
    });

    window.addEventListener("keydown", (ev) => {
      this.ensureAudio();
      const tag = document.activeElement ? document.activeElement.tagName : "";
      const inFormField = tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT";

      if (this.textInputActive && !inFormField) {
        if (ev.key === "Backspace") {
          ev.preventDefault();
          this.ex.pp_text_input_bs();
          return;
        }
        if (ev.key === "Enter") {
          ev.preventDefault();
          this.ex.pp_text_input_submit();
          return;
        }
        if (ev.key.length === 1 && !ev.ctrlKey && !ev.metaKey && !ev.altKey) {
          const code = ev.key.charCodeAt(0);
          if (code >= 32 && code < 127) {
            ev.preventDefault();
            this.ex.pp_text_input_char(code);
            return;
          }
        }
      }

      if (inFormField) return;
      if ((ev.key === "Enter" || ev.key === " ") && tag === "BUTTON") return;
      const mapped = keyMap[ev.key];
      if (mapped === undefined) return;
      ev.preventDefault();
      if (ev.repeat || heldKeys.has(ev.key)) return;

      const state = { key: mapped, longSent: false, holdTimer: null, repeatTimer: null };
      heldKeys.set(ev.key, state);
      this.ex.pp_input(mapped, TYPE_PRESS);
      state.holdTimer = setTimeout(() => {
        if (!heldKeys.has(ev.key)) return;
        state.longSent = true;
        this.ex.pp_input(mapped, TYPE_LONG);
        state.repeatTimer = setInterval(() => {
          if (heldKeys.has(ev.key)) this.ex.pp_input(mapped, TYPE_REPEAT);
        }, 120);
      }, 480);
    });

    window.addEventListener("keyup", (ev) => {
      const state = heldKeys.get(ev.key);
      if (!state) return;
      heldKeys.delete(ev.key);
      clearTimeout(state.holdTimer);
      clearInterval(state.repeatTimer);
      if (!state.longSent) {
        this.ex.pp_input(state.key, TYPE_SHORT);
      }
      this.ex.pp_input(state.key, TYPE_RELEASE);
    });

    // Direct TextInput bar form submission
    document.getElementById("text-input-form").addEventListener("submit", (ev) => {
      ev.preventDefault();
      const field = document.getElementById("text-input-field");
      const val = field.value;
      for (let i = 0; i < 64; i++) this.ex.pp_text_input_bs();
      for (let i = 0; i < val.length; i++) {
        const c = val.charCodeAt(i);
        if (c >= 32 && c < 127) this.ex.pp_text_input_char(c);
      }
      this.ex.pp_text_input_submit();
      field.value = "";
      field.blur();
    });

    // Protocol selector defaults
    document.getElementById("gen-proto").addEventListener("change", (ev) => {
      const def = PROTOCOL_DEFS[ev.target.value];
      if (def) {
        document.getElementById("gen-preset").value = def.preset;
        document.getElementById("gen-freq").value = def.freq;
      }
    });

    // Save .sub & Inject RF
    document.getElementById("btn-gen-inject").addEventListener("click", () => {
      const { vfsPath, content, proto } = this.buildGeneratedSub();
      this.vfsWrite(vfsPath, utf8Enc.encode(content));
      const pp = this.allocCString(vfsPath);
      const pulses = this.ex.pp_inject_sub_file(pp);
      this.ex.pp_free(pp);
      this.scheduleIdbSync();
      this.refreshVfsList();
      const suffix = this.lastRxActive ? "decoding in live RX" : "queued (open Receive on Flipper to decode)";
      this.setFeedback("gen-status", `Saved ${vfsPath.split("/").pop()} & ${pulses} ${proto} pulses ${suffix}`, pulses <= 0);
    });

    document.getElementById("btn-gen-only").addEventListener("click", () => {
      const { vfsPath, content } = this.buildGeneratedSub();
      this.vfsWrite(vfsPath, utf8Enc.encode(content));
      this.scheduleIdbSync();
      this.refreshVfsList();
      this.setFeedback("gen-status", `Saved ${vfsPath}`);
    });

    // Virtual Carrier Injector (Remote Analyzer)
    const updateCarrier = () => {
      const mhz = parseFloat(document.getElementById("carrier-freq").value) || 433.92;
      const rssi = parseFloat(document.getElementById("carrier-rssi").value) || -42;
      const active = document.getElementById("carrier-active").checked ? 1 : 0;
      document.getElementById("carrier-rssi-val").textContent = `${rssi} dBm`;
      const badge = document.getElementById("carrier-badge");
      badge.textContent = active ? `Live ${mhz.toFixed(2)} MHz @ ${rssi} dBm` : "Carrier Off";
      badge.classList.toggle("is-live", active === 1);
      this.lastCarrierFreq = Math.round(mhz * 1e6);
      this.ex.pp_inject_carrier(this.lastCarrierFreq, rssi, active);
    };
    document.getElementById("carrier-freq").addEventListener("input", updateCarrier);
    document.getElementById("carrier-rssi").addEventListener("input", updateCarrier);
    document.getElementById("carrier-active").addEventListener("change", updateCarrier);

    // TX Oscilloscope Controls & Export
    document.getElementById("tx-zoom").addEventListener("input", () => this.drawTxScope());
    document.getElementById("tx-pan").addEventListener("input", () => this.drawTxScope());
    window.addEventListener("resize", () => this.drawTxScope());

    this.txScope.addEventListener("mousemove", (ev) => {
      if (!this.txData || this.txData.totalUs <= 0) {
        this.txTooltip.classList.add("hidden");
        return;
      }
      const rect = this.txScope.getBoundingClientRect();
      const zoom = Number(document.getElementById("tx-zoom").value) || 1;
      const panPct = (Number(document.getElementById("tx-pan").value) || 0) / 100;
      const { levels, durs, starts, totalUs } = this.txData;
      const winUs = Math.max(2000, totalUs / zoom);
      const startUs = panPct * Math.max(0, totalUs - winUs);
      const plotX = 40;
      const plotW = Math.max(100, rect.width - plotX - 10);
      const frac = Math.max(0, Math.min(1, (ev.clientX - rect.left - plotX) / plotW));
      const tUs = startUs + frac * winUs;

      let idx = 0;
      let lo = 0;
      let hi = durs.length - 1;
      while (lo <= hi) {
        const mid = (lo + hi) >> 1;
        if (starts[mid] <= tUs) {
          idx = mid;
          lo = mid + 1;
        } else {
          hi = mid - 1;
        }
      }
      const sign = levels[idx] ? "+" : "-";
      this.txTooltip.textContent = `#${idx} ${levels[idx] ? "HIGH" : "LOW"} ${sign}${durs[idx]} us @ ${(starts[idx] / 1000).toFixed(2)} ms`;
      this.txTooltip.classList.remove("hidden");
    });
    this.txScope.addEventListener("mouseleave", () => this.txTooltip.classList.add("hidden"));

    document.getElementById("btn-loopback-tx").addEventListener("click", () => {
      const injected = this.ex.pp_loopback_last_tx();
      this.setFeedback("gen-status", `Looped back ${injected} real TX pulses into Virtual CC1101 RX`, injected <= 0);
    });

    document.getElementById("btn-export-raw").addEventListener("click", () => {
      if (!this.txData) return;
      const { levels, durs, freq, preset, customPresetHex } = this.txData;
      const rawText = formatRawSubText({
        freqHz: freq,
        presetName: preset,
        customPresetHex: customPresetHex || "",
        levels,
        durs,
      });
      this.downloadBlob(utf8Enc.encode(rawText), `protopirate_tx_${freq}.sub`, "text/plain");
    });

    document.getElementById("btn-serial-tx").addEventListener("click", () => {
      this.transmitTxOverSerial();
    });

    document.getElementById("btn-serial-bridge").addEventListener("click", () => {
      this.installAndStartBridge(false);
    });

    const fapTargetSel = document.getElementById("serial-fap-target");
    if (fapTargetSel) {
      fapTargetSel.addEventListener("change", () => {
        const target = this.getSelectedBridgeTarget();
        this.updateSerialUI();
        this.setFeedback(
          "serial-status",
          `Bridge .fap target: ${target.label}`,
          !target.supported
        );
      });
    }

    const hwBackendSel = document.getElementById("hw-radio-backend");
    if (hwBackendSel) {
      hwBackendSel.addEventListener("change", async (ev) => {
        this.initHardwareRadio();
        if (this.serialTxInFlight || this.serialBridgeBusy || this.serialKsBusy) {
          ev.target.value = this.hwRadio.activeBackendId;
          this.setFeedback(
            "serial-status",
            "Wait for active TX, Bridge, or Keystore operation to finish before switching radio backend.",
            true
          );
          return;
        }
        try {
          const next = await this.hwRadio.selectBackend(ev.target.value);
          this.hwRadioState = this.hwRadio.getState();
          this.updateSerialUI();
          this.setFeedback("serial-status", `Hardware radio backend: ${next.label}`, false);
        } catch (err) {
          this.setFeedback("serial-status", err?.message || String(err), true);
          ev.target.value = this.hwRadio.activeBackendId;
        }
      });
    }

    document.getElementById("btn-serial-connect").addEventListener("click", async () => {
      this.initHardwareRadio();
      try {
        if (this.hwRadio.isConnected()) {
          await this.hwRadio.disconnect();
        } else {
          const active = this.hwRadio.getActiveBackend();
          const promptMsg =
            active?.id === "flipper-serial"
              ? "Select Flipper Zero USB serial port..."
              : `Select ${active?.shortLabel || "Hardware Radio"} USB device...`;
          this.setFeedback("serial-status", promptMsg, false);
          await this.hwRadio.connect();
          this.pollTelemetry(true);
          if (
            document.getElementById("serial-auto-rx").checked &&
            this.lastRxActive &&
            this.lastRadioFreq > 0
          ) {
            await this.hwRadio.startRx(this.lastRadioFreq, this.getHardwareRadioOptions());
          }
        }
      } catch (err) {
        if (err && err.name === "NotFoundError") {
          this.setFeedback("serial-status", "USB device selection cancelled.", false);
        } else {
          this.setFeedback("serial-status", err?.message || String(err), true);
        }
      }
    });

    document.getElementById("serial-auto-rx").addEventListener("change", (ev) => {
      if (!this.hwRadio || !this.hwRadio.isConnected()) return;
      if (ev.target.checked && this.lastRxActive && this.lastRadioFreq > 0) {
        this.hwRadio.startRx(this.lastRadioFreq, this.getHardwareRadioOptions()).catch((err) => {
          this.setFeedback("serial-status", err?.message || String(err), true);
        });
      } else if (!ev.target.checked && this.hwRadio.isRxActive()) {
        this.hwRadio.stopRx().catch(() => {});
      }
    });

    const restartSerialRxIfActive = () => {
      if (
        !this.hwRadio ||
        !this.hwRadio.isConnected() ||
        !this.hwRadio.isRxActive() ||
        !document.getElementById("serial-auto-rx").checked
      ) {
        return;
      }
      const freq = this.lastRadioFreq || this.hwRadioState?.rxFreq || 433920000;
      this.hwRadio.startRx(freq, this.getHardwareRadioOptions()).catch((err) => {
        this.setFeedback("serial-status", err?.message || String(err), true);
      });
    };
    document.getElementById("serial-ext-dev").addEventListener("change", restartSerialRxIfActive);
    document.getElementById("serial-rx-preset").addEventListener("change", restartSerialRxIfActive);

    for (const id of ["hackrf-lna-gain", "hackrf-amp-enable", "hackrf-ant-enable"]) {
      const el = document.getElementById(id);
      if (el) el.addEventListener("change", () => this.applyHackRfGainControls());
    }
    const vgaEl = document.getElementById("hackrf-vga-gain");
    if (vgaEl) {
      vgaEl.addEventListener("input", () => {
        const lbl = document.getElementById("hackrf-vga-val");
        if (lbl) lbl.textContent = `${vgaEl.value} dB`;
      });
      vgaEl.addEventListener("change", () => this.applyHackRfGainControls());
    }
    const txVgaEl = document.getElementById("hackrf-txvga-gain");
    if (txVgaEl) {
      txVgaEl.addEventListener("input", () => {
        const lbl = document.getElementById("hackrf-txvga-val");
        if (lbl) lbl.textContent = `${txVgaEl.value} dB`;
      });
      txVgaEl.addEventListener("change", () => this.applyHackRfGainControls());
    }

    // Virtual SD Upload / Filter / Reset
    document.querySelectorAll("[data-vfs-filter]").forEach((chip) => {
      chip.addEventListener("click", () => {
        this.vfsFilter = chip.dataset.vfsFilter;
        document.querySelectorAll("[data-vfs-filter]").forEach((c) => c.classList.toggle("active", c === chip));
        this.refreshVfsList();
      });
    });

    const uploadFiles = async (fileList) => {
      for (const file of fileList) {
        const bytes = new Uint8Array(await file.arrayBuffer());
        const name = file.name.replace(/[^A-Za-z0-9._-]/g, "_");
        let dest = `/ext/subghz/${name}`;
        if (name.endsWith(".psf")) {
          dest = `/ext/apps_data/proto_pirate/saved/${name}`;
        } else if (name.endsWith(".ks") || name.endsWith(".txt")) {
          dest = `/ext/subghz/assets/${name}`;
        }
        this.vfsWrite(dest, bytes);
        this.appendConsole(`[I][VFS] Uploaded ${file.name} -> ${dest} (${bytes.length} B)\n`);
      }
      this.scheduleIdbSync();
      this.refreshVfsList();
    };

    const vfsInput = document.getElementById("vfs-upload-input");
    document.getElementById("btn-vfs-browse").addEventListener("click", () => vfsInput.click());
    vfsInput.addEventListener("change", () => {
      if (vfsInput.files && vfsInput.files.length) uploadFiles(vfsInput.files);
      vfsInput.value = "";
    });

    const dropzone = document.getElementById("vfs-dropzone");
    dropzone.addEventListener("dragover", (ev) => {
      ev.preventDefault();
      dropzone.classList.add("is-dragover");
    });
    dropzone.addEventListener("dragleave", () => dropzone.classList.remove("is-dragover"));
    dropzone.addEventListener("drop", (ev) => {
      ev.preventDefault();
      dropzone.classList.remove("is-dragover");
      if (ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files.length) {
        uploadFiles(ev.dataTransfer.files);
      }
    });

    document.getElementById("btn-vfs-reset").addEventListener("click", async () => {
      this.stopActiveBfWorker("Idle", "No active bruteforce job.", false);
      clearTimeout(this.syncTimer);
      this.syncTimer = null;
      const files = this.vfsList("/ext").filter((it) => !it.dir && !it.ro);
      for (const f of files) this.vfsDelete(f.path);
      if (this.ex && this.ex.pp_vfs_clear_custom_keystore) {
        this.ex.pp_vfs_clear_custom_keystore();
      }
      await idbReplaceAll(this.db, []);
      if (this.serialPulsePtr && this.ex && this.ex.pp_free) {
        this.ex.pp_free(this.serialPulsePtr);
      }
      this.serialPulsePtr = 0;
      this.serialPulseCapInts = 0;
      this.ex.pp_init(Math.floor(performance.now()), Date.now());
      this.lastTxGen = -1;
      this.refreshVfsList();
      this.pollTelemetry(true);
      this.appendConsole("[I][VFS] Wiped /ext and rebooted firmware\n");
    });

    document.getElementById("btn-inspect-close").addEventListener("click", () => {
      document.getElementById("vfs-inspector").classList.add("hidden");
    });

    // Flipper Hardware Enclave RAM-only Keystore Unlock & Clear
    const ksFlipperBtn = document.getElementById("btn-ks-flipper");
    if (ksFlipperBtn) {
      ksFlipperBtn.addEventListener("click", () => this.unlockKeystoresViaFlipper());
    }
    const ksClearBtn = document.getElementById("btn-ks-clear-ram");
    if (ksClearBtn) {
      ksClearBtn.addEventListener("click", () => {
        if (this.ex && this.ex.pp_keystore_clear_ram) {
          this.ex.pp_keystore_clear_ram();
        }
        this.pollTelemetry(false);
        this.setFeedback("ks-upload-status", "Volatile RAM keystores cleared.", false);
      });
    }

    // Plaintext Keystore Upload (Encryption: 0)
    const ksInput = document.getElementById("ks-upload-input");
    document.getElementById("btn-ks-upload").addEventListener("click", () => ksInput.click());
    ksInput.addEventListener("change", async () => {
      const file = ksInput.files && ksInput.files[0];
      ksInput.value = "";
      if (!file) return;
      const bytes = new Uint8Array(await file.arrayBuffer());
      const vfsPath = `/ext/subghz/assets/${file.name.replace(/[^A-Za-z0-9._-]/g, "_")}`;
      this.vfsWrite(vfsPath, bytes);
      const pp = this.allocCString(vfsPath);
      const ok = this.ex.pp_vfs_reload_keystore(pp) === 1;
      this.ex.pp_free(pp);
      if (ok) {
        this.vfsWrite("/ext/apps_data/proto_pirate/custom_keystore.txt", utf8Enc.encode(vfsPath));
      }
      this.scheduleIdbSync();
      this.refreshVfsList();
      this.pollTelemetry(false);
      this.setFeedback(
        "ks-upload-status",
        ok
          ? `Loaded Encryption: 0 keystore (${file.name}, ${this.lastKsCount} keys)`
          : `Rejected ${file.name}: missing Encryption: 0 or invalid format`,
        !ok
      );
    });

    // Bruteforce Cancel
    document.getElementById("btn-bf-cancel").addEventListener("click", () => {
      if (this.bfWorker) {
        this.stopActiveBfWorker("Cancelled", "Worker terminated after cancellation.", true);
      }
    });

    // Console Actions
    document.getElementById("btn-logs-clear").addEventListener("click", () => {
      this.logLines = "";
      document.getElementById("console-output").textContent = "";
    });
    document.getElementById("btn-logs-copy").addEventListener("click", () => {
      navigator.clipboard?.writeText(this.logLines).catch(() => {});
    });
  }
}

window.addEventListener("DOMContentLoaded", () => {
  const host = new ProtoPiratesHost();
  window.__ppHost = host;
  host.init().catch((err) => {
    console.error("ProtoPirates WASM boot failed:", err);
    const msg = err && err.message ? err.message : String(err);
    host.paintLcdStatus("WASM Boot Failed", msg);
    const radioEl = document.getElementById("stat-radio");
    if (radioEl) radioEl.textContent = "Boot Error";
    const out = document.getElementById("console-output");
    if (out) out.textContent = `Boot Error: ${err && err.stack ? err.stack : err}`;
  });
});
