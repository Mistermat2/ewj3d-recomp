package io.github.ewj3drecomp;

import android.content.pm.ActivityInfo;
import android.os.Build;
import android.util.Log;
import android.view.Display;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * Window-level display policy: forced landscape, immersive fullscreen (with
 * the re-hide backoff), and the high-refresh-rate request.
 */
final class DisplayPolicy {
    // Same tag the activity used before the split, so logcat filters still match.
    private static final String TAG = "EWJ3DActivity";
    private static final int IMMERSIVE_REHIDE_MAX_ATTEMPTS = 3;

    private final EWJ3DActivity activity;
    private boolean immersiveInsetsListenerInstalled;
    private boolean decorFitsSystemWindowsApplied;
    private int immersiveRehideAttempts;
    private final Runnable immersiveRehideRunnable = this::applyImmersiveFullscreen;
    // Cached best display mode. Both applyImmersiveFullscreen and
    // requestHighRefreshRate run on every resume and every focus gain, and the
    // mode enumeration below allocates a copy of the supported-mode array.
    private int cachedModeDisplayId = Display.INVALID_DISPLAY;
    private float cachedModeRefreshRate;
    private int cachedModeId;

    DisplayPolicy(EWJ3DActivity activity) {
        this.activity = activity;
    }

    void resetImmersiveRehideAttempts() {
        immersiveRehideAttempts = 0;
    }

    void lockLandscape() {
        activity.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    void applyImmersiveFullscreen() {
        Window window = activity.getWindow();
        if (window == null) {
            return;
        }
        View decorView = window.getDecorView();
        if (decorView == null) {
            return;
        }

        // addFlags dispatches a window-attributes change unconditionally, i.e.
        // another relayout of the SDL surface and the overlay, so only write
        // when the flag is actually off — SDL's own setWindowStyle normally
        // set it long before the first resume.
        if ((window.getAttributes().flags
                & android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN) == 0) {
            window.addFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        }

        // Extend into the display cutout / gesture-navigation band; without
        // this the system reserves a black stripe (the "pill" area) even with
        // the bars hidden.
        // No SDK_INT >= P guard: minSdk is 28, which IS P. The R check below
        // is real — ALWAYS is 30+.
        android.view.WindowManager.LayoutParams attrs = window.getAttributes();
        int desiredCutoutMode = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                ? android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        // Only write when something changed: setAttributes forces a
        // relayout, which re-dispatches insets and used to re-trigger the
        // re-hide listener below in a loop.
        if (attrs.layoutInDisplayCutoutMode != desiredCutoutMode) {
            attrs.layoutInDisplayCutoutMode = desiredCutoutMode;
            window.setAttributes(attrs);
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            // Also a relayout every time (it re-runs fitSystemWindows through
            // the whole hierarchy), and nothing else in the app or in SDL
            // turns decor fitting back on, so apply it once.
            if (!decorFitsSystemWindowsApplied) {
                decorFitsSystemWindowsApplied = true;
                window.setDecorFitsSystemWindows(false);
            }
            WindowInsetsController controller = decorView.getWindowInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        }

        // The first application can run before the window is attached and
        // silently no-op (band stays until the next lifecycle event). Re-apply
        // after attach, and re-hide whenever the system re-shows the bars —
        // preserving the insets chain so SDL still lays out correctly.
        if (!immersiveInsetsListenerInstalled) {
            immersiveInsetsListenerInstalled = true;
            decorView.post(this::applyImmersiveFullscreen);
            decorView.setOnApplyWindowInsetsListener((v, insets) -> {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    if (insets.isVisible(WindowInsets.Type.navigationBars())) {
                        // Keep at most one pending re-hide, and give up after
                        // a few consecutive attempts (the system may be
                        // keeping the bars up deliberately); the counter
                        // resets on the next resume / focus gain.
                        v.removeCallbacks(immersiveRehideRunnable);
                        if (immersiveRehideAttempts < IMMERSIVE_REHIDE_MAX_ATTEMPTS) {
                            immersiveRehideAttempts++;
                            v.postDelayed(immersiveRehideRunnable, 1500);
                        }
                    } else {
                        immersiveRehideAttempts = 0;
                        v.removeCallbacks(immersiveRehideRunnable);
                    }
                }
                return v.onApplyWindowInsets(insets);
            });
        }

        decorView.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    void requestHighRefreshRate() {
        Window window = activity.getWindow();
        if (window == null) {
            return;
        }

        Display display = activity.getWindowManager().getDefaultDisplay();
        if (display == null) {
            return;
        }

        final int displayId = display.getDisplayId();
        android.view.WindowManager.LayoutParams params = window.getAttributes();

        // Fast path for the steady state (every resume, every focus gain): the
        // window already carries the request computed for this display and the
        // panel is running at it, so there is nothing to enumerate and nothing
        // to write. getRefreshRate() reads the current mode off the cached
        // DisplayInfo, which doubles as the cache check — if the mode list
        // changed under us our mode id is ignored, the panel reports a
        // different rate, and the recompute below runs.
        if (displayId == cachedModeDisplayId
                && cachedModeId != 0
                && params.preferredDisplayModeId == cachedModeId
                && params.preferredRefreshRate == cachedModeRefreshRate
                && display.getRefreshRate() >= cachedModeRefreshRate - 0.5f) {
            return;
        }

        float bestRefreshRate = 0.0f;
        int bestModeId = 0;
        // getSupportedModes is API 23; minSdk is 28, so the pre-M fallback that
        // used to live here (display.getRefreshRate()) was unreachable.
        for (Display.Mode mode : display.getSupportedModes()) {
            if (mode.getRefreshRate() > bestRefreshRate) {
                bestRefreshRate = mode.getRefreshRate();
                bestModeId = mode.getModeId();
            }
        }

        if (bestRefreshRate <= 0.0f) {
            return;
        }

        cachedModeDisplayId = displayId;
        cachedModeRefreshRate = bestRefreshRate;
        cachedModeId = bestModeId;

        // Read-compare-write, same as the cutout mode above: setAttributes
        // relayouts the SDL surface and the overlay, so only write when a
        // field really differs. The floats come from the same Display.Mode
        // both times, so the comparison is exact.
        boolean modeIdWanted = bestModeId != 0;
        if (params.preferredRefreshRate == bestRefreshRate
                && (!modeIdWanted || params.preferredDisplayModeId == bestModeId)) {
            return;
        }

        params.preferredRefreshRate = bestRefreshRate;
        if (modeIdWanted) {
            params.preferredDisplayModeId = bestModeId;
        }
        window.setAttributes(params);

        Log.i(TAG, "Requested display refresh rate " + bestRefreshRate + " Hz modeId=" + bestModeId);
        DeviceLog.append("Requested display refresh rate " + bestRefreshRate + " Hz modeId=" + bestModeId);
    }
}
