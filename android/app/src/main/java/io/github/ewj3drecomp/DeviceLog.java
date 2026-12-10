package io.github.ewj3drecomp;

import android.os.Build;
import android.util.Log;

import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.Date;
import java.util.Locale;

/**
 * Persistent on-device log file and Java crash report.
 *
 * The activity owns the single instance (created before onCreate runs) and the
 * rest of the package logs through the static {@link #append} helpers, which
 * no-op until {@link #setupPersistentLogs} has resolved the log file — exactly
 * what the old {@code logFile == null} guard did.
 *
 * Writes are asynchronous: the caller stamps the timestamp on its own thread
 * (so the line records when the event happened, not when it reached the disk)
 * and hands the finished text to a single background writer. Nothing opens the
 * file on the UI thread any more — around fifteen lines are logged during cold
 * start, all of them before the window is shown, and JNI/native threads log
 * here too.
 *
 * {@link #writeJavaCrash} is the deliberate exception: it runs while the
 * process is dying, so it flushes the queued backlog and its own entry
 * straight through on the calling thread before returning.
 */
final class DeviceLog {
    // Same tag the activity used before the split, so logcat filters still match.
    private static final String TAG = "EWJ3DActivity";
    private static final String LOG_FILE_NAME = "EWJ3DRecompiled.log";
    private static final String CRASH_FILE_NAME = "EWJ3DRecompiled_crash.txt";
    // Bound the backlog: if the writer ever stalls (full disk, slow storage)
    // the queue must not grow without limit. Overflow is counted and reported
    // in the file rather than vanishing silently.
    private static final int MAX_PENDING_ENTRIES = 512;

    // SimpleDateFormat is not thread safe, and parsing the pattern is the
    // expensive part of it — one instance per logging thread, reused forever.
    private static final ThreadLocal<SimpleDateFormat> TIMESTAMP_FORMAT =
            new ThreadLocal<SimpleDateFormat>() {
                @Override
                protected SimpleDateFormat initialValue() {
                    return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS", Locale.US);
                }
            };

    private static volatile DeviceLog instance;
    private static Thread.UncaughtExceptionHandler previousUncaughtExceptionHandler;
    private static boolean javaCrashHandlerInstalled;

    private final EWJ3DActivity activity;
    // Guards the queue only; producers never hold it across file I/O.
    private final Object pendingLock = new Object();
    // Guards the log file. Both the writer thread and the synchronous crash
    // path drain the queue while holding it, so their batches can never
    // interleave and FIFO order survives across both paths.
    private final Object fileLock = new Object();
    private final ArrayDeque<String> pendingEntries = new ArrayDeque<>();
    private int droppedEntries;
    private Thread writerThread;
    // Read from arbitrary logging threads once setupPersistentLogs has run.
    private volatile File logFile;
    private volatile File crashFile;

    DeviceLog(EWJ3DActivity activity) {
        this.activity = activity;
        instance = this;
    }

    static void append(String message) {
        DeviceLog log = instance;
        if (log != null) {
            log.appendLog(message);
        }
    }

    static void append(String message, Throwable throwable) {
        DeviceLog log = instance;
        if (log != null) {
            log.appendLog(message, throwable);
        }
    }

    static void writeCrash(String message, Throwable throwable) {
        DeviceLog log = instance;
        if (log != null) {
            log.writeJavaCrash(message, throwable);
        }
    }

    void setupPersistentLogs(File appDataDir) {
        logFile = new File(appDataDir, LOG_FILE_NAME);
        crashFile = new File(appDataDir, CRASH_FILE_NAME);
        startWriterThread();
        appendLog("");
        appendLog("==== Earthworm Jim 3D: Recompiled Android startup ====");
        appendLog("Device=" + Build.MANUFACTURER + " " + Build.MODEL
                + " SDK=" + Build.VERSION.SDK_INT
                + " ABI=" + Build.SUPPORTED_ABIS[0]);
    }

    static void installJavaCrashHandler() {
        if (javaCrashHandlerInstalled) {
            return;
        }

        javaCrashHandlerInstalled = true;
        previousUncaughtExceptionHandler = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            EWJ3DActivity activity = EWJ3DActivity.currentActivity;
            if (activity != null) {
                writeCrash("Uncaught Java exception on " + thread.getName(), throwable);
            }
            if (previousUncaughtExceptionHandler != null) {
                previousUncaughtExceptionHandler.uncaughtException(thread, throwable);
            } else {
                System.exit(2);
            }
        });
    }

    void configureNativeLogging() {
        try {
            EWJ3DActivity.nativeSetLogPaths(logFile.getAbsolutePath(), crashFile.getAbsolutePath());
        } catch (UnsatisfiedLinkError error) {
            appendLog("Native logging is unavailable", error);
        }
    }

    private void appendLog(String message) {
        if (logFile == null) {
            return;
        }

        enqueue(timestamp() + " " + message + "\n");
    }

    private void appendLog(String message, Throwable throwable) {
        if (logFile == null) {
            return;
        }

        enqueue(formatEntry(message, throwable));
    }

    private void writeJavaCrash(String message, Throwable throwable) {
        // The process is dying, so nothing here may be queued. Take the
        // backlog down with us first — the run-up to the crash is exactly what
        // makes the report readable — then the crash entry itself.
        String crashEntry = formatEntry(message, throwable);
        synchronized (fileLock) {
            writeBatchLocked(crashEntry);
        }

        File targetCrashFile = crashFile != null ? crashFile : new File(activity.getFilesDir(), CRASH_FILE_NAME);
        File parent = targetCrashFile.getParentFile();
        if (parent != null && !parent.exists()) {
            parent.mkdirs();
        }

        try (PrintWriter writer = new PrintWriter(new FileWriter(targetCrashFile, false))) {
            writer.println("Earthworm Jim 3D: Recompiled Android crash");
            writer.println(timestamp());
            writer.println(message);
            writer.println("Device: " + Build.MANUFACTURER + " " + Build.MODEL);
            writer.println("Android SDK: " + Build.VERSION.SDK_INT);
            writer.println("App version: " + activity.getAndroidVersionName());
            writer.println();
            throwable.printStackTrace(writer);
        } catch (IOException e) {
            Log.w(TAG, "Failed to write crash file", e);
        }
    }

    private void enqueue(String entry) {
        synchronized (pendingLock) {
            if (pendingEntries.size() >= MAX_PENDING_ENTRIES) {
                droppedEntries++;
            } else {
                pendingEntries.add(entry);
            }
            pendingLock.notify();   // single consumer
        }
    }

    private void startWriterThread() {
        if (writerThread != null) {
            return;
        }

        // Daemon: the log must never keep the process alive, and the crash
        // path does not depend on this thread being scheduled.
        Thread thread = new Thread(this::runWriterLoop, "ewj3d-devicelog");
        thread.setDaemon(true);
        thread.setPriority(Thread.MIN_PRIORITY);
        writerThread = thread;
        thread.start();
    }

    private void runWriterLoop() {
        while (true) {
            try {
                synchronized (pendingLock) {
                    while (pendingEntries.isEmpty()) {
                        pendingLock.wait();
                    }
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                flushPending();
                return;
            }
            // Drain on wake: a burst enqueued while the previous batch was
            // being written collapses into one open/write/close, and an idle
            // queue reaches the disk immediately, so tailing the file works.
            flushPending();
        }
    }

    private void flushPending() {
        synchronized (fileLock) {
            writeBatchLocked(null);
        }
    }

    /** Must hold {@link #fileLock}: drains the queue and appends it in one open. */
    private void writeBatchLocked(String trailingEntry) {
        File target = logFile;
        if (target == null) {
            return;
        }

        String[] batch;
        int dropped;
        synchronized (pendingLock) {
            if (pendingEntries.isEmpty() && trailingEntry == null) {
                return;
            }
            batch = pendingEntries.toArray(new String[0]);
            pendingEntries.clear();
            dropped = droppedEntries;
            droppedEntries = 0;
        }

        try (FileWriter writer = new FileWriter(target, true)) {
            for (String entry : batch) {
                writer.write(entry);
            }
            if (dropped > 0) {
                writer.write(timestamp() + " (" + dropped + " log lines dropped: writer backlog)\n");
            }
            if (trailingEntry != null) {
                writer.write(trailingEntry);
            }
        } catch (IOException e) {
            Log.w(TAG, "Failed to write persistent log", e);
        }
    }

    // Byte-identical to the old "print timestamp, space, println message,
    // printStackTrace" sequence, just built in memory instead of on the file.
    private static String formatEntry(String message, Throwable throwable) {
        StringWriter buffer = new StringWriter(256);
        PrintWriter writer = new PrintWriter(buffer);
        writer.print(timestamp());
        writer.print(" ");
        writer.println(message);
        throwable.printStackTrace(writer);
        writer.flush();
        return buffer.toString();
    }

    private static String timestamp() {
        return TIMESTAMP_FORMAT.get().format(new Date());
    }
}
