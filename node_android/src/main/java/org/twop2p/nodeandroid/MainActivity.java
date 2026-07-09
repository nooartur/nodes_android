package org.twop2p.nodeandroid;

import android.app.Activity;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.ScrollView;
import android.widget.TextView;

public final class MainActivity extends Activity {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView statusView;

    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            statusView.setText(NodeCore.snapshotText());
            handler.postDelayed(this, 2000);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        statusView = new TextView(this);
        statusView.setTextSize(14);
        statusView.setTypeface(Typeface.MONOSPACE);
        statusView.setGravity(Gravity.START);
        statusView.setPadding(28, 28, 28, 28);

        ScrollView scrollView = new ScrollView(this);
        scrollView.addView(statusView);
        setContentView(scrollView);

        NodeCore.setStoragePath(getFilesDir().getAbsolutePath());
        statusView.setText(NodeCore.snapshotText());
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.post(refresh);
    }

    @Override
    protected void onPause() {
        handler.removeCallbacks(refresh);
        super.onPause();
    }
}
