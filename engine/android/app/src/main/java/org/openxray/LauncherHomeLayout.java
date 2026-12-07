package org.openxray;

import android.content.Context;
import android.util.AttributeSet;
import android.view.View;
import android.widget.FrameLayout;

/**
 * Home-only viewport for the original DDS menu. Measure the complete panel at
 * its reference dp size, then apply one uniform View transform. Android maps
 * pointer events through the inverse child matrix, unlike a Canvas-only scale.
 * The settings page, launcher density and in-game controls are not modified.
 */
public final class LauncherHomeLayout extends FrameLayout {
    private int startMargin, endMargin, bottomMargin;
    private float panelScale = 1f;

    public LauncherHomeLayout(Context context, AttributeSet attrs) {
        super(context, attrs);
    }

    @Override protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        final int width = MeasureSpec.getSize(widthMeasureSpec);
        final int height = MeasureSpec.getSize(heightMeasureSpec);
        setMeasuredDimension(width, height);
        if (getChildCount() == 0) return;
        final View panel = getChildAt(0);
        if (panel.getVisibility() == GONE) return;

        final float density = getResources().getDisplayMetrics().density;
        final FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) panel.getLayoutParams();
        // Re-read resources after display/configuration changes (the activity
        // handles screenSize itself, so the old inflated width may be stale).
        final int referenceWidth = getResources().getDimensionPixelSize(R.dimen.launcher_menu_width);
        final int referenceStart = getResources().getDimensionPixelSize(R.dimen.launcher_menu_margin_start);
        final int referenceBottom = getResources().getDimensionPixelSize(R.dimen.launcher_menu_margin_bottom);
        startMargin = LauncherHomeGeometry.margin(width, referenceStart, .026f);
        endMargin = LauncherHomeGeometry.margin(width, params.getMarginEnd(), .025f);
        bottomMargin = LauncherHomeGeometry.margin(height, referenceBottom, .04f);

        // The home ScrollView must report its entire natural content height;
        // scaling an already clipped viewport would hide credits or buttons.
        panel.measure(MeasureSpec.makeMeasureSpec(Math.max(1, referenceWidth), MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
        panelScale = LauncherHomeGeometry.scale(width, height, panel.getMeasuredWidth(),
                panel.getMeasuredHeight(), density, startMargin, endMargin, bottomMargin);
    }

    @Override protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        if (getChildCount() == 0) return;
        final View panel = getChildAt(0);
        if (panel.getVisibility() == GONE) return;
        final int width = panel.getMeasuredWidth();
        final int height = panel.getMeasuredHeight();
        final boolean rtl = getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
        final int x = rtl ? getWidth() - startMargin - width : startMargin;
        final int y = getHeight() - bottomMargin - height;
        panel.setPivotX(rtl ? width : 0f);
        panel.setPivotY(height);
        panel.setScaleX(panelScale);
        panel.setScaleY(panelScale);
        panel.layout(x, y, x + width, y + height);
    }
}
