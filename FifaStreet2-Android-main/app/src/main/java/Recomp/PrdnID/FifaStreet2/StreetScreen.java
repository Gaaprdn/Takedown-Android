package Recomp.PrdnID.FifaStreet2;

import android.app.Activity;
import android.app.Dialog;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.Build;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.InputStream;

// ============================================================================================================
// StreetScreen: THE one look of every screen the app shows before and around the game (the start screen with
// LANJUT / IMPORT GAME, the import progress, the cancel confirmation, import failed, wrong game data, the update
// banner). Built from the user's reference screenshot: the street-court artwork (assets/street/bg_start.jpg) full
// screen, the title and a short text at the left, an optional banner, and a bottom row (GITHUB, DONASI on the
// left; the orange main button on the right). All words are real views, so they are translated (res/values*/strings.xml).
//
// NOTE FOR AI (permintaan pengguna 2026-12-21): this is the ONLY dialog skin. If this look is changed, every screen
// built on it changes with it, and so must every other theme/skin that copies it. Do NOT add a new dialog with
// another look (the old GlassDialog and StreetDialog were deleted in 0.2.8: do not bring them back).
// ============================================================================================================
final class StreetScreen implements DialogHandle {
    static final String GITHUB_URL = "https://github.com/PrdnID";
    static final String DONATE_URL = "https://sociabuzz.com/prdnid";

    private static final float DH = 672f;  // the reference's height: every size below is in its units, scaled to the screen

    private final Activity activity;
    private final Dialog dialog;
    private final float u;  // one reference unit in pixels
    private final Typeface bold, medium;

    private CharSequence title = "FIFA Street 2";
    private CharSequence text = "";
    private boolean links = true;
    private CharSequence bannerTitle, bannerSub, bannerButton;
    private int bannerIcon = R.drawable.ic_download;  // 0.2.8: ikon tombol banner (pengumuman: tanpa ikon)
    private Runnable bannerRun, backRun, onDismiss;
    private CharSequence label1, label2, label3;
    private int icon1, icon2;
    private Runnable run1, run2, run3;
    private boolean dismissed;
    private View first;
    private boolean bar;                 // the progress bar (import)
    private String pathText = "";
    private CharSequence pathCopy = "", pathCopied = "", tailText = "";
    private boolean stays;               // the buttons do not close the screen (the import page changes in place)
    private float fraction;              // 0..1 of it
    private CharSequence barLeft = "", barRight = "";
    private View fillView, restView;
    private TextView leftView, rightView;

    private FrameLayout root;
    private LinearLayout column;

    StreetScreen(Activity activity) {
        this.activity = activity;
        u = Math.min(activity.getResources().getDisplayMetrics().heightPixels,
                activity.getResources().getDisplayMetrics().widthPixels) / DH;
        bold = face("fonts/Roboto-Bold.ttf", Typeface.DEFAULT_BOLD);
        medium = face("fonts/Roboto-Medium.ttf", Typeface.DEFAULT);
        dialog = new Dialog(activity, android.R.style.Theme_DeviceDefault_NoActionBar);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        dialog.setCancelable(false);
        dialog.setOnDismissListener(d -> {
            dismissed = true;
            if (onDismiss != null) onDismiss.run();
        });
        Window w = dialog.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.BLACK));
            w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
            w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                    | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS);
            if (Build.VERSION.SDK_INT >= 28) {
                WindowManager.LayoutParams lp = w.getAttributes();
                lp.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                        ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                        : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                w.setAttributes(lp);
            }
        }
        dialog.setOnShowListener(d -> {
            hideBars();
            if (first != null) first.requestFocus();
        });
        dialog.setOnKeyListener((d, code, e) -> {
            if (code == KeyEvent.KEYCODE_BACK && backRun != null) {
                if (e.getAction() == KeyEvent.ACTION_UP) press(backRun);
                return true;
            }
            return false;
        });
    }

    // ---- what the screen says

    StreetScreen title(CharSequence t) { title = t; return this; }

    // the paragraph under the title (may have line breaks)
    StreetScreen text(CharSequence t) { text = t; return this; }

    // the folder path on a dark plate with a SALIN button that copies it, then the words under it
    StreetScreen path(String p, CharSequence copyLabel, CharSequence copiedText, CharSequence tail) {
        pathText = p; pathCopy = copyLabel; pathCopied = copiedText; tailText = tail == null ? "" : tail;
        return this;
    }

    // GITHUB and DONASI at the bottom left (on by default)
    StreetScreen links(boolean on) { links = on; return this; }

    // the dark banner (UPDATE TERSEDIA ...) with its outlined button on the right
    StreetScreen banner(CharSequence head, CharSequence sub, CharSequence button, Runnable run) {
        return banner(head, sub, button, R.drawable.ic_download, run);
    }

    // 0.2.8: sama, dengan ikon tombol sendiri (0 = tanpa ikon); button kosong/null = banner tanpa tombol
    StreetScreen banner(CharSequence head, CharSequence sub, CharSequence button, int iconRes, Runnable run) {
        bannerTitle = head; bannerSub = sub; bannerButton = button; bannerIcon = iconRes; bannerRun = run;
        return this;
    }

    // the round arrow at the top left (and the system back key)
    StreetScreen back(Runnable run) { backRun = run; return this; }

    // the orange main button at the bottom right: closes the screen first, then runs
    StreetScreen primary(CharSequence label, int iconRes, Runnable run) {
        label1 = label; icon1 = iconRes; run1 = run;
        return this;
    }

    // a dark second button next to it (cancel, close...): closes the screen first, then runs
    StreetScreen secondary(CharSequence label, Runnable run) {
        label2 = label; run2 = run;
        return this;
    }

    // a third dark button, left of the second (UPDATE: skip this version)
    StreetScreen extra(CharSequence label, Runnable run) {
        label3 = label; run3 = run;
        return this;
    }

    StreetScreen onDismiss(Runnable r) { onDismiss = r; return this; }

    // the progress bar under the text (the import): left words (size), right words (percent)
    // the buttons run their action without closing the screen
    StreetScreen stays(boolean on) { stays = on; return this; }

    StreetScreen progressBar(boolean on) { bar = on; return this; }

    // live update of the bar, no rebuild
    void setProgress(float f, CharSequence left, CharSequence right) {
        fraction = Math.max(0f, Math.min(1f, f));
        barLeft = left;
        barRight = right;
        if (fillView == null) return;
        ((LinearLayout.LayoutParams) fillView.getLayoutParams()).weight = fraction;
        ((LinearLayout.LayoutParams) restView.getLayoutParams()).weight = 1f - fraction;
        fillView.requestLayout();
        leftView.setText(left);
        rightView.setText(right);
    }

    // empties what the buttons, banner, bar and back arrow say, to fill the same screen with another page (the cancel question)
    StreetScreen clear() {
        label1 = label2 = label3 = bannerTitle = bannerSub = bannerButton = null;
        bannerIcon = R.drawable.ic_download;
        run1 = run2 = run3 = bannerRun = backRun = null;
        icon1 = icon2 = 0;
        bar = false;
        text = "";
        pathText = "";
        tailText = "";
        first = null;
        return this;
    }

    // draws the page again after the setters (the window stays up)
    void rebuild() {
        first = null;
        build();
        dialog.setContentView(root, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));
        if (first != null) first.requestFocus();
    }

    StreetScreen show() {
        build();
        dialog.setContentView(root, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));
        try {
            dialog.show();
        } catch (RuntimeException e) {
            // the activity is going away: nothing to show on
        }
        return this;
    }

    @Override
    public boolean isShowing() {
        return dialog.isShowing();
    }

    void dismiss() {
        if (dismissed) return;
        try {
            dialog.dismiss();
        } catch (RuntimeException e) {
            // already gone
        }
    }

    // ---- the view

    private void build() {
        root = new FrameLayout(activity);
        root.setBackgroundColor(Color.BLACK);

        ImageView bg = new ImageView(activity);
        bg.setScaleType(ImageView.ScaleType.CENTER_CROP);
        Bitmap art = art("street/bg_start.jpg");
        if (art != null) bg.setImageBitmap(art);
        root.addView(bg, new FrameLayout.LayoutParams(-1, -1));

        // darkens the lower half so the words are readable on any phone's crop of the artwork
        View scrim = new View(activity);
        scrim.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0x00000000, 0x22000000, 0xB8000000}));
        root.addView(scrim, new FrameLayout.LayoutParams(-1, -1));

        column = new LinearLayout(activity);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setGravity(Gravity.BOTTOM);
        int side = (int) (52 * u);
        column.setPadding(side, (int) (30 * u), side, (int) (34 * u));
        root.addView(column, new FrameLayout.LayoutParams(-1, -1));

        TextView t = label(title, 38, 0xFFFFFFFF, bold);
        column.addView(t, lp(-2, -2, 0, 0, 0, 12));
        if (text.length() > 0) {
            TextView d = label(text, 19, 0xFFF0E6DA, medium);
            d.setLineSpacing(0, 1.12f);
            d.setMaxWidth((int) (900 * u));
            column.addView(d, lp(-2, -2, 0, 0, 0, 22));
        }
        if (!pathText.isEmpty()) column.addView(pathView(), lp(-2, -2, 0, 0, 0, 12));
        if (tailText.length() > 0) {
            TextView tl = label(tailText, 18, 0xFFE6DACB, medium);
            tl.setMaxWidth((int) (900 * u));
            column.addView(tl, lp(-2, -2, 0, 0, 0, 20));
        }
        if (bar) column.addView(barView(), lp(-1, -2, 0, 0, 0, 22));
        if (bannerTitle != null) column.addView(banner(), lp(-1, -2, 0, 0, 0, 16));
        column.addView(bottomRow(), lp(-1, -2, 0, 0, 0, 0));

        if (backRun != null) {
            ImageView back = new ImageView(activity);
            back.setImageResource(R.drawable.ic_back);
            int pad = (int) (20 * u);
            back.setPadding(pad, pad, pad, pad);
            back.setBackground(circle());
            back.setFocusable(true);
            back.setOnClickListener(v -> press(backRun));
            FrameLayout.LayoutParams p = new FrameLayout.LayoutParams((int) (70 * u), (int) (70 * u));
            p.leftMargin = (int) (52 * u);
            p.topMargin = (int) (36 * u);
            root.addView(back, p);
        }
    }

    private View pathView() {
        LinearLayout row = new LinearLayout(activity);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int p = (int) (16 * u);
        row.setPadding(p, (int) (8 * u), (int) (8 * u), (int) (8 * u));
        row.setBackground(round(0xD0101010, 0x55FFFFFF, 12, 1.5f));
        row.addView(label(pathText, 19, 0xFFFFD27A, medium), lp(-2, -2, 0, 0, 16, 0));
        View c = button(pathCopy, 0, 0xFFF77D12, 0xFFFFB45A, 0xFFFFFFFF, 16, 0f);
        c.setBackground(focusable(orange(), 0xFFFFFFFF));
        c.setMinimumWidth((int) (90 * u));
        c.setOnClickListener(v -> {
            android.content.ClipboardManager cm = (android.content.ClipboardManager) activity.getSystemService(android.content.Context.CLIPBOARD_SERVICE);
            if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("path", pathText));
            android.widget.Toast.makeText(activity, pathCopied, android.widget.Toast.LENGTH_SHORT).show();
        });
        row.addView(c, new LinearLayout.LayoutParams(-2, (int) (44 * u)));
        return row;
    }

    private View barView() {
        LinearLayout box = new LinearLayout(activity);
        box.setOrientation(LinearLayout.VERTICAL);
        LinearLayout words = new LinearLayout(activity);
        words.setOrientation(LinearLayout.HORIZONTAL);
        leftView = label(barLeft, 19, 0xFFF0E6DA, medium);
        rightView = label(barRight, 24, 0xFFFFFFFF, bold);
        words.addView(leftView, new LinearLayout.LayoutParams(0, -2, 1f));
        words.addView(rightView);
        box.addView(words, lp(-1, -2, 0, 0, 0, 10));
        LinearLayout track = new LinearLayout(activity);
        track.setOrientation(LinearLayout.HORIZONTAL);
        int pad = (int) (4 * u);
        track.setPadding(pad, pad, pad, pad);
        track.setBackground(round(0xB0101010, 0x66FFFFFF, 18, 1.5f));
        fillView = new View(activity);
        fillView.setBackground(orangeBar());
        restView = new View(activity);
        track.addView(fillView, new LinearLayout.LayoutParams(0, (int) (20 * u), fraction));
        track.addView(restView, new LinearLayout.LayoutParams(0, (int) (20 * u), 1f - fraction));
        box.addView(track, new LinearLayout.LayoutParams(-1, -2));
        return box;
    }

    private GradientDrawable orangeBar() {
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xFFFFB44A, 0xFFF26A0F});
        g.setCornerRadius(14 * u);
        return g;
    }

    private View banner() {
        LinearLayout box = new LinearLayout(activity);
        box.setOrientation(LinearLayout.HORIZONTAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        int p = (int) (22 * u);
        box.setPadding(p, (int) (14 * u), (int) (14 * u), (int) (14 * u));
        box.setBackground(round(0xD0182A3C, 0x55FFFFFF, 16, 1.5f));

        LinearLayout words = new LinearLayout(activity);
        words.setOrientation(LinearLayout.VERTICAL);
        words.addView(label(bannerTitle, 21, 0xFFFFFFFF, bold));
        if (bannerSub != null && bannerSub.length() > 0) words.addView(label(bannerSub, 17, 0xFFB5BEC8, medium));
        box.addView(words, new LinearLayout.LayoutParams(0, -2, 1f));

        if (bannerButton != null && bannerButton.length() > 0) {
            View b = button(bannerButton, bannerIcon, 0xE0143348, 0xFFFFA040, 0xFFFFFFFF, 18, 1.8f);
            b.setOnClickListener(v -> { if (bannerRun != null) bannerRun.run(); });  // the banner stays: opening the page is not leaving
            box.addView(b, new LinearLayout.LayoutParams(-2, (int) (58 * u)));
        }
        return box;
    }

    private View bottomRow() {
        LinearLayout row = new LinearLayout(activity);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int h = (int) (62 * u);
        if (links) {
            View g = button(activity.getString(R.string.btn_github), R.drawable.ic_github, 0xC0121212, 0x66FFFFFF, 0xFFFFFFFF, 18, 1.5f);
            g.setOnClickListener(v -> open(GITHUB_URL));
            row.addView(g, lp(-2, h, 0, 0, 14, 0));
            View d = button(activity.getString(R.string.btn_donate), R.drawable.ic_heart, 0xC0121212, 0x66FFFFFF, 0xFFFFFFFF, 18, 1.5f);
            d.setOnClickListener(v -> open(DONATE_URL));
            row.addView(d, lp(-2, h, 0, 0, 0, 0));
        }
        row.addView(new View(activity), new LinearLayout.LayoutParams(0, 1, 1f));
        if (label3 != null) {
            View x = button(label3, 0, 0xC0121212, 0x66FFFFFF, 0xFFFFFFFF, 19, 1.5f);
            x.setOnClickListener(v -> press(run3));
            row.addView(x, lp(-2, h, 0, 0, 14, 0));
        }
        if (label2 != null) {
            View s = button(label2, 0, 0xC0121212, 0x66FFFFFF, 0xFFFFFFFF, 19, 1.5f);
            s.setOnClickListener(v -> press(run2));
            row.addView(s, lp(-2, h, 0, 0, 14, 0));
        }
        if (label1 != null) {
            // 0.2.8: the main button (LANJUT) is bigger: larger words and icon, taller pill (user: "tulisan lanjut terlalu kecil")
            View p = button(label1, icon1, 0xFFF77D12, 0xFFFFB45A, 0xFFFFFFFF, 30, 0f, 36);
            p.setBackground(focusable(orange(), 0xFFFFFFFF));
            p.setMinimumWidth((int) (230 * u));
            p.setOnClickListener(v -> press(run1));
            row.addView(p, lp(-2, (int) (82 * u), 0, 0, 0, 0));
            first = p;
        }
        return row;
    }

    // a pill with an optional icon and its label in capitals
    private View button(CharSequence label, int iconRes, int fill, int stroke, int ink, float size, float strokeW) {
        return button(label, iconRes, fill, stroke, ink, size, strokeW, 26);
    }

    private View button(CharSequence label, int iconRes, int fill, int stroke, int ink, float size, float strokeW, float iconSize) {
        LinearLayout b = new LinearLayout(activity);
        b.setOrientation(LinearLayout.HORIZONTAL);
        b.setGravity(Gravity.CENTER);
        int px = (int) (26 * u);
        b.setPadding(px, 0, px, 0);
        b.setMinimumWidth((int) (150 * u));
        if (iconRes != 0) {
            ImageView i = new ImageView(activity);
            i.setImageResource(iconRes);
            b.addView(i, lp((int) (iconSize * u), (int) (iconSize * u), 0, 0, 12, 0));
        }
        TextView t = label(String.valueOf(label).toUpperCase(java.util.Locale.getDefault()), size, ink, bold);
        t.setLetterSpacing(0.06f);
        b.addView(t);
        b.setBackground(focusable(round(fill, stroke, 31, strokeW), 0xFFFFFFFF));
        b.setClickable(true);
        b.setFocusable(true);
        if (first == null) first = b;
        return b;
    }

    // ---- small helpers

    private void press(Runnable r) {
        if (!stays) dismiss();
        if (r != null) r.run();
    }

    private void open(String url) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (RuntimeException e) {
            // no browser to open it with
        }
    }

    private TextView label(CharSequence s, float size, int color, Typeface f) {
        TextView t = new TextView(activity);
        t.setText(s);
        t.setTextColor(color);
        t.setTypeface(f);
        t.setTextSize(TypedValue.COMPLEX_UNIT_PX, size * u);
        t.setIncludeFontPadding(false);
        t.setShadowLayer(4 * u, 0, 1.5f * u, 0xAA000000);
        return t;
    }

    private LinearLayout.LayoutParams lp(int w, int h, int l, int t, int r, int b) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w, h);
        p.setMargins((int) (l * u), (int) (t * u), (int) (r * u), (int) (b * u));
        return p;
    }

    private GradientDrawable round(int fill, int stroke, float radius, float strokeW) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        g.setCornerRadius(radius * u);
        if (strokeW > 0f) g.setStroke(Math.max(1, Math.round(strokeW * u)), stroke);
        return g;
    }

    private GradientDrawable orange() {
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xFFFF9A2E, 0xFFF26A0F});
        g.setCornerRadius(31 * u);
        return g;
    }

    private GradientDrawable circle() {
        GradientDrawable g = new GradientDrawable();
        g.setShape(GradientDrawable.OVAL);
        g.setColor(0x99301E18);
        g.setStroke(Math.max(1, Math.round(1.5f * u)), 0x66FFFFFF);
        return g;
    }

    // the same shape with a white ring while it has the focus (a controller's D-pad) or is pressed
    private StateListDrawable focusable(GradientDrawable normal, int ring) {
        GradientDrawable on = new GradientDrawable();
        on.setCornerRadius(31 * u);
        on.setColor(0x00000000);
        on.setStroke(Math.max(2, Math.round(3f * u)), ring);
        StateListDrawable s = new StateListDrawable();
        LayerDrawable lit = new LayerDrawable(new android.graphics.drawable.Drawable[] {normal, on});
        s.addState(new int[] {android.R.attr.state_focused}, lit);
        s.addState(new int[] {android.R.attr.state_pressed}, lit);
        s.addState(new int[] {}, normal);
        return s;
    }

    private Typeface face(String file, Typeface fallback) {
        try {
            return Typeface.createFromAsset(activity.getAssets(), file);
        } catch (RuntimeException e) {
            return fallback;
        }
    }

    private Bitmap art(String asset) {
        try (InputStream in = activity.getAssets().open(asset)) {
            return BitmapFactory.decodeStream(in);
        } catch (Exception | OutOfMemoryError e) {
            return null;
        }
    }

    @SuppressWarnings("deprecation")
    private void hideBars() {
        Window w = dialog.getWindow();
        if (w == null) return;
        if (Build.VERSION.SDK_INT < 30) {
            w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
            return;
        }
        WindowInsetsController c = w.getInsetsController();
        if (c == null) return;
        c.hide(WindowInsets.Type.systemBars());
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
    }
}
