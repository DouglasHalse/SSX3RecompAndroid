package com.douglashalse.ssx3;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.ParcelFileDescriptor;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import java.io.File;
import java.util.ArrayList;

/**
 * The first screen: import the game from the player's own disc image, then play.
 *
 * SSX 3's data cannot ship with the port, and the only copy a player has is
 * their own disc. So this asks for the image through the system file picker,
 * checks it against the PAL disc the port was recompiled from, and extracts it
 * into the app's own storage (no permission needed there) with a progress bar.
 *
 * The screen is drawn rather than inflated: it is shaped like the game's own
 * front end -- art, a scrim, one wide PLAY tile and three smaller ones -- which
 * a column of standard widgets cannot be in the ~380 dp a phone gives a
 * landscape activity. The extraction itself is C (src/android/xiso.c) behind
 * libssx3import.so: it reads the image in place through the picked descriptor,
 * so a 1.4 GB image does not have to be copied first.
 */
public class LauncherActivity extends Activity {

    static {
        System.loadLibrary("ssx3import");
    }

    private static final int PICK_IMAGE = 1;

    private static final String REPO_URL = "https://github.com/DouglasHalse/SSX3RecompAndroid";

    private static final String LATEST_API =
            "https://api.github.com/repos/DouglasHalse/SSX3RecompAndroid/releases/latest";

    private static final int ORANGE = 0xFFFF7A12;
    private static final int ORANGE_DEEP = 0xFFE94A00;

    /* The launcher's backdrop: a CC0 photograph at 3200x1800, so a 1440p
     * tablet gets it 1:1. Provenance in NOTICE.md. */
    private static final int BACKDROP = R.drawable.launcher_bg;

    private Home home;
    private android.graphics.Bitmap backdropArt;

    private boolean installed;      // game data on the device
    private boolean busy;           // extracting: the tiles are inert
    private String statusText = "";
    private String detailText = "";
    /* The bar is showing a failure: refresh() must not wipe it. */
    private boolean statusIsError;
    private int progress = -1;      // 0..1000 while extracting, else -1

    private String updateText = "checking…";
    private int updateColor = 0xFF7F93A3;
    private String updateUrl;       // set when there is a newer release to open
    private String sizeText = "0 MB";   // game data size, measured when it changes

    private final Handler handler = new Handler();
    /* One import per process: the worker and its outcome live in statics, so an
     * Activity recreated while it runs (a return to the app, a configuration
     * change) neither starts a second extraction nor shows Play for the old
     * tree; the new instance follows the same worker from pollProgress(). */
    private static volatile boolean sImporting;
    private static volatile String sImportError;   // null once an import succeeded
    private File gameDir;
    private File stagingDir;                        // game.importing, swapped in when complete

    /* ---- native side (xiso.c) ---- */
    private native String nativeProbe(long fd);       /* "PAL disc: ..." or the reason it is not */
    private native boolean nativeProbeIsPal();        /* did the XBE match this port's build? */
    private native int  nativeExtract(long fd, String destDir);  /* 0 on success */
    private native long nativeDone();
    private native long nativeTotal();
    private native String nativeError();
    private native void nativeClose(long fd);

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        backdropArt = loadBackdrop();
        setContentView(home = new Home());
        home.setOnApplyWindowInsetsListener((v, insets) -> {
            /* getInsets(int) and WindowInsets.Type are API 30; below that the
             * listener only exists to keep the tiles out of the cutout, and the
             * page already carries its own margins. */
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                android.graphics.Insets i = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                home.setInsets(i.left, i.top, i.right, i.bottom);
            }
            return insets;
        });
        hideSystemBars();
        File base = new File(getExternalFilesDir(null), "ssx3");
        gameDir = new File(base, "game");
        stagingDir = new File(base, "game.importing");
        /* An import that died with the process left its half-written staging
         * tree behind; it is an incomplete copy of the image and nothing else. */
        if (!sImporting && stagingDir.exists())
            deleteTree(stagingDir);
        refresh();
        if (sImporting) {
            busy = true;
            setStatus("Importing the disc");
            setDetail("Reading the image in place. This needs about 2.5 GB on the device.");
            pollProgress();
        }
        /* A path to import straight away, for testing the extractor without
         * the picker:
         *   adb shell am start -n com.douglashalse.ssx3/.LauncherActivity
         *       -e import_path /sdcard/Download/game.iso
         * Same code path as a picked descriptor; the only difference is who
         * opened the file. */
        /* Only on a fresh start: a recreated activity re-delivers the same
         * intent, and re-running an import nobody asked for is worse than
         * ignoring it. */
        if (saved == null) {
            String straight = getIntent().getStringExtra("import_path");
            if (straight != null)
                importPath(new File(straight));
            /* The same for a content:// document, which is what the picker hands
             * back -- lets the descriptor path be tested without driving the
             * picker UI:
             *   adb shell am start ... -e import_uri content://... */
            String uriString = getIntent().getStringExtra("import_uri");
            if (uriString != null)
                importUri(Uri.parse(uriString));
        }
        checkForUpdate();
    }

    private void hideSystemBars() {
        try {
            getWindow().getInsetsController().hide(
                    WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            getWindow().getInsetsController().setSystemBarsBehavior(
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        } catch (Throwable ignored) { }
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) hideSystemBars();
    }

    private void importUri(Uri uri) {
        long fd;
        try {
            ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r");
            if (pfd == null) {
                fail("The picker gave no file for that image");
                return;
            }
            fd = pfd.detachFd();
        } catch (Exception e) {
            fail("Cannot open that image: " + e.getMessage());
            return;
        }
        onDescriptor(fd);
    }

    private void importPath(File file) {
        long fd;
        try {
            ParcelFileDescriptor pfd = ParcelFileDescriptor.open(
                    file, ParcelFileDescriptor.MODE_READ_ONLY);
            fd = pfd.detachFd();
        } catch (Exception e) {
            fail("Cannot open " + file + ": " + e.getMessage());
            return;
        }
        onDescriptor(fd);
    }

    /** Probe a descriptor, then import it: the one path every entry shares. */
    private void onDescriptor(long fd) {
        String probe = nativeProbe(fd);
        setDetail(probe);
        if (!nativeProbeIsPal()) {
            nativeClose(fd);
            fail("Not the disc this port needs");
            return;
        }
        if (getIntent().getBooleanExtra("probe_only", false)) {
            setStatus("Probe only: this disc would be imported");
            nativeClose(fd);
            return;
        }
        if (installed) {
            final long ffd = fd;
            new AlertDialog.Builder(this)
                    .setTitle("Replace the game data?")
                    .setMessage("Your saves are kept. The installed game files are replaced.")
                    .setPositiveButton("Replace", (d, w) -> startExtract(ffd))
                    .setNegativeButton("Cancel", (d, w) -> nativeClose(ffd))
                    .show();
            return;
        }
        startExtract(fd);
    }

    private void startExtract(final long fd) {
        if (sImporting)
            return;
        sImporting = true;
        sImportError = null;
        statusIsError = false;
        busy = true;
        progress = 0;
        setStatus("Importing the disc");
        setDetail("Reading the image in place. This needs about 2.5 GB on the device.");

        /* Into game.importing, never into game/: an extraction that dies
         * halfway (app killed, image unreadable, storage full) must not leave
         * a half-written game/ that the launcher then offers to play — the
         * game boots on it and stops at the disc-problem screen. The old tree
         * stays until the new one is complete. */
        final File stage = stagingDir, dest = gameDir;
        deleteTree(stage);
        /* 8 MB of stack, not the ART default: what the reader recurses to
         * depends on the image, and an 8 MB stack makes a pathological table
         * a slow failure instead of a crash. */
        new Thread(null, () -> {
            int rc = nativeExtract(fd, stage.getAbsolutePath());
            String err;
            if (rc == 0) {
                err = promote(stage, dest);
            } else {
                err = nativeError();
                deleteTree(stage);
            }
            sImportError = err;
            sImporting = false;
        }, "xiso-extract", 8L * 1024 * 1024).start();
        pollProgress();
    }

    private void pollProgress() {
        if (!sImporting) {
            busy = false;
            progress = -1;
            if (sImportError != null) {
                statusIsError = true;
                setStatus("Import failed");
                setDetail(sImportError);
            }
            refresh();
            return;
        }
        long total = nativeTotal(), done = nativeDone();
        if (total > 0) {
            progress = (int) Math.min(1000, done * 1000 / total);
            setDetail((done / (1024 * 1024)) + " / " + (total / (1024 * 1024)) + " MB");
        }
        handler.postDelayed(this::pollProgress, 250);
    }

    /** Swap the finished staging tree in for game/. Saves left inside the old
     *  tree (UDATA/TDATA, builds before the save dir moved) are carried over.
     *  Returns null, or why the swap failed; the old tree is put back then. */
    private static String promote(File stage, File dest) {
        File old = new File(dest.getParentFile(), "game.old");
        deleteTree(old);
        boolean had = dest.exists();
        if (had && !dest.renameTo(old)) {
            deleteTree(stage);
            return "could not move the old game data aside";
        }
        if (!stage.renameTo(dest)) {
            if (had)
                old.renameTo(dest);
            deleteTree(stage);
            return "could not move the imported files into place";
        }
        boolean kept = true;
        for (String keep : new String[]{"UDATA", "TDATA"}) {
            File from = new File(old, keep), to = new File(dest, keep);
            if (from.isDirectory() && !to.exists() && !from.renameTo(to))
                kept = false;
        }
        if (kept)
            deleteTree(old);
        return null;
    }

    private static void deleteTree(File f) {
        if (f == null || !f.exists())
            return;
        File[] kids = f.listFiles();
        if (kids != null)
            for (File k : kids)
                deleteTree(k);
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }

    private void setStatus(String s) {
        statusText = s;
        if (home != null) home.invalidate();
    }

    private void setDetail(String s) {
        detailText = s == null ? "" : s;
        if (home != null) home.invalidate();
    }

    private void fail(String s) {
        setStatus(s);
        if (home != null) home.invalidate();
    }

    private void openUrl(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (Exception e) {
            fail("No browser to open " + url);
        }
    }

    /* One request per launch: GitHub's latest release against this build, shown
     * on the header chip so a player who never opens a browser still learns the
     * build is old. Tapping the chip retries, or opens it. */
    private void checkForUpdate() {
        setUpdate("checking…", 0xFF7F93A3, null);
        final String mine = BuildInfo.VERSION;
        new Thread(new Runnable() {
            @Override
            public void run() {
                String tag = "", page = "";
                java.net.HttpURLConnection c = null;
                try {
                    c = (java.net.HttpURLConnection) new java.net.URL(LATEST_API).openConnection();
                    c.setConnectTimeout(6000);
                    c.setReadTimeout(6000);
                    c.setRequestProperty("Accept", "application/vnd.github+json");
                    c.setRequestProperty("User-Agent", "SSX3RecompAndroid/" + mine);
                    if (c.getResponseCode() == 200) {
                        java.io.BufferedReader r = new java.io.BufferedReader(
                                new java.io.InputStreamReader(c.getInputStream(), "UTF-8"));
                        StringBuilder b = new StringBuilder();
                        for (String line; (line = r.readLine()) != null; )
                            b.append(line);
                        r.close();
                        org.json.JSONObject j = new org.json.JSONObject(b.toString());
                        tag = j.optString("tag_name", "");
                        page = j.optString("html_url", "");
                    }
                } catch (Exception e) {
                    /* offline, no route, rate limited: the chip says so */
                } finally {
                    if (c != null)
                        c.disconnect();
                }
                final String latestTag = tag, releasePage = page;
                runOnUiThread(() -> showUpdate(mine, latestTag, releasePage));
            }
        }, "update-check").start();
    }

    private void showUpdate(String mine, String tag, String page) {
        String latest = tag != null && tag.startsWith("android-v")
                ? tag.substring("android-v".length()) : "";
        if (latest.isEmpty()) {
            setUpdate("update check failed", 0xFF8A97A6, null);
            return;
        }
        if (compareVersions(latest, mine) <= 0) {
            setUpdate("up to date", 0xFF77E0A0, null);
        } else {
            setUpdate("update " + latest, 0xFFE8B341,
                    page != null && page.startsWith("http") ? page : REPO_URL + "/releases/latest");
        }
    }

    private void setUpdate(String text, int colour, String url) {
        updateText = text;
        updateColor = colour;
        updateUrl = url;
        if (home != null) home.invalidate();
    }

    /* 0.1.10 sorts above 0.1.9; a dev build compares by its numeric part. */
    private static int compareVersions(String a, String b) {
        String[] x = a.split("[-.+_]"), y = b.split("[-.+_]");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            int xi = i < x.length ? piece(x[i]) : 0;
            int yi = i < y.length ? piece(y[i]) : 0;
            if (xi != yi)
                return xi < yi ? -1 : 1;
        }
        return 0;
    }

    /* "15d" counts as 15: a dev suffix must not read as zero. */
    private static int piece(String s) {
        int n = 0;
        for (int i = 0; i < s.length() && i < 6; i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') break;
            n = n * 10 + (c - '0');
        }
        return n;
    }

    /** <root>/recomp.cfg, so the game starts with what the settings screen says. */
    private void writeSettings() {
        try {
            Settings.write(this, new File(getExternalFilesDir(null), "ssx3"));
        } catch (Exception e) {
            fail("Cannot write settings: " + e.getMessage());
        }
    }

    /** What state the game data is in. */
    private void refresh() {
        File xbe = new File(gameDir, "default.xbe");
        File data = new File(gameDir, "data");
        installed = xbe.isFile() && data.isDirectory();
        sizeText = installed ? sizeOf(gameDir) : "0 MB";
        /* The tiles say what is installed; the bar carries work in progress and
         * what went wrong -- so a failure set just before this call survives it. */
        if (!statusIsError) {
            setStatus(null);
            setDetail(null);
        }
        if (home != null) home.invalidate();
    }

    private static String sizeOf(File f) {
        long total = 0;
        File[] kids = f.listFiles();
        if (kids == null)
            return "0 MB";
        for (File k : kids)
            total += k.isDirectory() ? dirSize(k) : k.length();
        return (total / (1024 * 1024)) + " MB";
    }

    private static long dirSize(File dir) {
        long total = 0;
        File[] kids = dir.listFiles();
        if (kids == null)
            return 0;
        for (File k : kids)
            total += k.isDirectory() ? dirSize(k) : k.length();
        return total;
    }

    private void chooseImage() {
        Uri last = lastImage();
        if (last != null) {
            new AlertDialog.Builder(this)
                    .setTitle("Import from the last image?")
                    .setMessage("The disc image picked before is still reachable. Its files are read again from the same place.")
                    .setPositiveButton("That image", (d, w) -> importUri(last))
                    .setNegativeButton("Choose another", (d, w) -> pickImage())
                    .setNeutralButton("Cancel", null)
                    .show();
            return;
        }
        pickImage();
    }

    /* The grant outlives the picker, so a re-import after a cleared data folder,
     * a failed extract or a reboot does not need the file manager again. Not
     * every provider grants persistence; without it the picker is used. */
    private void rememberImage(Uri uri) {
        try {
            getContentResolver().takePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) {
        }
        getPreferences(MODE_PRIVATE).edit().putString("image_uri", uri.toString()).apply();
    }

    /** The remembered image, if its grant still opens; otherwise null. */
    private Uri lastImage() {
        String s = getPreferences(MODE_PRIVATE).getString("image_uri", null);
        if (s == null)
            return null;
        Uri u = Uri.parse(s);
        try {
            ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(u, "r");
            if (pfd == null)
                throw new IllegalStateException("no descriptor");
            pfd.close();
            return u;
        } catch (Exception e) {
            getPreferences(MODE_PRIVATE).edit().remove("image_uri").apply();
            return null;
        }
    }

    private void pickImage() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        /* Everything, deliberately: disc images are reported as
         * application/octet-stream by some providers and
         * application/x-iso9660-image by others, and a MIME filter that misses
         * one hides the exact file the player is looking for. What the file is
         * gets decided after it is picked, by reading it. */
        i.setType("*/*");
        /* Open where disc images usually are. A provider that does not know
         * this URI ignores it and shows its own start page. */
        String start = getIntent().getStringExtra("initial_uri");
        if (start == null)
            start = "content://com.android.providers.downloads.documents/root/downloads";
        try {
            i.putExtra("android.provider.extra.INITIAL_URI", Uri.parse(start));
        } catch (Exception ignored) {
        }
        startActivityForResult(i, PICK_IMAGE);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        Uri uri = (request == PICK_IMAGE && result == RESULT_OK && data != null)
                ? data.getData() : null;
        if (uri != null) {
            rememberImage(uri);
            importUri(uri);
        }
    }

    private void play() {
        GpuDrivers.ensureBundled(this, GpuDrivers.TURNIP);
        writeSettings();
        startActivity(new Intent(this, GameActivity.class));
    }

    private void openOptions() {
        startActivity(new Intent(this, SettingsActivity.class));
    }

    /** The port's own directory: game data, settings, and every file a report needs. */
    private File rootDir() {
        return new File(getExternalFilesDir(null), "ssx3");
    }

    /** The report, in a dialog that can copy it, share it, or save it as a file. */
    private void showLogs() {
        new Thread(() -> {
            final String report = LogReport.build(LauncherActivity.this, rootDir());
            runOnUiThread(() -> showReportDialog(report));
        }, "log-report").start();
    }

    private void showReportDialog(final String report) {
        final float d = getResources().getDisplayMetrics().density;
        final int pad = (int) (14 * d);
        final android.app.Dialog dlg = new android.app.Dialog(this);

        android.widget.LinearLayout col = new android.widget.LinearLayout(this);
        col.setOrientation(android.widget.LinearLayout.VERTICAL);
        col.setPadding(pad, pad, pad, pad);
        col.setBackgroundColor(0xFF0A1218);

        android.widget.TextView tv = new android.widget.TextView(this);
        tv.setTypeface(android.graphics.Typeface.MONOSPACE);
        tv.setTextSize(9.5f);
        tv.setTextColor(0xFFCFE0EC);
        tv.setTextIsSelectable(true);
        tv.setText(report);

        android.widget.ScrollView sc = new android.widget.ScrollView(this);
        sc.addView(tv);
        col.addView(sc, new android.widget.LinearLayout.LayoutParams(
                android.widget.LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        android.widget.LinearLayout row = new android.widget.LinearLayout(this);
        row.setOrientation(android.widget.LinearLayout.HORIZONTAL);
        row.setPadding(0, pad, 0, 0);

        String[] names = {"Copy", "Share", "Save file", "Close"};
        Runnable[] acts = {
                () -> copyLogs(report),
                () -> shareReport(report),
                () -> saveReport(report),
                dlg::dismiss,
        };
        for (int i = 0; i < names.length; i++) {
            final Runnable act = acts[i];
            android.widget.Button btn = new android.widget.Button(this);
            btn.setText(names[i]);
            btn.setAllCaps(false);
            btn.setTextSize(11f);
            btn.setBackgroundColor(i == 3 ? 0xFF16232C : 0xFF2E86AB);
            btn.setTextColor(0xFFFFFFFF);
            btn.setOnClickListener(v -> act.run());
            android.widget.LinearLayout.LayoutParams lp =
                    new android.widget.LinearLayout.LayoutParams(0,
                            android.widget.LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
            lp.setMargins((int) (3 * d), 0, (int) (3 * d), 0);
            row.addView(btn, lp);
        }
        col.addView(row, new android.widget.LinearLayout.LayoutParams(
                android.widget.LinearLayout.LayoutParams.MATCH_PARENT,
                android.widget.LinearLayout.LayoutParams.WRAP_CONTENT));

        dlg.setContentView(col);
        dlg.setTitle("Report");
        dlg.show();
        android.view.Window w = dlg.getWindow();
        if (w != null) {
            int sw = getResources().getDisplayMetrics().widthPixels;
            int sh = getResources().getDisplayMetrics().heightPixels;
            w.setLayout((int) (sw * 0.92f), (int) (sh * 0.86f));
        }
    }

    /** Share hands the text to any app that takes text: the GitHub app, mail, a chat. */
    private void shareReport(String report) {
        Intent i = new Intent(Intent.ACTION_SEND);
        i.setType("text/plain");
        i.putExtra(Intent.EXTRA_SUBJECT,
                "SSX 3 report " + BuildInfo.VERSION + " (" + BuildInfo.COMMIT + ")");
        i.putExtra(Intent.EXTRA_TEXT, report + "\n" + whereToPost());
        startActivity(Intent.createChooser(i, "Share report"));
    }

    /** Saves the same text under Download/ssx3, where a file manager, the
     *  browser's upload button and adb all reach it. MediaStore asks no
     *  permission; MANAGE_EXTERNAL_STORAGE is optional in this app. */
    private void saveReport(String report) {
        String name = "ssx3-report-" + BuildInfo.COMMIT + "-"
                + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US)
                        .format(new java.util.Date()) + ".txt";
        android.content.ContentValues cv = new android.content.ContentValues();
        cv.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, name);
        cv.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, "text/plain");
        cv.put(android.provider.MediaStore.MediaColumns.RELATIVE_PATH, "Download/ssx3");

        Uri out = getContentResolver().insert(
                android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
        if (out == null) {
            android.widget.Toast.makeText(this, "Could not save the report",
                    android.widget.Toast.LENGTH_LONG).show();
            return;
        }
        try (java.io.OutputStream os = getContentResolver().openOutputStream(out)) {
            if (os == null) throw new java.io.IOException("no stream");
            os.write(report.getBytes("UTF-8"));
            os.flush();
            android.widget.Toast.makeText(this, "Saved Download/ssx3/" + name,
                    android.widget.Toast.LENGTH_LONG).show();
        } catch (Exception e) {
            android.widget.Toast.makeText(this, "Could not save: " + e.getMessage(),
                    android.widget.Toast.LENGTH_LONG).show();
        }
    }

    private static String whereToPost() {
        return "Something wrong with this build?\n" + REPO_URL + "/issues\n";
    }

    /** The whole report goes to the clipboard, with the place to post it. */
    private void copyLogs(String report) {
        android.content.ClipboardManager cm =
                (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        if (cm == null) return;
        cm.setPrimaryClip(android.content.ClipData.newPlainText("SSX3 log",
                report + "\n" + whereToPost()));
        android.widget.Toast.makeText(this, "Copied — paste it into the report",
                android.widget.Toast.LENGTH_SHORT).show();
    }

    /* ------------------------------------------------------------------ */

    /**
     * The home screen. One wide PLAY tile carries the primary action; the other
     * three are the things a player needs before or around it. The game state
     * sits on the scrim above them, where it stays readable over the art.
     */
    private class Home extends View {

        private final ArrayList<RectF> zones = new ArrayList<>();
        private final ArrayList<Runnable> actions = new ArrayList<>();
        private final float d, s;
        private float w, h;          // content box, inside the cutout and bars
        private float fw, fh;        // full surface, for the backdrop
        private float insetL, insetT, insetR, insetB;

        Home() {
            super(LauncherActivity.this);
            d = getResources().getDisplayMetrics().density;
            s = getResources().getDisplayMetrics().scaledDensity;
            setBackgroundColor(0xFF050A0E);
            setSystemUiVisibility(SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
        }

        private float dp(float v) { return v * d; }
        private float sp(float v) { return v * s; }

        @Override
        protected void onSizeChanged(int width, int height, int oldw, int oldh) {
            fw = width;
            fh = height;
            relayout();
        }

        void setInsets(float l, float t, float r, float b) {
            insetL = l;
            insetT = t;
            insetR = r;
            insetB = b;
            relayout();
        }

        private void relayout() {
            w = fw - insetL - insetR;
            h = fh - insetT - insetB;
            invalidate();
        }

        private void hot(float l, float t, float r, float b, Runnable action) {
            zones.add(new RectF(l, t, r, b));
            actions.add(action);
        }

        @Override
        protected void onDraw(Canvas c) {
            super.onDraw(c);
            zones.clear();
            actions.clear();

            /* The backdrop runs under the cutout; the tiles do not. */
            Art.plate(c, fw, fh, d, backdropArt);
            c.save();
            c.translate(insetL, insetT);
            header(c);
            state(c);
            bar(c);
            legal(c);
            c.restore();
        }

        private void header(Canvas c) {
            Ui.textGradient(c, "SSX", dp(26), dp(48), sp(34), Ui.COND, -0.09f,
                    0xFFFFFFFF, 0xFF9FD2E8);
            float w0 = Ui.width("SSX", sp(34), Ui.COND, -0.09f);
            Ui.text(c, " 3", dp(26) + w0, dp(48), sp(34), ORANGE, Ui.COND, -0.09f);
            Ui.tracked(c, "RECOMPILED FOR ANDROID", dp(28), dp(63), sp(7.5f), 0xCCC7DCEA,
                    Ui.MED, dp(1.7f));
            Ui.tracked(c, REPO_URL.substring("https://".length()), dp(28), dp(74), sp(7),
                    0x8FA8BAC9, Ui.MED, dp(0.5f));

            String label = shortBuild() + "  ·  " + updateText;
            float tw = Ui.trackedWidth(label, sp(8), Ui.MED, dp(0.6f));
            float cw = tw + dp(26);
            float cx = w - dp(26) - cw;
            Ui.rr(c, cx, dp(22), w - dp(26), dp(48), dp(13), 0x66040A0F);
            Ui.rrLine(c, cx, dp(22), w - dp(26), dp(48), dp(13), 0x33FFFFFF, dp(0.7f));
            Ui.disc(c, cx + dp(12), dp(35), dp(3f), updateColor);
            Ui.tracked(c, label, cx + dp(20), Ui.centred(dp(22), dp(48), sp(8), Ui.MED),
                    sp(8), 0xFFDCEAF4, Ui.MED, dp(0.6f));
            hot(cx, dp(18), w - dp(22), dp(52), () -> {
                if (updateUrl != null) {
                    openUrl(updateUrl);
                } else {
                    checkForUpdate();
                }
            });
        }

        private void state(Canvas c) {
            float m = dp(26);
            float barH = dp(104);
            float barB = h - dp(22);
            float barT = barB - barH;

            String left = statusText == null ? "" : statusText;
            Ui.tracked(c, left.toUpperCase(), m, barT - dp(34), sp(8.5f),
                    installed ? 0xE6FFFFFF : 0xFFFFC466, Ui.MED, dp(1.5f));

            if (detailText != null && detailText.length() > 0) {
                String line = Ui.fit(detailText.replace('\n', ' '), w - 2 * m,
                        sp(7.5f), Ui.REG, 0);
                Ui.text(c, line, m, barT - dp(20), sp(7.5f), 0x99B7C9D6, Ui.REG, 0);
            }

            if (progress >= 0) {
                float py = barT - dp(10);
                Ui.rect(c, m, py, w - m, py + dp(2), 0x33FFFFFF);
                Ui.rect(c, m, py, m + (w - 2 * m) * (progress / 1000f), py + dp(2), ORANGE);
            }
        }

        private void bar(Canvas c) {
            float m = dp(26);
            float barH = dp(104);
            float barB = h - dp(22);
            float barT = barB - barH;
            float gap = dp(12);
            float total = w - 2 * m - 2 * gap;
            float w1 = total * 0.44f, w2 = total * 0.28f, w3 = total * 0.28f;

            float x = m;
            if (installed) {
                playTile(c, x, barT, w1, barH);
            } else {
                accentTile(c, x, barT, w1, barH, busy ? "IMPORTING" : "IMPORT",
                        busy ? "reading the disc" : "your own PAL Xbox disc · 2.5 GB free",
                        busy ? null : LauncherActivity.this::chooseImage);
            }
            x += w1 + gap;
            tile(c, x, barT, w2, barH, "OPTIONS", null, LauncherActivity.this::openOptions);
            x += w2 + gap;
            tile(c, x, barT, w3, barH, "LOGS", null, LauncherActivity.this::showLogs);
        }

        private void playTile(Canvas c, float l, float t, float bw, float bh) {
            if (busy) {
                accentTile(c, l, t, bw, bh, "IMPORTING",
                        progress >= 0 ? (progress / 10) + "% written" : "reading the disc", null);
                return;
            }
            accentFill(c, l, t, bw, bh);
            /* One word, no status line: the tile's only claim is the action. */
            Ui.text(c, "PLAY", l + dp(18), t + bh / 2f + sp(13), sp(38), 0xFFFFFFFF,
                    Ui.COND, -0.10f);

            float r = dp(15);
            float ccx = l + bw - dp(30), ccy = t + bh / 2f;
            c.drawCircle(ccx, ccy, r, Ui.stroke(0x33FFFFFF, r));
            Path tri = new Path();
            tri.moveTo(ccx - dp(4), ccy - dp(6.5f));
            tri.lineTo(ccx + dp(7), ccy);
            tri.lineTo(ccx - dp(4), ccy + dp(6.5f));
            tri.close();
            c.drawPath(tri, Ui.fill(0xFFFFFFFF));
            hot(l, t, l + bw, t + bh, LauncherActivity.this::play);
        }

        private void accentTile(Canvas c, float l, float t, float bw, float bh,
                                String title, String sub, Runnable action) {
            accentFill(c, l, t, bw, bh);
            float size = title.length() > 6 ? sp(26) : sp(38);
            Ui.text(c, title, l + dp(18), t + dp(60), size, 0xFFFFFFFF, Ui.COND, -0.10f);
            Ui.tracked(c, sub.toUpperCase(), l + dp(20), t + dp(80), sp(8), 0xE6FFFFFF,
                    Ui.MED, dp(1.2f));
            if (action != null) hot(l, t, l + bw, t + bh, action);
        }

        private void accentFill(Canvas c, float l, float t, float bw, float bh) {
            Paint q = Ui.stroke(0xFFFFFFFF, 1);
            q.setStyle(Paint.Style.FILL);
            q.setShader(new android.graphics.LinearGradient(l, t, l + bw, t + bh,
                    new int[]{ORANGE, ORANGE_DEEP}, null, android.graphics.Shader.TileMode.CLAMP));
            c.drawRoundRect(l, t, l + bw, t + bh, dp(10), dp(10), q);
            Ui.rrLine(c, l, t, l + bw, t + bh, dp(10), 0x33FFFFFF, dp(0.8f));
        }

        private void tile(Canvas c, float l, float t, float bw, float bh, String title,
                          String sub, Runnable action) {
            boolean on = !busy;
            Ui.rr(c, l, t, l + bw, t + bh, dp(10), on ? 0xB3070D13 : 0x8C070D13);
            Ui.rrLine(c, l, t, l + bw, t + bh, dp(10), on ? 0x2EFFFFFF : 0x1AFFFFFF, dp(0.8f));
            /* A tile with nothing to add centres its label instead of leaving a
             * hole where the second line would be. */
            Ui.text(c, title, l + dp(14), sub == null ? t + bh / 2f + sp(4.5f) : t + dp(36), sp(13),
                    on ? 0xFFFFFFFF : 0x99FFFFFF, Ui.COND, -0.04f);
            if (sub != null)
                Ui.text(c, sub, l + dp(14), t + dp(51), sp(9),
                        on ? 0xFFB9CBD9 : 0x77B9CBD9, Ui.REG, 0);
            Ui.rr(c, l + dp(14), t + bh - dp(20), l + dp(32), t + bh - dp(18), dp(1),
                    on ? 0x66FF7A12 : 0x33FF7A12);
            if (action != null && on) hot(l, t, l + bw, t + bh, action);
        }

        private void legal(Canvas c) {
            Ui.text(c, "SSX 3 is a trademark of its owners. No game data ships with this app.",
                    dp(26), h - dp(7), sp(7), 0x66FFFFFF, Ui.REG, 0);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) return true;
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                for (int i = zones.size() - 1; i >= 0; i--) {
                    if (zones.get(i).contains(e.getX(), e.getY())) {
                        actions.get(i).run();
                        invalidate();
                        return true;
                    }
                }
            }
            return super.onTouchEvent(e);
        }
    }

    /**
     * The backdrop bitmap. The master is 3200x1800, so a 1440p tablet gets it
     * 1:1; inSampleSize quarters that for a 720p phone instead of holding 23 MB
     * of pixels the screen cannot show. It stays a power of two, never dropping
     * below the screen's own size.
     */
    private android.graphics.Bitmap loadBackdrop() {
        android.graphics.BitmapFactory.Options o = new android.graphics.BitmapFactory.Options();
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        int sw = Math.max(dm.widthPixels, dm.heightPixels);
        int sh = Math.min(dm.widthPixels, dm.heightPixels);
        o.inJustDecodeBounds = true;
        android.graphics.BitmapFactory.decodeResource(getResources(), BACKDROP, o);
        o.inSampleSize = 1;
        while (o.outWidth / (o.inSampleSize * 2) >= sw && o.outHeight / (o.inSampleSize * 2) >= sh)
            o.inSampleSize *= 2;
        o.inJustDecodeBounds = false;
        return android.graphics.BitmapFactory.decodeResource(getResources(), BACKDROP, o);
    }

    /** Version alone on a release; a dev build has no tag to look up. */
    private static String shortBuild() {
        return BuildInfo.RELEASE ? "v" + BuildInfo.VERSION : "dev " + BuildInfo.COMMIT;
    }
}
