package com.pocketnt.keyboard;

import android.accessibilityservice.AccessibilityService;
import android.content.Intent;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityEvent;
import java.util.HashMap;
import java.util.Map;

/** User-enabled physical key filter; it never requests screen content. */
public final class KeyboardService extends AccessibilityService {
    private static KeyboardService current;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Map<Long, Press> pressed = new HashMap<>();

    private final class Press {
        KeyEvent down;
        int repeats;
        boolean active = true;
        final Runnable repeat = this::repeat;
        Press(KeyEvent event) {
            down = new KeyEvent(event);
            if (!KeyEvent.isModifierKey(event.getKeyCode()))
                main.postDelayed(repeat, ViewConfiguration.getKeyRepeatTimeout());
        }
        void repeat() {
            if (!active) return;
            if (!BridgeService.send(KeyEvent.changeTimeRepeat(down, SystemClock.uptimeMillis(), ++repeats))) {
                release();
                return;
            }
            main.postDelayed(repeat, ViewConfiguration.getKeyRepeatDelay());
        }
        void stop() { active = false; main.removeCallbacks(repeat); }
    }

    static void reset() {
        new Handler(Looper.getMainLooper()).post(() -> { if (current != null) current.release(); });
    }
    static void disable() { if (current != null) current.disableSelf(); }

    private void release() {
        for (Press press : pressed.values()) press.stop();
        // Retain consumed presses until key-up so Android does not receive orphan releases.
        BridgeService.send(null);
    }

    @Override protected void onServiceConnected() { current = this; }
    private void updateModifiers(KeyEvent event) {
        for (Press press : pressed.values()) {
            KeyEvent down = press.down;
            if (down.getDeviceId() == event.getDeviceId())
                press.down = new KeyEvent(down.getDownTime(), down.getEventTime(), down.getAction(),
                        down.getKeyCode(), down.getRepeatCount(), event.getMetaState(),
                        down.getDeviceId(), down.getScanCode(), down.getFlags(), down.getSource());
        }
    }
    @Override protected boolean onKeyEvent(KeyEvent event) {
        long key = ((long) event.getDeviceId() << 32) | (event.getKeyCode() & 0xffffffffL);
        Press previous = pressed.get(key);
        if (previous != null) {
            updateModifiers(event);
            // The timer owns repeats; some keyboards also send repeated downs.
            if (event.getAction() == KeyEvent.ACTION_DOWN) return true;
            if (previous.active && !BridgeService.send(event)) release();
            if (event.getAction() == KeyEvent.ACTION_UP) { previous.stop(); pressed.remove(key); }
            return true;
        }
        InputDevice device = event.getDevice();
        if (Build.VERSION.SDK_INT >= 37 || event.getAction() != KeyEvent.ACTION_DOWN
                || device == null || device.isVirtual()
                || device.getKeyboardType() != InputDevice.KEYBOARD_TYPE_ALPHABETIC) return false;
        updateModifiers(event);
        if (!BridgeService.send(event)) return false;
        pressed.put(key, new Press(event));
        return true;
    }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) { }
    @Override public void onInterrupt() { release(); }
    @Override public boolean onUnbind(Intent intent) {
        release(); pressed.clear(); if (current == this) current = null;
        return super.onUnbind(intent);
    }
    @Override public void onDestroy() {
        release(); pressed.clear(); if (current == this) current = null;
        super.onDestroy();
    }
}
