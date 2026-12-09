package com.douglashalse.ssx3;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Shader;
import android.graphics.Typeface;

/**
 * Drawing primitives for the launcher's own screens.
 *
 * The launcher draws itself instead of inflating layouts: it has to hold a
 * console-style composition in about 380 dp of landscape height, where a
 * column of standard widgets either overflows or looks like a form.
 */
public final class Ui {

    public static final Typeface COND = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    public static final Typeface MED = Typeface.create("sans-serif-medium", Typeface.NORMAL);
    public static final Typeface REG = Typeface.create("sans-serif", Typeface.NORMAL);
    public static final Typeface MONO = Typeface.create("monospace", Typeface.BOLD);

    private static final Paint P = new Paint(Paint.ANTI_ALIAS_FLAG);

    private Ui() {
    }

    public static Paint fill(int color) {
        P.reset();
        P.setAntiAlias(true);
        P.setStyle(Paint.Style.FILL);
        P.setColor(color);
        P.setShader(null);
        return P;
    }

    public static Paint stroke(int color, float width) {
        P.reset();
        P.setAntiAlias(true);
        P.setStyle(Paint.Style.STROKE);
        P.setStrokeWidth(width);
        P.setColor(color);
        P.setShader(null);
        return P;
    }

    public static void disc(Canvas c, float x, float y, float radius, int color) {
        c.drawCircle(x, y, radius, fill(color));
    }

    public static void rect(Canvas c, float l, float t, float r, float b, int color) {
        c.drawRect(l, t, r, b, fill(color));
    }

    public static void rr(Canvas c, float l, float t, float r, float b, float rad, int color) {
        c.drawRoundRect(l, t, r, b, rad, rad, fill(color));
    }

    public static void rrLine(Canvas c, float l, float t, float r, float b, float rad,
                              int color, float width) {
        c.drawRoundRect(l, t, r, b, rad, rad, stroke(color, width));
    }

    public static void vgrad(Canvas c, float l, float t, float r, float b, int top, int bottom) {
        Paint q = fill(0xFFFFFFFF);
        q.setShader(new LinearGradient(l, t, l, b, new int[]{top, bottom}, null,
                Shader.TileMode.CLAMP));
        c.drawRect(l, t, r, b, q);
    }

    public static void hgrad(Canvas c, float l, float t, float r, float b, int left, int right) {
        Paint q = fill(0xFFFFFFFF);
        q.setShader(new LinearGradient(l, t, r, t, new int[]{left, right}, null,
                Shader.TileMode.CLAMP));
        c.drawRect(l, t, r, b, q);
    }

    public static float text(Canvas c, String s, float x, float baseline, float size, int color,
                             Typeface tf, float skew) {
        P.reset();
        P.setAntiAlias(true);
        P.setColor(color);
        P.setTextSize(size);
        P.setTypeface(tf);
        P.setTextSkewX(skew);
        P.setShader(null);
        c.drawText(s, x, baseline, P);
        return P.measureText(s);
    }

    /** Fills the glyphs with a vertical gradient (icy lettering). */
    public static void textGradient(Canvas c, String s, float x, float baseline, float size,
                                    Typeface tf, float skew, int top, int bottom) {
        P.reset();
        P.setAntiAlias(true);
        P.setTextSize(size);
        P.setTypeface(tf);
        P.setTextSkewX(skew);
        P.setShader(new LinearGradient(x, baseline - size, x, baseline + size * 0.2f,
                new int[]{top, bottom}, null, Shader.TileMode.CLAMP));
        c.drawText(s, x, baseline, P);
        P.setShader(null);
    }

    /** Text with extra advance between characters; returns the drawn width. */
    public static float tracked(Canvas c, String s, float x, float baseline, float size, int color,
                                Typeface tf, float track) {
        P.reset();
        P.setAntiAlias(true);
        P.setColor(color);
        P.setTextSize(size);
        P.setTypeface(tf);
        P.setShader(null);
        float at = x;
        for (int i = 0; i < s.length(); i++) {
            String ch = s.substring(i, i + 1);
            c.drawText(ch, at, baseline, P);
            at += P.measureText(ch) + track;
        }
        return at - x;
    }

    public static float width(String s, float size, Typeface tf, float skew) {
        P.reset();
        P.setAntiAlias(true);
        P.setTextSize(size);
        P.setTypeface(tf);
        P.setTextSkewX(skew);
        return P.measureText(s);
    }

    public static float trackedWidth(String s, float size, Typeface tf, float track) {
        P.reset();
        P.setAntiAlias(true);
        P.setTextSize(size);
        P.setTypeface(tf);
        float w = 0;
        for (int i = 0; i < s.length(); i++) w += P.measureText(s.substring(i, i + 1)) + track;
        return w;
    }

    /** Baseline that centres a line vertically in [t,b]. */
    public static float centred(float t, float b, float size, Typeface tf) {
        P.reset();
        P.setTextSize(size);
        P.setTypeface(tf);
        Paint.FontMetrics fm = P.getFontMetrics();
        return (t + b) / 2f - (fm.ascent + fm.descent) / 2f;
    }

    /** fit() for tracked text, where the per-character advance counts too. */
    public static String fitTracked(String s, float w, float size, Typeface tf, float track) {
        if (s == null) return "";
        if (trackedWidth(s, size, tf, track) <= w) return s;
        int n = s.length();
        while (n > 1 && trackedWidth(s.substring(0, n) + "…", size, tf, track) > w) n--;
        return s.substring(0, n) + "…";
    }

    /** Ellipsises s to width w, measuring in the given style. */
    public static String fit(String s, float w, float size, Typeface tf, float skew) {
        if (s == null) return "";
        if (width(s, size, tf, skew) <= w) return s;
        int n = s.length();
        while (n > 1 && width(s.substring(0, n) + "…", size, tf, skew) > w) n--;
        return s.substring(0, n) + "…";
    }
}
