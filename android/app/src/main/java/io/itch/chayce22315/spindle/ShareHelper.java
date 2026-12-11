package io.itch.chayce22315.spindle;

import android.app.Activity;
import android.content.Intent;

/**
 * The system share sheet for an online room's code (called from native code, engine/Share.cpp).
 */
public final class ShareHelper {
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
}
