package io.github.ewj3drecomp;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.util.Log;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * SDL activity for Earthworm Jim 3D: Recompiled.
 *
 * Based on the activity of HarvestMoon64Recomp's Android port (GPL-3.0), reduced to what a handheld
 * with physical controls needs: asset extraction, data paths, the ROM picker and the surface/audio
 * lifecycle. No touch overlay and no second-screen support.
 */
public class EWJ3DActivity extends SDLActivity {
    private static final String TAG = "EWJ3DActivity";
    private static final int REQUEST_OPEN_FILE = 0x5A64;
    private static final int REQUEST_OPEN_MOD_FILES = 0x5A66;
    // Package-private: DeviceLog's crash handler needs the live activity.
    static EWJ3DActivity currentActivity;

    // Called by SDLSurface when the window surface appears or goes away.
    public static native void nativeSetAndroidSurfaceReady(boolean ready);
    // Pause/clear the SDL audio device around backgrounding.
    public static native void nativeSetAppAudioActive(boolean active);
    // Package-private: RomImporter invokes these from its worker thread.
    static native void nativeOnFileDialogResult(boolean success, String path);
    static native void nativeOnFileDialogMultipleResult(boolean success, String[] paths);
    // Package-private: DeviceLog owns the log/crash file paths.
    static native void nativeSetLogPaths(String logPath, String crashPath);

    private RomImporter romImporter;
    private final DeviceLog deviceLog = new DeviceLog(this);
    private final RomStorage romStorage = new RomStorage(this);
    private final DisplayPolicy displayPolicy = new DisplayPolicy(this);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Log.i(TAG, "onCreate begin");
        currentActivity = this;
        displayPolicy.lockLandscape();
        DeviceLog.installJavaCrashHandler();

        romStorage.resolveDataDirs();
        File programDir = romStorage.getProgramDir();
        File appDataDir = romStorage.getAppDataDir();
        deviceLog.setupPersistentLogs(appDataDir);
        romImporter = new RomImporter(this, appDataDir);
        romStorage.createProgramAndModDirs();
        File nativeModLibDir = romStorage.getNativeModLibDir();
        romStorage.extractProgramAssets();

        try {
            super.onCreate(savedInstanceState);
        } catch (Throwable throwable) {
            DeviceLog.writeCrash("Crash during SDLActivity.onCreate", throwable);
            throw throwable;
        }
        deviceLog.configureNativeLogging();

        displayPolicy.lockLandscape();
        displayPolicy.applyImmersiveFullscreen();
        displayPolicy.requestHighRefreshRate();

        // Read by the native side (recompui, RT64, librecomp) before SDL_main starts using them.
        nativeSetenv("APP_PROGRAM_PATH", programDir.getAbsolutePath());
        nativeSetenv("APP_FOLDER_PATH", appDataDir.getAbsolutePath());
        nativeSetenv("APP_NATIVE_LIBS_PATH", nativeModLibDir.getAbsolutePath());
        DeviceLog.append("APP_PROGRAM_PATH=" + programDir.getAbsolutePath());
        DeviceLog.append("APP_FOLDER_PATH=" + appDataDir.getAbsolutePath());

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        // SDL asks for "full user" rotation when it creates a resizable window, which turns a
        // portrait-native handheld (the K56 panel is 1080x1920) sideways. This game is landscape only.
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    @Override
    protected String getMainFunction() {
        return "SDL_main";
    }

    @Override
    protected void onResume() {
        super.onResume();
        displayPolicy.lockLandscape();
        displayPolicy.resetImmersiveRehideAttempts();
        displayPolicy.applyImmersiveFullscreen();
        displayPolicy.requestHighRefreshRate();
        nativeSetAppAudioActive(true);
    }

    @Override
    protected void onPause() {
        // Before super.onPause(): the audio path queues samples from the game thread, so the device
        // has to be stopped while that thread can still be told.
        nativeSetAppAudioActive(false);
        super.onPause();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (hasFocus) {
            displayPolicy.resetImmersiveRehideAttempts();
            displayPolicy.applyImmersiveFullscreen();
            displayPolicy.requestHighRefreshRate();
        }
        super.onWindowFocusChanged(hasFocus);
    }

    @Override
    protected void onDestroy() {
        if (currentActivity == this) {
            currentActivity = null;
        }
        DeviceLog.append("onDestroy");
        if (romImporter != null) {
            // Before super.onDestroy(): stops an import worker's completion callback from reaching
            // a native side whose thread has been joined.
            romImporter.shutdown();
        }
        super.onDestroy();
    }

    // Called from native code (recompui file dialog bridge).
    public static void openFileDialog() {
        EWJ3DActivity activity = currentActivity;
        if (activity == null) {
            nativeOnFileDialogResult(false, "");
            return;
        }

        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                activity.startActivityForResult(intent, REQUEST_OPEN_FILE);
            } catch (Exception e) {
                DeviceLog.append("Failed to launch file picker", e);
                nativeOnFileDialogResult(false, "");
            }
        });
    }

    // Called from native code (recompui file dialog bridge).
    public static void openModFileDialog() {
        EWJ3DActivity activity = currentActivity;
        if (activity == null) {
            nativeOnFileDialogMultipleResult(false, new String[0]);
            return;
        }

        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                activity.startActivityForResult(intent, REQUEST_OPEN_MOD_FILES);
            } catch (Exception e) {
                DeviceLog.append("Failed to launch mod file picker", e);
                nativeOnFileDialogMultipleResult(false, new String[0]);
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQUEST_OPEN_FILE) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                // Copy + byte-swap run on RomImporter's worker thread.
                romImporter.importRom(data.getData());
            } else {
                nativeOnFileDialogResult(false, "");
            }
            return;
        }

        if (requestCode == REQUEST_OPEN_MOD_FILES) {
            if (resultCode == Activity.RESULT_OK && data != null) {
                romImporter.importMods(data);
            } else {
                nativeOnFileDialogMultipleResult(false, new String[0]);
            }
            return;
        }

        super.onActivityResult(requestCode, resultCode, data);
    }

    // Package-private: DeviceLog stamps it into the crash report.
    String getAndroidVersionName() {
        try {
            PackageInfo packageInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
            if (packageInfo.versionName != null) {
                return packageInfo.versionName;
            }
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "Failed to read package version", e);
        }
        return "0.1.0";
    }
}
