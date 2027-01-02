package com.pocketnt.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;

import java.util.HashSet;
import java.util.Set;

/**
 * The Windows notifications that the shell sends on, each posted here as one of ours
 * ("Windows notifications") so the phone shows them too. The shell's "note" verb carries them:
 * "send\u0009<id>\u0009<source>\u0009<title>\u0009<text>" and "drop\u0009<id|*>".
 */
final class PhoneNotes {
    private static final String CHANNEL = "windows_notifications";
    private static final int BASE = 1000;  // ids above the service's own (1..3)
    private static final String PREF = "windows_notifications_on_the_phone";

    private final Context app;
    private final NotificationManager manager;
    private final PendingIntent open;
    private final Set<Integer> shown = new HashSet<>();

    PhoneNotes(Context app) {
        this.app = app;
        manager = app.getSystemService(NotificationManager.class);
        open = PendingIntent.getActivity(app, 0, new Intent(app, MainActivity.class).setAction(Intent.ACTION_MAIN), PendingIntent.FLAG_IMMUTABLE);
    }

    boolean on() {
        SharedPreferences p = app.getSharedPreferences("app", Context.MODE_PRIVATE);
        return p.getBoolean(PREF, true);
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
        if (f[0].equals("drop")) {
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
            return;
        }
        if (!f[0].equals("send") || f.length < 5) return;
        if (!on()) return;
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
}
