package com.pocketnt.keyboard;

import android.app.Activity;
import android.accessibilityservice.AccessibilityServiceInfo;
import android.content.ComponentName;
import android.content.Intent;
import android.os.Bundle;
import android.provider.Settings;
import android.view.accessibility.AccessibilityManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public final class MainActivity extends Activity {
    @Override protected void onCreate(Bundle state) { super.onCreate(state); }
    @Override protected void onResume() {
        super.onResume();
        boolean enabled = false;
        AccessibilityManager manager = getSystemService(AccessibilityManager.class);
        ComponentName ours = new ComponentName(this, KeyboardService.class);
        for (AccessibilityServiceInfo info : manager.getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)) {
            android.content.pm.ServiceInfo service = info.getResolveInfo().serviceInfo;
            if (ours.equals(new ComponentName(service.packageName, service.name))) enabled = true;
        }
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        column.setPadding(padding, padding, padding, padding);
        TextView title = new TextView(this); title.setText(R.string.app_name); title.setTextSize(24); column.addView(title);
        TextView status = new TextView(this); status.setText(enabled ? R.string.enabled : R.string.disabled); column.addView(status);
        TextView about = new TextView(this); about.setText(R.string.about); column.addView(about);
        Button settings = new Button(this); settings.setText(R.string.enable);
        settings.setOnClickListener(v -> startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))); column.addView(settings);
        if (enabled) {
            Button disable = new Button(this); disable.setText(R.string.disable);
            disable.setOnClickListener(v -> { KeyboardService.disable(); disable.setEnabled(false); }); column.addView(disable);
        }
        ScrollView scroll = new ScrollView(this); scroll.addView(column); setContentView(scroll);
    }
}
