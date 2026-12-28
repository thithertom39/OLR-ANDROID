package org.openxray;

import android.app.ActivityManager;
import android.content.DialogInterface;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.util.AtomicFile;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.Keep;
import androidx.appcompat.app.AlertDialog;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayInputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;

public class OpenXRayActivity extends SDLActivity {

    private static final Object GAME_DATA_WRITE_LOCK = new Object();

    private TouchOverlayView mTouchOverlay;

    private final Object mInitLock = new Object();
    private boolean mGameDataReady = false;
    private boolean mInitStarted = false;
    private long mGameStartedAt;
    private View mLoadingOverlay;
    private boolean mUnlockFps;
    private SurfaceHolder.Callback mRefreshRateCallback;

    @Keep // Called on the SDL thread at startup prefetch checkpoints.
    public boolean isSystemMemoryLowForPrefetch(String stage, boolean reportAvailable) {
        ActivityManager manager = getSystemService(ActivityManager.class);
        if (manager == null) return false;
        ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
        manager.getMemoryInfo(memory);
        if (memory.lowMemory || reportAvailable) {
            AppLog.i("Memory", "Prefetch " + stage + ": lowMemory=" + memory.lowMemory
                    + ", availableKiB=" + memory.availMem / 1024
                    + ", thresholdKiB=" + memory.threshold / 1024);
        }
        return memory.lowMemory;
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "c++_shared",
            "SDL2",
            "openal",
            "xrCore",
            "xrAPI",
            "xrEngine",
            "xrRender_GL",
            "xrGame",
            "main"
        };
    }

    @Override
    public void loadLibraries() {
        Intent intent = getIntent();
        String backend = (intent != null && intent.hasExtra("extra_render_backend"))
            ? intent.getStringExtra("extra_render_backend")
            : "native";
        // SDLActivity calls this before its JNI initialization and context creation.
        // Keep driver configuration and preloading in the same transaction: a
        // failed preload must not leave SDL pointed at the failing ANGLE pair.
        try {
            configureRenderBackend(backend);
        } catch (RuntimeException failure) {
            AppLog.e("RenderBackend", "Graphics setup stopped before engine loading: " + failure.getMessage(), failure);
            AppLog.flush();
            throw failure;
        }

        String[] libs = getLibraries();
        AppLog.i("Libraries", "Starting native library loading (" + libs.length + " libraries)...");

        for (int i = 0; i < libs.length; i++) {
            String lib = libs[i];
            AppLog.i("Libraries", "[" + (i + 1) + "/" + libs.length + "] Loading library: " + lib);
            try {
                org.libsdl.app.SDL.loadLibrary(lib, this);
                AppLog.i("Libraries", "  -> SUCCESS: " + lib);
            } catch (UnsatisfiedLinkError e) {
                AppLog.e("Libraries", "  -> FATAL: UnsatisfiedLinkError loading " + lib + ": " + e.getMessage(), e);
                AppLog.flush();
                throw e;
            } catch (Throwable t) {
                AppLog.e("Libraries", "  -> FATAL: Error loading " + lib + ": " + t.getMessage(), t);
                AppLog.flush();
                throw new RuntimeException("Failed to load native library: " + lib, t);
            }
        }
        AppLog.i("Libraries", "All native libraries loaded successfully.");
    }

    @Override
    protected String[] getArguments() {
        Intent intent = getIntent();
        if (intent != null && intent.hasExtra("extra_args")) {
            String argsStr = intent.getStringExtra("extra_args");
            if (argsStr != null && !argsStr.trim().isEmpty()) {
                java.util.List<String> list = new java.util.ArrayList<>();
                java.util.regex.Matcher m = java.util.regex.Pattern.compile("([^\"\\s]+|\"[^\"]*\")").matcher(argsStr.trim());
                while (m.find()) {
                    String match = m.group(1);
                    if (match.startsWith("\"") && match.endsWith("\"") && match.length() >= 2) {
                        match = match.substring(1, match.length() - 1);
                    }
                    list.add(match);
                }
                if (!list.isEmpty()) {
                    return list.toArray(new String[0]);
                }
            }
        }
        return new String[] {
            "-soc",
            "-rgl",
            // There is no logo.bmp next to fsgame.ltx on Android, so ShowSplash()
            // would only log "Couldn't create surface from image" and exit again.
            "-nosplash",
            "-force_flushlog"
        };
    }

    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            android.view.WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN | android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        Intent intent = getIntent();
        String path = (intent != null && intent.hasExtra("extra_game_path")) 
            ? intent.getStringExtra("extra_game_path") 
            : null;
        mGameStartedAt = System.currentTimeMillis();
        AppLog.init(this, path, mGameStartedAt);
        LifecycleTrace.record(this, "onCreate");
        AppLog.i("Activity", "OpenXRayActivity onCreate started");
        // From here on the process is expected to die abnormally sometimes.
        // The marker is only removed in onDestroy, so whatever survives until
        // the next launcher start is what CrashReporter treats as a crash.
        CrashReporter.markGameStarted(this, path, mGameStartedAt);

        String[] args = getArguments();
        mUnlockFps = Arrays.asList(args).contains("-unlock_fps");
        AppLog.i("Activity", "Launch arguments: " + Arrays.toString(args));

        super.onCreate(savedInstanceState);
        if (mBrokenLibraries) {
            AppLog.e("Activity", "Native initialization failed; SDL error dialog is active.");
            AppLog.flush();
            return;
        }

        if (mUnlockFps && mSurface != null) {
            mRefreshRateCallback = new SurfaceHolder.Callback() {
                @Override public void surfaceCreated(SurfaceHolder holder) {
                    requestHighRefreshRate();
                }
                @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
                    requestHighRefreshRate();
                }
                @Override public void surfaceDestroyed(SurfaceHolder holder) {}
            };
            mSurface.getHolder().addCallback(mRefreshRateCallback);
            requestHighRefreshRate();
        }

        hideSystemUI();
        startGameDirectoriesAsync();
        setupTouchControls();

        AppLog.i("Activity", "OpenXRayActivity onCreate finished successfully");
    }

    private void requestHighRefreshRate() {
        if (!mUnlockFps || mSurface == null) return;

        Display display = mSurface.getDisplay();
        if (display == null) display = getWindowManager().getDefaultDisplay();
        if (display == null) return;

        Display.Mode current = display.getMode();
        Display.Mode best = current;
        for (Display.Mode mode : display.getSupportedModes()) {
            // A lower game render resolution must not change the physical display mode.
            if (mode.getPhysicalWidth() == current.getPhysicalWidth()
                    && mode.getPhysicalHeight() == current.getPhysicalHeight()
                    && mode.getRefreshRate() > best.getRefreshRate()) {
                best = mode;
            }
        }

        android.view.WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (lp.preferredDisplayModeId != best.getModeId()
                || lp.preferredRefreshRate != best.getRefreshRate()) {
            lp.preferredDisplayModeId = best.getModeId();
            lp.preferredRefreshRate = best.getRefreshRate();
            getWindow().setAttributes(lp);
        }

        // Surface voting is useful on Android versions that default games to 60 Hz.
        // This is a request to the compositor, not a guarantee of the actual FPS.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Surface surface = mSurface.getHolder().getSurface();
            if (surface != null && surface.isValid()) {
                try {
                    surface.setFrameRate(best.getRefreshRate(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
                } catch (IllegalArgumentException | IllegalStateException e) {
                    AppLog.w("FrameRate", "Screen refresh request failed: " + e.getMessage());
                }
            }
        }
        AppLog.i("FrameRate", "FPS unlock: requested " + best.getRefreshRate()
                + " Hz at " + best.getPhysicalWidth() + "x" + best.getPhysicalHeight()
                + "; display currently reports " + display.getRefreshRate() + " Hz");
    }

    private void configureRenderBackend(String backend) {
        RenderBackendConfig.Availability available = RenderBackendConfig.probe(
            Build.VERSION.SDK_INT, getApplicationInfo().nativeLibraryDir);
        RenderBackendConfig.Selection selection = RenderBackendConfig.PROCESS.prepare(backend, available,
            new RenderBackendConfig.Runtime() {
                @Override public void setenv(String name, String value) throws Exception {
                    android.system.Os.setenv(name, value, true);
                }
                @Override public void unsetenv(String name) throws Exception {
                    android.system.Os.unsetenv(name);
                }
                @Override public void load(String absolutePath) {
                    AppLog.i("Libraries", "Preloading " + absolutePath);
                    System.load(absolutePath);
                }
            });
        try {
            // Native verification must use the configured route after any fallback,
            // while retaining the user's original request for diagnostics.
            android.system.Os.setenv("OPENXRAY_RENDER_BACKEND_REQUESTED", selection.requested, true);
            android.system.Os.setenv("OPENXRAY_RENDER_BACKEND_EFFECTIVE", selection.effective, true);
        } catch (Exception failure) {
            throw new IllegalStateException("Could not configure graphics route verification; launch stopped.", failure);
        }
        AppLog.i("RenderBackend", "Requested=" + selection.requested + "; configured=" + selection.effective
            + "; actual EGL/GL renderer will be verified by native initialization.");
        if (selection.fallbackReason != null) {
            AppLog.w("RenderBackend", selection.fallbackReason + " Configured Native OpenGL ES instead.");
            Toast.makeText(this, selection.fallbackReason + " Using Native OpenGL ES.", Toast.LENGTH_LONG).show();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemUI();
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        LifecycleTrace.record(this, "onStart");
    }

    @Override
    protected void onResume() {
        AppLog.i("Activity", "OpenXRayActivity onResume");
        super.onResume();
        LifecycleTrace.record(this, "onResume");
        if (mBrokenLibraries) return;
        hideSystemUI();
        requestHighRefreshRate();
    }

    public void hideSystemUI() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            android.view.Window window = getWindow();
            if (window != null) {
                window.setDecorFitsSystemWindows(false);
                android.view.WindowInsetsController controller = window.getInsetsController();
                if (controller != null) {
                    controller.hide(android.view.WindowInsets.Type.statusBars() | android.view.WindowInsets.Type.navigationBars());
                    controller.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            }
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT) {
            View decorView = getWindow().getDecorView();
            decorView.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_FULLSCREEN
            );
        }
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        setWindowStyle(true);
    }

    @Override
    protected void onPause() {
        LifecycleTrace.record(this, "onPause");
        AppLog.i("Activity", "OpenXRayActivity onPause");
        if (mTouchOverlay != null) mTouchOverlay.cancelActiveTouches();
        super.onPause();
    }

    @Override
    protected void onStop() {
        LifecycleTrace.record(this, "onStop");
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        LifecycleTrace.record(this, "onDestroy");
        AppLog.i("Activity", "OpenXRayActivity onDestroy");
        if (mRefreshRateCallback != null && mSurface != null) {
            mSurface.getHolder().removeCallback(mRefreshRateCallback);
        }
        super.onDestroy();
        // A clean teardown: drop the crash marker so the next launcher start
        // does not offer to report a non-crash.
        Intent intent = getIntent();
        CrashReporter.markGameStoppedCleanly(this,
                intent != null ? intent.getStringExtra("extra_game_path") : null);
        AppLog.close();
        // The underlying launcher may already have resumed before onDestroy.
        // Keep Java crash logging available after native/logcat teardown.
        AppLog.resumeCapture(this);
    }

    @Override
    protected boolean isNativeStartReady() {
        synchronized (mInitLock) {
            return mGameDataReady && !isFinishing() && !isDestroyed();
        }
    }

    // Runs the first-run setup (asset extraction etc.) off the main thread so
    // the UI stays responsive. On OEM ROMs with aggressive watchdog/ANR
    // monitoring (e.g. MIUI) blocking the main thread for several seconds in
    // onCreate() was reported as a hang and the app got killed.
    private void startGameDirectoriesAsync() {
        synchronized (mInitLock) {
            if (mInitStarted) {
                return;
            }
            mInitStarted = true;
        }
        showLoadingOverlay();
        AppLog.i("Activity", "Preparing game data on background thread...");
        new Thread(() -> {
            try {
                File gameDirectory;
                synchronized (GAME_DATA_WRITE_LOCK) {
                    gameDirectory = createGameDirectories();
                }
                runOnUiThread(() -> completeGameInit(gameDirectory));
            } catch (IOException | SecurityException e) {
                AppLog.e("FileSystem", "Could not prepare game data: " + e.getMessage(), e);
                AppLog.flush();
                runOnUiThread(() -> showGameDataError(e));
            }
        }, "GameDataInitThread").start();
    }

    private void completeGameInit(File gameDirectory) {
        if (isFinishing() || isDestroyed()) {
            return;
        }
        try {
            // SDL starts the native thread only after mGameDataReady is set.
            // Pass the verified directory independently of custom arguments.
            android.system.Os.setenv("OPENXRAY_ANDROID_GAME_PATH", gameDirectory.getPath(), true);
        } catch (android.system.ErrnoException e) {
            AppLog.e("FileSystem", "Could not pass the prepared game directory " + gameDirectory, e);
            AppLog.flush();
            showGameDataError(new IOException("Cannot pass the game directory " + gameDirectory + ": " + e.getMessage(), e));
            return;
        }
        try {
            android.system.Os.unsetenv("OPENXRAY_ANDROID_SESSION_START_MS");
            android.system.Os.setenv("OPENXRAY_ANDROID_SESSION_START_MS", Long.toString(mGameStartedAt), true);
        } catch (android.system.ErrnoException e) {
            AppLog.w("Activity", "Could not pass the native log session: " + e.getMessage());
        }
        hideLoadingOverlay();
        synchronized (mInitLock) {
            mGameDataReady = true;
        }
        AppLog.i("Activity", "Game data ready, starting engine.");
        SDLActivity.handleNativeState();
    }

    private void showGameDataError(Exception failure) {
        if (isFinishing() || isDestroyed()) return;
        hideLoadingOverlay();
        new AlertDialog.Builder(this)
                .setTitle("Could not prepare game data")
                .setMessage(failure.getMessage())
                .setPositiveButton("Back to launcher", (dialog, which) -> finish())
                .setCancelable(false)
                .show();
    }

    private void showLoadingOverlay() {
        if (mLoadingOverlay != null || mLayout == null) {
            return;
        }
        FrameLayout overlay = new FrameLayout(this);
        overlay.setBackgroundColor(0xFF000000);

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.CENTER);

        ProgressBar spinner = new ProgressBar(this);
        LinearLayout.LayoutParams spinnerLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT);
        content.addView(spinner, spinnerLp);

        TextView text = new TextView(this);
        text.setText("Preparing game data...");
        text.setTextColor(0xFFFFFFFF);
        text.setTextSize(16);
        LinearLayout.LayoutParams textLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT);
        textLp.topMargin = (int) (16 * getResources().getDisplayMetrics().density);
        content.addView(text, textLp);

        overlay.addView(content, new FrameLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT));
        mLayout.addView(overlay, new FrameLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT));
        overlay.bringToFront();
        mLoadingOverlay = overlay;
    }

    private void hideLoadingOverlay() {
        if (mLoadingOverlay != null) {
            ViewGroup parent = (ViewGroup) mLoadingOverlay.getParent();
            if (parent != null) {
                parent.removeView(mLoadingOverlay);
            }
            mLoadingOverlay = null;
        }
    }

    private File createGameDirectories() throws IOException {
        Intent intent = getIntent();
        String path = intent != null ? intent.getStringExtra("extra_game_path") : null;
        File dir = ((path != null && !path.trim().isEmpty())
                ? new File(path.trim()) : new File(defaultGameStorage(), "olr")).getCanonicalFile();
        AppLog.i("FileSystem", "Target game directory: " + dir.getAbsolutePath());
        if (!dir.isDirectory() && !dir.mkdirs() && !dir.isDirectory()) {
            throw new IOException("Cannot create game directory: " + dir);
        }

        String gameMode = intent != null ? intent.getStringExtra("extra_game_mode") : null;
        if (!"cs".equals(gameMode) && !"cop".equals(gameMode)) gameMode = "soc";
        String resBase = "soc".equals(gameMode) ? "olr" : gameMode;
        AppLog.i("FileSystem", "Preparing assets for " + gameMode + " from " + resBase);

        String[] gamedataAssets = getAssets().list(resBase + "/gamedata");
        if (gamedataAssets != null && gamedataAssets.length > 0) {
            File gamedata = new File(dir, "gamedata");
            AppLog.i("FileSystem", "Extracting assets to: " + gamedata.getAbsolutePath());
            extractAssetFolder(resBase + "/gamedata", gamedata);
            patchGameMode(dir, gameMode);
        } else {
            AppLog.i("FileSystem", "No gamedata in APK assets, using external gamedata.");
        }
        installFsgameConfig(resBase, new File(dir, "fsgame.ltx"));
        AppLog.i("FileSystem", "Asset check finished.");
        if (!"olr".equals(resBase)) verifyOverlayScripts(dir, gameMode, resBase);
        return dir;
    }

    private File defaultGameStorage() {
        File external = getExternalFilesDir(null);
        return external != null ? external : getFilesDir();
    }

    // The engine mounts game archives (.db) only for the directories listed in
    // fsgame.ltx. A stale or retail fsgame.ltx has no $arch_dir* entries, so the
    // engine ends up with "0 archives" and exits with "Cannot find file
    // system.ltx" while every log still looks healthy. Always install the
    // bundled config, keeping one backup of a previously used file.
    private void installFsgameConfig(String resBase, File targetFsgame) throws IOException {
        try {
            byte[] bundled;
            try (InputStream in = getAssets().open(resBase + "/fsgame.ltx")) {
                bundled = readAll(in);
            }
            String text = new String(bundled, java.nio.charset.StandardCharsets.UTF_8);
            if (!text.contains("$arch_dir$")) {
                throw new IOException("Bundled fsgame.ltx has no $arch_dir$ entry for " + resBase);
            }

            AtomicFile target = new AtomicFile(targetFsgame);
            if (targetFsgame.exists() || new File(targetFsgame.getPath() + ".bak").exists()) {
                byte[] current = target.readFully();
                if (Arrays.equals(bundled, current)) {
                    AppLog.i("FileSystem", "fsgame.ltx is up to date (" + bundled.length + " bytes).");
                    return;
                }
                File backup = new File(targetFsgame.getParentFile(), "fsgame.ltx.user.bak");
                if (!backup.exists()) {
                    writeAtomically(new AtomicFile(backup), current);
                    AppLog.i("FileSystem", "Previous fsgame.ltx (" + current.length
                            + " bytes) backed up as fsgame.ltx.user.bak");
                }
            }

            writeAtomically(target, bundled);
            AppLog.i("FileSystem", "Installed bundled fsgame.ltx (" + bundled.length + " bytes).");
        } catch (IOException e) {
            throw new IOException("Cannot install " + targetFsgame + ": " + e.getMessage(), e);
        }
    }

    private static byte[] readAll(InputStream in) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        int read;
        while ((read = in.read(buffer)) != -1) {
            out.write(buffer, 0, read);
        }
        return out.toByteArray();
    }

    private static void writeAtomically(AtomicFile file, byte[] data) throws IOException {
        writeAtomically(file, new ByteArrayInputStream(data));
        if (!Arrays.equals(data, file.readFully())) {
            throw new IOException("Could not confirm the write to " + file.getBaseFile());
        }
    }

    private static void writeAtomically(AtomicFile file, InputStream data) throws IOException {
        FileOutputStream output = file.startWrite();
        long written = 0;
        try {
            byte[] buffer = new byte[8192];
            int read;
            while ((read = data.read(buffer)) != -1) {
                output.write(buffer, 0, read);
                written += read;
            }
            file.finishWrite(output);
        } catch (IOException | RuntimeException e) {
            file.failWrite(output);
            throw e;
        }
        if (!file.getBaseFile().isFile() || file.getBaseFile().length() != written) {
            throw new IOException("Could not confirm the write to " + file.getBaseFile());
        }
    }

    private static boolean matchesInstalledAsset(AtomicFile file, byte[] bundled) throws IOException {
        File installed = file.getBaseFile();
        if (!installed.isFile() || installed.length() != bundled.length) return false;
        byte[] current = new byte[bundled.length];
        try (DataInputStream in = new DataInputStream(file.openRead())) {
            in.readFully(current);
            return in.read() == -1 && Arrays.equals(current, bundled);
        } catch (EOFException e) {
            return false;
        }
    }

    private void extractAssetFile(String assetPath, File target) throws IOException {
        if (target.isDirectory()) throw new IOException("A directory already exists at " + target);
        String name = target.getName();
        boolean managed = name.endsWith(".script") || name.endsWith(".vs") || name.endsWith(".ps")
                || name.endsWith(".s") || name.endsWith(".h");
        if (!managed && target.length() > 0) return;

        AtomicFile destination = new AtomicFile(target);
        try (InputStream in = getAssets().open(assetPath)) {
            if (managed) {
                byte[] bundled = readAll(in);
                if (!matchesInstalledAsset(destination, bundled)) writeAtomically(destination, bundled);
            } else {
                writeAtomically(destination, in);
            }
        }
    }

    private void extractAssetFolder(String assetPath, File targetDir) throws IOException {
        try {
            String[] files = getAssets().list(assetPath);
            if (files == null || files.length == 0) {
                File parent = targetDir.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs() && !parent.isDirectory()) {
                    throw new IOException("Cannot create directory: " + parent);
                }
                extractAssetFile(assetPath, targetDir);
            } else {
                if (!targetDir.isDirectory() && !targetDir.mkdirs() && !targetDir.isDirectory()) {
                    throw new IOException("Cannot create directory: " + targetDir);
                }
                for (String file : files) {
                    extractAssetFolder(assetPath + "/" + file, new File(targetDir, file));
                }
            }
        } catch (IOException e) {
            throw new IOException("Cannot extract " + assetPath + " to " + targetDir + ": " + e.getMessage(), e);
        }
    }

    // Overlay scripts that must NOT exist in the game directory.
    //
    // Dropping one from res/<mode>/gamedata/scripts/ is not enough on its own:
    // earlier launches already extracted it and it is still on disk, and a loose
    // file shadows the same-named entry inside the .db archives. Without this the
    // retired copy keeps being loaded forever, because extractAssetFolder only
    // ever writes and never deletes.
    //
    // The list is deliberately not hardcoded. res/<mode>/backup/gamedata/scripts/
    // holds both the archive of every retired file and the manifest of what to
    // remove, so putting a file in there is the single action that retires it.
    // That path sits outside gamedata/, which means it ships inside the APK but
    // is never extracted to the device.
    //
    // Clear Sky currently retires 23 files and keeps exactly one overlay
    // (gamedata/scripts/_g.script, the game's own file plus the device()
    // compatibility shim). Everything the game ships is better than a copy we
    // maintain: xrs_dyn_music.script in particular was a foreign generation of
    // the module (music_start/fade_theme vs the game's start_theme/on_actor_update)
    // and broke callbacks for everything that registered through it.
    private void removeRetiredOverlayScripts(File gameDir, String gameMode) {
        String[] retired = listAssets(gameMode + "/backup/gamedata/scripts");
        if (retired == null || retired.length == 0) {
            return;
        }
        File scriptsDir = new File(new File(gameDir, "gamedata"), "scripts");
        if (!scriptsDir.isDirectory()) {
            return;
        }
        for (String name : retired) {
            if (!name.endsWith(".script")) {
                continue;
            }
            File f = new File(scriptsDir, name);
            if (!f.isFile()) {
                continue;
            }
            // Rename rather than unlink, so a failed boot can still be
            // inspected and the file put back by hand.
            File stale = new File(scriptsDir, name + ".overlay_stale");
            if (stale.exists() && !stale.delete()) {
                AppLog.w("FileSystem", "Stale copy blocks retiring " + name + ", leaving it in place.");
                continue;
            }
            if (f.renameTo(stale)) {
                AppLog.i("FileSystem", "Retired overlay script (renamed): " + name);
            } else if (f.delete()) {
                AppLog.i("FileSystem", "Retired overlay script (deleted): " + name);
            } else {
                AppLog.w("FileSystem", "Could not retire overlay script: " + name);
            }
        }
    }

    private String[] listAssets(String assetPath) {
        try {
            return getAssets().list(assetPath);
        } catch (Exception e) {
            AppLog.w("FileSystem", "Could not list assets under " + assetPath);
            return null;
        }
    }

    // Sanity-check that the OpenXRay-specific overlay scripts/configs of the
    // selected game mode are actually on disk before starting the engine.
    // A missing script folder (e.g. a stale manual sync) makes the engine
    // fall back into a broken state — doors with Lua on_use silently fail,
    // touch UI callbacks disappear, etc. So detect it and re-extract.
    private void verifyOverlayScripts(File gameDir, String gameMode, String resBase) {
        // Runs before the presence check on every launch: a loose file on disk
        // shadows the same-named entry inside the .db archives, so an overlay
        // file retired from the APK would otherwise keep winning forever,
        // because extractAssetFolder only ever writes and never deletes.
        if (!"olr".equals(resBase)) {
            removeRetiredOverlayScripts(gameDir, gameMode);
        }

        // Clear Sky keeps its own scripts in the .db archives and retires the whole
        // overlay, except xrs_dyn_music.script which needs the surge_manager
        // guard that a CoP/SoC mix otherwise trips on every frame.
        String[] requiredScripts = "olr".equals(resBase) ? new String[0]
                : "soc".equals(gameMode)
                ? new String[] { "class_registrator.script", "move_mgr.script",
                                 "task_manager.script", "death_manager.script", "ui_main_menu.script" }
                : "cs".equals(gameMode)
                ? new String[] { "xrs_dyn_music.script", "xr_s.script" }
                : new String[] { "_g.script", "ui_main_menu.script",
                                 "xr_s.script", "xr_logic.script" };
        File scriptsDir = new File(new File(gameDir, "gamedata"), "scripts");
        java.util.List<String> missing = new java.util.ArrayList<>();
        if (!scriptsDir.isDirectory()) {
            missing.add("gamedata/scripts (folder missing)");
        } else {
            for (String name : requiredScripts) {
                File f = new File(scriptsDir, name);
                if (!f.isFile() || f.length() == 0) {
                    missing.add("gamedata/scripts/" + name);
                }
            }
        }
        File configDir = new File(new File(gameDir, "gamedata"),
                "soc".equals(gameMode) ? "config" : "configs");
        File openxrayLtx = new File(configDir, "openxray.ltx");
        if (!openxrayLtx.isFile() || openxrayLtx.length() == 0) {
            missing.add("gamedata/" + configDir.getName() + "/openxray.ltx");
        }

        if (!missing.isEmpty()) {
            AppLog.w("FileSystem", "Overlay scripts missing for mode '" + gameMode
                    + "': " + missing + " — re-extracting from APK assets.");
            try {
                extractAssetFolder(resBase + "/gamedata", new File(gameDir, "gamedata"));
                patchGameMode(gameDir, gameMode);
            } catch (Exception e) {
                AppLog.e("FileSystem", "Failed to re-extract overlay: " + e.getMessage(), e);
            }
        } else {
            int count = scriptsDir.list() != null ? scriptsDir.list().length : 0;
            AppLog.i("FileSystem", "Overlay scripts check OK: " + count
                    + " script files present in " + scriptsDir.getAbsolutePath());
        }
    }

    // Keeps [compatibility] game_mode in the extracted openxray.ltx matched
    // with the launcher-selected game (soc/cs/cop).
    private void patchGameMode(File gameDir, String gameMode) throws IOException {
        // SoC and OLR use gamedata/config, while Clear Sky and Call of Pripyat use configs.
        String configName = "soc".equals(gameMode) ? "config" : "configs";
        File configDir = new File(new File(gameDir, "gamedata"), configName);
        File cfg = new File(configDir, "openxray.ltx");
        AtomicFile atomic = new AtomicFile(cfg);
        try {
            if (!configDir.isDirectory() && !configDir.mkdirs() && !configDir.isDirectory()) {
                throw new IOException("Cannot create directory: " + configDir);
            }
            java.util.List<String> lines = new java.util.ArrayList<>();
            if (cfg.exists() || new File(cfg.getPath() + ".bak").exists()) {
                try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.InputStreamReader(
                        atomic.openRead(), java.nio.charset.StandardCharsets.UTF_8))) {
                    String line;
                    while ((line = reader.readLine()) != null) lines.add(line);
                }
            }

            boolean inCompatibility = false;
            int compatibilityHeader = -1;
            boolean modeFound = false;
            boolean changed = false;
            for (int i = 0; i < lines.size(); i++) {
                String line = lines.get(i);
                int comment = line.indexOf(';');
                String setting = (comment < 0 ? line : line.substring(0, comment)).trim();
                if (setting.startsWith("[") && setting.endsWith("]")) {
                    inCompatibility = "[compatibility]".equalsIgnoreCase(setting);
                    if (inCompatibility) compatibilityHeader = i;
                    continue;
                }
                int assignment = setting.indexOf('=');
                if (!inCompatibility || assignment < 0 || !setting.substring(0, assignment).trim().equals("game_mode"))
                    continue;

                modeFound = true;
                if (!setting.substring(assignment + 1).trim().equals(gameMode)) {
                    String suffix = comment < 0 ? "" : " " + line.substring(comment);
                    lines.set(i, "game_mode = " + gameMode + suffix);
                    changed = true;
                }
            }
            if (!modeFound) {
                if (compatibilityHeader < 0) {
                    compatibilityHeader = lines.size();
                    lines.add("[compatibility]");
                }
                lines.add(compatibilityHeader + 1, "game_mode = " + gameMode);
                changed = true;
            }
            if (!changed) return;

            StringBuilder text = new StringBuilder();
            for (String line : lines) text.append(line).append('\n');
            writeAtomically(atomic, text.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8));
            AppLog.i("FileSystem", "Patched openxray.ltx game_mode=" + gameMode);
        } catch (IOException e) {
            throw new IOException("Cannot update " + cfg + ": " + e.getMessage(), e);
        }
    }

    // CMainMenu sends this on SDL's Android UI thread.
    private static final int COMMAND_TOUCH_MENU = COMMAND_USER;
    private static final int COMMAND_TOUCH_DIALOG = COMMAND_USER + 1;
    private boolean touchMenuOpen;
    private boolean touchDialogOpen;

    @Override
    protected boolean onUnhandledMessage(int command, Object param) {
        if ((command == COMMAND_TOUCH_MENU || command == COMMAND_TOUCH_DIALOG) && param instanceof Integer) {
            boolean open = ((Integer) param) != 0;
            if (command == COMMAND_TOUCH_MENU) {
                touchMenuOpen = open;
            } else {
                touchDialogOpen = open;
            }
            if (mTouchOverlay != null) {
                boolean showControls = !touchMenuOpen && !touchDialogOpen;
                if (!showControls) mTouchOverlay.cancelActiveTouches();
                mTouchOverlay.setVisibility(showControls ? View.VISIBLE : View.INVISIBLE);
            }
            return true;
        }
        return super.onUnhandledMessage(command, param);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (touchDialogOpen && !touchMenuOpen && event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                onBackPressed();
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void onBackPressed() {
        if (touchDialogOpen && !touchMenuOpen) {
            SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
            SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
            return;
        }
        super.onBackPressed();
    }

    private void setupTouchControls() {
        if (mLayout == null) {
            AppLog.w("TouchControls", "mLayout is null, cannot setup touch overlay");
            return;
        }

        // Do not put an invisible touch or camera target above the SDL surface.
        if (!TouchLayoutConfig.loadLayout(this).overlayEnabled) return;
        mTouchOverlay = new TouchOverlayView(this);

        Intent intent = getIntent();
        if (intent != null) {
            float opacity = intent.getFloatExtra("extra_touch_opacity", 0.6f);
            float scale = intent.getFloatExtra("extra_touch_scale", 1.0f);
            float sens = intent.getFloatExtra("extra_look_sensitivity", 1.0f);
            int smoothing = Math.max(0, Math.min(100, intent.getIntExtra("extra_touch_smoothing", 0)));

            AppLog.i("TouchControls", "Touch controls params: opacity=" + opacity + ", scale=" + scale + ", sens=" + sens + ", smoothing=" + smoothing + "%");
            // Кнопка детектора артефактов — только CoP и Clear Sky.
            String mode = intent.getStringExtra("extra_game_mode");
            boolean detector = "cop".equals(mode) || "cs".equals(mode);
            AppLog.i("TouchControls", "Detector button enabled: " + detector + " (mode=" + mode + ")");
            mTouchOverlay.setDetectorEnabled(detector);
            mTouchOverlay.setOverlayAlpha(opacity);
            mTouchOverlay.setControlsScale(scale);
            mTouchOverlay.setLookSensitivity(sens);
            mTouchOverlay.setLookSmoothing(smoothing);
        }

        android.widget.RelativeLayout.LayoutParams params = new android.widget.RelativeLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        );
        mTouchOverlay.setVisibility(touchMenuOpen || touchDialogOpen ? View.INVISIBLE : View.VISIBLE);
        mLayout.addView(mTouchOverlay, params);
        AppLog.i("TouchControls", "Touch overlay added to layout.");
    }

}
