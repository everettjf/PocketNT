package com.pocketnt.keyboard;

import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.Process;
import android.os.RemoteException;
import android.view.KeyEvent;
import java.util.Arrays;

/** Same-signature IPC only; there is no broadcast receiver or network transport. */
public final class BridgeService extends Service {
    static final String PROTOCOL = "com.pocketnt.keyboard.v1";
    private static IBinder client;
    private static IBinder.DeathRecipient death;

    static synchronized void clear() {
        if (client != null && death != null) client.unlinkToDeath(death, 0);
        client = null;
        death = null;
        KeyboardService.reset();
    }

    static boolean send(KeyEvent event) {
        IBinder receiver;
        synchronized (BridgeService.class) { receiver = client; }
        if (receiver == null) return false;
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(PROTOCOL);
            if (event != null) event.writeToParcel(data, 0);
            if (!receiver.transact(event == null ? 2 : 1, data, reply, 0)) return false;
            reply.readException();
            return reply.readInt() != 0;
        } catch (RemoteException | RuntimeException ignored) { return false; }
        finally { reply.recycle(); data.recycle(); }
    }

    private final Binder binder = new Binder() {
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
            String[] packages = getPackageManager().getPackagesForUid(Binder.getCallingUid());
            if (packages == null || !Arrays.asList(packages).contains("com.pocketnt.app")
                    || getPackageManager().checkSignatures(Binder.getCallingUid(), Process.myUid())
                        != PackageManager.SIGNATURE_MATCH)
                throw new SecurityException("Only PocketNT may receive captured keys");
            data.enforceInterface(PROTOCOL);
            if (code != 1) return false;
            IBinder next = data.readStrongBinder();
            if (next == null) throw new IllegalArgumentException("Missing receiver");
            synchronized (BridgeService.class) {
                clear();
                client = next;
                death = () -> {
                    synchronized (BridgeService.class) { if (client == next) clear(); }
                };
                try { next.linkToDeath(death, 0); }
                catch (RemoteException error) { clear(); throw error; }
            }
            reply.writeNoException();
            return true;
        }
    };

    @Override public IBinder onBind(Intent intent) { return binder; }
    @Override public boolean onUnbind(Intent intent) { clear(); return false; }
    @Override public void onDestroy() { clear(); super.onDestroy(); }
}
