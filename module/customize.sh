SKIPUNZIP=0

[ "$ARCH" = "arm64" ] || abort "! Unsupported architecture: $ARCH (arm64 required)"

DEV="$(getprop ro.product.device)"
VDEV="$(getprop ro.product.vendor.device)"
PDEV="$(getprop ro.build.product)"
if [ "$DEV" != "garnet" ] && [ "$VDEV" != "garnet" ] && [ "$PDEV" != "garnet" ]; then
  abort "! Unsupported device: $DEV (garnet required)"
fi

PATCHER="$MODPATH/bin/arm64/garnet_patcher"
[ -f "$PATCHER" ] || abort "! Missing patcher binary"
chmod 0755 "$PATCHER"
[ -f "$MODPATH/bin/arm64/garnet_gyrolog" ] && chmod 0755 "$MODPATH/bin/arm64/garnet_gyrolog"

# Zero-overlay anti-bootloop design: NEVER create $MODPATH/system/ or $MODPATH/vendor/.
# All patched files live in $MODPATH/patched_vendor/ and $MODPATH/apk/ and are bind-mounted
# ONLY after sys.boot_completed=1 by service.sh.
rm -rf "$MODPATH/system" "$MODPATH/vendor" "$MODPATH/system.prop" 2>/dev/null || true
mkdir -p "$MODPATH/patched_vendor/etc/camera"
mkdir -p "$MODPATH/patched_vendor/lib64/hw"
mkdir -p "$MODPATH/patched_vendor/lib64/camera"
mkdir -p "$MODPATH/apk/empty_oat"

LOG="$MODPATH/patch.log"
: > "$LOG"
echo "=== Garnet Cam Tweaks v3.0.0 install ($(date 2>/dev/null || true)) ===" >> "$LOG"
echo "ROM: $(getprop ro.build.fingerprint)" >> "$LOG"

file_stamp() {
  stat -c '%s:%Y' "$1" 2>/dev/null || ls -l "$1" 2>/dev/null
}
PATCHER_STAMP="$(file_stamp "$PATCHER")"

# Detect upgrade from legacy v1.0-v1.2 overlay module (which currently overlays /vendor).
# Defer vendor patching to first post-boot service.sh run when /vendor is 100% clean stock.
LEGACY_OVERLAY=0
if [ -d /data/adb/modules/garnet_oos16_uw_fix/system/vendor ]; then
  LEGACY_OVERLAY=1
fi
if grep -qs '/vendor/lib64/hw/camera.qcom.so' /proc/mounts 2>/dev/null; then
  LEGACY_OVERLAY=1
fi

if [ "$LEGACY_OVERLAY" = "1" ]; then
  ui_print "- Upgrading from previous version: vendor HAL will auto-patch cleanly after reboot"
  echo "[DEFER] Legacy overlay/bind-mount active; service.sh will patch from clean stock after reboot" >> "$LOG"
else
  ui_print "- Patching camera HAL into non-overlay staging..."

  for CAMX_REL in etc/camera/camxoverridesettingsOfUltra.txt etc/camera/camxoverridesettings.txt; do
    CAMX_SRC="/vendor/$CAMX_REL"
    [ -f "$CAMX_SRC" ] || continue
    CAMX_DST="$MODPATH/patched_vendor/$CAMX_REL"
    if "$PATCHER" patch-camx "$CAMX_SRC" "$CAMX_DST" >> "$LOG" 2>&1; then
      printf '%s:%s\n' "$(file_stamp "$CAMX_SRC")" "$PATCHER_STAMP" > "${CAMX_DST}.src_stamp"
      ui_print "  [OK] $(basename "$CAMX_SRC")"
    else
      rm -f "$CAMX_DST" "${CAMX_DST}.src_stamp"
      ui_print "  [SKIP] $(basename "$CAMX_SRC") (kept stock)"
    fi
  done

  patch_vendor_file() {
    local MODE="$1" KIND="$2" SRC="$3" DST="$4" RC=0
    [ -f "$SRC" ] || return 0
    if [ "$MODE" = "tuned" ]; then
      "$PATCHER" patch-tuned "$KIND" "$SRC" "$DST" >> "$LOG" 2>&1
    elif [ "$MODE" = "sensormod" ]; then
      "$PATCHER" patch-sensormod "$KIND" "$SRC" "$DST" >> "$LOG" 2>&1
    elif [ "$MODE" = "mprof" ]; then
      "$PATCHER" patch-media-profiles "$SRC" "$DST" >> "$LOG" 2>&1
    else
      "$PATCHER" patch-hal "$KIND" "$SRC" "$DST" >> "$LOG" 2>&1
    fi
    RC=$?
    if [ "$RC" -eq 0 ] && [ -f "$DST" ]; then
      printf '%s:%s\n' "$(file_stamp "$SRC")" "$PATCHER_STAMP" > "${DST}.src_stamp"
      ui_print "  [OK] $KIND"
    else
      rm -f "$DST" "${DST}.src_stamp"
      ui_print "  [SKIP] $KIND (kept stock; see patch.log)"
    fi
  }

  patch_vendor_file hal       camera_qcom      /vendor/lib64/hw/camera.qcom.so                                        "$MODPATH/patched_vendor/lib64/hw/camera.qcom.so"
  patch_vendor_file hal       chi_override     /vendor/lib64/hw/com.qti.chi.override.so                               "$MODPATH/patched_vendor/lib64/hw/com.qti.chi.override.so"
  patch_vendor_file hal       mcreprocrt       /vendor/lib64/com.qti.feature2.mcreprocrt.so                           "$MODPATH/patched_vendor/lib64/com.qti.feature2.mcreprocrt.so"
  patch_vendor_file hal       feature2_generic /vendor/lib64/com.qti.feature2.generic.so                              "$MODPATH/patched_vendor/lib64/com.qti.feature2.generic.so"
  patch_vendor_file hal       ov64b_drv        /vendor/lib64/camera/com.qti.sensor.garnet_aac_ov64b40_wide_i.so       "$MODPATH/patched_vendor/lib64/camera/com.qti.sensor.garnet_aac_ov64b40_wide_i.so"
  patch_vendor_file hal       imx355_drv       /vendor/lib64/camera/com.qti.sensor.garnet_ofilm_imx355_ultra_ii.so    "$MODPATH/patched_vendor/lib64/camera/com.qti.sensor.garnet_ofilm_imx355_ultra_ii.so"
  patch_vendor_file hal       imx355_drv       /vendor/lib64/camera/com.qti.sensor.garnet_sunny_imx355_ultra_i.so     "$MODPATH/patched_vendor/lib64/camera/com.qti.sensor.garnet_sunny_imx355_ultra_i.so"
  patch_vendor_file sensormod ov64b            /vendor/lib64/camera/com.qti.sensormodule.garnet_aac_ov64b40_wide_i.bin "$MODPATH/patched_vendor/lib64/camera/com.qti.sensormodule.garnet_aac_ov64b40_wide_i.bin"
  patch_vendor_file sensormod imx355           /vendor/lib64/camera/com.qti.sensormodule.garnet_ofilm_imx355_ultra_ii.bin "$MODPATH/patched_vendor/lib64/camera/com.qti.sensormodule.garnet_ofilm_imx355_ultra_ii.bin"
  patch_vendor_file sensormod imx355           /vendor/lib64/camera/com.qti.sensormodule.garnet_sunny_imx355_ultra_i.bin "$MODPATH/patched_vendor/lib64/camera/com.qti.sensormodule.garnet_sunny_imx355_ultra_i.bin"
  patch_vendor_file tuned     wide             /vendor/lib64/camera/com.qti.tuned.garnet_aac_ov64b40_wide_i.bin       "$MODPATH/patched_vendor/lib64/camera/com.qti.tuned.garnet_aac_ov64b40_wide_i.bin"
  patch_vendor_file tuned     ultra            /vendor/lib64/camera/com.qti.tuned.garnet_ofilm_imx355_ultra_global_ii.bin "$MODPATH/patched_vendor/lib64/camera/com.qti.tuned.garnet_ofilm_imx355_ultra_global_ii.bin"
  patch_vendor_file mprof     media_profiles   /vendor/etc/media_profiles_parrot_v0.xml                                "$MODPATH/patched_vendor/etc/media_profiles_parrot_v0.xml"
  patch_vendor_file mprof     media_profiles   /vendor/etc/media_profiles_V1_0.xml                                     "$MODPATH/patched_vendor/etc/media_profiles_V1_0.xml"
fi

APK_PATCH_CMD="patch-apk"
if [ ! -d /my_product ] && [ ! -d /mi_ext ] && [ ! -f /system_ext/lib64/libcsextimpl.so ] && \
   [ ! -d /system_ext/priv-app/MiuiSystemUI ] && [ ! -d /product/priv-app/MiuiSystemUI ] && \
   [ ! -d /system/priv-app/MiuiSystemUI ]; then
  APK_PATCH_CMD="patch-apk-aosp"
fi

CAM_APK="$(pm path com.android.camera 2>/dev/null | head -n 1 | sed 's/^package://')"
if [ -n "$CAM_APK" ] && [ -f "$CAM_APK" ]; then
  if grep -qs " $CAM_APK " /proc/mounts 2>/dev/null; then
    ui_print "- Camera APK currently mounted: will auto-patch cleanly after reboot"
    echo "[DEFER] Camera APK currently bind-mounted; service.sh will patch after reboot" >> "$LOG"
  else
    ui_print "- Checking MIUI/Leica Camera APK ($APK_PATCH_CMD)..."
    if "$PATCHER" "$APK_PATCH_CMD" "$CAM_APK" "$MODPATH/apk/camera_patched.apk" >> "$LOG" 2>&1 && [ -f "$MODPATH/apk/camera_patched.apk" ]; then
      printf '%s:%s:%s\n' "$(file_stamp "$CAM_APK")" "$APK_PATCH_CMD" "$PATCHER_STAMP" > "$MODPATH/apk/.src_stamp"
      ui_print "  [OK] MIUI/Leica Camera APK patched"
    else
      rm -f "$MODPATH/apk/camera_patched.apk" "$MODPATH/apk/.src_stamp"
      ui_print "  [SKIP] Camera APK not matched (HAL-only mode; kept stock APK)"
    fi
  fi
else
  ui_print "- MIUI/Leica Camera not found (HAL-only mode)"
fi

ui_print "- Setting permissions..."
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/bin/arm64/garnet_patcher" 0 0 0755
[ -f "$MODPATH/bin/arm64/garnet_gyrolog" ] && set_perm "$MODPATH/bin/arm64/garnet_gyrolog" 0 0 0755
[ -f "$MODPATH/bin/arm64/garnet_torchd" ] && set_perm "$MODPATH/bin/arm64/garnet_torchd" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/uninstall.sh" 0 0 0755

ui_print "- Done! Zero early-boot /vendor overlay (anti-bootloop safe)."
ui_print "- Reboot to apply post-boot."
