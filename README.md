# Garnet Lens Switch Module

Universal, **anti-bootloop** Magisk / KernelSU / APatch module for **Poco X6 5G / Redmi Note 13 Pro 5G (`garnet`)** that fixes native lens switching, smooth zoom, and camera image quality.

## Compatibility
- **Device:** `garnet` (Poco X6 5G / Redmi Note 13 Pro 5G)
- **ROM:** OxygenOS 16 / ColorOS Ports, HyperOS 1–4 (CN/Global/ID/EU), and AOSP / Lunaris
- **Camera App:** MIUI / Leica Camera (`com.android.camera`) — *falls back to HAL-only mode if APK is unsupported*
- **Root:** Magisk / KernelSU / APatch *(no LSPosed / Vector required)*

## Key Features (`v1.6.6`)
- **Zero-overlay anti-bootloop:** patches and bind-mounts post-boot only (no `/system` or `/vendor` overlay, auto-re-patches after ROM/APK updates).
- **Native lens switching & zoom buttons:** Photo & Video SAT `0.6x ↔ 1x ↔ 10x` with `[0.6x, 1x, 3x, 5x, 10x]` quick buttons, UltraWide, Macro, 64MP, and Pro mode.
- **Built-in smooth zoom (`ZoomManager`):** Klee-style per-VSync smoother injected directly into the APK (works universally on OOS16, HyperOS 4, and Universal Leica).
- **Cleaner photos & balanced colors:** disables oversharpening and watercolor Luma smearing while keeping hardware Chroma NR active, enables `0.6x` UW distortion correction, and corrects OV64B40 / IMX355 white balance tint.
- **Better video:** `1080p60` on Wide / VideoSAT (safe `30fps + EIS` on UW/Front/Macro) and thermally balanced bitrates (`H.264` up to `60 Mbps`, `HEVC` up to `51.3 Mbps`).

## Installation
1. Download `garnet-lens-switch-module-v1.6.6.zip` from [Releases](https://github.com/vael01id/garnet-switch-lens-module/releases/latest).
2. If you use **Klee Zoom Mod** (LSPosed / Vector), remove `com.android.camera` from its scope.
3. Flash in Magisk / KernelSU / APatch and reboot.
4. Check `/data/adb/modules/garnet_oos16_uw_fix/patch.log` if you want to inspect patch status.

## Uninstall
Remove the module from your root manager and reboot.

## Credits
- Vael ([@vael01id](https://github.com/vael01id))
