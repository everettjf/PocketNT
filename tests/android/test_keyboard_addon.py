#!/usr/bin/env python3
"""Host checks of the actual key filter with a deterministic clock; no Android emulator.

The stubs only model delivery/scheduling. Real policy and Binder integration still need a phone.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
A = "{http://schemas.android.com/apk/res/android}"
main = ET.parse(ROOT / "app/AndroidManifest.xml").getroot()
addon = ET.parse(ROOT / "addons/keyboard/AndroidManifest.xml").getroot()
assert not any(e.get(A + "permission") == "android.permission.BIND_ACCESSIBILITY_SERVICE" for e in main.iter())
assert not any(e.get(A + "name") == "android.permission.INTERNET" for e in addon.findall("uses-permission"))
assert next(e for e in main.findall("permission") if e.get(A + "name").endswith("KEYBOARD_ADDON")).get(A + "protectionLevel") == "signature"
bridge = next(e for e in addon.iter("service") if e.get(A + "name") == ".BridgeService")
assert bridge.get(A + "permission") == "com.pocketnt.app.permission.KEYBOARD_ADDON"
config = ET.parse(ROOT / "addons/keyboard/res/xml/keyboard_capture.xml").getroot()
assert config.get(A + "canRetrieveWindowContent") == "false"

# Every language offered by PocketNT must provide the complete add-on UI.
resources = ROOT / "addons/keyboard/res"
folders = {"values"} | {p.parent.name for p in (ROOT / "app/res").glob("values-*/strings.xml")}
assert {p.parent.name for p in resources.glob("values*/strings.xml")} == folders
base = {e.get("name"): e.text or "" for e in ET.parse(resources / "values/strings.xml").getroot()}
for folder in folders:
    entries = list(ET.parse(resources / folder / "strings.xml").getroot())
    translated = {e.get("name"): e.text or "" for e in entries}
    assert len(entries) == len(translated), (folder, "duplicate resource")
    assert translated.keys() == base.keys(), (folder, "missing or unexpected resource")
    for name, value in translated.items():
        assert value.strip(), (folder, name, "empty translation")
        assert not re.search(r"(?<!\\)['\"]", value), (folder, name, "unescaped quote")
        assert re.findall(r"%\d+\$[a-z]|%%|%[a-z]", value) == re.findall(r"%\d+\$[a-z]|%%|%[a-z]", base[name])
locale_source = (ROOT / "app/res/xml/locales_config.xml").read_bytes()
assert (resources / "xml/locales_config.xml").read_bytes() == locale_source
assert addon.find("application").get(A + "localeConfig") == "@xml/locales_config"
print(f"Add-on translations: {len(base)} texts in {len(folders)} languages, complete and consistent")

files = {
"android/content/Intent.java": "package android.content; public class Intent {}",
"android/view/accessibility/AccessibilityEvent.java": "package android.view.accessibility; public class AccessibilityEvent {}",
"android/accessibilityservice/AccessibilityService.java": """package android.accessibilityservice;
public class AccessibilityService {
 protected void onServiceConnected() {} protected boolean onKeyEvent(android.view.KeyEvent e) { return false; }
 public void onAccessibilityEvent(android.view.accessibility.AccessibilityEvent e) {} public void onInterrupt() {}
 public boolean onUnbind(android.content.Intent i) { return false; } public void onDestroy() {} public void disableSelf() {}
}""",
"android/os/Build.java": "package android.os; public class Build { public static class VERSION { public static int SDK_INT=36; } }",
"android/os/Looper.java": "package android.os; public class Looper { public static Looper getMainLooper() { return new Looper(); } }",
"android/os/SystemClock.java": "package android.os; public class SystemClock { public static long uptimeMillis() { return 0; } }",
"android/os/Handler.java": """package android.os; import java.util.*;
public class Handler {
 public static final Map<Runnable,Long> tasks=new LinkedHashMap<>(); public Handler(Looper l) {}
 public void post(Runnable r) { r.run(); } public void postDelayed(Runnable r,long d) { tasks.put(r,d); }
 public void removeCallbacks(Runnable r) { tasks.remove(r); }
 public static void tick() { Runnable r=tasks.keySet().iterator().next(); tasks.remove(r); r.run(); }
}""",
"android/view/ViewConfiguration.java": "package android.view; public class ViewConfiguration { public static int getKeyRepeatTimeout(){return 500;} public static int getKeyRepeatDelay(){return 50;} }",
"android/view/InputDevice.java": """package android.view; public class InputDevice {
 public static final int KEYBOARD_TYPE_ALPHABETIC=2; public boolean virtual; public int type=2;
 public boolean isVirtual(){return virtual;} public int getKeyboardType(){return type;}
}""",
"android/view/KeyEvent.java": """package android.view; public class KeyEvent {
 public static final int ACTION_DOWN=0,ACTION_UP=1; public int action,code,repeat,meta,deviceId=1; public InputDevice device=new InputDevice();
 public KeyEvent(int a,int c){action=a;code=c;} public KeyEvent(KeyEvent e){action=e.action;code=e.code;device=e.device;repeat=e.repeat;meta=e.meta;deviceId=e.deviceId;}
 public static boolean isModifierKey(int c){return c==59;} public int getAction(){return action;}
 public int getKeyCode(){return code;} public int getDeviceId(){return deviceId;} public InputDevice getDevice(){return device;}
 public int getMetaState(){return meta;}
 public long getDownTime(){return 0;} public long getEventTime(){return 0;}
 public int getRepeatCount(){return repeat;} public int getScanCode(){return 0;}
 public int getFlags(){return 0;} public int getSource(){return 0;}
 public KeyEvent(long d,long t,int a,int c,int r,int m,int id,int scan,int flags,int source){action=a;code=c;repeat=r;meta=m;deviceId=id;}
 public static KeyEvent changeTimeRepeat(KeyEvent e,long t,int n){KeyEvent r=new KeyEvent(e);r.repeat=n;return r;}
}""",
"com/pocketnt/keyboard/BridgeService.java": """package com.pocketnt.keyboard; import android.view.KeyEvent;
public class BridgeService { static boolean ready=true; static int downs,ups,releases,repeats,lastMeta;
 static boolean send(KeyEvent e){if(e==null){releases++;return true;} if(!ready)return false;
 if(e.action==0){downs++;lastMeta=e.meta;if(e.repeat>0)repeats++;}else ups++;return true;}
}""",
"com/pocketnt/keyboard/FilterTest.java": """package com.pocketnt.keyboard;
import android.view.*; import android.os.*;
public class FilterTest {
 static void check(boolean b){if(!b)throw new AssertionError();}
 static KeyEvent down(int c){return new KeyEvent(0,c);} static KeyEvent up(int c){return new KeyEvent(1,c);}
 public static void main(String[] args){
 KeyboardService s=new KeyboardService();s.onServiceConnected();
 check(s.onKeyEvent(down(29)));check(Handler.tasks.values().iterator().next()==500);
 KeyEvent hardwareRepeat=down(29);hardwareRepeat.repeat=1;
 check(s.onKeyEvent(hardwareRepeat));check(BridgeService.downs==1);
 Handler.tick();check(BridgeService.repeats==1);check(Handler.tasks.values().iterator().next()==50);
 Handler.tick();check(BridgeService.repeats==2);check(s.onKeyEvent(up(29)));check(Handler.tasks.isEmpty());
 check(BridgeService.downs==3 && BridgeService.ups==1);
 check(s.onKeyEvent(down(37)));KeyEvent shift=down(59);shift.meta=1;check(s.onKeyEvent(shift));
 Handler.tick();check(BridgeService.lastMeta==1);check(s.onKeyEvent(up(59)));
 Handler.tick();check(BridgeService.lastMeta==0);check(s.onKeyEvent(up(37)));
 KeyEvent other=down(38);other.deviceId=2;check(s.onKeyEvent(other));
 shift=down(59);shift.meta=1;check(s.onKeyEvent(shift));Handler.tick();check(BridgeService.lastMeta==0);
 check(s.onKeyEvent(up(59)));other=up(38);other.deviceId=2;check(s.onKeyEvent(other));
 check(s.onKeyEvent(down(59)));check(Handler.tasks.isEmpty());check(s.onKeyEvent(up(59)));
 BridgeService.ready=false;check(!s.onKeyEvent(down(30)));check(Handler.tasks.isEmpty());
 BridgeService.ready=true;check(s.onKeyEvent(down(31)));BridgeService.ready=false;Handler.tick();check(Handler.tasks.isEmpty());
 check(s.onKeyEvent(up(31)));check(BridgeService.releases>0);
 BridgeService.ready=true;check(s.onKeyEvent(down(32)));KeyboardService.reset();check(Handler.tasks.isEmpty());check(s.onKeyEvent(up(32)));
 KeyEvent v=down(33);v.device.virtual=true;check(!s.onKeyEvent(v));v=down(33);v.device.type=0;check(!s.onKeyEvent(v));
 Build.VERSION.SDK_INT=37;check(!s.onKeyEvent(down(34)));Build.VERSION.SDK_INT=36;
 check(s.onKeyEvent(down(35)));s.onInterrupt();check(Handler.tasks.isEmpty());check(s.onKeyEvent(up(35)));
 check(s.onKeyEvent(down(36)));s.onUnbind(new android.content.Intent());check(Handler.tasks.isEmpty());
 System.out.println("Keyboard filter: repeat, release, focus/disconnect reset, modifiers, device filtering and Android 17 checks passed");
 }
}"""
}
java = Path(os.environ["JAVA_HOME"]) / "bin"
ext = ".exe" if os.name == "nt" else ""
with tempfile.TemporaryDirectory(prefix="pocketnt-keyboard-") as directory:
    tmp = Path(directory)
    for name, source in files.items():
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(source, encoding="utf-8")
    production = ROOT / "addons/keyboard/src/com/pocketnt/keyboard/KeyboardService.java"
    subprocess.run([str(java / ("javac" + ext)), "--release", "17", "-d", str(tmp), str(production)]
                   + [str(tmp / name) for name in files], check=True)
    subprocess.run([str(java / ("java" + ext)), "-cp", str(tmp), "com.pocketnt.keyboard.FilterTest"], check=True)
print("Manifest isolation: passed")
