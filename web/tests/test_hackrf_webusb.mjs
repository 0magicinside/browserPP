import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import {
  HACKRF_DEFAULT_IF_OFFSET_HZ,
  HACKRF_DEFAULT_SAMPLE_RATE,
  HACKRF_ENDPOINTS,
  HACKRF_TRANSCEIVER_MODE,
  HACKRF_VENDOR_REQUEST,
  HackRfWebUsbRadio,
  SubGhzIqDemodulator,
  computeHackRfBasebandFilterBw,
  hackrfBoardIdToName,
  resolveHackRfPresetParams,
  synthesizeSubGhzIq,
} from "../dist/hackrf_webusb.js";
import {
  FlipperSerialRadioBackend,
  HackRfWebUsbBackend,
  HardwareRadioManager,
  inferModulationFromCc1101Hex,
} from "../dist/hardware_radio.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const distDir = path.resolve(__dirname, "../dist");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Deterministic LCG PRNG + Gaussian-like sum noise so tests are 100% reproducible
function createPrng(seed = 0x13572468) {
  let s = seed >>> 0;
  return () => {
    s = (Math.imul(1664525, s) + 1013904223) >>> 0;
    return s / 4294967296;
  };
}

function addDcOffsetAndNoise(iq, dcI, dcQ, noiseAmp, rng) {
  const out = new Int8Array(iq.length);
  for (let i = 0; i < iq.length; i += 2) {
    const nI = ((rng() + rng() - 1) * noiseAmp);
    const nQ = ((rng() + rng() - 1) * noiseAmp);
    const vi = Math.round(iq[i] + dcI + nI);
    const vq = Math.round(iq[i + 1] + dcQ + nQ);
    out[i] = Math.max(-127, Math.min(127, vi));
    out[i + 1] = Math.max(-127, Math.min(127, vq));
  }
  return out;
}

class FakeHackRfUsbDevice {
  constructor({
    boardId = 2,
    usbApiMinor = 0x15,
    serialNumber = "0000000000000000a1b2c3d4e5f60708",
    hangPendingRxOnOff = true,
    stallOnAntennaEnable = false,
  } = {}) {
    this.vendorId = 0x1d50;
    this.productId = 0x6089;
    this.deviceVersionMajor = 1;
    this.deviceVersionMinor = usbApiMinor;
    this.serialNumber = serialNumber;
    this.hangPendingRxOnOff = hangPendingRxOnOff;
    this.stallOnAntennaEnable = stallOnAntennaEnable;
    this.configuration = null;
    this.opened = false;
    this.claimed = false;
    this.failClaimWithSecurityError = false;
    this.rejectLnaGain = false;
    this.txTransferMode = "ok"; // "ok" | "stall" | "throw"

    this.boardId = boardId;
    this.versionStr = "2024.02.1";
    this.txBufferSize = 32768;

    this.transceiverMode = HACKRF_TRANSCEIVER_MODE.OFF;
    this.modeHistory = [];
    this.tunedFreqHz = 0;
    this.sampleRateHz = 0;
    this.bbFilterHz = 0;
    this.lnaGain = 0;
    this.vgaGain = 0;
    this.txVgaGain = 0;
    this.ampEnabled = 0;
    this.antennaPower = 0;
    this.controlLog = [];

    this.rxQueue = [];
    this.rxWaiters = [];
    this.txTransfers = [];
  }

  async open() {
    this.opened = true;
  }

  async selectConfiguration(cfg) {
    assert.equal(cfg, 1);
    this.configuration = { configurationValue: 1 };
  }

  async claimInterface(iface) {
    assert.equal(iface, 0);
    if (this.failClaimWithSecurityError) {
      throw new Error("SecurityError: Unable to claim interface.");
    }
    this.claimed = true;
  }

  async releaseInterface() {
    this.claimed = false;
  }

  async close() {
    this.opened = false;
    this.claimed = false;
    this._wakePendingRxWaiters("closed", true);
  }

  _wakePendingRxWaiters(status = "stall", rejectPending = false) {
    while (this.rxWaiters.length > 0) {
      const w = this.rxWaiters.shift();
      if (rejectPending && w.reject) {
        const err =
          typeof DOMException === "function"
            ? new DOMException("The transfer was cancelled.", "AbortError")
            : Object.assign(new Error("The transfer was cancelled."), { name: "AbortError" });
        w.reject(err);
      } else {
        w.resolve({ status, data: new DataView(new ArrayBuffer(0)) });
      }
    }
  }

  pushRxIq(int8OrUint8) {
    const u8 = new Uint8Array(int8OrUint8.buffer, int8OrUint8.byteOffset, int8OrUint8.byteLength).slice();
    if (this.rxWaiters.length > 0) {
      const w = this.rxWaiters.shift();
      w.resolve({ status: "ok", data: new DataView(u8.buffer) });
    } else {
      this.rxQueue.push(u8);
    }
  }

  async controlTransferOut(setup, data) {
    assert.equal(setup.requestType, "vendor");
    assert.equal(setup.recipient, "device");
    const bytes = data ? new Uint8Array(data.buffer || data, data.byteOffset || 0, data.byteLength ?? data.length) : new Uint8Array(0);
    this.controlLog.push({ dir: "out", request: setup.request, value: setup.value, index: setup.index, bytes });

    switch (setup.request) {
      case HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE:
        this.transceiverMode = setup.value;
        this.modeHistory.push(setup.value);
        if (setup.value === HACKRF_TRANSCEIVER_MODE.OFF && !this.hangPendingRxOnOff) {
          this._wakePendingRxWaiters("stall", false);
        }
        return { status: "ok", bytesWritten: 0 };

      case HACKRF_VENDOR_REQUEST.SAMPLE_RATE_SET: {
        assert.equal(bytes.length, 8);
        const dv = new DataView(bytes.buffer, bytes.byteOffset, 8);
        this.sampleRateHz = dv.getUint32(0, true);
        const div = dv.getUint32(4, true);
        assert.equal(div, 1);
        return { status: "ok", bytesWritten: 8 };
      }

      case HACKRF_VENDOR_REQUEST.BASEBAND_FILTER_BANDWIDTH_SET:
        this.bbFilterHz = ((setup.index & 0xffff) << 16) | (setup.value & 0xffff);
        return { status: "ok", bytesWritten: 0 };

      case HACKRF_VENDOR_REQUEST.SET_FREQ: {
        assert.equal(bytes.length, 8);
        const dv = new DataView(bytes.buffer, bytes.byteOffset, 8);
        const mhz = dv.getUint32(0, true);
        const hz = dv.getUint32(4, true);
        assert.ok(hz < 1000000);
        this.tunedFreqHz = mhz * 1000000 + hz;
        return { status: "ok", bytesWritten: 8 };
      }

      case HACKRF_VENDOR_REQUEST.AMP_ENABLE:
        this.ampEnabled = setup.value ? 1 : 0;
        return { status: "ok", bytesWritten: 0 };

      case HACKRF_VENDOR_REQUEST.ANTENNA_ENABLE:
        if (this.stallOnAntennaEnable === "throw") {
          throw new Error("NetworkError: A transfer error has occurred.");
        }
        if (this.stallOnAntennaEnable) {
          return { status: "stall", bytesWritten: 0 };
        }
        this.antennaPower = setup.value ? 1 : 0;
        return { status: "ok", bytesWritten: 0 };

      default:
        return { status: "ok", bytesWritten: bytes.length };
    }
  }

  async controlTransferIn(setup, length) {
    assert.equal(setup.requestType, "vendor");
    assert.equal(setup.recipient, "device");
    this.controlLog.push({ dir: "in", request: setup.request, value: setup.value, index: setup.index, length });

    const buf = new ArrayBuffer(length);
    const u8 = new Uint8Array(buf);
    const dv = new DataView(buf);

    switch (setup.request) {
      case HACKRF_VENDOR_REQUEST.BOARD_ID_READ:
        u8[0] = this.boardId;
        return { status: "ok", data: new DataView(buf, 0, 1) };

      case HACKRF_VENDOR_REQUEST.VERSION_STRING_READ: {
        const enc = new TextEncoder().encode(this.versionStr);
        u8.set(enc.subarray(0, length));
        return { status: "ok", data: new DataView(buf, 0, Math.min(length, enc.length)) };
      }

      case HACKRF_VENDOR_REQUEST.BOARD_PARTID_SERIALNO_READ:
        dv.setUint32(0, 0xa000cb3c, true);
        dv.setUint32(8, 0x00000001, true);
        dv.setUint32(20, 0x12345678, true);
        return { status: "ok", data: new DataView(buf, 0, 24) };

      case HACKRF_VENDOR_REQUEST.GET_BUFFER_SIZE:
        dv.setUint32(0, this.txBufferSize, true);
        return { status: "ok", data: new DataView(buf, 0, 4) };

      case HACKRF_VENDOR_REQUEST.SET_LNA_GAIN:
        if (this.rejectLnaGain) {
          u8[0] = 0;
          return { status: "ok", data: new DataView(buf, 0, 1) };
        }
        this.lnaGain = setup.index;
        u8[0] = setup.index <= 40 && setup.index % 8 === 0 ? 1 : 0;
        return { status: "ok", data: new DataView(buf, 0, 1) };

      case HACKRF_VENDOR_REQUEST.SET_VGA_GAIN:
        this.vgaGain = setup.index;
        u8[0] = setup.index <= 62 && setup.index % 2 === 0 ? 1 : 0;
        return { status: "ok", data: new DataView(buf, 0, 1) };

      case HACKRF_VENDOR_REQUEST.SET_TXVGA_GAIN:
        this.txVgaGain = setup.index;
        u8[0] = setup.index <= 47 ? 1 : 0;
        return { status: "ok", data: new DataView(buf, 0, 1) };

      default:
        return { status: "ok", data: new DataView(buf, 0, length) };
    }
  }

  async transferIn(ep, size) {
    assert.equal(ep, HACKRF_ENDPOINTS.RX_IN);
    assert.ok(size >= 512);
    if (!this.opened || this.transceiverMode !== HACKRF_TRANSCEIVER_MODE.RECEIVE) {
      return { status: "stall", data: new DataView(new ArrayBuffer(0)) };
    }
    if (this.rxQueue.length > 0) {
      const chunk = this.rxQueue.shift();
      return { status: "ok", data: new DataView(chunk.buffer) };
    }
    return await new Promise((resolve, reject) => {
      this.rxWaiters.push({ resolve, reject });
    });
  }

  async transferOut(ep, data) {
    assert.equal(ep, HACKRF_ENDPOINTS.TX_OUT);
    const bytes = new Uint8Array(data.buffer || data, data.byteOffset || 0, data.byteLength ?? data.length);
    assert.equal(bytes.length % 512, 0, "libhackrf requires TX USB bulk transfers padded to 512 bytes");
    if (this.txTransferMode === "throw") {
      throw new Error("NetworkError: USB bulk OUT transfer failed");
    }
    if (this.txTransferMode === "stall") {
      return { status: "stall", bytesWritten: 0 };
    }
    this.txTransfers.push(new Int8Array(bytes));
    return { status: "ok", bytesWritten: bytes.length };
  }
}

async function runProtocolAndDspTests() {
  console.log("=== 1. Testing HackRF Protocol Math, CC1101 Inference & Squelch DSP ===");
  assert.equal(hackrfBoardIdToName(2), "HackRF One");
  assert.equal(hackrfBoardIdToName(4), "HackRF One (r9+)");
  assert.equal(computeHackRfBasebandFilterBw(1500000), 1750000);
  assert.equal(computeHackRfBasebandFilterBw(15000000), 15000000);

  // CC1101 custom register hex -> modulation inference
  assert.equal(inferModulationFromCc1101Hex("12300000"), "AM650");
  assert.equal(inferModulationFromCc1101Hex("120015040000"), "FM238");
  assert.equal(inferModulationFromCc1101Hex("120015300000"), "FM12K");
  assert.equal(inferModulationFromCc1101Hex("120015470000"), "FM476");

  // White noise squelch rejection test (AM650 & FM238)
  const rng = createPrng(42);
  for (const preset of ["AM650", "FM238", "FM476"]) {
    const demod = new SubGhzIqDemodulator({ preset });
    const pureNoise = addDcOffsetAndNoise(new Int8Array(80000), 40, -32, 8, rng);
    const res = demod.processIqBytes(pureNoise);
    assert.equal(res.pulses, null, `Pure noise + DC offset must produce 0 phantom pulses for ${preset}`);
  }

  // OOK Low-IF roundtrip with heavy DC spike & additive noise
  {
    const expectedLevels = [1, 0, 1, 0, 1, 0, 1, 0];
    const expectedDurs = [1200, 600, 400, 400, 800, 800, 400, 32000];
    const iqClean = synthesizeSubGhzIq({
      presetName: "AM650",
      levels: expectedLevels,
      durs: expectedDurs,
    });
    const iqNoisy = addDcOffsetAndNoise(iqClean, 50, -45, 7, rng);

    const demod = new SubGhzIqDemodulator({ preset: "AM650" });
    const res = demod.processIqBytes(iqNoisy);
    const tail = demod.flushPendingGap();
    const pulses = [
      ...(res.pulses ? Array.from(res.pulses) : []),
      ...(tail ? Array.from(tail) : []),
    ];

    // Check strict polarity alternation and timing fidelity for HIGH pulses
    assert.ok(pulses.length >= 7, `Expected >= 7 OOK pulses, got ${pulses.length}`);
    for (let i = 1; i < pulses.length; i++) {
      assert.notEqual(Math.sign(pulses[i]), Math.sign(pulses[i - 1]), "Pulses must strictly alternate +/-");
    }
    const highs = pulses.filter((p) => p > 0);
    assert.deepEqual(highs.length, 4);
    assert.ok(Math.abs(highs[0] - 1200) < 40, `Pulse 0 got ${highs[0]}`);
    assert.ok(Math.abs(highs[1] - 400) < 40, `Pulse 1 got ${highs[1]}`);
    assert.ok(Math.abs(highs[2] - 800) < 40, `Pulse 2 got ${highs[2]}`);
    assert.ok(Math.abs(highs[3] - 400) < 40, `Pulse 3 got ${highs[3]}`);
  }

  // 2-FSK Low-IF roundtrip (FM238 & FM476) with +6 kHz crystal frequency drift + DC spike
  for (const [presetName, freqDriftHz] of [
    ["FM238", 5500],
    ["FM12K", 8000],
    ["FM476", -12000],
  ]) {
    const levels = [1, 0, 1, 0, 1, 0, 1, 0, 1, 0];
    const durs = [800, 800, 400, 400, 800, 400, 400, 800, 600, 32000];
    const iqClean = synthesizeSubGhzIq({
      presetName,
      levels,
      durs,
      ifOffsetHz: HACKRF_DEFAULT_IF_OFFSET_HZ + freqDriftHz,
    });
    const iqNoisy = addDcOffsetAndNoise(iqClean, -38, 44, 6, rng);

    const demod = new SubGhzIqDemodulator({ preset: presetName });
    const res = demod.processIqBytes(iqNoisy);
    const tail = demod.flushPendingGap();
    const pulses = [
      ...(res.pulses ? Array.from(res.pulses) : []),
      ...(tail ? Array.from(tail) : []),
    ];

    for (let i = 1; i < pulses.length; i++) {
      assert.notEqual(Math.sign(pulses[i]), Math.sign(pulses[i - 1]), `${presetName} pulses must alternate`);
    }
    const highs = pulses.filter((p) => p > 0);
    assert.equal(highs.length, 5, `${presetName} expected 5 HIGH pulses, got ${JSON.stringify(pulses)}`);
    assert.ok(Math.abs(highs[0] - 800) < 60, `${presetName} p0=${highs[0]}`);
    assert.ok(Math.abs(highs[1] - 400) < 60, `${presetName} p1=${highs[1]}`);
    assert.ok(Math.abs(highs[2] - 800) < 60, `${presetName} p2=${highs[2]}`);
    assert.ok(Math.abs(highs[3] - 400) < 60, `${presetName} p3=${highs[3]}`);
    assert.ok(Math.abs(highs[4] - 600) < 60, `${presetName} p4=${highs[4]}`);
  }
}

async function runDriverAndManagerIntegrationTests() {
  console.log("=== 2. Testing HackRfWebUsbRadio + HackRfWebUsbBackend + HardwareRadioManager ===");
  const usbDev = new FakeHackRfUsbDevice({ boardId: 4 });
  const badDev = new FakeHackRfUsbDevice();
  badDev.failClaimWithSecurityError = true;

  // Helpful driver diagnostic if WebUSB interface claim fails (WinUSB / udev)
  const badRadio = new HackRfWebUsbRadio();
  await assert.rejects(() => badRadio.connect(badDev), /Zadig|udev|claim/i);

  const pulseBatches = [];
  const rssiUpdates = [];
  const mgr = new HardwareRadioManager({
    onPulses: (arr, freq, src) => pulseBatches.push({ pulses: Array.from(arr), freq, id: src.id }),
    onRssi: (dbm, src) => rssiUpdates.push({ dbm, id: src.id }),
  });

  const flipperBackend = new FlipperSerialRadioBackend();
  const hackrfBackend = new HackRfWebUsbBackend();
  mgr.registerBackend(flipperBackend);
  mgr.registerBackend(hackrfBackend);
  await mgr.selectBackend("hackrf-webusb");

  assert.equal(mgr.hasCapability("tx"), true);
  assert.equal(mgr.hasCapability("retuneFast"), true);
  assert.equal(mgr.hasCapability("fmModulation"), true);
  assert.equal(mgr.hasCapability("rssi"), true);
  assert.equal(mgr.hasCapability("sdrGain"), true);
  assert.equal(mgr.hasCapability("bridge"), false);
  assert.equal(mgr.hasCapability("keystoreEnclave"), false);
  assert.equal(mgr.hasCapability("externalAntenna"), false);

  await mgr.connect(usbDev);
  assert.equal(mgr.isConnected(), true);
  let st = mgr.getState();
  assert.equal(st.deviceName, "HackRF One (r9+)");
  assert.equal(st.firmwareLabel, "2024.02.1");
  assert.equal(usbDev.sampleRateHz, HACKRF_DEFAULT_SAMPLE_RATE);
  assert.equal(usbDev.bbFilterHz, 1750000);
  assert.equal(usbDev.lnaGain, 24);
  assert.equal(usbDev.vgaGain, 30);
  assert.equal(usbDev.txVgaGain, 28);

  // Live gain adjustment
  await hackrfBackend.setGainConfig({ lnaGain: 32, vgaGain: 40, txVgaGain: 35, ampEnabled: true, antennaPower: true });
  assert.equal(usbDev.lnaGain, 32);
  assert.equal(usbDev.vgaGain, 40);
  assert.equal(usbDev.txVgaGain, 35);
  assert.equal(usbDev.ampEnabled, 1);
  assert.equal(usbDev.antennaPower, 1);

  // resolveRxOptions must infer FM476 from CC1101 custom hex automatically
  const ccOpts = mgr.resolveRxOptions({
    telemetryPreset: "CUSTOM",
    selectedPreset: "AUTO",
    getCustomPresetHex: () => "120015470000",
  });
  assert.equal(ccOpts.customPreset, "FM476");
  assert.equal(ccOpts.inferredFromHex, true);

  // Start RX at 433.92 MHz -> tunes HackRF LO to 433.42 MHz (+500 kHz Low-IF)
  await mgr.startRx(433920000, { customPreset: "AM650" });
  assert.equal(mgr.isRxActive(), true);
  assert.equal(mgr.getState().mode, "rx_sdr");
  assert.equal(usbDev.transceiverMode, HACKRF_TRANSCEIVER_MODE.RECEIVE);
  assert.equal(usbDev.tunedFreqHz, 433920000 - HACKRF_DEFAULT_IF_OFFSET_HZ);

  // Hopper fast retune during RX via syncWithTelemetry
  const hopAct = mgr.syncWithTelemetry(
    { rx_active: 1, frequency: 868350000, hopping: 1, preset: "AM650" },
    { prevRxActive: true, prevFreq: 433920000, prevHopping: true, prevPreset: "AM650" }
  );
  assert.equal(hopAct, "retuneRx");
  await sleep(30);
  assert.equal(usbDev.tunedFreqHz, 868350000 - HACKRF_DEFAULT_IF_OFFSET_HZ);

  // Push IQ signal into USB Bulk IN endpoint -> pulses + RSSI emitted on manager
  const txIq = synthesizeSubGhzIq({
    presetName: "AM650",
    levels: [1, 0, 1, 0],
    durs: [700, 700, 700, 32000],
  });
  usbDev.pushRxIq(txIq);
  await sleep(120);
  assert.ok(rssiUpdates.some((r) => r.id === "hackrf-webusb" && r.dbm > -106 && r.dbm < -85));
  assert.ok(pulseBatches.some((p) => p.id === "hackrf-webusb" && p.freq === 868350000 && p.pulses.some((v) => v > 500)));

  // Half-duplex TX while RX running: stops RX -> enters TRANSMIT -> sends IQ + flush zeros + DMA drain wait -> OFF -> resumes RX!
  usbDev.txTransfers = [];
  const tTx0 = Date.now();
  await mgr.transmitSub({
    freqHz: 315000000,
    presetName: "FuriHalSubGhzPreset2FSKDev238Async",
    levels: [1, 0, 1, 0],
    durs: [500, 500, 500, 500],
    repeat: 1,
  });
  const txElapsedMs = Date.now() - tTx0;
  assert.ok(txElapsedMs >= 14, `transmitSub must wait for SRAM TX DMA drain before OFF (elapsed=${txElapsedMs}ms)`);
  assert.ok(usbDev.txTransfers.length >= 2, "Must transfer IQ payload + TX FIFO flush chunk");
  const lastTxChunk = usbDev.txTransfers.at(-1);
  assert.equal(lastTxChunk.length, usbDev.txBufferSize);
  assert.equal(lastTxChunk.every((v) => v === 0), true, "Final TX chunk must be zero flush buffer");
  assert.equal(usbDev.transceiverMode, HACKRF_TRANSCEIVER_MODE.RECEIVE, "RX must resume seamlessly after TX");
  assert.equal(usbDev.tunedFreqHz, 868350000 - HACKRF_DEFAULT_IF_OFFSET_HZ);

  // Verify FuriHalSubGhzPresetCustom + customPresetHex infers FM476 constant-envelope FSK TX (not OOK!)
  usbDev.txTransfers = [];
  await mgr.transmitSub({
    freqHz: 433920000,
    presetName: "FuriHalSubGhzPresetCustom",
    customPresetHex: "120015470000",
    levels: [1, 0, 1, 0],
    durs: [500, 500, 500, 500],
    repeat: 1,
  });
  const firstCustomChunk = usbDev.txTransfers[0];
  assert.ok(firstCustomChunk && firstCustomChunk.length >= 4000);
  // First level=0 pulse spans samples 1000..2000 -> byte offsets 2000..4000; sample center ~byte 3000
  const envMagDuringZero = Math.hypot(firstCustomChunk[3000], firstCustomChunk[3001]);
  assert.ok(
    envMagDuringZero > 50,
    `Custom FM476 TX must have constant-envelope RF during level=0 (got |IQ|=${envMagDuringZero.toFixed(1)})`
  );

  // Explicit cycle test with hangPendingRxOnOff=true: verify stopRx() never deadlocks and rxInflight pool stays <= 4
  const radio = hackrfBackend.radio;
  for (let cycle = 0; cycle < 3; cycle++) {
    const t0 = Date.now();
    await mgr.stopRx();
    const stopMs = Date.now() - t0;
    assert.ok(stopMs < 200, `stopRx() deadlocked or took too long (${stopMs} ms) with pending USB transferIn`);
    assert.ok(radio.rxInflight.size <= 4, `rxInflight pool leaked (${radio.rxInflight.size})`);
    assert.ok(usbDev.rxWaiters.length <= 4, `USB host waiters leaked (${usbDev.rxWaiters.length})`);
    await mgr.startRx(433920000, { customPreset: "AM650" });
    await sleep(10);
    assert.ok(radio.rxInflight.size <= 4);
  }

  await mgr.disconnect();
  assert.equal(mgr.isConnected(), false);
  assert.equal(usbDev.transceiverMode, HACKRF_TRANSCEIVER_MODE.OFF);
  assert.equal(radio.rxInflight.size, 0, "disconnect()/close() must drain all pending WebUSB RX transfers");
  assert.equal(usbDev.rxWaiters.length, 0);

  // Hardware quirk test: firmware STALL / NetworkError on ANTENNA_ENABLE (issue #1423 / rad1o / older clones)
  for (const tc of [
    { boardId: 3, stallMode: true },
    { boardId: 2, stallMode: true },
    { boardId: 2, stallMode: "throw" },
  ]) {
    const stallDev = new FakeHackRfUsbDevice({ boardId: tc.boardId, stallOnAntennaEnable: tc.stallMode });
    const stallRadio = new HackRfWebUsbRadio();
    await stallRadio.connect(stallDev);
    await stallRadio.startRx(433920000, { customPreset: "AM650" });
    assert.equal(stallDev.transceiverMode, HACKRF_TRANSCEIVER_MODE.RECEIVE);
    // Turning Bias-T OFF must never abort gain updates even if firmware STALLs ANTENNA_ENABLE
    await stallRadio.setGainConfig({ lnaGain: 16, vgaGain: 22, antennaPower: false });
    assert.equal(stallDev.lnaGain, 16);
    assert.equal(stallDev.vgaGain, 22);
    assert.equal(stallRadio.antennaPowerSupported, false, `ANTENNA_ENABLE (${tc.boardId}/${tc.stallMode}) must disable Bias-T cleanly`);
    // Explicitly enabling Bias-T MUST throw a helpful error and leave antennaPower=false
    await assert.rejects(
      () => stallRadio.setGainConfig({ antennaPower: true }),
      /Bias-T|ANTENNA|not supported|unsupported|stall|NetworkError/i
    );
    assert.equal(stallRadio.antennaPower, false);
    await stallRadio.disconnect();
    assert.equal(stallRadio.rxInflight.size, 0);
  }

  // 4. Regression: connect() init failure must close device & reset connected=false so retry works
  {
    const failInitDev = new FakeHackRfUsbDevice();
    failInitDev.rejectLnaGain = true;
    const states = [];
    const r = new HackRfWebUsbRadio({ onState: (s) => states.push(s) });
    await assert.rejects(() => r.connect(failInitDev), /rejected LNA gain/i);
    assert.equal(r.connected, false, "Failed connect() init must reset connected=false");
    assert.equal(r.device, null, "Failed connect() init must clear device reference");
    assert.equal(failInitDev.opened, false, "Failed connect() init must close USB device");
    assert.equal(failInitDev.claimed, false, "Failed connect() init must release USB interface");

    // Subsequent connect() after recovery must succeed cleanly
    failInitDev.rejectLnaGain = false;
    await r.connect(failInitDev);
    assert.equal(r.connected, true);

    // 5. Regression: setGainConfig() rejection rolls back LNA/VGA and still emits state update
    const stateCountBefore = states.length;
    failInitDev.rejectLnaGain = true;
    await assert.rejects(() => r.setGainConfig({ lnaGain: 40, vgaGain: 50 }), /rejected LNA gain/i);
    assert.equal(r.lnaGain, 24, "Rejected gain must roll back lnaGain");
    assert.equal(r.vgaGain, 30, "Rejected gain must roll back vgaGain");
    assert.ok(states.length > stateCountBefore, "setGainConfig() rejection must still emit state for UI sync");
    failInitDev.rejectLnaGain = false;

    // 6. RF-safety regression: transmitSub() MUST always switch HackRF OFF on transferOut throw OR stall
    for (const failMode of ["throw", "stall"]) {
      failInitDev.txTransferMode = failMode;
      await assert.rejects(
        () =>
          r.transmitSub({
            freqHz: 433920000,
            presetName: "AM650",
            levels: [1, 0],
            durs: [500, 500],
          }),
        /transfer failed|stall/i
      );
      assert.equal(
        failInitDev.transceiverMode,
        HACKRF_TRANSCEIVER_MODE.OFF,
        `HackRF MUST return to TRANSCEIVER_MODE_OFF on TX ${failMode} (never stuck transmitting!)`
      );
      assert.equal(r.mode, "idle");
    }
    failInitDev.txTransferMode = "ok";
    await r.disconnect();
  }

  // 7. Regression: long RAW pulse streams with sub-sample rounding must never clip final pulses
  {
    const n = 20000; // 20,000 short 1us pulses at 2 MSPS (2 samples each) + 1 final 500us HIGH pulse
    const lvls = new Uint8Array(n + 1);
    const durs = new Uint32Array(n + 1);
    for (let i = 0; i < n; i++) {
      lvls[i] = 0;
      durs[i] = 1; // 1us -> 2 samples, exact pre-sum prevents any clipping
    }
    lvls[n] = 1;
    durs[n] = 500; // final 500us HIGH pulse -> 1000 samples starting at sample 40,000 (byte 80,000)
    const iq = synthesizeSubGhzIq({ presetName: "AM650", levels: lvls, durs });
    assert.ok(iq.length >= (n * 2 + 1000) * 2);
    // Check midpoint of the final 500us HIGH pulse is actually modulated (non-zero IQ), not clipped!
    const midByte = (n * 2 + 500) * 2;
    const midMag = Math.hypot(iq[midByte], iq[midByte + 1]);
    assert.ok(midMag > 50, `Final pulse in 20,001-pulse stream must not be clipped (got |IQ|=${midMag.toFixed(1)})`);
  }
}

async function generateWasmTxPulses(protoSubText) {
  const { instance } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(distDir, "protopirate.wasm")),
    {}
  );
  const mem = () => new Uint8Array(instance.exports.memory.buffer);
  const writeCStr = (str) => {
    const b = Buffer.from(str + "\0", "utf8");
    const p = instance.exports.pp_malloc(b.length);
    mem().set(b, p);
    return p;
  };
  const vfsWrite = (vfsPath, text) => {
    const pp = writeCStr(vfsPath);
    const b = Buffer.from(text, "utf8");
    const dp = instance.exports.pp_malloc(b.length);
    mem().set(b, dp);
    const rc = instance.exports.pp_vfs_write_file(pp, dp, b.length);
    instance.exports.pp_free(pp);
    instance.exports.pp_free(dp);
    assert.equal(rc, 1);
  };

  let now = 100;
  const step = (ms = 40) => {
    now += ms;
    instance.exports.pp_tick(now);
  };
  const press = (k) => {
    instance.exports.pp_input(k, 0);
    step(15);
    instance.exports.pp_input(k, 2);
    step(15);
    instance.exports.pp_input(k, 1);
    step(20);
  };

  instance.exports.pp_vfs_boot();
  assert.equal(instance.exports.pp_init(now, Date.now()), 1);
  step(40);

  // Unlock Emulate via About secret combo (Down x5 -> Ok -> Konami -> Ok -> Back)
  for (let i = 0; i < 5; i++) press(1);
  press(4);
  for (const k of [0, 0, 1, 1, 3, 2, 3, 2]) press(k);
  press(4);
  press(5);

  // Cursor is on About (index 5) -> move Up x4 to Saved Captures (index 1)
  for (let i = 0; i < 4; i++) press(0);

  vfsWrite("/ext/apps_data/proto_pirate/saved/tx_capture.psf", protoSubText);
  // Open Saved Captures (Ok) -> pick first file (Ok) -> Emulate (Left) -> TX (Ok)
  press(4);
  step(50);
  press(4);
  step(50);
  press(3);
  step(60);
  press(4);
  step(60);

  const cnt = instance.exports.pp_get_tx_pulses_count();
  const ptr = instance.exports.pp_get_tx_pulses_ptr();
  assert.ok(cnt > 20, `Encoder yielded too few pulses: ${cnt}`);
  const dv = new DataView(instance.exports.memory.buffer);
  const levels = [];
  const durs = [];
  for (let i = 0; i < cnt; i++) {
    levels.push(dv.getUint8(ptr + i * 8));
    durs.push(dv.getUint32(ptr + i * 8 + 4, true));
  }
  return { levels, durs };
}

async function runEndToEndWasmIqDecodeTests() {
  console.log("=== 3. E2E Loopback: WASM Encoder -> HackRF IQ (+DC +Noise +Drift) -> WebUSB Demod -> WASM Decoder ===");
  const subaruPsf = [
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

  const kiaV1Psf = [
    "Filetype: Flipper SubGhz Key File",
    "Version: 1",
    "Frequency: 433920000",
    "Preset: FuriHalSubGhzPreset2FSKDev238Async",
    "Protocol: Kia V1",
    "Bit: 57",
    "Key: 01 44 55 66 00 02 01 E0",
    "Serial: 4478310",
    "Btn: 1",
    "Cnt: 2",
    "",
  ].join("\n");

  const rng = createPrng(0x20261121);

  for (const tc of [
    { name: "Subaru (AM650 OOK)", psf: subaruPsf, preset: "AM650", driftHz: 0, dcI: 46, dcQ: -38, noise: 6 },
    { name: "Kia V1 (FM238 2-FSK)", psf: kiaV1Psf, preset: "FM238", driftHz: 4200, dcI: -40, dcQ: 50, noise: 5 },
  ]) {
    const encoded = await generateWasmTxPulses(tc.psf);
    // Synthesize RF signal with realistic Low-IF + optional carrier drift, HW DC spike & noise
    const cleanIq = synthesizeSubGhzIq({
      presetName: tc.preset,
      levels: encoded.levels,
      durs: encoded.durs,
      repeat: 1,
      ifOffsetHz: HACKRF_DEFAULT_IF_OFFSET_HZ + tc.driftHz,
      amplitude: 105,
    });
    const noisyIq = addDcOffsetAndNoise(cleanIq, tc.dcI, tc.dcQ, tc.noise, rng);
    // Append trailing silence so demodulator receives complete inter-frame gap naturally
    const silenceIq = addDcOffsetAndNoise(new Int8Array(140000), tc.dcI, tc.dcQ, tc.noise, rng);
    const fullIq = new Int8Array(noisyIq.length + silenceIq.length);
    fullIq.set(noisyIq, 0);
    fullIq.set(silenceIq, noisyIq.length);

    // Boot fresh WASM receiver & wire HackRF WebUSB manager directly to pp_stream_raw_pulses
    const { instance } = await WebAssembly.instantiate(
      fs.readFileSync(path.join(distDir, "protopirate.wasm")),
      {}
    );
    const ex = instance.exports;
    const mem = () => new Uint8Array(ex.memory.buffer);
    const getJson = () => {
      const p = ex.pp_malloc(1024);
      const n = ex.pp_get_radio_status_json(p, 1024);
      const s = Buffer.from(mem().subarray(p, p + n)).toString("utf8");
      ex.pp_free(p);
      return JSON.parse(s);
    };
    let now = 200;
    const step = (ms = 20) => {
      now += ms;
      ex.pp_tick(now);
    };
    const press = (k) => {
      ex.pp_input(k, 0);
      step(15);
      ex.pp_input(k, 2);
      step(15);
      ex.pp_input(k, 1);
      step(20);
    };

    ex.pp_vfs_boot();
    assert.equal(ex.pp_init(now, Date.now()), 1);
    step(40);
    // Enter Receive (item 0 -> Ok)
    press(4);
    step(40);
    assert.equal(getJson().rx_active, true);

    const scratchPtr = ex.pp_malloc(8192 * 4);
    const mgr = new HardwareRadioManager({
      onPulses: (int32Arr, freqHz) => {
        const len = Math.min(int32Arr.length, 8192);
        new Int32Array(ex.memory.buffer, scratchPtr, len).set(int32Arr.subarray(0, len));
        ex.pp_stream_raw_pulses(scratchPtr, len, freqHz >>> 0);
      },
      onRssi: (dbm) => ex.pp_set_hw_rssi(dbm, 1),
    });
    mgr.registerBackend(new HackRfWebUsbBackend());

    const usbDev = new FakeHackRfUsbDevice();
    await mgr.connect(usbDev);
    await mgr.startRx(433920000, { customPreset: tc.preset });

    // Stream IQ in realistic 65,536-byte WebUSB Bulk-IN chunks
    const usbChunk = 65536;
    for (let off = 0; off < fullIq.length; off += usbChunk) {
      usbDev.pushRxIq(fullIq.subarray(off, Math.min(fullIq.length, off + usbChunk)));
    }
    await sleep(160);
    for (let i = 0; i < 12; i++) step(25);

    const stEnd = getJson();
    console.log(
      `E2E [${tc.name}] -> decoded history_count=${stEnd.history_count}, rssi=${stEnd.rssi.toFixed(1)} dBm, pulses=${mgr.getState().pulseCount}`
    );
    assert.ok(stEnd.history_count >= 1, `${tc.name} failed to decode over HackRF WebUSB IQ pipeline!`);
    assert.ok(mgr.getState().pulseCount >= 20);

    await mgr.disconnect();
    ex.pp_free(scratchPtr);
  }

  console.log("=== ALL HACKRF WEBUSB + DSP + WASM E2E TESTS PASSED! ===");
}

await runProtocolAndDspTests();
await runDriverAndManagerIntegrationTests();
await runEndToEndWasmIqDecodeTests();
