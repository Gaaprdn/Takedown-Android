package Recomp.PrdnID.FifaStreet2;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.util.DisplayMetrics;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

// REPORT A BUG (devbug40, the player's request: reports are put together automatically): the logs, the settings file,
// the device and the app's own logcat go into one zip, which the player sends through Android's share sheet (email,
// WhatsApp, Telegram...). Nothing is sent by the app itself and no server or token is in the APK. The zip is served by
// ReportProvider (no androidx here, so no FileProvider).
final class BugReport {
    private static final long MAX_FILE = 1024 * 1024;   // a log's last megabyte
    private static final long MAX_TOTAL = 12L * 1024 * 1024;

    private BugReport() {}

    static File zipFile(Context app) {
        File d = new File(app.getCacheDir(), "reports");
        d.mkdirs();
        return new File(d, "Street2-bug-report.zip");
    }

    // builds the zip off the main thread, then opens the share sheet from the activity; reason is shown in the message body
    static void send(Activity activity, String reason) {
        Toast.makeText(activity, R.string.report_preparing, Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            File zip = null;
            try {
                zip = build(activity.getApplicationContext(), reason);
            } catch (Throwable t) {
                CrashLog.note("bug report failed: " + t);
            }
            final File made = zip;
            activity.runOnUiThread(() -> {
                if (made == null || activity.isFinishing()) {
                    Toast.makeText(activity, R.string.report_failed, Toast.LENGTH_LONG).show();
                    return;
                }
                share(activity, made, reason);
            });
        }, "bug-report").start();
    }

    private static void share(Activity activity, File zip, String reason) {
        Uri uri = ReportProvider.uriFor(activity, zip);
        String version = UpdateChecker.installedVersion(activity);
        Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("application/zip");
        send.putExtra(Intent.EXTRA_STREAM, uri);
        send.putExtra(Intent.EXTRA_SUBJECT, "FIFA Street 2 bug report " + version);
        send.putExtra(Intent.EXTRA_TEXT, "FIFA Street 2 " + version + " on " + Build.MANUFACTURER + " " + Build.MODEL
                + "\nWhat happened (please describe): \n\n(" + reason + ")");
        String to = activity.getString(R.string.report_email).trim();
        if (!to.isEmpty()) send.putExtra(Intent.EXTRA_EMAIL, new String[] {to});
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            activity.startActivity(Intent.createChooser(send, activity.getString(R.string.report_send_with))
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, R.string.report_failed, Toast.LENGTH_LONG).show();
        }
    }

    private static File build(Context app, String reason) throws Exception {
        File zip = zipFile(app);
        long[] total = {0};
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(zip))) {
            addText(out, "info.txt", info(app, reason), total);
            File[] dirs = {
                    new File(Environment.getExternalStorageDirectory(), Street2Activity.SHARED + "/logs"),
                    logsOwn(app),
            };
            for (File dir : dirs) {
                File[] files = dir.listFiles();
                if (files == null) continue;
                java.util.Arrays.sort(files, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
                for (File f : files) {
                    if (!f.isFile() || total[0] > MAX_TOTAL) continue;
                    addTail(out, "logs/" + (dir == dirs[0] ? "" : "own_") + f.getName(), f, total);
                }
            }
            File settings = new File(Environment.getExternalStorageDirectory(), Street2Activity.SHARED + "/street2.toml");
            if (settings.isFile()) addTail(out, "street2.toml", settings, total);
            addText(out, "logcat.txt", logcat(), total);
        }
        return zip;
    }

    private static File logsOwn(Context app) {
        File own = app.getExternalFilesDir(null);
        return new File(own != null ? own : app.getFilesDir(), "logs");
    }

    private static void addText(ZipOutputStream out, String name, String text, long[] total) throws Exception {
        byte[] b = text.getBytes(StandardCharsets.UTF_8);
        out.putNextEntry(new ZipEntry(name));
        out.write(b);
        out.closeEntry();
        total[0] += b.length;
    }

    // the file's last MAX_FILE bytes: the end of a log is where the trouble is
    private static void addTail(ZipOutputStream out, String name, File f, long[] total) {
        try (RandomAccessFile in = new RandomAccessFile(f, "r")) {
            long len = in.length(), from = Math.max(0, len - MAX_FILE);
            in.seek(from);
            byte[] buf = new byte[(int) (len - from)];
            in.readFully(buf);
            out.putNextEntry(new ZipEntry(name));
            if (from > 0) out.write(("[... " + from + " earlier bytes left out ...]\n").getBytes(StandardCharsets.UTF_8));
            out.write(buf);
            out.closeEntry();
            total[0] += buf.length;
        } catch (Throwable ignored) {
        }
    }

    private static String info(Context app, String reason) {
        StringBuilder sb = new StringBuilder();
        sb.append("report: ").append(new SimpleDateFormat("yyyy-MM-dd HH:mm:ss Z", Locale.US).format(new Date())).append('\n');
        sb.append("reason: ").append(reason).append('\n');
        sb.append("app: ").append(app.getPackageName()).append(' ').append(UpdateChecker.installedVersion(app)).append('\n');
        sb.append("device: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append(" (").append(Build.DEVICE).append(")\n");
        sb.append("soc: ").append(Build.VERSION.SDK_INT >= 31 ? Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL : Build.HARDWARE).append('\n');
        sb.append("android: ").append(Build.VERSION.RELEASE).append(" sdk ").append(Build.VERSION.SDK_INT).append('\n');
        sb.append("abi: ").append(Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "?").append('\n');
        sb.append("locale: ").append(Locale.getDefault()).append('\n');
        try {
            DisplayMetrics m = app.getResources().getDisplayMetrics();
            sb.append("screen: ").append(m.widthPixels).append('x').append(m.heightPixels).append(" dpi ").append(m.densityDpi).append('\n');
            ActivityManager am = (ActivityManager) app.getSystemService(Context.ACTIVITY_SERVICE);
            ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            am.getMemoryInfo(mi);
            sb.append("memory: ").append(mi.availMem >> 20).append(" MB free of ").append(mi.totalMem >> 20).append(" MB, low=").append(mi.lowMemory).append('\n');
        } catch (Throwable ignored) {
        }
        return sb.toString();
    }

    // the app's own log lines (an app can read only its own); best effort, never waits more than a few seconds
    private static String logcat() {
        StringBuilder sb = new StringBuilder();
        Process p = null;
        try {
            p = new ProcessBuilder("logcat", "-d", "-t", "4000").redirectErrorStream(true).start();
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
                String line;
                long end = System.currentTimeMillis() + 4000;
                while ((line = r.readLine()) != null && sb.length() < 512 * 1024 && System.currentTimeMillis() < end)
                    sb.append(line).append('\n');
            }
        } catch (Throwable t) {
            sb.append("logcat unavailable: ").append(t).append('\n');
        } finally {
            if (p != null) p.destroy();
        }
        return sb.toString();
    }
}
