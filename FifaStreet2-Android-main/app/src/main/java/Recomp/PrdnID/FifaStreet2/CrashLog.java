package Recomp.PrdnID.FifaStreet2;

import android.annotation.TargetApi;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Environment;
import android.os.Process;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * 0.2.0.devbug (permintaan pengguna 2026-12-12): crash.log, SELALU aktif, untuk melacak force close.
 * File: PrdnID/Street2/logs/crash.log (cadangan: folder app-specific external storage). Sisi native ada di
 * native/crashlog.cpp (sinyal fatal). Di sini: exception Java yang tidak tertangkap, alasan proses sebelumnya dimatikan
 * Android (ApplicationExitInfo, Android 11+; di Android 10 penanda sesi), dan siklus hidup (resume, pause, stop,
 * destroy, memori rendah).
 */
final class CrashLog {
    private static final long MAX_BYTES = 512 * 1024;
    private static Context app;
    private static volatile boolean previousCrashed;  // devbug40: the session before this one ended in a crash/ANR/kill

    /** true once, when the previous session did not end in an orderly way (the activity then offers a bug report) */
    static boolean takePreviousCrashed() {
        boolean v = previousCrashed;
        previousCrashed = false;
        return v;
    }

    private CrashLog() {}

    static void install(Context context) {
        try {
            app = context.getApplicationContext() != null ? context.getApplicationContext() : context;
            File f = target();
            if (f.length() > MAX_BYTES) {
                File old = new File(f.getParentFile(), "crash_old.log");
                old.delete();
                f.renameTo(old);
            }
            Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
            Thread.setDefaultUncaughtExceptionHandler((thread, e) -> {
                try {
                    String text = "=== JAVA CRASH " + stamp() + " ===\nversion=" + version() + " thread=" + thread.getName()
                            + " pid=" + Process.myPid() + "\n" + Log.getStackTraceString(e) + memory() + "\n=== END ===\n";
                    report(System.currentTimeMillis(), Process.myPid(), text);
                    write("\n" + text);
                } catch (Throwable ignored) {
                }
                if (previous != null) previous.uncaughtException(thread, e);
            });
            write("\n--- session start " + stamp() + " pid=" + Process.myPid() + " v" + version() + " model=" + Build.MODEL
                    + " android=" + Build.VERSION.RELEASE + " sdk=" + Build.VERSION.SDK_INT + " abi="
                    + (Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "?") + memory() + "\n");
            if (Build.VERSION.SDK_INT >= 30) logExitReasons();
            else markSession();
        } catch (Throwable ignored) {
        }
    }

    /** one line, with a time stamp: a lifecycle event or anything else worth knowing before a force close */
    static void note(String text) {
        try {
            write(stamp() + " " + text + "\n");
        } catch (Throwable ignored) {
        }
    }

    static void noteWithMemory(String text) {
        note(text + memory());
    }

    /** the session ended in an orderly way (Android 10 has no ApplicationExitInfo: the marker says so) */
    static void cleanExit() {
        try {
            if (Build.VERSION.SDK_INT < 30) new File(target().getParentFile(), "crash.run").delete();
        } catch (Throwable ignored) {
        }
    }

    private static String version() {
        try {
            return app.getPackageManager().getPackageInfo(app.getPackageName(), 0).versionName;
        } catch (Throwable t) {
            return "?";
        }
    }

    private static String stamp() {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date());
    }

    private static String memory() {
        try {
            ActivityManager am = (ActivityManager) app.getSystemService(Context.ACTIVITY_SERVICE);
            ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            am.getMemoryInfo(mi);
            Runtime rt = Runtime.getRuntime();
            return " | mem avail=" + (mi.availMem >> 20) + "MB low=" + mi.lowMemory + " threshold=" + (mi.threshold >> 20)
                    + "MB total=" + (mi.totalMem >> 20) + "MB javaheap=" + ((rt.totalMemory() - rt.freeMemory()) >> 20) + "/"
                    + (rt.maxMemory() >> 20) + "MB";
        } catch (Throwable t) {
            return "";
        }
    }

    /** the shared folder when it can be written (all files access), else the app's own external folder */
    private static File target() {
        try {
            File d = new File(Environment.getExternalStorageDirectory(), Street2Activity.SHARED + "/logs");
            if ((d.isDirectory() || d.mkdirs()) && d.canWrite()) return new File(d, "crash.log");
        } catch (Throwable ignored) {
        }
        File own = app.getExternalFilesDir(null);
        File d = new File(own != null ? own : app.getFilesDir(), "logs");
        d.mkdirs();
        return new File(d, "crash.log");
    }

    /** one file for each crash, beside crash.log: crash_YYYY-MM-DD_HH-MM-SS_pid.log */
    private static void report(long when, int pid, String text) {
        String name = "crash_" + new SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(new Date(when)) + "_" + pid + ".log";
        try (FileOutputStream out = new FileOutputStream(new File(target().getParentFile(), name), true)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Throwable ignored) {
        }
    }

    private static boolean reported(int pid) {
        String[] names = target().getParentFile().list();
        if (names != null)
            for (String n : names)
                if (n.startsWith("crash_20") && n.endsWith("_" + pid + ".log")) return true;
        return false;
    }

    /** deaths no handler of ours sees (ANR, killed on screen) still get their own report, at the next start */
    @TargetApi(Build.VERSION_CODES.R)
    private static boolean isCrash(ApplicationExitInfo i) {
        int r = i.getReason();
        if (r == ApplicationExitInfo.REASON_ANR || r == ApplicationExitInfo.REASON_CRASH
                || r == ApplicationExitInfo.REASON_CRASH_NATIVE || r == ApplicationExitInfo.REASON_INITIALIZATION_FAILURE)
            return true;
        return (r == ApplicationExitInfo.REASON_LOW_MEMORY || r == ApplicationExitInfo.REASON_SIGNALED)
                && i.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE;
    }

    private static synchronized void write(String text) {
        try (FileOutputStream out = new FileOutputStream(target(), true)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Throwable ignored) {
        }
    }

    private static void markSession() {
        try {
            File marker = new File(target().getParentFile(), "crash.run");
            if (marker.exists()) previousCrashed = true;
            if (marker.exists())
                write("previous session: no orderly exit recorded (killed by the system, a crash, or swiped away); Android 10 has no exit reasons\n");
            if (!marker.exists()) marker.createNewFile();
        } catch (Throwable ignored) {
        }
    }

    private static String reasonName(int r) {
        switch (r) {
            case ApplicationExitInfo.REASON_ANR: return "ANR (app did not respond)";
            case ApplicationExitInfo.REASON_CRASH: return "CRASH (Java exception)";
            case ApplicationExitInfo.REASON_CRASH_NATIVE: return "CRASH_NATIVE (native crash, tombstone made)";
            case ApplicationExitInfo.REASON_DEPENDENCY_DIED: return "DEPENDENCY_DIED";
            case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE: return "EXCESSIVE_RESOURCE_USAGE";
            case ApplicationExitInfo.REASON_EXIT_SELF: return "EXIT_SELF (app exited itself)";
            case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE: return "INITIALIZATION_FAILURE";
            case ApplicationExitInfo.REASON_LOW_MEMORY: return "LOW_MEMORY (killed by the system for memory)";
            case ApplicationExitInfo.REASON_OTHER: return "OTHER";
            case ApplicationExitInfo.REASON_PERMISSION_CHANGE: return "PERMISSION_CHANGE";
            case ApplicationExitInfo.REASON_SIGNALED: return "SIGNALED (killed by a signal)";
            case ApplicationExitInfo.REASON_USER_REQUESTED: return "USER_REQUESTED (force stop or swipe)";
            case ApplicationExitInfo.REASON_UNKNOWN: return "UNKNOWN";
            default: return "reason " + r;
        }
    }

    /** how the earlier processes of this app ended, newest first, each one once */
    @TargetApi(Build.VERSION_CODES.R)
    private static void logExitReasons() {
        try {
            ActivityManager am = (ActivityManager) app.getSystemService(Context.ACTIVITY_SERVICE);
            SharedPreferences sp = app.getSharedPreferences("crashlog", Context.MODE_PRIVATE);
            long last = sp.getLong("exit_ts", 0), newest = last;
            List<ApplicationExitInfo> list = am.getHistoricalProcessExitReasons(null, 0, 10);
            StringBuilder sb = new StringBuilder();
            for (ApplicationExitInfo i : list) {
                if (i.getTimestamp() <= last) continue;
                newest = Math.max(newest, i.getTimestamp());
                int start = sb.length();
                sb.append("previous process ended: ").append(new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date(i.getTimestamp())))
                        .append(" pid=").append(i.getPid()).append(" reason=").append(reasonName(i.getReason()))
                        .append(" status=").append(i.getStatus()).append(" importance=").append(i.getImportance())
                        .append(" pss=").append(i.getPss()).append("KB rss=").append(i.getRss()).append("KB desc=")
                        .append(i.getDescription()).append('\n');
                if (i.getReason() == ApplicationExitInfo.REASON_ANR) {
                    try (InputStream in = i.getTraceInputStream()) {
                        if (in != null) {
                            byte[] buf = new byte[6000];
                            int n = in.read(buf);
                            if (n > 0) sb.append("  ANR trace (first ").append(n).append(" bytes):\n").append(new String(buf, 0, n, StandardCharsets.UTF_8)).append('\n');
                        }
                    } catch (Throwable ignored) {
                    }
                }
                if (isCrash(i)) previousCrashed = true;
                if (isCrash(i) && !reported(i.getPid())) report(i.getTimestamp(), i.getPid(), sb.substring(start));
            }
            if (sb.length() > 0) write(sb.toString());
            sp.edit().putLong("exit_ts", newest).apply();
        } catch (Throwable t) {
            write("exit reasons unavailable: " + t + "\n");
        }
    }
}
