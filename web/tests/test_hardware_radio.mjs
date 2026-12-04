import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import {
  getBridgeFapVariantById,
} from "../dist/flipper_serial.js";
import {
  DEFAULT_RADIO_CAPABILITIES,
  FlipperSerialRadioBackend,
  HardwareRadioManager,
  createNormalizedRadioState,
  normalizeCapabilities,
} from "../dist/hardware_radio.js";
import { FakeFlipperSerialPort } from "./test_web_serial.mjs";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const distDir = path.resolve(__dirname, "../dist");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

class FakeMockSdrBackend {
  constructor() {
    this.id = "mock-sdr";
    this.label = "Mock WebUSB SDR";
    this.shortLabel = "Mock SDR";
    this.connectLabel = "Connect Mock SDR USB";
    this.disconnectLabel = "Disconnect Mock SDR";

    this._cbs = {
      onState: () => {},
      onPulses: () => {},
      onRssi: () => {},
      onLog: () => {},
      onDeviceInfo: () => {},
    };
    this.connected = false;
    this.mode = "idle";
    this.rxFreq = 433920000;
    this.pulseCount = 0;
    this.overrunCount = 0;
    this.lastRssi = -108.0;
    this.lastPresetLabel = "";
    this.retuneHistory = [];
    this.txCalls = 0;
  }

  isSupported() {
    return true;
  }

  setCallbacks(cbs = {}) {
    Object.assign(this._cbs, cbs);
  }

  getCapabilities() {
    return normalizeCapabilities({
      rx: true,
      tx: false,
      retuneFast: true,
      fmModulation: true,
      customPreset: false,
      rssi: true,
      externalAntenna: false,
      keystoreEnclave: false,
      bridge: false,
      presets: ["AM270", "AM650", "FM238", "FM12K", "FM476"],
      freqRangeHz: { min: 1000000, max: 6000000000 },
    });
  }

  isRxActive() {
    return this.mode === "rx_sdr";
  }

  getState() {
    return createNormalizedRadioState(this.id, this.label, {
      supported: true,
      connected: this.connected,
      mode: this.mode,
      deviceName: this.connected ? "Mock SDR One (rev9)" : "—",
      firmwareLabel: this.connected ? "2024.02.1" : "",
      detailLabel: this.connected ? "WebUSB Streaming Ready" : "—",
      rxFreq: this.rxFreq,
      pulseCount: this.pulseCount,
      overrunCount: this.overrunCount,
      lastRssi: this.lastRssi,
      lastPresetLabel: this.lastPresetLabel,
      capabilities: this.getCapabilities(),
    });
  }

  async connect() {
    this.connected = true;
    this.mode = "idle";
    this._cbs.onDeviceInfo({ board: "MockSDR" }, this);
    this._cbs.onState(this.getState());
  }

  async disconnect() {
    this.connected = false;
    this.mode = "idle";
    this._cbs.onState(this.getState());
  }

  async startRx(freqHz, opts = {}) {
    this.rxFreq = Number(freqHz || 433920000);
    this.mode = "rx_sdr";
    this.lastPresetLabel = opts.customPreset || "AM650";
    this._cbs.onState(this.getState());
  }

  async retuneRx(freqHz) {
    this.rxFreq = Number(freqHz);
    this.retuneHistory.push(this.rxFreq);
    this._cbs.onState(this.getState());
  }

  async stopRx() {
    this.mode = "idle";
    this._cbs.onState(this.getState());
  }

  async transmitSub() {
    this.txCalls++;
  }

  emitMockRssi(dbm) {
    this.lastRssi = dbm;
    this._cbs.onRssi(dbm, this);
  }

  emitMockPulses(arr, freqHz) {
    this.pulseCount += arr.length;
    this._cbs.onPulses(new Int32Array(arr), freqHz || this.rxFreq, this);
  }
}

async function runNormalizationAndGuardTests() {
  console.log("=== Testing Radio Capabilities Normalization & Manager Guards ===");
  assert.equal(Object.isFrozen(DEFAULT_RADIO_CAPABILITIES), true);

  const customCaps = normalizeCapabilities({ tx: true, retuneFast: true, presets: ["AM650", "FM476"] });
  assert.equal(customCaps.rx, true);
  assert.equal(customCaps.tx, true);
  assert.equal(customCaps.retuneFast, true);
  assert.equal(customCaps.keystoreEnclave, false);
  assert.deepEqual(customCaps.presets, ["AM650", "FM476"]);
  customCaps.presets.push("MUTATED");
  assert.deepEqual(DEFAULT_RADIO_CAPABILITIES.presets, ["AM270", "AM650"]);

  const nState = createNormalizedRadioState("test-id", "Test Radio", {
    supported: true,
    connected: true,
    mode: "rx_sdr",
    rxFreq: 315000000,
    lastRssi: -64.5,
  });
  assert.equal(nState.backendId, "test-id");
  assert.equal(nState.rxFreq, 315000000);
  assert.equal(nState.lastRssi, -64.5);
  assert.equal(nState.capabilities.rx, true);

  const emptyMgr = new HardwareRadioManager();
  assert.equal(emptyMgr.getActiveBackend(), null);
  assert.equal(emptyMgr.isConnected(), false);
  assert.equal(emptyMgr.isRxActive(), false);
  assert.equal(emptyMgr.hasCapability("tx"), false);
  assert.deepEqual(emptyMgr.getWarnings({}), []);
  assert.throws(() => emptyMgr.registerBackend({}), /non-empty id/i);
  await assert.rejects(() => emptyMgr.connect(), /No active hardware radio backend/i);
  await assert.rejects(() => emptyMgr.startRx(433920000), /No active hardware radio backend/i);
  await assert.rejects(() => emptyMgr.retuneRx(315000000), /No active hardware radio backend/i);
  await assert.rejects(() => emptyMgr.transmitSub({}), /No active hardware radio backend/i);
  await assert.rejects(() => emptyMgr.selectBackend("missing"), /Unknown hardware radio backend/i);
}

async function runFlipperBackendIntegrationTests() {
  console.log("=== Testing FlipperSerialRadioBackend + HardwareRadioManager ===");
  const pulseLog = [];
  const rssiLog = [];
  const stateLog = [];

  const mgr = new HardwareRadioManager({
    onPulses: (arr, freq, src) => pulseLog.push({ arr: Array.from(arr), freq, srcId: src.id }),
    onRssi: (dbm, src) => rssiLog.push({ dbm, srcId: src.id }),
    onState: (st) => stateLog.push(st),
  });

  const flipper = new FlipperSerialRadioBackend();
  mgr.registerBackend(flipper);

  // Disconnected baseline capabilities
  assert.equal(mgr.isConnected(), false);
  assert.equal(mgr.hasCapability("rx"), true);
  assert.equal(mgr.hasCapability("tx"), true);
  assert.equal(mgr.hasCapability("bridge"), true);
  assert.equal(mgr.hasCapability("externalAntenna"), true);
  assert.equal(mgr.hasCapability("keystoreEnclave"), true);
  assert.equal(mgr.hasCapability("retuneFast"), false);
  assert.equal(mgr.hasCapability("fmModulation"), false);

  const port = new FakeFlipperSerialPort();
  await mgr.connect(port);
  assert.equal(mgr.isConnected(), true);
  let st = mgr.getState();
  assert.match(st.deviceName, /ProtoTestFlipper/);
  assert.match(st.detailLabel, /CLI Legacy/);

  // Legacy CLI resolveRxOptions & warnings
  const legacyOpts = mgr.resolveRxOptions({
    telemetryPreset: "FM476",
    selectedPreset: "AUTO",
    extDevice: true,
  });
  assert.deepEqual(legacyOpts, { extDevice: true, customPreset: "", customPresetHex: "" });

  const legacyWarnings = mgr.getWarnings({
    autoRx: true,
    rxActive: true,
    radioPreset: "FM476",
    radioHopping: true,
    selectedPresetOpt: "AUTO",
    resolvedOpts: legacyOpts,
  });
  assert.equal(legacyWarnings.length, 2, "Must warn on Legacy CLI hopping and FM preset");
  assert.match(legacyWarnings[0], /Hopping active/i);
  assert.match(legacyWarnings[1], /captures AM only/i);

  // Telemetry sync under Legacy CLI
  let act = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 433920000, hopping: 0, preset: "AM650" },
    { prevRxActive: false, prevFreq: 0, prevHopping: false, prevPreset: "", rxOpts: legacyOpts }
  );
  assert.equal(act, "startRx");
  await sleep(50);
  assert.equal(mgr.isRxActive(), true);
  assert.ok(port.commandLog.includes("subghz rx_raw 433920000"));

  // Under Legacy CLI, hopping freq change must NOT call retuneFast
  act = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 315000000, hopping: 1, preset: "AM650" },
    { prevRxActive: true, prevFreq: 433920000, prevHopping: true, prevPreset: "AM650", rxOpts: legacyOpts }
  );
  assert.equal(act, "none");

  act = mgr.syncWithTelemetry(
    { rx_active: 0, frequency: 315000000, hopping: 0, preset: "AM650" },
    { prevRxActive: true, prevFreq: 433920000, prevHopping: false, prevPreset: "AM650", rxOpts: legacyOpts }
  );
  assert.equal(act, "stopRx");
  await sleep(30);
  assert.equal(mgr.isRxActive(), false);

  // Install & start real OFW Bridge .fap -> capabilities must unlock dynamically
  const ofwBytes = new Uint8Array(fs.readFileSync(path.resolve(distDir, getBridgeFapVariantById("ofw_api88").file)));
  const launchRes = await flipper.installAndLaunchBridge({ bytes: ofwBytes, variant: "ofw_api88" });
  assert.equal(launchRes.bridgeVersion, 2);

  assert.equal(mgr.hasCapability("retuneFast"), true);
  assert.equal(mgr.hasCapability("fmModulation"), true);
  assert.equal(mgr.hasCapability("customPreset"), true);
  assert.equal(mgr.hasCapability("rssi"), true);
  assert.ok(mgr.getCapabilities().presets.includes("CUSTOM"));

  st = mgr.getState();
  assert.equal(st.bridgeActive, true);
  assert.match(st.detailLabel, /^Bridge v2 ON/);

  // resolveRxOptions with Bridge active
  assert.deepEqual(
    mgr.resolveRxOptions({ telemetryPreset: "FM12K", selectedPreset: "AUTO", extDevice: false }),
    { extDevice: false, customPreset: "FM12K", customPresetHex: "" }
  );
  const customRes = mgr.resolveRxOptions({
    telemetryPreset: "SubaruCustom",
    selectedPreset: "AUTO",
    extDevice: true,
    getCustomPresetHex: () => "020D03470B081065111D00",
  });
  assert.equal(customRes.customPreset, "CUSTOM");
  assert.equal(customRes.customPresetHex, "020D03470B081065111D00");

  const customEnumRes = mgr.resolveRxOptions({
    telemetryPreset: "FuriHalSubGhzPresetCustom",
    selectedPreset: "AUTO",
    extDevice: false,
    getCustomPresetHex: () => "020D03470B081065111D00",
  });
  assert.equal(customEnumRes.customPreset, "CUSTOM");
  assert.equal(customEnumRes.customPresetHex, "020D03470B081065111D00");

  // Bridge warning when user forces Legacy AM "" while FM preset is active
  const forcedLegacyWarn = mgr.getWarnings({
    autoRx: true,
    rxActive: true,
    radioPreset: "FM238",
    selectedPresetOpt: "",
    resolvedOpts: { extDevice: false, customPreset: "", customPresetHex: "" },
  });
  assert.equal(forcedLegacyWarn.length, 1);
  assert.match(forcedLegacyWarn[0], /Legacy CLI Standard AM.*forced/i);

  // Bridge syncWithTelemetry: startRx -> presetSwitchRx -> Hopper retuneRx -> TX forward
  const rxOptsFm = { extDevice: false, customPreset: "FM476", customPresetHex: "" };
  act = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 433920000, hopping: 0, preset: "FM476" },
    { prevRxActive: false, prevFreq: 0, prevHopping: false, prevPreset: "", rxOpts: rxOptsFm }
  );
  assert.equal(act, "startRx");
  await sleep(30);
  assert.equal(mgr.isRxActive(), true);
  assert.equal(mgr.getState().mode, "rx_bridge");

  act = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 433920000, hopping: 1, preset: "AM650" },
    {
      prevRxActive: true,
      prevFreq: 433920000,
      prevHopping: 0,
      prevPreset: "FM476",
      rxOpts: { extDevice: false, customPreset: "AM650", customPresetHex: "" },
    }
  );
  assert.equal(act, "presetSwitchRx");
  await sleep(30);

  act = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 315000000, hopping: 1, preset: "AM650" },
    {
      prevRxActive: true,
      prevFreq: 433920000,
      prevHopping: true,
      prevPreset: "AM650",
      rxOpts: { extDevice: false, customPreset: "AM650", customPresetHex: "" },
    }
  );
  assert.equal(act, "retuneRx");
  await sleep(30);
  assert.equal(port.bridgeFreq, 315000000);

  // Interleaved RSSI + Pulse reception routed cleanly through HardwareRadioManager
  port.emitSerialText("R -585\r\nP 420 -420 . 840 -420\r\n");
  await sleep(75);
  assert.ok(rssiLog.some((e) => e.dbm === -58.5 && e.srcId === "flipper-serial"));
  assert.ok(pulseLog.some((p) => p.srcId === "flipper-serial" && p.arr[0] === 420 && p.arr[1] === -420));

  // TX forward callback + transmitSub over Bridge
  let txForwarded = 0;
  mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 315000000, hopping: 1, preset: "AM650" },
    {
      prevRxActive: true,
      prevFreq: 315000000,
      prevHopping: true,
      prevPreset: "AM650",
      txChanged: true,
      autoTx: true,
      onTxForward: () => {
        txForwarded++;
      },
    }
  );
  assert.equal(txForwarded, 1);

  await mgr.transmitSub({
    freqHz: 315000000,
    presetName: "AM650",
    levels: [1, 0, 1, 0],
    durs: [400, 400, 800, 400],
    repeat: 2,
    extDevice: false,
  });
  assert.equal(port.txHistory.length, 1);
  assert.equal(port.txHistory[0].freq, 315000000);

  await mgr.disconnect();
  assert.equal(mgr.isConnected(), false);
}

async function runMultiBackendSwitchingTests() {
  console.log("=== Testing Multi-Backend Switching, Isolation & Capability Gating ===");
  const pulses = [];
  const rssis = [];
  const states = [];

  const mgr = new HardwareRadioManager({
    onPulses: (arr, freq, src) => pulses.push({ len: arr.length, freq, id: src.id }),
    onRssi: (dbm, src) => rssis.push({ dbm, id: src.id }),
    onState: (st) => states.push(st),
  });

  const flipper = new FlipperSerialRadioBackend();
  const sdr = new FakeMockSdrBackend();
  mgr.registerBackend(flipper);
  mgr.registerBackend(sdr);

  const backends = mgr.listBackends();
  assert.deepEqual(
    backends.map((b) => b.id),
    ["flipper-serial", "mock-sdr"]
  );
  assert.equal(mgr.getActiveBackend().id, "flipper-serial");

  // Connect Flipper & start RX before switching away
  const port = new FakeFlipperSerialPort();
  await mgr.connect(port);
  await mgr.startRx(433920000, {});
  assert.equal(flipper.getState().connected, true);

  // Switch to mock-sdr while Flipper connected -> must auto-disconnect Flipper cleanly
  await mgr.selectBackend("mock-sdr");
  assert.equal(mgr.getActiveBackend().id, "mock-sdr");
  assert.equal(flipper.getState().connected, false, "Previous backend must disconnect on backend switch");
  assert.equal(mgr.isConnected(), false);

  // Capabilities reflect RX-only SDR backend
  assert.equal(mgr.hasCapability("tx"), false);
  assert.equal(mgr.hasCapability("bridge"), false);
  assert.equal(mgr.hasCapability("keystoreEnclave"), false);
  assert.equal(mgr.hasCapability("externalAntenna"), false);
  assert.equal(mgr.hasCapability("retuneFast"), true);
  assert.equal(mgr.hasCapability("fmModulation"), true);
  assert.equal(mgr.hasCapability("rssi"), true);
  assert.deepEqual(mgr.getWarnings({ autoRx: true, rxActive: true, radioHopping: true }), []);

  // Late stray callbacks from inactive Flipper backend must NOT leak into manager outputs
  const beforePulseCount = pulses.length;
  const beforeRssiCount = rssis.length;
  const beforeStateCount = states.length;
  flipper._onPulsesCb(new Int32Array([100, -100]), 433920000, flipper);
  flipper._onRssiCb(-72.0, flipper);
  flipper._emitNormalizedState();
  assert.equal(pulses.length, beforePulseCount);
  assert.equal(rssis.length, beforeRssiCount);
  assert.equal(states.length, beforeStateCount);

  // Operate mock-sdr via shared interface
  await mgr.connect();
  assert.equal(mgr.isConnected(), true);
  assert.equal(mgr.getState().deviceName, "Mock SDR One (rev9)");

  await mgr.startRx(315000000, mgr.resolveRxOptions({ telemetryPreset: "FM238", selectedPreset: "AUTO" }));
  assert.equal(mgr.isRxActive(), true);
  assert.equal(mgr.getState().mode, "rx_sdr");

  const retuneAction = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 868350000, hopping: 1, preset: "FM238" },
    { prevRxActive: true, prevFreq: 315000000, prevHopping: true, prevPreset: "FM238" }
  );
  assert.equal(retuneAction, "retuneRx");
  assert.deepEqual(sdr.retuneHistory, [868350000]);

  sdr.emitMockRssi(-52.5);
  sdr.emitMockPulses([500, -500, 1000, -500], 868350000);
  assert.equal(rssis.at(-1).id, "mock-sdr");
  assert.equal(rssis.at(-1).dbm, -52.5);
  assert.equal(pulses.at(-1).id, "mock-sdr");
  assert.equal(pulses.at(-1).freq, 868350000);

  // Manager enforces capability gating on TX
  await assert.rejects(
    () => mgr.transmitSub({ freqHz: 433920000, presetName: "AM650", levels: [1, 0], durs: [500, 500] }),
    /does not support TX/i
  );
  assert.equal(sdr.txCalls, 0);

  // Switch back to Flipper -> mock-sdr auto-disconnects and Flipper capabilities restore
  await mgr.selectBackend("flipper-serial");
  assert.equal(sdr.connected, false);
  assert.equal(mgr.getActiveBackend().id, "flipper-serial");
  assert.equal(mgr.hasCapability("tx"), true);
  assert.equal(mgr.hasCapability("bridge"), true);
  assert.equal(mgr.hasCapability("keystoreEnclave"), true);

  console.log("=== ALL HARDWARE RADIO INTERFACE TESTS PASSED! ===");
}

await runNormalizationAndGuardTests();
await runFlipperBackendIntegrationTests();
await runMultiBackendSwitchingTests();
