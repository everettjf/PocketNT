#!/usr/bin/env python3
"""Review regression: a release must not disappear behind the key queue deadline.

Uses the existing host Android stubs and the production receiver/delivery code.
It does not model platform Binder security or require a phone.
"""
import ast
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
tree = ast.parse((ROOT / "tests/android/test_keyboard_transport.py").read_text(encoding="utf-8"))
assignment = next(node for node in tree.body if isinstance(node, ast.Assign)
                  and any(isinstance(target, ast.Name) and target.id == "files" for target in node.targets))
files = ast.literal_eval(assignment.value)
files["com/pocketnt/app/ReleaseDeliveryTest.java"] = r'''package com.pocketnt.app;
import android.os.*; import android.content.*; import android.view.*; import java.util.concurrent.*;
public class ReleaseDeliveryTest {
 static void check(boolean b,String why){if(!b)throw new AssertionError(why);}
 static class TargetView extends View implements KeyboardAddon.Target {
  int held;
  public boolean acceptsAddonKeys(){return true;}
  public boolean addonKey(KeyEvent e){held++;return true;}
  public void releaseAddonKeys(){held=0;}
 }
 static class Registration extends Binder {
  IBinder receiver;
  protected boolean onTransact(int c,Parcel d,Parcel r,int f){
   d.enforceInterface("com.pocketnt.keyboard.v1");receiver=d.readStrongBinder();r.writeNoException();return true;
  }
 }
 static FutureTask<Boolean> send(IBinder receiver,int code){
  FutureTask<Boolean> task=new FutureTask<>(()->{
   Parcel d=Parcel.obtain(),r=Parcel.obtain();d.writeInterfaceToken("com.pocketnt.keyboard.v1");
   if(code==1)new KeyEvent().writeToParcel(d,0);
   receiver.transact(code,d,r,0);r.readException();return r.readInt()!=0;
  });new Thread(task).start();return task;
 }
 public static void main(String[] args)throws Exception{
  Binder.uid=20;TargetView view=new TargetView();KeyboardAddon.watch(view);
  view.attach.onViewAttachedToWindow(view);Registration registration=new Registration();
  view.context.bindings.get(0).onServiceConnected(null,registration);
  FutureTask<Boolean> down=send(registration.receiver,1);Handler.next().run();
  check(down.get(2,TimeUnit.SECONDS),"initial key was not accepted");
  check(view.held==1,"test needs one delivered guest key");
  FutureTask<Boolean> reset=send(registration.receiver,2);Runnable pending=Handler.next();
  // The UI is busy beyond the production queue deadline. Let the sender time out.
  boolean acknowledged=reset.get(2,TimeUnit.SECONDS);
  pending.run();
  System.out.println("reset acknowledged="+acknowledged+" guest held after UI resumes="+view.held);
  check(view.held==0,"release was cancelled by key queue timeout: guest key remains held");
  // A delayed release from a retired connection must not clear the replacement.
  FutureTask<Boolean> stale=send(registration.receiver,2);Runnable stalePending=Handler.next();
  check(!stale.get(2,TimeUnit.SECONDS),"blocked release unexpectedly completed");
  view.focused=false;view.observer.focus.onWindowFocusChanged(false);
  view.focused=true;view.observer.focus.onWindowFocusChanged(true);
  Registration replacement=new Registration();view.context.bindings.get(1).onServiceConnected(null,replacement);
  down=send(replacement.receiver,1);Handler.next().run();check(down.get(2,TimeUnit.SECONDS),"replacement key failed");
  stalePending.run();check(view.held==1,"retired release cleared the replacement connection");
  FutureTask<Boolean> finalReset=send(replacement.receiver,2);Handler.next().run();
  check(finalReset.get(2,TimeUnit.SECONDS),"current release failed");check(view.held==0,"current release lost");
  System.out.println("Delayed release retained; stale release isolated; current release acknowledged");
 }
}
'''
java = Path(os.environ["JAVA_HOME"]) / "bin"
suffix = ".exe" if os.name == "nt" else ""
with tempfile.TemporaryDirectory(prefix="pocketnt-release-review-") as directory:
    temp = Path(directory)
    for name, source in files.items():
        path = temp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(source, encoding="utf-8")
    sources = [ROOT / "addons/keyboard/src/com/pocketnt/keyboard/BridgeService.java",
               ROOT / "app/src/com/pocketnt/app/KeyboardAddon.java",
               ROOT / "app/src/com/pocketnt/app/KeyboardDelivery.java"]
    subprocess.run([str(java / ("javac" + suffix)), "--release", "17", "-d", str(temp)]
                   + [str(p) for p in sources] + [str(temp / name) for name in files], check=True)
    subprocess.run([str(java / ("java" + suffix)), "-cp", str(temp),
                    "com.pocketnt.app.ReleaseDeliveryTest"], check=True)
