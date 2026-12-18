package io.itch.chayce22315.spindle;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The system share sheet for an online room's code and for the story card (called from native code,
 * engine/Share.cpp).
 */
public final class ShareHelper {
    private static final String TAG = "spindle";

    private ShareHelper() {}

    public static void shareText(final Activity activity, final String text) {
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Intent send = new Intent(Intent.ACTION_SEND);
                send.setType("text/plain");
                send.putExtra(Intent.EXTRA_TEXT, text);
                activity.startActivity(Intent.createChooser(send, "share the room code"));
            }
        });
    }

    /**
     * Copies the PNG at pngPath into the folder ImageProvider serves and opens the share sheet with it.
     * False when the copy failed (the sheet itself opens on the UI thread later).
     */
    public static boolean shareImage(final Activity activity, final String pngPath) {
        final File source = new File(pngPath);
        final File folder = new File(activity.getCacheDir(), ImageProvider.FOLDER);
        if (!folder.isDirectory() && !folder.mkdirs()) {
            Log.w(TAG, "share: cannot make " + folder);
            return false;
        }
        final File copy = new File(folder, source.getName());
        try (InputStream in = new FileInputStream(source); OutputStream out = new FileOutputStream(copy)) {
            byte[] buffer = new byte[64 * 1024];
            int n;
            while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
        } catch (IOException e) {
            Log.w(TAG, "share: cannot copy the picture: " + e);
            return false;
        }
        final Uri uri = new Uri.Builder()
                .scheme("content")
                .authority(ImageProvider.authority(activity.getPackageName()))
                .appendPath(copy.getName())
                .build();
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Intent send = new Intent(Intent.ACTION_SEND);
                send.setType("image/png");
                send.putExtra(Intent.EXTRA_STREAM, uri);
                send.setClipData(ClipData.newRawUri("", uri));
                send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                Intent chooser = Intent.createChooser(send, "share your spindle story");
                chooser.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                activity.startActivity(chooser);
            }
        });
        return true;
    }
}
