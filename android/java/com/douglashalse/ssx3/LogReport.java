package com.douglashalse.ssx3;

import android.app.ActivityManager;
import android.content.Context;
import android.content.pm.PackageInfo;
import android.os.Build;
import android.os.PowerManager;
import android.os.StatFs;
import android.util.DisplayMetrics;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.io.BufferedReader;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.Date;
import java.util.Locale;

/**
 * What a bug report needs, gathered from what the port already writes.
 *
 * The dialog used to show logcat's last 400 lines and nothing else. Two things
 * that a report cannot do without were lost that way: the startup lines (the
 * renderer's own verdict on the driver is the first thing a long session pushes
 * out of a 400-line window) and everything about a crash, which leaves no log
 * behind because the process dies with it. The port writes both to files beside
 * the game data -- stderr.log for the whole run, crash.txt for the crash -- so
 * the report is assembled from files and only falls back to logcat for the
 * system lines.
 */
final class LogReport {

    /* GitHub refuses an issue body above 64 KB; a report that cannot be pasted
     * is not a report. */
    private static final int CAP = 60000;
    /* The report is one paste; a run's problems get this many lines before
     * the rest is only counted. */
    private static final int FAILURES = 120;

    private LogReport() { }

    static String build(Context ctx, File root) {
        String s = assemble(ctx, root, 220, 50, 35, 350, true);
        if (s.length() > CAP)
            s = assemble(ctx, root, 150, 40, 20, 120, false);
        if (s.length() > CAP)
            s = s.substring(0, CAP) + "\n… report truncated at 60 KB …\n";
        return s;
    }

    /* Trim the least useful end first: traces, then the system log, then the
     * tail of the run. The failures list and the game-data summary are small
     * and stay in both passes. */
    private static String assemble(Context ctx, File root, int runTail,
                                   int crashHead, int crashTail, int logLines,
                                   boolean withTraces) {
        StringBuilder b = new StringBuilder(16384);
        File crash = newest(root, "crash.txt");

        section(b, "build", buildLine(ctx));
        section(b, "device", deviceLine(ctx));
        section(b, "game data", gameData(root));
        section(b, "renderer", fileText(new File(root, "vkr_report.txt"), 0, 20));
        section(b, "audio", audioStats(root));
        section(b, "settings", settings(root));
        section(b, "toolkit log", fileText(new File(root, "xbox_kernel.log"), 8, 24));
        section(b, "failures", failures(root));
        if (crash != null)
            section(b, "last crash (" + stamp(crash.lastModified()) + ")",
                    fileText(crash, crashHead, crashTail));
        section(b, "last run", fileText(new File(root, "stderr.log"), 18, runTail));
        section(b, "system log", logcat(logLines));
        if (withTraces)
            section(b, "traces", traces(root));
        return b.toString();
    }

    /* ---- sections ---- */

    private static void section(StringBuilder b, String name, String body) {
        if (body == null || body.trim().isEmpty())
            return;
        b.append("== ").append(name).append(" ==\n").append(body.trim()).append("\n\n");
    }

    private static String buildLine(Context ctx) {
        String pkg = "";
        try {
            PackageInfo pi = ctx.getPackageManager().getPackageInfo(ctx.getPackageName(), 0);
            pkg = "code " + pi.versionCode + "\n";
        } catch (Exception ignored) {
        }
        return "Version " + BuildInfo.VERSION + "\n"
                + pkg
                + "Build " + BuildInfo.COMMIT
                + (BuildInfo.TOOLKIT.isEmpty() ? "" : " + toolkit " + BuildInfo.TOOLKIT) + "\n"
                + BuildInfo.DATE;
    }

    private static String deviceLine(Context ctx) {
        StringBuilder b = new StringBuilder();
        b.append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                .append(" (").append(Build.DEVICE).append(", ").append(Build.HARDWARE).append(")\n")
                .append("Android ").append(Build.VERSION.RELEASE)
                .append(" (API ").append(Build.VERSION.SDK_INT).append("), ")
                .append(Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "?")
                .append(", ").append(Locale.getDefault()).append('\n');

        DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
        b.append(dm.widthPixels).append('x').append(dm.heightPixels)
                .append(" @ ").append(dm.densityDpi).append(" dpi, ")
                .append(String.format(Locale.US, "%.2f", dm.density)).append("x\n");

        try {
            ActivityManager am = (ActivityManager) ctx.getSystemService(Context.ACTIVITY_SERVICE);
            if (am != null) {
                ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
                am.getMemoryInfo(mi);
                b.append("RAM ").append(mi.totalMem / (1024 * 1024)).append(" MB, free ")
                        .append(mi.availMem / (1024 * 1024)).append(" MB")
                        .append(mi.lowMemory ? ", low memory" : "").append('\n');
            }
        } catch (Throwable ignored) {
        }
        try {
            StatFs st = new StatFs(ctx.getFilesDir().getAbsolutePath());
            b.append("Storage free ").append(st.getAvailableBytes() / (1024 * 1024)).append(" MB\n");
        } catch (Throwable ignored) {
        }
        try {
            PowerManager pm = (PowerManager) ctx.getSystemService(Context.POWER_SERVICE);
            if (pm != null)
                b.append("Power save ").append(pm.isPowerSaveMode() ? "on" : "off")
                        .append(", thermal ").append(GameActivity.thermalName(pm.getCurrentThermalStatus()))
                        .append('\n');
        } catch (Throwable ignored) {
        }
        try {
            if (Build.VERSION.SDK_INT >= 31) {
                android.app.GameManager gm =
                        (android.app.GameManager) ctx.getSystemService(android.app.GameManager.class);
                int m = gm != null ? gm.getGameMode() : 0;
                b.append("Game mode ").append(
                        m == android.app.GameManager.GAME_MODE_PERFORMANCE ? "performance"
                      : m == android.app.GameManager.GAME_MODE_BATTERY ? "battery"
                      : m == android.app.GameManager.GAME_MODE_STANDARD ? "standard"
                      : "unsupported").append('\n');
            }
        } catch (Throwable ignored) {
        }
        return b.toString();
    }

    /* The servo's own numbers, when this build writes them: the queue it is
     * steering, the rate it is steering with, and how often it ran dry. */
    private static String audioStats(File root) {
        File f = new File(root, "audio_stats.log");
        if (!f.isFile())
            return "";
        long queued = -1, underruns = -1;
        try (BufferedReader r = new BufferedReader(
                new InputStreamReader(new FileInputStream(f)))) {
            String line;
            while ((line = r.readLine()) != null) {
                String[] c = line.split(",");
                if (c.length < 4)
                    continue;
                try {
                    queued = Long.parseLong(c[0].trim());
                    underruns = Long.parseLong(c[3].trim());
                } catch (NumberFormatException ignored) {
                }
            }
        } catch (Exception ignored) {
        }
        return "last: queued " + queued + ", underruns " + underruns + "\n"
                + fileText(f, 1, 12);
    }

    /* recomp.cfg is the launcher's; env.cfg sits beside it and is read after
     * it, so an override there decides what a run actually got. */
    private static String settings(File root) {
        StringBuilder b = new StringBuilder();
        String rc = fileText(new File(root, "recomp.cfg"), 0, 80);
        if (!rc.trim().isEmpty())
            b.append(rc.trim()).append('\n');
        String ec = fileText(new File(root, "env.cfg"), 0, 80);
        if (!ec.trim().isEmpty())
            b.append("-- env.cfg --\n").append(ec.trim()).append('\n');
        return b.toString();
    }

    /* Whether the game data is all there: an interrupted import shows as a
     * missing default.xbe, a short data tree or a missing scdat.big. */
    private static String gameData(File root) {
        File game = new File(root, "game");
        if (!game.isDirectory())
            return "";
        StringBuilder b = new StringBuilder();
        File xbe = new File(game, "default.xbe");
        b.append("default.xbe: ");
        if (xbe.isFile())
            b.append(xbe.length()).append(" bytes\n");
        else
            b.append("MISSING\n");

        File data = new File(game, "data");
        b.append("data: ");
        if (data.isDirectory()) {
            long files = 0, bytes = 0, seen = 0;
            boolean capped = false;
            ArrayDeque<File> todo = new ArrayDeque<File>();
            todo.addLast(data);
            while (!todo.isEmpty()) {
                File d = todo.removeFirst();
                File[] kids = d.listFiles();
                if (kids == null)
                    continue;
                for (File k : kids) {
                    if (++seen > 50000) {
                        capped = true;
                        break;
                    }
                    if (k.isDirectory()) {
                        todo.addLast(k);
                    } else if (k.isFile()) {
                        files++;
                        bytes += k.length();
                    }
                }
                if (capped)
                    break;
            }
            b.append(files).append(" files, ").append(bytes).append(" bytes")
                    .append(capped ? " (walk stopped at 50000 entries)" : "").append('\n');
        } else {
            b.append("MISSING\n");
        }
        File scdat = new File(new File(data, "scripts"), "scdat.big");
        b.append("scdat.big: ");
        if (scdat.isFile())
            b.append(scdat.length()).append(" bytes\n");
        else
            b.append("MISSING\n");
        try {
            StatFs st = new StatFs(game.getAbsolutePath());
            b.append("volume free: ").append(st.getAvailableBytes() / (1024 * 1024)).append(" MB\n");
        } catch (Throwable ignored) {
        }
        return b.toString();
    }

    /* Every WARN/ERROR/CRIT line of the whole run, not just what survives the
     * head/tail cut of `last run`, plus the crash/halt/unresolved-call markers. */
    private static String failures(File root) {
        StringBuilder b = new StringBuilder();
        int[] counts = new int[2];          /* kept, total */
        collectFailures(new File(root, "stderr.log"), b, counts);
        collectFailures(new File(root, "xbox_kernel.log"), b, counts);
        if (counts[1] == 0)
            return "";
        if (counts[1] > counts[0])
            b.append("… ").append(counts[1] - counts[0]).append(" more …\n");
        return b.toString();
    }

    private static void collectFailures(File f, StringBuilder b, int[] counts) {
        if (f == null || !f.isFile() || f.length() == 0)
            return;
        BufferedReader r = null;
        try {
            r = new BufferedReader(new InputStreamReader(new FileInputStream(f), "UTF-8"), 8192);
            String line;
            while ((line = r.readLine()) != null) {
                if (!isFailureLine(line))
                    continue;
                counts[1]++;
                if (counts[0] < FAILURES) {
                    b.append(line).append('\n');
                    counts[0]++;
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (r != null) try { r.close(); } catch (IOException ignored) { }
        }
    }

    private static boolean isFailureLine(String l) {
        if (l.contains("[CRASH]") || l.contains("[HALT]") || l.contains("[DISC]")
                || l.contains("[ICALL] Failed") || l.contains("[ABI]"))
            return true;
        for (int i = 0; i + 27 <= l.length(); i++) {
            /* HH:MM:SS.mmm +   s.ss LEVEL [CAT] … (may follow a line written
             * without a trailing newline) */
            if (l.charAt(i + 2) == ':' && l.charAt(i + 5) == ':' && l.charAt(i + 8) == '.'
                    && l.charAt(i + 12) == ' ' && l.charAt(i + 13) == '+') {
                String lv = levelAt(l, i + 21);
                if (lv.equals("WARN") || lv.equals("ERROR") || lv.equals("CRIT")
                        || lv.equals("CRITICAL"))
                    return true;
            }
            /* [HH:MM:SS.mmm] WARN /ERROR [SUBSYS] … (toolkit xbox_log) */
            if (l.charAt(i) == '[' && l.charAt(i + 3) == ':' && l.charAt(i + 6) == ':'
                    && l.charAt(i + 9) == '.' && l.charAt(i + 13) == ']'
                    && l.charAt(i + 14) == ' ') {
                String lv = levelAt(l, i + 15);
                if (lv.equals("WARN") || lv.equals("ERROR"))
                    return true;
            }
        }
        return false;
    }

    private static String levelAt(String l, int from) {
        int i = from;
        while (i < l.length() && l.charAt(i) != ' ' && l.charAt(i) != '[')
            i++;
        return l.substring(from, i);
    }

    /* boot.trace and layout.trace are small and specific: the boot stage timings
     * and the widget layout the game ended up with. */
    private static String traces(File root) {
        StringBuilder b = new StringBuilder();
        b.append("-- boot.trace --\n").append(fileText(new File(root, "boot.trace"), 0, 24));
        b.append("\n-- layout.trace --\n").append(fileText(new File(root, "layout.trace"), 0, 16));
        String st = fileText(new File(root, "game_state.txt"), 0, 6);
        if (!st.trim().isEmpty())
            b.append("\n-- game_state.txt --\n").append(st);
        File sig = new File(root, "signals.log");
        if (sig.isFile()) {
            long lines = 0;
            BufferedReader r = null;
            try {
                r = new BufferedReader(new InputStreamReader(new FileInputStream(sig), "UTF-8"), 8192);
                while (r.readLine() != null)
                    lines++;
            } catch (Exception ignored) {
            } finally {
                if (r != null) try { r.close(); } catch (IOException ignored) { }
            }
            b.append("\n-- signals.log --\n").append(lines).append(" lines, ")
                    .append(sig.length()).append(" bytes (appended across runs)\n");
        }
        return b.toString();
    }

    /* ---- reading ---- */

    /** The file's first `head` and last `tail` lines, with what was left out said. */
    static String fileText(File f, int head, int tail) {
        if (f == null || !f.isFile() || f.length() == 0)
            return "";
        BufferedReader r = null;
        try {
            r = new BufferedReader(new InputStreamReader(new FileInputStream(f), "UTF-8"), 8192);
            StringBuilder sb = new StringBuilder();
            String line;
            int n = 0;
            long total = 0;
            String[] first = new String[head];
            int nf = 0;
            ArrayDeque<String> last = new ArrayDeque<String>();
            while ((line = r.readLine()) != null) {
                total++;
                if (nf < head) first[nf++] = line;
                else {
                    if (tail <= 0) continue;
                    if (last.size() == tail) last.removeFirst();
                    last.addLast(line);
                }
                n++;
            }
            for (int k = 0; k < nf; k++)
                sb.append(first[k]).append('\n');
            long omitted = total - nf - last.size();
            if (omitted > 0)
                sb.append("… ").append(omitted).append(" line(s) left out …\n");
            for (String l : last)
                sb.append(l).append('\n');
            return sb.toString();
        } catch (Exception e) {
            return "(could not read " + f.getName() + ": " + e.getMessage() + ")\n";
        } finally {
            if (r != null) try { r.close(); } catch (IOException ignored) { }
        }
    }

    /** An app may read its own UID's logcat without READ_LOGS; the game runs in
     *  this process, so its lines are ours. Crash lines from debuggerd are not,
     *  which is what crash.txt is for. */
    private static String logcat(int keep) {
        return run(new String[]{"logcat", "-d", "-v", "threadtime", "-s", "SSX3:V"}, keep);
    }

    private static String run(String[] cmd, int keep) {
        Process p = null;
        try {
            p = new ProcessBuilder(cmd).redirectErrorStream(true).start();
            ArrayDeque<String> tail = new ArrayDeque<String>();
            BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()));
            String line;
            while ((line = r.readLine()) != null) {
                if (tail.size() == keep) tail.removeFirst();
                tail.addLast(line);
            }
            StringBuilder b = new StringBuilder();
            for (String l : tail) b.append(l).append('\n');
            return b.toString();
        } catch (Throwable t) {
            return "(logcat unavailable: " + t.getMessage() + ")\n";
        } finally {
            if (p != null) try { p.destroy(); } catch (Throwable ignored) { }
        }
    }

    private static File newest(File root, String name) {
        File f = new File(root, name);
        return f.isFile() ? f : null;
    }

    private static String stamp(long ms) {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.US).format(new Date(ms));
    }
}
