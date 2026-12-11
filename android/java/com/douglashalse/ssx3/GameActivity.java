package com.douglashalse.ssx3;

import android.os.Build;
import android.os.PowerManager;
import android.app.GameManager;
import android.util.Log;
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
    private static final String TAG = "SSX3SYS";
    /** What the system says it wants, for the launcher's report. */
    static String sMode = "unsupported";
    private PowerManager mPower;
    private PowerManager.OnThermalStatusChangedListener mThermal;

    @Override
    protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        if (Build.VERSION.SDK_INT >= 29) {
            mPower = (PowerManager) getSystemService(PowerManager.class);
            if (mPower != null) {
                mThermal = status -> {
                    Log.i(TAG, "[THERMAL] status " + thermalName(status));
                    /* Below SEVERE the phone can still hold its clocks; at SEVERE
                     * and above the ladder is the player's to climb (render
                     * resolution is a setting, and a setting is read at launch). */
                };
                mPower.addThermalStatusListener(getMainExecutor(), mThermal);
            }
        }
    }

    @Override
    protected void onDestroy() {
        if (mPower != null && mThermal != null)
            mPower.removeThermalStatusListener(mThermal);
        super.onDestroy();
    }

    static String thermalName(int s) {
        switch (s) {
            case PowerManager.THERMAL_STATUS_NONE: return "none";
            case PowerManager.THERMAL_STATUS_LIGHT: return "light";
            case PowerManager.THERMAL_STATUS_MODERATE: return "moderate";
            case PowerManager.THERMAL_STATUS_SEVERE: return "severe";
            case PowerManager.THERMAL_STATUS_CRITICAL: return "critical";
            case PowerManager.THERMAL_STATUS_EMERGENCY: return "emergency";
            case PowerManager.THERMAL_STATUS_SHUTDOWN: return "shutdown";
            default: return "unknown";
        }
    }

    /**
     * The GameMode API: the player picks Performance, Standard or Battery for
     * this game in the system's own settings, and the app honours it rather than
     * guessing. Sustained performance mode is the long-session half of that --
     * it caps the clock where the phone can hold it, so a race does not sag as
     * the body heats.
     */
    private void applyGameMode() {
        if (Build.VERSION.SDK_INT >= 31) {
            GameManager gm = (GameManager) getSystemService(GameManager.class);
            if (gm != null) {
                int m = gm.getGameMode();
                sMode = m == GameManager.GAME_MODE_PERFORMANCE ? "performance"
                      : m == GameManager.GAME_MODE_BATTERY ? "battery"
                      : m == GameManager.GAME_MODE_STANDARD ? "standard" : "unsupported";
                Log.i(TAG, "[GAME] mode " + sMode);
            }
        }
        getWindow().setSustainedPerformanceMode("performance".equals(sMode));
    }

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
        applyGameMode();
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
        /* setFrameRate(float, int) is API 30. On 29 the panel keeps whatever
         * rate it chose, which costs battery but nothing else. */
        if (s.isValid() && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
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
            /* Hiding the bars is not enough: unless the decor is told to ignore
             * the insets it lays the surface out inside them, which leaves the
             * status bar's 30 dp as a black strip along the top of the frame. */
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            /* The same on 10: the LAYOUT flags are what let the surface run
             * under where the bars would be. */
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }
}
