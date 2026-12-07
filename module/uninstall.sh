#!/system/bin/sh
killall garnet_gyrolog 2>/dev/null || true
rm -f /data/local/tmp/.garnet_gyrolog.lock 2>/dev/null || true
killall garnet_torchd 2>/dev/null || true
rm -f /data/local/tmp/.garnet_torchd.lock 2>/dev/null || true
pm uninstall com.garnet.torchtile >/dev/null 2>&1 || true
rm -f /data/dalvik-cache/arm64/*MiuiCamera* /data/dalvik-cache/arm64/*com.android.camera* 2>/dev/null
rm -rf /data/misc/profiles/cur/0/com.android.camera /data/misc/profiles/ref/com.android.camera 2>/dev/null
