package com.pocketnt.app;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.provider.Settings;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

import java.util.HashSet;
import java.util.Set;

/**
 * Notifications both ways.
 *
 * B — a Windows balloon, from the shell's "note" verb, posted here as one of ours ("Windows notifications"):
 *     "send\t<id>\t<source>\t<title>\t<text>", "drop\t<id|*>".
 * A — the phone's notifications in Windows, off unless the user turns it on: a listener sends
 *     "+\t<key>\t<post_time>\t<flags>\t<package>\t<app>\t<title>\t<text>", "-\t<key>", "!" (clear all);
 *     the shell asks back "open\t<key>", "dismiss\t<key|*>".
 */
final class PhoneNotes {
    static final String PREF_TO_PHONE = "windows_notifications_on_the_phone";
    static final String PREF_TO_WINDOWS = "phone_notes_to_windows";
    private static final String CHANNEL = "windows_notifications";
    private static final int BASE = 1000;  // ids above the service's own (1..3)

    private final Context app;
    private final NotificationManager manager;
    private final PendingIntent open;
    private static final Set<Integer> shown = new HashSet<>();

    PhoneNotes(Context app) {
        this.app = app;
        manager = app.getSystemService(NotificationManager.class);
        open = PendingIntent.getActivity(app, 0, new Intent(app, MainActivity.class).setAction(Intent.ACTION_MAIN), PendingIntent.FLAG_IMMUTABLE);
    }

    // ---- B: Windows notifications on the phone --------------------------------------------------

    boolean on() {
        return app.getSharedPreferences("app", Context.MODE_PRIVATE).getBoolean(PREF_TO_PHONE, true);
    }

    static void dropShown(Context c) {
        new PhoneNotes(c).off();
    }

    /** Called when the switch goes off: anything shown from Windows goes away too. */
    void off() {
        for (int id : shown) manager.cancel(id);
        shown.clear();
    }

    /** A line from the shell, through the kernel and Link. */
    void fromShell(String what) {
        String[] f = what.split("\t", -1);
        if (f.length == 0) return;
        switch (f[0]) {
            case "drop": drop(f); return;
            case "send": send(f); return;
            case "open": open(f); return;
            case "dismiss": dismiss(f); return;
        }
    }

    private void drop(String[] f) {
        if (f.length < 2) return;
        if (f[1].equals("*")) {
            off();
        } else {
            try {
                final int id = BASE + Integer.parseInt(f[1].trim());
                manager.cancel(id);
                shown.remove(id);
            } catch (NumberFormatException ignored) {
            }
        }
    }

    private void send(String[] f) {
        if (f.length < 5 || !on()) return;
        final int n;
        try {
            n = BASE + Integer.parseInt(f[1].trim());
        } catch (NumberFormatException e) {
            return;
        }
        final String source = f[2].isEmpty() ? app.getString(R.string.app_name) : f[2];
        final String title = f[3], text = f[4];
        NotificationChannel ch = new NotificationChannel(CHANNEL, app.getString(R.string.windows_notifications), NotificationManager.IMPORTANCE_DEFAULT);
        manager.createNotificationChannel(ch);
        final String body = text.isEmpty() ? title : (title.isEmpty() ? text : title + "\n" + text);
        Notification note = new Notification.Builder(app, CHANNEL)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(source)
                .setContentText(title.isEmpty() ? text : title)
                .setStyle(new Notification.BigTextStyle().bigText(body))
                .setContentIntent(open)
                .setAutoCancel(true)
                .build();
        manager.notify(n, note);
        shown.add(n);
    }

    // ---- A: the phone's notifications in Windows ------------------------------------------------

    static boolean toWindows(Context c) {
        return c.getSharedPreferences("app", Context.MODE_PRIVATE).getBoolean(PREF_TO_WINDOWS, false);
    }

    static boolean accessGranted(Context c) {
        String s = Settings.Secure.getString(c.getContentResolver(), "enabled_notification_listeners");
        return s != null && s.contains(c.getPackageName());
    }

    static void askAccess(Context c) {
        try {
            c.startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (RuntimeException ignored) {
        }
    }

    static void setToWindows(Context c, boolean on) {
        c.getSharedPreferences("app", Context.MODE_PRIVATE).edit().putBoolean(PREF_TO_WINDOWS, on).apply();
        if (on) askAccess(c);
        else NotificationListenerService.requestRebind(new ComponentName(c, PhoneNotesListener.class));
    }

    /** The active keys, so a removed one is known even when the notification is gone already. */
    private static final Set<String> sent = new HashSet<>();

    static void snapshot(Context c, StatusBarNotification[] active) {
        if (!toWindows(c)) return;
        Link link = Session.get(c).link();
        if (link == null) return;
        link.phoneNote("!");
        sent.clear();
        if (active != null)
            for (StatusBarNotification sbn : active) {
                String line = lineOf(c, sbn);
                if (line != null) {
                    sent.add(sbn.getKey());
                    link.phoneNote(line);
                }
            }
    }

    static void posted(Context c, StatusBarNotification sbn) {
        if (!toWindows(c)) return;
        Link link = Session.get(c).link();
        String line = lineOf(c, sbn);
        if (link == null || line == null) return;
        sent.add(sbn.getKey());
        link.phoneNote(line);
    }

    static void removed(Context c, StatusBarNotification sbn) {
        if (!toWindows(c) || !sent.remove(sbn.getKey())) return;
        Link link = Session.get(c).link();
        if (link != null) link.phoneNote("-\t" + esc(sbn.getKey()));
    }

    /** "+\t<key>\t<post_time>\t<flags>\t<package>\t<app>\t<title>\t<text>", or null when not one to show. */
    private static String lineOf(Context c, StatusBarNotification sbn) {
        if (sbn == null || sbn.getPackageName().equals(c.getPackageName()) || sbn.getPackageName().startsWith("com.pocketnt.app.")) return null;
        Notification n = sbn.getNotification();
        if (n == null || (n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return null;
        Bundle x = n.extras;
        String title = str(x.getCharSequence(Notification.EXTRA_TITLE));
        String text = str(x.getCharSequence(Notification.EXTRA_BIG_TEXT));
        if (text.isEmpty()) text = str(x.getCharSequence(Notification.EXTRA_TEXT));
        if (title.isEmpty() && text.isEmpty()) return null;
        String appName = "";
        try {
            PackageManager pm = c.getPackageManager();
            appName = String.valueOf(pm.getApplicationLabel(pm.getApplicationInfo(sbn.getPackageName(), 0)));
        } catch (PackageManager.NameNotFoundException ignored) {
        }
        int flags = 0;
        if ((n.flags & Notification.FLAG_ONGOING_EVENT) != 0) flags |= 1;
        if ((n.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0 || "silent".equals(n.getGroup())) flags |= 2;
        if (n.actions != null && n.actions.length > 0) flags |= 4;
        String key = sbn.getKey();
        if (key.length() > 159) key = key.substring(0, 159);
        return "+\t" + esc(key) + "\t" + (sbn.getPostTime() / 1000) + "\t" + flags + "\t" + esc(sbn.getPackageName()) + "\t"
                + esc(appName) + "\t" + esc(title) + "\t" + esc(text);
    }

    private static String str(CharSequence cs) {
        return cs == null ? "" : cs.toString().replace('\r', ' ').replace('\n', ' ').trim();
    }

    private static String esc(String s) {
        return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n");
    }

    private void open(String[] f) {
        if (f.length < 2) return;
        StatusBarNotification[] active = PhoneNotesListener.active();
        if (active == null) return;
        for (StatusBarNotification sbn : active) {
            if (sbn.getKey().equals(f[1]) || sbn.getKey().startsWith(f[1])) {
                // Android 14+ blocks a notification's own PendingIntent started from another app
                // (background activity launch, the creator has not opted in). The app's launcher intent is ours to start.
                Intent launch = app.getPackageManager().getLaunchIntentForPackage(sbn.getPackageName());
                if (launch != null) {
                    launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    try {
                        Activity a = Session.get(app).visible();
                        if (a != null) a.startActivity(launch);
                        else app.startActivity(launch);
                        return;
                    } catch (RuntimeException ignored) {
                    }
                }
                PendingIntent p = sbn.getNotification().contentIntent;
                try {
                    if (p != null) p.send();
                } catch (PendingIntent.CanceledException ignored) {
                }
                return;
            }
        }
    }

    private void dismiss(String[] f) {
        if (f.length < 2) return;
        if (f[1].equals("*")) {
            StatusBarNotification[] active = PhoneNotesListener.active();
            if (active != null)
                for (StatusBarNotification sbn : active)
                    if (!sbn.getPackageName().equals(app.getPackageName())) PhoneNotesListener.cancel(sbn.getKey());
            return;
        }
        PhoneNotesListener.cancel(f[1]);
    }
}
