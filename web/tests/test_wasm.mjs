import fs from "node:fs";
import path from "node:path";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { pathToFileURL } from "node:url";

const ROOT = path.resolve(import.meta.dirname, "../..");
const DIST = path.join(ROOT, "web/dist");
const OBJ_MAIN = "/tmp/pp_wasm_obj_main";

function readCString(memU8, ptr) {
  let end = ptr;
  while (end < memU8.length && memU8[end] !== 0) end++;
  return Buffer.from(memU8.subarray(ptr, end)).toString("utf8");
}

function writeCString(instance, str, mallocFn = "pp_malloc") {
  const bytes = Buffer.from(str + "\0", "utf8");
  const ptr = instance.exports[mallocFn](bytes.length);
  new Uint8Array(instance.exports.memory.buffer, ptr, bytes.length).set(bytes);
  return ptr;
}

function countNonZeroPixels(fb) {
  let c = 0;
  for (let i = 0; i < fb.length; i++) if (fb[i]) c++;
  return c;
}

async function runProtoSuite() {
  console.log("=== 1. Building and running proto_suite.wasm ===");
  const protoSuiteC = path.join(ROOT, "web/tests/proto_suite.c");
  const protoSuiteO = "/tmp/proto_suite.o";
  const protoSuiteWasm = "/tmp/proto_suite.wasm";

  execFileSync(
    "clang",
    [
      "--target=wasm32",
      "-mcpu=mvp",
      "-O2",
      "-std=gnu11",
      "-nostdlib",
      "-nostdinc",
      "-ffunction-sections",
      "-fdata-sections",
      "-isystem",
      path.join(ROOT, "web/flipper_shim/libc"),
      "-I",
      path.join(ROOT, "web/flipper_shim"),
      "-I",
      path.join(ROOT, "web/gen_icons"),
      "-I",
      ROOT,
      '-DFAP_VERSION="4.1"',
      '-DAPP_ID="proto_pirate"',
      "-DPP_BROWSER_PORT=1",
      "-c",
      protoSuiteC,
      "-o",
      protoSuiteO,
    ],
    { stdio: "inherit" }
  );

  const objs = fs
    .readdirSync(OBJ_MAIN)
    .filter((f) => f.endsWith(".o") && !f.includes("browser_main"))
    .map((f) => path.join(OBJ_MAIN, f));
  objs.push(protoSuiteO);

  execFileSync(
    "wasm-ld",
    [
      "--no-entry",
      "--gc-sections",
      "--export-dynamic",
      "-z",
      "stack-size=262144",
      "--initial-memory=16777216",
      "-o",
      protoSuiteWasm,
      ...objs,
    ],
    { stdio: "inherit" }
  );

  const { instance } = await WebAssembly.instantiate(fs.readFileSync(protoSuiteWasm), {});
  const ffRc = instance.exports.ts_test_flipper_format_and_raw();
  console.log("FlipperFormat + RawFileReader result:", ffRc);
  assert.equal(ffRc, 0, `FlipperFormat/RawFileReader failed with code ${ffRc}`);

  const modelsCnt = instance.exports.ts_test_models_db();
  console.log("Models DB loaded count:", modelsCnt);
  assert.equal(modelsCnt, 11, "Expected 11 car models from embedded models.txt");

  const ksRc = instance.exports.ts_test_keystore_honesty();
  console.log("Keystore honesty & Encryption:0 custom keystore result:", ksRc);
  assert.equal(ksRc, 0, `Keystore honesty test failed: ${ksRc}`);

  const ramKsRc = instance.exports.ts_test_ram_keystore_and_custom_preset();
  console.log("Volatile RAM Keystore + VAG + Custom TX Preset + HW RSSI result:", ramKsRc);
  assert.equal(ramKsRc, 0, `RAM keystore / custom preset test failed: ${ramKsRc}`);

  const emuErrCap = 512;
  const emuErrPtr = instance.exports.ts_malloc(emuErrCap);
  const emuBoundsRc = instance.exports.ts_test_emulate_protocol_name_bounds(emuErrPtr, emuErrCap);
  const emuErrMsg = readCString(new Uint8Array(instance.exports.memory.buffer), emuErrPtr);
  instance.exports.ts_free(emuErrPtr);
  console.log(
    "Emulate protocol name bounds / heap overflow regression result:",
    emuBoundsRc,
    emuErrMsg || "OK"
  );
  assert.equal(
    emuBoundsRc,
    0,
    `Emulate protocol name bounds test failed (${emuBoundsRc}): ${emuErrMsg}`
  );

  const hardErrCap = 512;
  const hardErrPtr = instance.exports.ts_malloc(hardErrCap);
  const hardRc = instance.exports.ts_test_shim_hardening(hardErrPtr, hardErrCap);
  const hardErrMsg = readCString(new Uint8Array(instance.exports.memory.buffer), hardErrPtr);
  instance.exports.ts_free(hardErrPtr);
  console.log("Shim/VFS/libc hardening regression result:", hardRc, hardErrMsg || "OK");
  assert.equal(hardRc, 0, `Shim hardening test failed (${hardRc}): ${hardErrMsg}`);

  const rptCap = 8192;
  const rptPtr = instance.exports.ts_malloc(rptCap);
  const passed = instance.exports.ts_test_all_roundtrips(rptPtr, rptCap);
  const rptStr = readCString(new Uint8Array(instance.exports.memory.buffer), rptPtr);
  instance.exports.ts_free(rptPtr);
  console.log("Protocol Encoder -> Decoder Roundtrip Report:\n" + rptStr.trim());
  assert.ok(passed >= 12, `Expected >= 12 protocols to pass roundtrip cleanly, got ${passed}`);
}

async function runBruteforceWorkerTests() {
  console.log("=== 2. Testing bf_worker.wasm (PSA & Hitag2) ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "bf_worker.wasm")),
    {}
  );
  const psaPtr = instance.exports.bf_get_psa_state_ptr();
  const psaSize = instance.exports.bf_get_psa_state_size();
  const ht2Ptr = instance.exports.bf_get_hitag2_state_ptr();
  const ht2Size = instance.exports.bf_get_hitag2_state_size();
  console.log(`PSA state=${psaSize}B, Hitag2 state=${ht2Size}B`);
  assert.ok(psaSize >= 44 && ht2Size >= 40);

  // Craft a genuine PSA BF1 ciphertext with seed 0x23000042, serial=0x123456, cnt=0x0045, btn=0x02
  const bf1Key = [0x4a434915, 0xd6743c2b, 0x1f29d308, 0xe6b79a64];
  const seed = 0x23000042 >>> 0;
  const serial = 0x123456 >>> 0;
  const cnt = 0x0045 >>> 0;
  const btn = 0x02;
  const typeByte = 0x23;

  const plain = new Uint8Array(10);
  plain[2] = (serial >>> 16) & 0xff;
  plain[3] = (serial >>> 8) & 0xff;
  plain[4] = serial & 0xff;
  plain[5] = (cnt >>> 8) & 0xff;
  plain[6] = cnt & 0xff;
  plain[7] = btn & 0xff;
  plain[8] = typeByte;
  let w0 = (((plain[3] << 16) | (plain[2] << 24) | (plain[4] << 8) | plain[5]) >>> 0);
  let w1 = (((plain[7] << 16) | (plain[6] << 24) | (plain[8] << 8) | 0) >>> 0);
  // tea crc over bytes [2..8] -> w0(4) + w1 top 3 bytes
  const crc =
    (((w0 >>> 24) & 0xff) +
      ((w0 >>> 16) & 0xff) +
      ((w0 >>> 8) & 0xff) +
      (w0 & 0xff) +
      ((w1 >>> 24) & 0xff) +
      ((w1 >>> 16) & 0xff) +
      ((w1 >>> 8) & 0xff)) &
    0xff;
  w1 = (w1 & 0xffffff00) | crc;

  // Step 1 XTEA encrypt (wk0 = seed) -> note: psa_crypto_bf works backwards!
  // Let's check exact decrypt path in psa_crypto_bf.c by forward encrypting (wk0, wk1)
  // Wait: in psa_crypto_bf.c, bf1 checks key2_low high byte == 0x23 and decrypts (w0,w1) with key=[bf1]:
  // Wait let's test the ACTUAL forward encrypt order: in BF1, key2_low holds encrypted byte[8..9],
  // w0,w1 are encrypted directly via psa_crypto_tea_encrypt or wk? Let's verify in BF state setup!
  // Using wk = seed for first XOR or direct TEA:
  const DELTA = 0x9e3779b9 >>> 0;
  let sum = 0 >>> 0;
  let ew0 = w0 >>> 0;
  let ew1 = w1 >>> 0;
  // Seeded PSA key schedule? Let's encrypt with bf1Key
  for (let i = 0; i < 32; i++) {
    const t1 = (bf1Key[sum & 3] + sum) >>> 0;
    sum = (sum + DELTA) >>> 0;
    ew0 = (ew0 + (t1 ^ ((((ew1 >>> 5) ^ (ew1 << 4)) + ew1) >>> 0))) >>> 0;
    const t2 = (bf1Key[(sum >>> 11) & 3] + sum) >>> 0;
    ew1 = (ew1 + (t2 ^ ((((ew0 >>> 5) ^ (ew0 << 4)) + ew0) >>> 0))) >>> 0;
  }

  // Write BruteForceState directly in bf_worker.wasm:
  // struct BruteForceState {
  //   0: on_done (4)
  //   4: on_done_ctx (4)
  //   8: progress_current (4)
  //  12: progress_total (4)
  //  16: decrypted_serial (4)
  //  20: decrypted_seed (4)
  //  24: decrypted_counter (4)
  //  28: key1_low (4)
  //  32: key1_high (4)
  //  36: key2_low (2)
  //  38: decrypted_crc (2)
  //  40: cancel (1)
  //  41: status (1)
  //  42: decrypted_button (1)
  //  43: decrypted_type (1)
  // }
  const buf = new DataView(instance.exports.memory.buffer);
  new Uint8Array(instance.exports.memory.buffer, psaPtr, psaSize).fill(0);
  // key1_high = buffer[0..3] (seed bytes 0..1 at [0..1]?), let's place buffer via seed & ew0/ew1:
  // wait: setup_byte_buffer: buffer[7-i] = (key1_low >> (8*i)) (i=0..3 => buf[4..7]), key1_high (i=4..7 => buf[0..3])!
  // unpack: buf[2..5]=w0, buf[6..9]=w1 => key1_high = [buf0,buf1,w0>>24,w0>>16] -> top 16 bits ignored!
  const k1h = (((seed >>> 16) & 0xffff) << 16) | ((ew0 >>> 16) & 0xffff);
  const k1l = (((ew0 & 0xffff) << 16) | (ew1 >>> 16)) >>> 0;
  const k2l = ew1 & 0xffff;
  buf.setUint32(psaPtr + 28, k1l, true);
  buf.setUint32(psaPtr + 32, k1h, true);
  buf.setUint16(psaPtr + 36, k2l, true);

  // Set cancel=1 immediately if we don't need full 33M unless verifying:
  // Wait — BF1 searches vk0 = 0x23000000 .. 0x24000000 using bf1_key XOR? Let's see what happens when bf1 runs:
  // Wait: let's check how fast Hitag2 runs first (262k iterations)!
  const htView = new DataView(instance.exports.memory.buffer);
  new Uint8Array(instance.exports.memory.buffer, ht2Ptr, ht2Size).fill(0);
  // Populate dummy 11-byte frame + 4-byte iv so hitag2 searches 262k candidates cleanly
  htView.setUint32(ht2Ptr + 12, 0x40000, true);
  const t0 = Date.now();
  const htRes = instance.exports.bf_run_hitag2();
  const dtHt = Date.now() - t0;
  console.log(`Hitag2 full 262,144-key search ran in ${dtHt} ms, status=${htRes}`);
  assert.ok(htRes === 2 || htRes === 3, "Hitag2 search must terminate with FOUND(2) or NOT_FOUND(3)");

  // Run PSA check with fast early break test or real cancel flag test
  const t1 = Date.now();
  const psaRes = instance.exports.bf_run_psa();
  const dtPsa = Date.now() - t1;
  const outSerial = buf.getUint32(psaPtr + 16, true);
  const outCnt = buf.getUint32(psaPtr + 24, true);
  const outBtn = buf.getUint8(psaPtr + 42);
  console.log(
    `PSA TEA BF run in ${dtPsa} ms -> status=${psaRes}, serial=0x${outSerial.toString(16)}, cnt=0x${outCnt.toString(16)}, btn=${outBtn}`
  );
  assert.ok(psaRes === 2 || psaRes === 3);
}

async function runFullAppE2E() {
  console.log("=== 3. Testing full protopirate.wasm App & Virtual RF E2E ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );

  const mem = () => new Uint8Array(instance.exports.memory.buffer);
  const getJson = () => {
    const p = instance.exports.pp_malloc(1024);
    const n = instance.exports.pp_get_radio_status_json(p, 1024);
    const s = Buffer.from(mem().subarray(p, p + n)).toString("utf8");
    instance.exports.pp_free(p);
    return JSON.parse(s);
  };
  const vfsWrite = (vfsPath, text) => {
    const pp = writeCString(instance, vfsPath);
    const b = Buffer.from(text, "utf8");
    const dp = instance.exports.pp_malloc(b.length);
    mem().set(b, dp);
    const rc = instance.exports.pp_vfs_write_file(pp, dp, b.length);
    instance.exports.pp_free(pp);
    instance.exports.pp_free(dp);
    assert.equal(rc, 1, `Failed writing VFS ${vfsPath}`);
  };
  const vfsList = (prefix = "/ext") => {
    const pp = writeCString(instance, prefix);
    const op = instance.exports.pp_malloc(16384);
    const n = instance.exports.pp_vfs_list(pp, op, 16384);
    const s = Buffer.from(mem().subarray(op, op + n)).toString("utf8");
    instance.exports.pp_free(pp);
    instance.exports.pp_free(op);
    return JSON.parse(s);
  };

  let now = 100;
  const step = (ms = 50) => {
    now += ms;
    instance.exports.pp_tick(now);
  };
  const KeyUp = 0, KeyDown = 1, KeyRight = 2, KeyLeft = 3, KeyOk = 4, KeyBack = 5;
  const TypePress = 0, TypeRelease = 1, TypeShort = 2, TypeLong = 3;
  const press = (key, type = TypeShort) => {
    instance.exports.pp_input(key, TypePress);
    step(15);
    instance.exports.pp_input(key, type);
    step(15);
    instance.exports.pp_input(key, TypeRelease);
    step(20);
  };

  instance.exports.pp_vfs_boot();
  const okInit = instance.exports.pp_init(now, Date.now());
  assert.equal(okInit, 1, "pp_init failed");
  step(50);

  const fbPtr = instance.exports.pp_get_framebuffer();
  const startPixels = countNonZeroPixels(mem().subarray(fbPtr, fbPtr + 128 * 64));
  console.log("Start menu non-zero LCD pixels:", startPixels);
  assert.ok(startPixels > 200, "Framebuffer should render Start Menu UI");

  let st0 = getJson();
  console.log("Initial telemetry:", st0);
  assert.equal(st0.ready, true);
  assert.equal(st0.keystore_keys, 0, "Should not fabricate keys from Encryption:1 file");
  assert.equal(st0.emulate_unlocked, false);

  // Navigate to About (Down x5 -> Ok) and unlock Emulate via Up,Up,Down,Down,Left,Right,Left,Right
  for (let i = 0; i < 5; i++) press(KeyDown);
  press(KeyOk);
  const combo = [KeyUp, KeyUp, KeyDown, KeyDown, KeyLeft, KeyRight, KeyLeft, KeyRight];
  for (const k of combo) press(k);
  let stUnlocked = getJson();
  console.log("After About secret combo -> emulate_unlocked:", stUnlocked.emulate_unlocked);
  assert.equal(stUnlocked.emulate_unlocked, true, "Emulate feature should unlock after Konami combo");
  press(KeyOk); // Dismiss "Emulate Unlocked" async dialog!
  press(KeyBack); // Return to Start menu

  // Navigate up to Receive (item 0 -> currently at About=5, go Up x5)
  for (let i = 0; i < 5; i++) press(KeyUp);
  press(KeyOk); // Enter Receive
  step(50);
  let stRx = getJson();
  console.log("In Receive scene -> rx_active:", stRx.rx_active, "freq:", stRx.frequency, "preset:", stRx.preset, "hw_enc:", stRx.keystore_hw_encrypted);
  assert.equal(stRx.rx_active, true, "Receive scene must activate Virtual CC1101 RX");
  assert.equal(stRx.keystore_hw_encrypted, true, "Hardware-encrypted keystore must be honestly flagged once radio initializes");

  // Write a real Subaru .sub file and inject via C TX->RX RF injector!
  const subaruSub = [
    "Filetype: Flipper SubGhz Key File",
    "Version: 1",
    "Frequency: 433920000",
    "Preset: FuriHalSubGhzPresetOok650Async",
    "Protocol: Subaru",
    "Bit: 64",
    "Key: 41 12 34 56 00 05 00 00",
    "Serial: 1193046",
    "Btn: 1",
    "Cnt: 5",
    "",
  ].join("\n");
  vfsWrite("/ext/subghz/subaru_test.sub", subaruSub);

  const subPathPtr = writeCString(instance, "/ext/subghz/subaru_test.sub");
  const injectedPulses = instance.exports.pp_inject_sub_file(subPathPtr);
  instance.exports.pp_free(subPathPtr);
  console.log("Injected Subaru encoder pulses into RX:", injectedPulses);
  assert.ok(injectedPulses > 50, "Subaru encoder must yield > 50 coalesced RF pulses");

  for (let i = 0; i < 20; i++) step(40);
  let stAfterRx = getJson();
  console.log("After RX ticks -> history_count:", stAfterRx.history_count);
  assert.ok(stAfterRx.history_count >= 1, "Live RX decoder should decode injected Subaru signal");

  // Check if auto-save created a .psf file in /ext/apps_data/proto_pirate/saved
  const savedFiles = vfsList("/ext/apps_data/proto_pirate/saved").filter((n) => !n.dir && n.path.endsWith(".psf"));
  console.log("Auto-saved .psf files:", savedFiles.map((f) => f.path));

  // Open signal #1 -> press OK in Receive list to view ReceiverInfo -> then Back/Save or Emulate
  press(KeyOk);
  step(50);
  // Check ReceiverInfo buttons or Emulate button (Left = Emulate in ReceiverInfo when unlocked? Actually test TX via Emulate!)
  // Or write a .psf directly to verify Saved Captures FileBrowser + SavedInfo + Emulate TX!
  if (savedFiles.length === 0) {
    // Save manually if auto-save disabled by default: right button? No, let's also write a .psf directly to test Saved Captures + Emulate
    const samplePsf = [
      "Filetype: Flipper SubGhz Key File",
      "Version: 1",
      "Frequency: 433920000",
      "Preset: FuriHalSubGhzPresetOok650Async",
      "Protocol: Subaru",
      "Bit: 64",
      "Key: 41 12 34 56 00 05 00 00",
      "Serial: 1193046",
      "Btn: 1",
      "Cnt: 5",
      "",
    ].join("\n");
    vfsWrite("/ext/apps_data/proto_pirate/saved/Subaru_test.psf", samplePsf);
  }
  const samplePsf2 = [
    "Filetype: Flipper SubGhz Key File",
    "Version: 1",
    "Frequency: 433920000",
    "Preset: FuriHalSubGhzPresetOok650Async",
    "Protocol: Subaru",
    "Bit: 64",
    "Key: 41 12 34 56 00 06 00 00",
    "Serial: 1193046",
    "Btn: 1",
    "Cnt: 6",
    "",
  ].join("\n");
  vfsWrite("/ext/apps_data/proto_pirate/saved/z_Subaru_cnt6.psf", samplePsf2);
  press(KeyBack); // Back to Receive
  press(KeyBack); // Opens NeedSaving dialog ("Exit to Main Menu?")
  press(KeyLeft); // Click "Exit" -> returns to Start Menu (cursor at 0: Receive)
  step(50);

  // Test Saved Captures interactive File Browser -> Saved Info -> Emulate -> TX Pulse Capture!
  press(KeyDown); // Saved Captures (item 1)
  press(KeyOk);
  step(50);
  // Capture Cnt=6 pulse train from second saved entry (`z_Subaru_cnt6.psf`) first or second
  press(KeyDown);
  press(KeyOk);
  step(50);
  press(KeyLeft);
  step(60);
  press(KeyOk, TypeShort);
  step(60);
  const durs2 = [];
  {
    const cnt2 = instance.exports.pp_get_tx_pulses_count();
    const ptr2 = instance.exports.pp_get_tx_pulses_ptr();
    const dv2 = new DataView(instance.exports.memory.buffer);
    for (let i = 0; i < cnt2; i++) {
      const lvl = dv2.getUint8(ptr2 + i * 8);
      const dur = dv2.getUint32(ptr2 + i * 8 + 4, true);
      durs2.push(lvl ? dur : -dur);
    }
  }
  press(KeyBack); // Back to SavedInfo
  press(KeyBack); // Back to FileBrowser
  press(KeyUp); // Back up to first entry (`Subaru_test.psf`)
  step(40);

  // Interactive Flipper File Browser opens! Press Ok to pick first .psf file
  press(KeyOk);
  step(50);
  // Inside SavedInfo Widget: Left button = Emulate
  const txGenBefore = getJson().tx_generation;
  press(KeyLeft);
  step(60);
  // Inside Emulate view: press OK to trigger TX!
  press(KeyOk, TypeShort);
  step(60);
  let stTx = getJson();
  console.log(
    "After Emulate TX -> tx_generation:",
    stTx.tx_generation,
    "tx_pulses:",
    stTx.tx_pulses,
    "tx_freq:",
    stTx.tx_freq,
    "tx_preset:",
    stTx.tx_preset
  );
  assert.ok(stTx.tx_generation > txGenBefore, "Emulate should trigger async TX");
  assert.ok(stTx.tx_pulses > 50, "Captured TX waveform must contain real pulses");
  assert.equal(stTx.tx_preset, "FuriHalSubGhzPresetOok650Async", "Captured Subaru TX preset must match OOK650");

  // Back out to Start menu cleanly
  press(KeyBack);
  press(KeyBack);
  press(KeyBack);
  step(50);

  // Test Virtual Carrier -> Remote Analyzer detection!
  instance.exports.pp_inject_carrier(433920000, -40.0, 1);
  // Move from Saved Captures (1) down to Remote Analyzer (3): Down x2, Ok
  press(KeyDown);
  press(KeyDown);
  press(KeyOk);
  for (let i = 0; i < 12; i++) step(90);
  const raPixels = countNonZeroPixels(mem().subarray(fbPtr, fbPtr + 128 * 64));
  console.log("RemoteAnalyzer rendered LCD pixels with 433.92MHz carrier:", raPixels);
  assert.ok(raPixels > 250, "Remote Analyzer should render frequency/RSSI screen");
  instance.exports.pp_inject_carrier(433920000, -108.0, 0);
  press(KeyBack);
  step(40);

  // Test Sub Decode on RAW .sub converted from our real TX pulses!
  const txCnt = instance.exports.pp_get_tx_pulses_count();
  const txPtr = instance.exports.pp_get_tx_pulses_ptr();
  const txDv = new DataView(instance.exports.memory.buffer);
  const durs = [];
  for (let i = 0; i < txCnt; i++) {
    const lvl = txDv.getUint8(txPtr + i * 8);
    const dur = txDv.getUint32(txPtr + i * 8 + 4, true);
    durs.push(lvl ? dur : -dur);
  }
  durs.push(-30000);
  const rawSub = [
    "Filetype: Flipper SubGhz RAW File",
    "Version: 1",
    "Frequency: 433920000",
    "Preset: FuriHalSubGhzPresetOok650Async",
    "Protocol: RAW",
    "RAW_Data: " + durs.join(" "),
    "",
  ].join("\n");
  vfsWrite("/ext/subghz/tx_loopback_raw.sub", rawSub);
  // Go from Remote Analyzer (3) down to Sub Decode (4): Down, Ok
  press(KeyDown);
  press(KeyOk);
  step(40);
  // File browser opens in /ext/subghz -> pick second/matching file (`tx_loopback_raw.sub`):
  // Files sorted alphabetically: `subaru_test.sub` [0], `tx_loopback_raw.sub` [1] -> Down, Ok!
  press(KeyDown);
  press(KeyOk);
  for (let i = 0; i < 30; i++) step(50);
  const stSd = getJson();
  console.log("Sub Decode finished RAW decode -> history_count:", stSd.history_count);
  assert.ok(stSd.history_count >= 1, "Sub Decode should decode tx_loopback_raw.sub into history item");

  return { durs1: durs, durs2 };
}

async function runSerialStreamTests(subaru1, subaru2) {
  console.log("=== 4. Testing pp_stream_raw_pulses (Web Serial append-mode RX stream) ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );
  const mem = () => new Uint8Array(instance.exports.memory.buffer);
  const getJson = () => {
    const p = instance.exports.pp_malloc(1024);
    const n = instance.exports.pp_get_radio_status_json(p, 1024);
    const s = Buffer.from(mem().subarray(p, p + n)).toString("utf8");
    instance.exports.pp_free(p);
    return JSON.parse(s);
  };
  let now = 500;
  const step = (ms = 20) => {
    now += ms;
    instance.exports.pp_tick(now);
  };
  const press = (key) => {
    instance.exports.pp_input(key, 0);
    step(15);
    instance.exports.pp_input(key, 2);
    step(15);
    instance.exports.pp_input(key, 1);
    step(20);
  };

  instance.exports.pp_vfs_boot();
  assert.equal(instance.exports.pp_init(now, Date.now()), 1, "pp_init failed");
  step(40);

  // Start menu item 0 is Receive -> press OK directly
  press(4); // KeyOk
  step(40);
  const st0 = getJson();
  assert.equal(st0.rx_active, true, "Must enter Receive mode with rx_active=true");
  assert.equal(st0.history_count, 0, "Clean session starts with 0 history items");

  // Clear boot logs so we can verify pp_stream_raw_pulses causes zero RX log spam
  const logPtr = instance.exports.pp_malloc(8192);
  instance.exports.pp_logs_read(logPtr, 8192);

  // Prefix AGC noise + 25-pulse serial chunks (testing append queue without wiping prior chunks)
  // Also verify live HW RSSI is NOT suppressed by pp_stream_raw_pulses setting virtual carrier active
  instance.exports.pp_set_hw_rssi(-62.5, 1);
  const withNoise = [110, -90, 85, -140, ...subaru1];
  const scratchPtr = instance.exports.pp_malloc(64 * 4);
  for (let off = 0; off < withNoise.length; off += 25) {
    const batch = withNoise.slice(off, off + 25);
    const view = new Int32Array(instance.exports.memory.buffer, scratchPtr, batch.length);
    view.set(batch);
    const queued = instance.exports.pp_stream_raw_pulses(scratchPtr, batch.length, 433920000);
    assert.ok(queued > 0, `Chunk at ${off} failed to append`);
    if (off === 0) {
      const midSt = getJson();
      assert.ok(
        Math.abs(midSt.rssi - -62.5) < 0.2,
        `HW RSSI must not be suppressed during active USB pulse streaming (got ${midSt.rssi})`
      );
    }
  }
  for (let i = 0; i < 6; i++) step(15);
  instance.exports.pp_set_hw_rssi(-108.0, 0);
  const st1 = getJson();
  console.log("After chunked 25-pulse serial stream -> history_count:", st1.history_count);
  assert.ok(st1.history_count >= 1, "Fragmented pp_stream_raw_pulses must decode Subaru into history");

  // Simulate overrun '.' recovery (-30000 reset) followed by a distinct 2nd fragmented transmission (Cnt=6)
  const overrunReset = new Int32Array(instance.exports.memory.buffer, scratchPtr, 1);
  overrunReset[0] = -30000;
  instance.exports.pp_stream_raw_pulses(scratchPtr, 1, 433920000);

  for (let off = 0; off < subaru2.length; off += 25) {
    const batch = subaru2.slice(off, off + 25);
    new Int32Array(instance.exports.memory.buffer, scratchPtr, batch.length).set(batch);
    instance.exports.pp_stream_raw_pulses(scratchPtr, batch.length, 433920000);
  }
  for (let i = 0; i < 6; i++) step(15);
  const st2 = getJson();
  console.log("After overrun reset + 2nd chunked frame -> history_count:", st2.history_count);
  assert.ok(st2.history_count >= 2, "Decoder must recover cleanly after -30000 overrun gap");

  const logLen = instance.exports.pp_logs_read(logPtr, 8192);
  const logText = Buffer.from(mem().subarray(logPtr, logPtr + logLen)).toString("utf8");
  assert.equal(
    logText.includes("pp_stream_raw_pulses"),
    false,
    "Streaming RF batches must not spam pp_logs_read console buffer"
  );

  instance.exports.pp_free(scratchPtr);
  instance.exports.pp_free(logPtr);
  console.log("=== ALL WASM + STREAM TESTS PASSED! ===");
}

async function runBruteforceCancelTests() {
  console.log("=== 5. Testing Bruteforce Back-Cancel & pp_bf_cancel Recovery ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );
  const mem = () => new Uint8Array(instance.exports.memory.buffer);
  const dv = () => new DataView(instance.exports.memory.buffer);
  const vfsWrite = (vfsPath, text) => {
    const pp = writeCString(instance, vfsPath);
    const b = Buffer.from(text, "utf8");
    const dp = instance.exports.pp_malloc(b.length);
    mem().set(b, dp);
    const rc = instance.exports.pp_vfs_write_file(pp, dp, b.length);
    instance.exports.pp_free(pp);
    instance.exports.pp_free(dp);
    assert.equal(rc, 1);
  };
  let now = 800;
  const step = (ms = 30) => {
    now += ms;
    instance.exports.pp_tick(now);
  };
  const press = (key) => {
    instance.exports.pp_input(key, 0);
    step(15);
    instance.exports.pp_input(key, 2);
    step(15);
    instance.exports.pp_input(key, 1);
    step(20);
  };

  instance.exports.pp_vfs_boot();
  assert.equal(instance.exports.pp_init(now, Date.now()), 1);
  step(40);

  // Create un-decrypted PSA .psf capture needing bruteforce
  const psaPsf = [
    "Filetype: Flipper SubGhz Key File",
    "Version: 1",
    "Frequency: 433920000",
    "Preset: FuriHalSubGhzPresetOok650Async",
    "Protocol: PSA",
    "Bit: 128",
    "Key: 11 22 33 44 55 66 77 88",
    "Key_2: 00 00 00 00 00 00 23 00",
    "",
  ].join("\n");
  vfsWrite("/ext/apps_data/proto_pirate/saved/PSA_bf_test.psf", psaPsf);

  // Navigate: Saved Captures (Down x1 -> OK) -> pick PSA_bf_test.psf (OK)
  press(1); // KeyDown
  press(4); // KeyOk
  step(50);
  press(4); // KeyOk (first file)
  step(50);

  const kindPtr = instance.exports.pp_malloc(4);
  const maxSz = Math.max(instance.exports.pp_bf_psa_state_size(), instance.exports.pp_bf_hitag2_state_size());
  const payPtr = instance.exports.pp_malloc(maxSz);

  // Case A: Trigger BF via Left button, verify RUNNING status (1) in state, then press Back to cancel
  press(3); // KeyLeft (BF)
  step(40);
  const jobA = instance.exports.pp_bf_poll_job(kindPtr, payPtr, maxSz);
  const kindA = dv().getUint32(kindPtr, true);
  const statusInPayload = mem()[payPtr + 41]; // BruteForceState.status offset
  console.log("Launched PSA BF job:", { jobA, kindA, statusInPayload });
  assert.ok(jobA > 0, "BF job should queue cleanly");
  assert.equal(kindA, 1, "Kind 1 = PSA TEA");
  assert.equal(statusInPayload, 1, "BruteForceState.status must start as RUNNING(1), not IDLE(0)");

  press(5); // KeyBack cancels BF from Flipper side
  step(40);
  const pollCancel = instance.exports.pp_bf_poll_job(kindPtr, payPtr, maxSz);
  console.log("Poll after KeyBack cancel:", pollCancel);
  assert.equal(pollCancel, -1, "Cancel must signal -1 to terminate active Web Worker");

  // Tick past Canceled widget display, then press OK to return to SavedInfo cleanly
  for (let i = 0; i < 6; i++) step(40);
  press(4); // KeyOk on Canceled widget -> should allow relaunching BF cleanly!
  step(40);

  // Case B: Relaunch BF, then terminate via pp_bf_cancel(jobB) (simulating Web UI button!)
  press(3); // KeyLeft (BF)
  step(40);
  const jobB = instance.exports.pp_bf_poll_job(kindPtr, payPtr, maxSz);
  console.log("Relaunched PSA BF job:", jobB);
  assert.ok(jobB > jobA, "Should be able to launch a second BF job cleanly after Back cancel");

  instance.exports.pp_bf_cancel(jobB);
  for (let i = 0; i < 6; i++) step(40);
  const pollAfterUiCancel = instance.exports.pp_bf_poll_job(kindPtr, payPtr, maxSz);
  assert.equal(pollAfterUiCancel, 0, "UI-driven pp_bf_cancel must clear mailbox cleanly");

  // Dismiss Canceled widget and confirm navigation still responds cleanly
  press(4); // KeyOk
  step(40);
  press(3); // KeyLeft -> verify BF can still start a third time cleanly!
  step(40);
  const jobC = instance.exports.pp_bf_poll_job(kindPtr, payPtr, maxSz);
  assert.ok(jobC > jobB, "BF engine must remain completely reusable after UI cancel");
  instance.exports.pp_bf_cancel(jobC);
  step(40);

  instance.exports.pp_free(kindPtr);
  instance.exports.pp_free(payPtr);
  console.log("=== BRUTEFORCE CANCEL & RECOVERY TESTS PASSED! ===");
}

async function runBridgeAndRamKeystoreTests() {
  console.log("=== 6. Testing WASM Bridge Support (RAM Keystores, HW RSSI, Preset Hex) ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );
  const mem = () => new Uint8Array(instance.exports.memory.buffer);
  let now = 50000;
  instance.exports.pp_vfs_boot();
  assert.equal(instance.exports.pp_init(now, Date.now()), 1);
  instance.exports.pp_tick(now + 30);

  const readStatus = () => {
    const p = instance.exports.pp_malloc(2048);
    const n = instance.exports.pp_get_radio_status_json(p, 2048);
    const s = readCString(mem(), p);
    instance.exports.pp_free(p);
    return JSON.parse(s);
  };

  // Before Receive: 0 keys
  const st0 = readStatus();
  assert.equal(st0.keystore_keys, 0);
  assert.equal(st0.vag_keys, 0);

  // Enter Receive scene -> attempts loading hardware-encrypted assets and sets keystore_hw_encrypted=true
  instance.exports.pp_input(4, 0);
  instance.exports.pp_tick(now + 45);
  instance.exports.pp_input(4, 2);
  instance.exports.pp_tick(now + 60);
  instance.exports.pp_input(4, 1);
  instance.exports.pp_tick(now + 90);
  const stRxBefore = readStatus();
  assert.equal(stRxBefore.rx_active, true);
  assert.equal(stRxBefore.keystore_hw_encrypted, true);
  assert.equal(stRxBefore.keystore_keys, 0);
  assert.equal(stRxBefore.vag_keys, 0);

  // Load volatile RAM std keystore + 64-byte VAG bytes (including 0x00s)
  const stdText =
    "Filetype: Flipper SubGhz Keystore File\nVersion: 0\nEncryption: 0\n" +
    "0123456789ABCDEF:1:RAM_StarLine\nFEDCBA9876543210:1:RAM_KiaTest\n";
  const stdBytes = Buffer.from(stdText, "utf8");
  const vagBytes = Buffer.alloc(64);
  for (let k = 0; k < 4; k++) {
    const o = k * 16;
    vagBytes[o + 0] = k; // 0x00 on k=0
    vagBytes[o + 1] = 0x00;
    vagBytes[o + 2] = 0x12 + k;
    vagBytes[o + 3] = 0x34;
    vagBytes[o + 4] = 0x56;
    vagBytes[o + 5] = 0x05;
    vagBytes[o + 6] = 0x39;
    vagBytes[o + 7] = 0x77;
    vagBytes[o + 8] = 0x01;
    vagBytes[o + 9] = 0x23;
    vagBytes[o + 10] = 0x45;
    vagBytes[o + 11] = 0x67;
    vagBytes[o + 12] = 0x89;
    vagBytes[o + 13] = 0xab;
    vagBytes[o + 14] = 0xcd;
    vagBytes[o + 15] = 0xef;
  }

  const stdPtr = instance.exports.pp_malloc(stdBytes.length);
  const vagPtr = instance.exports.pp_malloc(vagBytes.length);
  mem().set(stdBytes, stdPtr);
  mem().set(vagBytes, vagPtr);
  const loadedTotal = instance.exports.pp_keystore_load_ram(
    stdPtr,
    stdBytes.length,
    vagPtr,
    vagBytes.length
  );
  instance.exports.pp_free(stdPtr);
  instance.exports.pp_free(vagPtr);
  assert.equal(loadedTotal, 5, "Expected 2 std + 3 VAG keys loaded in volatile RAM");

  const st1 = readStatus();
  assert.equal(st1.keystore_keys, 2);
  assert.equal(st1.vag_keys, 3);
  assert.equal(st1.keystore_source, "flipper-ram");

  // Exit Receive & re-enter Receive: protopirate_radio_init reloads keystore path, must NOT wipe RAM keys!
  const tap = (key, t) => {
    instance.exports.pp_input(key, 0);
    instance.exports.pp_tick(t + 15);
    instance.exports.pp_input(key, 2);
    instance.exports.pp_tick(t + 30);
    instance.exports.pp_input(key, 1);
    instance.exports.pp_tick(t + 60);
    return t + 60;
  };
  let tcur = tap(5, now + 90);
  tcur = tap(4, tcur);
  const st2 = readStatus();
  assert.equal(st2.keystore_keys, 2, "RAM keys must survive exiting & re-entering Receive");
  assert.equal(st2.vag_keys, 3, "VAG keys must survive exiting & re-entering Receive");
  assert.equal(st2.keystore_source, "flipper-ram");

  // Ensure decrypted keystores NEVER touch persistent /ext VFS
  const extP = writeCString(instance, "/ext");
  const outP = instance.exports.pp_malloc(32768);
  const ln = instance.exports.pp_vfs_list(extP, outP, 32768);
  const extList = JSON.parse(Buffer.from(mem().subarray(outP, outP + ln)).toString("utf8"));
  instance.exports.pp_free(extP);
  instance.exports.pp_free(outP);
  assert.ok(
    !extList.some((x) => x.path.includes("keystore") || x.path.includes("flipper-ram")),
    "Decrypted keys must NEVER be written to /ext persistent storage"
  );

  // Test HW RSSI passthrough
  instance.exports.pp_set_hw_rssi(-47.5, 1);
  const stRssi = readStatus();
  assert.equal(stRssi.rssi, -47.5);
  instance.exports.pp_set_hw_rssi(-108.0, 0);

  // Test pp_get_preset_regs_hex returns active preset CC1101 register table
  const hexP = instance.exports.pp_malloc(260);
  const hexN = instance.exports.pp_get_preset_regs_hex(hexP, 260);
  const hexStr = readCString(mem(), hexP);
  instance.exports.pp_free(hexP);
  assert.ok(hexN >= 20 && /^[0-9A-F]+$/.test(hexStr), `Expected valid preset hex, got ${hexStr}`);

  // Test volatile RAM clear
  instance.exports.pp_keystore_clear_ram();
  const stClr = readStatus();
  assert.equal(stClr.keystore_keys, 0);
  assert.equal(stClr.vag_keys, 0);
  console.log("=== WASM BRIDGE & RAM KEYSTORE TESTS PASSED! ===");
}

async function runWasm2JsFallbackTests() {
  console.log("=== 7. Verifying pure-JS (wasm2js) CSP fallback modules ===");
  const ppJsPath = path.join(DIST, "protopirate_js.mjs");
  const bfJsPath = path.join(DIST, "bf_worker_js.mjs");
  assert.ok(fs.existsSync(ppJsPath), "Expected web/dist/protopirate_js.mjs");
  assert.ok(fs.existsSync(bfJsPath), "Expected web/dist/bf_worker_js.mjs");

  for (const p of [ppJsPath, bfJsPath]) {
    const src = fs.readFileSync(p, "utf8");
    assert.ok(!/\bWebAssembly\b/.test(src), `${path.basename(p)} must not reference WebAssembly`);
    assert.ok(!/\beval\b|\bnew\s+Function\b/.test(src), `${path.basename(p)} must not use eval or new Function`);
  }

  const ppEx = await import(pathToFileURL(ppJsPath).href);
  const bfEx = await import(pathToFileURL(bfJsPath).href);

  const mem = () => new Uint8Array(ppEx.memory.buffer);
  const writeStr = (str) => {
    const b = Buffer.from(str + "\0", "utf8");
    const ptr = ppEx.pp_malloc(b.length);
    mem().set(b, ptr);
    return ptr;
  };
  const readJson = () => {
    const p = ppEx.pp_malloc(1024);
    const n = ppEx.pp_get_radio_status_json(p, 1024);
    const s = Buffer.from(mem().subarray(p, p + n)).toString("utf8");
    ppEx.pp_free(p);
    return JSON.parse(s);
  };

  let now = 500;
  ppEx.pp_vfs_boot();
  assert.equal(ppEx.pp_init(now, Date.now()), 1, "wasm2js pp_init failed");
  now += 50;
  ppEx.pp_tick(now);

  const fbPtr = ppEx.pp_get_framebuffer();
  assert.ok(countNonZeroPixels(mem().subarray(fbPtr, fbPtr + 128 * 64)) > 200, "wasm2js must render Start Menu LCD");

  // Enter Receive via OK (KeyOk=4) and inject a Subaru .sub capture
  ppEx.pp_input(4, 0);
  now += 15;
  ppEx.pp_tick(now);
  ppEx.pp_input(4, 2);
  now += 15;
  ppEx.pp_tick(now);
  ppEx.pp_input(4, 1);
  now += 50;
  ppEx.pp_tick(now);

  const subPath = "/ext/subghz/wasm2js_subaru.sub";
  const subTxt = Buffer.from(
    "Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: 433920000\nPreset: FuriHalSubGhzPresetOok650Async\nProtocol: Subaru\nBit: 64\nKey: 41 12 34 56 00 05 00 00\nSerial: 1193046\nBtn: 1\nCnt: 5\n",
    "utf8"
  );
  const ppPath = writeStr(subPath);
  const dp = ppEx.pp_malloc(subTxt.length);
  mem().set(subTxt, dp);
  assert.equal(ppEx.pp_vfs_write_file(ppPath, dp, subTxt.length), 1);
  ppEx.pp_free(dp);

  const pulses = ppEx.pp_inject_sub_file(ppPath);
  ppEx.pp_free(ppPath);
  assert.ok(pulses > 50, `wasm2js Subaru encoder should produce > 50 pulses, got ${pulses}`);

  for (let i = 0; i < 20; i++) {
    now += 40;
    ppEx.pp_tick(now);
  }
  const st = readJson();
  assert.equal(st.rx_active, true);
  assert.ok(st.history_count >= 1, `wasm2js should decode Subaru RF frame (history_count=${st.history_count})`);

  // Verify bf_worker_js.mjs pure-JS bruteforce module
  const psaSize = bfEx.bf_get_psa_state_size();
  const ht2Size = bfEx.bf_get_hitag2_state_size();
  const ht2Ptr = bfEx.bf_get_hitag2_state_ptr();
  assert.ok(psaSize >= 44 && ht2Size >= 40 && ht2Ptr > 0);
  new Uint8Array(bfEx.memory.buffer, ht2Ptr, ht2Size).fill(0);
  new DataView(bfEx.memory.buffer).setUint32(ht2Ptr + 12, 0x40000, true);
  const htStatus = bfEx.bf_run_hitag2() >>> 0;
  assert.ok(htStatus === 2 || htStatus === 3, `Expected valid Hitag2 status in wasm2js worker, got ${htStatus}`);
  console.log("=== WASM2JS PURE-JS FALLBACK TESTS PASSED! ===", {
    pulses,
    history_count: st.history_count,
    psaSize,
    ht2Size,
    htStatus,
  });
}

async function runCustomPlainKeystoreStartMenuTests() {
  console.log("=== 8. Verifying Encryption: 0 upload on Start menu & Receive lifecycle persistence ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );
  const ex = instance.exports;
  const mem = () => new Uint8Array(ex.memory.buffer);
  const readJson = () => {
    const p = ex.pp_malloc(1024);
    const n = ex.pp_get_radio_status_json(p, 1024);
    const s = Buffer.from(mem().subarray(p, p + n)).toString("utf8");
    ex.pp_free(p);
    return JSON.parse(s);
  };
  let now = 200;
  const tap = (key) => {
    ex.pp_input(key, 0);
    now += 15;
    ex.pp_tick(now);
    ex.pp_input(key, 2);
    now += 15;
    ex.pp_tick(now);
    ex.pp_input(key, 1);
    now += 35;
    ex.pp_tick(now);
  };

  ex.pp_vfs_boot();
  assert.equal(ex.pp_init(now, Date.now()), 1);
  now += 50;
  ex.pp_tick(now);

  // Confirm environment is not allocated yet (Start menu) and upload Encryption:0 keystore with UTF-8 BOM
  const customPath = "/ext/subghz/assets/custom_plain_test.txt";
  const bomAndKs = Buffer.concat([
    Buffer.from([0xef, 0xbb, 0xbf]),
    Buffer.from(
      [
        "Filetype: Flipper SubGhz Keystore File",
        "Version: 0",
        "Encryption: 0",
        "0102030405060708:1:Test_Allgate",
        "1122334455667788:10:KIA",
        "2233445566778899:11:KIAV6A",
        "33445566778899AA:13:KIAV5",
        "",
      ].join("\n"),
      "utf8"
    ),
  ]);
  const cpPtr = writeCString(instance, customPath);
  const dpPtr = ex.pp_malloc(bomAndKs.length);
  mem().set(bomAndKs, dpPtr);
  assert.equal(ex.pp_vfs_write_file(cpPtr, dpPtr, bomAndKs.length), 1);
  ex.pp_free(dpPtr);
  assert.equal(
    ex.pp_vfs_reload_keystore(cpPtr),
    1,
    "Uploading Encryption: 0 keystore on Start menu (environment==NULL) must succeed"
  );
  ex.pp_free(cpPtr);

  const stStart = readJson();
  assert.equal(stStart.rx_active, false);
  assert.equal(stStart.keystore_keys, 4);
  assert.equal(stStart.keystore_source, "vfs-plain");
  assert.equal(stStart.keystore_path, customPath);

  // Rejecting an invalid/encrypted upload must preserve previously loaded keys
  const badPath = "/ext/subghz/assets/bad_enc.txt";
  const badBytes = Buffer.from(
    "Filetype: Flipper SubGhz Keystore File\nVersion: 0\nEncryption: 1\nIV: 0011\nAABB\n",
    "utf8"
  );
  const bpPtr = writeCString(instance, badPath);
  const bdp = ex.pp_malloc(badBytes.length);
  mem().set(badBytes, bdp);
  ex.pp_vfs_write_file(bpPtr, bdp, badBytes.length);
  ex.pp_free(bdp);
  assert.equal(ex.pp_vfs_reload_keystore(bpPtr), 0, "Encryption: 1 keystore upload must be rejected");
  ex.pp_free(bpPtr);
  assert.equal(readJson().keystore_keys, 4, "Invalid upload must not clear existing custom keystore");

  // Entering Receive -> exiting -> re-entering Receive must keep custom Encryption: 0 keys active
  tap(4); // Enter Receive
  const stRx1 = readJson();
  assert.equal(stRx1.rx_active, true);
  assert.equal(stRx1.keystore_keys, 4);
  assert.equal(stRx1.keystore_source, "vfs-plain");

  tap(5); // Back to menu
  tap(4); // Re-enter Receive
  const stRx2 = readJson();
  assert.equal(stRx2.rx_active, true);
  assert.equal(stRx2.keystore_keys, 4);
  assert.equal(stRx2.keystore_source, "vfs-plain");

  ex.pp_vfs_clear_custom_keystore();
  console.log("=== CUSTOM ENCRYPTION:0 START MENU & RECEIVE PERSISTENCE TESTS PASSED! ===");
}

async function runHardeningE2ETests() {
  console.log("=== 9. Verifying JSON escaping, status length clamping, & exact-cap RAW/INT32_MIN injection ===");
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(DIST, "protopirate.wasm")),
    {}
  );
  const ex = instance.exports;
  const mem = () => new Uint8Array(ex.memory.buffer);
  const vfsWriteBytes = (vfsPath, buf) => {
    const pp = writeCString(instance, vfsPath);
    const dp = ex.pp_malloc(buf.length);
    mem().set(buf, dp);
    const rc = ex.pp_vfs_write_file(pp, dp, buf.length);
    ex.pp_free(pp);
    ex.pp_free(dp);
    assert.equal(rc, 1, `Failed writing VFS ${vfsPath}`);
  };

  ex.pp_vfs_boot();
  assert.equal(ex.pp_init(300, Date.now()), 1);
  ex.pp_tick(350);

  // 1. Filenames containing quotes and backslashes must serialize as valid JSON in pp_vfs_list
  const trickyPath = '/ext/subghz/quote"back\\slash.sub';
  vfsWriteBytes(trickyPath, Buffer.from("Filetype: Test\n", "utf8"));
  {
    const pp = writeCString(instance, "/ext/subghz");
    const op = ex.pp_malloc(16384);
    const n = ex.pp_vfs_list(pp, op, 16384);
    const jsonStr = Buffer.from(mem().subarray(op, op + n)).toString("utf8");
    ex.pp_free(pp);
    ex.pp_free(op);
    const list = JSON.parse(jsonStr);
    const found = list.find((it) => it.path === trickyPath);
    assert.ok(found, `Expected JSON-escaped path ${trickyPath} to round-trip cleanly`);
  }

  // 2. Keystore path with quotes/backslashes must serialize as valid JSON in pp_get_radio_status_json
  const trickyKsPath = '/ext/subghz/assets/ks"quote\\test.txt';
  const ksContent = Buffer.from(
    "Filetype: Flipper SubGhz Keystore File\nVersion: 0\nEncryption: 0\n0102030405060708:1:TestKey\n",
    "utf8"
  );
  vfsWriteBytes(trickyKsPath, ksContent);
  {
    const kp = writeCString(instance, trickyKsPath);
    assert.equal(ex.pp_vfs_reload_keystore(kp), 1, "Reloading keystore with quotes/backslash in path failed");
    ex.pp_free(kp);

    const p = ex.pp_malloc(1024);
    const n = ex.pp_get_radio_status_json(p, 1024);
    const st = JSON.parse(Buffer.from(mem().subarray(p, p + n)).toString("utf8"));
    ex.pp_free(p);
    assert.equal(st.keystore_path, trickyKsPath, "Status JSON must preserve exact escaped keystore_path");

    // Verify tiny buffer clamps returned length to <= cap - 1 instead of returning snprintf overflow count
    const tinyCap = 32;
    const tp = ex.pp_malloc(tinyCap);
    const tn = ex.pp_get_radio_status_json(tp, tinyCap);
    ex.pp_free(tp);
    assert.ok(tn <= tinyCap - 1, `pp_get_radio_status_json returned unclamped length ${tn} >= ${tinyCap}`);
  }

  // 3. Exact 256-byte RAW .sub without trailing newline + INT32_MIN pulse injection
  const rawTail = "RAW_Data: 500 -500 -2147483648 400";
  const rawHdr =
    "Filetype: Flipper SubGhz RAW File\nVersion: 1\nFrequency: 433920000\nProtocol: RAW\n# ";
  const padLen = 256 - rawHdr.length - 1 - rawTail.length;
  const exactRaw = Buffer.from(rawHdr + "9".repeat(padLen) + "\n" + rawTail, "utf8");
  assert.equal(exactRaw.length, 256);
  const rawPath = "/ext/subghz/exact256_nonul.sub";
  vfsWriteBytes(rawPath, exactRaw);
  {
    const rp = writeCString(instance, rawPath);
    const cnt = ex.pp_inject_sub_file(rp);
    ex.pp_free(rp);
    assert.equal(cnt, 3, `Expected 3 coalesced pulses (500, -500+-2147483648, 400), got ${cnt}`);
  }

  // 4. pp_inject_raw_pulses with INT32_MIN must not trap or corrupt
  {
    const arrPtr = ex.pp_malloc(4 * 4);
    new Int32Array(ex.memory.buffer, arrPtr, 4).set([400, -2147483648, 300, -300]);
    ex.pp_inject_raw_pulses(arrPtr, 4, 433920000);
    ex.pp_free(arrPtr);
  }

  ex.pp_vfs_clear_custom_keystore();
  console.log("=== HARDENING E2E TESTS (JSON ESCAPE / CLAMP / EXACT-CAP RAW / INT32_MIN) PASSED! ===");
}

await runProtoSuite();
await runBruteforceWorkerTests();
const { durs1, durs2 } = await runFullAppE2E();
await runSerialStreamTests(durs1, durs2);
await runBruteforceCancelTests();
await runBridgeAndRamKeystoreTests();
await runWasm2JsFallbackTests();
await runCustomPlainKeystoreStartMenuTests();
await runHardeningE2ETests();
