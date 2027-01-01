package com.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.text.InputType;
import android.view.WindowManager;
import android.widget.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.Executors;
import java.util.concurrent.ExecutorService;

final class Nas {
    private static final ExecutorService worker = Executors.newSingleThreadExecutor();
    private static volatile Process active;
    private static volatile boolean busy;
    private static String endpoint;

    // Windows MPR calls the provider in the guest. Keep the SMB session in
    // the app so that closing the wizard does not tear down the drive.
    static synchronized String control(Context context) throws IOException {
        if (endpoint != null) return endpoint;
        Context c = context.getApplicationContext();
        String name = "pnt.nas." + java.util.UUID.randomUUID();
        android.net.LocalServerSocket server = new android.net.LocalServerSocket(name);
        new Thread(() -> {
            for (;;) {
                try (android.net.LocalSocket socket = server.accept()) {
                    if (socket.getPeerCredentials().getUid() != android.os.Process.myUid()) continue;
                    socket.setSoTimeout(5000);
                    DataInputStream in = new DataInputStream(socket.getInputStream());
                    int n = Integer.reverseBytes(in.readInt());
                    if (n < 4 || n > 8192 || (n & 1) != 0) continue;
                    byte[] raw = new byte[n];
                    try {
                        in.readFully(raw);
                        int rc = worker.submit(() -> map(c, raw)).get();
                        new DataOutputStream(socket.getOutputStream()).writeInt(Integer.reverseBytes(rc));
                    } finally {
                        java.util.Arrays.fill(raw, (byte)0);
                    }
                } catch (Exception ignored) {}
            }
        }, "nas-control").start();
        return endpoint = name;
    }

    private static int map(Context c, byte[] raw) throws Exception {
        String[] args = new String(raw, StandardCharsets.UTF_16LE).split("\0", -1);
        String drive = args[0].toUpperCase(java.util.Locale.ROOT);
        if (!drive.matches("[F-Z]:")) return 1200;
        if (raw.length == 4) {
            if (active == null) return 2250;
            stop(c);
            return 0;
        }
        if (active != null) return 85;
        if (args.length != 5 || !args[4].isEmpty()) return 87;
        for (String field : args) if (field.contains("\n") || field.contains("\r")) return 87;
        if (!args[1].startsWith("\\\\")) return 67;
        String[] parts = args[1].substring(2).split("\\\\");
        if (parts.length != 2 || parts[0].isEmpty() || parts[1].isEmpty()) return 67;
        if (args[2].isEmpty()) return 1326;
        String result = connect(c, new String[]{parts[0], parts[1], args[2], args[3]}, drive);
        if (active != null) return 0;
        return result.contains("c000006d") || result.contains("c000006a") ? 1326 : 67;
    }

    private static File helper(Context c) {
        return new File(c.getApplicationInfo().nativeLibraryDir, "libnas.so");
    }

    static boolean available(Context c) { return helper(c).canExecute(); }
    static String root(Context c) { return new File(c.getNoBackupFilesDir(), "nas-y").getAbsolutePath(); }

    private static EditText field(LinearLayout form, String label, boolean secret) {
        EditText e = new EditText(form.getContext());
        e.setHint(label);
        e.setSingleLine();
        e.setSaveEnabled(false);
        e.setInputType(InputType.TYPE_CLASS_TEXT | (secret ? InputType.TYPE_TEXT_VARIATION_PASSWORD :
                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        form.addView(e);
        return e;
    }

    private static void clean(File f) throws IOException {
        if (Files.isSymbolicLink(f.toPath())) {
            Files.delete(f.toPath());
            return;
        }
        if (f.isDirectory()) {
            File[] files = f.listFiles();
            if (files == null) throw new IOException();
            for (File child : files) clean(child);
        }
        Files.deleteIfExists(f.toPath());
    }

    private static void stop(Context c) throws Exception {
        Process p = active;
        active = null;
        if (p != null) {
            p.destroyForcibly();
            p.waitFor();
        }
        Files.deleteIfExists(new File(root(c) + ".sock").toPath());
        Files.deleteIfExists(new File(root(c) + ".map").toPath());
        clean(new File(root(c)));
    }

    static void reset(Context c) {
        Context app = c.getApplicationContext();
        worker.execute(() -> {
            try { stop(app); } catch (Exception ignored) {}
        });
    }

    private static String connect(Context c, String[] input, String drive) throws Exception {
        stop(c);
        if (!new File(root(c)).mkdir()) throw new IOException();
        Process p = new ProcessBuilder(helper(c).getAbsolutePath(), root(c)).start();
        active = p;
        try (OutputStream out = p.getOutputStream()) {
            for (String s : input) out.write((s + "\n").getBytes(StandardCharsets.UTF_8));
        }
        String result = new BufferedReader(new InputStreamReader(p.getInputStream())).readLine();
        if (!"OK".equals(result)) {
            stop(c);
            return c.getString(R.string.nas_failed) + (result == null ? "" : " " + result);
        }
        Files.write(new File(root(c) + ".map").toPath(),
                (drive + "\\\\" + input[0] + "\\" + input[1]).getBytes(StandardCharsets.UTF_8));
        new Thread(() -> {
            try { p.waitFor(); } catch (InterruptedException ignored) { return; }
            worker.execute(() -> {
                if (active == p) try { stop(c); } catch (Exception ignored) {}
            });
        }, "nas-monitor").start();
        return c.getString(R.string.nas_connected);
    }

    static void show(Activity a) {
        if (busy) {
            Toast.makeText(a, a.getString(R.string.nas_busy), Toast.LENGTH_SHORT).show();
            return;
        }
        Context c = a.getApplicationContext();
        boolean online = active != null && active.isAlive();
        LinearLayout form = new LinearLayout(a);
        form.setOrientation(LinearLayout.VERTICAL);
        int pad = (int)(20 * a.getResources().getDisplayMetrics().density);
        form.setPadding(pad, 0, pad, 0);
        EditText path = field(form, c.getString(R.string.nas_path), false);
        EditText user = field(form, c.getString(R.string.nas_user), false);
        EditText password = field(form, c.getString(R.string.nas_password), true);
        ScrollView scroll = new ScrollView(a);
        scroll.addView(form);
        AlertDialog.Builder builder = new AlertDialog.Builder(a).setTitle(c.getString(R.string.nas_title))
                .setMessage(online ? c.getString(R.string.nas_close) :
                        c.getString(R.string.nas_info))
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(online ? c.getString(R.string.nas_disconnect) : c.getString(R.string.nas_connect), null);
        if (!online) builder.setView(scroll);
        AlertDialog dialog = builder.create();
        dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String[] parts = path.getText().toString().trim().replace('\\', '/').replaceFirst("^/+", "").split("/");
            if (!online && (parts.length != 2 || parts[0].isEmpty() || parts[1].isEmpty() || user.length() == 0)) {
                path.setError(c.getString(R.string.nas_required));
                return;
            }
            String[] fields = online ? null : new String[]{parts[0], parts[1], user.getText().toString(), password.getText().toString()};
            if (fields != null) for (String s : fields) if (s.contains("\n") || s.contains("\r") || s.contains("\0")) {
                path.setError(c.getString(R.string.nas_invalid));
                return;
            }
            password.setText("");
            busy = true;
            dialog.dismiss();
            if (!online) Toast.makeText(a, c.getString(R.string.nas_connecting), Toast.LENGTH_SHORT).show();
            worker.execute(() -> {
                String text;
                try {
                    if (online) { stop(c); text = c.getString(R.string.nas_disconnected); }
                    else text = connect(c, fields, "Y:");
                } catch (Exception e) {
                    try { stop(c); } catch (Exception ignored) {}
                    text = c.getString(R.string.nas_error);
                }
                busy = false;
                String message = text;
                a.runOnUiThread(() -> Toast.makeText(c, message, Toast.LENGTH_LONG).show());
            });
        });
    }
}
