package com.pocketnt.app;

import java.util.concurrent.Callable;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Cancel a queued key on timeout, but acknowledge a delivery that has already run. */
final class KeyboardDelivery implements Runnable {
    private final Callable<Boolean> action;
    private final CountDownLatch done = new CountDownLatch(1);
    private boolean cancelled;
    private boolean accepted;
    private boolean complete;

    KeyboardDelivery(Callable<Boolean> action) { this.action = action; }

    @Override public synchronized void run() {
        if (cancelled || complete) return;
        try { accepted = action.call(); }
        catch (Exception ignored) { accepted = false; }
        finally { complete = true; done.countDown(); }
    }

    boolean await(long timeoutMillis) {
        return await(timeoutMillis, true);
    }

    boolean await(long timeoutMillis, boolean cancelQueued) {
        boolean interrupted = false;
        try { done.await(timeoutMillis, TimeUnit.MILLISECONDS); }
        catch (InterruptedException ignored) { interrupted = true; }
        synchronized (this) {
            // If run() started before the timeout, its result owns the event.
            // Otherwise cancellation prevents a late UI task from delivering it.
            if (!complete && cancelQueued) cancelled = true;
            if (interrupted) Thread.currentThread().interrupt();
            return accepted;
        }
    }
}
