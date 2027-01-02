package com.pocketnt.app;

import android.app.AlertDialog;
import android.accessibilityservice.AccessibilityServiceInfo;
import android.view.accessibility.AccessibilityManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewTreeObserver;

/** Optional companion transport. The main APK declares no accessibility service. */
final class KeyboardAddon {
    private static final String PACKAGE = "com.pocketnt.keyboard";
    private static final String PREF = "keyboard addon capture";
    private static final String PROTOCOL = "com.pocketnt.keyboard.v1";
    private final View view;
    private final Target target;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final android.content.SharedPreferences.OnSharedPreferenceChangeListener preferences = (settings, key) -> {
        if (PREF.equals(key)) main.post(this::update);
    };
    private Connection connection;
    private final ViewTreeObserver.OnWindowFocusChangeListener focus = focused -> update();
    private final ViewTreeObserver.OnGlobalLayoutListener layout = this::update;

    interface Target {
        boolean acceptsAddonKeys();
        boolean addonKey(KeyEvent event);
        void releaseAddonKeys();
    }

    static boolean chosen(Context context) {
        return context.getSharedPreferences("app", Context.MODE_PRIVATE).getBoolean(PREF, true);
    }

    private static boolean compatible(Context context) {
        return context.getPackageManager().checkSignatures(context.getPackageName(), PACKAGE)
                == PackageManager.SIGNATURE_MATCH;
    }

    static boolean active(Context context) {
        if (Build.VERSION.SDK_INT >= 37) return true;
        if (!chosen(context) || !compatible(context)) return false;
        AccessibilityManager manager = context.getSystemService(AccessibilityManager.class);
        for (AccessibilityServiceInfo info : manager.getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)) {
            android.content.pm.ServiceInfo service = info.getResolveInfo().serviceInfo;
            if (PACKAGE.equals(service.packageName) && (PACKAGE + ".KeyboardService").equals(service.name)) return true;
        }
        return false;
    }

    static void show(PanelActivity activity) {
        AlertDialog.Builder dialog = new AlertDialog.Builder(activity).setTitle(R.string.bar_capture_keyboard)
                .setNegativeButton(R.string.cancel, null);
        if (Build.VERSION.SDK_INT >= 37) {
            dialog.setMessage(R.string.keyboard_capture_native).show();
            return;
        }
        dialog.setMessage(R.string.keyboard_addon_about);
        if (compatible(activity)) {
            boolean on = active(activity);
            Runnable open = () -> {
                try {
                    activity.startActivity(new Intent().setComponent(new ComponentName(PACKAGE, PACKAGE + ".MainActivity")));
                } catch (android.content.ActivityNotFoundException | SecurityException ignored) {
                    new AlertDialog.Builder(activity).setMessage(R.string.keyboard_addon_about)
                            .setPositiveButton(android.R.string.ok, null).show();
                }
            };
            dialog.setNeutralButton(R.string.keyboard_addon_open, (d, w) -> open.run());
            dialog.setPositiveButton(on ? R.string.keyboard_capture_disable : R.string.keyboard_capture_enable, (d, w) -> {
                activity.getSharedPreferences("app", Context.MODE_PRIVATE).edit().putBoolean(PREF, !on).apply();
                activity.matchCapture();
                if (!on) open.run();
            });
        }
        dialog.show();
    }

    static void watch(View view) {
        if (Build.VERSION.SDK_INT < 37) new KeyboardAddon(view);
    }

    private KeyboardAddon(View view) {
        this.view = view;
        target = (Target) view;
        view.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            public void onViewAttachedToWindow(View v) {
                v.getContext().getSharedPreferences("app", Context.MODE_PRIVATE)
                        .registerOnSharedPreferenceChangeListener(preferences);
                v.getViewTreeObserver().addOnWindowFocusChangeListener(focus);
                v.getViewTreeObserver().addOnGlobalLayoutListener(layout);
                update();
            }
            public void onViewDetachedFromWindow(View v) {
                v.getContext().getSharedPreferences("app", Context.MODE_PRIVATE)
                        .unregisterOnSharedPreferenceChangeListener(preferences);
                v.getViewTreeObserver().removeOnWindowFocusChangeListener(focus);
                v.getViewTreeObserver().removeOnGlobalLayoutListener(layout);
                disconnect();
            }
        });
    }

    private boolean ready() {
        return chosen(view.getContext()) && view.isAttachedToWindow() && view.isShown() && view.hasWindowFocus()
                && target.acceptsAddonKeys();
    }

    private void update() {
        if (!ready()) { disconnect(); return; }
        if (connection != null) return;
        Context context = view.getContext();
        PackageManager pm = context.getPackageManager();
        try {
            if (!compatible(context)) return;
            Connection next = new Connection(pm.getApplicationInfo(PACKAGE, 0).uid);
            connection = next;
            Intent intent = new Intent().setComponent(new ComponentName(PACKAGE, PACKAGE + ".BridgeService"));
            if (!context.bindService(intent, next, Context.BIND_AUTO_CREATE)) connection = null;
        } catch (PackageManager.NameNotFoundException | SecurityException ignored) {
            connection = null;
        }
    }

    private void disconnect() {
        Connection previous = connection;
        if (previous == null) return;
        connection = null;
        target.releaseAddonKeys();
        view.getContext().unbindService(previous);
    }

    /** A receiver belongs to one binding; queued callbacks cannot enter a later one. */
    private final class Connection implements ServiceConnection {
        final int peerUid;
        Connection(int peerUid) { this.peerUid = peerUid; }

        private final Binder receiver = new Binder() {
            @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
                if (Binder.getCallingUid() != peerUid) throw new SecurityException("Unexpected keyboard sender");
                data.enforceInterface(PROTOCOL);
                if (code != 1 && code != 2) return false;
                KeyEvent event = code == 1 ? KeyEvent.CREATOR.createFromParcel(data) : null;
                long deadline = SystemClock.uptimeMillis() + 100;
                KeyboardDelivery work = new KeyboardDelivery(() -> {
                    if (connection != Connection.this) return false;
                    if (event == null) { target.releaseAddonKeys(); return true; }
                    if (SystemClock.uptimeMillis() > deadline) return false;
                    return ready() && target.addonKey(event);
                });
                main.post(work);
                // A release must still run when a busy UI resumes; only queued keys expire.
                boolean accepted = work.await(100, event != null);
                reply.writeNoException();
                reply.writeInt(accepted ? 1 : 0);
                return true;
            }
        };

        @Override public void onServiceConnected(ComponentName name, IBinder service) {
            if (connection != this) return;
            if (!ready()) { disconnect(); return; }
            Parcel data = Parcel.obtain(), reply = Parcel.obtain();
            try {
                data.writeInterfaceToken(PROTOCOL);
                data.writeStrongBinder(receiver);
                if (!service.transact(1, data, reply, 0)) { disconnect(); return; }
                reply.readException();
            } catch (RemoteException | RuntimeException ignored) { disconnect(); }
            finally { reply.recycle(); data.recycle(); }
        }
        @Override public void onServiceDisconnected(ComponentName name) {
            if (connection == this) target.releaseAddonKeys();
        }
        @Override public void onBindingDied(ComponentName name) {
            if (connection == this) disconnect();
        }
        @Override public void onNullBinding(ComponentName name) {
            if (connection == this) disconnect();
        }
    }
}
