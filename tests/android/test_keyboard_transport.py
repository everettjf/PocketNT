#!/usr/bin/env python3
"""Exercise the production Binder endpoints and delivery cancellation on the host.

Stubs model parcels, identities and UI scheduling, not Android's security policy.
"""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
files = {
    "android/os/RemoteException.java": "package android.os; public class RemoteException extends Exception {}",
    "android/os/IBinder.java": """package android.os;
public interface IBinder {
 interface DeathRecipient {void binderDied();}
 boolean transact(int c,Parcel d,Parcel r,int f) throws RemoteException;
 void linkToDeath(DeathRecipient d,int f) throws RemoteException;
 boolean unlinkToDeath(DeathRecipient d,int f);
}""",
    "android/os/Binder.java": """package android.os;
public class Binder implements IBinder {
 public static int uid=10; public static int getCallingUid(){return uid;}
 protected boolean onTransact(int c,Parcel d,Parcel r,int f) throws RemoteException{return false;}
 public boolean transact(int c,Parcel d,Parcel r,int f) throws RemoteException{return onTransact(c,d,r,f);}
 public void linkToDeath(DeathRecipient d,int f) throws RemoteException{}
 public boolean unlinkToDeath(DeathRecipient d,int f){return true;}
}""",
    "android/os/Parcel.java": """package android.os; import java.util.*;
public class Parcel {
 private final List<Object> values=new ArrayList<>(); private int pos;
 public static Parcel obtain(){return new Parcel();} public void recycle(){}
 public void writeInterfaceToken(String s){values.add(s);}
 public void enforceInterface(String s){if(!s.equals(values.get(pos++)))throw new SecurityException();}
 public void writeStrongBinder(IBinder b){values.add(b);} public IBinder readStrongBinder(){return (IBinder)values.get(pos++);}
 public void writeNoException(){} public void readException(){}
 public void writeInt(int i){values.add(i);} public int readInt(){return (Integer)values.get(pos++);}
}""",
    "android/os/Process.java": "package android.os; public class Process {public static int myUid(){return 20;}}",
    "android/os/Build.java": "package android.os; public class Build {public static class VERSION {public static int SDK_INT=36;}}",
    "android/os/SystemClock.java": "package android.os; public class SystemClock {public static long uptimeMillis(){return System.nanoTime()/1000000;}}",
    "android/os/Looper.java": "package android.os; public class Looper {public static Looper getMainLooper(){return new Looper();}}",
    "android/os/Handler.java": """package android.os; import java.util.concurrent.*;
public class Handler {
 public static final BlockingQueue<Runnable> tasks=new LinkedBlockingQueue<>();
 public Handler(Looper l){} public boolean post(Runnable r){tasks.add(r);return true;}
 public static Runnable next() throws Exception {Runnable r=tasks.poll(2,TimeUnit.SECONDS);if(r==null)throw new AssertionError("No UI task");return r;}
}""",
    "android/content/pm/PackageManager.java": """package android.content.pm;
public class PackageManager {
 public static final int SIGNATURE_MATCH=0; public int signature=0;
 public String[] packages={"com.pocketnt.app"};
 public String[] getPackagesForUid(int uid){return packages;}
 public int checkSignatures(int a,int b){return signature;}
 public int checkSignatures(String a,String b){return signature;}
 public static class NameNotFoundException extends Exception {}
 public static class ApplicationInfo {public int uid=20;}
 public ApplicationInfo getApplicationInfo(String n,int flags) throws NameNotFoundException{return new ApplicationInfo();}
}""",
    "android/content/pm/ServiceInfo.java": "package android.content.pm; public class ServiceInfo {public String packageName,name;}",
    "android/content/SharedPreferences.java": """package android.content;
public class SharedPreferences {
 public interface OnSharedPreferenceChangeListener {void onSharedPreferenceChanged(SharedPreferences p,String key);}
 public boolean getBoolean(String n,boolean d){return true;}
 public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener l){}
 public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener l){}
 public SharedPreferences edit(){return this;} public SharedPreferences putBoolean(String n,boolean b){return this;} public void apply(){}
}""",
    "android/content/Context.java": """package android.content; import android.content.pm.*; import java.util.*;
public class Context {
 public static final int MODE_PRIVATE=0,BIND_AUTO_CREATE=1;
 public final PackageManager pm=new PackageManager(); public final List<ServiceConnection> bindings=new ArrayList<>();
 public int unbinds; public PackageManager getPackageManager(){return pm;}
 public String getPackageName(){return "com.pocketnt.app";}
 public SharedPreferences getSharedPreferences(String n,int m){return new SharedPreferences();}
 public <T> T getSystemService(Class<T> c){try{return c.getDeclaredConstructor().newInstance();}catch(Exception e){throw new RuntimeException(e);}}
 public boolean bindService(Intent i,ServiceConnection c,int f){bindings.add(c);return true;}
 public void unbindService(ServiceConnection c){unbinds++;}
 public void startActivity(Intent i){}
}""",
    "android/content/Intent.java": "package android.content; public class Intent {public Intent setComponent(ComponentName n){return this;}}",
    "android/content/ComponentName.java": "package android.content; public class ComponentName {public ComponentName(String p,String c){}}",
    "android/content/ServiceConnection.java": """package android.content; import android.os.*;
public interface ServiceConnection {
 void onServiceConnected(ComponentName n,IBinder b); void onServiceDisconnected(ComponentName n);
 default void onBindingDied(ComponentName n){} default void onNullBinding(ComponentName n){}
}""",
    "android/content/ActivityNotFoundException.java": "package android.content; public class ActivityNotFoundException extends RuntimeException {}",
    "android/content/DialogInterface.java": "package android.content; public interface DialogInterface {interface OnClickListener {void onClick(DialogInterface d,int w);}}",
    "android/app/Service.java": """package android.app; import android.content.*; import android.os.*;
public class Service extends Context {public IBinder onBind(Intent i){return null;} public boolean onUnbind(Intent i){return false;} public void onDestroy(){}}""",
    "android/app/AlertDialog.java": """package android.app; import android.content.*;
public class AlertDialog {public static class Builder {
 public Builder(Context c){} public Builder setTitle(int s){return this;} public Builder setMessage(int s){return this;}
 public Builder setNegativeButton(int s,DialogInterface.OnClickListener l){return this;}
 public Builder setPositiveButton(int s,DialogInterface.OnClickListener l){return this;}
 public Builder setNeutralButton(int s,DialogInterface.OnClickListener l){return this;} public AlertDialog show(){return new AlertDialog();}
}}""",
    "android/accessibilityservice/AccessibilityServiceInfo.java": """package android.accessibilityservice;
public class AccessibilityServiceInfo {public static final int FEEDBACK_ALL_MASK=-1;
 public static class ResolveInfo {public android.content.pm.ServiceInfo serviceInfo=new android.content.pm.ServiceInfo();}
 public ResolveInfo getResolveInfo(){return new ResolveInfo();}}
""",
    "android/view/accessibility/AccessibilityManager.java": """package android.view.accessibility; import java.util.*; import android.accessibilityservice.*;
public class AccessibilityManager {public List<AccessibilityServiceInfo> getEnabledAccessibilityServiceList(int flags){return Collections.emptyList();}}""",
    "android/view/KeyEvent.java": """package android.view; import android.os.*;
public class KeyEvent {
 public void writeToParcel(Parcel p,int f){p.writeInt(1);}
 public static final Creator CREATOR=new Creator();
 public static class Creator {public KeyEvent createFromParcel(Parcel p){p.readInt();return new KeyEvent();}}
}""",
    "android/view/ViewTreeObserver.java": """package android.view;
public class ViewTreeObserver {
 public interface OnWindowFocusChangeListener {void onWindowFocusChanged(boolean focused);}
 public interface OnGlobalLayoutListener {void onGlobalLayout();}
 public OnWindowFocusChangeListener focus; public OnGlobalLayoutListener layout;
 public void addOnWindowFocusChangeListener(OnWindowFocusChangeListener l){focus=l;}
 public void removeOnWindowFocusChangeListener(OnWindowFocusChangeListener l){}
 public void addOnGlobalLayoutListener(OnGlobalLayoutListener l){layout=l;}
 public void removeOnGlobalLayoutListener(OnGlobalLayoutListener l){}
}""",
    "android/view/View.java": """package android.view; import android.content.*;
public class View {
 public interface OnAttachStateChangeListener {void onViewAttachedToWindow(View v);void onViewDetachedFromWindow(View v);}
 public final Context context=new Context(); public final ViewTreeObserver observer=new ViewTreeObserver();
 public OnAttachStateChangeListener attach; public boolean attached=true,shown=true,focused=true;
 public Context getContext(){return context;} public boolean isAttachedToWindow(){return attached;}
 public boolean isShown(){return shown;} public boolean hasWindowFocus(){return focused;}
 public ViewTreeObserver getViewTreeObserver(){return observer;}
 public void addOnAttachStateChangeListener(OnAttachStateChangeListener l){attach=l;}
}""",
    "android/R.java": "package android; public class R {public static class string {public static int ok=1;}}",
    "com/pocketnt/app/R.java": """package com.pocketnt.app; public class R {public static class string {
 public static int bar_capture_keyboard=1,cancel=2,keyboard_capture_native=3,keyboard_addon_about=4,
 keyboard_addon_open=5,keyboard_capture_disable=6,keyboard_capture_enable=7;
}}""",
    "com/pocketnt/app/PanelActivity.java": "package com.pocketnt.app; public class PanelActivity extends android.content.Context {void matchCapture(){}}",
    "com/pocketnt/keyboard/KeyboardService.java": "package com.pocketnt.keyboard; public class KeyboardService {static int resets;static void reset(){resets++;}}",
    "com/pocketnt/keyboard/BridgeTest.java": """package com.pocketnt.keyboard;
import android.os.*; import android.content.*; import android.view.*;
public class BridgeTest {
 static void check(boolean b){if(!b)throw new AssertionError();}
 static class Receiver extends Binder {
  DeathRecipient death; boolean dead; int keys,releases;
  public void linkToDeath(DeathRecipient d,int f) throws RemoteException {if(dead)throw new RemoteException();death=d;}
  protected boolean onTransact(int c,Parcel d,Parcel r,int f){d.enforceInterface(BridgeService.PROTOCOL);if(c==1){d.readInt();keys++;}else releases++;r.writeNoException();r.writeInt(1);return true;}
 }
 static void register(IBinder bridge,IBinder receiver) throws Exception {
  Parcel d=Parcel.obtain(),r=Parcel.obtain();d.writeInterfaceToken(BridgeService.PROTOCOL);d.writeStrongBinder(receiver);
  check(bridge.transact(1,d,r,0));r.readException();
 }
 public static void main(String[] args) throws Exception {
  BridgeService service=new BridgeService();IBinder bridge=service.onBind(new Intent());
  Receiver first=new Receiver(),second=new Receiver();register(bridge,first);
  check(BridgeService.send(new KeyEvent()));check(first.keys==1);register(bridge,second);
  first.death.binderDied();check(BridgeService.send(new KeyEvent()));check(second.keys==1);
  check(BridgeService.send(null));check(second.releases==1);
  second.death.binderDied();check(!BridgeService.send(new KeyEvent()));
  service.pm.packages=new String[]{"other.app"};boolean denied=false;
  try{register(bridge,first);}catch(SecurityException e){denied=true;}check(denied);
  service.pm.packages=new String[]{"com.pocketnt.app"};service.pm.signature=-1;denied=false;
  try{register(bridge,first);}catch(SecurityException e){denied=true;}check(denied);
  service.pm.signature=0;Receiver dead=new Receiver();dead.dead=true;boolean failed=false;
  try{register(bridge,dead);}catch(RemoteException e){failed=true;}check(failed);check(!BridgeService.send(new KeyEvent()));
  register(bridge,second);service.onUnbind(new Intent());check(!BridgeService.send(new KeyEvent()));
  register(bridge,second);service.onDestroy();check(!BridgeService.send(new KeyEvent()));
  System.out.println("Bridge: mutual identity/signature checks, replacement, stale death, dead peer and cleanup passed");
 }
}""",
    "com/pocketnt/app/TransportTest.java": """package com.pocketnt.app;
import android.os.*; import android.content.*; import android.view.*; import java.util.concurrent.*;
public class TransportTest {
 static void check(boolean b){if(!b)throw new AssertionError();}
 static class TargetView extends View implements KeyboardAddon.Target {
  int keys,releases; boolean ready=true;
  public boolean acceptsAddonKeys(){return ready;} public boolean addonKey(KeyEvent e){keys++;return true;}
  public void releaseAddonKeys(){releases++;}
 }
 static class Registration extends Binder {
  IBinder receiver; int calls;
  protected boolean onTransact(int c,Parcel d,Parcel r,int f){d.enforceInterface("com.pocketnt.keyboard.v1");receiver=d.readStrongBinder();calls++;r.writeNoException();return true;}
 }
 static FutureTask<Boolean> send(IBinder receiver,int code) {
  FutureTask<Boolean> task=new FutureTask<>(()->{Parcel d=Parcel.obtain(),r=Parcel.obtain();
   d.writeInterfaceToken("com.pocketnt.keyboard.v1");if(code==1)new KeyEvent().writeToParcel(d,0);
   receiver.transact(code,d,r,0);r.readException();return r.readInt()!=0;});new Thread(task).start();return task;
 }
 static boolean deliver(IBinder receiver,int code) throws Exception {
  FutureTask<Boolean> result=send(receiver,code);Handler.next().run();return result.get(2,TimeUnit.SECONDS);
 }
 public static void main(String[] args) throws Exception {
  Binder.uid=20;TargetView view=new TargetView();KeyboardAddon.watch(view);view.attach.onViewAttachedToWindow(view);
  ServiceConnection old=view.context.bindings.get(0);Registration one=new Registration();old.onServiceConnected(null,one);
  check(deliver(one.receiver,1));check(view.keys==1);
  FutureTask<Boolean> queued=send(one.receiver,1);Runnable pending=Handler.next();
  view.focused=false;view.observer.focus.onWindowFocusChanged(false);check(view.context.unbinds==1);
  view.focused=true;view.observer.focus.onWindowFocusChanged(true);
  ServiceConnection current=view.context.bindings.get(1);Registration two=new Registration();current.onServiceConnected(null,two);
  pending.run();check(!queued.get(2,TimeUnit.SECONDS));check(view.keys==1);
  int releases=view.releases;check(!deliver(one.receiver,2));check(view.releases==releases);
  old.onBindingDied(null);old.onServiceDisconnected(null);check(view.context.unbinds==1);check(view.releases==releases);
  Registration stale=new Registration();old.onServiceConnected(null,stale);check(stale.calls==0);
  check(deliver(two.receiver,1));check(view.keys==2);
  view.ready=false;check(!deliver(two.receiver,1));check(view.keys==2);view.ready=true;
  Binder.uid=99;boolean denied=false;try{two.receiver.transact(1,Parcel.obtain(),Parcel.obtain(),0);}catch(SecurityException e){denied=true;}check(denied);Binder.uid=20;
  queued=send(two.receiver,1);pending=Handler.next();check(!queued.get(2,TimeUnit.SECONDS));pending.run();check(view.keys==2);
  view.attached=false;view.attach.onViewDetachedFromWindow(view);check(view.context.unbinds==2);
  System.out.println("Receiver: focus, readiness, UID checks, timeout cancellation and stale connection callbacks passed");

  int[] calls={0};KeyboardDelivery cancelled=new KeyboardDelivery(()->{calls[0]++;return true;});
  check(!cancelled.await(0));cancelled.run();check(calls[0]==0);
  KeyboardDelivery complete=new KeyboardDelivery(()->{calls[0]++;return true;});complete.run();complete.run();check(complete.await(0));check(calls[0]==1);
  CountDownLatch entered=new CountDownLatch(1),finish=new CountDownLatch(1),waiting=new CountDownLatch(1);
  KeyboardDelivery running=new KeyboardDelivery(()->{entered.countDown();check(finish.await(2,TimeUnit.SECONDS));return true;});
  Thread ui=new Thread(running);ui.start();check(entered.await(2,TimeUnit.SECONDS));
  FutureTask<Boolean> acknowledgement=new FutureTask<>(()->{waiting.countDown();return running.await(0);});
  new Thread(acknowledgement).start();check(waiting.await(2,TimeUnit.SECONDS));finish.countDown();
  check(acknowledgement.get(2,TimeUnit.SECONDS));ui.join(2000);check(!ui.isAlive());
  System.out.println("Delivery: queued cancellation, single delivery and acknowledgement of in-progress work passed");
 }
}""",
}

java = Path(os.environ["JAVA_HOME"]) / "bin"
suffix = ".exe" if os.name == "nt" else ""
with tempfile.TemporaryDirectory(prefix="pocketnt-transport-") as directory:
    temp = Path(directory)
    for name, source in files.items():
        path = temp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(source, encoding="utf-8")
    sources = [ROOT / "addons/keyboard/src/com/pocketnt/keyboard/BridgeService.java",
               ROOT / "app/src/com/pocketnt/app/KeyboardAddon.java",
               ROOT / "app/src/com/pocketnt/app/KeyboardDelivery.java"]
    subprocess.run([str(java / ("javac" + suffix)), "--release", "17", "-d", str(temp)]
                   + [str(p) for p in sources] + [str(temp / p) for p in files], check=True)
    for test in ("com.pocketnt.keyboard.BridgeTest", "com.pocketnt.app.TransportTest"):
        subprocess.run([str(java / ("java" + suffix)), "-cp", str(temp), test], check=True)
