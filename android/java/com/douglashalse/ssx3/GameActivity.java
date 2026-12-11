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
        requestFrameRate();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemBars();
            requestFrameRate();
        }
    }

    /**
     * The game renders 60 frames a second whatever the panel does; without this
     * a 120 Hz phone shows each of them twice and pays the display for 120.
     * The call belongs to the surface SDL presents into, not to the window.
     */
    private void requestFrameRate() {
        android.view.SurfaceView v = findSurface(getWindow().getDecorView());
        if (v == null || v.getHolder().getSurface() == null)
            return;
        android.view.Surface s = v.getHolder().getSurface();
        if (s.isValid())
            s.setFrameRate(60.0f, android.view.Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
    }

    private static android.view.SurfaceView findSurface(android.view.View v) {
        if (v instanceof android.view.SurfaceView)
            return (android.view.SurfaceView) v;
        if (v instanceof android.view.ViewGroup) {
            android.view.ViewGroup g = (android.view.ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) {
                android.view.SurfaceView s = findSurface(g.getChildAt(i));
                if (s != null)
                    return s;
            }
        }
        return null;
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
