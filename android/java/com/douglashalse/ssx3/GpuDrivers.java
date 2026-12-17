package com.douglashalse.ssx3;

import android.content.Context;
import android.util.Log;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The bundled Vulkan driver package (Mesa Turnip, MIT): one zip in assets,
 * unpacked into the app's internal files because adrenotools will not dlopen
 * from /sdcard. The zip's meta.json names the .so to load ("libraryName").
 */
final class GpuDrivers {
    static final String TURNIP = "turnip";
    private static final String ASSET = "gpu_driver/turnip_v26.0.0_r8.zip";

    private GpuDrivers() { }

    /** Unpacks the bundled package for {@code name} on first use; null on failure. */
    static File ensureBundled(Context ctx, String name) {
        File base = new File(ctx.getFilesDir(), "gpu_drivers");
        File dir = new File(base, name);
        File lib = new File(dir, libraryName(dir));
        if (lib.isFile() && lib.length() > 1024 * 1024)
            return dir;                                   /* already unpacked */
        File tmp = new File(base, name + ".tmp");
        deleteTree(tmp);
        if (!tmp.mkdirs())
            return null;
        try (InputStream in = ctx.getAssets().open(ASSET);
             ZipInputStream z = new ZipInputStream(in)) {
            ZipEntry e;
            byte[] buf = new byte[64 * 1024];
            while ((e = z.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String n = new File(e.getName()).getName();   /* flat: no paths */
                try (OutputStream o = new FileOutputStream(new File(tmp, n))) {
                    int r;
                    while ((r = z.read(buf)) > 0) o.write(buf, 0, r);
                }
            }
        } catch (Exception ex) {
            deleteTree(tmp);
            Log.w("SSX3", "[VKDRV] cannot unpack " + ASSET + ": " + ex);
            return null;
        }
        deleteTree(dir);
        if (!tmp.renameTo(dir))
            return null;
        Log.i("SSX3", "[VKDRV] unpacked " + name + ": " + new File(dir, libraryName(dir)).length()
                + " bytes in " + dir);
        return dir;
    }

    /** The .so name the package's meta.json names; written to recomp.cfg. */
    static String libraryName(File dir) {
        try (InputStream in = new FileInputStream(new File(dir, "meta.json"))) {
            ByteArrayOutputStream b = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int r;
            while ((r = in.read(buf)) > 0) b.write(buf, 0, r);
            return new JSONObject(new String(b.toByteArray(), "UTF-8"))
                    .optString("libraryName", "vulkan.ad07xx.so");
        } catch (Exception e) {
            return "vulkan.ad07xx.so";
        }
    }

    private static void deleteTree(File f) {
        if (f == null || !f.exists()) return;
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) deleteTree(k);
        f.delete();
    }
}
