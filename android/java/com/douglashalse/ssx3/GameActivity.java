package com.douglashalse.ssx3;

import android.os.Build;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * The game runs under SDL's activity. From API 35 an app is edge-to-edge whether
 * it asks or not and setSystemUiVisibility is ignored, so SDL's own immersive
 * flags leave the status bar and the navigation buttons on the glass; the insets
 * controller is what still hides them.
 */
public class GameActivity extends org.libsdl.app.SDLActivity {
    /**
     * SDL asks for an orientation from the window size it is handed, so a phone
     * held upright at launch gets a portrait request and the frame turns with
     * it. SSX 3 is landscape-only and the pad layout assumes it, so the hint and
     * the size are ignored; both landscape directions stay available.
     */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus)
            hideSystemBars();
    }

    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }
}
