package org.openxray;

import android.app.ActivityManager;
import android.content.Context;
import android.content.pm.ConfigurationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Environment;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.File;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.InputStreamReader;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.function.Predicate;
import java.util.regex.Pattern;

public class AppLog {

    private static final String TAG = "OpenXRay";
    private static final String APP_LOG_NAME = "openxray_app.log";
    private static final String LOGCAT_LOG_NAME = "openxray_logcat.log";

    private static final Object sLock = new Object();
    private static BufferedWriter sAppLogWriter = null;
    private static volatile File sCurrentLogDir = null;
    private static boolean sInitialized = false;
    private static Thread.UncaughtExceptionHandler sExceptionHandler;

    private static final ExecutorService sLogcatExecutor = Executors.newSingleThreadExecutor(task -> {
        Thread thread = new Thread(task, "LogcatCaptureThread");
        thread.setDaemon(true);
        return thread;
    });
    private static LogcatCapture sLogcatCapture;
    private static Future<?> sLogcatTask;

    private static void stopLogcatCapture() {
        if (sLogcatCapture != null) sLogcatCapture.stop();
        if (sLogcatTask != null) sLogcatTask.cancel(false);
        sLogcatCapture = null;
        sLogcatTask = null;
    }

    private static final Object sDateFormatLock = new Object();
    private static final SimpleDateFormat DATE_FORMAT = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS", Locale.US);

    private static String formatTimestamp(Date date) {
        // SimpleDateFormat is shared by UI, setup and logcat capture threads.
        // Release this lock before any log sink or the main logging lock.
        synchronized (sDateFormatLock) {
            return DATE_FORMAT.format(date);
        }
    }

    /**
     * Initializes the logging system.
     * Rotates existing logs to .bkp and starts the app log and logcat monitor.
     */
    public static void init(Context context, String customPath) {
        init(context, customPath, 0);
    }

    static void init(Context context, String customPath, long gameStartedAt) {
        synchronized (sLock) {
            File logDir = resolveLogDirectory(context, customPath);
            if (logDir == null) {
                Log.e(TAG, "Failed to resolve any writable log directory");
                return;
            }

            // If already initialized for this same directory, do nothing
            if (gameStartedAt == 0 && sInitialized && logDir.equals(sCurrentLogDir)) {
                return;
            }

            stopLogcatCapture();
            sInitialized = false;
            sCurrentLogDir = logDir;
            final long startedAt = gameStartedAt == 0 ? System.currentTimeMillis() : gameStartedAt;

            try {
                if (!logDir.exists()) {
                    logDir.mkdirs();
                }

                if (sAppLogWriter != null) {
                    try {
                        sAppLogWriter.flush();
                        sAppLogWriter.close();
                    } catch (Exception ignored) {}
                    sAppLogWriter = null;
                }

                File appLogFile = new File(logDir, APP_LOG_NAME);
                rotateLog(appLogFile);
                sAppLogWriter = new BufferedWriter(new FileWriter(appLogFile, false));
                sAppLogWriter.write(sessionHeader(android.os.Process.myPid(), startedAt));
                sAppLogWriter.newLine();
                sInitialized = true;

                installUncaughtExceptionHandler();
                writeSystemHeader(context, logDir);
                sLogcatCapture = new LogcatCapture(logDir, startedAt);
                sLogcatTask = sLogcatExecutor.submit(sLogcatCapture);

            } catch (Exception e) {
                Log.e(TAG, "Error initializing AppLog: " + e.getMessage(), e);
            }
        }
    }

    static String sessionHeader(int pid, long startedAt) {
        return "[OpenXRay session] started_ms=" + startedAt + " pid=" + pid;
    }

    private static void rotateLog(File file) throws ErrnoException {
        if (file.isFile() && file.length() > 0) {
            Os.rename(file.getAbsolutePath(), file.getAbsolutePath() + ".bkp");
        }
    }

    static File launcherLogDirectory(Context context) {
        return new File(context.getFilesDir(), "launcher-logs");
    }

    private static File resolveLogDirectory(Context context, String customPath) {
        if (customPath != null && !customPath.trim().isEmpty()) {
            File dir = new File(customPath.trim());
            if (dir.exists() || dir.mkdirs()) {
                return dir;
            }
        }

        File defaultDir = new File(Environment.getExternalStorageDirectory(), "OpenXRay");
        if (defaultDir.exists() || defaultDir.mkdirs()) {
            return defaultDir;
        }

        // Fallback to app external files dir if root storage not yet writable
        if (context != null) {
            File extFiles = context.getExternalFilesDir(null);
            if (extFiles != null && (extFiles.exists() || extFiles.mkdirs())) {
                return extFiles;
            }
            return context.getFilesDir();
        }

        return null;
    }

    private static synchronized void installUncaughtExceptionHandler() {
        final Thread.UncaughtExceptionHandler defaultHandler = Thread.getDefaultUncaughtExceptionHandler();
        if (sExceptionHandler != null && defaultHandler == sExceptionHandler) return;
        sExceptionHandler = (thread, throwable) -> {
            e("CRASH", "FATAL UNCAUGHT EXCEPTION in thread [" + thread.getName() + "]: " + throwable.getMessage(), throwable);
            flush();
            if (defaultHandler != null) {
                defaultHandler.uncaughtException(thread, throwable);
            }
        };
        Thread.setDefaultUncaughtExceptionHandler(sExceptionHandler);
    }

    private static void writeSystemHeader(Context context, File logDir) {
        StringBuilder sb = new StringBuilder();
        String sep = "================================================================================";
        String line = "--------------------------------------------------------------------------------";

        sb.append(sep).append("\n");
        sb.append("OpenXRay Application Diagnostics Log\n");
        sb.append("Generated at: ").append(formatTimestamp(new Date())).append("\n");

        if (context != null) {
            try {
                PackageInfo pInfo = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
                sb.append("Application: ").append(context.getPackageName())
                  .append(" (v").append(pInfo.versionName)
                  .append(", code: ").append(pInfo.versionCode).append(")\n");
            } catch (Exception ignored) {}
        }

        sb.append(line).append("\n");
        sb.append("[DEVICE HARDWARE & OS]\n");
        sb.append("Manufacturer:   ").append(Build.MANUFACTURER).append("\n");
        sb.append("Brand:          ").append(Build.BRAND).append("\n");
        sb.append("Model:          ").append(Build.MODEL).append("\n");
        sb.append("Device:         ").append(Build.DEVICE).append("\n");
        sb.append("Product:        ").append(Build.PRODUCT).append("\n");
        sb.append("Hardware:       ").append(Build.HARDWARE).append("\n");
        sb.append("Board:          ").append(Build.BOARD).append("\n");
        sb.append("Android OS:     ").append(Build.VERSION.RELEASE)
          .append(" (API ").append(Build.VERSION.SDK_INT).append(")\n");
        sb.append("Supported ABIs: ").append(Arrays.toString(Build.SUPPORTED_ABIS)).append("\n");
        sb.append("CPU Cores:      ").append(Runtime.getRuntime().availableProcessors()).append("\n");

        if (context != null) {
            try {
                ActivityManager am = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
                if (am != null) {
                    ActivityManager.MemoryInfo memInfo = new ActivityManager.MemoryInfo();
                    am.getMemoryInfo(memInfo);
                    sb.append("Total RAM:      ").append(memInfo.totalMem / (1024 * 1024)).append(" MB\n");
                    sb.append("Available RAM:  ").append(memInfo.availMem / (1024 * 1024)).append(" MB\n");
                    sb.append("Low Memory:     ").append(memInfo.lowMemory).append("\n");

                    ConfigurationInfo configInfo = am.getDeviceConfigurationInfo();
                    if (configInfo != null) {
                        sb.append("OpenGL ES Ver:  ").append(configInfo.getGlEsVersion()).append("\n");
                    }
                }
            } catch (Exception ignored) {}
        }

        sb.append(line).append("\n");
        sb.append("[STORAGE & PERMISSIONS]\n");
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            boolean hasAllFiles = Environment.isExternalStorageManager();
            sb.append("Storage Access Mode:    All Files Access (Android 11+)\n");
            sb.append("Storage Permission:     ").append(hasAllFiles ? "GRANTED (Full Access)" : "DENIED (Action Required)").append("\n");
        } else if (context != null) {
            boolean readStorage = context.checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
            boolean writeStorage = context.checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
            sb.append("READ_EXTERNAL_STORAGE:  ").append(readStorage ? "GRANTED" : "DENIED").append("\n");
            sb.append("WRITE_EXTERNAL_STORAGE: ").append(writeStorage ? "GRANTED" : "DENIED").append("\n");
        }
        sb.append("Log Directory:          ").append(logDir.getAbsolutePath()).append("\n");
        sb.append("Log Directory Writable: ").append(logDir.canWrite()).append("\n");
        sb.append("Free Storage Space:     ").append(logDir.getFreeSpace() / (1024 * 1024)).append(" MB\n");

        sb.append(line).append("\n");
        sb.append("[GAME DIRECTORY AUDIT]\n");
        File fsgame = new File(logDir, "fsgame.ltx");
        sb.append("fsgame.ltx:             ").append(fsgame.exists() ? "FOUND (" + fsgame.length() + " bytes)" : "MISSING").append("\n");
        if (fsgame.exists()) {
            // The engine mounts .db archives only for the folders listed in fsgame.ltx.
            // A retail/legacy file without $arch_dir* means "0 archives" and a dead engine.
            String fsgameText = readTextFile(fsgame);
            boolean hasArch = fsgameText != null && fsgameText.contains("$arch_dir$");
            sb.append("fsgame.ltx $arch_dir$:  ").append(hasArch ? "PRESENT" : "MISSING (archives will not be mounted!)").append("\n");
        }

        File engineLog = findEngineLog(logDir);
        sb.append("Engine Log:             ")
          .append(engineLog != null ? "FOUND (" + engineLog.getName() + ", " + engineLog.length() + " bytes)" : "NOT FOUND (engine did not start)")
          .append("\n");

        File gamedata = new File(logDir, "gamedata");
        sb.append("gamedata/ folder:       ").append(gamedata.exists() ? "FOUND" : "NOT FOUND").append("\n");

        File appdata = new File(logDir, "_appdata_");
        sb.append("_appdata_/ folder:      ").append(appdata.exists() ? "FOUND" : "NOT FOUND").append("\n");

        File[] dbFiles = collectDatabaseArchives(logDir);
        if (dbFiles != null && dbFiles.length > 0) {
            sb.append("Database Archives (").append(dbFiles.length).append(" found):\n");
            for (File db : dbFiles) {
                String display = db.getName();
                File parent = db.getParentFile();
                if (parent != null && !parent.equals(logDir)) {
                    display = parent.getName() + "/" + display;
                }
                sb.append("  - ").append(display).append(" (").append(db.length() / (1024 * 1024)).append(" MB)\n");
            }
        } else {
            sb.append("Database Archives:      NONE FOUND in ").append(logDir.getAbsolutePath()).append("\n");
        }

        sb.append(sep).append("\n\n");

        writeRaw(sb.toString());
    }

    /**
     * Collects game database archives for a mode folder.
     * SoC keeps gamedata.db* in the mode root; retail CoP/CS archives live in
     * subfolders instead (levels/levels.db*, resources/resources.db*,
     * localization/*.db, patches/*.db, mp/*.db), so both layouts are scanned.
     */
    public static File[] collectDatabaseArchives(File dir) {
        List<File> out = new ArrayList<>();
        if (dir == null || !dir.isDirectory()) {
            return new File[0];
        }
        collectDbFiles(dir, out);
        String[] subdirs = {"levels", "resources", "localization", "patches", "mp"};
        for (String sub : subdirs) {
            collectDbFiles(new File(dir, sub), out);
        }
        return out.toArray(new File[0]);
    }

    private static void collectDbFiles(File dir, List<File> out) {
        if (dir == null || !dir.isDirectory()) {
            return;
        }
        File[] files = dir.listFiles((d, name) ->
                name.toLowerCase(Locale.US).matches(".*\\.db[a-z0-9]*$"));
        if (files != null) {
            out.addAll(Arrays.asList(files));
        }
    }

    /**
     * Locates the native engine log (written by the engine itself, not logcat).
     * fsgame.ltx routes it to _appdata_/logs; retain the legacy mode-root layout.
     */
    public static File findEngineLog(File dir) {
        return findEngineLog(dir, false, file -> true);
    }

    static File findEngineLog(File dir, boolean includeBackups, Predicate<File> matches) {
        if (dir == null || !dir.isDirectory()) {
            return null;
        }
        File newest = null;
        for (File logDir : new File[]{new File(dir, "_appdata_/logs"), dir}) {
            File[] logs = logDir.listFiles((d, name) -> {
                String lower = name.toLowerCase(Locale.US);
                return lower.startsWith("openxray") && (lower.endsWith(".log") || (includeBackups && lower.endsWith(".bkp")))
                        && !lower.equals(APP_LOG_NAME) && !lower.equals(LOGCAT_LOG_NAME)
                        && !lower.equals(APP_LOG_NAME + ".bkp") && !lower.equals(LOGCAT_LOG_NAME + ".bkp");
            });
            if (logs == null) continue;
            for (File f : logs) {
                if (f.isFile() && (newest == null || f.lastModified() > newest.lastModified()) && matches.test(f)) {
                    newest = f;
                }
            }
        }
        return newest;
    }

    /** Keep export bounded while retaining profiles from recent GL context resets. */
    public static File[] findRecentGpuProfiles(File dir) {
        if (dir == null) return new File[0];
        File[] profiles = new File(dir, "_appdata_/logs").listFiles(f ->
                f.isFile() && f.getName().startsWith("gpu-profile-") && f.getName().endsWith(".jsonl"));
        if (profiles == null) return new File[0];
        Arrays.sort(profiles, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        return Arrays.copyOf(profiles, Math.min(profiles.length, 4));
    }

    public static String readTextFile(File file) {
        if (file == null || !file.exists() || file.length() == 0) {
            return null;
        }
        try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = reader.readLine()) != null) {
                sb.append(line).append('\n');
            }
            return sb.toString();
        } catch (Exception e) {
            return null;
        }
    }

    private static final Pattern LOGCAT_RECORD =
            Pattern.compile("^\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}\\.\\d+\\s+\\d+\\s+\\d+\\s+[VDIWEFS]\\s");

    static boolean hasLogcatRecords(File file) {
        try {
            return readLogcatRecords(file);
        } catch (java.io.IOException | SecurityException ignored) {
            return false;
        }
    }

    private static boolean readLogcatRecords(File file) throws java.io.IOException {
        if (file == null || !file.isFile()) return false;
        try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
            for (int i = 0; i < 16; i++) {
                String line = reader.readLine();
                if (line == null) return false;
                if (LOGCAT_RECORD.matcher(line).lookingAt()) return true;
            }
        }
        return false;
    }

    private static final class LogcatCapture implements Runnable {
        private final File file;
        private final long startedAt;
        private volatile boolean stopped;
        private Process process;

        LogcatCapture(File logDir, long startedAt) {
            this.file = new File(logDir, LOGCAT_LOG_NAME);
            this.startedAt = startedAt;
        }

        synchronized void stop() {
            stopped = true;
            if (process != null) process.destroy();
        }

        @Override
        public void run() {
            if (stopped) return;
            Process launched = null;
            try {
                int myPid = android.os.Process.myPid();
                String since = String.format(Locale.US, "%d.%03d", startedAt / 1000, startedAt % 1000);
                launched = new ProcessBuilder("logcat", "-v", "threadtime", "-T", since, "--pid=" + myPid)
                        .redirectErrorStream(true)
                        .start();
                synchronized (this) {
                    if (stopped) return;
                    process = launched;
                }

                try (BufferedReader reader = new BufferedReader(new InputStreamReader(launched.getInputStream()))) {
                    String line;
                    String captureError = null;
                    while (!stopped && (line = reader.readLine()) != null) {
                        if (LOGCAT_RECORD.matcher(line).lookingAt()) {
                            writeCapture(reader, line, myPid);
                            return;
                        }
                        if (!line.isEmpty() && !line.startsWith("---------")) captureError = line;
                    }
                    if (!stopped) Log.w(TAG, "Logcat capture produced no records"
                            + (captureError == null ? "" : ": " + captureError));
                }
            } catch (Exception e) {
                if (!stopped) Log.w(TAG, "Logcat capture stopped: " + e.getMessage());
            } finally {
                if (launched != null) launched.destroy();
                synchronized (this) {
                    process = null;
                }
            }
        }

        private void writeCapture(BufferedReader reader, String firstLine, int pid)
                throws java.io.IOException, ErrnoException {
            if (stopped) return;
            // This worker is serialized with later captures. Keep the old backup
            // if the previous capture wrote a header without any logcat records.
            if (readLogcatRecords(file)) rotateLog(file);
            try (BufferedWriter writer = new BufferedWriter(new FileWriter(file, false))) {
                writer.write(sessionHeader(pid, startedAt));
                writer.newLine();
                String line = firstLine;
                do {
                    writer.write(line);
                    writer.newLine();
                    writer.flush();
                } while (!stopped && (line = reader.readLine()) != null);
            }
        }
    }

    public static void i(String tag, String message) {
        Log.i(tag, message);
        writeFormatted("INFO", tag, message, null);
    }

    public static void w(String tag, String message) {
        Log.w(tag, message);
        writeFormatted("WARN", tag, message, null);
    }

    public static void e(String tag, String message) {
        Log.e(tag, message);
        writeFormatted("ERROR", tag, message, null);
    }

    public static void e(String tag, String message, Throwable t) {
        Log.e(tag, message, t);
        writeFormatted("ERROR", tag, message, t);
    }

    private static void writeFormatted(String level, String tag, String message, Throwable t) {
        String timestamp = formatTimestamp(new Date());
        StringBuilder sb = new StringBuilder();
        sb.append("[").append(timestamp).append("] [").append(level).append("] [").append(tag).append("] ")
          .append(message).append("\n");

        if (t != null) {
            StringWriter sw = new StringWriter();
            PrintWriter pw = new PrintWriter(sw);
            t.printStackTrace(pw);
            sb.append(sw.toString()).append("\n");
        }

        writeRaw(sb.toString());
    }

    private static void writeRaw(String text) {
        synchronized (sLock) {
            if (sAppLogWriter != null) {
                try {
                    sAppLogWriter.write(text);
                    sAppLogWriter.flush();
                } catch (Exception ignored) {}
            }
        }
    }

    public static void flush() {
        synchronized (sLock) {
            if (sAppLogWriter != null) {
                try {
                    sAppLogWriter.flush();
                } catch (Exception ignored) {}
            }
        }
    }

    /**
     * Reopens only the Java app log after the game Activity closed it. The
     * underlying launcher Activity is resumed without another onCreate().
     * Append without rotating prior evidence or starting a second logcat reader.
     * Leave sInitialized false so the next game init keeps its usual rotation
     * and starts a fresh native logcat capture.
     */
    public static void resumeCapture(Context context) {
        synchronized (sLock) {
            if (sAppLogWriter != null) return;
            File logDir = launcherLogDirectory(context);
            try {
                if (!logDir.isDirectory() && !logDir.mkdirs() && !logDir.isDirectory()) return;
                sAppLogWriter = new BufferedWriter(new FileWriter(new File(logDir, APP_LOG_NAME), true));
                sCurrentLogDir = logDir;
                installUncaughtExceptionHandler();
            } catch (Exception e) {
                Log.e(TAG, "Could not resume launcher app log: " + e.getMessage(), e);
            }
        }
    }

    public static void close() {
        synchronized (sLock) {
            stopLogcatCapture();
            if (sAppLogWriter != null) {
                try {
                    sAppLogWriter.close();
                } catch (Exception ignored) {}
                sAppLogWriter = null;
            }
            sInitialized = false;
        }
    }

    public static File getAppLogFile() {
        if (sCurrentLogDir != null) {
            return new File(sCurrentLogDir, APP_LOG_NAME);
        }
        return null;
    }

    public static File getLogcatFile() {
        if (sCurrentLogDir != null) {
            return new File(sCurrentLogDir, LOGCAT_LOG_NAME);
        }
        return null;
    }

    /**
     * Directory the current session logs into, or null before {@link #init}.
     * The crash reporter uses it to locate logs of the session that died.
     */
    public static File getCurrentLogDir() {
        return sCurrentLogDir;
    }
}
