# Garnet Lens Switch Module

Universal, **anti-bootloop** Magisk / KernelSU / APatch module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)** that fixes native lens switching, smooth zoom, and camera image quality.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS Ports, HyperOS 1–4 (CN/Global/ID/EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *falls back to HAL-only mode if APK is unsupported*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed / Vector required)*

## Key Features (`v1.8.1`)
- **Zero-overlay anti-bootloop:** patches and bind-mounts post-boot only (no `/system` or `/vendor` overlay, auto-re-patches after ROM/APK updates).
- **Photo SAT Zoom OIS Fix (`> 1.0x`):** keeps Main Cam OIS optically active across zoomed Photo SAT shots (patches `isOISSupportedAfterZoom` zoom gate in APK + `OIS_MGR`/`APOIS` zoom-mode in `camera.qcom.so`).
- **Native lens switching & zoom buttons:** Photo & Video SAT `0.6x ↔ 1x ↔ 10x` with `[0.6x, 1x, 3x, 5x, 10x]` quick buttons, UltraWide, Macro, 64MP, and Pro mode.
- **Built-in smooth zoom (`ZoomManager`):** per-VSync smoother injected directly into the APK with Wide→UW pre-warm hold, UW→Wide switch-zone damping, and instant 1:1 pinch-to-zoom pass-through (universal on OOS16, HyperOS 4, and Universal Leica).
- **Pro Mode 10-bit RAW Photo (`item 237`) & OOS16 Pro/Flash JPG Fix:** unlocks `pref_camera_raw_key` in Pro Photo across OOS16, HyperOS 4, and Universal Leica (`RAW16`/`RAW10`, `whiteLevel=1023`), and fixes black output on OOS16 non-ZSL captures (Pro JPG, Flash ON, Torch) caused by `TEMPLATE_STILL_CAPTURE` TFE0 ROI/AEC errors.
- **8-bit Rec.709 Video Log (`Pro Video`, all resolutions & FPS):** unlocks Video Log across `720p` / `1080p 30/60fps` / `4K 30fps` and all lenses, injecting a uniform 64-point Rec.709-gamut logarithmic `TonemapCurve` (`0.130..0.890`, `k=70`) in HAL `IPEGamma161` + low Log saturation + `EDGE_MODE=OFF` (safe 8-bit `Main` profile for `SM7435` VPU, cleanly gradeable in DaVinci Resolve).
- **Balanced Titan640 NR (`TF121` + `ANR121`):** `TF121` Full-res at `87.5%` (`v - v>>3`) and `ANR121` Full-res `CYLPF`-only bypass (`[x8,#0x114] |= 0x2`) while keeping edge-preserving `Process_RNF`, `DCBlend2`, `DS4`/`DS16`/`DS64`, and Chroma NR `100%` active—clean indoor walls & shadows with crisp texture and zero watercolor smear.
- **Natural calibrated colors & full `0.6x` LDC:** restores rich `1.05x` (`OV64B40` Main, `WB 0.996/0.996`) & matched `1.04x` (`IMX355` UltraWide, `WB 1.015/0.975`) Rec.709 `cc13_ope` 3×3 CCM matrices, and unlocks `applySATUltraWideLDC` (`0x81170002`) across all supported APKs.
- **Crisp halo-free detail & Log-ready video bitrates:** `ANDROID_EDGE_MODE = FAST (1)` across all templates (`ASF33` micro-contrast active without `HIGH_QUALITY` halos), `1080p60` on Wide / VideoSAT (safe `30fps + EIS` on UW/Front/Macro), and sweet-spot bitrates (`4K`: HEVC `63M` / H.264 `78M`; `1080p`: HEVC `33M` / H.264 `42M`; `720p`: HEVC `19M` / H.264 `25M`; `<8M` / `>=60M` preserved).

## Installation
1. Download `garnet-lens-switch-module-v1.8.1.zip` from [Releases](https://github.com/vael01id/garnet-switch-lens-module/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. Check `/data/adb/modules/garnet_oos16_uw_fix/patch.log` if you want to inspect patch status.

## Uninstall
Remove the module from your root manager and reboot.

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
