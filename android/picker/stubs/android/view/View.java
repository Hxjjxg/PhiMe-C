package android.view;
public class View {
    public interface OnLayoutChangeListener {
        void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob);
    }
    public int getWidth() { return 0; }
    public int getHeight() { return 0; }
    public int getSystemUiVisibility() { return 0; }
    public void setSystemUiVisibility(int v) {}
    public void addOnLayoutChangeListener(OnLayoutChangeListener l) {}
    public void removeOnLayoutChangeListener(OnLayoutChangeListener l) {}
    public void setSystemGestureExclusionRects(java.util.List<android.graphics.Rect> r) {}
}
