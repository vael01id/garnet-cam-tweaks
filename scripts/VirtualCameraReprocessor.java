import android.graphics.ImageFormat;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.media.ImageReader;
import android.media.ImageWriter;
import android.os.SystemClock;
import android.util.Log;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.util.List;

/**
 * Runtime NV12/NV21 U<->V swap fix for VirtualCameraReprocessor on AOSP ROMs.
 *
 * Keeps native MIVI (AlgoUp + LocalParallel: ArcSoft SR 2x/5x/10x zoom, HDR,
 * MFNR, Leica 2D LUT, Super Night, Portrait) 100% intact. When AOSP qdgralloc
 * tags MIVI's NV12 output buffer as NV21 (CameraNativeTool.isNv21 == true),
 * swaps adjacent chroma pairs into a writable same-format buffer before
 * queueing to cameraId 5's reprocess ImageWriter.
 */
public final class VirtualCameraReprocessor {
    private static final String TAG = "GarnetUVFix";
    private static final Object LOCK = new Object();

    private static Field sFieldWriter;
    private static Field sFieldData;
    private static Method sMethGetMain;
    private static Method sMethIsNv21;
    private static boolean sNativeToolChecked;

    private static ImageReader sReader;
    private static ImageWriter sWriter;
    private static int sPoolW;
    private static int sPoolH;
    private static boolean sPoolIsNv21;

    private static byte[] sYRow;
    private static byte[] sURow;
    private static byte[] sVRow;
    private static byte[] sDstChroma;

    private VirtualCameraReprocessor() {}

    public static void apply(Object reproc) {
        if (reproc == null) return;
        ImageWriter writer = null;
        Image src = null;
        try {
            Class<?> cls = reproc.getClass();
            if (sFieldWriter == null) {
                Field fw = cls.getDeclaredField("mReprocessImageWriter");
                fw.setAccessible(true);
                Field fd = cls.getDeclaredField("mCurrentProcessingData");
                fd.setAccessible(true);
                sFieldWriter = fw;
                sFieldData = fd;
            }
            writer = (ImageWriter) sFieldWriter.get(reproc);
            Object data = sFieldData.get(reproc);
            if (writer == null || data == null) return;
            if (sMethGetMain == null) {
                Method m = data.getClass().getMethod("getMainImage");
                m.setAccessible(true);
                sMethGetMain = m;
            }
            List<?> list = (List<?>) sMethGetMain.invoke(data);
            if (list == null || list.isEmpty()) return;
            src = (Image) list.get(0);
            if (src == null) return;

            if (src.getFormat() != ImageFormat.YUV_420_888 || !checkIsNv21(src)) {
                writer.queueInputImage(src);
                return;
            }

            int w = src.getWidth();
            int h = src.getHeight();
            if ((w & 1) != 0 || (h & 1) != 0 || w < 2 || h < 2) {
                writer.queueInputImage(src);
                return;
            }

            long t0 = SystemClock.uptimeMillis();
            boolean queued = false;
            boolean poolNv21 = true;
            Image dst = null;
            Image ready = null;
            synchronized (LOCK) {
                ensurePoolLocked(w, h);
                poolNv21 = sPoolIsNv21;
                dst = sWriter.dequeueInputImage();
                if (dst != null && copyAndFixChromaLocked(src, dst, w, h, poolNv21)) {
                    dst.setTimestamp(src.getTimestamp());
                    sWriter.queueInputImage(dst);
                    dst = null;
                    ready = sReader.acquireNextImage();
                    if (ready == null) {
                        try { Thread.sleep(5); } catch (InterruptedException ignored) {}
                        ready = sReader.acquireNextImage();
                    }
                    if (ready != null) {
                        writer.queueInputImage(ready);
                        ready = null;
                        queued = true;
                    }
                }
                if (dst != null) {
                    try { dst.close(); } catch (Throwable ignored) {}
                }
                if (ready != null) {
                    try { ready.close(); } catch (Throwable ignored) {}
                }
            }

            if (queued) {
                try { src.close(); } catch (Throwable ignored) {}
                Log.i(TAG, "swapped " + w + "x" + h
                        + " poolNv21=" + poolNv21 + " in "
                        + (SystemClock.uptimeMillis() - t0) + "ms");
                return;
            }
            writer.queueInputImage(src);
        } catch (Throwable t) {
            Log.w(TAG, "fallback to passthrough: " + t);
            if (writer != null && src != null) {
                try { writer.queueInputImage(src); } catch (Throwable ignored) {}
            }
        }
    }

    private static boolean checkIsNv21(Image img) {
        HardwareBuffer hb = null;
        try {
            if (!sNativeToolChecked) {
                sNativeToolChecked = true;
                try {
                    Class<?> nt = Class.forName("com.xiaomi.gl.texture.CameraNativeTool");
                    Method m = nt.getMethod("isNv21", HardwareBuffer.class);
                    m.setAccessible(true);
                    sMethIsNv21 = m;
                } catch (Throwable t) {
                    Log.w(TAG, "CameraNativeTool.isNv21 unavailable: " + t);
                }
            }
            if (sMethIsNv21 == null) return true;
            hb = img.getHardwareBuffer();
            if (hb == null) return true;
            Object res = sMethIsNv21.invoke(null, hb);
            return Boolean.TRUE.equals(res);
        } catch (Throwable t) {
            Log.w(TAG, "isNv21 check failed: " + t);
            return true;
        } finally {
            if (hb != null) {
                try { hb.close(); } catch (Throwable ignored) {}
            }
        }
    }

    private static void ensurePoolLocked(int w, int h) {
        if (sReader != null && sWriter != null && sPoolW == w && sPoolH == h) return;
        closePoolLocked();
        ImageReader reader = ImageReader.newInstance(w, h, ImageFormat.YUV_420_888, 3);
        ImageWriter writer = ImageWriter.newInstance(reader.getSurface(), 3);
        boolean poolNv21 = true;
        Image probeIn = null;
        Image probeOut = null;
        try {
            probeIn = writer.dequeueInputImage();
            if (probeIn != null) {
                writer.queueInputImage(probeIn);
                probeIn = null;
                probeOut = reader.acquireNextImage();
                if (probeOut != null) {
                    poolNv21 = checkIsNv21(probeOut);
                }
            }
        } catch (Throwable t) {
            Log.w(TAG, "pool probe failed, assuming NV21: " + t);
        } finally {
            if (probeIn != null) { try { probeIn.close(); } catch (Throwable ignored) {} }
            if (probeOut != null) { try { probeOut.close(); } catch (Throwable ignored) {} }
        }
        sReader = reader;
        sWriter = writer;
        sPoolW = w;
        sPoolH = h;
        sPoolIsNv21 = poolNv21;
        Log.i(TAG, "init pool " + w + "x" + h + " poolNv21=" + poolNv21);
    }

    private static void closePoolLocked() {
        if (sWriter != null) { try { sWriter.close(); } catch (Throwable ignored) {} sWriter = null; }
        if (sReader != null) { try { sReader.close(); } catch (Throwable ignored) {} sReader = null; }
        sPoolW = 0;
        sPoolH = 0;
    }

    static boolean copyAndFixChromaLocked(Image src, Image dst, int w, int h, boolean dstIsNv21) {
        Image.Plane[] sp = src.getPlanes();
        Image.Plane[] dp = dst.getPlanes();
        if (sp == null || dp == null || sp.length < 3 || dp.length < 3) return false;
        if (sp[1].getPixelStride() != 2 || sp[2].getPixelStride() != 2
                || dp[1].getPixelStride() != 2 || dp[2].getPixelStride() != 2) {
            return false;
        }

        ByteBuffer sY = sp[0].getBuffer();
        ByteBuffer dY = dp[0].getBuffer();
        int sSY = sp[0].getRowStride();
        int dSY = dp[0].getRowStride();

        if (sYRow == null || sYRow.length < w) {
            sYRow = new byte[w];
            sURow = new byte[w];
            sVRow = new byte[w];
            sDstChroma = new byte[w];
        }

        if (sSY == dSY && sY.limit() == dY.limit()) {
            sY.position(0);
            dY.position(0);
            dY.put(sY);
        } else {
            for (int r = 0; r < h; r++) {
                sY.position(r * sSY);
                sY.get(sYRow, 0, w);
                dY.position(r * dSY);
                dY.put(sYRow, 0, w);
            }
        }

        ByteBuffer sU = sp[1].getBuffer();
        ByteBuffer sV = sp[2].getBuffer();
        int sSU = sp[1].getRowStride();
        int sSV = sp[2].getRowStride();

        ByteBuffer dLead = dstIsNv21 ? dp[2].getBuffer() : dp[1].getBuffer();
        ByteBuffer dTail = dstIsNv21 ? dp[1].getBuffer() : dp[2].getBuffer();
        int dSLead = dstIsNv21 ? dp[2].getRowStride() : dp[1].getRowStride();
        int dSTail = dstIsNv21 ? dp[1].getRowStride() : dp[2].getRowStride();

        int ch = h >> 1;
        int sULim = sU.limit();
        int sVLim = sV.limit();
        int dLeadLim = dLead.limit();

        for (int r = 0; r < ch; r++) {
            int uOff = r * sSU;
            int vOff = r * sSV;
            int uLen = Math.min(w, sULim - uOff);
            int vLen = Math.min(w, sVLim - vOff);
            if (uLen < w - 1 || vLen < w - 1) return false;

            sU.position(uOff);
            sU.get(sURow, 0, uLen);
            sV.position(vOff);
            sV.get(sVRow, 0, vLen);

            if (dstIsNv21) {
                // Swap adjacent chroma byte pairs: src_base[2k]=sVRow[2k], src_base[2k+1]=sURow[2k]
                for (int x = 0; x < w; x += 2) {
                    sDstChroma[x]     = sURow[x];
                    sDstChroma[x + 1] = sVRow[x];
                }
            } else {
                // dst is NV12; copy raw NV12 bytes from src_base without swapping
                for (int x = 0; x < w; x += 2) {
                    sDstChroma[x]     = sVRow[x];
                    sDstChroma[x + 1] = sURow[x];
                }
            }

            int dOff = r * dSLead;
            int dRem = dLeadLim - dOff;
            if (dRem >= w) {
                dLead.position(dOff);
                dLead.put(sDstChroma, 0, w);
            } else {
                dLead.position(dOff);
                dLead.put(sDstChroma, 0, dRem);
                dTail.put(r * dSTail + w - 2, sDstChroma[w - 1]);
            }
        }
        return true;
    }
}
