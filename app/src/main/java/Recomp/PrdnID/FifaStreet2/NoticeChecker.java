package Recomp.PrdnID.FifaStreet2;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

import org.json.JSONObject;

// 0.2.8: pengumuman bebas di banner layar awal (mis. "Ada voting game di Telegram"). Isinya dibaca dari file
// `notice.json` di root repo GitHub rilis (alamat repo sama dengan UpdateChecker), jadi teks, teks tombol, dan
// tautannya bisa diganti kapan saja lewat edit file itu di GitHub, tanpa build ulang dan tanpa rilis baru.
// Dibaca di thread terpisah tiap peluncuran; gagal/kosong/aktif=false = tidak ada pengumuman (banner update jalan seperti biasa).
final class NoticeChecker {
    private static final int TIMEOUT_MS = 8000;

    static final class Notice {
        String id;      // bebas; ganti bila pengumuman baru
        String title;   // baris atas banner
        String text;    // baris bawah banner (boleh kosong, boleh banyak baris dengan \n)
        String button;  // tulisan tombol
        String url;     // tujuan tombol (https saja); kosong = banner tanpa tombol
    }

    interface Listener {
        // pengumuman aktif atau null; dijalankan di main thread
        void onResult(Notice notice);
    }

    private NoticeChecker() {}

    static void check(Context context, Listener listener) {
        final String repo = context.getApplicationContext().getString(R.string.github_repo).trim();
        if (repo.isEmpty()) return;  // build lokal: tidak menanyakan apa pun
        Handler main = new Handler(Looper.getMainLooper());
        new Thread(() -> {
            Notice n = null;
            try {
                n = fetch(repo);
            } catch (Exception e) {
                // offline atau file belum ada: tidak ada pengumuman
            }
            Notice found = n;
            if (found != null) main.post(() -> listener.onResult(found));
        }, "NoticeCheck").start();
    }

    private static Notice fetch(String repo) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL("https://raw.githubusercontent.com/" + repo + "/HEAD/notice.json").openConnection();
        c.setConnectTimeout(TIMEOUT_MS);
        c.setReadTimeout(TIMEOUT_MS);
        c.setRequestProperty("User-Agent", "Street2-Android");
        try {
            if (c.getResponseCode() != 200) return null;  // 404: belum ada file
            JSONObject j = new JSONObject(read(c.getInputStream()));
            if (!j.optBoolean("aktif", false)) return null;
            Notice n = new Notice();
            n.title = clip(j.optString("judul", ""), 80);
            if (n.title.isEmpty()) return null;
            n.id = j.optString("id", n.title);
            n.text = clip(j.optString("isi", ""), 300);
            n.button = clip(j.optString("tombol", ""), 24);
            String url = j.optString("tautan", "").trim();
            // hanya tautan web: file ini bukan tempat untuk skema lain (intent:, file:, dst.)
            n.url = (url.startsWith("https://") || url.startsWith("http://")) ? url : "";
            if (n.url.isEmpty()) n.button = "";
            else if (n.button.isEmpty()) n.button = "BUKA";
            return n;
        } finally {
            c.disconnect();
        }
    }

    private static String clip(String s, int max) {
        s = s.trim();
        return s.length() > max ? s.substring(0, max - 1).trim() + "…" : s;
    }

    private static String read(InputStream in) throws Exception {
        try (in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int total = 0;
            for (int n; (n = in.read(buf)) > 0;) {
                out.write(buf, 0, n);
                if ((total += n) > 16384) throw new Exception("terlalu besar");
            }
            return out.toString(StandardCharsets.UTF_8.name());
        }
    }
}
