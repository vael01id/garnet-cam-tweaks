package com.garnet.torchtile;

import android.content.ComponentName;
import android.content.Context;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraManager;
import android.os.Handler;
import android.os.Looper;
import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;

public final class TorchTileService extends TileService {
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private volatile boolean cameraBusy = false;
    private volatile TorchClient.Status lastStatus = null;
    private CameraManager camMgr = null;
    private String rearFlashCamId = null;
    private CameraManager.TorchCallback torchCb = null;

    static void requestRefresh(Context ctx) {
        try {
            TileService.requestListeningState(ctx.getApplicationContext(),
                    new ComponentName(ctx.getApplicationContext(), TorchTileService.class));
        } catch (Throwable ignored) {
        }
    }

    @Override
    public void onStartListening() {
        super.onStartListening();
        registerCameraMonitor();
        refreshAsync();
    }

    @Override
    public void onStopListening() {
        unregisterCameraMonitor();
        super.onStopListening();
    }

    @Override
    public void onClick() {
        super.onClick();
        if (cameraBusy) {
            applyTileState(lastStatus);
            return;
        }
        final int savedMa = TorchClient.loadSavedMa(this);
        TorchClient.EXEC.execute(new Runnable() {
            @Override
            public void run() {
                TorchClient.Status cur = TorchClient.status();
                final TorchClient.Status next;
                if (!cur.reachable || (cur.hwOn && "VID".equals(cur.mode))) {
                    next = cur;
                } else if (cur.hwOn && "QS".equals(cur.mode)) {
                    next = TorchClient.offQs();
                } else {
                    next = TorchClient.setQsMa(savedMa);
                }
                lastStatus = next;
                mainHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        applyTileState(next);
                    }
                });
            }
        });
    }

    private void refreshAsync() {
        TorchClient.EXEC.execute(new Runnable() {
            @Override
            public void run() {
                final TorchClient.Status st = TorchClient.status();
                lastStatus = st;
                mainHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        applyTileState(st);
                    }
                });
            }
        });
    }

    private void applyTileState(TorchClient.Status st) {
        Tile tile = getQsTile();
        if (tile == null) return;
        tile.setLabel("Garnet Torch");
        if (st == null || !st.reachable) {
            tile.setState(Tile.STATE_UNAVAILABLE);
            tile.setSubtitle("Starting\u2026");
            tile.setStateDescription("Torch service starting");
        } else if (st.thermalLockout) {
            tile.setState(Tile.STATE_INACTIVE);
            tile.setSubtitle("Hot \u2014 wait");
            tile.setStateDescription("Cooling down after thermal shutoff");
        } else if (st.hwOn && "QS".equals(st.mode)) {
            tile.setState(Tile.STATE_ACTIVE);
            int pct = TorchClient.maToPercent(st.effMa);
            String sub = (st.thermLvl >= 1 && st.targetMa > st.effMa) ? (pct + "% \u00B7 Warm") : (pct + "%");
            tile.setSubtitle(sub);
            tile.setStateDescription("On, " + pct + " percent. Long press to adjust brightness.");
        } else if (st.hwOn && "VID".equals(st.mode)) {
            tile.setState(Tile.STATE_UNAVAILABLE);
            tile.setSubtitle("Camera");
            tile.setStateDescription("Video torch active");
        } else if (cameraBusy) {
            tile.setState(Tile.STATE_UNAVAILABLE);
            tile.setSubtitle("In use");
            tile.setStateDescription("Unavailable while camera is using flash");
        } else {
            tile.setState(Tile.STATE_INACTIVE);
            tile.setSubtitle("");
            tile.setStateDescription("Off. Long press to adjust brightness.");
        }
        tile.updateTile();
    }

    private void registerCameraMonitor() {
        if (torchCb != null) return;
        try {
            camMgr = (CameraManager) getSystemService(Context.CAMERA_SERVICE);
            if (camMgr == null) return;
            for (String id : camMgr.getCameraIdList()) {
                CameraCharacteristics cc = camMgr.getCameraCharacteristics(id);
                Integer facing = cc.get(CameraCharacteristics.LENS_FACING);
                Boolean hasFlash = cc.get(CameraCharacteristics.FLASH_INFO_AVAILABLE);
                if (facing != null && facing.intValue() == CameraCharacteristics.LENS_FACING_BACK
                        && Boolean.TRUE.equals(hasFlash)) {
                    rearFlashCamId = id;
                    break;
                }
            }
            if (rearFlashCamId == null) return;
            torchCb = new CameraManager.TorchCallback() {
                @Override
                public void onTorchModeUnavailable(String cameraId) {
                    if (rearFlashCamId.equals(cameraId)) {
                        cameraBusy = true;
                        applyTileState(lastStatus);
                    }
                }

                @Override
                public void onTorchModeChanged(String cameraId, boolean enabled) {
                    if (rearFlashCamId.equals(cameraId)) {
                        cameraBusy = false;
                        applyTileState(lastStatus);
                    }
                }
            };
            camMgr.registerTorchCallback(torchCb, mainHandler);
        } catch (Throwable ignored) {
            torchCb = null;
        }
    }

    private void unregisterCameraMonitor() {
        if (camMgr != null && torchCb != null) {
            try {
                camMgr.unregisterTorchCallback(torchCb);
            } catch (Throwable ignored) {
            }
        }
        torchCb = null;
    }
}
