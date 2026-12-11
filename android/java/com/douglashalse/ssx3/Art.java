package com.douglashalse.ssx3;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;

import java.util.Random;

/**
 * The launcher's backdrop: a landscape photograph, or an icefield drawn in code
 * when there is no photograph to draw.
 *
 * The title screen's own art is the game's, and none of it ships here, so the
 * backdrop is a photograph of the Alps or the Rockies under a scrim shaped the
 * way the game's front end is lit — cold blue, the peaks dark, the tile bar in
 * shadow. The drawn icefield is the fallback: it costs no asset and no decode,
 * so the screen still looks finished if the photo cannot be read.
 */
public final class Art {

    private Art() {
    }

    public static void plate(Canvas c, float w, float h, float d, Bitmap photo) {
        if (photo == null) {
            icefield(c, w, h, d);
        } else {
            /* ImageView's centerCrop, done as one source rect: the bitmap is
             * never scaled into a second allocation. */
            float sx = photo.getWidth(), sy = photo.getHeight();
            float keep = Math.max(w / sx, h / sy);
            float cw = w / keep, ch = h / keep;
            float x0 = (sx - cw) / 2f, y0 = (sy - ch) / 2f;
            c.drawBitmap(photo,
                    new Rect((int) x0, (int) y0, (int) (x0 + cw), (int) (y0 + ch)),
                    new RectF(0, 0, w, h),
                    Ui.fill(0xFFFFFFFF));
            /* A photograph has no idea where the text goes, so the left column
             * gets the shadow the drawn art put there by hand. It has to hold
             * the smallest line on the screen (7.5sp) over a sunlit snowfield,
             * which is why it is wide and not just a vignette. */
            Ui.hgrad(c, 0, 0, w * 0.55f, h, 0xC2040A10, 0x00040A10);
        }

        Ui.vgrad(c, 0, h * 0.55f, w, h, 0x00050A0E, 0xB3050A0E);
        Ui.hgrad(c, 0, 0, w * 0.20f, h, 0x66030A10, 0x00030A10);
        Ui.hgrad(c, w * 0.80f, 0, w, h, 0x00030A10, 0x55030A10);
        Ui.vgrad(c, 0, 0, w, h * 0.20f, 0x99040A10, 0x00040A10);
    }

    /** The backdrop this screen shipped with before there was a photograph. */
    private static void icefield(Canvas c, float w, float h, float d) {
        /* One smooth sky: night blue overhead, daylight caught behind the peaks. */
        Ui.vgrad(c, 0, 0, w, h, 0xFF050E17, 0xFF2C6A86);

        Paint glow = Ui.fill(0xFFFFFFFF);
        glow.setShader(new RadialGradient(w * 0.62f, h * 0.74f, w * 0.50f,
                new int[]{0x4CFFE2B8, 0x1EFFE2B8, 0x00FFE2B8}, null, Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, glow);

        ridge(c, w, h, d, 0.640f, 0.180f, 0xFF3E7A8F, 0xFF245B6E, 3.1f, 0x2A);
        ridge(c, w, h, d, 0.730f, 0.165f, 0xFF2A5E74, 0xFF16394A, 1.7f, 0x22);
        ridge(c, w, h, d, 0.825f, 0.150f, 0xFF173F52, 0xFF0B2836, 4.2f, 0x1A);
        ridge(c, w, h, d, 0.930f, 0.135f, 0xFF0A2230, 0xFF040F18, 6.9f, 0x12);

        Random r = new Random(4711);
        for (int i = 0; i < 190; i++) {
            float x = r.nextFloat() * w;
            float y = r.nextFloat() * h * 0.78f;
            float rad = d * (0.45f + r.nextFloat() * 1.5f);
            int a = 10 + r.nextInt(40);
            Ui.disc(c, x, y, rad, (a << 24) | 0xDCEFF6);
        }
    }

    /** One mountain layer: a ridge line filled down to the bottom edge. */
    private static void ridge(Canvas c, float w, float h, float d, float base, float amp,
                              int crest, int foot, float phase, int rimAlpha) {
        int n = 48;
        Path p = new Path();
        p.moveTo(0, h + 2);
        float[] xs = new float[n + 1];
        float[] ys = new float[n + 1];
        for (int i = 0; i <= n; i++) {
            float t = i / (float) n;
            /* Sharp crests over broad valleys, plus a finer octave for snowfields. */
            double a1 = Math.pow(0.5 + 0.5 * Math.sin(t * 11.0 + phase), 3.0);
            double a2 = Math.pow(0.5 + 0.5 * Math.sin(t * 27.0 + phase * 2.3), 4.0);
            double a3 = 0.5 + 0.5 * Math.sin(t * 53.0 + phase * 3.7);
            double s = 0.62 * a1 + 0.28 * a2 + 0.10 * a3;
            float x = t * w;
            float y = (base - amp * (0.25f + 0.75f * (float) s)) * h;
            xs[i] = x;
            ys[i] = y;
            p.lineTo(x, y);
        }
        p.lineTo(w, h + 2);
        p.close();

        Paint fill = Ui.fill(0xFFFFFFFF);
        fill.setShader(new LinearGradient(0, (base - amp) * h, 0, (base + 0.12f) * h,
                new int[]{crest, foot}, null, Shader.TileMode.CLAMP));
        c.drawPath(p, fill);

        /* Snow catching the light along the crest. */
        Path crestPath = new Path();
        crestPath.moveTo(xs[0], ys[0]);
        for (int i = 1; i <= n; i++) crestPath.lineTo(xs[i], ys[i]);
        c.drawPath(crestPath, Ui.stroke((rimAlpha << 24) | 0xCFEAF5, d * 1.6f));
    }
}
