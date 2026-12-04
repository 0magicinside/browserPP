// Real Flipper Zero USB Serial (CLI) Bridge for Browser Web Serial API
// Drives `subghz rx_raw` (live pulse streaming) and `subghz tx_from_file` (real TX)
// strictly against genuine Flipper Zero hardware over navigator.serial (230400 baud).

const utf8Enc = new TextEncoder();

export function formatRawSubText({ freqHz, presetName, customPresetHex, levels, durs }) {
  const resolvedPreset = presetName || "FuriHalSubGhzPresetOok650Async";
  const lines = [
    "Filetype: Flipper SubGhz RAW File",
    "Version: 1",
    `Frequency: ${Math.round(freqHz || 433920000)}`,
    `Preset: ${resolvedPreset}`,
  ];
  if (resolvedPreset === "FuriHalSubGhzPresetCustom" && customPresetHex) {
    const cleanHex = String(customPresetHex).replace(/\s+/g, "").toUpperCase();
    const pairs = cleanHex.match(/.{1,2}/g) || [];
    lines.push("Custom_preset_module: CC1101");
    lines.push(`Custom_preset_data: ${pairs.join(" ")}`);
  }
  lines.push("Protocol: RAW");
  let row = [];
  for (let i = 0; i < durs.length; i++) {
    const val = levels[i] ? durs[i] : -durs[i];
    row.push(String(val));
    if (row.length >= 256) {
      lines.push(`RAW_Data: ${row.join(" ")}`);
      row = [];
    }
  }
  row.push("-30000");
  lines.push(`RAW_Data: ${row.join(" ")}`);
  lines.push("");
  return lines.join("\n");
}

function stripAnsi(str) {
  // eslint-disable-next-line no-control-regex
  return str.replace(/\x1b\[[0-9;?]*[ -/]*[@-~]/g, "");
}

const PP_BRIDGE_FAP_PATH = '/ext/apps/Sub-GHz/pp_bridge.fap';
const PP_BRIDGE_VARIANT_PATH = '/ext/apps_data/pp_bridge/.variant';
const PP_BRIDGE_MIN_VERSION = 2;

export const BRIDGE_FAP_VARIANTS = [
  {
    id: 'ofw_api88',
    label: 'Official FW 1.4+ / 1.5.x (API 88)',
    file: './faps/pp_bridge_ofw_api88.fap',
    firmware: 'Official',
    apiMajor: 88,
    compatMajor: 88,
  },
  {
    id: 'arf_api90',
    label: 'Flipper-ARF main / dev (API 90)',
    file: './faps/pp_bridge_arf_api90.fap',
    firmware: 'Flipper-ARF',
    apiMajor: 90,
    compatMajor: 90,
  },
  {
    id: 'arf_api89',
    label: 'Flipper-ARF older dev (API 89)',
    file: './faps/pp_bridge_arf_api89.fap',
    firmware: 'Flipper-ARF',
    apiMajor: 89,
    compatMajor: 89,
  },
  {
    id: 'momentum_api87',
    label: 'Momentum mntm-012 / dev (API 87)',
    file: './faps/pp_bridge_momentum_api87.fap',
    firmware: 'Momentum',
    apiMajor: 87,
    compatMajor: 87,
  },
  {
    id: 'momentum_api86',
    label: 'Momentum mntm-010 / mntm-011 (API 86)',
    file: './faps/pp_bridge_momentum_api86.fap',
    firmware: 'Momentum',
    apiMajor: 86,
    compatMajor: 86,
  },
  {
    id: 'unleashed_api88',
    label: 'Unleashed unlshd-090..095 / dev (API 88)',
    file: './faps/pp_bridge_unleashed_api88.fap',
    firmware: 'Unleashed',
    apiMajor: 88,
    compatMajor: 88,
  },
  {
    id: 'unleashed_api87',
    label: 'Unleashed unlshd-083..089 (API 87)',
    file: './faps/pp_bridge_unleashed_api87.fap',
    firmware: 'Unleashed',
    apiMajor: 87,
    compatMajor: 87,
  },
  {
    id: 'doctor_005_api90',
    label: 'Doctor FW doctor-005+ / dev (API 90, Keystore v2 ABI)',
    file: './faps/pp_bridge_doctor_005_api90.fap',
    firmware: 'The_Doctors_Firmware',
    apiMajor: 90,
    compatMajor: 87,
    ksAbi: 'cstr',
  },
  {
    id: 'doctor_004_api90',
    label: 'Doctor FW doctor-001..004 (API 90)',
    file: './faps/pp_bridge_doctor_004_api90.fap',
    firmware: 'The_Doctors_Firmware',
    apiMajor: 90,
    compatMajor: 87,
    ksAbi: 'furi',
  },
];

const VARIANT_BY_ID = new Map(BRIDGE_FAP_VARIANTS.map((v) => [v.id, v]));

export function getBridgeFapVariantById(id) {
  return VARIANT_BY_ID.get(id) || VARIANT_BY_ID.get('ofw_api88');
}

export function selectBridgeFapVariant(deviceInfo = {}) {
  const forkRaw = String(deviceInfo.firmware_origin_fork || '').trim();
  const fork = forkRaw.toLowerCase();
  const verRaw = String(deviceInfo.firmware_version || '').trim();
  const ver = verRaw.toLowerCase();

  const hwTarget = parseInt(deviceInfo.hardware_target ?? deviceInfo.firmware_target ?? '', 10);
  if (Number.isFinite(hwTarget) && hwTarget !== 7) {
    return {
      ...getBridgeFapVariantById('ofw_api88'),
      exactMatch: false,
      supported: false,
      detectedSummary: `Target f${hwTarget} (unsupported; Flipper Zero f7 required)`,
      warning: `Unsupported Flipper hardware target f${hwTarget}; .fap builds require target f7.`,
    };
  }

  const parseIntOrNaN = (val) => {
    if (val === undefined || val === null || val === '') return NaN;
    const n = parseInt(String(val), 10);
    return Number.isFinite(n) ? n : NaN;
  };

  const sdkMajor = parseIntOrNaN(deviceInfo.firmware_sdk_major ?? deviceInfo.firmware_api_major);
  const sdkMinor = parseIntOrNaN(deviceInfo.firmware_sdk_minor ?? deviceInfo.firmware_api_minor);
  const apiMajor = parseIntOrNaN(deviceInfo.firmware_api_major);
  const effectiveMajor = Number.isFinite(sdkMajor) ? sdkMajor : apiMajor;

  let chosen = null;
  let exactMatch = true;
  let supported = true;
  let warning = '';

  if (fork.includes('doctor') || ver.includes('doctor')) {
    if (
      /doctor-00[1-4]\b/.test(ver) ||
      (sdkMajor === 90 && Number.isFinite(sdkMinor) && sdkMinor < 10)
    ) {
      chosen = getBridgeFapVariantById('doctor_004_api90');
    } else if (
      (Number.isFinite(sdkMajor) && sdkMajor >= 90) ||
      /doctor-(?:00[5-9]|0[1-9]\d|[1-9]\d\d)\b/.test(ver) ||
      !Number.isFinite(sdkMajor)
    ) {
      chosen = getBridgeFapVariantById('doctor_005_api90');
      if (!Number.isFinite(sdkMajor)) exactMatch = false;
    } else {
      chosen = getBridgeFapVariantById('doctor_005_api90');
      exactMatch = false;
      supported = false;
      warning = `Doctor FW API ${sdkMajor}.${Number.isFinite(sdkMinor) ? sdkMinor : '?'} is older than supported doctor-001+ builds.`;
    }
  } else if (fork.includes('momentum') || /\bmntm[-_ ]/.test(ver)) {
    if (effectiveMajor === 87) {
      chosen = getBridgeFapVariantById('momentum_api87');
    } else if (effectiveMajor === 86) {
      chosen = getBridgeFapVariantById('momentum_api86');
    } else if (!Number.isFinite(effectiveMajor)) {
      chosen = getBridgeFapVariantById('momentum_api87');
      exactMatch = false;
    } else {
      chosen = getBridgeFapVariantById('momentum_api87');
      exactMatch = false;
      supported = false;
      warning = `Momentum API ${effectiveMajor} is not supported (requires mntm-010/011 API 86 or mntm-012 API 87).`;
    }
  } else if (fork.includes('unleashed') || /\bunlshd[-_ ]/.test(ver)) {
    if (effectiveMajor === 88) {
      chosen = getBridgeFapVariantById('unleashed_api88');
    } else if (effectiveMajor === 87) {
      chosen = getBridgeFapVariantById('unleashed_api87');
    } else if (!Number.isFinite(effectiveMajor)) {
      chosen = getBridgeFapVariantById('unleashed_api88');
      exactMatch = false;
    } else {
      chosen = getBridgeFapVariantById('unleashed_api88');
      exactMatch = false;
      supported = false;
      warning = `Unleashed API ${effectiveMajor} is not supported (requires API 87 or 88).`;
    }
  } else {
    // Official FW and Official-origin forks like D4C1-Labs/Flipper-ARF
    if (effectiveMajor === 90) {
      chosen = getBridgeFapVariantById('arf_api90');
    } else if (effectiveMajor === 89) {
      chosen = getBridgeFapVariantById('arf_api89');
    } else if (effectiveMajor === 88) {
      chosen = getBridgeFapVariantById('ofw_api88');
    } else if (effectiveMajor === 87) {
      chosen = getBridgeFapVariantById('unleashed_api87');
    } else if (!Number.isFinite(effectiveMajor)) {
      chosen = getBridgeFapVariantById('ofw_api88');
      exactMatch = false;
    } else {
      chosen = getBridgeFapVariantById(effectiveMajor > 90 ? 'arf_api90' : 'ofw_api88');
      exactMatch = false;
      supported = false;
      warning = `Firmware API ${effectiveMajor} is outside built targets (API 86–90).`;
    }
  }

  const sdkStr = Number.isFinite(sdkMajor)
    ? `${sdkMajor}.${Number.isFinite(sdkMinor) ? sdkMinor : 0}`
    : '?';
  const forkDisp = forkRaw || verRaw || 'Flipper Zero';
  const detectedSummary = `${forkDisp}${verRaw && verRaw !== forkRaw ? ` ${verRaw}` : ''} · SDK ${sdkStr} -> ${chosen.id}`;

  return {
    ...chosen,
    exactMatch,
    supported,
    detectedSummary,
    warning,
  };
}

export class FlipperSerialRadio {
  constructor({ onPulses, onRssi, onLog, onState, onDeviceInfo } = {}) {
    this.onPulses = onPulses || (() => {});
    this.onRssi = onRssi || (() => {});
    this.onLog = onLog || (() => {});
    this.onState = onState || (() => {});
    this.onDeviceInfo = onDeviceInfo || (() => {});
    this.bridgeActive = false;
    this.bridgeVersion = 0;
    this.bridgeVariant = '';
    this.bridgeKsAbi = '';
    this.sessionActive = false;
    this._sessionCmdWaiter = null;
    this._sessionLineBuf = "";
    this._ksCollect = null;
    this.lastRssi = -108.0;
    this.lastPresetLabel = "";

    this.port = null;
    this.reader = null;
    this.writer = null;
    this.readLoopPromise = null;

    this.connected = false;
    this.mode = "idle"; // "idle" | "cmd" | "rx_raw" | "rx_bridge" | "tx"
    this.rxFreq = 433920000;
    this.lastRxOpts = { extDevice: false, customPreset: "", customPresetHex: "" };
    this.pulseCount = 0;
    this.overrunCount = 0;
    this.deviceInfo = {};

    this.textDecoder = new TextDecoder("utf-8", { fatal: false });
    this.rxLineAccum = "";
    this.rxTokenTail = "";
    this.rxBatch = [];
    this.rxFlushTimer = null;
    this.rxBannerSeen = false;

    this.waiter = null; // { check(buf), resolve, reject, timer, buf }
    this.opChain = Promise.resolve();
    this._onDisconnectBound = () => {
      if (this.connected) {
        this._log("Flipper USB Serial disconnected", true);
        this._forceCleanup();
      }
    };
  }

  static isSupported() {
    return typeof navigator !== "undefined" && Boolean(navigator.serial);
  }

  _log(msg, isError = false) {
    this.onLog(msg, isError);
  }

  _emitState() {
    this.onState({
      supported: FlipperSerialRadio.isSupported(),
      connected: this.connected,
      mode: this.mode,
      rxFreq: this.rxFreq,
      pulseCount: this.pulseCount,
      overrunCount: this.overrunCount,
      deviceInfo: this.deviceInfo,
      bridgeActive: this.bridgeActive,
      bridgeVersion: this.bridgeVersion,
      bridgeVariant: this.bridgeVariant,
      bridgeKsAbi: this.bridgeKsAbi,
      sessionActive: this.sessionActive,
      lastRssi: this.lastRssi,
      lastPresetLabel: this.lastPresetLabel,
    });
  }

  _enqueueOp(fn) {
    const p = this.opChain.then(fn, fn);
    this.opChain = p.catch(() => {});
    return p;
  }

  async connect(customPort = null, opts = {}) {
    return this._enqueueOp(async () => {
      if (this.connected) return this.deviceInfo;
      if (!customPort && !FlipperSerialRadio.isSupported()) {
        throw new Error(
          "Web Serial API not available (requires Chrome/Edge over HTTPS or localhost; unsupported on Firefox/iOS)."
        );
      }

      const port = customPort || (await navigator.serial.requestPort());
      await port.open({ baudRate: 230400, bufferSize: 65536 });

      this.port = port;
      try {
        this.writer = port.writable.getWriter();
        this.reader = port.readable.getReader();
        this.connected = true;
        this.mode = "idle";
        this.bridgeActive = false;
        this.bridgeVersion = 0;
        this.bridgeVariant = "";
        this.bridgeKsAbi = "";
        this.sessionActive = false;
        this._sessionCmdWaiter = null;
        this._sessionLineBuf = "";
        this._ksCollect = null;
        this.lastRssi = -108.0;
        this.lastPresetLabel = "";
        this.rxLineAccum = "";
        this.rxTokenTail = "";
        this.rxBatch = [];
        this.pulseCount = 0;
        this.overrunCount = 0;
        this.deviceInfo = {};

        if (port.addEventListener) {
          port.addEventListener("disconnect", this._onDisconnectBound);
        }

        this.readLoopPromise = this._readLoop();
        this._emitState();

        // Wake CLI prompt cleanly (Ctrl+C + Enter) - arm waiter BEFORE writing bytes
        const wakeTimeoutMs = opts.wakeTimeoutMs || 1500;
        try {
          await this._writeAndWait(new Uint8Array([0x03, 0x0d]), /(?:^|\n)>:\s*$/, wakeTimeoutMs);
        } catch {
          // Send another Enter once if Flipper console was asleep
          await this._writeAndWait(utf8Enc.encode("\r"), /(?:^|\n)>:\s*$/, wakeTimeoutMs);
        }

        // Probe hardware & firmware details cleanly without failing if format differs
        try {
          const out = await this._sendCommandRaw("info device", 1500);
          const info = {};
          for (const line of out.split(/\r?\n/)) {
            const m = line.match(/^\s*([a-z0-9_.]+)\s*:\s*(.+)\s*$/i);
            if (m) info[m[1]] = m[2].trim();
          }
          this.deviceInfo = info;
          this.onDeviceInfo(info);
          const name = info.hardware_name || info.hardware_model || "Flipper Zero";
          const fw = info.firmware_version || info.firmware_origin_fork || "";
          const sel = selectBridgeFapVariant(info);
          this._log(`Connected via Web Serial: ${name}${fw ? ` (${fw})` : ""} · ${sel.detectedSummary}`);
        } catch {
          this._log("Connected to Flipper CLI via Web Serial (230400 baud)");
        }

        if (opts.probeBridge !== false) {
          await this._probeBridgeUnlocked();
        }

        this._emitState();
        return this.deviceInfo;
      } catch (err) {
        await this._forceCleanup();
        throw err;
      }
    });
  }

  async disconnect() {
    if (!this.connected && !this.port) return;
    try {
      if (this.mode === "rx_raw" || this.mode === "rx_bridge") {
        await this.stopRx();
      }
      if (this.sessionActive) {
        await this._enqueueOp(async () => {
          await this._exitSessionUnlocked();
        });
      }
    } catch {
      // ignore stop errors while disconnecting
    }
    await this._forceCleanup();
    this._log("Disconnected Flipper Zero Web Serial");
  }

  async _forceCleanup() {
    clearTimeout(this.rxFlushTimer);
    this.rxFlushTimer = null;
    this.connected = false;
    this.mode = "idle";
    this.bridgeActive = false;
    this.bridgeVersion = 0;
    this.bridgeVariant = "";
    this.bridgeKsAbi = "";
    this.sessionActive = false;
    this._sessionLineBuf = "";

    if (this._sessionCmdWaiter) {
      clearTimeout(this._sessionCmdWaiter.timer);
      this._sessionCmdWaiter.reject(new Error("Serial port closed"));
      this._sessionCmdWaiter = null;
    }
    if (this._ksCollect) {
      clearTimeout(this._ksCollect.timer);
      this._ksCollect.reject(new Error("Serial port closed"));
      this._ksCollect = null;
    }
    if (this.waiter) {
      clearTimeout(this.waiter.timer);
      this.waiter.reject(new Error("Serial port closed"));
      this.waiter = null;
    }

    const reader = this.reader;
    this.reader = null;
    if (reader) {
      try {
        await reader.cancel();
      } catch {
        // ignore
      }
      try {
        reader.releaseLock();
      } catch {
        // ignore
      }
    }

    const writer = this.writer;
    this.writer = null;
    if (writer) {
      try {
        await writer.close();
      } catch {
        // ignore
      }
      try {
        writer.releaseLock();
      } catch {
        // ignore
      }
    }

    const port = this.port;
    this.port = null;
    if (port) {
      if (port.removeEventListener) {
        port.removeEventListener("disconnect", this._onDisconnectBound);
      }
      try {
        await port.close();
      } catch {
        // ignore
      }
    }

    this._emitState();
  }

  async _writeBytes(uint8) {
    if (!this.writer) throw new Error("Serial writer not ready");
    await this.writer.write(uint8);
  }

  _waitForText(regexOrFn, timeoutMs = 2000) {
    return new Promise((resolve, reject) => {
      if (!this.connected) {
        reject(new Error("Not connected"));
        return;
      }
      if (this.waiter) {
        clearTimeout(this.waiter.timer);
        const prev = this.waiter;
        this.waiter = null;
        prev.reject(new Error("Superseded by newer serial command"));
      }
      const check =
        typeof regexOrFn === "function" ? regexOrFn : (buf) => regexOrFn.test(buf);

      const timer = setTimeout(() => {
        const buf = this.waiter ? this.waiter.buf : "";
        this.waiter = null;
        reject(new Error(`Serial CLI timeout (${timeoutMs}ms): ${buf.slice(-120)}`));
      }, timeoutMs);

      this.waiter = { buf: "", check, resolve, reject, timer };
    });
  }

  async _writeAndWait(bytes, regexOrFn, timeoutMs = 2000) {
    if (!this.connected) throw new Error("Not connected");
    const p = this._waitForText(regexOrFn, timeoutMs);
    const armedWaiter = this.waiter;
    try {
      await this._writeBytes(bytes);
    } catch (err) {
      if (this.waiter === armedWaiter && armedWaiter) {
        clearTimeout(armedWaiter.timer);
        this.waiter = null;
      }
      p.catch(() => {});
      throw err;
    }
    return await p;
  }

  async _sendCommandRaw(cmd, timeoutMs = 2500) {
    return await this._writeAndWait(
      utf8Enc.encode(cmd + "\r"),
      /(?:^|\n)>:\s*$/,
      timeoutMs
    );
  }

  _sendSessionCmd(cmd, timeoutMs = 3000) {
    return new Promise((resolve, reject) => {
      if (!this.connected || !this.sessionActive) {
        reject(new Error("Bridge session not active"));
        return;
      }
      if (this._sessionCmdWaiter) {
        reject(new Error("Concurrent bridge command in flight"));
        return;
      }
      const timer = setTimeout(() => {
        this._sessionCmdWaiter = null;
        reject(new Error(`Bridge command timeout (${timeoutMs}ms): ${cmd.split(" ")[0]}`));
      }, timeoutMs);
      this._sessionCmdWaiter = { resolve, reject, timer };
      this._writeBytes(utf8Enc.encode(cmd + "\r")).catch((err) => {
        if (this._sessionCmdWaiter) {
          clearTimeout(this._sessionCmdWaiter.timer);
          this._sessionCmdWaiter = null;
          reject(err);
        }
      });
    });
  }

  _sendKsCmd(cmd, kind, timeoutMs = 6000) {
    return new Promise((resolve, reject) => {
      if (!this.connected || !this.sessionActive) {
        reject(new Error("Bridge session not active"));
        return;
      }
      if (this._ksCollect || this._sessionCmdWaiter) {
        reject(new Error("Concurrent keystore/bridge command in flight"));
        return;
      }
      const timer = setTimeout(() => {
        this._ksCollect = null;
        reject(new Error(`Keystore command timeout (${timeoutMs}ms): ${cmd}`));
      }, timeoutMs);
      this._ksCollect = {
        kind,
        expected: -1,
        lines: [],
        resolve,
        reject,
        timer,
      };
      this._writeBytes(utf8Enc.encode(cmd + "\r")).catch((err) => {
        if (this._ksCollect) {
          clearTimeout(this._ksCollect.timer);
          this._ksCollect = null;
          reject(err);
        }
      });
    });
  }

  async _probeBridgeUnlocked() {
    if (!this.connected) return false;
    if (this.sessionActive) {
      try {
        const line = await this._sendSessionCmd("PING", 1000);
        const m = line.match(/^PONG\s+pp_bridge\s+(\d+)(?:\s+ks=([a-z0-9_]+))?/i);
        if (m) {
          this.bridgeActive = true;
          this.bridgeVersion = parseInt(m[1], 10) || 1;
          this.bridgeKsAbi = m[2] ? m[2].toLowerCase() : "";
          return true;
        }
      } catch {
        return false;
      }
    }
    try {
      const out = stripAnsi(await this._sendCommandRaw("pp_bridge ping", 600));
      const m = out.match(/PONG\s+pp_bridge\s+(\d+)(?:\s+ks=([a-z0-9_]+))?/i);
      if (m) {
        this.bridgeActive = true;
        this.bridgeVersion = parseInt(m[1], 10) || 1;
        this.bridgeKsAbi = m[2] ? m[2].toLowerCase() : "";
        const abiSuffix = this.bridgeKsAbi ? ` [${this.bridgeKsAbi}]` : "";
        this._log(`ProtoPirate Bridge v${this.bridgeVersion}${abiSuffix} detected (FM/2FSK/Custom/Keystore ready)`);
        return true;
      }
    } catch {
      // Legacy Flipper firmware without pp_bridge.fap loaded — stay in CLI mode cleanly
    }
    this.bridgeActive = false;
    this.bridgeVersion = 0;
    this.bridgeKsAbi = "";
    return false;
  }

  async _enterSessionUnlocked() {
    if (!this.connected) throw new Error("Flipper not connected");
    if (this.sessionActive) return true;
    if (!this.bridgeActive) {
      const ok = await this._probeBridgeUnlocked();
      if (!ok) {
        throw new Error("ProtoPirate Bridge .fap is not active on Flipper Zero");
      }
    }
    const clean = stripAnsi(
      await this._writeAndWait(
        utf8Enc.encode("pp_bridge session\r"),
        (buf) => {
          const c = stripAnsi(buf);
          return (
            /(?:^|\n)OK SESSION \d+\r?\n/.test(c) ||
            /(?:^|\n)ERR [^\r\n]+\r?\n/.test(c) ||
            /(?:^|\n)>:\s*$/.test(c)
          );
        },
        2500
      )
    );
    const m = clean.match(/(?:^|\n)OK SESSION (\d+)\r?\n([\s\S]*)$/);
    if (!m) {
      throw new Error(`Failed to open Bridge session: ${clean.trim()}`);
    }
    this.bridgeVersion = parseInt(m[1], 10) || this.bridgeVersion || 1;
    this.sessionActive = true;
    this._sessionLineBuf = "";
    if (m[2]) {
      this._feedSessionFragment(m[2]);
    }
    this._emitState();
    return true;
  }

  async _exitSessionUnlocked() {
    if (!this.connected || !this.sessionActive) return;
    if (this.mode === "rx_bridge") {
      try {
        await this._sendSessionCmd("RX_STOP", 1500);
      } catch {
        // ignore
      }
      this.mode = "idle";
    }
    this.sessionActive = false;
    this._sessionLineBuf = "";
    try {
      await this._writeAndWait(utf8Enc.encode("QUIT\r"), /(?:^|\n)>:\s*$/, 2000);
    } catch {
      try {
        await this._writeAndWait(new Uint8Array([0x03]), /(?:^|\n)>:\s*$/, 1200);
      } catch {
        // ignore
      }
    }
    this._emitState();
  }

  async _mkdirRecursive(dirPath) {
    const parts = dirPath.split("/").filter(Boolean);
    let cur = "";
    for (const part of parts) {
      cur += `/${part}`;
      if (cur === "/ext") continue;
      await this._sendCommandRaw(`storage mkdir ${cur}`, 1500).catch(() => "");
    }
  }

  async _writeFlipperFile(filePath, dataBytes, onProgress = null) {
    const dirIdx = filePath.lastIndexOf("/");
    if (dirIdx > 1) {
      await this._mkdirRecursive(filePath.slice(0, dirIdx));
    }
    await this._sendCommandRaw(`storage remove ${filePath}`, 1500).catch(() => "");

    let usedFallback = false;
    for (let off = 0; off < dataBytes.length; off += 256) {
      const chunk = dataBytes.subarray(off, Math.min(dataBytes.length, off + 256));
      const ans = stripAnsi(
        await this._writeAndWait(
          utf8Enc.encode(`storage write_chunk ${filePath} ${chunk.length}\r`),
          (buf) => {
            const c = stripAnsi(buf);
            return /ready/i.test(c) || /usage|unknown|error/i.test(c) || /(?:^|\n)>:\s*$/.test(c);
          },
          1500
        )
      );
      if (!/ready/i.test(ans)) {
        if (off === 0 && !/^\s*ERR\b/.test(ans) && /unknown|usage/i.test(ans)) {
          usedFallback = true;
          await this._sendCommandRaw(`storage remove ${filePath}`, 1200).catch(() => "");
          break;
        }
        throw new Error(`Flipper storage write_chunk failed for ${filePath}: ${ans.trim()}`);
      }
      const doneOut = stripAnsi(await this._writeAndWait(chunk, /(?:^|\n)>:\s*$/, 3000));
      if (/storage error|error:|failed/i.test(doneOut)) {
        throw new Error(`Flipper storage write error for ${filePath}: ${doneOut.trim()}`);
      }
      if (onProgress) {
        onProgress(Math.min(dataBytes.length, off + chunk.length), dataBytes.length);
      }
    }

    if (usedFallback) {
      if (dataBytes.includes(0x03)) {
        throw new Error(
          `Flipper firmware lacks "storage write_chunk"; cannot safely upload binary file ${filePath} via text-only "storage write"`
        );
      }
      await this._writeAndWait(
        utf8Enc.encode(`storage write ${filePath}\r`),
        /write|ctrl\+c/i,
        1200
      ).catch(() => "");
      for (let off = 0; off < dataBytes.length; off += 128) {
        const end = Math.min(dataBytes.length, off + 128);
        await this._writeBytes(dataBytes.subarray(off, end));
        if (onProgress) onProgress(end, dataBytes.length);
      }
      const finishOut = stripAnsi(
        await this._writeAndWait(new Uint8Array([0x03]), /(?:^|\n)>:\s*$/, 3000)
      );
      if (/storage error|error:|failed/i.test(finishOut)) {
        throw new Error(`Flipper storage write failed for ${filePath}: ${finishOut.trim()}`);
      }
    }
  }

  _resolvePresetSpec(presetInput = "", customPresetHex = "") {
    const cleanHex = String(customPresetHex || "").replace(/\s+/g, "").toUpperCase();
    const raw = String(presetInput || "").trim();
    const upper = raw.toUpperCase();

    if (upper === "AM270" || raw === "FuriHalSubGhzPresetOok270Async") {
      return { token: "AM270", label: "AM270", legacyName: "FuriHalSubGhzPresetOok270Async", customHex: "" };
    }
    if (upper === "AM650" || raw === "FuriHalSubGhzPresetOok650Async") {
      return { token: "AM650", label: "AM650", legacyName: "FuriHalSubGhzPresetOok650Async", customHex: "" };
    }
    if (upper === "FM238" || raw === "FuriHalSubGhzPreset2FSKDev238Async") {
      return { token: "FM238", label: "FM238", legacyName: "FuriHalSubGhzPreset2FSKDev238Async", customHex: "" };
    }
    if (upper === "FM12K" || raw === "FuriHalSubGhzPreset2FSKDev12KAsync") {
      return { token: "FM12K", label: "FM12K", legacyName: "FuriHalSubGhzPreset2FSKDev12KAsync", customHex: "" };
    }
    if (upper === "FM476" || raw === "FuriHalSubGhzPreset2FSKDev476Async") {
      return { token: "FM476", label: "FM476", legacyName: "FuriHalSubGhzPreset2FSKDev476Async", customHex: "" };
    }
    if (upper === "MSK99" || raw === "FuriHalSubGhzPresetMSK99_97KbAsync") {
      return { token: "MSK99", label: "MSK99", legacyName: "FuriHalSubGhzPresetMSK99_97KbAsync", customHex: "" };
    }
    if (upper === "GFSK9" || raw === "FuriHalSubGhzPresetGFSK9_99KbAsync") {
      return { token: "GFSK9", label: "GFSK9", legacyName: "FuriHalSubGhzPresetGFSK9_99KbAsync", customHex: "" };
    }
    if (cleanHex.length >= 20) {
      return {
        token: `CUSTOM ${cleanHex}`,
        label: raw || "CUSTOM",
        legacyName: "FuriHalSubGhzPresetCustom",
        customHex: cleanHex,
      };
    }
    if (raw === "" || upper === "DEFAULT") {
      return { token: "AM650", label: "AM650", legacyName: "", customHex: "" };
    }
    return { token: raw, label: raw, legacyName: raw, customHex: "" };
  }

  async _readBridgeVariantTagUnlocked() {
    const readOut = stripAnsi(
      await this._sendCommandRaw(`storage read ${PP_BRIDGE_VARIANT_PATH}`, 1500).catch(() => "")
    );
    const m = readOut.match(/^\s*(v\d+:[^\r\n]+)\s*$/im);
    return m ? m[1].trim() : "";
  }

  async installAndLaunchBridge(fapSource = "./pp_bridge.fap", opts = {}) {
    return this._enqueueOp(async () => {
      if (!this.connected) throw new Error("Flipper not connected");

      let resolvedSource = fapSource;
      let expectedVariant = opts.variant || "";
      if (
        fapSource &&
        typeof fapSource === "object" &&
        !(fapSource instanceof Uint8Array) &&
        !(fapSource instanceof ArrayBuffer)
      ) {
        expectedVariant = fapSource.variant || expectedVariant;
        resolvedSource = fapSource.bytes || fapSource.url || "./pp_bridge.fap";
      }
      const minVersion = opts.minVersion || PP_BRIDGE_MIN_VERSION;

      if (this.bridgeActive || (await this._probeBridgeUnlocked())) {
        let canReuse = !opts.force && this.bridgeVersion >= minVersion;
        let storedTag = "";
        if (canReuse && expectedVariant) {
          // If CLI is not in session, verify the installed SD card variant matches target firmware ABI
          if (!this.sessionActive) {
            storedTag = await this._readBridgeVariantTagUnlocked();
          } else {
            storedTag = this.bridgeVariant || "";
          }
          if (storedTag && !storedTag.startsWith(`v${PP_BRIDGE_MIN_VERSION}:${expectedVariant}:`)) {
            canReuse = false;
          }
        }
        if (canReuse) {
          if (expectedVariant && !this.bridgeVariant) {
            this.bridgeVariant = expectedVariant;
          }
          await this._enterSessionUnlocked();
          return {
            installed: false,
            launched: true,
            bridgeVersion: this.bridgeVersion,
            variant: expectedVariant || this.bridgeVariant || "",
            ksAbi: this.bridgeKsAbi || "",
          };
        }

        // Running bridge is legacy v1, forced upgrade, or different firmware ABI: exit and close app cleanly
        if (this.sessionActive) {
          await this._exitSessionUnlocked().catch(() => {});
        }
        await this._sendCommandRaw("pp_bridge exit", 1000).catch(() => "");
        await this._sendCommandRaw("loader close", 2000).catch(() => "");
        await new Promise((r) => setTimeout(r, 250));
        this.bridgeActive = false;
        this.bridgeVersion = 0;
        this.bridgeVariant = "";
        this.bridgeKsAbi = "";
        if (await this._probeBridgeUnlocked()) {
          throw new Error(
            `An older or mismatched Bridge .fap (v${this.bridgeVersion}) is still open on Flipper — press [Back] on Flipper to close it, then retry Install & Start.`
          );
        }
      }

      if (this.sessionActive) {
        await this._exitSessionUnlocked();
      }
      if (this.mode === "rx_raw") {
        await this._stopRxUnlocked();
      }

      let fapBytes;
      if (resolvedSource instanceof Uint8Array) {
        fapBytes = resolvedSource;
      } else if (resolvedSource instanceof ArrayBuffer) {
        fapBytes = new Uint8Array(resolvedSource);
      } else {
        const resp = await fetch(resolvedSource);
        if (!resp.ok) {
          throw new Error(`Failed to fetch ${resolvedSource} (${resp.status})`);
        }
        fapBytes = new Uint8Array(await resp.arrayBuffer());
      }
      if (!fapBytes || fapBytes.length < 64) {
        throw new Error("Invalid pp_bridge.fap binary");
      }

      let needUpload = Boolean(opts.force);
      if (!needUpload) {
        const statOut = stripAnsi(
          await this._sendCommandRaw(`storage stat ${PP_BRIDGE_FAP_PATH}`, 1500).catch(() => "")
        );
        const sm = statOut.match(/Size:\s*(\d+)/i);
        const existingSize = sm ? parseInt(sm[1], 10) : -1;
        if (existingSize !== fapBytes.length) {
          needUpload = true;
        } else if (expectedVariant) {
          const storedTag = await this._readBridgeVariantTagUnlocked();
          if (storedTag !== `v${PP_BRIDGE_MIN_VERSION}:${expectedVariant}:${fapBytes.length}`) {
            needUpload = true;
          }
        }
      }

      if (needUpload) {
        const tagDesc = expectedVariant ? ` [${expectedVariant}]` : "";
        this._log(`Uploading pp_bridge.fap${tagDesc} (${fapBytes.length} bytes) to ${PP_BRIDGE_FAP_PATH}...`);
        await this._writeFlipperFile(PP_BRIDGE_FAP_PATH, fapBytes, opts.onProgress || null);
        if (expectedVariant) {
          await this._sendCommandRaw("storage mkdir /ext/apps_data/pp_bridge", 1000).catch(() => {});
          const metaBytes = utf8Enc.encode(`v${PP_BRIDGE_MIN_VERSION}:${expectedVariant}:${fapBytes.length}\n`);
          await this._writeFlipperFile(PP_BRIDGE_VARIANT_PATH, metaBytes, null).catch(() => {});
        }
      }

      const loaderOut = stripAnsi(
        await this._sendCommandRaw(`loader open ${PP_BRIDGE_FAP_PATH}`, 4000).catch((e) => String(e.message || e))
      );
      if (
        /failed|error|not found|sd card|mismatch|too old|too new|invalid|missing imports/i.test(loaderOut) &&
        !/already/i.test(loaderOut)
      ) {
        throw new Error(`Flipper loader failed: ${loaderOut.trim()}`);
      }

      let detected = false;
      for (let i = 0; i < 10; i++) {
        await new Promise((r) => setTimeout(r, 150));
        if (await this._probeBridgeUnlocked()) {
          detected = true;
          break;
        }
      }
      if (!detected) {
        throw new Error(
          `pp_bridge.fap did not respond on CLI after loader open (if an API Mismatch dialog appeared on Flipper screen, press Back and verify selected firmware build; output: ${loaderOut.trim()})`
        );
      }

      if (expectedVariant) {
        this.bridgeVariant = expectedVariant;
      }
      await this._enterSessionUnlocked();
      this._emitState();
      return {
        installed: needUpload,
        launched: true,
        bridgeVersion: this.bridgeVersion,
        variant: expectedVariant || this.bridgeVariant || "",
        ksAbi: this.bridgeKsAbi || "",
      };
    });
  }

  async probeBridge() {
    return this._enqueueOp(async () => {
      const ok = await this._probeBridgeUnlocked();
      this._emitState();
      return ok;
    });
  }

  async unlockKeystores({ stdAssetsBytes = null, vagAssetsBytes = null } = {}) {
    return this._enqueueOp(async () => {
      if (!this.connected) throw new Error("Flipper not connected");
      if (!this.bridgeActive && !(await this._probeBridgeUnlocked())) {
        throw new Error("ProtoPirate Bridge .fap required to decrypt Flipper hardware keystores");
      }
      if (this.bridgeVersion > 0 && this.bridgeVersion < PP_BRIDGE_MIN_VERSION) {
        throw new Error(
          `Running Bridge .fap is legacy v${this.bridgeVersion}; close it on Flipper and click Install & Start Bridge .fap to update to v${PP_BRIDGE_MIN_VERSION} before unlocking keystores.`
        );
      }
      const expectedTarget = selectBridgeFapVariant(this.deviceInfo);
      if (expectedTarget.exactMatch && this.bridgeKsAbi) {
        const expectedKsAbi =
          expectedTarget.ksAbi || (expectedTarget.id === "doctor_005_api90" ? "cstr" : "furi");
        if (this.bridgeKsAbi !== expectedKsAbi) {
          throw new Error(
            `Running Bridge Keystore ABI mismatch (${this.bridgeKsAbi} on ${expectedTarget.detectedSummary}; expected ${expectedKsAbi}) — close Bridge on Flipper and click Install & Start Bridge .fap.`
          );
        }
      }
      await this._enterSessionUnlocked();

      const keyLines = [];
      const seenKeys = new Set();
      const sources = [];

      const collectStd = async (label, cmd) => {
        try {
          const lines = await this._sendKsCmd(cmd, "std", 8000);
          let added = 0;
          for (const l of lines) {
            if (!seenKeys.has(l)) {
              seenKeys.add(l);
              keyLines.push(l);
              added++;
            }
          }
          if (lines.length > 0) {
            sources.push({ label, count: lines.length, added });
          }
          return lines.length;
        } catch {
          return 0;
        }
      };

      const uploadTmpBytes = async (bytes) => {
        await this._sendSessionCmd("UPLOAD_BEGIN", 2000);
        for (let off = 0; off < bytes.length; off += 256) {
          const slice = bytes.subarray(off, Math.min(bytes.length, off + 256));
          let hex = "";
          for (let i = 0; i < slice.length; i++) {
            hex += slice[i].toString(16).padStart(2, "0").toUpperCase();
          }
          await this._sendSessionCmd(`UPLOAD_HEX ${hex}`, 2000);
        }
      };

      // 1. Standard Sub-GHz keystores on Flipper SD (if present)
      await collectStd("keeloq_mfcodes", "KS_STD /ext/subghz/assets/keeloq_mfcodes");
      await collectStd("keeloq_mfcodes_user", "KS_STD /ext/subghz/assets/keeloq_mfcodes_user");

      // 2. Embedded ProtoPirates `assets/keystore/encrypted` (decrypted cleanly in STM32WB55 enclave -> USB RAM)
      if (stdAssetsBytes && stdAssetsBytes.length > 0) {
        await uploadTmpBytes(stdAssetsBytes);
        const lines = await this._sendKsCmd("DECRYPT_STD_TMP", "std", 8000);
        let added = 0;
        for (const l of lines) {
          if (!seenKeys.has(l)) {
            seenKeys.add(l);
            keyLines.push(l);
            added++;
          }
        }
        sources.push({ label: "assets/keystore/encrypted", count: lines.length, added });
      }

      const stdText = [
        "Filetype: Flipper SubGhz Keystore File",
        "Version: 0",
        "Encryption: 0",
        ...keyLines,
        "",
      ].join("\n");
      const stdPlaintextBytes = keyLines.length > 0 ? utf8Enc.encode(stdText) : null;

      // 3. Embedded ProtoPirates VAG RAW keystore (`assets/keystore/vag` -> 16B aligned hardware enclave read -> USB RAM)
      let vagBytes = null;
      if (vagAssetsBytes && vagAssetsBytes.length > 0) {
        await uploadTmpBytes(vagAssetsBytes);
        vagBytes = await this._sendKsCmd("DECRYPT_RAW_TMP", "raw", 8000);
        sources.push({ label: "assets/keystore/vag", bytes: vagBytes.length });
      } else {
        try {
          vagBytes = await this._sendKsCmd("KS_RAW /ext/apps_data/protopirate/keystore/vag", "raw", 6000);
          sources.push({ label: "/ext/.../keystore/vag", bytes: vagBytes.length });
        } catch {
          // optional if VAG keystore isn't on SD
        }
      }

      this._log(
        `Unlocked ${keyLines.length} std keys + ${vagBytes ? vagBytes.length : 0}B VAG into browser RAM`
      );
      this._emitState();
      return {
        stdPlaintextBytes,
        stdKeyCount: keyLines.length,
        vagBytes,
        vagByteLength: vagBytes ? vagBytes.length : 0,
        sources,
      };
    });
  }

  async startRx(freqHz, opts = {}) {
    return this._enqueueOp(async () => {
      await this._startRxUnlocked(freqHz, opts);
    });
  }

  async retuneRx(freqHz) {
    return this._enqueueOp(async () => {
      if (!this.connected) return;
      const targetFreq = Math.round(freqHz || 433920000);
      if (this.mode === "rx_bridge" && this.sessionActive) {
        await this._sendSessionCmd(`RX_TUNE ${targetFreq}`, 2000);
        this.rxFreq = targetFreq;
        this._emitState();
        return;
      }
      await this._startRxUnlocked(targetFreq, this.lastRxOpts);
    });
  }

  async _startRxUnlocked(freqHz, opts = {}) {
    if (!this.connected) throw new Error("Flipper not connected");

    const targetFreq = Math.round(freqHz || 433920000);
    const extDevice = Boolean(opts.extDevice);
    const customPreset = (opts.customPreset || "").trim();
    const customPresetHex = (opts.customPresetHex || "").replace(/\s+/g, "").toUpperCase();

    if (this.bridgeActive) {
      if (this.mode === "rx_raw") {
        await this._stopRxUnlocked();
      }
      await this._enterSessionUnlocked();
      const spec = this._resolvePresetSpec(customPreset || "AM650", customPresetHex);

      this.rxFreq = targetFreq;
      this.lastRxOpts = { extDevice, customPreset, customPresetHex };
      this.lastPresetLabel = spec.label;
      this.rxTokenTail = "";
      this.rxLineAccum = "";
      this.rxBatch = [];

      const resp = await this._sendSessionCmd(
        `RX_START ${targetFreq} ${extDevice ? 1 : 0} ${spec.token}`,
        3000
      );
      this.mode = "rx_bridge";
      this._log(`Flipper Bridge RX: ${resp} (${spec.label})`);
      this._emitState();
      return;
    }

    if (this.mode === "rx_raw") {
      await this._stopRxUnlocked();
    }

    let cmd = `subghz rx_raw ${targetFreq}`;
    if (customPreset) {
      cmd += ` ${extDevice ? 1 : 0} ${customPreset}`;
    }

    this.rxFreq = targetFreq;
    this.lastRxOpts = { extDevice, customPreset, customPresetHex };
    this.lastPresetLabel = customPreset || "AM650";
    this.rxTokenTail = "";
    this.rxLineAccum = "";
    this.rxBatch = [];
    this.rxBannerSeen = false;
    this.mode = "rx_raw";
    this._emitState();

    // Monitor startup lines for immediate CLI errors (app open / bad preset / unsupported freq),
    // while allowing quiet firmwares that emit no startup banner until RF pulses arrive.
    let quietTimer = null;
    let armedWaiter = null;
    const startPromise = new Promise((resolve, reject) => {
      const waitP = this._waitForText((buf) => {
        const low = buf.toLowerCase();
        if (
          low.includes("cannot") ||
          low.includes("error") ||
          low.includes("invalid") ||
          low.includes("usage:") ||
          low.includes("not supported") ||
          low.includes("is open") ||
          low.includes("busy") ||
          low.includes("sd card")
        ) {
          return true;
        }
        if (/listening|(?:use|press)\s+ctrl\+c|recording|receiving|^\s*[+-]\d+/im.test(buf)) return true;
        if (/(?:^|\n)>:\s*$/.test(buf) && buf.length > cmd.length) return true;
        return false;
      }, 1500);
      armedWaiter = this.waiter;

      quietTimer = setTimeout(() => {
        const w = this.waiter;
        if (w && w === armedWaiter) {
          const buf = w.buf;
          clearTimeout(w.timer);
          this.waiter = null;
          resolve(buf);
        }
      }, 850);

      waitP.then(
        (v) => {
          clearTimeout(quietTimer);
          resolve(v);
        },
        (err) => {
          clearTimeout(quietTimer);
          reject(err);
        }
      );
    });

    try {
      await this._writeBytes(utf8Enc.encode(cmd + "\r"));
    } catch (err) {
      clearTimeout(quietTimer);
      if (this.waiter === armedWaiter && armedWaiter) {
        clearTimeout(armedWaiter.timer);
        this.waiter = null;
      }
      startPromise.catch(() => {});
      this.mode = "idle";
      this._emitState();
      throw err;
    }

    const resp = await startPromise;
    const clean = stripAnsi(resp);
    const low = clean.toLowerCase();
    if (
      low.includes("cannot") ||
      low.includes("error") ||
      low.includes("invalid") ||
      low.includes("usage:") ||
      low.includes("not supported") ||
      low.includes("is open") ||
      low.includes("busy") ||
      low.includes("sd card") ||
      (/(?:^|\n)>:\s*$/.test(clean) && !/listening|(?:use|press)\s+ctrl\+c|recording|receiving|[+-]\d+/i.test(clean))
    ) {
      this.mode = "idle";
      this._emitState();
      throw new Error(`Flipper refused "${cmd}": ${clean.trim().split(/\r?\n/).slice(-2).join(" | ")}`);
    }

    this.rxBannerSeen = true;
    this._parsePulseFragment(clean);
    this._log(`Flipper RX active: ${cmd}`);
    this._emitState();
  }

  async stopRx() {
    return this._enqueueOp(async () => {
      await this._stopRxUnlocked();
    });
  }

  async _stopRxUnlocked() {
    if (this.mode === "rx_bridge") {
      clearTimeout(this.rxFlushTimer);
      this.rxFlushTimer = null;
      this._flushPulseBatch();
      if (this.sessionActive && this.connected) {
        try {
          await this._sendSessionCmd("RX_STOP", 2000);
        } catch {
          // ignore
        }
      }
      this.mode = "idle";
      this.rxTokenTail = "";
      this._emitState();
      return;
    }

    if (this.mode !== "rx_raw") return;
    clearTimeout(this.rxFlushTimer);
    this.rxFlushTimer = null;
    this._flushPulseBatch();
    this.mode = "cmd";
    try {
      await this._writeAndWait(new Uint8Array([0x03]), /(?:^|\n)>:\s*$/, 1500);
    } catch {
      await this._writeBytes(utf8Enc.encode("\r")).catch(() => {});
    } finally {
      this.mode = "idle";
      this.rxTokenTail = "";
      this._emitState();
    }
  }

  async transmitSub({
    freqHz,
    presetName,
    customPresetHex = "",
    levels,
    durs,
    repeat = 1,
    extDevice = false,
  }) {
    return this._enqueueOp(async () => {
      if (!this.connected) throw new Error("Flipper not connected");

      if (this.bridgeActive) {
        const wasBridgeRx = this.mode === "rx_bridge";
        if (this.mode === "rx_raw") {
          await this._stopRxUnlocked();
        }
        await this._enterSessionUnlocked();

        this._flushPulseBatch();
        this.mode = "tx";
        this._emitState();

        const signed = [];
        for (let i = 0; i < durs.length; i++) {
          const d = Math.round(durs[i]);
          if (d > 0) signed.push(levels[i] ? d : -d);
        }
        if (signed.length === 0) {
          this.mode = wasBridgeRx && this.connected && this.sessionActive ? "rx_bridge" : "idle";
          this._emitState();
          throw new Error("No TX pulses to send");
        }
        if (signed[signed.length - 1] > 0) {
          signed.push(-10000);
        }

        const spec = this._resolvePresetSpec(presetName || "AM650", customPresetHex);
        const txRepeat = Math.max(1, repeat);

        try {
          if (signed.length <= 4096) {
            await this._sendSessionCmd(
              `TX_BEGIN ${Math.round(freqHz || 433920000)} ${extDevice ? 1 : 0} ${txRepeat} ${spec.token}`,
              3000
            );
            let chunkSize = 48;
            let sent = 0;
            let bridgeAccepted = 0;
            while (sent < signed.length) {
              let n = Math.min(chunkSize, signed.length - sent);
              let payload = signed.slice(sent, sent + n).join(" ");
              while (n > 1 && payload.length > 700) {
                n = Math.max(1, Math.floor(n / 2));
                payload = signed.slice(sent, sent + n).join(" ");
              }
              const chunkRes = await this._sendSessionCmd(`TX_DATA ${payload}`, 3000);
              const mChunk = chunkRes.match(/^OK\s+TX_CHUNK\s+(\d+)/i);
              if (mChunk) {
                const totalAccepted = parseInt(mChunk[1], 10);
                const delta = totalAccepted - bridgeAccepted;
                if (delta <= 0 || delta > n) {
                  throw new Error(
                    `Flipper Bridge TX_DATA count mismatch at pulse ${sent} (sent ${n}, accepted ${delta}: ${chunkRes})`
                  );
                }
                bridgeAccepted = totalAccepted;
                sent += delta;
                if (delta < n) {
                  // Backward-compatible fallback for older v2 bridge .fap builds with argv[8] (7 pulses/line)
                  chunkSize = Math.max(1, delta);
                }
              } else {
                sent += n;
                bridgeAccepted += n;
              }
            }
            const res = await this._sendSessionCmd("TX_COMMIT", 16000);
            this._log(
              `Flipper Bridge TX sent ${signed.length} pulses @ ${((freqHz || 433920000) / 1e6).toFixed(2)} MHz (${spec.label})`
            );
            return res;
          } else {
            const subBytes = utf8Enc.encode(
              formatRawSubText({
                freqHz,
                presetName: spec.legacyName || "FuriHalSubGhzPresetOok650Async",
                customPresetHex: spec.customHex,
                levels,
                durs,
              })
            );
            await this._sendSessionCmd("UPLOAD_BEGIN txsub", 2000);
            for (let off = 0; off < subBytes.length; off += 256) {
              const slice = subBytes.subarray(off, Math.min(subBytes.length, off + 256));
              let hex = "";
              for (let j = 0; j < slice.length; j++) {
                hex += slice[j].toString(16).padStart(2, "0").toUpperCase();
              }
              await this._sendSessionCmd(`UPLOAD_HEX ${hex}`, 2000);
            }
            const res = await this._sendSessionCmd(`TX_FILE_TMP ${txRepeat} ${extDevice ? 1 : 0}`, 16000);
            this._log(
              `Flipper Bridge TX (.sub) sent ${durs.length} pulses @ ${((freqHz || 433920000) / 1e6).toFixed(2)} MHz (${spec.label})`
            );
            return res;
          }
        } finally {
          this.mode = wasBridgeRx && this.connected && this.sessionActive ? "rx_bridge" : "idle";
          this._emitState();
        }
      }

      const wasRx = this.mode === "rx_raw";
      const prevFreq = this.rxFreq;
      const prevOpts = { ...this.lastRxOpts };

      if (wasRx) {
        await this._stopRxUnlocked();
      }

      this.mode = "tx";
      this._emitState();

      const folder = "/ext/apps_data/protopirate_bridge";
      const filePath = `${folder}/tx.sub`;
      const content = formatRawSubText({ freqHz, presetName, customPresetHex, levels, durs });
      const dataBytes = utf8Enc.encode(content);

      try {
        await this._writeFlipperFile(filePath, dataBytes);

        const txCmd = `subghz tx_from_file ${filePath} ${Math.max(1, repeat)} ${extDevice ? 1 : 0}`;
        const txOut = stripAnsi(await this._sendCommandRaw(txCmd, 12000));
        const txLow = txOut.toLowerCase();
        if (
          txLow.includes("cannot") ||
          txLow.includes("not supported") ||
          txLow.includes("prohibited") ||
          txLow.includes("restricted") ||
          txLow.includes("blocked") ||
          txLow.includes("forbidden") ||
          txLow.includes("can only") ||
          txLow.includes("failed") ||
          txLow.includes("error") ||
          txLow.includes("is open") ||
          txLow.includes("sd card")
        ) {
          throw new Error(txOut.trim().split(/\r?\n/).filter((l) => !l.startsWith(">:")).join(" | "));
        }
        this._log(
          `Flipper TX sent ${durs.length} pulses @ ${((freqHz || 433920000) / 1e6).toFixed(2)} MHz (${presetName || "AM650"})`
        );
        return txOut;
      } finally {
        await this._sendCommandRaw(`storage remove ${filePath}`, 1200).catch(() => "");
        this.mode = "idle";
        this._emitState();
        if (wasRx && this.connected) {
          try {
            await this._startRxUnlocked(prevFreq, prevOpts);
          } catch (e) {
            this._log(`Failed to resume Flipper RX: ${e.message}`, true);
          }
        }
      }
    });
  }

  _flushPulseBatch() {
    clearTimeout(this.rxFlushTimer);
    this.rxFlushTimer = null;
    if (this.rxBatch.length === 0) return;
    const arr = new Int32Array(this.rxBatch);
    this.rxBatch.length = 0;
    this.onPulses(arr, this.rxFreq);
    this._emitState();
  }

  _scheduleFlush() {
    if (this.rxBatch.length >= 128) {
      this._flushPulseBatch();
      return;
    }
    if (!this.rxFlushTimer) {
      this.rxFlushTimer = setTimeout(() => this._flushPulseBatch(), 25);
    }
  }

  _parsePulseFragment(text) {
    // Only parse signed microsecond timings (`+350`, `-700`) and `.` overruns cleanly
    const combined = this.rxTokenTail + text;
    const promptReturned = /(?:^|\n)>:\s*$/.test(combined);
    const parts = combined.split(/\s+/);
    const endedWithSpace = /\s$/.test(text);
    this.rxTokenTail = endedWithSpace ? "" : parts.pop() || "";

    for (const tok of parts) {
      if (!tok) continue;
      if (tok === ".") {
        this.overrunCount++;
        this.rxBatch.push(-30000);
        continue;
      }
      if (/^[+-]\d+$/.test(tok)) {
        const v = parseInt(tok, 10);
        if (v !== 0 && v >= -5000000 && v <= 5000000) {
          this.pulseCount++;
          this.rxBatch.push(v);
        }
      } else if (tok === ">:") {
        this._flushPulseBatch();
        if (this.mode === "rx_raw") {
          this.mode = "idle";
          this.rxTokenTail = "";
          this._log("Flipper exited subghz rx_raw stream");
          this._emitState();
        }
      }
    }
    if (promptReturned && this.mode === "rx_raw") {
      this._flushPulseBatch();
      this.mode = "idle";
      this.rxTokenTail = "";
      this._log("Flipper exited subghz rx_raw stream");
      this._emitState();
    }
    if (this.rxBatch.length > 0 && this.mode === "rx_raw") {
      this._scheduleFlush();
    }
  }

  _feedSessionFragment(text) {
    this._sessionLineBuf += text;
    while (this.sessionActive) {
      const idx = this._sessionLineBuf.indexOf("\n");
      if (idx < 0) break;
      const rawLine = this._sessionLineBuf.slice(0, idx).replace(/\r+$/, "");
      this._sessionLineBuf = this._sessionLineBuf.slice(idx + 1);
      const line = stripAnsi(rawLine).trim();
      if (line) {
        this._handleSessionLine(line);
      }
    }
    if (!this.sessionActive && this._sessionLineBuf) {
      const rem = this._sessionLineBuf;
      this._sessionLineBuf = "";
      if (this.waiter) {
        this.waiter.buf += rem;
        if (this.waiter.check(this.waiter.buf)) {
          const w = this.waiter;
          clearTimeout(w.timer);
          this.waiter = null;
          w.resolve(w.buf);
        }
      }
    }
  }

  _handleSessionLine(line) {
    if (line === "P" || line.startsWith("P ")) {
      const tokens = line.slice(1).trim().split(/\s+/);
      for (const tok of tokens) {
        if (!tok) continue;
        if (tok === ".") {
          this.overrunCount++;
          this.rxBatch.push(-30000);
          continue;
        }
        if (/^[+-]?\d+$/.test(tok)) {
          const v = parseInt(tok, 10);
          if (v !== 0 && v >= -5000000 && v <= 5000000) {
            this.pulseCount++;
            this.rxBatch.push(v);
          }
        }
      }
      if (this.rxBatch.length > 0 && (this.mode === "rx_bridge" || this.mode === "rx_raw")) {
        this._scheduleFlush();
      }
      return;
    }

    if (line.startsWith("R ")) {
      const tenths = parseInt(line.slice(2).trim(), 10);
      if (Number.isFinite(tenths)) {
        this.lastRssi = tenths / 10;
        this.onRssi(this.lastRssi);
      }
      return;
    }

    if (line.startsWith("EVT BYE")) {
      this._flushPulseBatch();
      this.sessionActive = false;
      this.bridgeActive = false;
      if (this.mode === "rx_bridge") {
        this.mode = "idle";
      }
      if (this._ksCollect) {
        clearTimeout(this._ksCollect.timer);
        const w = this._ksCollect;
        this._ksCollect = null;
        w.reject(new Error("Flipper exited Bridge .fap"));
      }
      if (this._sessionCmdWaiter) {
        clearTimeout(this._sessionCmdWaiter.timer);
        const w = this._sessionCmdWaiter;
        this._sessionCmdWaiter = null;
        w.reject(new Error("Flipper exited Bridge .fap"));
      }
      this._log("Flipper exited pp_bridge.fap on device");
      this._emitState();
      return;
    }

    if (this._ksCollect) {
      const ks = this._ksCollect;
      if (ks.kind === "std") {
        const mBeg = line.match(/^KS_STD_BEGIN\s+(\d+)/);
        if (mBeg) {
          ks.expected = parseInt(mBeg[1], 10);
          return;
        }
        if (line.startsWith("K ")) {
          ks.lines.push(line.slice(2).trim());
          return;
        }
        if (/^KS_STD_END\s+\d+/.test(line)) {
          clearTimeout(ks.timer);
          this._ksCollect = null;
          ks.resolve(ks.lines);
          return;
        }
      } else if (ks.kind === "raw") {
        const mRaw = line.match(/^KS_RAW\s+(\d+)\s+([0-9A-Fa-f]+)/);
        if (mRaw) {
          const n = parseInt(mRaw[1], 10);
          const hex = mRaw[2];
          clearTimeout(ks.timer);
          this._ksCollect = null;
          if (hex.length < n * 2) {
            ks.reject(new Error(`Truncated KS_RAW payload (${hex.length / 2} < ${n})`));
            return;
          }
          const out = new Uint8Array(n);
          for (let i = 0; i < n; i++) {
            out[i] = parseInt(hex.slice(i * 2, i * 2 + 2), 16);
          }
          ks.resolve(out);
          return;
        }
      }
      if (line.startsWith("ERR ")) {
        clearTimeout(ks.timer);
        this._ksCollect = null;
        ks.reject(new Error(line.slice(4).trim() || line));
        return;
      }
    }

    if (this._sessionCmdWaiter) {
      if (line === "OK" || line.startsWith("OK ") || line.startsWith("PONG ")) {
        const w = this._sessionCmdWaiter;
        clearTimeout(w.timer);
        this._sessionCmdWaiter = null;
        w.resolve(line);
        return;
      }
      if (line.startsWith("ERR ")) {
        const w = this._sessionCmdWaiter;
        clearTimeout(w.timer);
        this._sessionCmdWaiter = null;
        w.reject(new Error(line.slice(4).trim() || line));
        return;
      }
    }
  }

  async _readLoop() {
    try {
      while (this.connected && this.reader) {
        const { value, done } = await this.reader.read();
        if (done) break;
        if (!value || value.length === 0) continue;
        const text = stripAnsi(this.textDecoder.decode(value, { stream: true }));
        if (!text) continue;

        if (this.sessionActive) {
          this._feedSessionFragment(text);
        } else if (this.waiter) {
          this.waiter.buf += text;
          if (this.waiter.check(this.waiter.buf)) {
            const w = this.waiter;
            clearTimeout(w.timer);
            this.waiter = null;
            w.resolve(w.buf);
          }
        } else if (this.mode === "rx_raw" && this.rxBannerSeen) {
          this._parsePulseFragment(text);
        }
      }
    } catch (err) {
      if (this.connected) {
        this._log(`Flipper Serial read error: ${err.message || err}`, true);
      }
    } finally {
      if (this.connected) {
        await this._forceCleanup();
      }
    }
  }
}
