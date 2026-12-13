package com.douglashalse.ssx3;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import java.io.File;
import java.util.ArrayList;

/**
 * Settings, one section at a time: a rail on the left, the rows of the chosen
 * section on the right, every value on screen and editable in place.
 *
 * Rows rather than a switchboard, and no modal pickers: each option is an
 * enumeration the game reads as a string ({@code RECOMP_MSAA=4}), and a control
 * that shows all of its stops is both faster to use and honest about what the
 * game will get. Two values are a switch, three or four are segments, longer
 * lists are a slider over the same discrete stops.
 */
public class SettingsActivity extends Activity {

    private static final int BG = 0xFF070C11;
    private static final int FG = 0xFFF2F7FB;
    private static final int MUTED = 0xFF7C93A6;
    private static final int ACCENT = 0xFFFF7A12;
    private static final int ICE = 0xFF6FD2FF;

    private static final int ROW_DP = 48;

    private Options options;
    private File root;

    /* What the renderer wrote on its last run, if it has run: the Graphics screen
     * shows it so a report can name the path and the driver without a logcat. */
    private String reportPath, reportVer, reportDev, reportWhy;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        root = new File(getExternalFilesDir(null), "ssx3");
        readReport();
        setContentView(options = new Options());
        options.setOnApplyWindowInsetsListener((v, insets) -> {
            /* API 30, like the launcher's: on 29 the page keeps its margins. */
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                android.graphics.Insets i = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                options.setInsets(i.left, i.top, i.right, i.bottom);
            }
            return insets;
        });
        hideSystemBars();
    }

    private void hideSystemBars() {
        try {
            getWindow().getInsetsController().hide(
                    WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
        } catch (Throwable ignored) { }
    }

    @Override
    protected void onResume() {
        super.onResume();
        readReport();
        if (options != null) options.invalidate();
    }

    private static final int PICK_IMAGE = 0x5358;

    /**
     * Pick a disc image from here and hand it to the launcher: that screen owns
     * the extractor and the progress it reports, and this one has nothing to
     * say about either.
     */
    private void pickImage() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, PICK_IMAGE);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req != PICK_IMAGE) return;
        Uri uri = res == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) return;
        /* CLEAR_TOP on its own rebuilds the launcher, so onCreate sees the extra
         * exactly as it would after a pick made on that screen. */
        startActivity(new Intent(this, LauncherActivity.class)
                .putExtra("import_uri", uri.toString())
                .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP));
        finish();
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) hideSystemBars();
    }

    /* The LAST RUN head is one ellipsised line; the renderer's path string now
     * carries three choices, so the screen gets compact words and the full
     * string stays in vkr_report.txt. */
    private static String shortPath(String p) {
        return p.replace(", ", " · ")
                .replace("render pass path", "render pass")
                .replace("dynamic rendering", "dyn render")
                .replace("push descriptors", "push")
                .replace("descriptor sets", "sets")
                .replace("baked state", "baked")
                .replace("dynamic state", "dyn state");
    }

    private void readReport() {
        File f = new File(root, "vkr_report.txt");

        if (!f.isFile())
            return;
        try (java.io.BufferedReader r =
                     new java.io.BufferedReader(new java.io.FileReader(f))) {
            String line;
            while ((line = r.readLine()) != null) {
                int eq = line.indexOf('=');
                if (eq <= 0) continue;
                String k = line.substring(0, eq).trim();
                String v = line.substring(eq + 1).trim();
                if (k.equals("path")) reportPath = shortPath(v);
                else if (k.equals("vulkan")) reportVer = v;
                else if (k.equals("device")) reportDev = v;
                else if (k.equals("why")) reportWhy = v;
            }
        } catch (Exception ignored) { }
    }

    private void write() {
        try {
            Settings.write(this, root);
            options.error = null;
        } catch (Exception e) {
            options.error = "Cannot write recomp.cfg: " + e.getMessage();
        }
        options.invalidate();
    }

    /* ------------------------------------------------------------------ */

    /** A row's clickable area, plus the track geometry when it is a slider. */
    private static final class Hit {
        final RectF r = new RectF();
        Runnable tap;
        float trackL, trackR;
        int stops;
        Settings.Opt opt;
    }

    private class Options extends View {

        private final ArrayList<Hit> hits = new ArrayList<>();
        private final float d, s;
        private float w, h;          // content box, inside the cutout and bars
        private float fw, fh;        // full surface
        private float insetL, insetT, insetR, insetB;
        private int group;
        String error;

        Options() {
            super(SettingsActivity.this);
            d = getResources().getDisplayMetrics().density;
            s = getResources().getDisplayMetrics().scaledDensity;
            setBackgroundColor(BG);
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

        @Override
        protected void onDraw(Canvas c) {
            super.onDraw(c);
            hits.clear();

            Ui.rect(c, 0, 0, fw, fh, BG);
            Ui.vgrad(c, 0, 0, fw, dp(120), 0xFF101B26, BG);

            c.save();
            c.translate(insetL, insetT);
            header(c);
            rail(c);
            content(c);
            lastRun(c);
            footer(c);
            c.restore();
        }

        private void header(Canvas c) {
            Ui.text(c, "OPTIONS", dp(26), dp(44), sp(21), FG, Ui.COND, -0.06f);
        }

        private void rail(Canvas c) {
            float railW = dp(176);
            float railT = dp(78);
            float rh = dp(40);
            ArrayList<String> groups = new ArrayList<>(Settings.groups());
            float panelBottom = railT + dp(8) + groups.size() * (rh + dp(2)) + dp(4);
            Ui.rect(c, dp(26), railT, dp(26) + railW, panelBottom, 0x0DFFFFFF);
            for (int i = 0; i < groups.size(); i++) {
                String name = groups.get(i);
                float y = railT + dp(8) + i * (rh + dp(2));
                boolean sel = i == group;
                if (sel) Ui.rect(c, dp(26), y, dp(26) + railW, y + rh, 0x1AFF7A12);
                if (sel) Ui.rect(c, dp(26), y, dp(26) + dp(3), y + rh, ACCENT);
                Ui.text(c, name.toUpperCase(), dp(42), Ui.centred(y, y + rh, sp(11), Ui.MED),
                        sp(11), sel ? FG : 0xFF8FA3B3, Ui.MED, 0);
                String n = String.valueOf(Settings.in(name).size());
                Ui.text(c, n, dp(26) + railW - dp(14) - Ui.width(n, sp(9), Ui.MONO, 0),
                        Ui.centred(y, y + rh, sp(9), Ui.MONO), sp(9),
                        sel ? 0xFFFFB078 : 0xFF4E6172, Ui.MONO, 0);
                final int g = i;
                Hit hit = new Hit();
                hit.r.set(dp(26), y, dp(26) + railW, y + rh);
                hit.tap = () -> { group = g; invalidate(); };
                hits.add(hit);
            }

            /* Sized to be hit without looking: the label alone was a 10sp word
             * in a corner, which is not a target on a phone in landscape. */
            float bw = dp(112), bh = dp(36), bx = dp(26), by = panelBottom + dp(10);
            Ui.rr(c, bx, by, bx + bw, by + bh, dp(7), 0x0EFFFFFF);
            Ui.rrLine(c, bx, by, bx + bw, by + bh, dp(7), 0x33FFFFFF, dp(0.8f));
            Ui.text(c, "‹  BACK", bx + dp(16), Ui.centred(by, by + bh, sp(12), Ui.MED), sp(12),
                    0xFFE6EFF6, Ui.MED, 0);
            Hit back = new Hit();
            back.r.set(bx, by, bx + bw, by + bh);
            back.tap = this::close;
            hits.add(back);

        }

        private void close() {
            SettingsActivity.this.finish();
        }
        /* What the last run of the game got from its driver: the one thing a
         * report about a device needs, and the reason this is on screen. It
         * sits under the options, not under the rail: on a phone in landscape
         * the rail ends too low for three lines, and the block ran off the
         * bottom of the screen with its values cut. */
        private void lastRun(Canvas c) {
            float l = dp(26) + dp(176) + dp(22);
            float y = h - dp(52);
            float rw = w - dp(26) - dp(190) - l;
            Ui.tracked(c, "LAST RUN", l, y, sp(7), 0xFF4E6172, Ui.MED, dp(1));
            Ui.tracked(c, Ui.fitTracked(reportHead(), rw, sp(7.5f), Ui.MED, dp(0.9f)),
                    l, y + dp(14), sp(7.5f), reportColour(), Ui.MED, dp(0.9f));
            Ui.tracked(c, Ui.fitTracked(reportTail(), rw, sp(7.5f), Ui.MED, dp(0.9f)),
                    l, y + dp(26), sp(7.5f), 0xFF8FA3B3, Ui.MED, dp(0.9f));
        }


        private void content(Canvas c) {
            float l = dp(26) + dp(176) + dp(22);
            float r = w - dp(26);
            float top = dp(78);
            ArrayList<String> groups = new ArrayList<>(Settings.groups());
            ArrayList<Settings.Opt> opts = new ArrayList<>(Settings.in(groups.get(group)));

            float gw = (r - l - dp(16)) / 2f;
            float rowH = dp(ROW_DP);
            for (int i = 0; i < opts.size(); i++) {
                int col = i % 2, row = i / 2;
                float x = l + col * (gw + dp(16));
                float ry = top + dp(6) + row * (rowH + dp(6));
                row(c, opts.get(i), x, ry, gw, rowH);
            }

            float rowsUsed = (opts.size() + 1) / 2;
            float hintY = top + dp(6) + rowsUsed * (rowH + dp(6)) + dp(10);

            /* Replacing the image is setup, not something a player does twice, so
             * it sits with the other advanced knobs instead of on the home
             * screen taking a tile from the two actions that matter there. */
            if (groups.get(group).equals(Settings.ADVANCED)) {
                Ui.rr(c, l, hintY, r, hintY + dp(34), dp(6), 0x14FF7A12);
                Ui.rrLine(c, l, hintY, r, hintY + dp(34), dp(6), 0x55FF7A12, dp(0.8f));
                Ui.text(c, "Import another disc image", l + dp(12),
                        Ui.centred(hintY, hintY + dp(34), sp(10.5f), Ui.MED), sp(10.5f),
                        0xFFFFB078, Ui.MED, 0);
                Hit hit = new Hit();
                hit.r.set(l, hintY, r, hintY + dp(34));
                hit.tap = SettingsActivity.this::pickImage;
                hits.add(hit);
                hintY += dp(46);
            }

            if (hintY < h - dp(76)) {
                Ui.tracked(c, "THE GAME'S OWN OPTIONS ARE SEPARATE · THESE ARE READ WHEN IT STARTS",
                        l, hintY, sp(7), 0xFF4E6172, Ui.MED, dp(0.8f));
            }
            if (error != null) {
                Ui.text(c, Ui.fit(error, r - l, sp(8), Ui.REG, 0), l, h - dp(38), sp(8),
                        0xFFFF8A6A, Ui.REG, 0);
            }
        }

        private String reportHead() {
            if (reportPath == null)
                return "NOT YET RUN";
            if (reportPath.equals("refused"))
                return "REFUSED · NO " + (reportWhy == null ? "DRIVER" : reportWhy.toUpperCase());
            /* The profile sent this run to the software rasteriser: the reason
             * is what a report needs, so it takes the line that would name the
             * path. */
            if (reportPath.equals("software"))
                return "SOFTWARE · " + (reportWhy == null ? "GPU SKIPPED" : reportWhy.toUpperCase());
            /* The path, not the version: three choices do not fit beside "VK 1.x",
             * and the tail carries that. */
            return reportPath.toUpperCase();
        }

        private String reportTail() {
            if (reportPath == null)
                return "PRESS PLAY ONCE";
            String d = reportDev == null ? "?" : reportDev.toUpperCase();
            return reportVer == null ? d : d + " · VK " + reportVer;
        }

        private int reportColour() {
            if (reportPath == null)
                return 0xFF6FA8C8;
            return reportPath.equals("refused") || reportPath.equals("software")
                    ? 0xFFFF8A6A : 0xFF6FA8C8;
        }

        private void row(Canvas c, Settings.Opt o, float l, float y, float gw, float rowH) {
            int idx = Settings.index(SettingsActivity.this, o);
            Ui.rr(c, l, y, l + gw, y + rowH, dp(6), 0x0EFFFFFF);

            if (o.labels.length == 2 && isOnOff(o)) {
                Ui.text(c, o.title, l + dp(12), Ui.centred(y, y + rowH, sp(10.5f), Ui.MED),
                        sp(10.5f), 0xFFE6EFF6, Ui.MED, 0);
                float pw = dp(34), ph = dp(18);
                float px = l + gw - dp(12) - pw, py = y + (rowH - ph) / 2f;
                boolean on = idx == 1;
                Ui.rr(c, px, py, px + pw, py + ph, ph / 2f, on ? ACCENT : 0x0FFFFFFF);
                Ui.disc(c, on ? px + pw - ph / 2f : px + ph / 2f, py + ph / 2f,
                        ph / 2f - dp(1.6f), on ? 0xFFFFFFFF : 0xFF7A8E9B);
                Hit hit = new Hit();
                hit.r.set(l, y, l + gw, y + rowH);
                hit.tap = () -> {
                    Settings.set(SettingsActivity.this, o, on ? 0 : 1);
                    write();
                };
                hits.add(hit);
                return;
            }

            Ui.text(c, o.title, l + dp(12), y + dp(17), sp(10), 0xFFE6EFF6, Ui.MED, 0);
            if (o.labels.length <= 4) segment(c, o, idx, l, y, gw, rowH);
            else slider(c, o, idx, l, y, gw, rowH);
        }

        /** Only a plain off/on pair is a switch; a two-value choice stays visible. */
        private boolean isOnOff(Settings.Opt o) {
            return o.labels[0].equalsIgnoreCase("off") && o.labels[1].equalsIgnoreCase("on");
        }

        private void segment(Canvas c, Settings.Opt o, int idx, float l, float y, float gw,
                             float rowH) {
            float sx = l + dp(12), sw = gw - dp(24), sh = dp(18), sy = y + rowH - dp(24);
            float cw = sw / o.labels.length;
            for (int i = 0; i < o.labels.length; i++) {
                boolean on = i == idx;
                Ui.rr(c, sx + i * cw + dp(1), sy, sx + (i + 1) * cw - dp(1), sy + sh, dp(3),
                        on ? ACCENT : 0x12FFFFFF);
                float size = sp(7.5f);
                String label = o.labels[i].toUpperCase();
                Ui.text(c, label, sx + i * cw + (cw - Ui.width(label, size, Ui.MED, 0)) / 2f,
                        Ui.centred(sy, sy + sh, size, Ui.MED), size,
                        on ? 0xFF130800 : 0xFF8FA3B3, Ui.MED, 0);
                final int value = i;
                Hit hit = new Hit();
                hit.r.set(sx + i * cw, sy, sx + (i + 1) * cw, sy + sh);
                hit.tap = () -> {
                    Settings.set(SettingsActivity.this, o, value);
                    write();
                };
                hits.add(hit);
            }
        }

        private void slider(Canvas c, Settings.Opt o, int idx, float l, float y, float gw,
                            float rowH) {
            String value = o.labels[idx].toUpperCase();
            Ui.text(c, value, l + gw - dp(12) - Ui.width(value, sp(8), Ui.MONO, 0), y + dp(16),
                    sp(8), ICE, Ui.MONO, 0);
            float sx = l + dp(12), ex = l + gw - dp(12), ty = y + rowH - dp(15);
            Ui.rr(c, sx, ty - dp(1), ex, ty + dp(1), dp(1), 0x22FFFFFF);
            float pos = idx / (float) (o.labels.length - 1);
            Ui.rr(c, sx, ty - dp(1), sx + (ex - sx) * pos, ty + dp(1), dp(1), ACCENT);
            for (int i = 0; i < o.labels.length; i++) {
                float x = sx + (ex - sx) * i / (float) (o.labels.length - 1);
                Ui.disc(c, x, ty, dp(1.4f), 0x66FFFFFF);
            }
            Ui.disc(c, sx + (ex - sx) * pos, ty, dp(4.5f), 0xFFFFFFFF);

            Hit hit = new Hit();
            hit.r.set(l, y, l + gw, y + rowH);
            hit.trackL = sx;
            hit.trackR = ex;
            hit.stops = o.labels.length;
            hit.opt = o;
            hits.add(hit);
        }

        private void footer(Canvas c) {
            String reset = "RESET TO DEFAULTS";
            float rw = Ui.trackedWidth(reset, sp(8), Ui.MED, dp(1));
            float rx = w - dp(26) - rw;

            Ui.tracked(c, reset, rx, h - dp(38), sp(8), 0xFFFFB078, Ui.MED, dp(1));
            Hit hit = new Hit();
            hit.r.set(rx - dp(12), h - dp(58), w - dp(20), h - dp(20));
            hit.tap = () -> {
                Settings.reset(SettingsActivity.this);
                write();
            };
            hits.add(hit);
        }

        private void applySlider(Hit hit, float x) {
            if (hit.opt == null || hit.stops < 2) return;
            float f = (x - hit.trackL) / (hit.trackR - hit.trackL);
            int i = Math.round(Math.max(0, Math.min(1, f)) * (hit.stops - 1));
            if (i != Settings.index(SettingsActivity.this, hit.opt)) {
                Settings.set(SettingsActivity.this, hit.opt, i);
                write();
            }
        }

        private Hit find(float x, float y) {
            for (int i = hits.size() - 1; i >= 0; i--) {
                Hit hit = hits.get(i);
                if (hit.opt != null && hit.r.contains(x, y)) return hit;
            }
            for (int i = hits.size() - 1; i >= 0; i--)
                if (hits.get(i).r.contains(x, y)) return hits.get(i);
            return null;
        }

        private Hit active;

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                active = find(e.getX(), e.getY());
                return true;
            }
            if (e.getActionMasked() == MotionEvent.ACTION_MOVE) {
                if (active != null) applySlider(active, e.getX());
                return true;
            }
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                if (active != null) {
                    if (active.opt != null) {
                        applySlider(active, e.getX());
                    } else if (active.tap != null) {
                        active.tap.run();
                    }
                }
                active = null;
                invalidate();
                return true;
            }
            if (e.getActionMasked() == MotionEvent.ACTION_CANCEL) active = null;
            return true;
        }
    }
}
