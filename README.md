# **ProtoPirate**

### _for Flipper Zero — & WebAssembly Browser Port (`browser-port-wasm`)_

## 🌐 WebAssembly Browser Port (`browser-port-wasm`)

### What It Is
This branch adds a **genuine C-to-WebAssembly port** of ProtoPirate under `web/`, compiling the real C application (`protopirate_*`, scenes, scene plugins, `RemoteAnalyzer`, bruteforce engines, helpers, and all 26 protocol files) directly to WebAssembly with **no mocked protocol decoders, no simulated UI screenshots, and no fabricated cryptographic keys**.

- **Core firmware WASM** (`web/dist/protopirate.wasm`, `377,514` bytes): runs inside a browser host implementing freestanding libc (`web/flipper_shim/libc/`), Flipper OS/GUI/Dialogs/Storage/SubGhz shims (`web/flipper_shim/`), embedded assets (`11` icons + `/app/assets/keystore/encrypted`, `/app/assets/keystore/vag`, `/app/assets/models_db/models.txt`), append-mode live pulse streaming (`pp_stream_raw_pulses`) + TX preset reporting (`tx_preset`), Web Worker bruteforce cancel handshake (`pp_bf_cancel`), and minimal `#ifdef PP_BROWSER_PORT` non-blocking hooks where single-threaded browser JS cannot block mid-stack.
- **Background Bruteforce Worker** (`web/dist/bf_worker.wasm`, `9,451` bytes + `web/dist/bf_worker.js`): offloads PSA TEA (`33.5M` keys) and Renault Hitag2 (`262,144` keys) searches to a dedicated Web Worker so the `128×64` UI remains responsive.
- **Browser Hardware Workbench** (`web/dist/index.html`, `style.css`, `app.js`, `flipper_serial.js`): renders the real `128×64` LCD framebuffer, RGB status LED, vibro indicator, Short/Long/Repeat button controls, keyboard navigation, WebAudio tones, persistent `/ext/` Virtual SD Card (`IndexedDB` with volatile-RAM warning if blocked), protocol `.sub` RF injector, carrier simulator, TX pulse waveform oscilloscope, and a **Web Serial USB radio bridge** to control a physical Flipper Zero CLI (`230400` baud) without requiring a custom `.fap`.

### Run, Rebuild & Test
Prebuilt browser artifacts are included in `web/dist/` so you can serve them immediately:

```bash
# Serve the web app locally (sets application/wasm MIME type)
python3 web/serve.py --port 8765
```

Open `http://127.0.0.1:8765/` in Chromium/Edge (`Web Serial API` is exposed on `localhost` / `127.0.0.1` / `HTTPS`). To rebuild WASM from C source (requires `python3`, `clang` with `--target=wasm32`, and `wasm-ld`) and run all automated tests:

```bash
python3 web/build.py
node web/tests/test_wasm.mjs
node web/tests/test_web_serial.mjs
```

### What's Done & Verified
- **Full C->WASM Build & Assets**: Compiles `102` C units into `protopirate.wasm` and `14` C units into `bf_worker.wasm` cleanly (`python3 web/build.py`).
- **Firmware Screens & Controls (verified in Node WASM & headless Chrome)**:
  - `Start`, `Receive`, `Saved Captures` (interactive FileBrowser), `Configuration` (including `Car Model` picker and model lock warnings), `Receiver Config`, `Remote Analyzer`, `Sub Decode`, `Saved Info` (`Delete` confirmation + `Emulate` + `BF`), `Receiver Info` (`Save` → `TextInput`), `NeedSaving` exit prompt, and `About` (Konami combo `↑ ↑ ↓ ↓ ← → ← →` unlocking Emulate).
  - Upstream heap bug fix in `scenes/protopirate_scene_receiver_info.c` (`calloc` + bounds-safe filename formatting + null termination) fixing a WASM crash when opening `Save` from `ReceiverInfo`.
  - **Bruteforce Cancel & Recovery Fix** (`scenes/plugins/protopirate_bruteforce_plugin.c`, `web/browser_main.c`, `web/dist/app.js`): sets `BRUTEFORCE_STATUS_RUNNING` on queue start, transitions C state cleanly to `CANCELLED` without dangling pointers on either Flipper `Back` or Web UI `Terminate Active Worker` (`pp_bf_cancel()`), and dismisses/relaunches cleanly.
- **Flipper Zero Web Serial Radio Bridge (`web/dist/flipper_serial.js`)**:
  - Connects via `navigator.serial` (`230400` baud) to Flipper CLI (`info device`) without any custom `.fap`.
  - **Auto-Sync RX (`subghz rx_raw <freq>`)**: streams `+us / -us` timings incrementally through `pp_stream_raw_pulses` (append-mode queue without wiping mid-frame chunks), maps overrun `.` markers to `-30000` gaps, supports both bannered and silent (`quietRxStart`) CLI firmwares without false startup timeouts, warns dynamically in the UI when Flipper hopping or FM presets conflict with stock AM-only `rx_raw`, and implements `doctor-firmware` preset syntax `subghz rx_raw <Hz> <device_0/1> <AM270|AM650|FM238|FM476>` when selected in `Extended rx_raw Preset`.
  - **Real RF TX (`subghz tx_from_file`)**: serializes captured `Emulate` waveforms with their detected OOK or 2-FSK `Preset:` (`tx_preset`: `Ook270`, `Ook650`, `2FSKDev238`, `2FSKDev476`, `2FSKDev12K`), uploads to `/ext/apps_data/protopirate_bridge/tx.sub` via `storage write_chunk` (falling back to `storage write`), triggers `subghz tx_from_file`, deletes the temporary `.sub`, and resumes `rx_raw` if previously active.
- **Virtual CC1101 RF & Waveform Capture**:
  - `.sub` generator in the UI runs selected C encoders directly into the Virtual CC1101 RX queue (`Receive` live-decodes injected `Subaru` pulses into `history` and `.psf`).
  - `Emulate` captures real TX microsecond timings (`2,820` pulses / `4048 ms` for Subaru) rendered on the zoomable TX Oscilloscope with `Loopback TX → RX`, `Send TX via Flipper`, and preset-accurate `RAW .sub` export.
  - Virtual carrier generator drives `Remote Analyzer` (`433.919 Mhz FM` verified).
- **Persistent Virtual SD Card (`IndexedDB`)**: `.sub`, `.psf`, and `settings.txt` (including Emulate unlock state) persist across page reloads, and the UI shows a volatile-RAM warning if IndexedDB is unavailable or blocked.
- **Honest Keystore Handling**: `/app/assets/keystore/encrypted` (`Encryption: 1`) is honestly flagged as locked (`0` keys loaded, `keystore_hw_encrypted: true`), while custom plaintext `Encryption: 0` keystores can be uploaded and loaded live via `pp_vfs_reload_keystore()`.
- **Automated Verification**:
  - `node web/tests/test_wasm.mjs` passes (FlipperFormat/RawFileReader, `11` car models DB, keystore honesty, `12/17` protocol encoder->decoder roundtrips, `Hitag2` `262k` & `PSA TEA` `bf_worker.wasm` runs, full `protopirate.wasm` E2E, `tx_preset` check, Section 4 fragmented 25-pulse `pp_stream_raw_pulses` streaming + `-30000` overrun recovery with zero log spam, and Section 5 Bruteforce Back-cancel & `pp_bf_cancel()` recovery).
  - `node web/tests/test_web_serial.mjs` passes against a simulated Web Serial CDC port (`connect`/`info device`, `App is open` error rejection, quiet `rx_raw` startup without banner, `FM238` custom-preset CLI command check, split pulse token parsing + `.` overrun recovery, `storage write_chunk` TX + cleanup + RX resume, legacy `storage write` fallback, and region-lock error propagation).
  - Headless Google Chrome CDP checks (`1440×960` desktop & `390×844` mobile) pass with live simulated Web Serial RX decoding + TX execution, FM-on-AM warning verification, Bruteforce Web Worker cancellation, IndexedDB fallback warning check, zero JS errors, zero HTTP 404s, and zero horizontal mobile overflow.

### What Needs To Be Done (Open Work & Limitations)
- **Test Against Physical Flipper Zero USB Hardware (Crucial)**:
  - All Web Serial tests so far used simulated `ReadableStream`/`WritableStream` ports (`FakeFlipperSerialPort`), because no physical Flipper Zero is connected to the build VM.
  - **Stock / Momentum / Unleashed AM RX + OOK/2-FSK TX**: verify real `subghz rx_raw <freq>` banners/overruns, `storage write_chunk` throughput over physical USB-CDC, and physical `subghz tx_from_file`.
  - **`doctor-firmware` FM (2-FSK) Live RX**: command formatting (`subghz rx_raw <Hz> <dev> <FM238|FM476>`) is implemented and matches `doctor-firmware` CLI syntax, **but has NOT yet been verified on physical `doctor-firmware` hardware** — notably:
    - Users must manually match **both** `Extended rx_raw Preset` (`FM238` / `FM476`) **and** Flipper LCD `Receive → Config → Modulation` (`FM238` / `FM476`), since they do not auto-sync to each other yet.
    - Extended custom presets like `FM12K` (`F3`) / `F4` / `Honda1` are not yet in the Web Serial `Extended rx_raw Preset` dropdown, and `subghz_core.c` TX export maps custom-register presets to nearest standard 2-FSK presets rather than emitting `Custom_preset_module` / `Custom_preset_data`.
    - Live behavior with real CC1101 2-FSK demodulated noise pulses and `subghz rx_raw` usage validation on `doctor-firmware` still needs real-device confirmation.
- **Optional Companion Flipper App (`.fap`) for Full Feature Parity**:
  - Without a companion `.fap`, standard Flipper CLI enforces Flipper-on-Home-screen, AM-only RX on non-`doctor` firmwares, no live RSSI stream (`Remote Analyzer` stays simulated), and no fast `300 ms` hopping. Building a tiny USB-CDC companion `.fap` would add automatic AM/FM preset sync, FM-RX on any firmware, live RSSI packets for `Remote Analyzer`, and reliable hopping.
- **Fix Remaining Protocol & Keystore Coverage**:
  - Fix the **5 of 17** encoder->decoder test vectors failing deserialization in `web/tests/test_wasm.mjs` (`Fiat V1` `-7`, `Ford V1` `-1`, `Ford V2` `-7`, `Chrysler V0` `-8`, `Renault V0` `-1`).
  - Add real-capture E2E tests for untested protocols among the 26 (`PSA`, `VAG`, `Fiat V1/V2`, `Ford V1/V2/V3`, `Kia V3–V6`, `Scher-Khan`).
  - `/app/assets/keystore/encrypted` (`Encryption: 1`) still cannot decrypt in browser without uploading a plaintext `Encryption: 0` keystore (no STM32WB55 hardware AES enclave in browsers).
- **UI / Bruteforce / Deployment Polish**:
  - Test a genuine key recovery `FOUND` (`status=2`) path through the live Web Worker UI + optionally add chunked progress % updates during the ~`5.5–6.8 s` PSA TEA run.
  - Run interactive browser tests for WebAudio buzzer output, OS drag-and-drop file picker uploads, and DOM `TextInput` bar typing.
  - Set up an HTTPS server/reverse-proxy if deploying outside `http://127.0.0.1` / `localhost` (`Web Serial API` is blocked on insecure remote HTTP, and `web/serve.py` is only a local `127.0.0.1` dev server).
  - Upstream UI flags `ENABLE_WELCOME_SCREEN` and `ENABLE_TIMING_TUNER_SCENE` remain commented out per upstream `defines.h`.

---

## **⚠️ Warning: Important Security & Project Update**
Read message by following link below:

https://protopirate.net/ProtoPirate

Main repo is located at: https://protopirate.net/ProtoPirate/ProtoPirate 

All others are read only mirrors!


ProtoPirate is an experimental rolling-code analysis toolkit developed by members of **The Pirates' Plunder**.

The app currently supports decoding for multiple automotive key-fob families (Kia, Ford, Subaru, Suzuki, VW, and more), with the goal of being a drop-in Flipper app (.fap) that is free, open source, and can be used on any Flipper Zero firmware. 

App is intended for educational and security purposes only, and has no signal transmission enabled by default. This prevents users from accidentally desyncing their keyfobs, making it safe for non-specialists.

## **Supported Protocols**

Protocols are split into **AM** and **FM** registries. The active registry is chosen from the receiver selected preset.

### **AM protocols**


| Protocol                 | Decoder | Encoder | Signal Encoding | Modulation | Encryption                     | CRC          | Frequency       |
| ------------------------ | ------- | ------- | --------------- | ---------- | ------------------------------ | ------------ | --------------- |
| Chrysler V0              | ✅       | ✅       | PWM             | AM650      | Rolling Code                   | Checksum     | 315.00 / 433.92 |
| Fiat V0                  | ✅       | ✅       | Manchester      | AM650      | Rolling Code (static emu only) | ❌            | 315.00 / 433.92 |
| Fiat V1                  | ✅       | ✅       | Manchester      | AM650      | HITAG2                  | XOR8         | 315.00 / 433.92 |
| Fiat V2                  | ✅       | ❌       | Manchester      | AM650      | Rolling Code                   | ❌            | 315.00 / 433.92 |
| Ford V0                  | ✅       | ✅       | Manchester      | AM650      | Rolling Code                   | ✅ + Checksum | 315.00 / 433.92 |
| Ford V3                  | ✅       | ❌       | Manchester      | AM650      | Rolling Code                   | ❌            | 434.25          |
| Honda V1                 | ✅       | ✅       | Manchester      | AM650      | Rolling Code                   | CRC4         | 315.00 / 433.92 |
| Kia V1                   | ✅       | ✅       | Manchester      | AM650      | Rolling Code                   | CRC4         | 315.00 / 433.92 |
| Mazda V0                 | ✅       | ✅       | Manchester      | AM650      | Rolling Code                   | Checksum     | 315.00 / 433.92 |
| PSA (Peugeot/Citroen)    | ✅       | ✅       | Manchester      | AM650      | XTEA/XOR                       | CRC8         | 315.00 / 433.92 |
| Renault V0               | ✅       | ✅       | Manchester      | AM650      | Rolling Code / Replay          | Type/IC      | 315.00 / 433.92 |
| Renault V1               | ✅       | ✅       | Manchester      | AM650      | HITAG2                         | XOR8         | 315.00 / 433.92 |
| StarLine                 | ✅       | ✅       | PWM             | AM650      | KeeLoq                         | ❌            | 315.00 / 433.92 |
| Subaru                   | ✅       | ✅       | PPM             | AM650      | Rolling Code                   | ❌            | 315.00 / 433.92 |
| VAG (VW/Audi/Seat/Skoda) | ✅       | ✅       | Manchester      | AM650      | AUT64/XTEA                     | ❌            | 434.42          |


### **FM protocols**


| Protocol                      | Decoder | Encoder | Signal Encoding | Modulation | Encryption                   | CRC        | Frequency       |
| ----------------------------- | ------- | ------- | --------------- | ---------- | ---------------------------- | ---------- | --------------- |
| Ford V1                       | ✅       | ✅       | Manchester      | F4         | Rolling Code                 | CRC16      | 315.00 / 433.92 |
| Ford V2                       | ✅       | ✅       | Manchester      | F4         | Rolling Code (simple replay) | ❌          | 434.25          |
| Ford V3                       | ✅       | ❌       | Manchester      | F4         | Rolling Code                 | ❌          | 434.25          |
| Honda Static                  | ✅       | ✅       | PWM             | Honda1     | Static Code                  | Checksum   | 433.65 |
| Kia V0 / Suzuki V0 / Honda V0 / Mitsubishi V0 | ✅       | ✅       | PWM             | FM476      | Rolling Code                 | CRC8       | 315.00 / 433.92 |
| Kia V2                        | ✅       | ✅       | Manchester      | FM476      | Rolling Code                 | CRC4       | 315.00 / 433.92 |
| Kia V3 / V4                   | ✅       | ✅       | PWM             | FM476      | KeeLoq                       | CRC4 (BF)  | 315.00 / 433.92 |
| Kia V5                        | ✅       | ✅       | PWM             | FM476      | Rolling Code                 | ✅          | 315.00 / 433.92 |
| Kia V6                        | ✅       | ✅       | Manchester      | FM476      | AES128                       | CRC8       | 315.00 / 433.92 |
| Kia V7                        | ✅       | ✅       | Manchester      | FM476      | Rolling Code                 | CRC8       | 315.00 / 433.92 |
| Honda V2                      | ✅       | ✅       | PWM             | F4         | Rolling Code                 | Check+Tail | 315.00 / 433.92 |
| Mazda V0                      | ✅       | ✅       | Manchester      | FM (F2?)   | Rolling Code                 | Checksum   | 315.00 / 433.92 |
| PSA (Peugeot/Citroen)         | ✅       | ✅       | Manchester      | FM (F3?)   | XTEA/XOR                     | CRC8       | 315.00 / 433.92 |
| Scher-Khan                    | ✅       | ❌       | PWM             | FM         | Magic Code                   | ❌          | 315.00 / 433.92 |


*More Coming Soon*

## **Features**

### 📡 Protocol Receiver

Real-time signal capture and decoding with animated radar display. Supports frequency hopping.

### 📂 Sub Decode

Load and analyze existing `.sub` files from your SD card. Browse `/ext/subghz/` to decode previously captured signals.

### ⏱️ Timing Tuner

Tool for protocol developers to compare real fob signal timing against protocol definitions.

- **Protocol Definition**: Expected short/long pulse durations and tolerance
- **Received Signal**: Measured timing from real fob (avg, min, max, sample count)
- **Analysis**: Difference from expected, jitter measurements
- **Conclusion**: Whether timing matches or needs adjustment with specific recommendations

## **Credits**

The following contributors are recognized for helping us keep open sourced projects and the freeware community alive.

### **App Development**

- RocketGod
- MMX
- Leeroy
- gullradriel
- Skorp - Thanks, I sneaked a lot from Weather App!
- Vadim's Radio Driver

### **Protocol Magic**

- L0rdDiakon
- YougZ
- RocketGod
- MMX
- DoobTheGoober
- Skorp
- Slackware
- Trikk
- Wootini
- Li0ard
- Leeroy
- Ash

### **Reverse Engineering Support**

- DoobTheGoober
- MMX
- NeedNotApply
- RocketGod
- Slackware
- Trikk
- Li0ard

## **Community & Support**

Join **The Pirates' Plunder** on Discord for development updates, testing, protocol research, community support, and a bunch of badasses doing fun shit:

➡️ **[https://discord.gg/thepirates](https://discord.gg/thepirates)**

<img alt="rocketgod_logo_transparent" src="https://github.com/user-attachments/assets/ad15b106-152c-4a60-a9e2-4d40dfa8f3c6" />
