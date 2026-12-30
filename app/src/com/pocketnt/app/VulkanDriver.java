package com.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Manages optional custom Vulkan drivers (AdrenoTools .zip packages such as Mesa Turnip,
 * or bare ELF64 AArch64 .so ICD libraries) stored read-only in app-private storage.
 */
final class VulkanDriver {
    static final int PICK_DRIVER_REQUEST = 4812;

    private static final String PREF_SELECTED = "vk driver selected";
    private static final String PREF_FALLBACK_NOTE = "vk driver fallback note";
    private static final String DIR_NAME = "gpu-drivers";
    private static final int MAX_ENTRIES = 256;
    private static final long MAX_ZIP_BYTES = 160L << 20;
    private static final long MAX_SO_BYTES = 128L << 20;
    private static final int MAX_META_BYTES = 64 << 10;

    static final class Entry {
        final String id;
        final String name;
        final String version;
        final String libraryName;
        final File soFile;
        final File dir;

        Entry(String id, String name, String version, String libraryName, File dir, File soFile) {
            this.id = id;
            this.name = name;
            this.version = version;
            this.libraryName = libraryName;
            this.dir = dir;
            this.soFile = soFile;
        }

        String displayName() {
            if (version != null && !version.isEmpty() && !name.contains(version)) {
                return name + " (" + version + ")";
            }
            return name;
        }
    }

    private VulkanDriver() { }

    private static SharedPreferences prefs(Context ctx) {
        return ctx.getSharedPreferences("app", Context.MODE_PRIVATE);
    }

    private static File baseDir(Context ctx) {
        return new File(ctx.getFilesDir(), DIR_NAME);
    }

    static Entry selected(Context ctx) {
        String id = prefs(ctx).getString(PREF_SELECTED, "");
        if (id == null || id.isEmpty()) return null;
        for (Entry e : list(ctx)) {
            if (e.id.equals(id)) return e;
        }
        return null;
    }

    static void select(Context ctx, String id) {
        prefs(ctx).edit().putString(PREF_SELECTED, id == null ? "" : id).remove(PREF_FALLBACK_NOTE).commit();
    }

    static String selectedLabel(Context ctx) {
        Entry e = selected(ctx);
        return e == null ? ctx.getString(R.string.vk_driver_system) : e.displayName();
    }

    static String selectedPath(Context ctx) {
        Entry e = selected(ctx);
        return e == null ? "" : e.soFile.getAbsolutePath();
    }

    static String selectedFingerprint(Context ctx) {
        Entry e = selected(ctx);
        if (e == null) return "system";
        return "custom:" + e.id + ":" + e.soFile.length() + ":" + e.soFile.lastModified();
    }

    static String pipelineCacheSuffix(Context ctx) {
        Entry e = selected(ctx);
        if (e == null) return "";
        return "." + e.id.replaceAll("[^A-Za-z0-9._-]", "_");
    }

    static void recordFallback(Context ctx, String label) {
        prefs(ctx).edit().putString(PREF_FALLBACK_NOTE, label == null ? "" : label).apply();
    }

    static String consumeFallbackNote(Context ctx) {
        SharedPreferences p = prefs(ctx);
        String v = p.getString(PREF_FALLBACK_NOTE, "");
        if (v != null && !v.isEmpty()) {
            p.edit().remove(PREF_FALLBACK_NOTE).apply();
            return v;
        }
        return "";
    }

    static List<Entry> list(Context ctx) {
        File dir = baseDir(ctx);
        File[] kids = dir.listFiles();
        if (kids == null) return Collections.emptyList();
        List<Entry> out = new ArrayList<>();
        for (File k : kids) {
            if (!k.isDirectory() || k.getName().startsWith(".")) continue;
            Entry e = readEntry(k);
            if (e != null) out.add(e);
        }
        out.sort(Comparator.comparing(Entry::displayName, String.CASE_INSENSITIVE_ORDER));
        return out;
    }

    private static Entry readEntry(File dir) {
        File info = new File(dir, "driver.info");
        if (!info.isFile()) return null;
        try {
            String[] lines = new String(Files.readAllBytes(info.toPath()), StandardCharsets.UTF_8).split("\n", -1);
            if (lines.length < 3) return null;
            String name = lines[0].trim();
            String ver = lines[1].trim();
            String lib = lines[2].trim();
            if (lib.isEmpty() || lib.contains("/") || lib.contains("\\") || lib.contains("..")) return null;
            File so = new File(dir, lib);
            if (!so.isFile() || !isElf64Arm64(so)) return null;
            return new Entry(dir.getName(), name.isEmpty() ? lib : name, ver, lib, dir, so);
        } catch (IOException ignored) {
            return null;
        }
    }

    static void show(Activity a, Runnable onChanged) {
        List<Entry> installed = list(a);
        Entry active = selected(a);
        List<CharSequence> items = new ArrayList<>();
        List<Runnable> actions = new ArrayList<>();

        String sysLabel = a.getString(R.string.vk_driver_system) + (active == null ? " ✓" : "");
        items.add(sysLabel);
        actions.add(() -> {
            select(a, "");
            Gpu.resetCache(a);
            Toast.makeText(a, a.getString(R.string.vk_driver_selected, a.getString(R.string.vk_driver_system)), Toast.LENGTH_LONG).show();
            if (onChanged != null) onChanged.run();
        });

        for (Entry e : installed) {
            boolean isActive = active != null && active.id.equals(e.id);
            items.add(e.displayName() + (isActive ? " ✓" : ""));
            actions.add(() -> {
                select(a, e.id);
                Gpu.resetCache(a);
                Toast.makeText(a, a.getString(R.string.vk_driver_selected, e.displayName()), Toast.LENGTH_LONG).show();
                if (onChanged != null) onChanged.run();
            });
        }

        items.add("+ " + a.getString(R.string.vk_driver_import));
        actions.add(() -> {
            Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                    "application/zip", "application/x-zip-compressed", "application/octet-stream", "*/*"
            });
            try {
                a.startActivityForResult(pick, PICK_DRIVER_REQUEST);
            } catch (Exception ex) {
                Toast.makeText(a, a.getString(R.string.vk_driver_import_failed, ex.getMessage()), Toast.LENGTH_LONG).show();
            }
        });

        if (!installed.isEmpty()) {
            items.add(a.getString(R.string.vk_driver_remove));
            actions.add(() -> showRemoveDialog(a, installed, onChanged));
        }

        new AlertDialog.Builder(a)
                .setTitle(R.string.vk_driver_title)
                .setItems(items.toArray(new CharSequence[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton(R.string.close, null)
                .show();
    }

    private static void showRemoveDialog(Activity a, List<Entry> installed, Runnable onChanged) {
        String[] names = new String[installed.size()];
        for (int i = 0; i < installed.size(); i++) names[i] = installed.get(i).displayName();
        new AlertDialog.Builder(a)
                .setTitle(R.string.vk_driver_remove)
                .setItems(names, (d, which) -> {
                    Entry e = installed.get(which);
                    Entry cur = selected(a);
                    if (cur != null && cur.id.equals(e.id)) {
                        select(a, "");
                        Gpu.resetCache(a);
                    }
                    Kernel.deleteTree(e.dir);
                    Toast.makeText(a, a.getString(R.string.vk_driver_removed, e.displayName()), Toast.LENGTH_SHORT).show();
                    if (onChanged != null) onChanged.run();
                })
                .setNegativeButton(R.string.close, null)
                .show();
    }

    static void handlePickResult(Activity a, int resultCode, Intent data, Runnable onChanged) {
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        new Thread(() -> {
            try {
                Entry imported = importFromUri(a, uri);
                select(a, imported.id);
                Gpu.resetCache(a);
                a.runOnUiThread(() -> {
                    Toast.makeText(a, a.getString(R.string.vk_driver_imported, imported.displayName()), Toast.LENGTH_LONG).show();
                    if (onChanged != null) onChanged.run();
                });
            } catch (Exception ex) {
                a.runOnUiThread(() -> Toast.makeText(
                        a, a.getString(R.string.vk_driver_import_failed, ex.getMessage()), Toast.LENGTH_LONG).show());
            }
        }, "pocketnt-vk-import").start();
    }

    private static Entry importFromUri(Context ctx, Uri uri) throws IOException {
        String fileName = queryFileName(ctx, uri);
        File base = baseDir(ctx);
        if (!base.isDirectory() && !base.mkdirs()) throw new IOException("mkdir " + base);
        File stage = new File(base, ".stage-" + System.nanoTime());
        if (!stage.mkdirs()) throw new IOException("mkdir " + stage);
        try {
            File raw = new File(stage, "input.bin");
            long copied = copyUriToFile(ctx, uri, raw, MAX_ZIP_BYTES);
            if (copied < 16) throw new IOException("file is too small");

            String metaName = "";
            String metaVer = "";
            String libName = "";
            File finalSo = null;

            if (isZip(raw)) {
                String metaJson = null;
                List<String> soEntries = new ArrayList<>();
                try (ZipInputStream zis = new ZipInputStream(new FileInputStream(raw))) {
                    int count = 0;
                    ZipEntry ze;
                    while ((ze = zis.getNextEntry()) != null) {
                        if (++count > MAX_ENTRIES) throw new IOException("archive has too many entries");
                        if (ze.isDirectory()) continue;
                        String n = ze.getName().replace('\\', '/');
                        if (!safeZipEntryName(n)) throw new IOException("unsafe archive path: " + n);
                        String leaf = n.substring(n.lastIndexOf('/') + 1);
                        if (leaf.equalsIgnoreCase("meta.json")) {
                            metaJson = new String(readBounded(zis, MAX_META_BYTES), StandardCharsets.UTF_8);
                        } else if (leaf.toLowerCase(Locale.ROOT).endsWith(".so")) {
                            soEntries.add(n);
                        }
                    }
                }
                if (metaJson != null) {
                    metaName = jsonString(metaJson, "name");
                    metaVer = jsonString(metaJson, "driverVersion");
                    libName = jsonString(metaJson, "libraryName");
                }
                String wantedEntry = null;
                if (!libName.isEmpty()) {
                    for (String s : soEntries) {
                        String leaf = s.substring(s.lastIndexOf('/') + 1);
                        if (s.equals(libName) || leaf.equals(libName)) {
                            wantedEntry = s;
                            libName = leaf;
                            break;
                        }
                    }
                } else if (soEntries.size() == 1) {
                    wantedEntry = soEntries.get(0);
                    libName = wantedEntry.substring(wantedEntry.lastIndexOf('/') + 1);
                }
                if (wantedEntry == null || libName.isEmpty()) {
                    throw new IOException("no matching .so driver found in archive");
                }
                finalSo = new File(stage, libName);
                boolean extracted = false;
                try (ZipInputStream zis = new ZipInputStream(new FileInputStream(raw))) {
                    ZipEntry ze;
                    while ((ze = zis.getNextEntry()) != null) {
                        if (ze.isDirectory()) continue;
                        String n = ze.getName().replace('\\', '/');
                        if (n.equals(wantedEntry)) {
                            copyStreamToFile(zis, finalSo, MAX_SO_BYTES);
                            extracted = true;
                            break;
                        }
                    }
                }
                if (!extracted) throw new IOException("failed to extract " + wantedEntry);
            } else if (isElf64Arm64(raw)) {
                libName = sanitizeSoName(fileName);
                finalSo = new File(stage, libName);
                if (!raw.renameTo(finalSo)) throw new IOException("rename " + libName);
            } else {
                throw new IOException("expected an AdrenoTools .zip or ARM64 ELF .so");
            }

            if (finalSo == null || !isElf64Arm64(finalSo)) {
                throw new IOException("driver library is not a valid 64-bit ARM64 ELF .so");
            }
            raw.delete();

            if (metaName.isEmpty()) {
                metaName = stripExt(fileName.isEmpty() ? libName : fileName);
            }
            // Android 10+ requires non-writable files or safe read-only permissions for dynamic loading.
            finalSo.setWritable(false, false);
            finalSo.setReadable(true, false);

            String id = slug(metaName + (metaVer.isEmpty() ? "" : "-" + metaVer)) + "-" + (System.currentTimeMillis() % 100000);
            File target = new File(base, id);
            if (target.exists()) Kernel.deleteTree(target);
            String info = metaName.replace('\n', ' ') + "\n" + metaVer.replace('\n', ' ') + "\n" + libName + "\n";
            Files.write(new File(stage, "driver.info").toPath(), info.getBytes(StandardCharsets.UTF_8));
            if (!stage.renameTo(target)) throw new IOException("rename " + target);
            File movedSo = new File(target, libName);
            movedSo.setWritable(false, false);
            movedSo.setReadable(true, false);
            return new Entry(id, metaName, metaVer, libName, target, movedSo);
        } catch (IOException | RuntimeException e) {
            Kernel.deleteTree(stage);
            throw e;
        }
    }

    private static String queryFileName(Context ctx, Uri uri) {
        try (Cursor c = ctx.getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                String n = c.getString(0);
                if (n != null && !n.trim().isEmpty()) return n.trim();
            }
        } catch (Exception ignored) { }
        String last = uri.getLastPathSegment();
        if (last == null) return "driver.so";
        int slash = last.lastIndexOf('/');
        return slash >= 0 ? last.substring(slash + 1) : last;
    }

    private static long copyUriToFile(Context ctx, Uri uri, File dst, long maxBytes) throws IOException {
        try (InputStream in = ctx.getContentResolver().openInputStream(uri)) {
            if (in == null) throw new IOException("cannot open selected file");
            return copyStreamToFile(in, dst, maxBytes);
        }
    }

    private static long copyStreamToFile(InputStream in, File dst, long maxBytes) throws IOException {
        long total = 0;
        byte[] buf = new byte[1 << 16];
        try (FileOutputStream out = new FileOutputStream(dst)) {
            for (int n; (n = in.read(buf)) > 0; ) {
                total += n;
                if (total > maxBytes) throw new IOException("file exceeds size limit");
                out.write(buf, 0, n);
            }
        }
        return total;
    }

    private static byte[] readBounded(InputStream in, int maxBytes) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int total = 0;
        for (int n; (n = in.read(buf)) > 0; ) {
            total += n;
            if (total > maxBytes) throw new IOException("meta.json is too large");
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    private static boolean safeZipEntryName(String name) {
        if (name.isEmpty() || name.startsWith("/") || name.contains(":")) return false;
        for (String part : name.split("/")) {
            if (part.equals("..")) return false;
        }
        return true;
    }

    private static boolean isZip(File f) throws IOException {
        byte[] h = new byte[4];
        try (FileInputStream in = new FileInputStream(f)) {
            if (in.read(h) < 4) return false;
        }
        return h[0] == 'P' && h[1] == 'K' && (h[2] == 3 || h[2] == 5 || h[2] == 7);
    }

    private static boolean isElf64Arm64(File f) {
        byte[] h = new byte[20];
        try (FileInputStream in = new FileInputStream(f)) {
            if (in.read(h) < 20) return false;
        } catch (IOException e) {
            return false;
        }
        int eMachine = (h[18] & 0xFF) | ((h[19] & 0xFF) << 8);
        return h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F'
                && h[4] == 2 /* ELFCLASS64 */ && h[5] == 1 /* ELFDATA2LSB */ && eMachine == 183 /* EM_AARCH64 */;
    }

    private static String jsonString(String json, String key) {
        Pattern p = Pattern.compile("\"" + Pattern.quote(key) + "\"\\s*:\\s*\"((?:\\\\.|[^\"\\\\])*)\"");
        Matcher m = p.matcher(json);
        if (!m.find()) return "";
        return m.group(1).replace("\\/", "/").replace("\\\"", "\"").replace("\\\\", "\\").trim();
    }

    private static String sanitizeSoName(String name) {
        String base = name.replace('\\', '/');
        base = base.substring(base.lastIndexOf('/') + 1).replaceAll("[^A-Za-z0-9._-]", "_");
        if (!base.toLowerCase(Locale.ROOT).endsWith(".so")) base += ".so";
        if (base.isEmpty() || base.startsWith(".")) base = "custom_driver.so";
        return base;
    }

    private static String stripExt(String name) {
        String s = name.replace('\\', '/');
        s = s.substring(s.lastIndexOf('/') + 1);
        int dot = s.lastIndexOf('.');
        return dot > 0 ? s.substring(0, dot) : s;
    }

    private static String slug(String s) {
        String out = s.toLowerCase(Locale.ROOT).replaceAll("[^a-z0-9]+", "-").replaceAll("^-+|-+$", "");
        if (out.isEmpty()) return "driver";
        return out.length() > 32 ? out.substring(0, 32) : out;
    }
}
