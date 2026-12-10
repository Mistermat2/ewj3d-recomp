package io.github.ewj3drecomp;

import android.content.ClipData;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Imports picked ROM / mod files off the UI thread.
 *
 * onActivityResult hands the picked Uri(s) straight to this class and
 * returns; copying, byte-order normalization, and the native completion
 * callbacks (nativeOnFileDialogResult / nativeOnFileDialogMultipleResult)
 * all run on a single background worker thread.
 */
final class RomImporter {
    private static final String TAG = "RomImporter";
    // Largest retail N64 ROM is 64 MB; anything bigger is not a ROM.
    private static final long MAX_ROM_SIZE_BYTES = 64L * 1024 * 1024;
    private static final int COPY_CHUNK_BYTES = 1024 * 1024;   // multiple of 4 keeps swap chunks aligned

    private final EWJ3DActivity activity;
    private final File appDataDir;
    private final ExecutorService executor = Executors.newSingleThreadExecutor();
    // Set by shutdown(), which the activity calls before super.onDestroy()
    // joins the SDL thread. The worker can still be mid-copy at that point,
    // and its completion callback would then land in a native side that has
    // already been torn down (use-after-free). Every native call below goes
    // through notifyRomResult/notifyModResult, which drop once this is set.
    // volatile: written on the UI thread, read on the worker thread. Reads
    // outside nativeCallLock (the two import entry points) are advisory
    // fast-path checks; the ones that gate an actual native call hold the lock.
    private volatile boolean nativeCallsDisabled;
    // Serialises "is native still alive?" against "make the native call", so
    // shutdown() cannot slip between a worker's check and its JNI call.
    private final Object nativeCallLock = new Object();

    RomImporter(EWJ3DActivity activity, File appDataDir) {
        this.activity = activity;
        this.appDataDir = appDataDir;
    }

    void importRom(Uri uri) {
        if (nativeCallsDisabled) {
            Log.w(TAG, "ROM import requested after shutdown; ignoring");
            return;
        }
        executor.execute(() -> doImportRom(uri));
    }

    void importMods(Intent data) {
        if (nativeCallsDisabled) {
            Log.w(TAG, "Mod import requested after shutdown; ignoring");
            return;
        }
        executor.execute(() -> doImportMods(data));
    }

    void shutdown() {
        // Order matters: silence the native callbacks first, then stop
        // accepting work. Graceful shutdown() (not shutdownNow()) still lets
        // an in-flight copy finish writing its file; it just can no longer
        // report the result to native.
        //
        // shutdown() and the two import entry points are all called from the
        // UI thread (onDestroy / onActivityResult), so the flag check above
        // cannot race this into a RejectedExecutionException.
        //
        // Synchronized on nativeCallLock, and so are the two notify helpers.
        // A plain volatile flag would still leave a window: a worker can pass
        // the check, lose the CPU, and make its native call after onDestroy has
        // gone on to join the SDL thread — which is the use-after-free this
        // guard exists to prevent. Holding the lock here means that once
        // shutdown() returns, no native call is in progress and none can start.
        // The wait is bounded by one JNI call, and onDestroy already blocks on
        // the far longer SDL thread join.
        synchronized (nativeCallLock) {
            nativeCallsDisabled = true;
        }
        executor.shutdown();
    }

    private void notifyRomResult(boolean success, String path) {
        synchronized (nativeCallLock) {
            if (nativeCallsDisabled) {
                Log.w(TAG, "Dropping ROM import result after shutdown (success=" + success + ")");
                DeviceLog.append("Dropping ROM import result after shutdown (success=" + success + ")");
                return;
            }
            EWJ3DActivity.nativeOnFileDialogResult(success, path);
        }
    }

    private void notifyModResult(boolean success, String[] paths) {
        synchronized (nativeCallLock) {
            if (nativeCallsDisabled) {
                Log.w(TAG, "Dropping mod import result after shutdown (success=" + success + ")");
                DeviceLog.append("Dropping mod import result after shutdown (success=" + success + ")");
                return;
            }
            EWJ3DActivity.nativeOnFileDialogMultipleResult(success, paths);
        }
    }

    private void doImportRom(Uri uri) {
        File outputFile = null;
        try {
            DeviceLog.append("handlePickedFile uri=" + uri);

            long reportedSize = queryFileSize(uri);
            if (reportedSize > MAX_ROM_SIZE_BYTES) {
                DeviceLog.append("Rejected picked file: reported size " + reportedSize
                        + " exceeds the 64 MB N64 ROM limit");
                notifyRomResult(false, null);
                return;
            }

            File romDir = getRomDir();
            if (!romDir.exists() && !romDir.mkdirs()) {
                throw new IOException("Failed to create ROM dir: " + romDir);
            }

            String displayName = getDisplayName(uri);
            DeviceLog.append("Picked file displayName=" + displayName);
            outputFile = uniqueFileForName(romDir, sanitizeFileName(displayName));

            copyUriToFile(uri, outputFile, MAX_ROM_SIZE_BYTES);

            Log.i(TAG, "Copied selected file to " + outputFile.getAbsolutePath());

            // Normalize to native .z64 byte order in place so the native ROM
            // validation accepts v64/n64-ordered dumps too.
            String romFormat = normalizeRomInPlace(outputFile);
            DeviceLog.append("Picked ROM at " + outputFile.getAbsolutePath()
                    + " size=" + outputFile.length() + " sourceFormat=" + romFormat);

            DeviceLog.append("Calling nativeOnFileDialogResult");
            notifyRomResult(true, outputFile.getAbsolutePath());
            DeviceLog.append("nativeOnFileDialogResult returned");
        } catch (RomTooLargeException e) {
            if (outputFile != null) {
                outputFile.delete();
            }
            DeviceLog.append("Rejected picked file: larger than the 64 MB N64 ROM limit (" + uri + ")");
            notifyRomResult(false, null);
        } catch (Exception e) {
            Log.e(TAG, "Failed to import selected file", e);
            DeviceLog.append("Failed to import selected file", e);
            notifyRomResult(false, "");
        }
    }

    private void doImportMods(Intent data) {
        try {
            File importDir = getModImportDir();
            ArrayList<String> paths = new ArrayList<>();
            ClipData clipData = data.getClipData();

            if (clipData != null) {
                for (int i = 0; i < clipData.getItemCount(); i++) {
                    Uri uri = clipData.getItemAt(i).getUri();
                    if (uri != null) {
                        paths.add(copyPickedModFile(uri, importDir));
                    }
                }
            } else if (data.getData() != null) {
                paths.add(copyPickedModFile(data.getData(), importDir));
            }

            if (paths.isEmpty()) {
                DeviceLog.append("Mod import produced no files");
                notifyModResult(false, new String[0]);
                return;
            }

            notifyModResult(true, paths.toArray(new String[0]));
        } catch (Exception e) {
            Log.e(TAG, "Failed to import selected mod file(s)", e);
            DeviceLog.append("Failed to import selected mod file(s)", e);
            notifyModResult(false, new String[0]);
        }
    }

    private String copyPickedModFile(Uri uri, File importDir) throws IOException {
        String displayName = getDisplayName(uri);
        File outputFile = uniqueFileForName(importDir, sanitizeFileName(displayName));

        copyUriToFile(uri, outputFile, Long.MAX_VALUE);

        Log.i(TAG, "Copied selected mod file to " + outputFile.getAbsolutePath());
        return outputFile.getAbsolutePath();
    }

    private void copyUriToFile(Uri uri, File outputFile, long maxBytes) throws IOException {
        try (InputStream input = activity.getContentResolver().openInputStream(uri);
             FileOutputStream output = new FileOutputStream(outputFile)) {
            if (input == null) {
                throw new IOException("Content resolver returned null stream for " + uri);
            }

            byte[] buffer = new byte[COPY_CHUNK_BYTES];
            long total = 0;
            int bytesRead;
            while ((bytesRead = input.read(buffer)) != -1) {
                total += bytesRead;
                if (total > maxBytes) {
                    throw new RomTooLargeException("Stream exceeds " + maxBytes + " bytes: " + uri);
                }
                output.write(buffer, 0, bytesRead);
            }
        }
    }

    // Normalizes a ROM to native big-endian .z64 byte order in place.
    // N64 dumps circulate in three layouts, identified by the first word:
    //   z64 (native)      80 37 12 40
    //   v64 (16-bit swap) 37 80 40 12
    //   n64 (32-bit LE)   40 12 37 80
    // librecomp's hash check only accepts native order. Streams through a
    // fixed-size chunk buffer into a temp file (then renames over the
    // original) so the whole ROM is never held in memory at once.
    private static String normalizeRomInPlace(File romFile) throws IOException {
        byte[] header = new byte[4];
        try (FileInputStream input = new FileInputStream(romFile)) {
            int off = 0;
            while (off < header.length) {
                int r = input.read(header, off, header.length - off);
                if (r < 0) break;
                off += r;
            }
            if (off < header.length) {
                throw new IOException("Picked file is too small to be an N64 ROM");
            }
        }

        int w0 = header[0] & 0xFF, w1 = header[1] & 0xFF, w2 = header[2] & 0xFF, w3 = header[3] & 0xFF;
        String format;
        if (w0 == 0x80 && w1 == 0x37) {
            format = "z64";
        } else if (w0 == 0x37 && w1 == 0x80) {
            format = "v64";
        } else if (w0 == 0x40 && w1 == 0x12 && w2 == 0x37 && w3 == 0x80) {
            format = "n64";
        } else {
            format = "unknown";
        }

        if (!format.equals("v64") && !format.equals("n64")) {
            return format;   // z64 / unknown pass through untouched
        }

        File tempFile = new File(romFile.getParentFile(), romFile.getName() + ".byteswap.tmp");
        try {
            try (FileInputStream input = new FileInputStream(romFile);
                 FileOutputStream output = new FileOutputStream(tempFile)) {
                byte[] buffer = new byte[COPY_CHUNK_BYTES];
                int filled = 0;
                int read;
                while ((read = input.read(buffer, filled, buffer.length - filled)) != -1) {
                    filled += read;
                    if (filled == buffer.length) {
                        swapChunk(buffer, filled, format);
                        output.write(buffer, 0, filled);
                        filled = 0;
                    }
                }
                if (filled > 0) {
                    swapChunk(buffer, filled, format);
                    output.write(buffer, 0, filled);
                }
            }

            if (!tempFile.renameTo(romFile)) {
                // POSIX rename replaces in place; fall back for filesystems
                // that refuse to clobber the destination.
                if (!romFile.delete() || !tempFile.renameTo(romFile)) {
                    throw new IOException("Failed to replace ROM with byte-swapped copy: " + romFile);
                }
            }
        } finally {
            tempFile.delete();   // no-op after a successful rename
        }
        return format;
    }

    // Same boundary semantics as the previous in-memory swap: v64 swaps byte
    // pairs (trailing odd byte untouched), n64 reverses 4-byte words
    // (trailing <4 bytes untouched). Chunks are a multiple of 4 bytes, so
    // only the final chunk can be partial and the tail handling matches.
    private static void swapChunk(byte[] data, int length, String format) {
        if (format.equals("v64")) {
            for (int i = 0; i + 1 < length; i += 2) {
                byte t = data[i]; data[i] = data[i + 1]; data[i + 1] = t;
            }
        } else {
            for (int i = 0; i + 3 < length; i += 4) {
                byte t0 = data[i]; byte t1 = data[i + 1];
                data[i] = data[i + 3]; data[i + 1] = data[i + 2];
                data[i + 2] = t1; data[i + 3] = t0;
            }
        }
    }

    private File getRomDir() {
        return new File(appDataDir, "roms");
    }

    private File getModImportDir() {
        File importDir = new File(activity.getCacheDir(), "mod_imports");
        if (!importDir.exists() && !importDir.mkdirs()) {
            Log.w(TAG, "Failed to create mod import dir: " + importDir);
        }
        return importDir;
    }

    private long queryFileSize(Uri uri) {
        try (Cursor cursor = activity.getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int sizeIndex = cursor.getColumnIndex(OpenableColumns.SIZE);
                if (sizeIndex >= 0 && !cursor.isNull(sizeIndex)) {
                    return cursor.getLong(sizeIndex);
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Unable to query size for " + uri, e);
        }
        return -1;   // unknown; the copy loop still enforces the cap
    }

    private String getDisplayName(Uri uri) {
        try (Cursor cursor = activity.getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (nameIndex >= 0) {
                    String name = cursor.getString(nameIndex);
                    if (name != null && !name.isEmpty()) {
                        return name;
                    }
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Unable to query display name for " + uri, e);
        }

        String fallback = uri.getLastPathSegment();
        return fallback == null || fallback.isEmpty() ? "selected.rom" : fallback;
    }

    private static String sanitizeFileName(String name) {
        String sanitized = name.replaceAll("[\\\\/:*?\"<>|]", "_").trim();
        return sanitized.isEmpty() ? "selected.rom" : sanitized;
    }

    private static File uniqueFileForName(File dir, String name) {
        File candidate = new File(dir, name);
        if (!candidate.exists()) {
            return candidate;
        }

        int dot = name.lastIndexOf('.');
        String base = dot > 0 ? name.substring(0, dot) : name;
        String extension = dot > 0 ? name.substring(dot) : "";
        int index = 1;
        do {
            candidate = new File(dir, base + "-" + index + extension);
            index++;
        } while (candidate.exists());
        return candidate;
    }

    private static final class RomTooLargeException extends IOException {
        RomTooLargeException(String message) {
            super(message);
        }
    }
}
