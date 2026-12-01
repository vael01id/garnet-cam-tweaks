# Garnet Cam Tweaks

Universal, **anti-bootloop** Magisk / KernelSU / APatch camera module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)**.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS ports, HyperOS 1–4 (CN/Global/ID/EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *falls back to HAL-only mode if unsupported*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed required)*

## Features
- **Anti-Bootloop Design:** Zero `/system` or `/vendor` overlay; patches and bind-mounts post-boot only, and auto-re-patches after ROM/APK updates.
- **Native Lens Switching:** Smooth `0.6x ↔ 1x ↔ 10x` switching across Photo, Video, UltraWide, Macro, 64MP, and Pro modes with `[0.6x, 1x, 3x, 5x, 10x]` quick zoom buttons.
- **Built-in Smooth Zoom:** Per-VSync zoom smoother injected into the camera app with smooth Wide↔UW transitions and instant 1:1 pinch-to-zoom.
- **Zoomed Photo OIS Fix:** Keeps Main camera OIS active when zooming past `1.0x` in Photo mode.
- **Pro Mode 10-bit RAW Photo:** Unlocks 10-bit `.dng` RAW capture in Pro Photo on OOS16, HyperOS, and Universal Leica.
- **OOS16 Pro & Flash Fix:** Fixes black output on Pro JPG, Flash ON, and Torch captures on OxygenOS 16 ports.
- **Canon Log Video (`Pro Video`):** Unlocks Video Log across `720p`, `1080p 30/60fps`, and `4K 30fps` on all lenses using the official **Canon Log (`C-Log 1`)** curve (`7.3%–100% IRE`, artifact-free highlights, muted Log saturation, sharpening disabled).
- **Upgraded Video Bitrates:** Higher Log-ready bitrates (`4K`: 63M HEVC / 78M H.264; `1080p`: 33M / 42M; `720p`: 19M / 25M) and `1080p60` support.
- **Image Quality Tuning:** Balanced noise reduction (clean shadows without watercolor smear), reduced digital oversharpening (0% sharpening in Video Log, soft natural detail with zero coarse halos in Photo/Video), calibrated Rec.709 colors, and full `0.6x` distortion correction (LDC).

## Video Log Grading (DaVinci Resolve CST)
- **Exposure:** Keep midtones centered on the live histogram with highlights clear of the right edge (or enable Exposure Verification / Zebra in Pro Video; with Auto ISO, use `EV 0` indoors and `EV -0.7` to `-1.0` outdoors).
- **Input Color Space:** `Rec.709`
- **Input Gamma:** `Canon Log`
- **Output:** `Rec.709` / `Rec.709` (or `Gamma 2.4`, or `Cineon Film Log` for 2383 LUTs)
- **Grade:** Pull Exposure down `~-1.4` to `-2.4` stops as needed and add `+15–25%` saturation to taste.

## Installation
1. Download `garnet-cam-tweaks-v1.9.1.zip` from [Releases](https://github.com/vael01id/garnet-cam-tweaks/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. Optional: check `/data/adb/modules/garnet_oos16_uw_fix/patch.log` to verify patch status.

## Uninstall
Remove the module from your root manager and reboot.

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
