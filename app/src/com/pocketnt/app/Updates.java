package com.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.StyleSpan;
import android.util.Log;
import android.widget.Toast;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Whether there is a newer PocketNT. At most once a day the app asks GitHub for the address of the latest release, which
 * ends in its version. Only on request does it download the APK and offer it to Android for installation.
 */
final class Updates {
    private static final String REPO = "everettjf/PocketNT";
    static final String PAGE = "https://github.com/" + REPO + "/releases/latest";
    static final String FILE = "PocketNT-update.apk";
    private static boolean downloading;  // main thread
    private static final int MOST_NOTES = 1 << 20;
    private static final Pattern TAG = Pattern.compile("/releases/tag/v(\\d+(?:\\.\\d+)*)$");
    private static final long DAY = 24 * 3600 * 1000L;

    /** For development: these are the versions, not those of the app and on the web. */
    static String pretendCurrent, pretendLatest;

    private Updates() { }

    static String version(Context ctx) {
        if (pretendCurrent != null) return pretendCurrent;
        try {
            return ctx.getPackageManager().getPackageInfo(ctx.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
    }

    private static SharedPreferences prefs(Context ctx) {
        return ctx.getSharedPreferences("app", Context.MODE_PRIVATE);
    }

    private static boolean on(Context ctx) {
        return prefs(ctx).getBoolean("look for updates", true);
    }

    /** A newer version that is known of, also one that the user did not want yet; null if there is none. */
    static String known(Context ctx) {
        String latest = prefs(ctx).getString("latest version", null);
        return latest != null && newer(latest, version(ctx)) ? latest : null;
    }

    /** Once a day, and only heard of if there is one. */
    static void look(Activity a) {
        if (!downloading && known(a) == null) new File(a.getCacheDir(), FILE).delete();
        long now = System.currentTimeMillis(), last = prefs(a).getLong("looked for updates", 0);
        if (!on(a) || now >= last && now - last < DAY) return;
        ask(a, (latest, news) -> {
            if (latest == null) return;  // another time
            prefs(a).edit().putLong("looked for updates", now).apply();
            if (newer(latest, version(a)) && !latest.equals(prefs(a).getString("skipped update", null))) offer(a, latest, news, true);
        });
    }

    /** The user wants to know. */
    static void lookNow(Activity a) {
        Toast.makeText(a, R.string.update_looking, Toast.LENGTH_SHORT).show();
        ask(a, (latest, news) -> {
            if (latest != null && newer(latest, version(a))) {
                offer(a, latest, news, false);
                return;
            }
            boolean on = on(a);
            new AlertDialog.Builder(a).setTitle(latest == null ? R.string.update_unknown : R.string.update_none)
                    .setMessage(a.getString(R.string.update_yours, version(a)) + "\n"
                            + a.getString(on ? R.string.update_is_on : R.string.update_is_off))
                    .setNeutralButton(on ? R.string.update_turn_off : R.string.update_turn_on, (d, w) -> turn(a, !on))
                    .setPositiveButton(R.string.close, null).show();
        });
    }

    private static void turn(Activity a, boolean on) {
        prefs(a).edit().putBoolean("look for updates", on).apply();
        Toast.makeText(a, on ? R.string.update_is_on : R.string.update_is_off, Toast.LENGTH_LONG).show();
    }

    private static void offer(Activity a, String latest, CharSequence news, boolean byItself) {
        SpannableStringBuilder text = new SpannableStringBuilder(a.getString(R.string.update_about, version(a)));
        if (Session.get(a).running()) text.append(' ').append(a.getString(R.string.update_save));
        text.append("\n\n").append(news != null ? news : a.getString(R.string.update_no_news));
        AlertDialog.Builder b = new AlertDialog.Builder(a).setTitle(a.getString(R.string.update_title, latest)).setMessage(text)
                .setPositiveButton(R.string.update_now, (d, w) -> get(a, latest))
                .setNegativeButton(R.string.later, null);
        if (byItself) b.setNeutralButton(R.string.update_skip, (d, w) -> prefs(a).edit().putString("skipped update", latest).apply());
        else b.setNeutralButton(R.string.update_get, (d, w) -> Help.open(a, PAGE));
        b.show();
    }

    @SuppressWarnings("deprecation")
    private static void get(Activity a, String latest) {
        if (downloading || !latest.matches("[0-9]+(?:\\.[0-9]+)*")) return;
        downloading = true;
        AtomicBoolean cancelled = new AtomicBoolean();
        ProgressDialog dialog = new ProgressDialog(a);
        dialog.setTitle(a.getString(R.string.update_loading, latest));
        dialog.setProgressStyle(ProgressDialog.STYLE_HORIZONTAL);
        dialog.setProgressNumberFormat(null);
        dialog.setIndeterminate(true);
        dialog.setCancelable(false);
        dialog.setButton(AlertDialog.BUTTON_NEGATIVE, a.getString(R.string.cancel), (d, w) -> {
            cancelled.set(true);
            downloading = false;
        });
        dialog.show();
        new Thread(() -> {
            File apk = new File(a.getCacheDir(), FILE);
            File incoming = null;
            String address = "https://github.com/" + REPO + "/releases/download/v" + latest + "/PocketNT-" + latest + ".apk";
            String error = null;
            try {
                // If Android asked for permission or installation was cancelled, reuse the verified download.
                if (!valid(a, apk, latest)) {
                    // A cancelled connection can still be timing out when the user starts again.
                    incoming = File.createTempFile("update-", ".apk", a.getCacheDir());
                    Download.get(a, address, null, incoming, new Download.Progress() {
                        int last = -1;

                        public boolean at(long done, long all) {
                            if (cancelled.get() || a.isDestroyed() || a.isFinishing()) return false;
                            int percent = all > 0 ? (int) (done * 100 / all) : -1;
                            if (percent > last) {
                                last = percent;
                                a.runOnUiThread(() -> {
                                    if (!dialog.isShowing()) return;
                                    dialog.setIndeterminate(false);
                                    dialog.setProgress(percent);
                                });
                            }
                            return true;
                        }
                    });
                    if (!valid(a, incoming, latest)) throw new IOException(a.getString(R.string.update_invalid));
                    if (!cancelled.get() && !incoming.renameTo(apk)) throw new IOException(a.getString(R.string.error_open));
                }
            } catch (IOException | PackageManager.NameNotFoundException | RuntimeException e) {
                error = String.valueOf(e.getMessage());
            } finally {
                if (incoming != null) incoming.delete();
            }
            String why = error;
            a.runOnUiThread(() -> {
                if (cancelled.get()) return;
                downloading = false;
                if (a.isDestroyed() || a.isFinishing()) return;
                dialog.dismiss();
                if (why != null) fail(a, latest, why);
                else new AlertDialog.Builder(a).setTitle(a.getString(R.string.update_title, latest))
                        .setMessage(Session.get(a).running() ? R.string.update_save : R.string.update_install)
                        .setPositiveButton(R.string.install, (d, w) -> install(a, latest))
                        .setNegativeButton(R.string.cancel, null).show();
            });
        }, "pocketnt-update").start();
    }

    private static boolean valid(Context ctx, File apk, String latest) throws PackageManager.NameNotFoundException {
        if (!apk.isFile()) return false;
        PackageManager pm = ctx.getPackageManager();
        PackageInfo next = pm.getPackageArchiveInfo(apk.getPath(), PackageManager.GET_SIGNING_CERTIFICATES);
        PackageInfo mine = pm.getPackageInfo(ctx.getPackageName(), PackageManager.GET_SIGNING_CERTIFICATES);
        return next != null && mine.packageName.equals(next.packageName) && latest.equals(next.versionName)
                && next.getLongVersionCode() > mine.getLongVersionCode()
                && next.signingInfo != null && mine.signingInfo != null
                && Arrays.equals(next.signingInfo.getApkContentsSigners(), mine.signingInfo.getApkContentsSigners());
    }

    /** Android handles both the per-source permission prompt and the final confirmation. */
    @SuppressWarnings("deprecation")
    private static void install(Activity a, String latest) {
        Uri apk = new Uri.Builder().scheme("content").authority(a.getPackageName() + ".files")
                .appendPath("update").appendPath(FILE).build();
        try {
            a.startActivity(new Intent(Intent.ACTION_INSTALL_PACKAGE, apk).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
        } catch (ActivityNotFoundException | SecurityException e) {
            fail(a, latest, String.valueOf(e.getMessage()));
        }
    }

    private static void fail(Activity a, String latest, String why) {
        new AlertDialog.Builder(a).setTitle(a.getString(R.string.program_failed, "PocketNT " + latest)).setMessage(why)
                .setPositiveButton(R.string.net_retry, (d, w) -> get(a, latest))
                .setNeutralButton(R.string.update_get, (d, w) -> Help.open(a, PAGE))
                .setNegativeButton(R.string.close, null).show();
    }

    private interface Answer {
        /** The latest version, null if it is not known, and what is new if it is newer and that could be read. */
        void is(String latest, CharSequence news);
    }

    /** The answer comes on the main thread, and only while the activity is there. */
    private static void ask(Activity a, Answer then) {
        new Thread(() -> {
            String latest = pretendLatest != null ? pretendLatest : latest(), mine = version(a);
            CharSequence news = latest != null && newer(latest, mine) ? news(latest, mine) : null;
            if (latest != null) prefs(a).edit().putString("latest version", latest).apply();
            a.runOnUiThread(() -> {
                if (!a.isDestroyed() && !a.isFinishing()) then.is(latest, news);
            });
        }, "pocketnt-updates").start();
    }

    /**
     * What is new since `mine`, also in versions between: from the changelog as it was at the latest release. Some networks do
     * not reach the server that has it; then what GitHub's API says of the latest one, which it does 60 times an hour.
     */
    private static CharSequence news(String latest, String mine) {
        String since = null;
        try {
            String log = read("https://raw.githubusercontent.com/" + REPO + "/v" + latest + "/CHANGELOG.md");
            StringBuilder b = new StringBuilder();
            boolean in = false;
            for (String line : log.split("\n")) {
                if (line.startsWith("## ")) in = newer(line.substring(3).trim(), mine);
                if (in) b.append(line).append('\n');
            }
            since = b.toString();
        } catch (IOException e) {
            Log.i(Kernel.TAG, "updates: " + e);
        }
        if (since == null || since.isEmpty()) {
            try {
                since = new JSONObject(read("https://api.github.com/repos/" + REPO + "/releases/tags/v" + latest)).getString("body");
            } catch (IOException | JSONException e) {
                Log.i(Kernel.TAG, "updates: " + e);
                return null;
            }
        }
        return plain(since);
    }

    private static final Pattern LINK = Pattern.compile("\\[([^\\]]*)]\\([^)]*\\)");
    private static final Pattern STRONG = Pattern.compile("\\*\\*(.+?)\\*\\*");

    /** The little Markdown our changelog has, for a dialog: headings, lists and strong text. */
    private static CharSequence plain(String markdown) {
        SpannableStringBuilder out = new SpannableStringBuilder();
        // A line that goes on belongs to the one before.
        String text = markdown.replace("\r", "").replaceAll("(?<=[^\n])\n(?! *[-#]|\n) *", " ");
        boolean list = false;
        for (String line : text.split("\n+")) {
            line = LINK.matcher(line).replaceAll("$1").replace("`", "").trim();
            if (line.isEmpty()) continue;
            boolean item = line.startsWith("- ");
            if (line.startsWith("#")) line = "**" + line.replaceFirst("^#+ *", "") + "**";
            if (item) line = "\u2022 " + line.substring(2);
            if (out.length() > 0) out.append(item && list ? "\n" : "\n\n");
            list = item;
            Matcher m = STRONG.matcher(line);
            int at = 0;
            while (m.find()) {
                out.append(single(line.substring(at, m.start())));
                out.append(single(m.group(1)), new StyleSpan(Typeface.BOLD), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                at = m.end();
            }
            out.append(single(line.substring(at)));
        }
        return out;
    }

    private static String single(String s) {
        return s.replaceAll("\\*([^*]+)\\*", "$1");
    }

    static String read(String address) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
        try {
            c.setRequestProperty("User-Agent", "PocketNT");
            c.setConnectTimeout(10000);
            c.setReadTimeout(10000);
            if (c.getResponseCode() != 200) throw new IOException(c.getURL().getHost() + ": " + c.getResponseCode());
            try (InputStream in = c.getInputStream()) {
                ByteArrayOutputStream all = new ByteArrayOutputStream();
                byte[] b = new byte[1 << 14];
                for (int n; all.size() < MOST_NOTES && (n = in.read(b)) > 0; ) all.write(b, 0, n);
                return all.toString("UTF-8");
            }
        } finally {
            c.disconnect();
        }
    }

    private static String latest() {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(PAGE).openConnection();
            c.setInstanceFollowRedirects(false);  // where it leads is the answer
            c.setRequestMethod("HEAD");
            c.setRequestProperty("User-Agent", "PocketNT");
            c.setConnectTimeout(10000);
            c.setReadTimeout(10000);
            c.getResponseCode();
            Matcher m = TAG.matcher(String.valueOf(c.getHeaderField("Location")));
            return m.find() ? m.group(1) : null;
        } catch (IOException e) {
            Log.i(Kernel.TAG, "updates: " + e);
            return null;
        } finally {
            if (c != null) c.disconnect();
        }
    }

    static boolean newer(String a, String b) {
        String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            int d = Integer.compare(number(x, i), number(y, i));
            if (d != 0) return d > 0;
        }
        return false;
    }

    private static int number(String[] parts, int i) {
        try {
            return i < parts.length ? Integer.parseInt(parts[i]) : 0;
        } catch (NumberFormatException e) {
            return 0;
        }
    }
}
