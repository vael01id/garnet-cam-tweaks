# Garnet Lens Switch Module

Universal, **anti-bootloop** Magisk / KernelSU / APatch module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)** that fixes native lens switching, smooth zoom, and camera image quality.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS Ports, HyperOS 1–4 (CN/Global/ID/EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *falls back to HAL-only mode if APK is unsupported*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed / Vector required)*

## Key Features (`v1.7.0`)
- **Zero-overlay anti-bootloop:** patches and bind-mounts post-boot only (no `/system` or `/vendor` overlay, auto-re-patches after ROM/APK updates).
- **Native lens switching & zoom buttons:** Photo & Video SAT `0.6x ↔ 1x ↔ 10x` with `[0.6x, 1x, 3x, 5x, 10x]` quick buttons, UltraWide, Macro, 64MP, and Pro mode.
- **Built-in smooth zoom (`ZoomManager`):** per-VSync smoother injected directly into the APK with Wide→UW pre-warm hold, UW→Wide switch-zone damping, and instant 1:1 pinch-to-zoom pass-through (universal on OOS16, HyperOS 4, and Universal Leica).
- **GCam-style multi-scale Titan640 NR (`TF121` + `ANR121`):** preserves crisp fine/mid detail (`Full`/`DS4` Luma spatial bypass + light temporal averaging) while keeping coarse `DS16`/`DS64` and Chroma NR 100% active for calm, watercolor-free shadows and flat surfaces.
- **Calibrated colors & full `0.6x` LDC:** patches `cc13_ope` 3×3 CCM matrices and neutral `triglGAV1` WB on both OV64B40 Wide and IMX355 UltraWide, and unlocks `applySATUltraWideLDC` (`0x81170002`) across all supported APKs.
- **Sharper, cleaner video:** template-aware `ANDROID_EDGE_MODE` (`FAST` for Video, `OFF` for Photo), `1080p60` on Wide / VideoSAT (safe `30fps + EIS` on UW/Front/Macro), and thermally balanced bitrates (`H.264` up to `60 Mbps`, `HEVC` up to `51.3 Mbps`).

## Installation
1. Download `garnet-lens-switch-module-v1.7.0.zip` from [Releases](https://github.com/vael01id/garnet-switch-lens-module/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. Check `/data/adb/modules/garnet_oos16_uw_fix/patch.log` if you want to inspect patch status.

## Uninstall
Remove the module from your root manager and reboot.

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
