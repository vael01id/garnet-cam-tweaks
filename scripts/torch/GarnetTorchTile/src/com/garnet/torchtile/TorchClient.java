package com.garnet.torchtile;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

final class TorchClient {
    static final int PORT = 27419;
    static final int MIN_MA = 10;
    static final int MAX_MA = 250;
    static final int DEFAULT_MA = 90;
    private static final double RATIO = (double) MAX_MA / (double) MIN_MA;
    private static final double LOG_RATIO = Math.log(RATIO);

    private static final String PREFS = "garnet_torch";
    private static final String KEY_QS_MA = "qs_ma";
    private static final int CONNECT_TIMEOUT_MS = 300;
    private static final int READ_TIMEOUT_MS = 450;

    static final ExecutorService EXEC = Executors.newSingleThreadExecutor();

    static final class Status {
        final boolean reachable;
        final boolean thermalLockout;
        final String mode;
        final boolean hwOn;
        final int effMa;
        final int targetMa;
        final int tempMc;
        final int thermLvl;
        final String error;

        Status(boolean reachable, boolean thermalLockout, String mode,
               boolean hwOn, int effMa, int targetMa, int tempMc, int thermLvl, String error) {
            this.reachable = reachable;
            this.thermalLockout = thermalLockout;
            this.mode = mode;
            this.hwOn = hwOn;
            this.effMa = effMa;
            this.targetMa = targetMa;
            this.tempMc = tempMc;
            this.thermLvl = thermLvl;
            this.error = error;
        }

        boolean isQsOn() {
            return reachable && hwOn && "QS".equals(mode);
        }

        static Status unreachable(String err) {
            return new Status(false, false, "IDLE", false, 0, 0, -1, 0, err);
        }
    }

    static int clampMa(int ma) {
        if (ma < MIN_MA) return MIN_MA;
        if (ma > MAX_MA) return MAX_MA;
        return ma;
    }

    static int maToPercent(int ma) {
        int pct = Math.round(maToFraction(ma) * 99f) + 1;
        if (pct < 1) return 1;
        if (pct > 100) return 100;
        return pct;
    }

    /** Perceptual logarithmic curve: ma = MIN_MA * (MAX_MA / MIN_MA)^frac (10..250 mA). */
    static int fractionToMa(float frac) {
        if (frac <= 0f) return MIN_MA;
        if (frac >= 1f) return MAX_MA;
        return clampMa((int) Math.round(MIN_MA * Math.pow(RATIO, frac)));
    }

    static float maToFraction(int ma) {
        int c = clampMa(ma);
        double f = Math.log((double) c / (double) MIN_MA) / LOG_RATIO;
        if (f < 0.0) return 0f;
        if (f > 1.0) return 1f;
        return (float) f;
    }

    static int loadSavedMa(Context ctx) {
        SharedPreferences sp = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        return clampMa(sp.getInt(KEY_QS_MA, DEFAULT_MA));
    }

    static void saveMa(Context ctx, int ma) {
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit()
                .putInt(KEY_QS_MA, clampMa(ma))
                .apply();
    }

    static Status status() {
        return send("GTORCH1 STATUS\n");
    }

    static Status setQsMa(int ma) {
        return send("GTORCH1 QS_SET " + clampMa(ma) + "\n");
    }

    static Status offQs() {
        return send("GTORCH1 QS_OFF\n");
    }

    private static Status send(String line) {
        Socket sock = null;
        try {
            sock = new Socket();
            InetAddress lo = InetAddress.getByAddress(new byte[]{127, 0, 0, 1});
            sock.connect(new InetSocketAddress(lo, PORT), CONNECT_TIMEOUT_MS);
            sock.setSoTimeout(READ_TIMEOUT_MS);
            OutputStream os = sock.getOutputStream();
            os.write(line.getBytes(StandardCharsets.US_ASCII));
            os.flush();
            BufferedReader br = new BufferedReader(
                    new InputStreamReader(sock.getInputStream(), StandardCharsets.US_ASCII));
            String resp = br.readLine();
            return parse(resp);
        } catch (Throwable t) {
            return Status.unreachable(t.getClass().getSimpleName());
        } finally {
            if (sock != null) {
                try {
                    sock.close();
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private static Status parse(String resp) {
        if (resp == null || resp.isEmpty()) {
            return Status.unreachable("EMPTY");
        }
        String[] p = resp.trim().split("\\s+");
        if (p.length >= 2 && "ERR".equals(p[0])) {
            if ("THERMAL".equals(p[1])) {
                int temp = (p.length >= 3) ? parseInt(p[2], -1) : -1;
                return new Status(true, true, "IDLE", false, 0, 0, temp, 3, "THERMAL");
            }
            return new Status(true, false, "IDLE", false, 0, 0, -1, 0, p[1]);
        }
        if (p.length >= 7 && "OK".equals(p[0])) {
            String mode = p[1];
            boolean hwOn = parseInt(p[2], 0) != 0;
            int eff = parseInt(p[3], 0);
            int target = parseInt(p[4], 0);
            int temp = parseInt(p[5], -1);
            int tlvl = parseInt(p[6], 0);
            return new Status(true, tlvl >= 3, mode, hwOn, eff, target, temp, tlvl, null);
        }
        return Status.unreachable("BAD_RESP");
    }

    private static int parseInt(String s, int def) {
        try {
            return Integer.parseInt(s);
        } catch (Throwable ignored) {
            return def;
        }
    }
}
