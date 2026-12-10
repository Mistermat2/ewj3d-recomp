package io.github.ewj3drecomp;

import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

/**
 * On-disk layout: the app-scoped data root the native side also uses
 * (APP_FOLDER_PATH), the extracted program assets, and the native mod library
 * directory.
 *
 * RomImporter owns the picked-file side (copy + byte-order normalization);
 * this class owns the directories those files land in.
 */
final class RomStorage {
    // Same tag the activity used before the split, so logcat filters still match.
    private static final String TAG = "EWJ3DActivity";
    // Sentinel tag meaning "this build could not be identified" — never
    // written as a marker, so it can never satisfy a later cache check.
    private static final String ASSET_TAG_UNKNOWN = "unknown";
    private static final String[] USER_DATA_SUBDIRS = {
            "mods",
            "mod_config",
            "roms",
            "saves"
    };

    private final EWJ3DActivity activity;
    private File programDir;
    private File appDataDir;
    private File nativeModLibDir;

    RomStorage(EWJ3DActivity activity) {
        this.activity = activity;
    }

    File getProgramDir() {
        return programDir;
    }

    File getAppDataDir() {
        return appDataDir;
    }

    File getNativeModLibDir() {
        return nativeModLibDir;
    }

    void resolveDataDirs() {
        programDir = new File(activity.getFilesDir(), "program");
        appDataDir = resolveAppDataDir();
        prepareAppDataDir(appDataDir);
    }

    void createProgramAndModDirs() {
        nativeModLibDir = new File(activity.getCodeCacheDir(), "native_mods");
        if (!programDir.exists() && !programDir.mkdirs()) {
            Log.w(TAG, "Failed to create program dir: " + programDir);
            DeviceLog.append("Failed to create program dir: " + programDir);
        }
        if (!nativeModLibDir.exists() && !nativeModLibDir.mkdirs()) {
            Log.w(TAG, "Failed to create native mod library dir: " + nativeModLibDir);
            DeviceLog.append("Failed to create native mod library dir: " + nativeModLibDir);
        }
    }

    void extractProgramAssets() {
        // Re-extracting ~4.3 MB of program assets on every cold start is
        // wasted I/O, so a marker file skips the copy until the payload
        // actually changes.
        //
        // The marker used to be keyed on versionCode alone, which is wrong for
        // the way this app is actually built: development rebuilds keep the
        // same versionCode, so a freshly installed APK found the old marker and
        // silently kept running the PREVIOUS build's assets. That is a
        // debugging trap — the code is new and the data is not.
        //
        // Keyed on install identity instead. lastUpdateTime is stamped by the
        // package manager on every install and reinstall, same version or not,
        // and it costs one PackageManager call rather than hashing 4.3 MB on
        // the startup path. Assets can only change by installing a new APK
        // (they live inside it), so this is exact for the question being asked
        // and not merely a heuristic.
        String payloadTag = getAssetPayloadTag();
        // When the build cannot be identified there is no marker that would be
        // honest to write: caching under a placeholder name would make the
        // SECOND unidentifiable launch skip the copy on no evidence at all.
        // Extract every time instead, and leave no marker behind.
        boolean cacheable = !ASSET_TAG_UNKNOWN.equals(payloadTag);
        File programAssetsMarker = new File(programDir, ".program_assets_" + payloadTag);

        if (cacheable && programAssetsMarker.exists()) {
            Log.i(TAG, "bundled program assets already extracted; skipping copy");
            DeviceLog.append("Bundled program assets already extracted (marker " + programAssetsMarker.getName() + ")");
        } else {
            try {
                Log.i(TAG, "extracting bundled program assets");
                DeviceLog.append("Extracting bundled program assets");
                copyAssetTree("program", programDir);
                if (cacheable) {
                    new FileOutputStream(programAssetsMarker).close();
                    deleteStaleAssetMarkers(programAssetsMarker);
                }
                Log.i(TAG, "bundled program assets extracted");
                DeviceLog.append("Bundled program assets extracted");
            } catch (IOException e) {
                // Drop the marker so the next launch retries a full extract.
                programAssetsMarker.delete();
                Log.e(TAG, "Failed to extract bundled program assets", e);
                DeviceLog.append("Failed to extract bundled program assets", e);
            }
        }
    }

    // Identifies the installed APK, and therefore the assets inside it.
    // versionCode is kept in the name so the marker stays readable when
    // someone lists the directory; lastUpdateTime is the part that actually
    // distinguishes two builds of the same version.
    private String getAssetPayloadTag() {
        try {
            PackageInfo packageInfo = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0);
            return "v" + packageInfo.getLongVersionCode() + "_" + packageInfo.lastUpdateTime;
        } catch (PackageManager.NameNotFoundException e) {
            // Cannot identify the build, so cannot prove the cached assets
            // match it. Return a tag that never matches an existing marker:
            // re-extracting costs a few seconds, stale assets cost a debugging
            // session.
            Log.w(TAG, "Failed to read package info; forcing asset re-extract", e);
            return ASSET_TAG_UNKNOWN;
        }
    }

    // Old markers would otherwise pile up, one per install, and a directory
    // full of them makes it impossible to see at a glance which build the
    // extracted assets belong to.
    private void deleteStaleAssetMarkers(File keep) {
        File[] existing = programDir.listFiles((dir, name) -> name.startsWith(".program_assets_"));
        if (existing == null) {
            return;
        }
        for (File marker : existing) {
            if (!marker.equals(keep) && !marker.delete()) {
                Log.w(TAG, "Failed to delete stale asset marker " + marker.getName());
            }
        }
    }

    private void copyAssetTree(String assetPath, File outputDir) throws IOException {
        AssetManager assetManager = activity.getAssets();
        String[] children = assetManager.list(assetPath);
        if (children == null || children.length == 0) {
            copyAssetFile(assetPath, outputDir);
            return;
        }

        if (!outputDir.exists() && !outputDir.mkdirs()) {
            throw new IOException("Failed to create directory " + outputDir);
        }

        for (String child : children) {
            String childAssetPath = assetPath + "/" + child;
            File childOutput = new File(outputDir, child);
            copyAssetTree(childAssetPath, childOutput);
        }
    }

    private void copyAssetFile(String assetPath, File outputFile) throws IOException {
        File parent = outputFile.getParentFile();
        if (parent != null && !parent.exists() && !parent.mkdirs()) {
            throw new IOException("Failed to create directory " + parent);
        }

        try (InputStream input = activity.getAssets().open(assetPath);
             FileOutputStream output = new FileOutputStream(outputFile)) {
            byte[] buffer = new byte[64 * 1024];
            int bytesRead;
            while ((bytesRead = input.read(buffer)) != -1) {
                output.write(buffer, 0, bytesRead);
            }
        }
    }

    private File resolveAppDataDir() {
        // App-scoped external storage: user-browsable over USB/files app under
        // Android/data, requires zero permissions on every API level. The Java
        // and native sides MUST agree on this root (native gets it via
        // APP_FOLDER_PATH) — a mismatch shows up as black screen + force close.
        File external = activity.getExternalFilesDir(null);
        File base = (external != null) ? external : new File(activity.getFilesDir(), "data");
        Log.i(TAG, "Using app-scoped data dir: " + base.getAbsolutePath());
        return base;
    }

    private void prepareAppDataDir(File dataDir) {
        if (!dataDir.exists() && !dataDir.mkdirs()) {
            Log.w(TAG, "Failed to create app data dir: " + dataDir);
            return;
        }

        for (String subdir : USER_DATA_SUBDIRS) {
            File child = new File(dataDir, subdir);
            if (!child.exists() && !child.mkdirs()) {
                Log.w(TAG, "Failed to create app data subdir: " + child);
            }
        }
    }
}
