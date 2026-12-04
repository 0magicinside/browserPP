// Shared Hardware Radio Abstraction for ProtoPirates Browser Host
// Unifies Flipper Zero (Web Serial / Bridge .fap) and future SDR backends (e.g. HackRF One WebUSB)
// behind a capability-driven RX / Fast-Retune / TX / Telemetry Sync interface.

import {
  FlipperSerialRadio,
  selectBridgeFapVariant,
} from "./flipper_serial.js";
import {
  HackRfWebUsbRadio,
  inferModulationFromCc1101Hex,
} from "./hackrf_webusb.js";

export const DEFAULT_RADIO_CAPABILITIES = Object.freeze({
  rx: true,
  tx: false,
  retuneFast: false,
  fmModulation: false,
  customPreset: false,
  rssi: false,
  externalAntenna: false,
  keystoreEnclave: false,
  bridge: false,
  sdrGain: false,
  presets: ["AM270", "AM650"],
  freqRangeHz: { min: 300000000, max: 928000000 },
});

export function normalizeCapabilities(caps = {}) {
  return {
    ...DEFAULT_RADIO_CAPABILITIES,
    ...caps,
    presets: Array.isArray(caps.presets)
      ? [...caps.presets]
      : [...DEFAULT_RADIO_CAPABILITIES.presets],
    freqRangeHz: caps.freqRangeHz
      ? { ...caps.freqRangeHz }
      : { ...DEFAULT_RADIO_CAPABILITIES.freqRangeHz },
  };
}

export function createNormalizedRadioState(backendId, backendLabel, raw = {}) {
  const caps = normalizeCapabilities(raw.capabilities);
  return {
    backendId: String(backendId || "unknown"),
    backendLabel: String(backendLabel || backendId || "Hardware Radio"),
    supported: Boolean(raw.supported),
    connected: Boolean(raw.connected),
    mode: String(raw.mode || "idle"),
    deviceName: String(raw.deviceName || (raw.connected ? backendLabel || "Hardware Radio" : "—")),
    firmwareLabel: String(raw.firmwareLabel || ""),
    detailLabel: String(raw.detailLabel || (raw.connected ? "Connected" : "—")),
    rxFreq: Number(raw.rxFreq || 433920000),
    pulseCount: Number(raw.pulseCount || 0),
    overrunCount: Number(raw.overrunCount || 0),
    lastRssi: Number.isFinite(raw.lastRssi) ? Number(raw.lastRssi) : -108.0,
    lastPresetLabel: String(raw.lastPresetLabel || ""),
    capabilities: caps,
    // Backend-specific metadata (optional)
    deviceInfo: raw.deviceInfo || {},
    bridgeActive: Boolean(raw.bridgeActive),
    bridgeVersion: Number(raw.bridgeVersion || 0),
    bridgeVariant: String(raw.bridgeVariant || ""),
    bridgeKsAbi: String(raw.bridgeKsAbi || ""),
    sessionActive: Boolean(raw.sessionActive),
    lnaGain: Number.isFinite(raw.lnaGain) ? Number(raw.lnaGain) : 24,
    vgaGain: Number.isFinite(raw.vgaGain) ? Number(raw.vgaGain) : 30,
    txVgaGain: Number.isFinite(raw.txVgaGain) ? Number(raw.txVgaGain) : 28,
    ampEnabled: Boolean(raw.ampEnabled),
    antennaPower: Boolean(raw.antennaPower),
  };
}

export class FlipperSerialRadioBackend {
  constructor(callbacks = {}, opts = {}) {
    this.id = "flipper-serial";
    this.label = "Flipper Zero (Web Serial / Bridge .fap)";
    this.shortLabel = "Flipper Zero";
    this.connectLabel = "Connect Flipper USB";
    this.disconnectLabel = "Disconnect Flipper";

    this._onStateCb = callbacks.onState || (() => {});
    this._onPulsesCb = callbacks.onPulses || (() => {});
    this._onRssiCb = callbacks.onRssi || (() => {});
    this._onLogCb = callbacks.onLog || (() => {});
    this._onDeviceInfoCb = callbacks.onDeviceInfo || (() => {});

    const RadioCtor = opts.SerialRadioClass || FlipperSerialRadio;
    this.serial =
      opts.serialInstance ||
      new RadioCtor({
        onPulses: (int32Arr, freqHz) => this._onPulsesCb(int32Arr, freqHz, this),
        onRssi: (rssiDbm) => this._onRssiCb(rssiDbm, this),
        onLog: (msg, isError) => this._onLogCb(msg, isError, this),
        onDeviceInfo: (info) => this._onDeviceInfoCb(info, this),
        onState: () => this._emitNormalizedState(),
      });
  }

  static isSupported() {
    return FlipperSerialRadio.isSupported();
  }

  isSupported() {
    return FlipperSerialRadio.isSupported();
  }

  setCallbacks(callbacks = {}) {
    if (callbacks.onState) this._onStateCb = callbacks.onState;
    if (callbacks.onPulses) this._onPulsesCb = callbacks.onPulses;
    if (callbacks.onRssi) this._onRssiCb = callbacks.onRssi;
    if (callbacks.onLog) this._onLogCb = callbacks.onLog;
    if (callbacks.onDeviceInfo) this._onDeviceInfoCb = callbacks.onDeviceInfo;
  }

  getCapabilities() {
    const bridge = Boolean(this.serial?.bridgeActive);
    return normalizeCapabilities({
      rx: true,
      tx: true,
      retuneFast: bridge,
      fmModulation: bridge,
      customPreset: bridge,
      rssi: bridge,
      externalAntenna: true,
      keystoreEnclave: true,
      bridge: true,
      presets: bridge
        ? ["AM270", "AM650", "FM238", "FM12K", "FM476", "MSK99", "GFSK9", "CUSTOM"]
        : ["AM270", "AM650", "FM238", "FM12K", "FM476"],
      freqRangeHz: { min: 300000000, max: 928000000 },
    });
  }

  isRxActive() {
    const m = this.serial?.mode;
    return m === "rx_raw" || m === "rx_bridge";
  }

  getState() {
    const s = this.serial;
    const info = s?.deviceInfo || {};
    const caps = this.getCapabilities();
    const detected =
      s?.connected && Object.keys(info).length > 0 ? selectBridgeFapVariant(info) : null;
    const baseName =
      info.hardware_name ||
      info.hardware_model ||
      (s?.connected ? "Flipper Zero" : "—");
    const targetId = s?.bridgeVariant || detected?.id || "";
    const detailLabel = s?.connected
      ? s?.bridgeActive
        ? `Bridge v${s.bridgeVersion || 2} ON (${targetId || "active"})`
        : detected && !detected.supported
          ? "Unsupported ABI"
          : `CLI Legacy (${targetId || "ofw"})`
      : "—";

    return createNormalizedRadioState(this.id, this.label, {
      supported: this.isSupported(),
      connected: Boolean(s?.connected),
      mode: s?.mode || "idle",
      deviceName: s?.connected && targetId ? `${baseName} (${targetId})` : baseName,
      firmwareLabel: info.firmware_version || info.firmware_origin_fork || "",
      detailLabel,
      rxFreq: s?.rxFreq,
      pulseCount: s?.pulseCount,
      overrunCount: s?.overrunCount,
      lastRssi: s?.lastRssi,
      lastPresetLabel: s?.lastPresetLabel,
      capabilities: caps,
      deviceInfo: info,
      bridgeActive: Boolean(s?.bridgeActive),
      bridgeVersion: Number(s?.bridgeVersion || 0),
      bridgeVariant: String(s?.bridgeVariant || ""),
      bridgeKsAbi: String(s?.bridgeKsAbi || ""),
      sessionActive: Boolean(s?.sessionActive),
    });
  }

  _emitNormalizedState() {
    this._onStateCb(this.getState());
  }

  async connect(customPort = null, opts = {}) {
    return await this.serial.connect(customPort, opts);
  }

  async disconnect() {
    return await this.serial.disconnect();
  }

  async startRx(freqHz, opts = {}) {
    return await this.serial.startRx(freqHz, {
      extDevice: Boolean(opts.extDevice),
      customPreset: opts.customPreset || "",
      customPresetHex: opts.customPresetHex || "",
    });
  }

  async retuneRx(freqHz) {
    return await this.serial.retuneRx(freqHz);
  }

  async stopRx() {
    return await this.serial.stopRx();
  }

  async transmitSub(txSpec) {
    return await this.serial.transmitSub(txSpec);
  }

  async installAndLaunchBridge(fapSource, opts = {}) {
    return await this.serial.installAndLaunchBridge(fapSource, opts);
  }

  async probeBridge() {
    return await this.serial.probeBridge();
  }

  async unlockKeystores(opts = {}) {
    return await this.serial.unlockKeystores(opts);
  }

  getWarnings(ctx = {}) {
    const st = this.getState();
    if (!st.connected) return [];

    const msgs = [];
    if (ctx.bridgeTarget && !ctx.bridgeTarget.supported && ctx.bridgeTarget.warning) {
      msgs.push(ctx.bridgeTarget.warning);
    }
    if (st.bridgeActive && st.bridgeVersion > 0 && st.bridgeVersion < 2) {
      msgs.push(
        `Bridge v${st.bridgeVersion} detected on Flipper — click "Install & Start Bridge .fap" to upgrade to v2 before unlocking keystores.`
      );
    }

    if (ctx.autoRx && ctx.rxActive) {
      if (st.bridgeActive) {
        if (/^FM/i.test(ctx.radioPreset || "") && ctx.selectedPresetOpt === "") {
          msgs.push(
            `Preset ${ctx.radioPreset} active, but "Legacy CLI Standard AM" is forced in dropdown. Switch Preset back to Auto.`
          );
        }
      } else {
        if (ctx.radioHopping) {
          msgs.push(
            `Hopping active: Legacy CLI rx_raw stays on ${(st.rxFreq / 1e6).toFixed(2)} MHz. Click "Install & Start Bridge .fap" for full Hopping RX_TUNE + live RSSI.`
          );
        }
        if (/^FM/i.test(ctx.radioPreset || "") && !ctx.resolvedOpts?.customPreset) {
          msgs.push(
            `Preset ${ctx.radioPreset} selected in ProtoPirates, but Legacy CLI rx_raw captures AM only. Click "Install & Start Bridge .fap" for real FM / 2-FSK.`
          );
        }
      }
    }
    return msgs;
  }
}

export { inferModulationFromCc1101Hex };

export class HackRfWebUsbBackend {
  constructor(callbacks = {}, opts = {}) {
    this.id = "hackrf-webusb";
    this.label = "HackRF One (WebUSB SDR)";
    this.shortLabel = "HackRF One";
    this.connectLabel = "Connect HackRF USB";
    this.disconnectLabel = "Disconnect HackRF";

    this._onStateCb = callbacks.onState || (() => {});
    this._onPulsesCb = callbacks.onPulses || (() => {});
    this._onRssiCb = callbacks.onRssi || (() => {});
    this._onLogCb = callbacks.onLog || (() => {});
    this._onDeviceInfoCb = callbacks.onDeviceInfo || (() => {});

    const RadioCtor = opts.HackRfRadioClass || HackRfWebUsbRadio;
    this.radio =
      opts.radioInstance ||
      new RadioCtor({
        onPulses: (int32Arr, freqHz) => this._onPulsesCb(int32Arr, freqHz, this),
        onRssi: (rssiDbm) => this._onRssiCb(rssiDbm, this),
        onLog: (msg, isError) => this._onLogCb(msg, isError, this),
        onDeviceInfo: (info) => this._onDeviceInfoCb(info, this),
        onState: () => this._emitNormalizedState(),
      });
  }

  static isSupported() {
    return HackRfWebUsbRadio.isSupported();
  }

  isSupported() {
    return HackRfWebUsbRadio.isSupported();
  }

  setCallbacks(callbacks = {}) {
    if (callbacks.onState) this._onStateCb = callbacks.onState;
    if (callbacks.onPulses) this._onPulsesCb = callbacks.onPulses;
    if (callbacks.onRssi) this._onRssiCb = callbacks.onRssi;
    if (callbacks.onLog) this._onLogCb = callbacks.onLog;
    if (callbacks.onDeviceInfo) this._onDeviceInfoCb = callbacks.onDeviceInfo;
  }

  getCapabilities() {
    return normalizeCapabilities({
      rx: true,
      tx: true,
      retuneFast: true,
      fmModulation: true,
      customPreset: false,
      rssi: true,
      externalAntenna: false,
      keystoreEnclave: false,
      bridge: false,
      sdrGain: true,
      presets: ["AM270", "AM650", "FM238", "FM12K", "FM476", "MSK99", "GFSK9"],
      freqRangeHz: { min: 1000000, max: 6000000000 },
    });
  }

  isRxActive() {
    return this.radio?.mode === "rx_sdr";
  }

  getState() {
    const r = this.radio;
    const info = r?.deviceInfo || {};
    const caps = this.getCapabilities();
    const ampStr = r?.ampEnabled ? "+14dB" : "0dB";
    const detailLabel = r?.connected
      ? `LNA ${r.lnaGain} · VGA ${r.vgaGain} · AMP ${ampStr}`
      : "—";

    return createNormalizedRadioState(this.id, this.label, {
      supported: this.isSupported(),
      connected: Boolean(r?.connected),
      mode: r?.mode || "idle",
      deviceName: info.hardware_name || (r?.connected ? "HackRF One" : "—"),
      firmwareLabel: info.firmware_version || "",
      detailLabel,
      rxFreq: r?.rxFreq,
      pulseCount: r?.pulseCount,
      overrunCount: r?.overrunCount,
      lastRssi: r?.lastRssi,
      lastPresetLabel: r?.lastPresetLabel || "AM650",
      capabilities: caps,
      deviceInfo: info,
      lnaGain: r?.lnaGain,
      vgaGain: r?.vgaGain,
      txVgaGain: r?.txVgaGain,
      ampEnabled: Boolean(r?.ampEnabled),
      antennaPower: Boolean(r?.antennaPower),
    });
  }

  _emitNormalizedState() {
    this._onStateCb(this.getState());
  }

  async connect(customDevice = null, opts = {}) {
    return await this.radio.connect(customDevice, opts);
  }

  async disconnect() {
    return await this.radio.disconnect();
  }

  async startRx(freqHz, opts = {}) {
    return await this.radio.startRx(freqHz, {
      customPreset: opts.customPreset || "AM650",
    });
  }

  async retuneRx(freqHz) {
    return await this.radio.retuneRx(freqHz);
  }

  async stopRx() {
    return await this.radio.stopRx();
  }

  async transmitSub(txSpec) {
    return await this.radio.transmitSub(txSpec);
  }

  async setGainConfig(cfg) {
    return await this.radio.setGainConfig(cfg);
  }

  getWarnings(ctx = {}) {
    const st = this.getState();
    if (!st.connected) return [];
    const msgs = [];
    const totalRxGain = Number(st.lnaGain || 0) + Number(st.vgaGain || 0) + (st.ampEnabled ? 14 : 0);
    if (totalRxGain < 16) {
      msgs.push(`HackRF RX gain very low (${totalRxGain} dB total) — increase LNA/VGA if signals do not trigger.`);
    }
    if (ctx.autoRx && ctx.rxActive && /^custom/i.test(ctx.radioPreset || "") && !ctx.resolvedOpts?.inferredFromHex) {
      msgs.push(`ProtoPirates uses a custom CC1101 preset (${ctx.radioPreset}); HackRF SDR falls back to ${ctx.resolvedOpts?.customPreset || "AM650"} DSP.`);
    }
    return msgs;
  }
}

export class HardwareRadioManager {
  constructor({ onPulses, onRssi, onLog, onState, onDeviceInfo } = {}) {
    this.onPulses = onPulses || (() => {});
    this.onRssi = onRssi || (() => {});
    this.onLog = onLog || (() => {});
    this.onState = onState || (() => {});
    this.onDeviceInfo = onDeviceInfo || (() => {});

    this.backends = new Map();
    this.activeBackendId = "";
  }

  registerBackend(backend) {
    if (!backend || !backend.id) {
      throw new Error("Hardware radio backend must define a non-empty id");
    }
    if (typeof backend.setCallbacks === "function") {
      backend.setCallbacks({
        onPulses: (int32Arr, freqHz, src) => {
          if (src.id === this.activeBackendId) {
            this.onPulses(int32Arr, freqHz, src);
          }
        },
        onRssi: (rssiDbm, src) => {
          if (src.id === this.activeBackendId) {
            this.onRssi(rssiDbm, src);
          }
        },
        onLog: (msg, isError, src) => {
          this.onLog(msg, isError, src);
        },
        onDeviceInfo: (info, src) => {
          if (src.id === this.activeBackendId) {
            this.onDeviceInfo(info, src);
          }
        },
        onState: (st) => {
          if (st.backendId === this.activeBackendId) {
            this.onState(st);
          }
        },
      });
    }
    this.backends.set(backend.id, backend);
    if (!this.activeBackendId) {
      this.activeBackendId = backend.id;
    }
    return backend;
  }

  listBackends() {
    return Array.from(this.backends.values()).map((b) => ({
      id: b.id,
      label: b.label || b.id,
      shortLabel: b.shortLabel || b.label || b.id,
      connectLabel: b.connectLabel || "Connect Radio USB",
      disconnectLabel: b.disconnectLabel || "Disconnect Radio",
      supported: typeof b.isSupported === "function" ? b.isSupported() : true,
      capabilities: typeof b.getCapabilities === "function"
        ? normalizeCapabilities(b.getCapabilities())
        : normalizeCapabilities(),
    }));
  }

  getActiveBackend() {
    return this.backends.get(this.activeBackendId) || null;
  }

  getBackend(id) {
    return this.backends.get(id) || null;
  }

  async selectBackend(backendId) {
    if (!this.backends.has(backendId)) {
      throw new Error(`Unknown hardware radio backend: ${backendId}`);
    }
    if (this.activeBackendId === backendId) {
      return this.getActiveBackend();
    }
    const prev = this.getActiveBackend();
    if (prev && prev.getState?.().connected) {
      await prev.disconnect();
    }
    this.activeBackendId = backendId;
    const next = this.getActiveBackend();
    this.onState(this.getState());
    return next;
  }

  getCapabilities() {
    const b = this.getActiveBackend();
    if (!b || typeof b.getCapabilities !== "function") {
      return normalizeCapabilities({ supported: false, rx: false, tx: false });
    }
    return normalizeCapabilities(b.getCapabilities());
  }

  hasCapability(capKey) {
    return Boolean(this.getCapabilities()[capKey]);
  }

  getState() {
    const b = this.getActiveBackend();
    if (!b || typeof b.getState !== "function") {
      return createNormalizedRadioState("none", "No Backend", {
        supported: false,
        connected: false,
      });
    }
    return b.getState();
  }

  isConnected() {
    return Boolean(this.getState().connected);
  }

  isRxActive() {
    const b = this.getActiveBackend();
    if (b && typeof b.isRxActive === "function") {
      return Boolean(b.isRxActive());
    }
    const m = this.getState().mode;
    return m === "rx" || m === "rx_raw" || m === "rx_bridge" || m === "rx_sdr";
  }

  async connect(customDevice = null, opts = {}) {
    const b = this.getActiveBackend();
    if (!b) throw new Error("No active hardware radio backend registered");
    const res = await b.connect(customDevice, opts);
    this.onState(this.getState());
    return res;
  }

  async disconnect() {
    const b = this.getActiveBackend();
    if (!b) return;
    await b.disconnect();
    this.onState(this.getState());
  }

  async startRx(freqHz, opts = {}) {
    const b = this.getActiveBackend();
    if (!b) throw new Error("No active hardware radio backend registered");
    return await b.startRx(freqHz, opts);
  }

  async retuneRx(freqHz) {
    const b = this.getActiveBackend();
    if (!b) throw new Error("No active hardware radio backend registered");
    return await b.retuneRx(freqHz);
  }

  async stopRx() {
    const b = this.getActiveBackend();
    if (!b) return;
    return await b.stopRx();
  }

  async transmitSub(txSpec) {
    const b = this.getActiveBackend();
    if (!b) throw new Error("No active hardware radio backend registered");
    if (!this.hasCapability("tx")) {
      throw new Error(`Active backend (${b.label || b.id}) does not support TX`);
    }
    return await b.transmitSub(txSpec);
  }

  resolveRxOptions({
    telemetryPreset = "AM650",
    selectedPreset = "AUTO",
    extDevice = false,
    getCustomPresetHex = () => "",
  } = {}) {
    const caps = this.getCapabilities();
    if (selectedPreset !== "AUTO") {
      return {
        extDevice: Boolean(extDevice),
        customPreset: selectedPreset,
        customPresetHex: "",
      };
    }

    const activePreset = telemetryPreset || "AM650";
    if (caps.fmModulation) {
      const upper = activePreset.toUpperCase();
      if (
        upper === "AM270" ||
        upper === "AM650" ||
        upper === "FM238" ||
        upper === "FM12K" ||
        upper === "FM476" ||
        upper === "MSK99" ||
        upper === "GFSK9" ||
        (activePreset.startsWith("FuriHalSubGhzPreset") &&
          activePreset !== "FuriHalSubGhzPresetCustom")
      ) {
        return {
          extDevice: Boolean(extDevice),
          customPreset: activePreset,
          customPresetHex: "",
        };
      }
      const hex = String(getCustomPresetHex() || "").trim();
      if (caps.customPreset && hex.length >= 20) {
        return {
          extDevice: Boolean(extDevice),
          customPreset: "CUSTOM",
          customPresetHex: hex,
        };
      }
      if (!caps.customPreset && hex.length >= 4) {
        const inferred = inferModulationFromCc1101Hex(hex);
        if (inferred) {
          return {
            extDevice: Boolean(extDevice),
            customPreset: inferred,
            customPresetHex: "",
            inferredFromHex: true,
          };
        }
      }
      return {
        extDevice: Boolean(extDevice),
        customPreset: "AM650",
        customPresetHex: "",
      };
    }

    return {
      extDevice: Boolean(extDevice),
      customPreset: "",
      customPresetHex: "",
    };
  }

  getWarnings(ctx = {}) {
    const b = this.getActiveBackend();
    if (!b) return [];
    if (typeof b.getWarnings === "function") {
      return b.getWarnings(ctx);
    }
    return [];
  }

  syncWithTelemetry(
    st,
    {
      prevRxActive = false,
      prevFreq = 0,
      prevHopping = false,
      prevPreset = "",
      txChanged = false,
      autoRx = true,
      autoTx = false,
      selectedPreset = "AUTO",
      rxOpts = {},
      onError = () => {},
      onTxForward = null,
    } = {}
  ) {
    if (!this.isConnected()) return "disconnected";

    const caps = this.getCapabilities();
    let action = "none";

    if (autoRx) {
      const rxActive = Boolean(st.rx_active);
      const freq = Number(st.frequency || 0);
      const hopping = Boolean(st.hopping);
      const presetChanged = selectedPreset === "AUTO" && st.preset && st.preset !== prevPreset;

      if (rxActive && !prevRxActive && freq > 0) {
        action = "startRx";
        this.startRx(freq, rxOpts).catch(onError);
      } else if (!rxActive && prevRxActive) {
        action = "stopRx";
        this.stopRx().catch(() => {});
      } else if (rxActive && presetChanged && caps.fmModulation && freq > 0) {
        action = "presetSwitchRx";
        this.startRx(freq, rxOpts).catch(onError);
      } else if (rxActive && hopping && freq !== prevFreq && caps.retuneFast && freq > 0) {
        action = "retuneRx";
        this.retuneRx(freq).catch(onError);
      } else if (rxActive && !hopping && (freq !== prevFreq || prevHopping) && freq > 0) {
        action = "freqChangeRx";
        this.startRx(freq, rxOpts).catch(onError);
      }
    }

    if (txChanged && autoTx && typeof onTxForward === "function") {
      onTxForward();
    }
    return action;
  }
}
