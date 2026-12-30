package android.app;
public class Activity extends android.content.Context {
    public FragmentManager getFragmentManager() { return null; }
    public void runOnUiThread(Runnable r) {}
    public final Application getApplication() { return null; }
    public void startLockTask() {}
    public void stopLockTask() {}
    public boolean hasWindowFocus() { return false; }
    public android.view.Window getWindow() { return null; }
}
