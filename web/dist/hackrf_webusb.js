// HackRF One / Jawbreaker / rad1o WebUSB Driver & Real-Time Sub-GHz DSP
// Implements the official Great Scott Gadgets libhackrf USB vendor protocol
// over WebUSB, plus real-time Low-IF IQ demodulation (OOK / 2-FSK -> signed us pulses)
// and IQ waveform synthesis for Sub-GHz TX.

export const HACKRF_USB_VID = 0x1d50;
export const HACKRF_USB_PIDS = Object.freeze({
  JAWBREAKER: 0x604b,
  HACKRF_ONE: 0x6089,
  RAD1O: 0xcc15,
});

export const HACKRF_USB_FILTERS = Object.freeze([
  { vendorId: HACKRF_USB_VID, productId: HACKRF_USB_PIDS.HACKRF_ONE },
  { vendorId: HACKRF_USB_VID, productId: HACKRF_USB_PIDS.JAWBREAKER },
  { vendorId: HACKRF_USB_VID, productId: HACKRF_USB_PIDS.RAD1O },
]);

export const HACKRF_VENDOR_REQUEST = Object.freeze({
  SET_TRANSCEIVER_MODE: 1,
  SAMPLE_RATE_SET: 6,
  BASEBAND_FILTER_BANDWIDTH_SET: 7,
  BOARD_ID_READ: 14,
  VERSION_STRING_READ: 15,
  SET_FREQ: 16,
  AMP_ENABLE: 17,
  BOARD_PARTID_SERIALNO_READ: 18,
  SET_LNA_GAIN: 19,
  SET_VGA_GAIN: 20,
  SET_TXVGA_GAIN: 21,
  ANTENNA_ENABLE: 23,
  GET_BUFFER_SIZE: 61,
});

export const HACKRF_TRANSCEIVER_MODE = Object.freeze({
  OFF: 0,
  RECEIVE: 1,
  TRANSMIT: 2,
});

export const HACKRF_ENDPOINTS = Object.freeze({
  RX_IN: 1,  // LIBUSB_ENDPOINT_IN | 1 (0x81)
  TX_OUT: 2, // LIBUSB_ENDPOINT_OUT | 2 (0x02)
});

// Supported MAX2837/MAX2831 baseband LPF bandwidths from libhackrf (Hz)
export const HACKRF_BASEBAND_FILTERS = Object.freeze([
  1750000, 2500000, 3500000, 5000000, 5500000, 6000000, 7000000, 8000000,
  9000000, 10000000, 12000000, 14000000, 15000000, 20000000, 24000000, 28000000,
]);

export const HACKRF_DEFAULT_SAMPLE_RATE = 2000000; // 2 MSPS
export const HACKRF_DEFAULT_IF_OFFSET_HZ = 500000; // +500 kHz = fs/4 (avoids DC spike cleanly)

export function hackrfBoardIdToName(boardId) {
  switch (Number(boardId)) {
    case 0:
      return "HackRF Jellybean";
    case 1:
      return "HackRF Jawbreaker";
    case 2:
      return "HackRF One";
    case 3:
      return "rad1o";
    case 4:
      return "HackRF One (r9+)";
    default:
      return `HackRF (${boardId})`;
  }
}

export function computeHackRfBasebandFilterBw(bandwidthHz) {
  const bw = Number(bandwidthHz || 0);
  let chosen = HACKRF_BASEBAND_FILTERS[0];
  for (const candidate of HACKRF_BASEBAND_FILTERS) {
    if (bw < candidate) break;
    chosen = candidate;
  }
  return chosen;
}

export function inferModulationFromCc1101Hex(hex = "") {
  const clean = String(hex || "").replace(/\s+/g, "").toUpperCase();
  if (clean.length < 4) return null;
  let mdmcfg2 = null;
  let deviatn = null;
  for (let i = 0; i + 3 < clean.length; i += 4) {
    const reg = parseInt(clean.slice(i, i + 2), 16);
    const val = parseInt(clean.slice(i + 2, i + 4), 16);
    if (Number.isNaN(reg) || Number.isNaN(val)) break;
    if (reg === 0x00) break;
    if (reg === 0x12) mdmcfg2 = val;
    if (reg === 0x15) deviatn = val;
  }
  if (mdmcfg2 === null) return null;
  const modFormat = (mdmcfg2 >> 4) & 0x07;
  if (modFormat === 3) {
    return "AM650";
  }
  if (modFormat === 0 || modFormat === 1 || modFormat === 7) {
    if (deviatn !== null) {
      const e = (deviatn >> 4) & 0x07;
      const m = deviatn & 0x07;
      const devHz = (26000000 / 131072) * (8 + m) * (1 << e);
      if (devHz >= 28000) return "FM476";
      if (devHz >= 6500) return "FM12K";
      return "FM238";
    }
    return modFormat === 7 ? "MSK99" : "FM12K";
  }
  return null;
}

export function resolveHackRfPresetParams(presetName = "AM650", customPresetHex = "") {
  const raw = String(presetName || "AM650").trim();
  const upper = raw.toUpperCase();
  if (upper.includes("FM238") || upper.includes("2FSKDEV238")) {
    return { mode: "fsk", label: "FM238", deviationHz: 2384, channelAlpha: 0.38, demodAlpha: 0.58 };
  }
  if (upper.includes("FM12K") || upper.includes("2FSKDEV12K")) {
    return { mode: "fsk", label: "FM12K", deviationHz: 12000, channelAlpha: 0.50, demodAlpha: 0.68 };
  }
  if (upper.includes("FM476") || upper.includes("2FSKDEV476")) {
    return { mode: "fsk", label: "FM476", deviationHz: 47600, channelAlpha: 0.85, demodAlpha: 0.78 };
  }
  if (upper.includes("MSK99")) {
    return { mode: "fsk", label: "MSK99", deviationHz: 25000, channelAlpha: 0.88, demodAlpha: 0.85 };
  }
  if (upper.includes("GFSK9")) {
    return { mode: "fsk", label: "GFSK9", deviationHz: 9500, channelAlpha: 0.36, demodAlpha: 0.65 };
  }
  if (upper.includes("FM")) {
    return { mode: "fsk", label: raw, deviationHz: 15000, channelAlpha: 0.55, demodAlpha: 0.68 };
  }
  if (upper.includes("AM270") || upper.includes("OOK270")) {
    return { mode: "ook", label: "AM270", deviationHz: 0, channelAlpha: 0.62, demodAlpha: 0.65 };
  }
  if (upper.includes("AM650") || upper.includes("OOK650")) {
    return { mode: "ook", label: "AM650", deviationHz: 0, channelAlpha: 0.92, demodAlpha: 0.75 };
  }
  const inferred = customPresetHex ? inferModulationFromCc1101Hex(customPresetHex) : null;
  if (inferred) {
    return resolveHackRfPresetParams(inferred, "");
  }
  return { mode: "ook", label: raw.includes("Custom") || upper.startsWith("CUSTOM") ? "CUSTOM(AM)" : "AM650", deviationHz: 0, channelAlpha: 0.92, demodAlpha: 0.75 };
}

/**
 * Real-time Sub-GHz IQ Demodulator (Low-IF I/Q Int8 -> signed microsecond pulses + RSSI).
 * Converts interleaved signed 8-bit I/Q samples into ProtoPirates raw pulse arrays
 * ([+highUs, -lowUs, ...]) compatible with pp_stream_raw_pulses.
 */
export class SubGhzIqDemodulator {
  constructor(opts = {}) {
    this.sampleRate = Number(opts.sampleRate || HACKRF_DEFAULT_SAMPLE_RATE);
    this.ifOffsetHz = Number(opts.ifOffsetHz ?? HACKRF_DEFAULT_IF_OFFSET_HZ);
    this.decimation = Number(opts.decimation || 8); // 2 MSPS / 8 = 250 kSPS (4 us/sample)
    this.usPerDecimSample = (this.decimation * 1e6) / this.sampleRate;

    this.minPulseUs = Number(opts.minPulseUs || 36);
    this.maxGapUs = Number(opts.maxGapUs || 30000);
    this.squelchSnrDb = Number(opts.squelchSnrDb ?? 8.0);
    this.squelchLinear = Math.pow(10, this.squelchSnrDb / 20);
    this.gainDb = Number(opts.gainDb ?? 54); // LNA 24 + VGA 30

    this.setPreset(opts.preset || "AM650");
    this.reset();
  }

  setPreset(presetName) {
    this.presetSpec = resolveHackRfPresetParams(presetName);
    this.mode = this.presetSpec.mode;
    this.channelAlpha = this.presetSpec.channelAlpha;
    this.demodAlpha = this.presetSpec.demodAlpha;
  }

  setGainDb(gainDb) {
    this.gainDb = Number(gainDb || 0);
  }

  reset() {
    // LO mixer state
    this.fastFsDiv4 = Math.abs(Math.round(this.ifOffsetHz * 4) - this.sampleRate) < 1;
    this.fastSign = this.ifOffsetHz >= 0 ? 1 : -1;
    this.fastPhaseIdx = 0;

    const w = (-2 * Math.PI * this.ifOffsetHz) / this.sampleRate;
    this.ncoCosStep = Math.cos(w);
    this.ncoSinStep = Math.sin(w);
    this.ncoCos = 1.0;
    this.ncoSin = 0.0;
    this.ncoCount = 0;

    // CIC / Boxcar decimator
    this.decimAccI = 0;
    this.decimAccQ = 0;
    this.decimPos = 0;

    // 2-stage baseband LPF
    this.lp1I = 0;
    this.lp1Q = 0;
    this.lp2I = 0;
    this.lp2Q = 0;

    // Envelope / Squelch / Peak tracking
    this.envSmooth = 0;
    this.noiseFloor = 0.015;
    this.peakEnv = 0.03;
    this.noiseWinCount = 0;
    this.noiseWinMin = 1e9;
    this.noiseWinMax = 0;
    this.noiseWinSum = 0;

    // FM discriminator & AFC tracking
    this.prevChanI = 0;
    this.prevChanQ = 0;
    this.hasPrevChan = false;
    this.fskLp = 0;
    this.fskMin = -0.15;
    this.fskMax = 0.15;
    this.fskCarrierActive = false;
    this.fskWarmupSamples = 0;

    // Pulse slicer & run-length encoder (strictly alternating [+highUs, -lowUs])
    this.bitLevel = 0;
    this.runUs = 0;
    this.pendingLevel = 0;
    this.pendingUs = 0;
    this.gapFlushedForSilence = true;
    this.hadHighInFrame = false;

    this.lastRssiDbm = -108.0;
    this.samplePowerSum = 0;
    this.samplePowerPeak = 0;
    this.samplePowerCount = 0;
  }

  _estimateBlockRssiDbm() {
    if (this.samplePowerCount <= 0) return this.lastRssiDbm;
    const meanPwr = this.samplePowerSum / this.samplePowerCount;
    const refPwr = Math.max(meanPwr, this.samplePowerPeak * 0.85, 1e-10);
    const dbfs = 10 * Math.log10(refPwr);
    // Approximate HackRF calibration: 0 dBFS ~= -12 dBm at 0 dB gain
    const rssi = dbfs - this.gainDb - 12.0;
    this.lastRssiDbm = Math.max(-120.0, Math.min(0.0, Number(rssi.toFixed(1))));
    this.samplePowerSum = 0;
    this.samplePowerPeak = 0;
    this.samplePowerCount = 0;
    return this.lastRssiDbm;
  }

  _advanceSlicer(instLevel, stepUs, outPulses) {
    if (instLevel === this.bitLevel) {
      if (this.pendingUs > 0) {
        // Pending transition reversed before reaching minPulseUs -> treat as glitch
        this.runUs += this.pendingUs;
        this.pendingUs = 0;
      }
      this.runUs += stepUs;

      if (
        this.bitLevel === 0 &&
        this.hadHighInFrame &&
        !this.gapFlushedForSilence &&
        this.runUs >= this.maxGapUs
      ) {
        // End-of-burst idle gap flush so ProtoPirates decoders terminate frame immediately
        outPulses.push(-this.maxGapUs);
        this.gapFlushedForSilence = true;
        this.hadHighInFrame = false;
        this.runUs = 0;
      }
      return;
    }

    if (this.pendingUs === 0) {
      this.pendingLevel = instLevel;
    }
    this.pendingUs += stepUs;

    if (this.pendingUs >= this.minPulseUs) {
      const committedDur = Math.round(this.runUs);
      if (this.bitLevel === 1) {
        outPulses.push(Math.max(this.minPulseUs, committedDur));
        this.hadHighInFrame = true;
        this.gapFlushedForSilence = false;
      } else if (this.hadHighInFrame) {
        outPulses.push(-Math.min(this.maxGapUs, Math.max(this.minPulseUs, committedDur)));
      }
      this.bitLevel = this.pendingLevel;
      this.runUs = this.pendingUs;
      this.pendingUs = 0;
    }
  }

  _processDecimatedSample(ci, cq, outPulses) {
    const pwr = ci * ci + cq * cq;
    const mag = Math.sqrt(pwr);

    this.samplePowerSum += pwr;
    if (pwr > this.samplePowerPeak) this.samplePowerPeak = pwr;
    this.samplePowerCount++;

    this.envSmooth += 0.45 * (mag - this.envSmooth);

    // Burst-aware 500-sample (2 ms @ 250 kSPS) noise floor estimator:
    // - Drops rapidly when instantaneous envelope dips below current floor
    // - Adapts cleanly to noise changes when min/max spread shows no constant CW carrier
    // - Freezes completely during constant-envelope 2-FSK carrier bursts so long frames never self-squelch
    if (this.envSmooth < this.noiseFloor) {
      this.noiseFloor += 0.03 * (this.envSmooth - this.noiseFloor);
    }
    if (this.envSmooth < this.noiseWinMin) this.noiseWinMin = this.envSmooth;
    if (this.envSmooth > this.noiseWinMax) this.noiseWinMax = this.envSmooth;
    this.noiseWinSum += this.envSmooth;
    this.noiseWinCount++;
    if (this.noiseWinCount >= 500) {
      const winMean = this.noiseWinSum / this.noiseWinCount;
      if (this.noiseWinMax < this.noiseFloor * 3.0) {
        this.noiseFloor += 0.25 * (Math.max(0.008, winMean) - this.noiseFloor);
      } else if (this.noiseWinMin < this.noiseWinMax * 0.52) {
        const floorTarget = Math.max(0.008, this.noiseWinMin * 2.2);
        this.noiseFloor += 0.25 * (floorTarget - this.noiseFloor);
      }
      this.noiseWinCount = 0;
      this.noiseWinMin = 1e9;
      this.noiseWinMax = 0;
      this.noiseWinSum = 0;
    }

    if (this.envSmooth > this.peakEnv) {
      this.peakEnv = this.peakEnv * 0.35 + this.envSmooth * 0.65;
    } else {
      this.peakEnv += 0.00035 * (this.noiseFloor - this.peakEnv);
    }

    const squelchFloor = Math.max(this.noiseFloor * this.squelchLinear, 0.012);

    let instLevel = 0;
    if (this.mode === "ook") {
      const mid = this.noiseFloor + 0.45 * (this.peakEnv - this.noiseFloor);
      const thr = Math.max(mid, squelchFloor);
      const hiThr = thr * 1.12;
      const loThr = Math.max(this.noiseFloor * 1.15, thr * 0.88);
      if (this.bitLevel === 0) {
        instLevel = this.envSmooth >= hiThr ? 1 : 0;
      } else {
        instLevel = this.envSmooth <= loThr ? 0 : 1;
      }
    } else {
      // 2-FSK / GFSK / MSK Quadrature FM discriminator with carrier squelch + AFC
      const carrierOnThr = squelchFloor;
      const carrierOffThr = Math.max(this.noiseFloor * (this.squelchLinear * 0.72), 0.009);
      const nextCarrier = this.fskCarrierActive
        ? this.envSmooth >= carrierOffThr
        : this.envSmooth >= carrierOnThr;

      if (nextCarrier && !this.fskCarrierActive) {
        // Carrier edge rising: reset discriminator transient
        this.fskWarmupSamples = 2;
        this.fskMin = -0.05;
        this.fskMax = 0.05;
        this.fskLp = 0;
      }
      this.fskCarrierActive = nextCarrier;

      if (this.hasPrevChan) {
        const cross = cq * this.prevChanI - ci * this.prevChanQ;
        const dot = ci * this.prevChanI + cq * this.prevChanQ;
        const dPhase = Math.atan2(cross, dot); // radians/sample
        this.fskLp += this.demodAlpha * (dPhase - this.fskLp);
      }
      this.prevChanI = ci;
      this.prevChanQ = cq;
      this.hasPrevChan = true;

      if (!this.fskCarrierActive) {
        instLevel = 0;
      } else if (this.fskWarmupSamples > 0) {
        this.fskWarmupSamples--;
        if (this.fskWarmupSamples === 0) {
          this.fskMin = this.fskLp - 0.03;
          this.fskMax = this.fskLp + 0.03;
        }
        instLevel = this.bitLevel;
      } else {
        // Track FSK deviation bounds cleanly (handles Xtal carrier frequency offset)
        if (this.fskLp > this.fskMax) {
          this.fskMax = this.fskMax * 0.4 + this.fskLp * 0.6;
        } else {
          this.fskMax += 0.0006 * (this.fskLp - this.fskMax);
        }
        if (this.fskLp < this.fskMin) {
          this.fskMin = this.fskMin * 0.4 + this.fskLp * 0.6;
        } else {
          this.fskMin += 0.0006 * (this.fskLp - this.fskMin);
        }

        const span = Math.max(0.02, this.fskMax - this.fskMin);
        const centerRaw = 0.5 * (this.fskMin + this.fskMax);
        const decimFs = this.sampleRate / this.decimation;
        const maxAfcRad = (2 * Math.PI * 35000) / decimFs;
        const center = Math.max(-maxAfcRad, Math.min(maxAfcRad, centerRaw));
        const hyst = Math.max(0.008, span * 0.12);
        const delta = this.fskLp - center;

        if (this.bitLevel === 0) {
          instLevel = delta > hyst ? 1 : 0;
        } else {
          instLevel = delta < -hyst ? 0 : 1;
        }
      }
    }

    this._advanceSlicer(instLevel, this.usPerDecimSample, outPulses);
  }

  /**
   * Process a chunk of interleaved signed 8-bit IQ bytes from HackRF USB IN endpoint.
   * Returns { pulses: Int32Array | null, rssiDbm: number }.
   */
  processIqBytes(iqInt8) {
    if (!iqInt8 || iqInt8.length < 2) {
      return { pulses: null, rssiDbm: this.lastRssiDbm };
    }
    const iq =
      iqInt8 instanceof Int8Array
        ? iqInt8
        : new Int8Array(iqInt8.buffer, iqInt8.byteOffset, iqInt8.byteLength);

    const outPulses = [];
    const inv128 = 1 / 128;
    const decim = this.decimation;
    const invDecim = 1 / decim;
    const alpha = this.channelAlpha;
    const len = iq.length & ~1;

    for (let k = 0; k < len; k += 2) {
      const si = iq[k] * inv128;
      const sq = iq[k + 1] * inv128;

      let mi;
      let mq;
      if (this.fastFsDiv4) {
        const ph = this.fastPhaseIdx & 3;
        if (this.fastSign >= 0) {
          // Multiply by exp(-j * pi/2 * n): 1, -j, -1, +j
          if (ph === 0) {
            mi = si;
            mq = sq;
          } else if (ph === 1) {
            mi = sq;
            mq = -si;
          } else if (ph === 2) {
            mi = -si;
            mq = -sq;
          } else {
            mi = -sq;
            mq = si;
          }
        } else {
          // Multiply by exp(+j * pi/2 * n): 1, +j, -1, -j
          if (ph === 0) {
            mi = si;
            mq = sq;
          } else if (ph === 1) {
            mi = -sq;
            mq = si;
          } else if (ph === 2) {
            mi = -si;
            mq = -sq;
          } else {
            mi = sq;
            mq = -si;
          }
        }
        this.fastPhaseIdx = (ph + 1) & 3;
      } else {
        mi = si * this.ncoCos - sq * this.ncoSin;
        mq = si * this.ncoSin + sq * this.ncoCos;
        const nc = this.ncoCos * this.ncoCosStep - this.ncoSin * this.ncoSinStep;
        const ns = this.ncoSin * this.ncoCosStep + this.ncoCos * this.ncoSinStep;
        this.ncoCos = nc;
        this.ncoSin = ns;
        if ((++this.ncoCount & 1023) === 0) {
          const norm = 1 / Math.hypot(this.ncoCos, this.ncoSin);
          this.ncoCos *= norm;
          this.ncoSin *= norm;
        }
      }

      this.decimAccI += mi;
      this.decimAccQ += mq;
      this.decimPos++;

      if (this.decimPos >= decim) {
        const bi = this.decimAccI * invDecim;
        const bq = this.decimAccQ * invDecim;
        this.decimAccI = 0;
        this.decimAccQ = 0;
        this.decimPos = 0;

        this.lp1I += alpha * (bi - this.lp1I);
        this.lp1Q += alpha * (bq - this.lp1Q);
        this.lp2I += alpha * (this.lp1I - this.lp2I);
        this.lp2Q += alpha * (this.lp1Q - this.lp2Q);

        this._processDecimatedSample(this.lp2I, this.lp2Q, outPulses);
      }
    }

    const rssiDbm = this._estimateBlockRssiDbm();
    return {
      pulses: outPulses.length > 0 ? Int32Array.from(outPulses) : null,
      rssiDbm,
    };
  }

  flushPendingGap() {
    if (this.bitLevel === 1 && this.runUs >= this.minPulseUs) {
      const p = Math.round(this.runUs);
      this.bitLevel = 0;
      this.runUs = 0;
      this.hadHighInFrame = false;
      this.gapFlushedForSilence = true;
      return Int32Array.from([p, -this.maxGapUs]);
    }
    if (this.hadHighInFrame && !this.gapFlushedForSilence) {
      const g = -Math.min(this.maxGapUs, Math.max(this.minPulseUs, Math.round(this.runUs || this.maxGapUs)));
      this.hadHighInFrame = false;
      this.gapFlushedForSilence = true;
      this.runUs = 0;
      return Int32Array.from([g]);
    }
    return null;
  }
}

/**
 * Synthesize interleaved signed 8-bit Low-IF I/Q waveform for HackRF TX.
 * Pads total size to a multiple of 512 bytes (libhackrf USB bulk requirement).
 */
export function synthesizeSubGhzIq({
  presetName = "AM650",
  customPresetHex = "",
  levels = [],
  durs = [],
  repeat = 1,
  sampleRate = HACKRF_DEFAULT_SAMPLE_RATE,
  ifOffsetHz = HACKRF_DEFAULT_IF_OFFSET_HZ,
  amplitude = 110,
} = {}) {
  const nPulses = Math.min(levels.length || 0, durs.length || 0);
  if (nPulses === 0) {
    throw new Error("No TX pulses supplied for IQ synthesis");
  }
  const repCount = Math.max(1, Math.min(20, Math.round(Number(repeat) || 1)));
  const fs = Number(sampleRate || HACKRF_DEFAULT_SAMPLE_RATE);
  const spec = resolveHackRfPresetParams(presetName, customPresetHex);
  const amp = Math.max(16, Math.min(126, Math.round(Number(amplitude) || 110)));

  const pulseSamples = new Uint32Array(nPulses);
  let oneBurstSamples = 0;
  for (let i = 0; i < nPulses; i++) {
    const durUs = Math.max(0, Number(durs[i] || 0));
    const samples = Math.max(1, Math.round((durUs * fs) / 1e6));
    pulseSamples[i] = samples;
    oneBurstSamples += samples;
  }
  const interBurstGapUs = repCount > 1 ? 15000 : 0;
  const gapSamples = interBurstGapUs > 0 ? Math.round((interBurstGapUs * fs) / 1e6) : 0;
  const tailSilenceSamples = Math.ceil((4000 * fs) / 1e6);
  const rawSamples = Math.max(
    1,
    oneBurstSamples * repCount + gapSamples * (repCount - 1) + tailSilenceSamples
  );
  const rawBytes = rawSamples * 2;
  const paddedBytes = Math.ceil(rawBytes / 512) * 512;

  const out = new Int8Array(paddedBytes);
  let byteIdx = 0;
  let phase = 0;

  const twoPi = 2 * Math.PI;
  const rampSamples = Math.max(2, Math.round(fs * 0.00001)); // 10 us clickless edge ramp

  const writeTone = (numSamples, freqHz, ampScaleTarget) => {
    const step = (twoPi * freqHz) / fs;
    for (let s = 0; s < numSamples && byteIdx + 1 < rawBytes; s++) {
      let scale = ampScaleTarget;
      if (spec.mode === "ook" && ampScaleTarget > 0) {
        if (s < rampSamples) {
          scale = (ampScaleTarget * (s + 1)) / rampSamples;
        } else if (s >= numSamples - rampSamples) {
          scale = (ampScaleTarget * Math.max(1, numSamples - s)) / rampSamples;
        }
      }
      if (scale <= 0) {
        out[byteIdx++] = 0;
        out[byteIdx++] = 0;
      } else {
        out[byteIdx++] = Math.round(scale * Math.cos(phase));
        out[byteIdx++] = Math.round(scale * Math.sin(phase));
      }
      phase += step;
      if (phase >= twoPi) phase -= twoPi;
      else if (phase < -twoPi) phase += twoPi;
    }
  };

  for (let r = 0; r < repCount; r++) {
    for (let i = 0; i < nPulses; i++) {
      const samples = pulseSamples[i];
      const lvl = Number(levels[i] || 0) ? 1 : 0;

      if (spec.mode === "ook") {
        writeTone(samples, ifOffsetHz, lvl ? amp : 0);
      } else {
        const fTone = ifOffsetHz + (lvl ? spec.deviationHz : -spec.deviationHz);
        writeTone(samples, fTone, amp);
      }
    }
    if (r < repCount - 1 && gapSamples > 0) {
      writeTone(gapSamples, ifOffsetHz, 0);
    }
  }

  return out;
}

/**
 * WebUSB Driver for HackRF One / Jawbreaker / rad1o.
 * Talks directly to HackRF firmware via libhackrf USB vendor control requests
 * and bulk IN/OUT endpoints (0x81 / 0x02).
 */
export class HackRfWebUsbRadio {
  constructor({ onPulses, onRssi, onLog, onState, onDeviceInfo } = {}) {
    this.onPulses = onPulses || (() => {});
    this.onRssi = onRssi || (() => {});
    this.onLog = onLog || (() => {});
    this.onState = onState || (() => {});
    this.onDeviceInfo = onDeviceInfo || (() => {});

    this.device = null;
    this.connected = false;
    this.mode = "idle"; // "idle" | "rx_sdr" | "tx"
    this.rxFreq = 433920000;
    this.sampleRate = HACKRF_DEFAULT_SAMPLE_RATE;
    this.ifOffsetHz = HACKRF_DEFAULT_IF_OFFSET_HZ;
    this.pulseCount = 0;
    this.overrunCount = 0;
    this.lastRssi = -108.0;
    this.lastPresetLabel = "AM650";
    this.deviceInfo = {};
    this.txBufferSize = 32768;

    // Hardware gain configuration
    this.lnaGain = 24;       // 0..40 dB (step 8)
    this.vgaGain = 30;       // 0..62 dB (step 2)
    this.txVgaGain = 28;     // 0..47 dB (step 1)
    this.ampEnabled = false; // +14 dB RF amp
    this.antennaPower = false;
    this.antennaPowerSupported = true;
    this._antennaExplicitlySet = false;

    this.rxRunning = false;
    this.rxGeneration = 0;
    this.rxInflight = new Set();
    this.opChain = Promise.resolve();
    this.lastRxEmitMs = 0;
    this.lastRssiEmitMs = 0;

    this.demod = new SubGhzIqDemodulator({
      sampleRate: this.sampleRate,
      ifOffsetHz: this.ifOffsetHz,
      preset: "AM650",
      gainDb: this.lnaGain + this.vgaGain + (this.ampEnabled ? 14 : 0),
    });

    this._onUsbDisconnect = (ev) => {
      if (this.device && ev?.device === this.device) {
        this._handleUnexpectedDisconnect();
      }
    };
  }

  static isSupported() {
    return typeof navigator !== "undefined" && Boolean(navigator.usb);
  }

  _log(msg, isError = false) {
    this.onLog(msg, isError);
  }

  _emitState() {
    this.onState({
      supported: HackRfWebUsbRadio.isSupported(),
      connected: this.connected,
      mode: this.mode,
      rxFreq: this.rxFreq,
      sampleRate: this.sampleRate,
      ifOffsetHz: this.ifOffsetHz,
      pulseCount: this.pulseCount,
      overrunCount: this.overrunCount,
      lastRssi: this.lastRssi,
      lastPresetLabel: this.lastPresetLabel,
      deviceInfo: { ...this.deviceInfo },
      lnaGain: this.lnaGain,
      vgaGain: this.vgaGain,
      txVgaGain: this.txVgaGain,
      ampEnabled: this.ampEnabled,
      antennaPower: this.antennaPower,
    });
  }

  _enqueueOp(fn) {
    const next = this.opChain.then(fn, fn);
    this.opChain = next.catch(() => {});
    return next;
  }

  _formatUsbError(err) {
    const msg = err?.message || String(err);
    if (/claim|access denied|SecurityError|unable to claim/i.test(msg)) {
      return (
        `${msg} — Tip: On Windows install WinUSB for HackRF via Zadig; ` +
        `on Linux ensure no other SDR process (gqrx/hackrf_transfer) holds the interface and udev allows user access.`
      );
    }
    return msg;
  }

  async _ctrlOut(request, value = 0, index = 0, data = undefined) {
    if (!this.device || !this.device.opened) {
      throw new Error("HackRF WebUSB device not open");
    }
    const res = await this.device.controlTransferOut(
      {
        requestType: "vendor",
        recipient: "device",
        request,
        value,
        index,
      },
      data
    );
    if (res && res.status && res.status !== "ok") {
      throw new Error(`HackRF controlTransferOut(${request}) failed: ${res.status}`);
    }
    return res;
  }

  async _ctrlIn(request, length, value = 0, index = 0) {
    if (!this.device || !this.device.opened) {
      throw new Error("HackRF WebUSB device not open");
    }
    const res = await this.device.controlTransferIn(
      {
        requestType: "vendor",
        recipient: "device",
        request,
        value,
        index,
      },
      length
    );
    if (!res || (res.status && res.status !== "ok")) {
      throw new Error(`HackRF controlTransferIn(${request}) failed: ${res?.status || "empty"}`);
    }
    return new Uint8Array(res.data.buffer, res.data.byteOffset, res.data.byteLength);
  }

  async _probeDeviceInfo() {
    let boardId = 2;
    let version = "";
    let partSerial = "";
    let bufferSize = 32768;

    try {
      const b = await this._ctrlIn(HACKRF_VENDOR_REQUEST.BOARD_ID_READ, 1);
      if (b.length >= 1) boardId = b[0];
    } catch {
      // ignore optional probe error
    }

    try {
      const vBytes = await this._ctrlIn(HACKRF_VENDOR_REQUEST.VERSION_STRING_READ, 255);
      const nul = vBytes.indexOf(0);
      version = new TextDecoder().decode(nul >= 0 ? vBytes.subarray(0, nul) : vBytes).trim();
    } catch {
      // ignore optional probe error
    }

    try {
      const p = await this._ctrlIn(HACKRF_VENDOR_REQUEST.BOARD_PARTID_SERIALNO_READ, 24);
      if (p.length >= 24) {
        const dv = new DataView(p.buffer, p.byteOffset, p.byteLength);
        const s0 = dv.getUint32(8, true).toString(16).padStart(8, "0");
        const s1 = dv.getUint32(12, true).toString(16).padStart(8, "0");
        const s2 = dv.getUint32(16, true).toString(16).padStart(8, "0");
        const s3 = dv.getUint32(20, true).toString(16).padStart(8, "0");
        partSerial = `${s0}${s1}${s2}${s3}`;
      }
    } catch {
      // ignore optional probe error
    }

    const major = Number(this.device.deviceVersionMajor || 0);
    const minor = Number(this.device.deviceVersionMinor || 0);
    const usbApi = (major << 8) | minor;
    if (usbApi >= 0x0112) {
      try {
        const bs = await this._ctrlIn(HACKRF_VENDOR_REQUEST.GET_BUFFER_SIZE, 4);
        if (bs.length >= 4) {
          bufferSize = new DataView(bs.buffer, bs.byteOffset, bs.byteLength).getUint32(0, true);
        }
      } catch {
        bufferSize = 32768;
      }
    }

    this.txBufferSize = Math.max(4096, bufferSize || 32768);
    this.deviceInfo = {
      board_id: boardId,
      hardware_name: hackrfBoardIdToName(boardId),
      firmware_version: version || "HackRF Firmware",
      serial_number: this.device.serialNumber || partSerial,
      usb_api_version: `0x${usbApi.toString(16).padStart(4, "0")}`,
      buffer_size: this.txBufferSize,
    };
    this.onDeviceInfo({ ...this.deviceInfo });
    return this.deviceInfo;
  }

  async _setSampleRateAndFilter(sampleRateHz) {
    const rate = Math.max(1000000, Math.min(20000000, Math.round(Number(sampleRateHz) || HACKRF_DEFAULT_SAMPLE_RATE)));
    const payload = new Uint8Array(8);
    const dv = new DataView(payload.buffer);
    dv.setUint32(0, rate, true);
    dv.setUint32(4, 1, true); // divider = 1
    await this._ctrlOut(HACKRF_VENDOR_REQUEST.SAMPLE_RATE_SET, 0, 0, payload);
    this.sampleRate = rate;

    const bw = computeHackRfBasebandFilterBw(Math.round(0.75 * rate));
    await this._ctrlOut(
      HACKRF_VENDOR_REQUEST.BASEBAND_FILTER_BANDWIDTH_SET,
      bw & 0xffff,
      (bw >>> 16) & 0xffff
    );
  }

  async _setHardwareFrequency(freqHz) {
    const f = Math.max(1000000, Math.min(6000000000, Math.round(Number(freqHz) || 433920000)));
    const mhz = Math.floor(f / 1000000);
    const remHz = Math.round(f - mhz * 1000000);
    const payload = new Uint8Array(8);
    const dv = new DataView(payload.buffer);
    dv.setUint32(0, mhz, true);
    dv.setUint32(4, remHz, true);
    await this._ctrlOut(HACKRF_VENDOR_REQUEST.SET_FREQ, 0, 0, payload);
  }

  async _applyGains() {
    const lna = Math.max(0, Math.min(40, Math.floor(this.lnaGain / 8) * 8));
    const vga = Math.max(0, Math.min(62, Math.floor(this.vgaGain / 2) * 2));
    const txVga = Math.max(0, Math.min(47, Math.round(this.txVgaGain)));

    const rLna = await this._ctrlIn(HACKRF_VENDOR_REQUEST.SET_LNA_GAIN, 1, 0, lna);
    if (!rLna.length || rLna[0] === 0) throw new Error(`HackRF rejected LNA gain ${lna} dB`);

    const rVga = await this._ctrlIn(HACKRF_VENDOR_REQUEST.SET_VGA_GAIN, 1, 0, vga);
    if (!rVga.length || rVga[0] === 0) throw new Error(`HackRF rejected VGA gain ${vga} dB`);

    const rTx = await this._ctrlIn(HACKRF_VENDOR_REQUEST.SET_TXVGA_GAIN, 1, 0, txVga);
    if (!rTx.length || rTx[0] === 0) throw new Error(`HackRF rejected TXVGA gain ${txVga} dB`);

    await this._ctrlOut(HACKRF_VENDOR_REQUEST.AMP_ENABLE, this.ampEnabled ? 1 : 0, 0);

    this.lnaGain = lna;
    this.vgaGain = vga;
    this.txVgaGain = txVga;
    this.demod.setGainDb(lna + vga + (this.ampEnabled ? 14 : 0));

    const biasCapableBoard = this.deviceInfo.board_id !== 1 && this.deviceInfo.board_id !== 3;
    if (!biasCapableBoard || !this.antennaPowerSupported) {
      if (this.antennaPower) {
        this.antennaPower = false;
        this._antennaExplicitlySet = false;
        throw new Error(
          `Antenna Bias-T is not supported on ${this.deviceInfo.hardware_name || "this HackRF device"}`
        );
      }
      this._antennaExplicitlySet = false;
    } else if (this.antennaPower || this._antennaExplicitlySet) {
      try {
        await this._ctrlOut(HACKRF_VENDOR_REQUEST.ANTENNA_ENABLE, this.antennaPower ? 1 : 0, 0);
      } catch (err) {
        this.antennaPowerSupported = false;
        const wasRequestedOn = this.antennaPower;
        this.antennaPower = false;
        this._antennaExplicitlySet = false;
        if (wasRequestedOn) {
          throw new Error(`Antenna Bias-T unsupported or rejected by HackRF firmware (${err?.message || err})`);
        }
        this._log("Antenna Bias-T request unsupported by this HackRF board/firmware — disabled.", false);
      }
    }
  }

  async connect(customDevice = null, _opts = {}) {
    return this._enqueueOp(async () => {
      if (this.connected) return this.deviceInfo;
      if (!customDevice && !HackRfWebUsbRadio.isSupported()) {
        throw new Error("WebUSB is unavailable (requires Chrome/Edge over HTTPS or localhost)");
      }

      const dev =
        customDevice ||
        (await navigator.usb.requestDevice({ filters: HACKRF_USB_FILTERS }));

      this.device = dev;
      try {
        if (!dev.opened) await dev.open();
        if (!dev.configuration || dev.configuration.configurationValue !== 1) {
          await dev.selectConfiguration(1);
        }
        await dev.claimInterface(0);
      } catch (err) {
        this.device = null;
        throw new Error(this._formatUsbError(err));
      }

      if (typeof navigator !== "undefined" && navigator.usb?.addEventListener) {
        navigator.usb.addEventListener("disconnect", this._onUsbDisconnect);
      }

      this.connected = true;
      this.mode = "idle";
      this.pulseCount = 0;
      this.overrunCount = 0;
      this.lastRssi = -108.0;
      this.rxInflight.clear();

      try {
        await this._ctrlOut(
          HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
          HACKRF_TRANSCEIVER_MODE.OFF,
          0
        );
        await this._probeDeviceInfo();
        this.antennaPowerSupported = this.deviceInfo.board_id !== 1 && this.deviceInfo.board_id !== 3;
        this._antennaExplicitlySet = false;
        await this._setSampleRateAndFilter(this.sampleRate);
        await this._applyGains();

        this._log(
          `Connected ${this.deviceInfo.hardware_name} (${this.deviceInfo.firmware_version}) via WebUSB`
        );
        this._emitState();
        return { ...this.deviceInfo };
      } catch (err) {
        await this._closeDevice();
        throw err;
      }
    });
  }

  async disconnect() {
    await this.stopRx();
    return this._enqueueOp(async () => {
      await this._closeDevice();
      this._log("HackRF WebUSB disconnected");
    });
  }

  async _closeDevice() {
    this.rxRunning = false;
    this.rxGeneration++;

    const dev = this.device;
    this.device = null;
    this.connected = false;
    this.mode = "idle";

    if (typeof navigator !== "undefined" && navigator.usb?.removeEventListener) {
      navigator.usb.removeEventListener("disconnect", this._onUsbDisconnect);
    }

    if (dev) {
      try {
        if (dev.opened) {
          await dev.controlTransferOut({
            requestType: "vendor",
            recipient: "device",
            request: HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
            value: HACKRF_TRANSCEIVER_MODE.OFF,
            index: 0,
          }).catch(() => {});
          // Closing interface/device cancels pending WebUSB transferIn requests in Chromium
          await dev.releaseInterface(0).catch(() => {});
          await dev.close().catch(() => {});
        }
      } catch {
        // ignore close errors during teardown
      }
    }

    if (this.rxInflight.size > 0) {
      await Promise.race([
        Promise.allSettled([...this.rxInflight]),
        new Promise((r) => setTimeout(r, 50)),
      ]);
      this.rxInflight.clear();
    }
    this._emitState();
  }

  _handleUnexpectedDisconnect() {
    this._closeDevice().catch(() => {});
    this._log("HackRF USB device disconnected", true);
  }

  async setGainConfig(cfg = {}) {
    const prev = {
      lnaGain: this.lnaGain,
      vgaGain: this.vgaGain,
      txVgaGain: this.txVgaGain,
      ampEnabled: this.ampEnabled,
      antennaPower: this.antennaPower,
      antennaExplicit: this._antennaExplicitlySet,
    };

    if (cfg.lnaGain !== undefined) this.lnaGain = Number(cfg.lnaGain);
    if (cfg.vgaGain !== undefined) this.vgaGain = Number(cfg.vgaGain);
    if (cfg.txVgaGain !== undefined) this.txVgaGain = Number(cfg.txVgaGain);
    if (cfg.ampEnabled !== undefined) this.ampEnabled = Boolean(cfg.ampEnabled);
    if (cfg.antennaPower !== undefined) {
      this.antennaPower = Boolean(cfg.antennaPower);
      this._antennaExplicitlySet = true;
    }

    try {
      if (this.connected && this.device) {
        await this._enqueueOp(async () => {
          if (!this.connected) return;
          try {
            await this._applyGains();
          } catch (err) {
            if (!/Bias-T|ANTENNA/i.test(err?.message || "")) {
              this.lnaGain = prev.lnaGain;
              this.vgaGain = prev.vgaGain;
              this.txVgaGain = prev.txVgaGain;
              this.ampEnabled = prev.ampEnabled;
              this.antennaPower = prev.antennaPower;
              this._antennaExplicitlySet = prev.antennaExplicit;
              this.demod.setGainDb(this.lnaGain + this.vgaGain + (this.ampEnabled ? 14 : 0));
            }
            throw err;
          }
        });
      } else {
        this.demod.setGainDb(this.lnaGain + this.vgaGain + (this.ampEnabled ? 14 : 0));
      }
    } finally {
      this._emitState();
    }
  }

  _handleRxTransferResult(res) {
    if (res && res.status === "ok" && res.data && res.data.byteLength >= 2) {
      const iq = new Int8Array(
        res.data.buffer,
        res.data.byteOffset,
        res.data.byteLength
      );
      const { pulses, rssiDbm } = this.demod.processIqBytes(iq);
      this.lastRssi = rssiDbm;

      const now = Date.now();
      if (now - this.lastRssiEmitMs >= 100) {
        this.lastRssiEmitMs = now;
        this.onRssi(rssiDbm);
      }
      if (pulses && pulses.length > 0) {
        this.pulseCount += pulses.length;
        this.onPulses(pulses, this.rxFreq);
        if (now - this.lastRxEmitMs >= 200) {
          this.lastRxEmitMs = now;
          this._emitState();
        }
      }
    } else if (res && res.status === "babble") {
      this.overrunCount++;
    }
  }

  _runRxTransferLoop(transferSize = 65536, concurrent = 4) {
    const dev = this.device;
    if (!dev) return;

    const spawnSlot = () => {
      if (!this.rxRunning || !this.connected || this.device !== dev) {
        return;
      }
      let slotPromise;
      slotPromise = dev
        .transferIn(HACKRF_ENDPOINTS.RX_IN, transferSize)
        .then(
          (res) => ({ ok: true, res }),
          (err) => ({ ok: false, err })
        )
        .then((outcome) => {
          this.rxInflight.delete(slotPromise);
          const active = this.rxRunning && this.connected && this.device === dev;
          if (!outcome.ok) {
            if (active) {
              this.overrunCount++;
              this._log(
                `HackRF RX USB transfer error: ${outcome.err?.message || outcome.err}`,
                true
              );
            }
            return;
          }
          if (!active) {
            return;
          }
          while (this.rxInflight.size < concurrent && this.rxRunning && this.device === dev) {
            spawnSlot();
          }
          this._handleRxTransferResult(outcome.res);
        });
      this.rxInflight.add(slotPromise);
    };

    // Reuse any kernel transfers already waiting on EP 0x81 from an earlier RX burst
    while (this.rxInflight.size < concurrent && this.rxRunning && this.device === dev) {
      spawnSlot();
    }
  }

  async _stopRxUnlocked() {
    this.rxRunning = false;
    this.rxGeneration++;

    if (this.connected && this.device && this.device.opened) {
      await this._ctrlOut(
        HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
        HACKRF_TRANSCEIVER_MODE.OFF,
        0
      ).catch(() => {});
    }

    // Do NOT block indefinitely on pending kernel transferIn() promises because HackRF
    // firmware stops IN DMA without issuing a ZLP/STALL on TRANSCEIVER_MODE_OFF.
    // Give in-progress USB completions a brief 35ms window to drain, leaving any still-waiting
    // kernel slots in rxInflight to be reused on next startRx() or aborted on close().
    if (this.rxInflight.size > 0) {
      await Promise.race([
        Promise.allSettled([...this.rxInflight]),
        new Promise((r) => setTimeout(r, 35)),
      ]);
    }

    const tail = this.demod.flushPendingGap();
    if (tail && tail.length > 0) {
      this.pulseCount += tail.length;
      this.onPulses(tail, this.rxFreq);
    }

    if (this.mode === "rx_sdr") {
      this.mode = "idle";
    }
    this._emitState();
  }

  async _startRxUnlocked(freqHz, opts = {}) {
    if (!this.connected || !this.device) {
      throw new Error("HackRF WebUSB not connected");
    }

    const targetFreq = Math.round(Number(freqHz || this.rxFreq || 433920000));
    const presetName = String(opts.customPreset || "AM650").trim() || "AM650";

    if (this.rxRunning || this.mode === "rx_sdr") {
      await this._stopRxUnlocked();
    }

    this.demod.setPreset(presetName);
    this.demod.setGainDb(this.lnaGain + this.vgaGain + (this.ampEnabled ? 14 : 0));
    this.demod.reset();

    this.rxFreq = targetFreq;
    this.lastPresetLabel = this.demod.presetSpec.label;

    await this._setSampleRateAndFilter(this.sampleRate);
    // Low-IF tuning: place target frequency at +500 kHz to evade HackRF center DC spike
    await this._setHardwareFrequency(targetFreq - this.ifOffsetHz);
    await this._applyGains();
    await this._ctrlOut(
      HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
      HACKRF_TRANSCEIVER_MODE.RECEIVE,
      0
    );

    this.mode = "rx_sdr";
    this.rxRunning = true;
    this.rxGeneration++;
    this._runRxTransferLoop();

    this._log(
      `HackRF RX active @ ${(targetFreq / 1e6).toFixed(3)} MHz (${this.lastPresetLabel}, Low-IF +${this.ifOffsetHz / 1000} kHz)`
    );
    this._emitState();
  }

  async startRx(freqHz, opts = {}) {
    return this._enqueueOp(() => this._startRxUnlocked(freqHz, opts));
  }

  async retuneRx(freqHz) {
    return this._enqueueOp(async () => {
      if (!this.connected || !this.device) return;
      const targetFreq = Math.round(Number(freqHz || 433920000));
      if (this.mode === "rx_sdr" && this.rxRunning) {
        const tail = this.demod.flushPendingGap();
        if (tail && tail.length > 0) {
          this.onPulses(tail, this.rxFreq);
        }
        this.demod.reset();
        await this._setHardwareFrequency(targetFreq - this.ifOffsetHz);
        this.rxFreq = targetFreq;
        this._emitState();
        return;
      }
      await this._startRxUnlocked(targetFreq, { customPreset: this.lastPresetLabel });
    });
  }

  async stopRx() {
    return this._enqueueOp(() => this._stopRxUnlocked());
  }

  async transmitSub({
    freqHz,
    presetName = "FuriHalSubGhzPresetOok650Async",
    customPresetHex = "",
    levels = [],
    durs = [],
    repeat = 1,
  } = {}) {
    return this._enqueueOp(async () => {
      if (!this.connected || !this.device) {
        throw new Error("HackRF WebUSB not connected");
      }

      const wasRx = this.mode === "rx_sdr" && this.rxRunning;
      const prevFreq = this.rxFreq;
      const prevPreset = this.lastPresetLabel;
      if (wasRx) {
        await this._stopRxUnlocked();
      }

      const targetFreq = Math.round(Number(freqHz || this.rxFreq || 433920000));
      const spec = resolveHackRfPresetParams(presetName, customPresetHex);

      this.mode = "tx";
      this._emitState();

      let txModeEntered = false;
      try {
        const iqSamples = synthesizeSubGhzIq({
          presetName,
          customPresetHex,
          levels,
          durs,
          repeat,
          sampleRate: this.sampleRate,
          ifOffsetHz: this.ifOffsetHz,
          amplitude: 110,
        });

        await this._setSampleRateAndFilter(this.sampleRate);
        await this._setHardwareFrequency(targetFreq - this.ifOffsetHz);
        await this._applyGains();
        await this._ctrlOut(
          HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
          HACKRF_TRANSCEIVER_MODE.TRANSMIT,
          0
        );
        txModeEntered = true;

        const chunkBytes = 65536;
        for (let off = 0; off < iqSamples.length; off += chunkBytes) {
          const end = Math.min(iqSamples.length, off + chunkBytes);
          const slice = iqSamples.subarray(off, end);
          const txRes = await this.device.transferOut(HACKRF_ENDPOINTS.TX_OUT, slice);
          if (txRes && txRes.status && txRes.status !== "ok") {
            throw new Error(`HackRF TX bulk transfer failed: ${txRes.status}`);
          }
        }

        // Flush HackRF TX FIFO with txBufferSize trailing zeros, then allow SRAM DMA buffer
        // to drain through the DAC before switching off transceiver RF output.
        const flushChunk = new Uint8Array(Math.ceil(this.txBufferSize / 512) * 512);
        const flushRes = await this.device.transferOut(HACKRF_ENDPOINTS.TX_OUT, flushChunk);
        if (flushRes && flushRes.status && flushRes.status !== "ok") {
          throw new Error(`HackRF TX flush transfer failed: ${flushRes.status}`);
        }
        const txDrainMs = Math.max(
          15,
          Math.ceil((this.txBufferSize / (2 * Math.max(1, this.sampleRate))) * 1000) + 12
        );
        await new Promise((r) => setTimeout(r, txDrainMs));

        await this._ctrlOut(
          HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
          HACKRF_TRANSCEIVER_MODE.OFF,
          0
        );
        txModeEntered = false;

        this._log(
          `HackRF TX sent ${iqSamples.length / 2} IQ samples @ ${(targetFreq / 1e6).toFixed(3)} MHz (${spec.label})`
        );
      } finally {
        if (txModeEntered && this.connected && this.device && this.device.opened) {
          await this._ctrlOut(
            HACKRF_VENDOR_REQUEST.SET_TRANSCEIVER_MODE,
            HACKRF_TRANSCEIVER_MODE.OFF,
            0
          ).catch(() => {});
        }
        this.mode = "idle";
        this._emitState();
        if (wasRx && this.connected) {
          try {
            await this._startRxUnlocked(prevFreq, { customPreset: prevPreset });
          } catch (resumeErr) {
            this._log(`Failed to resume HackRF RX after TX: ${resumeErr?.message || resumeErr}`, true);
          }
        }
      }
    });
  }
}
