package Recomp.PrdnID.FifaStreet2;

import android.app.Activity;

import java.util.Locale;

// The import screen: the shared StreetScreen look (see its header) with the progress bar, the size and the percent drawn
// live, and a BATAL button that asks first, on the same page. 0.2.8: replaces the old picture-based screen.
final class StreetImport {
    private final Activity activity;
    private final Runnable onCancel;
    private final String file;
    private final StreetScreen screen;
    private float fraction;
    private boolean unknown;
    private String size = "", percent = "";

    StreetImport(Activity activity, String file, Runnable onCancel) {
        this.activity = activity;
        this.file = file;
        this.onCancel = onCancel;
        size = activity.getString(R.string.import_starting);
        screen = new StreetScreen(activity).stays(true);
    }

    void show() {
        page();
        screen.show();
    }

    void dismiss() {
        screen.dismiss();
    }

    // copied and total bytes; total <= 0 when unknown
    void progress(long copied, long total) {
        unknown = total <= 0;
        fraction = unknown ? 0f : Math.min(1f, (float) copied / total);
        size = unknown ? String.format(Locale.US, "%.2f GB", copied / 1e9)
                : activity.getString(R.string.import_progress, copied / 1e9, total / 1e9);
        percent = unknown ? "" : String.format(Locale.US, "%d%%", Math.round(fraction * 100f));
        screen.setProgress(fraction, size, percent);
    }

    private void page() {
        screen.clear()
                .title(activity.getString(R.string.importing, file))
                .links(false)
                .progressBar(true)
                .secondary(activity.getString(R.string.cancel), this::ask);
        screen.setProgress(fraction, size, percent);
    }

    // BATAL: the question on the same page; the copy goes on behind it
    private void ask() {
        screen.clear()
                .title(activity.getString(R.string.cancel_import_title))
                .text(activity.getString(R.string.cancel_import_text, file))
                .links(false)
                .primary(activity.getString(R.string.continue_import), 0, this::resume)
                .secondary(activity.getString(R.string.yes_cancel), onCancel);
        screen.rebuild();
    }

    private void resume() {
        page();
        screen.rebuild();
    }
}
