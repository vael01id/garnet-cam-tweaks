# Garnet Cam Tweaks

Universal, Magisk / KernelSU / APatch camera module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)**.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS ports, HyperOS 1–4 (CN/Global/ID/EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *falls back to HAL-only mode if unsupported*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed required)*

## Features
- **Native Lens Switching:** Smooth `0.6x ↔ 1x ↔ 10x` switching across Photo, Video, UltraWide, Macro, 64MP, and Pro modes with `[0.6x, 1x, 2x, 5x, 10x]` quick zoom buttons (`0.6x` hidden at `1080p60`, `1.0x–10x` unlocked at `1080p60`).
- **Mid-Recording Rear ↔ Front Camera Flip:** Keep the camera switch button visible while recording (`30fps` & `60fps`), auto-sync Front FPS (`1080p60` unlocked on Front) with Rear, preserve running timer, and auto-stitch clips into one upright MP4 with interleaved AAC audio.
- **Built-in Smooth Zoom:** Per-VSync symmetric log-space zoom smoother with smoothstep soft-start on both Zoom IN and Zoom OUT, gentle `0.6x ↔ 1x` lens handoff from any zoom level, and instant 1:1 pinch-to-zoom.
- **Zoomed Photo OIS Fix:** Keeps Main camera OIS active when zooming past `1.0x` in Photo mode.
- **Pro Mode 10-bit RAW & Stability:** Unlocks 10-bit `.dng` RAW capture in Pro Photo on OOS16, HyperOS, and Universal Leica, and fixes resolution-switch crash in Pro Video.
- **OOS16 & AOSP Universal Leica Photo Fixes:** Fixes black output on Pro JPG, Flash ON, and Torch captures on OxygenOS 16 ports, and automatically routes Universal Leica on AOSP custom ROMs (`patch-apk-direct`) to direct-HAL JPEG (fixing `qdgralloc` NV21 ↔ MIVI/`cameraId 5` NV12 blue/orange & red/purple chroma swap while keeping native MIVI intact on HyperOS 1–4).
- **Canon Log Video (`Pro Video`):** Unlocks Video Log across `720p`, `1080p 24/30/60fps`, `4K 24/30fps`, and **3.3K Open Gate** on all lenses using the official **Canon Log (`C-Log 1`)** curve (`7.3%–100% IRE`, artifact-free highlights, muted Log saturation, sharpening disabled).
- **3.3K Open Gate (`3280×2464` 4:3, 24/30fps):** Dedicated `"Open Gate"` toggle in the top menu for both **Video** and **Pro Video (LOG)** with WYSIWYG 4:3 viewfinder, full `4624×3472` / `3264×2448` sensor readout, active EIS, full `0.6x–10x` lens switching, and locked `30fps` default (or optional `24fps`, bypassing Qualcomm IPA's `25fps` thermal clamp).
- **Upgraded 16:9 Video IQ (`1080p24/30` & `4K24/30`):** Universally routes `<=30fps` 16:9 Video on Wide (`ov64b40` / `s5khp3`) and UltraWide (`imx355`) to their matching-width full `4:3` sensor modes — delivering the exact same sharp detail, rich non-pale color pipeline, and clean noise reduction as Open Gate/Photo while keeping `1080p60`, EIS, and `0.6x–10x` lens switching intact.
- **Optional `24fps` Cinema Cadence (`1080p24` & `4K24`):** Unlocks native `24` in the top FPS bar alongside `30` (default) and `60`, using the hardware `[24, 24]` sensor FPS range (also respected in 3.3K Open Gate).
- **4K & 24/60fps Hardware Gyro EIS:** Unlocks native HAL EISv3 (`vsquality` + `is60fpseisSupported`/`is1080p60fpseisSupported`) for `4K30`, `4K24`, `1080p24`, and `1080p60` alongside `720p30` and `1080p30`.
- **Locked `1080p60` & Full `42°C` Thermal FPS Fix:** Disables low-light dynamic FPS drops (`is60fpsDynamicSupported=FALSE`, `dynamicFpsSupported=0@0`) and removes both `42°C → 25fps` Qualcomm IPA clamps (keeping `45°C`/`48°C` thermal safety intact).
- **Smart Bitrate Split (SDR Daily vs Canon Log):** Balances daily SDR video for ~35–40% smaller files & cooler encoding (`4K`/Open Gate `45M HEVC / 58M H.264`; `1080p60` `28M / 36M`; `1080p24/30` `20M / 26M`; `720p` `12M / 16M`), while automatically switching to full grading bitrates whenever **Pro Video Canon Log** is active (`4K`/Open Gate `63M HEVC / 78M H.264`; `1080p` `33M / 42M`; `720p` `19M / 25M`).
- **Photo Zoom, Live Photo & Canon Log Fix (v2.5.3):** Fixes single-shot Photo zoom (`0.6x–10x`) saved JPG mismatch by dynamically setting `SCALER_CROP_REGION` alongside `CONTROL_ZOOM_RATIO` in `applyZoomRatio` (unified with the Canon Log `TonemapCurve` / Open Gate 30fps `ZoomManager` hook so both work simultaneously) and forcing `applySuperResolution(false)` in `MiCamera2ShotStill` (preventing HAL `ChiFeature2Generic::updateCropRegionForSR` from wiping digital zoom crop); fixes Live Photo (`MotionPhoto`) single-shot `NullPointerException` in `CircularMediaRecorder` and writes OOS16 Gallery `UserComment=Oplus_8388608` (`tagflags 0x800000` OLivePhoto) alongside standard Google `GCamera:MotionPhoto="1"` + embedded HEVC/AAC MP4.
- **Low-Light ISP & Stabilization Overhaul (v2.5.0):** Chromatix7 high-ISO chroma-only `anr12_ope_v2` spatial NR + `tf12_ope_v2` temporal chroma NR (fixes stock UltraWide `a2_max_c=256->255` 8-bit overflow, raises high-ISO `a2_min_c` & static-only `a1C/a4C` while keeping luma & motion thresholds 100% stock) + `asf33_ope_v2` anti-grit reduction strictly above ISO 800 (ISO <=800 100% stock), pre-MIPI sensor digital gain unlock (OV64B 4x / IMX355 2x), shutter-first AEC exposure knees, EISv3 Z-Lock roll stabilization, smart daytime OIS center-lock, and boosted FHD60/UW EIS margins.
- **Image Quality Tuning:** Full-strength temporal NR (TF121) paired with anti-watercolor luma tuning (ANR121), dedicated UltraWide (`0.6x`) low-light shadow Chroma NR (eliminates red/magenta speckles without blurring luma), `IPELTM151` dynamic range tuning (gentle shadow lift, smoother highlight roll-off, cleaner local contrast), reduced digital oversharpening (0% sharpening in Video Log, soft natural detail with zero coarse halos in Photo/Video), calibrated Rec.709 colors, and full `0.6x` distortion correction (LDC).

## Video Log Grading (DaVinci Resolve CST)
- **Exposure:** Keep midtones centered on the live histogram with highlights clear of the right edge (or enable Exposure Verification / Zebra in Pro Video; with Auto ISO, use `EV 0` indoors and `EV -0.7` to `-1.0` outdoors).
- **Input Color Space:** `Rec.709`
- **Input Gamma:** `Canon Log`
- **Output:** `Rec.709` / `Rec.709` (or `Gamma 2.4`, or `Cineon Film Log` for 2383 LUTs)
- **Grade:** Pull Exposure down `~-1.4` to `-2.4` stops as needed and add `+15–25%` saturation to taste.

## Installation
1. Download `garnet-cam-tweaks-v2.5.3.zip` from [Releases](https://github.com/vael01id/garnet-cam-tweaks/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. Optional: check `/data/adb/modules/garnet_oos16_uw_fix/patch.log` to verify patch status.

## Uninstall
Remove the module from your root manager and reboot.

## Building from Source
Requires Android NDK r28 (`ANDROID_NDK_HOME` or `--ndk`) and Python 3:
```bash
python scripts/build.py
```
Compiles `scripts/src/*.c` into the zero-relocation ARM64 static-PIE binary (`module/bin/arm64/garnet_patcher`), verifies `0` relocations and 16KB-page-safe `PT_LOAD` alignment, and packages `dist/garnet-cam-tweaks-v2.5.3.zip`. Java helper sources (`ZoomManager.java`, `VirtualCameraReprocessor.java`) live under `scripts/java/`.

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
