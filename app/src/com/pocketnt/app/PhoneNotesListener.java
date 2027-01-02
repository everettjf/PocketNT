package com.pocketnt.app;

import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

/** The phone's notifications for Windows. Sends nothing while the switch is off. */
public final class PhoneNotesListener extends NotificationListenerService {
    private static volatile PhoneNotesListener connected;

    @Override
    public void onListenerConnected() {
        connected = this;
        if (PhoneNotes.toWindows(this)) PhoneNotes.snapshot(this, getActiveNotifications());
    }

    @Override
    public void onListenerDisconnected() {
        if (connected == this) connected = null;
    }

    @Override
    public void onNotificationPosted(StatusBarNotification sbn) {
        connected = this;
        PhoneNotes.posted(this, sbn);
    }

    @Override
    public void onNotificationRemoved(StatusBarNotification sbn) {
        PhoneNotes.removed(this, sbn);
    }

    static StatusBarNotification[] active() {
        PhoneNotesListener s = connected;
        try {
            return s == null ? null : s.getActiveNotifications();
        } catch (RuntimeException e) {
            return null;
        }
    }

    static void cancel(String key) {
        PhoneNotesListener s = connected;
        if (s == null) return;
        try {
            s.cancelNotification(key);
        } catch (RuntimeException ignored) {
        }
    }
}
