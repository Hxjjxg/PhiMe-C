package phime;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Rect;
import android.os.Build;
import android.provider.Settings;
import android.view.View;
import android.widget.Toast;
import java.util.ArrayList;

/**
 * 引导式访问 (Android): the system's screen pinning (no swipe home / recents / status bar), immersive bars and the side
 * back gesture excluded where the system allows it (200 dp per edge). The screen turning off ends it. Driven by
 * src/guided.cpp, whose state follows ActivityManager.getLockTaskModeState.
 */
public final class Guided {
    static final int BARS = 0x1706;  // stable + hide navigation + fullscreen + immersive sticky
    static BroadcastReceiver receiver;
    static Edges edges;
    static boolean applied;
    static volatile boolean owned;  // true only when PhiMe itself requested pinning
    static volatile int offReason;  // 1 = the screen went off

    public static void start(Activity a) {
        owned = true;
        a.runOnUiThread(new Job(a, true, true));
    }

    /** Already pinned (the prompt was accepted late): the bars, gestures and screen-off watch only. */
    public static void extras(Activity a) {
        owned = true;
        a.runOnUiThread(new Job(a, true, false));
    }

    /** Safe on any thread: the pin ends at once, the rest follows on the UI thread. */
    public static void stop(Activity a, boolean tell) {
        boolean mine = owned;
        owned = false;
        boolean was = mine && state(a) != 0;
        if (mine) {
            try {
                a.stopLockTask();
            } catch (Throwable ignored) {
            }
        }
        a.runOnUiThread(new Job(a, false, false));
        if (was && tell) a.runOnUiThread(new Tell(a));
    }

    /** Before opening another app: pinning would block it. */
    public static void leave(Activity a) {
        if (owned && state(a) != 0) stop(a, true);
    }

    public static int state(Activity a) {
        try {
            return ((ActivityManager) a.getSystemService("activity")).getLockTaskModeState();
        } catch (Throwable e) {
            return 0;
        }
    }

    public static int takeOffReason(Activity a) {
        int r = offReason;
        offReason = 0;
        return r;
    }

    /** The system's 应用固定 switch: 1 on, 0 off, -1 cannot be read on this system. */
    public static int pinSetting(Activity a) {
        try {
            return Settings.System.getInt(a.getContentResolver(), "lock_to_app_enabled", -1);
        } catch (Throwable e) {
            return -1;
        }
    }

    public static int openSettings(Activity a) {
        String[] pages = {"android.settings.SECURITY_SETTINGS", "android.settings.SETTINGS"};
        for (String p : pages) {
            try {
                a.startActivity(new Intent(p).addFlags(0x10000000));
                return 1;
            } catch (Throwable ignored) {
            }
        }
        return 0;
    }

    static void apply(Activity a, boolean lock) {
        if (lock) {
            try {
                a.startLockTask();
            } catch (Throwable ignored) {
            }
        }
        if (applied) return;
        applied = true;
        try {
            receiver = new ScreenOff(a);
            a.registerReceiver(receiver, new IntentFilter("android.intent.action.SCREEN_OFF"));
        } catch (Throwable e) {
            receiver = null;
        }
        try {
            View d = a.getWindow().getDecorView();
            d.setSystemUiVisibility(BARS);
            if (Build.VERSION.SDK_INT >= 29) {
                edges = new Edges(a.getResources().getDisplayMetrics().density);
                d.addOnLayoutChangeListener(edges);
                edges.set(d);
            }
        } catch (Throwable ignored) {
        }
    }

    static void clear(Activity a) {
        if (!applied) return;
        applied = false;
        try {
            if (receiver != null) a.unregisterReceiver(receiver);
        } catch (Throwable ignored) {
        }
        receiver = null;
        try {
            View d = a.getWindow().getDecorView();
            d.setSystemUiVisibility(BARS);  // the game is always fullscreen (what we read at the start can be 0: bars stayed)
            if (edges != null) {
                d.removeOnLayoutChangeListener(edges);
                d.setSystemGestureExclusionRects(new ArrayList<Rect>());
            }
        } catch (Throwable ignored) {
        }
        edges = null;
    }

    static final class Job implements Runnable {
        final Activity a;
        final boolean on, lock;

        Job(Activity a, boolean on, boolean lock) {
            this.a = a;
            this.on = on;
            this.lock = lock;
        }

        public void run() {
            if (on) apply(a, lock);
            else clear(a);
        }
    }

    static final class Tell implements Runnable {
        final Activity a;

        Tell(Activity a) {
            this.a = a;
        }

        public void run() {
            try {
                Toast.makeText(a, "已退出引导式访问", 0).show();
            } catch (Throwable ignored) {
            }
        }
    }

    static final class ScreenOff extends BroadcastReceiver {
        final Activity a;

        ScreenOff(Activity a) {
            this.a = a;
        }

        @Override
        public void onReceive(Context c, Intent i) {
            if (!owned) return;
            offReason = 1;
            stop(a, false);
        }
    }

    // the system honours 200 dp per edge: the middle of the left and right edges, where fingers land in play
    static final class Edges implements View.OnLayoutChangeListener {
        final float dp;

        Edges(float dp) {
            this.dp = dp;
        }

        void set(View v) {
            int w = v.getWidth(), h = v.getHeight(), side = (int) (48 * dp), half = (int) (100 * dp);
            if (w <= 0 || h <= 0) return;
            ArrayList<Rect> r = new ArrayList<Rect>();
            r.add(new Rect(0, h / 2 - half, side, h / 2 + half));
            r.add(new Rect(w - side, h / 2 - half, w, h / 2 + half));
            v.setSystemGestureExclusionRects(r);
        }

        public void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
            set(v);
        }
    }
}
