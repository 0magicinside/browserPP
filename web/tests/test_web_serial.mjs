import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import {
  BRIDGE_FAP_VARIANTS,
  FlipperSerialRadio,
  formatRawSubText,
  getBridgeFapVariantById,
  selectBridgeFapVariant,
} from "../dist/flipper_serial.js";

const enc = new TextEncoder();
const dec = new TextDecoder();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class FakeFlipperSerialPort {
  constructor() {
    this.opened = false;
    this.closed = false;
    this.listeners = new Map();
    this.rxController = null;

    this.mode = "cmd"; // "cmd" | "rx_raw" | "write_chunk" | "write_text" | "bridge_session"
    this.cmdLine = "";
    this.writePath = "";
    this.writeExpected = 0;
    this.writeBuf = [];
    this.vfs = new Map(); // path -> Buffer
    this.commandLog = [];
    this.sessionLog = [];
    this.txHistory = [];

    this.appOpenError = false;
    this.legacyStorageOnly = false;
    this.regionLockError = false;
    this.quietRxStart = false;
    this.silentCli = false;
    this.maxTxDataTokens = Infinity;
    this.stallTxData = false;
    this.exitOnTxData = false;
    this.infoDeviceText =
      "hardware_name: ProtoTestFlipper\r\n" +
      "hardware_model: Flipper Zero\r\n" +
      "firmware_version: 1.0.1\r\n";
    this.loaderErrorOutput = "";
    this.bridgeVersion = 2;
    this.bridgeKsAbi = "furi";
    this.refuseAutoClose = false;

    this.bridgeLoaded = false;
    this.bridgeRxActive = false;
    this.bridgeFreq = 433920000;
    this.bridgePreset = "AM650";
    this.bridgeTxPending = null;
    this.tmpUpload = null;
    this.sdKeystoreLines = [];
    this.vagPlain64 = Buffer.alloc(64);
    for (let i = 0; i < 64; i++) {
      this.vagPlain64[i] = i % 8 === 0 ? 0x00 : (0xA0 + i) & 0xFF;
    }

    this.readable = new ReadableStream({
      start: (controller) => {
        this.rxController = controller;
      },
      cancel: () => {
        this.rxController = null;
      },
    });

    this.writable = new WritableStream({
      write: async (chunk) => {
        this._handleIncomingBytes(chunk);
      },
    });
  }

  addEventListener(ev, fn) {
    if (!this.listeners.has(ev)) this.listeners.set(ev, new Set());
    this.listeners.get(ev).add(fn);
  }

  removeEventListener(ev, fn) {
    this.listeners.get(ev)?.delete(fn);
  }

  async open(opts) {
    assert.equal(opts.baudRate, 230400, "Flipper CLI must open at 230400 baud");
    this.opened = true;
    this.closed = false;
  }

  async close() {
    this.opened = false;
    this.closed = true;
    if (this.rxController) {
      try {
        this.rxController.close();
      } catch {
        // already cancelled/closed
      }
      this.rxController = null;
    }
  }

  emitSerialText(str) {
    if (this.rxController) {
      this.rxController.enqueue(enc.encode(str));
    }
  }

  emitBridgeExit() {
    if (this.mode === "bridge_session") {
      this.mode = "cmd";
      this.bridgeLoaded = false;
      this.bridgeRxActive = false;
      this.emitSerialText("EVT BYE\r\n\r\n>: ");
    }
  }

  _finishWriteChunk() {
    const chunkBuf = Buffer.from(this.writeBuf);
    const prev = this.vfs.get(this.writePath);
    this.vfs.set(this.writePath, prev ? Buffer.concat([prev, chunkBuf]) : chunkBuf);
    this.writeBuf = [];
    this.writePath = "";
    this.writeExpected = 0;
    this.mode = "cmd";
    this.emitSerialText("\r\n>: ");
  }

  _handleIncomingBytes(bytes) {
    if (this.silentCli) return;
    for (let i = 0; i < bytes.length; i++) {
      const b = bytes[i];
      if (this.mode === "write_chunk") {
        this.writeBuf.push(b);
        if (this.writeBuf.length >= this.writeExpected) {
          this._finishWriteChunk();
        }
        continue;
      }

      if (this.mode === "write_text") {
        if (b === 0x03) {
          this.vfs.set(this.writePath, Buffer.from(this.writeBuf));
          this.writeBuf = [];
          this.writePath = "";
          this.mode = "cmd";
          this.emitSerialText("\r\n>: ");
        } else {
          this.writeBuf.push(b);
        }
        continue;
      }

      if (b === 0x03) {
        if (this.mode === "rx_raw" || this.mode === "bridge_session") {
          this.mode = "cmd";
          this.bridgeRxActive = false;
          this.cmdLine = "";
          this.emitSerialText("\r\nStopped\r\n>: ");
        } else {
          this.cmdLine = "";
          this.emitSerialText("\r\n>: ");
        }
        continue;
      }

      if (b === 0x0d || b === 0x0a) {
        const line = this.cmdLine.trim();
        this.cmdLine = "";
        if (this.mode === "bridge_session") {
          if (line.length > 0) this._execSessionCommand(line);
        } else if (line.length === 0) {
          if (this.mode === "cmd") this.emitSerialText("\r\n>: ");
        } else {
          this._execCommand(line);
        }
      } else {
        this.cmdLine += String.fromCharCode(b);
      }
    }
  }

  _execSessionCommand(line) {
    this.sessionLog.push(line);
    const args = line.split(/\s+/);
    const cmd = args[0];

    if (cmd === "PING") {
      const ks = this.bridgeKsAbi ? ` ks=${this.bridgeKsAbi}` : "";
      this.emitSerialText(`PONG pp_bridge ${this.bridgeVersion}${ks}\r\n`);
      return;
    }
    if (cmd === "QUIT") {
      this.mode = "cmd";
      this.bridgeRxActive = false;
      this.emitSerialText("OK BYE\r\n\r\n>: ");
      return;
    }
    if (cmd === "RX_START") {
      this.bridgeFreq = Number(args[1] || 433920000);
      const ext = Number(args[2] || 0);
      const preset = args[3] || "AM650";
      const customHex = args[4] || "";
      if (preset === "CUSTOM" && customHex.length < 20) {
        this.emitSerialText("ERR Invalid preset CUSTOM\r\n");
        return;
      }
      this.bridgePreset = preset;
      this.bridgeRxActive = true;
      this.emitSerialText(`OK RX ${this.bridgeFreq} ${preset} ${ext}\r\n`);
      return;
    }
    if (cmd === "RX_TUNE") {
      this.bridgeFreq = Number(args[1] || 433920000);
      this.emitSerialText(`OK TUNE ${this.bridgeFreq}\r\n`);
      return;
    }
    if (cmd === "RX_STOP") {
      this.bridgeRxActive = false;
      this.emitSerialText("OK RX_STOP\r\n");
      return;
    }
    if (cmd === "TX_BEGIN") {
      this.bridgeTxPending = {
        freq: Number(args[1]),
        dev: Number(args[2]),
        repeat: Number(args[3]),
        preset: args[4],
        customHex: args[5] || "",
        pulses: [],
      };
      this.emitSerialText("OK TX_READY\r\n");
      return;
    }
    if (cmd === "TX_DATA") {
      if (this.exitOnTxData) {
        this.exitOnTxData = false;
        this.emitBridgeExit();
        return;
      }
      if (!this.stallTxData) {
        const limit = Math.min(args.length, 1 + this.maxTxDataTokens);
        for (let i = 1; i < limit; i++) {
          this.bridgeTxPending.pulses.push(Number(args[i]));
        }
      }
      this.emitSerialText(`OK TX_CHUNK ${this.bridgeTxPending.pulses.length}\r\n`);
      return;
    }
    if (cmd === "TX_COMMIT") {
      this.txHistory.push({ ...this.bridgeTxPending });
      const c = this.bridgeTxPending.pulses.length;
      const r = this.bridgeTxPending.repeat;
      this.bridgeTxPending = null;
      this.emitSerialText(`OK TX_DONE ${c} ${r}\r\n`);
      return;
    }
    if (cmd === "UPLOAD_BEGIN") {
      this.tmpUpload = Buffer.alloc(0);
      this.emitSerialText("OK UPLOAD_READY\r\n");
      return;
    }
    if (cmd === "UPLOAD_HEX") {
      const chunk = Buffer.from(args[1] || "", "hex");
      this.tmpUpload = Buffer.concat([this.tmpUpload || Buffer.alloc(0), chunk]);
      this.emitSerialText(`OK UPLOAD_CHUNK ${this.tmpUpload.length}\r\n`);
      return;
    }
    if (cmd === "KS_STD") {
      if (args[1] === "/ext/subghz/assets/keeloq_mfcodes" && this.sdKeystoreLines.length > 0) {
        let out = `KS_STD_BEGIN ${this.sdKeystoreLines.length}\r\n`;
        for (const l of this.sdKeystoreLines) out += `K ${l}\r\n`;
        out += `KS_STD_END ${this.sdKeystoreLines.length}\r\n`;
        this.emitSerialText(out);
      } else {
        this.emitSerialText(`ERR Failed to load keystore: ${args[1]}\r\n`);
      }
      return;
    }
    if (cmd === "DECRYPT_STD_TMP") {
      if (!this.tmpUpload || this.tmpUpload.length === 0) {
        this.emitSerialText("ERR Empty upload\r\n");
        return;
      }
      this.tmpUpload = null;
      const decLines = [
        "1122334455667788:1:Kia_MF_Enclave",
        "99AABBCCDDEEFF00:2:Kia_V5_Enclave",
      ];
      let out = `KS_STD_BEGIN ${decLines.length}\r\n`;
      for (const l of decLines) out += `K ${l}\r\n`;
      out += `KS_STD_END ${decLines.length}\r\n`;
      this.emitSerialText(out);
      return;
    }
    if (cmd === "DECRYPT_RAW_TMP") {
      if (!this.tmpUpload || this.tmpUpload.length === 0) {
        this.emitSerialText("ERR Empty upload\r\n");
        return;
      }
      this.tmpUpload = null;
      this.emitSerialText(
        `KS_RAW ${this.vagPlain64.length} ${this.vagPlain64.toString("hex").toUpperCase()}\r\n`
      );
      return;
    }
    this.emitSerialText(`ERR Unknown cmd: ${cmd}\r\n`);
  }

  _execCommand(line) {
    this.commandLog.push(line);

    if (line === "info device") {
      this.emitSerialText(`${this.infoDeviceText}\r\n>: `);
      return;
    }

    if (line === "pp_bridge ping") {
      if (this.bridgeLoaded) {
        const ks = this.bridgeKsAbi ? ` ks=${this.bridgeKsAbi}` : "";
        this.emitSerialText(`PONG pp_bridge ${this.bridgeVersion}${ks}\r\n\r\n>: `);
      } else {
        this.emitSerialText("pp_bridge: command not found\r\n>: ");
      }
      return;
    }

    if (line === "pp_bridge exit") {
      if (this.bridgeLoaded && !this.refuseAutoClose) {
        this.bridgeLoaded = false;
        this.bridgeRxActive = false;
        this.emitSerialText("OK EXIT\r\n\r\n>: ");
      } else if (this.bridgeLoaded) {
        this.emitSerialText("Usage: pp_bridge [ping|session]\r\n>: ");
      } else {
        this.emitSerialText("pp_bridge: command not found\r\n>: ");
      }
      return;
    }

    if (line === "pp_bridge session") {
      if (!this.bridgeLoaded) {
        this.emitSerialText("pp_bridge: command not found\r\n>: ");
        return;
      }
      this.mode = "bridge_session";
      this.emitSerialText(`OK SESSION ${this.bridgeVersion}\r\n`);
      return;
    }

    if (line === "loader close") {
      if (this.bridgeLoaded && !this.refuseAutoClose) {
        this.bridgeLoaded = false;
        this.bridgeRxActive = false;
        this.emitSerialText('Application "pp_bridge" was closed\r\n>: ');
      } else if (this.bridgeLoaded) {
        this.emitSerialText('Application "pp_bridge" has to be closed manually\r\n>: ');
      } else {
        this.emitSerialText("No application is running\r\n>: ");
      }
      return;
    }

    const readMatch = line.match(/^storage read\s+(\S+)$/);
    if (readMatch) {
      const f = this.vfs.get(readMatch[1]);
      if (f) {
        this.emitSerialText(`Size: ${f.length}\r\n${Buffer.from(f).toString("utf8")}\r\n>: `);
      } else {
        this.emitSerialText("Storage error: file/dir not exist\r\n>: ");
      }
      return;
    }

    const statMatch = line.match(/^storage stat\s+(\S+)$/);
    if (statMatch) {
      const f = this.vfs.get(statMatch[1]);
      if (f) {
        this.emitSerialText(`File, size: ${f.length}B\r\n>: `);
      } else {
        this.emitSerialText("Storage error: file/dir not exist\r\n>: ");
      }
      return;
    }

    if (line.startsWith("storage mkdir ")) {
      this.emitSerialText("\r\n>: ");
      return;
    }

    const loaderMatch = line.match(/^loader open\s+(\S+)$/);
    if (loaderMatch) {
      if (this.loaderErrorOutput) {
        this.emitSerialText(`${this.loaderErrorOutput}\r\n>: `);
        return;
      }
      const f = this.vfs.get(loaderMatch[1]);
      if (!f) {
        this.emitSerialText("Loader: failed to open app\r\n>: ");
        return;
      }
      this.bridgeLoaded = true;
      this.emitSerialText("Launching...\r\n>: ");
      return;
    }

    if (line.startsWith("subghz rx_raw ")) {
      if (this.appOpenError) {
        this.emitSerialText("Cannot run subghz: App is open on Flipper\r\n>: ");
        return;
      }
      this.mode = "rx_raw";
      if (this.quietRxStart) {
        this.emitSerialText(`${line}\r\n`);
      } else {
        this.emitSerialText("Use CTRL+C to stop\r\nReceiving raw pulses...\r\n");
      }
      return;
    }

    const wcMatch = line.match(/^storage write_chunk\s+(\S+)\s+(\d+)$/);
    if (wcMatch) {
      if (this.legacyStorageOnly) {
        this.emitSerialText("Storage error: unknown command write_chunk\r\n>: ");
        return;
      }
      this.writePath = wcMatch[1];
      this.writeExpected = Number(wcMatch[2]);
      this.writeBuf = [];
      this.mode = "write_chunk";
      this.emitSerialText("Ready\r\n");
      return;
    }

    const wMatch = line.match(/^storage write\s+(\S+)$/);
    if (wMatch) {
      this.writePath = wMatch[1];
      this.writeBuf = [];
      this.mode = "write_text";
      this.emitSerialText("Just write your text data. Newline by Ctrl+Enter, exit by Ctrl+C.\r\n");
      return;
    }

    const rmMatch = line.match(/^storage remove\s+(\S+)$/);
    if (rmMatch) {
      this.vfs.delete(rmMatch[1]);
      this.emitSerialText("\r\n>: ");
      return;
    }

    const txMatch = line.match(/^subghz tx_from_file\s+(\S+)\s+(\d+)\s+(\d+)$/);
    if (txMatch) {
      const [, fpath, repeat, dev] = txMatch;
      const content = Buffer.from(this.vfs.get(fpath) || "").toString("utf8");
      assert.ok(content.includes("Filetype: Flipper SubGhz RAW File"), "TX file must exist in Flipper VFS");
      if (this.regionLockError) {
        this.emitSerialText("Transmission on this frequency is restricted in your region\r\n>: ");
        return;
      }
      this.txHistory.push({ fpath, repeat: Number(repeat), dev: Number(dev), content });
      this.emitSerialText("Transmitting...\r\nDone\r\n>: ");
      return;
    }

    this.emitSerialText(`Unknown command: ${line}\r\n>: `);
  }
}

async function runTests() {
  console.log("=== Testing FlipperSerialRadio (Web Serial CLI protocol) ===");

  // Test formatRawSubText directly
  const sampleSub = formatRawSubText({
    freqHz: 315000000,
    presetName: "FuriHalSubGhzPreset2FSKDev238Async",
    levels: new Uint8Array([1, 0, 1]),
    durs: new Uint32Array([400, 600, 800]),
  });
  assert.ok(sampleSub.includes("Frequency: 315000000"));
  assert.ok(sampleSub.includes("Preset: FuriHalSubGhzPreset2FSKDev238Async"));
  assert.ok(sampleSub.includes("RAW_Data: 400 -600 800 -30000"));

  const port = new FakeFlipperSerialPort();
  const batches = [];
  const logs = [];
  const states = [];

  const radio = new FlipperSerialRadio({
    onPulses: (arr, freqHz) => batches.push({ pulses: Array.from(arr), freqHz }),
    onLog: (msg, isError) => logs.push({ msg, isError }),
    onState: (st) => states.push(st),
  });

  // 1. Connect + probe device info
  const info = await radio.connect(port);
  assert.equal(info.hardware_name, "ProtoTestFlipper");
  assert.equal(radio.connected, true);
  assert.equal(radio.mode, "idle");

  // 2. Honest error when an app is open on Flipper screen
  port.appOpenError = true;
  await assert.rejects(() => radio.startRx(433920000), /open|App/i);
  assert.notEqual(radio.mode, "rx_raw", "Mode must not falsely report rx_raw when CLI failed");
  port.appOpenError = false;

  // 3. Start RX + split-chunk pulse parser + ANSI escape strip + overrun '.' -> -30000
  await radio.startRx(433920000);
  assert.equal(radio.mode, "rx_raw");
  assert.ok(port.commandLog.includes("subghz rx_raw 433920000"));

  port.emitSerialText("\x1b[32m+35");
  await sleep(10);
  port.emitSerialText("0\x1b[0m -700 . +40");
  await sleep(10);
  port.emitSerialText("0 -250\r\n");
  await sleep(70);

  const flatPulses = batches.flatMap((b) => b.pulses);
  assert.deepEqual(flatPulses, [350, -700, -30000, 400, -250]);
  assert.equal(batches[0].freqHz, 433920000);
  assert.equal(radio.pulseCount, 4);
  assert.equal(radio.overrunCount, 1);

  // 4. Custom preset / external CC1101 retune + TX pause/resume via storage write_chunk
  await radio.startRx(315000000, { extDevice: true, customPreset: "FM238" });
  assert.ok(port.commandLog.includes("subghz rx_raw 315000000 1 FM238"));

  await radio.transmitSub({
    freqHz: 315000000,
    presetName: "FuriHalSubGhzPreset2FSKDev238Async",
    levels: new Uint8Array([1, 0, 1]),
    durs: new Uint32Array([400, 400, 800]),
    repeat: 2,
    extDevice: true,
  });

  assert.equal(port.txHistory.length, 1);
  assert.equal(port.txHistory[0].repeat, 2);
  assert.equal(port.txHistory[0].dev, 1);
  assert.ok(port.txHistory[0].content.includes("Preset: FuriHalSubGhzPreset2FSKDev238Async"));
  assert.ok(port.txHistory[0].content.includes("RAW_Data: 400 -400 800 -30000"));
  assert.equal(port.vfs.size, 0, "Temporary TX .sub file must be removed after transmitSub");
  assert.equal(radio.mode, "rx_raw", "RX must automatically resume after TX completes");
  assert.equal(radio.rxFreq, 315000000);

  // 5. Fallback to `storage write` + region lock honest error handling
  port.legacyStorageOnly = true;
  port.regionLockError = true;
  await assert.rejects(
    () =>
      radio.transmitSub({
        freqHz: 868350000,
        presetName: "FuriHalSubGhzPresetOok650Async",
        levels: new Uint8Array([1, 0]),
        durs: new Uint32Array([500, 500]),
      }),
    /region|restricted/i
  );
  assert.ok(
    port.commandLog.some((c) => c.startsWith("storage write ")),
    "Should automatically fall back to legacy `storage write` when `storage write_chunk` is unsupported"
  );
  assert.equal(port.vfs.size, 0, "Temp file must be removed even if subghz tx_from_file fails");
  assert.equal(radio.mode, "rx_raw", "RX must restore cleanly after failed TX");

  // 5b. Quiet-start firmware test (echoed command only, no banner before RF arrives > 900ms later)
  port.quietRxStart = true;
  const beforeQuietCount = batches.length;
  await radio.startRx(433920000);
  assert.equal(radio.mode, "rx_raw", "Quiet rx_raw must stay active without timing out");
  port.emitSerialText("+500 -500\r\n");
  await sleep(60);
  assert.ok(batches.length > beforeQuietCount, "Must receive pulses arriving after quiet rx_raw start");
  assert.deepEqual(Array.from(batches.at(-1).pulses), [500, -500]);

  // 6. Clean disconnect
  await radio.disconnect();
  assert.equal(radio.connected, false);
  assert.equal(radio.mode, "idle");
  assert.equal(port.closed, true);

  console.log("Logs emitted:", logs.length, "State transitions:", states.length);
  console.log("=== ALL WEB SERIAL BRIDGE TESTS PASSED! ===");
}

async function runBridgeTests() {
  console.log("=== Testing Companion Bridge .fap (FM/2-FSK, Custom, RSSI, Hopper, RAM Keystore) ===");

  const fapPath = path.resolve(import.meta.dirname, "../dist/pp_bridge.fap");
  const realFapBytes = new Uint8Array(fs.readFileSync(fapPath));
  assert.ok(realFapBytes.length > 5000, "Built pp_bridge.fap must be non-empty");
  assert.equal(realFapBytes[0], 0x7f, "pp_bridge.fap must start with ELF magic");
  assert.equal(realFapBytes[1], 0x45);
  assert.equal(realFapBytes[2], 0x4c);
  assert.equal(realFapBytes[3], 0x46);

  // Test Custom preset .sub generation
  const customSub = formatRawSubText({
    freqHz: 433920000,
    presetName: "FuriHalSubGhzPresetCustom",
    customPresetHex: "020D0347000000C0000000000000",
    levels: new Uint8Array([1, 0]),
    durs: new Uint32Array([300, 600]),
  });
  assert.ok(customSub.includes("Preset: FuriHalSubGhzPresetCustom"));
  assert.ok(customSub.includes("Custom_preset_module: CC1101"));
  assert.ok(customSub.includes("Custom_preset_data: 02 0D 03 47"));

  const port = new FakeFlipperSerialPort();
  port.sdKeystoreLines = ["AABB001122334455:1:SD_KeeloqBrand"];

  const pulses = [];
  const rssis = [];
  const logs = [];
  const radio = new FlipperSerialRadio({
    onPulses: (arr, freqHz) => pulses.push({ pulses: Array.from(arr), freqHz }),
    onRssi: (dbm) => rssis.push(dbm),
    onLog: (msg, isError) => logs.push({ msg, isError }),
  });

  // Connect in initial CLI state (Bridge not yet running)
  await radio.connect(port);
  assert.equal(radio.connected, true);
  assert.equal(radio.bridgeActive, false);

  // Install & launch real pp_bridge.fap bytes over Web Serial CLI
  let lastPct = 0;
  const res = await radio.installAndLaunchBridge(realFapBytes, {
    onProgress: (w, t) => {
      lastPct = Math.round((w * 100) / t);
    },
  });
  assert.equal(res.installed, true);
  assert.equal(res.launched, true);
  assert.equal(res.bridgeVersion, 2);
  assert.equal(lastPct, 100);
  assert.equal(radio.bridgeActive, true);
  assert.equal(radio.sessionActive, true);

  const uploadedFap = port.vfs.get("/ext/apps/Sub-GHz/pp_bridge.fap");
  assert.ok(uploadedFap, "pp_bridge.fap must be uploaded to Flipper VFS");
  assert.equal(Buffer.compare(uploadedFap, Buffer.from(realFapBytes)), 0, "Uploaded .fap must match byte-for-byte");

  // Re-running installAndLaunchBridge should detect existing running bridge without re-upload
  const res2 = await radio.installAndLaunchBridge(realFapBytes);
  assert.equal(res2.installed, false);
  assert.equal(res2.launched, true);

  // Unlock hardware-encrypted keystores via STM32WB55 enclave mock
  const stdMockAsset = Buffer.from("Filetype: Flipper SubGhz Keystore File\nVersion: 0\nEncryption: 1\nIV: 00\nDEADBEEF\n");
  const vagMockAsset = Buffer.from("Filetype: Flipper SubGhz Keystore RAW File\nVersion: 0\nEncryption: 1\nIV: 00\nCAFEBABE\n");
  const ksRes = await radio.unlockKeystores({
    stdAssetsBytes: stdMockAsset,
    vagAssetsBytes: vagMockAsset,
  });
  assert.equal(ksRes.stdKeyCount, 3, "Must combine SD + encrypted assets keys");
  assert.equal(ksRes.vagByteLength, 64, "Must decrypt all 64 VAG bytes");
  assert.equal(Buffer.compare(Buffer.from(ksRes.vagBytes), port.vagPlain64), 0, "0x00 bytes inside VAG must survive intact");
  const stdDecodedText = dec.decode(ksRes.stdPlaintextBytes);
  assert.ok(stdDecodedText.includes("Encryption: 0"));
  assert.ok(stdDecodedText.includes("SD_KeeloqBrand"));
  assert.ok(stdDecodedText.includes("Kia_MF_Enclave"));

  // Bridge FM / 2-FSK RX + Custom CC1101 Preset RX
  await radio.startRx(433920000, { extDevice: true, customPreset: "FM238" });
  assert.equal(radio.mode, "rx_bridge");
  assert.equal(port.sessionLog.at(-1), "RX_START 433920000 1 FM238");

  const hondaHex = "020D034708320B06153514001300120011321067181819161D921C401B0320FB22102156000000C0000000000000";
  await radio.startRx(315000000, {
    extDevice: false,
    customPreset: "CUSTOM",
    customPresetHex: hondaHex,
  });
  assert.equal(port.sessionLog.at(-1), `RX_START 315000000 0 CUSTOM ${hondaHex}`);

  // Hopper fast retune during Bridge RX
  await radio.retuneRx(868350000);
  assert.equal(port.sessionLog.at(-1), "RX_TUNE 868350000");
  assert.equal(radio.rxFreq, 868350000);

  // Interleaved async RSSI + pulse packets while in rx_bridge
  port.emitSerialText("R -585\r\nP 420 -420 . 840 -420\r\nR -510\r\n");
  await sleep(60);
  assert.deepEqual(rssis, [-58.5, -51.0]);
  assert.equal(radio.lastRssi, -51.0);
  assert.deepEqual(pulses.flatMap((x) => x.pulses), [420, -420, -30000, 840, -420]);
  assert.equal(pulses[0].freqHz, 868350000);

  // Bridge RAM TX with FM476 & Custom Preset while rx_bridge resumes seamlessly
  await radio.transmitSub({
    freqHz: 433920000,
    presetName: "FuriHalSubGhzPreset2FSKDev476Async",
    levels: new Uint8Array([1, 0, 1]),
    durs: new Uint32Array([300, 300, 600]),
    repeat: 2,
    extDevice: true,
  });
  assert.equal(port.txHistory.at(-1).preset, "FM476");
  assert.deepEqual(port.txHistory.at(-1).pulses, [300, -300, 600, -10000]);
  assert.equal(radio.mode, "rx_bridge");

  await radio.transmitSub({
    freqHz: 315000000,
    presetName: "FuriHalSubGhzPresetCustom",
    customPresetHex: hondaHex,
    levels: new Uint8Array([1, 0]),
    durs: new Uint32Array([500, 500]),
    repeat: 1,
    extDevice: false,
  });
  assert.equal(port.txHistory.at(-1).preset, "CUSTOM");
  assert.equal(port.txHistory.at(-1).customHex, hondaHex);

  // Flipper [Back] exit -> EVT BYE resets bridge state cleanly
  port.emitBridgeExit();
  await sleep(30);
  assert.equal(radio.bridgeActive, false);
  assert.equal(radio.sessionActive, false);
  assert.equal(radio.mode, "idle");

  // Re-enter via installAndLaunchBridge (already stored, exact size -> no re-upload) & clean disconnect
  const res3 = await radio.installAndLaunchBridge(realFapBytes);
  assert.equal(res3.installed, false);
  assert.equal(res3.launched, true);
  await radio.disconnect();
  assert.equal(radio.connected, false);
  assert.ok(port.sessionLog.includes("QUIT"), "Clean disconnect must send QUIT in session mode");

  console.log("=== ALL COMPANION BRIDGE .FAP TESTS PASSED! ===");
}

async function runMultiFirmwareBridgeTests() {
  console.log("=== Testing Multi-Firmware .fap Builds, API Detection, and Safety Guards ===");

  const distDir = path.resolve(import.meta.dirname, "../dist");
  const manifestPath = path.join(distDir, "faps", "manifest.json");
  const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
  assert.equal(manifest.bridgeVersion, 2);
  assert.equal(manifest.variants.length, BRIDGE_FAP_VARIANTS.length);

  // 1. Validate every built .fap binary on disk + .fapmeta API major.minor & hardware target
  for (const v of BRIDGE_FAP_VARIANTS) {
    const filePath = path.resolve(distDir, v.file);
    assert.ok(fs.existsSync(filePath), `Missing built .fap variant: ${filePath}`);
    const buf = fs.readFileSync(filePath);
    assert.equal(buf[0], 0x7f);
    assert.equal(buf[1], 0x45);
    assert.equal(buf[2], 0x4c);
    assert.equal(buf[3], 0x46);
    const metaIdx = buf.indexOf(Buffer.from([0x48, 0x44, 0x47, 0x52, 0x01, 0x00, 0x00, 0x00]));
    assert.ok(metaIdx > 0, `${v.id}: missing .fapmeta magic/v1 header`);
    const apiMinor = buf.readUInt16LE(metaIdx + 8);
    const apiMajor = buf.readUInt16LE(metaIdx + 10);
    const hwTarget = buf.readInt16LE(metaIdx + 12);
    assert.equal(apiMajor, v.apiMajor, `${v.id}: API major mismatch`);
    assert.equal(hwTarget, 7, `${v.id}: hardware target must be f7`);
    const entry = manifest.variants.find((m) => m.id === v.id);
    assert.ok(entry && entry.size === buf.length && entry.apiMinor === apiMinor);
  }

  // 2. Test firmware/API detection across all 5 firmware families
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Official", firmware_api_major: "88", firmware_api_minor: "2" }).id,
    "ofw_api88"
  );
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Official", firmware_api_major: "90", firmware_api_minor: "2" }).id,
    "arf_api90"
  );
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Official", firmware_api_major: "89", firmware_api_minor: "5" }).id,
    "arf_api89"
  );
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Momentum", firmware_version: "mntm-012", firmware_api_major: "87", firmware_api_minor: "1" }).id,
    "momentum_api87"
  );
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Momentum", firmware_version: "mntm-010", firmware_api_major: "86", firmware_api_minor: "0" }).id,
    "momentum_api86"
  );
  const oldMntm = selectBridgeFapVariant({ firmware_origin_fork: "Momentum", firmware_api_major: "79" });
  assert.equal(oldMntm.supported, false);
  assert.ok(/not supported|unsupported/i.test(oldMntm.warning));

  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Unleashed", firmware_version: "unlshd-095", firmware_api_major: "88", firmware_api_minor: "26" }).id,
    "unleashed_api88"
  );
  assert.equal(
    selectBridgeFapVariant({ firmware_origin_fork: "Unleashed", firmware_version: "unlshd-086", firmware_api_major: "87", firmware_api_minor: "6" }).id,
    "unleashed_api87"
  );
  assert.equal(
    selectBridgeFapVariant({
      firmware_origin_fork: "The_Doctors_Firmware",
      firmware_version: "doctor-005",
      firmware_api_major: "87",
      firmware_api_minor: "1",
      firmware_sdk_major: "90",
      firmware_sdk_minor: "10",
    }).id,
    "doctor_005_api90"
  );
  assert.equal(
    selectBridgeFapVariant({
      firmware_origin_fork: "The_Doctors_Firmware",
      firmware_version: "doctor-004",
      firmware_api_major: "87",
      firmware_sdk_major: "90",
      firmware_sdk_minor: "7",
    }).id,
    "doctor_004_api90"
  );

  // 3. Equal-byte-size SD collision test (ofw_api88 vs arf_api90 have same byte size 23884B)
  const ofwBytes = new Uint8Array(fs.readFileSync(path.resolve(distDir, getBridgeFapVariantById("ofw_api88").file)));
  const arf90Bytes = new Uint8Array(fs.readFileSync(path.resolve(distDir, getBridgeFapVariantById("arf_api90").file)));
  assert.equal(ofwBytes.length, arf90Bytes.length, "Test assumes equal byte length to prove .variant prevents false skip");

  const arfPort = new FakeFlipperSerialPort();
  arfPort.infoDeviceText =
    "hardware_name: ArfTest\r\n" +
    "firmware_origin_fork: Official\r\n" +
    "firmware_api_major: 90\r\n" +
    "firmware_api_minor: 2\r\n" +
    "hardware_target: 7\r\n";
  // Pre-seed SD with OFW 88 binary of identical size
  arfPort.vfs.set("/ext/apps/Sub-GHz/pp_bridge.fap", Buffer.from(ofwBytes));

  const arfRadio = new FlipperSerialRadio();
  await arfRadio.connect(arfPort);
  const chosenArf = selectBridgeFapVariant(arfRadio.deviceInfo);
  assert.equal(chosenArf.id, "arf_api90");

  const arfInstall = await arfRadio.installAndLaunchBridge({ bytes: arf90Bytes, variant: "arf_api90" });
  assert.equal(arfInstall.installed, true, "Must replace equal-size wrong-API .fap on SD card");
  assert.equal(Buffer.compare(arfPort.vfs.get("/ext/apps/Sub-GHz/pp_bridge.fap"), Buffer.from(arf90Bytes)), 0);
  const arfRepeat = await arfRadio.installAndLaunchBridge({ bytes: arf90Bytes, variant: "arf_api90" });
  assert.equal(arfRepeat.installed, false, "Matching .variant and size must skip duplicate upload");

  // API Mismatch loader error propagation
  arfPort.emitBridgeExit();
  await sleep(20);
  arfPort.loaderErrorOutput = "API Mismatch: App Too Old";
  await assert.rejects(
    () => arfRadio.installAndLaunchBridge({ bytes: ofwBytes, variant: "ofw_api88" }, { force: true }),
    /loader failed|Mismatch|Too Old/i
  );
  await arfRadio.disconnect();

  // 4. Doctor-005 Keystore ABI guard + automatic upgrade from mismatched ks=furi / v1 bridge
  const doc5Bytes = new Uint8Array(fs.readFileSync(path.resolve(distDir, getBridgeFapVariantById("doctor_005_api90").file)));
  const docPort = new FakeFlipperSerialPort();
  docPort.infoDeviceText =
    "hardware_name: Doc5Test\r\n" +
    "firmware_origin_fork: The_Doctors_Firmware\r\n" +
    "firmware_version: doctor-005\r\n" +
    "firmware_api_major: 87\r\n" +
    "firmware_api_minor: 1\r\n" +
    "firmware_sdk_major: 90\r\n" +
    "firmware_sdk_minor: 10\r\n";
  docPort.bridgeLoaded = true;
  docPort.bridgeVersion = 2;
  docPort.bridgeKsAbi = "furi"; // Wrong KS ABI running (e.g. manual OFW v2 .fap on Doctor-005!)

  const docRadio = new FlipperSerialRadio();
  await docRadio.connect(docPort);
  assert.equal(docRadio.bridgeKsAbi, "furi");

  // Direct keystore unlock must refuse ks=furi on Doctor-005 BEFORE triggering BusFault!
  await assert.rejects(() => docRadio.unlockKeystores(), /Keystore ABI mismatch|Install & Start/i);

  // Installing doctor_005_api90 closes wrong bridge, uploads ks=cstr build, and unlocks keystores cleanly
  docPort.vfs.set("/ext/apps/Sub-GHz/pp_bridge.fap", Buffer.from(ofwBytes));
  const upgradeRes = await docRadio.installAndLaunchBridge({ bytes: doc5Bytes, variant: "doctor_005_api90" }, { force: true });
  assert.equal(upgradeRes.installed, true);
  docPort.bridgeKsAbi = "cstr";
  await docRadio.probeBridge();
  assert.equal(docRadio.bridgeKsAbi, "cstr");

  const docKs = await docRadio.unlockKeystores({
    stdAssetsBytes: Buffer.from("Filetype: Flipper SubGhz Keystore File\nVersion: 0\nEncryption: 1\n"),
  });
  assert.equal(docKs.stdKeyCount, 2);
  await docRadio.disconnect();

  console.log("=== ALL MULTI-FIRMWARE .FAP TESTS PASSED! ===");
}

async function runReliabilityRegressionTests() {
  console.log("=== Testing FlipperSerialRadio Reliability & TX_DATA Regression Guards ===");

  const distDir = path.resolve(import.meta.dirname, "../dist");
  const realFapBytes = new Uint8Array(fs.readFileSync(path.join(distDir, "pp_bridge.fap")));
  assert.ok(realFapBytes.includes(0x03), "Real ELF .fap must contain 0x03 bytes for binary fallback guard test");

  // 1. connect() CLI wake failure must cleanly unlock & close port so subsequent connect() succeeds
  const silentPort = new FakeFlipperSerialPort();
  silentPort.silentCli = true;
  const radio = new FlipperSerialRadio();
  await assert.rejects(() => radio.connect(silentPort, { wakeTimeoutMs: 60 }), /timeout/i);
  assert.equal(radio.connected, false, "Failed connect() must reset connected=false");
  assert.equal(radio.port, null, "Failed connect() must release port reference");
  assert.equal(silentPort.closed, true, "Failed connect() must close underlying serial port");

  // Subsequent connect() on healthy port must work cleanly
  const port = new FakeFlipperSerialPort();
  await radio.connect(port);
  assert.equal(radio.connected, true);

  // 2. _resolvePresetSpec("", customHex) must resolve to CUSTOM rather than silently dropping hex
  const hondaHex = "020D034708320B06153514001300120011321067181819161D921C401B0320FB22102156000000C0000000000000";
  const resolvedEmptyPreset = radio._resolvePresetSpec("", hondaHex);
  assert.equal(resolvedEmptyPreset.token, `CUSTOM ${hondaHex}`);
  assert.equal(resolvedEmptyPreset.customHex, hondaHex);

  // 3. Binary .fap upload must refuse text-only `storage write` fallback when bytes contain 0x03
  port.legacyStorageOnly = true;
  await assert.rejects(
    () => radio.installAndLaunchBridge(realFapBytes, { force: true }),
    /storage write_chunk|binary/i
  );
  assert.equal(port.vfs.has("/ext/apps/Sub-GHz/pp_bridge.fap"), false, "Must not write truncated binary .fap via storage write");
  port.legacyStorageOnly = false;

  // 4. Bridge TX_DATA full 48-pulse streaming vs legacy argv[8] 7-pulse adaptive fallback
  await radio.installAndLaunchBridge(realFapBytes);
  await radio.startRx(433920000, { customPreset: "AM650" });

  // Build 100 distinct pulse timings (50 HIGH/LOW pairs, ends LOW so no extra -10000 appended)
  const levels = new Uint8Array(100);
  const durs = new Uint32Array(100);
  const expectedSigned = [];
  for (let i = 0; i < 100; i++) {
    levels[i] = i % 2 === 0 ? 1 : 0;
    durs[i] = 200 + i * 7;
    expectedSigned.push(levels[i] ? durs[i] : -durs[i]);
  }

  // 4a. Full bridge (48 pulses/line): 100 pulses -> 3 TX_DATA commands (48 + 48 + 4)
  port.maxTxDataTokens = Infinity;
  const logStartFull = port.sessionLog.length;
  await radio.transmitSub({
    freqHz: 433920000,
    presetName: "AM650",
    levels,
    durs,
    repeat: 1,
  });
  const fullTxDataLines = port.sessionLog.slice(logStartFull).filter((l) => l.startsWith("TX_DATA "));
  assert.equal(fullTxDataLines.length, 3, "Full bridge should stream 100 pulses in 3 TX_DATA lines (48+48+4)");
  assert.deepEqual(port.txHistory.at(-1).pulses, expectedSigned, "All 100 pulses must match verbatim");

  // 4b. Legacy argv[8] bridge (max 7 pulses/line): must adapt automatically and deliver ALL 100 pulses intact!
  port.maxTxDataTokens = 7;
  const logStartLegacy = port.sessionLog.length;
  await radio.transmitSub({
    freqHz: 433920000,
    presetName: "AM650",
    levels,
    durs,
    repeat: 1,
  });
  const legacyTxDataLines = port.sessionLog.slice(logStartLegacy).filter((l) => l.startsWith("TX_DATA "));
  assert.ok(legacyTxDataLines.length >= 15, "Legacy argv[8] bridge must adapt to 7 pulses/line");
  assert.deepEqual(
    port.txHistory.at(-1).pulses,
    expectedSigned,
    "Adaptive TX_DATA chunking must preserve 100% of pulses even against legacy argv[8] bridge .fap"
  );
  port.maxTxDataTokens = Infinity;

  // 4c. Stalled bridge returning zero progress must throw instead of silently transmitting broken RF
  port.stallTxData = true;
  await assert.rejects(
    () =>
      radio.transmitSub({
        freqHz: 433920000,
        presetName: "AM650",
        levels: new Uint8Array([1, 0]),
        durs: new Uint32Array([400, 400]),
      }),
    /TX_DATA count mismatch/i
  );
  port.stallTxData = false;
  assert.equal(radio.mode, "rx_bridge", "Mode recovers to rx_bridge when session stays open");

  // 4d. Mid-TX bridge exit (EVT BYE) must leave mode="idle", NOT falsely "rx_bridge"
  port.exitOnTxData = true;
  await assert.rejects(
    () =>
      radio.transmitSub({
        freqHz: 433920000,
        presetName: "AM650",
        levels: new Uint8Array([1, 0]),
        durs: new Uint32Array([400, 400]),
      }),
    /exited Bridge/i
  );
  assert.equal(radio.sessionActive, false);
  assert.equal(radio.mode, "idle", "Must not restore rx_bridge after bridge session exited mid-TX");

  await radio.disconnect();
  console.log("=== ALL RELIABILITY & TX_DATA REGRESSION TESTS PASSED! ===");
}

const __isMainScript =
  process.argv[1] &&
  path.resolve(fileURLToPath(import.meta.url)) === path.resolve(process.argv[1]);

if (__isMainScript) {
  await runTests();
  await runBridgeTests();
  await runMultiFirmwareBridgeTests();
  await runReliabilityRegressionTests();
}

