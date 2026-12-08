# Garnet Cam Tweaks

All-in-one Magisk / KernelSU / APatch camera module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)**.

This module unlocks **dozens of hidden flagship camera, video, photo, audio, and flashlight features** that are artificially locked or broken on `garnet` — all automatically applied at runtime with zero system overlay conflicts and no LSPosed required.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS ports, HyperOS 1–4 (CN / Global / ID / EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *automatically falls back to HAL-only mode if another camera app is used*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed required)*

---

## Everything Unlocked in This Module

### Video & Pro Video
- **Native `1440p` (`2560×1440`) Resolution:** Added directly into the built-in Resolution & FPS selector (`24 / 30 / 60 fps` on Main `1x` Wide, and native `24 / 30 fps` on `0.6x` UltraWide with smooth lens switching and EIS).
- **3.3K Open Gate (`3280×2464`, 4:3, `24 / 30 fps`):** Dedicated **Open Gate** toggle in both Video and Pro Video using the full 4:3 sensor area with active EIS and full `0.6x–10x` lens switching.
- **Canon Log (`C-Log 1`) Pro Video, Full-Range Pipeline & Universal LUT Import:**
  - Unlocks authentic **Canon Log (`C-Log 1`)** across `720p`, `1080p`, `1440p`, `4K`, and **3.3K Open Gate** on all lenses with hardware ISP `IPECV121` chroma neutralization (`0.82×` C-Log-only; Photo & SDR bit-identical), true **Full-Range (`0–255`, `pc/bt709`)** HEVC SPS VUI + MP4 `colr(nclx)` metadata tagging, minimal noise reduction, zero artificial sharpening, and clean highlight roll-off.
  - **Universal Pro Video `.cube` LUT Importer + Monitoring LUTs:** Fixes broken LUT import on OOS16 / AOSP ROMs by replacing Xiaomi File Manager with Android's native SAF picker (`ACTION_OPEN_DOCUMENT`) + `_display_name` URI resolution. Includes 2 calibrated 33-point monitoring `.cube` LUTs in [`luts/`](luts/) (`Garnet_CLog1_to_Rec709.cube` & `Garnet_CLog1_Filmic_Rec709.cube`).
  - **1-Tap Floating Bitrate Pill (`LOG · 65M / 85M / 100M`):** Switch recording quality on the fly (`35M / 45M / 55M` at 1080p) and apply immediately on the very next recording, while keeping daily SDR recordings compact and cool.
  - **Full Manual Exposure Parity:** Eliminates the 2× brightness jump when starting recording in Full Manual Pro Video (both SDR and Log) and fixes the `1080p60` half-ISO issue.
- **Front `1080p 120fps` Slow-Motion & `1080p 60fps` Video:** Unlocks high-framerate selfie slow-motion and 60fps front video.
- **Cinema `24fps` Cadence:** Adds native `24 fps` alongside `30` and `60` in the top FPS selector (also works in Open Gate).
- **Mid-Recording Rear ↔ Front Camera Flip:** Switch between Rear and Front cameras while recording (`30fps` & `60fps`) with automatic FPS sync and seamless single-file stitching.
- **4K, 1440p, 24fps & 60fps Hardware EIS + Locked Framerates:** Enables gyro stabilization across every video mode and removes low-light & mild thermal (`42°C`) FPS throttling while keeping real overheating protection intact.
- **Embedded 200Hz Gyroflow Stabilization (`CAMM`) + Hardware Zero-Offset Sync:** Automatically embeds a 200Hz hardware gyroscope + accelerometer (`CAMM`) track directly inside every recorded `.mp4` with zero re-encoding and hardware `firstFrameTimestamp` alignment (`~0ms` offset inside Gyroflow's default `0.3s` sync window) — just drop the `.mp4` straight into **Gyroflow** with no separate `.gcsv` file needed. Includes 7 exact-resolution factory HAL lens profiles in [`gyroflow_profiles/`](gyroflow_profiles/) *(0% idle CPU, toggleable live; optional `.gcsv` sidecar via `persist.garnet.gyrolog.gcsv 1` + automatic fallback)*.
- **Hardware OIS Off (Center-Lock) Toggle:** Dedicated **OIS Off** toggle in the Video & Pro Video top menu (`v`) right next to Open Gate (plus a 1-tap floating **`OIS OFF`** badge pill while active) that forces `LENS_OPTICAL_STABILIZATION_MODE = OFF` (AK7323 optical center-lock) for jello-free Gyroflow video stabilization while automatically keeping OIS enabled in Photo / Night / Pro Photo.

### Flagship Camera Modes
- **Dual Video (1-Tap Shortcut):** Record simultaneously with Front & Rear cameras, accessible directly from the Video top menu alongside Open Gate.
- **Motion Capture:** Enables hardware-assisted fast-action shutter tracking in Camera Settings.
- **Movie Effects (4 Modes):** Unlocks **Slow Shutter**, **Night Time-Lapse**, **Dolly Zoom**, and **Parallel World**.

### Photo, Pro Mode & 3rd-Party Camera Apps
- **Live Metered-Manual (`M.M.`) EV Meter (Sony-Style):** Real-time 1/3-EV (`-3.0` to `+3.0`, `<-3.0`, `>+3.0`) exposure metering pill in Full Manual **Pro Photo** and **Pro Video** driven by Qualcomm linear Bayer hardware stats with calibrated **Canon Log 1** offset compensation, 256-bin hardware highlight clipping indicator (`▲`), color-coded status (green at `0.0`, amber warn, red clip), and automatic hide in Auto modes.
- **All-Lens Pro RAW (`.dng`):** Unlocks 10-bit RAW capture on **Main, UltraWide, Front, and Macro** lenses, with safe auto-handling when switching between `64MP` and `RAW`.
- **UltraWide Long Exposure & High ISO:** Unlocks up to **16.1 seconds** shutter speed and **ISO 6400** on the `0.6x` UltraWide lens.
- **3rd-Party Camera2 Unlock (GCam / Open Camera / ProShot):** Removes artificial exposure and ISO caps so third-party apps get full **32.1s / ISO 6400** on Main and **16.1s / ISO 6400** on UltraWide.
- **Close-Focus Macro on Main Lens (`~7 cm`):** Extends the Main lens focus range closer for sharper close-up shots while keeping a hardware safety limit to protect the focus motor.
- **Photo-Only 2× In-Sensor Zoom:** Keeps crisp 2× In-Sensor Zoom active for photos while disabling it in video for noticeably cleaner low-light footage.
- **OOS16, HyperOS & AOSP Compatibility Fixes:** Fixes zoomed Photo OIS, Photo zoom crop mismatch, Live Photo / OLivePhoto saving, Pro JPG/Flash black-frame issues on OOS16 ports, and color-swap bugs on AOSP Universal Leica.

### Lenses, Zoom & Image Quality
- **Native Multi-Lens Switching (`0.6x ↔ 1x ↔ 10x`):** Smooth switching across Photo, Video, UltraWide, Macro, 64MP, and Pro modes with quick `[0.6x, 1x, 2x, 5x, 10x]` buttons.
- **Built-in Smooth Zoom:** Butter-smooth cinematic zoom transitions on button taps and gentle `0.6x ↔ 1x` lens handoff without needing LSPosed/Klee Zoom Mod, while keeping pinch-to-zoom instant 1:1.
- **Natural Image & Video Tuning:** Reduces harsh digital oversharpening and watercolor smoothing, cleans up UltraWide low-light chroma noise, enables full UltraWide distortion correction (LDC), balances colors & dynamic range, and uses full-sensor readout for sharper `<=30fps` 16:9 video.

### Audio Upgrade
- **Studio-Grade Video Audio (`AAC 320 kbps, 48 kHz Stereo`):** Upgrades all video recordings from muffled low-bitrate audio to crisp 320 kbps stereo.
- **Unprocessed Pro Video Log Audio:** Automatically switches to raw unprocessed stereo microphones when recording in Pro Video Log to eliminate aggressive AGC pumping and left/right volume imbalance.

### Dual-LED Flashlight & Video Torch Control
- **Brighter Dual-LED Output + Thermal Safety Guard:** Safely boosts flashlight and video fill-light brightness with automatic temperature protection (`55°C / 62°C / 70°C` derating & 15-minute auto-off).
- **MiuiCam Video Torch Pill (`Low / Med / High`):** Automatically appears in Video & Pro Video whenever the torch is turned on — tap to cycle between **70 mA, 130 mA, and 200 mA** live.
- **`Garnet Torch` Quick Settings Tile:** Adds a standalone **Garnet Torch** tile in Control Center *(zero SystemUI modifications)*:
  - **Tap:** Smooth fade-in / fade-out ON/OFF without closing Control Center.
  - **Long-Press:** Native OxygenOS-style frosted bottom sheet with a **flicker-free live `10–250 mA` logarithmic brightness slider**.

---

## Video Log Grading (DaVinci Resolve CST)
- **Exposure:** Keep midtones centered on the live histogram (`M.M. 0.0`) with highlights clear of clipping (`▲`), or import [`luts/Garnet_CLog1_to_Rec709.cube`](luts/Garnet_CLog1_to_Rec709.cube) / [`luts/Garnet_CLog1_Filmic_Rec709.cube`](luts/Garnet_CLog1_Filmic_Rec709.cube) directly in Pro Video → **LUT → Import LUT** for live Rec.709 monitoring.
- **Data Levels:** `Full` (`0–255` `pc/bt709` auto-detected via HEVC VUI & `colr`)
- **Input Color Space:** `Rec.709`
- **Input Gamma:** `Canon Log`
- **Output:** `Rec.709` / `Rec.709` *(or `Gamma 2.4`, or `Cineon Film Log` for 2383 LUTs)*
- **Grade:** Pull Exposure down `~-1.4` to `-2.4` stops as needed *(ISP chroma boost is neutralized at capture — grade color freely without baked-in skin/sky saturation)*.

## Installation
1. Download `garnet-cam-tweaks-v3.1.1.zip` from [Releases](https://github.com/vael01id/garnet-cam-tweaks/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. *(Optional)* Add the **Garnet Torch** tile via Control Center → Edit tiles to access smooth `10–250 mA` flashlight brightness control.
5. *(Optional)* Toggle 200Hz embedded Gyroflow logging live without rebooting: `setprop persist.garnet.gyrolog 0` (or `1`); also write `.gcsv` sidecars with `setprop persist.garnet.gyrolog.gcsv 1`.

## Uninstall
Remove the module from your root manager and reboot.

## Building from Source
Requires Android NDK r28 (`ANDROID_NDK_HOME` or `--ndk`) and Python 3:
```bash
python scripts/build.py
```

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
