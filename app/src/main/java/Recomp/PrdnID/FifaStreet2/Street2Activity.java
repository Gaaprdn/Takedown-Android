package Recomp.PrdnID.FifaStreet2;

import android.Manifest;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.MediaStore;
import android.provider.Settings;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.content.ContentValues;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.widget.Toast;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

// SDL's activity running libmain.so. The game goes in the PrdnID/Street2 folder on the phone's storage
// (/storage/emulated/0/PrdnID/Street2) or at the top of an SD card. Reading it needs all files access, a special access Android grants on a settings page
// of its own, never among the app's ordinary permissions. This asks for it and says where the game goes, each time
// the app comes back without them; the game itself waits and starts as soon as it finds the files.
// At launch it also asks GitHub for a newer release (UpdateChecker) and tells of it once nothing else is asked.
public class Street2Activity extends SDLActivity {
    static final String SHARED = "PrdnID/Street2";  // under the storage root; also on each SD card

    private DialogHandle dialog;  // the one up, at most one at a time
    private boolean resumed;
    private UpdateChecker.Release update;  // a newer release not shown yet
    private boolean offerCrashReport;      // devbug40: ask once, when the app is in front, whether to send a bug report
    private final GameImporter importer = new GameImporter(this);
    private boolean importing;  // the file picker or the copy is up: nothing else is asked meanwhile
    private boolean checking;   // a check asked from the menu is under way
    private static boolean started;  // 0.2.8: LANJUT was pressed this run: the game is loading, the start screen never comes back
    private static native void nativeStartGame();
    private static native void nativeMessageAnswered(boolean first);

    // 0.2.8: a message from the game's thread (it failed to start, another release of the game), in the app's one look; the
    // game's thread waits for the answer. first button = true. A second label empty: one button
    public void showNativeMessage(String title, String text, String first, String second) {
        runOnUiThread(() -> {
            StreetScreen m = new StreetScreen(this).title(title).text(text).links(false).stays(false);
            m.primary(first, 0, () -> nativeMessageAnswered(true));
            if (second != null && !second.isEmpty()) m.secondary(second, () -> nativeMessageAnswered(false));
            dialog = m.show();
        });
    }
    private String bannerShown;  // what the open start screen's banner shows: "update:<tag>" or "notice:<id>"; null = none
    private NoticeChecker.Notice notice;  // 0.2.8: announcement from notice.json, shown in the start screen's banner when there is no update

    // SDL may request an orientation from its window hint. Keep this game in sensor-driven landscape,
    // allowing either horizontal side while rejecting portrait requests.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        if (w > 1 && h > 1) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        CrashLog.install(this);  // first: crash.log (0.2.0.devbug) must catch even what SDL's own start-up throws
        super.onCreate(savedInstanceState);
        for (View v : new View[] {mSurface, mLayout})
            if (v != null) v.setOnCapturedPointerListener(Street2Activity::onCapturedPointer);
        File own = getExternalFilesDir(null);
        if (own != null) new File(own, "assets").mkdirs();
        // devbug40: the last session crashed: offer to send a bug report (the logs are put together automatically)
        if (CrashLog.takePreviousCrashed()) offerCrashReport = true;
        // devbug42: the game was stuck (no frame for 10 s) and the app was closed before it recovered: offer a report too
        if (getSharedPreferences("crashlog", MODE_PRIVATE).getBoolean("stuck_pending", false)) {
            getSharedPreferences("crashlog", MODE_PRIVATE).edit().putBoolean("stuck_pending", false).apply();
            offerCrashReport = true;
        }
        // every launch: a newer release is shown once nothing else is asked
        UpdateChecker.check(this, false, (r, failed) -> {
            if (r == null) return;
            update = r;
            if (!started) showStart();  // the start screen carries the update banner
            else tellOfUpdate();
        });
        // 0.2.8: announcement from notice.json in the repo (text, button and link can change without a new build)
        NoticeChecker.check(this, n -> {
            notice = n;
            if (!started) showStart();
        });
    }

    // A controller some phones' game services pass on as a virtual device (MIUI's took a DualShock 4 on a Redmi Note
    // 8 Pro): SDL sees no controller in it and drops its input. Its buttons and sticks go to the game as port 0's
    // here (native/input.cpp); a controller SDL has goes its own way as before.
    private static native void nativeLooseKey(int keyCode, boolean down);
    private static native void nativeLooseAxes(float lx, float ly, float rx, float ry, float lt, float rt, float hx,
                                               float hy);
    private static native void nativeLooseRelease();

    private static boolean loose(InputEvent e, int sources) {
        return !mBrokenLibraries && (e.getSource() & sources) != 0
                && !SDLControllerManager.isDeviceSDLJoystick(e.getDeviceId());
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        boolean pad = KeyEvent.isGamepadButton(e.getKeyCode()) || (e.getKeyCode() >= KeyEvent.KEYCODE_DPAD_UP
                && e.getKeyCode() <= KeyEvent.KEYCODE_DPAD_RIGHT);
        if (pad && loose(e, InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_JOYSTICK)) {
            if (e.getRepeatCount() == 0) nativeLooseKey(e.getKeyCode(), e.getAction() == KeyEvent.ACTION_DOWN);
            return true;
        }
        return super.dispatchKeyEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (loose(e, InputDevice.SOURCE_JOYSTICK) && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
            // the right stick on Z and RZ, the triggers on LTRIGGER and RTRIGGER or BRAKE and GAS, as Android has them
            nativeLooseAxes(e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y),
                    e.getAxisValue(MotionEvent.AXIS_Z), e.getAxisValue(MotionEvent.AXIS_RZ),
                    Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)),
                    Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)),
                    e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y));
            return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }

    // The mouse while the game holds it (SDL's relative mode, Android's pointer capture). SDL's own handler passes on
    // only moves with no button held and the wheel: clicks and the moves while firing were lost. Each sample of a
    // batch is a move of its own, as SDL's C side takes them.
    private static boolean onCapturedPointer(View view, MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_MOVE:
            case MotionEvent.ACTION_HOVER_MOVE:
                for (int h = 0; h < e.getHistorySize(); h++)
                    onNativeMouse(0, MotionEvent.ACTION_MOVE, e.getHistoricalX(h), e.getHistoricalY(h), true);
                onNativeMouse(0, MotionEvent.ACTION_MOVE, e.getX(), e.getY(), true);
                return true;
            case MotionEvent.ACTION_BUTTON_PRESS:
                onNativeMouse(e.getButtonState(), MotionEvent.ACTION_DOWN, 0, 0, true);
                return true;
            case MotionEvent.ACTION_BUTTON_RELEASE:
                onNativeMouse(e.getButtonState(), MotionEvent.ACTION_UP, 0, 0, true);
                return true;
            case MotionEvent.ACTION_SCROLL:
                onNativeMouse(0, MotionEvent.ACTION_SCROLL, e.getAxisValue(MotionEvent.AXIS_HSCROLL),
                        e.getAxisValue(MotionEvent.AXIS_VSCROLL), false);
                return true;
            default:
                // the down and up a press brings with it: the button events above carry it
                return true;
        }
    }

    // CHECK FOR UPDATES in the options menu, from the game's thread: the answer always shows, up to date or offline
    public void checkForUpdates() {
        runOnUiThread(() -> {
            if (checking) return;
            if (getString(R.string.github_repo).trim().isEmpty()) {  // devbug40: a test build asks GitHub nothing (ATURAN_AI D5)
                if (!isFinishing() && (dialog == null || !dialog.isShowing()))
                    dialog = new StreetScreen(this).title(getString(R.string.no_update)).text(getString(R.string.update_off)).links(false)
                            .primary(getString(android.R.string.ok), 0, null).show();
                return;
            }
            checking = true;
            Toast.makeText(this, R.string.checking_updates, Toast.LENGTH_SHORT).show();
            UpdateChecker.check(this, true, (r, failed) -> {
                checking = false;
                if (r != null) {
                    update = r;
                    tellOfUpdate();
                    return;
                }
                if (isFinishing() || (dialog != null && dialog.isShowing())) return;
                String msg = failed ? getString(R.string.update_unreachable)
                                    : getString(R.string.latest_version, UpdateChecker.installedVersion(this));
                dialog = new StreetScreen(this)
                        .title(getString(failed ? R.string.update_check_failed : R.string.no_update))
                        .text(msg).links(false)
                        .primary(getString(android.R.string.ok), 0, null)
                        .show();
            });
        });
    }

    // devbug42: the hang watchdog (native/main.cpp): no frame for 10 s. Offer a bug report now; the flag makes the next start
    // offer one too when the app is closed before the game recovers
    private boolean stuckShown;
    private StreetScreen stuckDialog;

    public void gameStuck() {
        getSharedPreferences("crashlog", MODE_PRIVATE).edit().putBoolean("stuck_pending", true).apply();
        CrashLog.note("game stuck: no frame for 10 s");
        runOnUiThread(() -> {
            if (stuckShown || isFinishing() || (dialog != null && dialog.isShowing())) return;
            stuckShown = true;
            stuckDialog = new StreetScreen(this)
                    .title(getString(R.string.report_stuck_title))
                    .text(getString(R.string.report_stuck_message)).links(false)
                    .primary(getString(R.string.report_send), 0, () -> BugReport.send(this, "game stuck (no frame for 10 s)"))
                    .secondary(getString(R.string.report_keep_waiting), null)
                    .show();
            dialog = stuckDialog;
        });
    }

    public void gameUnstuck() {
        getSharedPreferences("crashlog", MODE_PRIVATE).edit().putBoolean("stuck_pending", false).apply();
        runOnUiThread(() -> {
            stuckShown = false;
            if (stuckDialog != null && stuckDialog.isShowing()) stuckDialog.dismiss();
            stuckDialog = null;
        });
    }

    // 0.2.2: the game's rumble (controls screen, VIBRATION: ON) on the phone's own motor, from the game's thread.
    // ms <= 0 stops it; amplitude 1..255
    public void vibrate(int ms, int amplitude) {
        try {
            Vibrator v = (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
            if (v == null || !v.hasVibrator()) return;
            if (ms <= 0) {
                v.cancel();
                return;
            }
            int amp = Math.max(1, Math.min(255, amplitude));
            if (!v.hasAmplitudeControl()) amp = VibrationEffect.DEFAULT_AMPLITUDE;
            v.vibrate(VibrationEffect.createOneShot(ms, amp));
        } catch (RuntimeException ignored) {
        }
    }

    // REPORT A BUG in the options menu, from the game's thread: logs, settings and device info go into a zip, shared by the player
    public void reportBug() {
        runOnUiThread(() -> BugReport.send(this, "sent from the settings menu"));
    }

    // SHOW CREDITS from the options menu, from the game's thread
    public void showCredits() {
        runOnUiThread(() -> {
            if (isFinishing() || (dialog != null && dialog.isShowing())) return;
            dialog = new StreetScreen(this)
                    .title(getString(R.string.credits))
                    .text(getString(R.string.port_credit) + "\n" + getString(R.string.credits_contributors))
                    .primary(getString(R.string.close), 0, null)
                    .show();
        });
    }

    // the performance overlay's fallback temperature, in tenths of a degree, -1 unknown: an app may not read the
    // thermal zones, the battery's sticky broadcast it always may
    public int batteryTemperature() {
        Intent i = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        return i != null ? i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1) : -1;
    }

    // PERFORMANCE LOG: the system's own word on throttling, which an app may read when the thermal zones are denied:
    // PowerManager's thermal status (0 none, 1 light, 2 moderate, 3 severe, 4 critical, 5 emergency, 6 shutdown), -1 unknown
    public int thermalStatus() {
        try {
            android.os.PowerManager pm = (android.os.PowerManager) getSystemService(Context.POWER_SERVICE);
            return pm != null ? pm.getCurrentThermalStatus() : -1;
        } catch (Throwable t) {
            return -1;
        }
    }

    // and from Android 11 its thermal headroom in percent (100 is where the system starts to throttle), -1 unknown;
    // the native side asks once a second, as the API asks
    public int thermalHeadroomPercent() {
        if (Build.VERSION.SDK_INT < 30) return -1;
        try {
            android.os.PowerManager pm = (android.os.PowerManager) getSystemService(Context.POWER_SERVICE);
            float h = pm != null ? pm.getThermalHeadroom(0) : Float.NaN;
            return Float.isNaN(h) ? -1 : Math.round(h * 100f);
        } catch (Throwable t) {
            return -1;
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        CrashLog.note("resume");
        askForGame();
        tellOfUpdate();
    }

    @Override
    protected void onPause() {
        resumed = false;
        CrashLog.note("pause");
        super.onPause();
    }

    // crash.log: the life of the activity and the system's memory warnings, to tell a crash from being killed in the background
    @Override
    protected void onStop() {
        CrashLog.note("stop");
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        CrashLog.noteWithMemory("destroy finishing=" + isFinishing());
        if (isFinishing()) CrashLog.cleanExit();
        super.onDestroy();
    }

    @Override
    public void onTrimMemory(int level) {
        CrashLog.noteWithMemory("trimMemory level=" + level);
        super.onTrimMemory(level);
    }

    @Override
    public void onLowMemory() {
        CrashLog.noteWithMemory("lowMemory");
        super.onLowMemory();
    }

    // SDL's older immersive flags don't always come back after a dialog (MIUI on Android 11 kept the status bar):
    // the bars are hidden again each time the game has the focus, a swipe shows them for a moment
    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
        else if (!mBrokenLibraries) nativeLooseRelease();  // its ups go elsewhere while the game is not in front
    }

    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT < 30) {
            // Android 10: the older immersive flags
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
            return;
        }
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.hide(WindowInsets.Type.systemBars());
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
    }

    // Android 11 on has all files access, a page of its own in the settings; Android 10 the storage permission, with
    // the legacy storage the manifest asks for
    private static final boolean ALL_FILES_ACCESS = Build.VERSION.SDK_INT >= 30;
    private static final int STORAGE_REQUEST = 0x426C;
    private boolean storageAsked;  // the permission was asked for this run

    private boolean hasStorageAccess() {
        if (ALL_FILES_ACCESS) return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void askForGame() {
        if (importing || (dialog != null && dialog.isShowing())) return;
        // the access comes first and can't be turned down, even with the game in the app's own folder: the saves, the
        // logs and the crash logs are in the PrdnID/Street2 folder, and native/main.cpp starts nothing without it
        if (!hasStorageAccess()) {
            askAllFilesAccess();
            return;
        }
        if (started) return;
        showStart();
    }

    // the game is in place: the app's own assets folder, PrdnID/Street2, or the same on an SD card
    private boolean gameInPlace() {
        File own = getExternalFilesDir(null);
        if (own != null && hasGame(new File(own, "assets"))) return true;
        File shared = new File(Environment.getExternalStorageDirectory(), SHARED);
        shared.mkdirs();
        if (hasGame(shared) || hasGame(new File(shared, "assets"))) return true;
        for (File card : cardFolders())
            if (hasGame(card) || hasGame(new File(card, "assets"))) return true;
        return false;
    }

    // 0.2.8: the banner's second line is the release's own change list from GitHub (UpdateChecker.Release.changes, the "What's Changed"
    // bullets of the release notes): at most 5 lines of 110 characters so the banner stays small; without a list the old fixed sentence.
    private String bannerChanges(UpdateChecker.Release r) {
        if (r.changes == null || r.changes.trim().isEmpty()) return getString(R.string.update_banner_sub);
        StringBuilder sb = new StringBuilder();
        String[] lines = r.changes.trim().split("\\n");
        for (int i = 0; i < lines.length && i < 5; i++) {
            String l = lines[i].trim();
            if (l.length() > 110) l = l.substring(0, 109).trim() + "…";
            if (i > 0) sb.append('\n');
            sb.append(l);
        }
        if (lines.length > 5) sb.append("\n• …");
        return sb.toString();
    }

    // 0.2.8 (permintaan pengguna): which banner the start screen should carry: the update first; the notice only while there is
    // no update to install (before 0.2.8 the notice came first and hid the update)
    private String wantedBanner() {
        if (update != null) return "update:" + update.tag;
        if (notice != null) return "notice:" + notice.id;
        return null;
    }

    // 0.2.8: THE START SCREEN (StreetScreen, the user's reference look). With the game: LANJUT starts it (the native side
    // waits for it). Without: the same screen says where to put the game, and the main button is IMPORT GAME. The update
    // banner shows here instead of a dialog.
    private void showStart() {
        if (started || importing || isFinishing() || !resumed) return;
        if (dialog != null && dialog.isShowing()) {
            if (dialog instanceof StreetScreen && wantedBanner() != null && !wantedBanner().equals(bannerShown)) ((StreetScreen) dialog).dismiss();  // rebuilt below with the banner
            else return;
        }
        final boolean has = gameInPlace();
        StreetScreen s = new StreetScreen(this).title(getString(R.string.start_title));
        if (has) {
            // 0.2.8: no folder plate once the game is in place (user's request); without the game the plate below stays
            s.text(getString(R.string.start_text))
             .primary(getString(R.string.btn_continue), R.drawable.ic_play, () -> {
                 started = true;
                 if (!mBrokenLibraries) nativeStartGame();
             });
        } else {
            s.text(getString(R.string.start_text) + "\n\n" + getString(R.string.start_no_game))
             .path("/storage/emulated/0/" + SHARED, getString(R.string.copy_path), getString(R.string.path_copied), null)
             .primary(getString(R.string.import_game), 0, this::startImport);
        }
        // 0.2.8: selama ada update (belum dipasang) hanya banner update yang tampil; pengumuman baru muncul bila tidak ada update
        bannerShown = wantedBanner();
        if (update != null) {
            final UpdateChecker.Release r = update;
            s.banner(getString(R.string.update_banner_title, r.tag), bannerChanges(r), getString(R.string.download), () -> open(r.page));
        } else if (notice != null) {
            final NoticeChecker.Notice nt = notice;
            s.banner(nt.title, nt.text, nt.button, 0, nt.url.isEmpty() ? null : () -> open(nt.url));
        }
        dialog = s.show();
    }

    // the PrdnID/Street2 folder on each SD card or USB stick mounted, as native/game_files.cpp looks in them
    private List<File> cardFolders() {
        return cardFolders(this);
    }

    static List<File> cardFolders(Context context) {
        List<File> out = new ArrayList<>();
        if (!ALL_FILES_ACCESS) {
            // Android 10: each card's root above the app's own folder on it, <root>/Android/data/<package>/files
            File[] own = context.getExternalFilesDirs(null);
            for (int i = 1; i < own.length; i++) {
                File root = own[i];
                for (int up = 0; root != null && up < 4; up++) root = root.getParentFile();
                if (root != null) out.add(new File(root, SHARED));
            }
            return out;
        }
        StorageManager sm = context.getSystemService(StorageManager.class);
        if (sm == null) return out;
        for (StorageVolume v : sm.getStorageVolumes()) {
            File root = v.getDirectory();
            if (v.isPrimary() || root == null || !Environment.MEDIA_MOUNTED.equals(v.getState())) continue;
            out.add(new File(root, SHARED));
        }
        return out;
    }

    // the same folders for native/game_files.cpp, from the game's thread: some phones (a Sony on Android 11) don't let
    // the app list /storage, though each card's folder opens
    public String[] cardFolderPaths() {
        List<File> cards = cardFolders();
        String[] out = new String[cards.size()];
        for (int i = 0; i < out.length; i++) out[i] = cards.get(i).getPath();
        return out;
    }

    // the newer release, once the app is in front with no other dialog up; shown once a run
    private void tellOfUpdate() {
        if (offerCrashReport && !importing && resumed && !isFinishing() && (dialog == null || !dialog.isShowing())) {
            offerCrashReport = false;
            dialog = new StreetScreen(this)
                    .title(getString(R.string.report_crash_title))
                    .text(getString(R.string.report_crash_message)).links(false)
                    .primary(getString(R.string.report_send), 0, () -> BugReport.send(this, "automatic offer after a crash"))
                    .secondary(getString(R.string.later), null)
                    .show();
            return;
        }
        if (!started) return;  // 0.2.8: the start screen shows the update banner instead
        if (update == null || importing || !resumed || isFinishing() || (dialog != null && dialog.isShowing())) return;
        UpdateChecker.Release r = update;
        update = null;
        String installed = "";
        try {
            installed = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            // only for the message
        }
        StringBuilder msg = new StringBuilder(getString(R.string.update_is_available, r.name));
        if (!installed.isEmpty()) msg.append(' ').append(getString(R.string.update_installed, installed));
        msg.append('.');
        if (!r.changes.isEmpty()) msg.append("\n\n").append(getString(R.string.update_whats_new)).append('\n').append(r.changes);
        msg.append("\n\n").append(getString(R.string.update_manual)).append(' ').append(getString(R.string.update_install_over));
        dialog = new StreetScreen(this)
                .title(getString(R.string.update_available))
                .text(msg).links(false)
                .primary(getString(R.string.open_repo), 0, () -> open(r.page))  // 0.2.8: halaman rilis di repo, unduh manual (tidak langsung mengunduh APK)
                .secondary(getString(R.string.later), null)
                .extra(getString(R.string.skip_version), () -> UpdateChecker.skip(this, r.tag))
                .show();
    }

    private void open(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException e) {
            // no browser: nothing to open it with
        }
    }

    // default.xbe or a disc image in the folder
    private static boolean hasGame(File dir) {
        if (new File(dir, "default.xbe").exists()) return true;
        File[] files = dir.listFiles();
        if (files == null) return false;
        for (File f : files)
            if (f.getName().toLowerCase().endsWith(".iso")) return true;
        return false;
    }

    private void askAllFilesAccess() {
        String folder = "/storage/emulated/0/" + SHARED;
        dialog = new StreetScreen(this)
                .title(getString(R.string.storage_access))
                .text(getString(R.string.storage_intro))
                .path(folder, getString(R.string.copy_path), getString(R.string.path_copied),
                        getString(ALL_FILES_ACCESS ? R.string.storage_all_files : R.string.storage_permission))
                .links(false)
                .primary(getString(R.string.allow_access), 0, this::openAccessSettings)
                .secondary(getString(R.string.import_game), this::startImport)
                .show();
    }

    // the disc image the player picks, copied where the game looks: the PrdnID/Street2 folder with all files access, else the
    // app's own assets folder, which needs none
    private void startImport() {
        importing = importer.pick();
    }

    // 0.2.7: THEME CUSTOM. The player picks two .jpg/.png (attack, defence) from the gallery (and a third for the D-pad), laid out like the WHITE LINE pictures (1344x756: four
    // round buttons on the right, the stick on the left). It is cut into the tiles the touch controls load at start
    // (native/touch.cpp: LoadArt reads <files>/custom_theme/cl_*.png), so a new picture shows after the app is opened again
    static final int THEME_REQUEST = 0x8A12;  // the attack picture
    static final int THEME_REQUEST_DEFEND = 0x8A13;  // the defence picture
    static final int THEME_REQUEST_DPAD = 0x8A14;  // 0.2.7: the D-pad picture (square, 1024x1024 like tools/ref/whiteline_dpad.jpg)

    public void pickThemeAttack() {
        pickTheme(THEME_REQUEST);
    }

    public void pickThemeDefend() {
        pickTheme(THEME_REQUEST_DEFEND);
    }

    public void pickThemeDpad() {
        pickTheme(THEME_REQUEST_DPAD);
    }

    // the three example pictures (assets/theme_example) into Downloads/Street2, for the player to draw over
    public void downloadThemeExample() {
        new Thread(() -> {
            boolean ok = true;
            for (String name : new String[] {"theme_example_attack.jpg", "theme_example_defend.jpg", "theme_example_dpad.jpg"}) {
                try (InputStream in = getAssets().open("theme_example/" + name)) {
                    ContentValues v = new ContentValues();
                    v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
                    v.put(MediaStore.MediaColumns.MIME_TYPE, "image/jpeg");
                    v.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/Street2");
                    Uri u = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
                    if (u == null) throw new java.io.IOException("no uri");
                    try (OutputStream out = getContentResolver().openOutputStream(u)) {
                        byte[] buf = new byte[16384];
                        int n;
                        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                    }
                } catch (Exception e) {
                    ok = false;
                }
            }
            final boolean done = ok;
            runOnUiThread(() -> Toast.makeText(this, done ? "Examples saved in Downloads/Street2"
                    : "Could not save the examples", Toast.LENGTH_LONG).show());
        }).start();
    }

    private void pickTheme(int code) {
        runOnUiThread(() -> {
            try {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE);
                i.setType("image/*");
                i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"image/png", "image/jpeg"});
                startActivityForResult(i, code);
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, "No gallery app found", Toast.LENGTH_LONG).show();
            }
        });
    }

    // square round (cx,cy); only the discs (x, y, r) stay. The picture's dark background becomes plain translucent black, so
    // only lines, icons, words and lit badges are opaque (the same cut as tools/whiteline_art.py)
    private static Bitmap cutTile(Bitmap src, int cx, int cy, int half, int[][] discs, int size) {
        int n = half * 2;
        Bitmap out = Bitmap.createBitmap(n, n, Bitmap.Config.ARGB_8888);
        for (int y = 0; y < n; y++) {
            for (int x = 0; x < n; x++) {
                int sx = cx - half + x, sy = cy - half + y;
                double mask = 0;
                for (int[] d : discs) {
                    double m = (d[2] - Math.hypot(sx + 0.5 - d[0], sy + 0.5 - d[1])) / 3 + 0.5;
                    mask = Math.max(mask, Math.min(1, Math.max(0, m)));
                }
                if (mask <= 0 || sx < 0 || sy < 0 || sx >= src.getWidth() || sy >= src.getHeight()) continue;
                int c = src.getPixel(sx, sy);
                int r = Color.red(c), g = Color.green(c), b = Color.blue(c);
                double ink = Math.min(1, Math.max(0, (Math.max(r, Math.max(g, b)) - 70) / 110.0));
                int a = (int) (Math.max(0.55, ink) * mask * 255);
                out.setPixel(x, y, Color.argb(a, (int) (r * ink + 8 * (1 - ink)), (int) (g * ink + 8 * (1 - ink)),
                        (int) (b * ink + 8 * (1 - ink))));
            }
        }
        return Bitmap.createScaledBitmap(out, size, size, true);
    }

    private static void saveTile(File dir, String name, Bitmap b) throws java.io.IOException {
        try (FileOutputStream o = new FileOutputStream(new File(dir, name + ".png"))) {
            b.compress(Bitmap.CompressFormat.PNG, 100, o);
        }
    }

    private void importTheme(Uri uri, boolean defend) {
        new Thread(() -> {
            boolean ok = false;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                Bitmap raw = BitmapFactory.decodeStream(in);
                if (raw != null) {
                    Bitmap src = Bitmap.createScaledBitmap(raw, 1344, 756, true);  // the layout's own size
                    File base = getExternalFilesDir(null);
                    File dir = new File(base != null ? base : getFilesDir(), "custom_theme");
                    dir.mkdirs();
                    int[][][] buttons = {{{672, 204}, {784, 323}}, {{1073, 204}, {1185, 322}},
                            {{672, 556}, {783, 670}}, {{1073, 556}, {1185, 673}}};
                    String p = defend ? "cld_" : "cl_";  // the defence picture's own tiles
                    String[] names = {p + "b", p + "a", p + "y", p + "x"};
                    for (int k = 0; k < 4; k++) {
                        int cx = buttons[k][0][0], cy = buttons[k][0][1];
                        saveTile(dir, names[k], cutTile(src, cx, cy, 166,
                                new int[][] {{cx, cy, 152}, {buttons[k][1][0], buttons[k][1][1], 42}}, 256));
                    }
                    Bitmap ring = cutTile(src, 276, 378, 176, new int[][] {{276, 378, 173}}, 272);
                    saveTile(dir, p + "rs_ring", Bitmap.createScaledBitmap(ring, 240, 240, true));
                    if (!defend) {  // the left stick and the knobs come from the attack picture alone
                        saveTile(dir, "cl_stick_ring", ring);
                        Bitmap knob = cutTile(src, 276, 378, 62, new int[][] {{276, 378, 60}}, 116);
                        saveTile(dir, "cl_stick_knob", knob);
                        saveTile(dir, "cl_rs_knob", knob);
                    }
                    ok = true;
                }
            } catch (Exception | OutOfMemoryError e) {
                ok = false;
            }
            final boolean done = ok;
            runOnUiThread(() -> Toast.makeText(this, done ? "Theme saved. Restart the app to apply it."
                    : "Could not read that picture", Toast.LENGTH_LONG).show());
        }).start();
    }

    // 0.2.7: the D-pad picture of THEME CUSTOM. Any picture is cropped to its middle square, scaled to 1024x1024 and cut like
    // tools/whiteline_art.py cuts wl_dpad (circle centre 512,512, radius 381, tile half width 382), saved as cl_dpad.png
    private void importThemeDpad(Uri uri) {
        new Thread(() -> {
            boolean ok = false;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                Bitmap raw = BitmapFactory.decodeStream(in);
                if (raw != null) {
                    int side = Math.min(raw.getWidth(), raw.getHeight());
                    Bitmap square = Bitmap.createBitmap(raw, (raw.getWidth() - side) / 2, (raw.getHeight() - side) / 2, side, side);
                    Bitmap src = Bitmap.createScaledBitmap(square, 1024, 1024, true);
                    File base = getExternalFilesDir(null);
                    File dir = new File(base != null ? base : getFilesDir(), "custom_theme");
                    dir.mkdirs();
                    saveTile(dir, "cl_dpad", cutTile(src, 512, 512, 382, new int[][] {{512, 512, 381}}, 512));
                    ok = true;
                }
            } catch (Exception | OutOfMemoryError e) {
                ok = false;
            }
            final boolean done = ok;
            runOnUiThread(() -> Toast.makeText(this, done ? "D-pad saved. Restart the app to apply it."
                    : "Could not read that picture", Toast.LENGTH_LONG).show());
        }).start();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == THEME_REQUEST_DPAD) {
            Uri picked = resultCode == RESULT_OK && data != null ? data.getData() : null;
            if (picked != null) importThemeDpad(picked);
            return;
        }
        if (requestCode == THEME_REQUEST || requestCode == THEME_REQUEST_DEFEND) {
            Uri picked = resultCode == RESULT_OK && data != null ? data.getData() : null;
            if (picked != null) importTheme(picked, requestCode == THEME_REQUEST_DEFEND);
            return;
        }
        if (requestCode != GameImporter.REQUEST) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        Uri uri = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) {
            importing = false;  // the picker was closed: onResume asks again
            return;
        }
        File dir = hasStorageAccess()
                ? new File(Environment.getExternalStorageDirectory(), SHARED)
                : new File(getExternalFilesDir(null), "assets");
        importer.copy(uri, dir, ok -> {
            importing = false;
            askForGame();  // 0.2.8: after a good import too: the start screen comes back with LANJUT
            tellOfUpdate();
        });
    }

    // the app's own page of the access, or the list of every app's where a phone has no such page. Android 10 asks
    // for the storage permission, or opens the app's details once the player has turned it down for good
    private void openAccessSettings() {
        if (!ALL_FILES_ACCESS) {
            boolean ask = !storageAsked || shouldShowRequestPermissionRationale(Manifest.permission.READ_EXTERNAL_STORAGE);
            if (ask) {
                storageAsked = true;
                requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE}, STORAGE_REQUEST);
            } else {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException e) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            } catch (ActivityNotFoundException e2) {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
        }
    }
}
