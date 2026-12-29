package org.openxray;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.util.SparseArray;

/** A single visual renderer for the playable overlay and the layout editor.
 * Geometry and touch hitboxes remain owned by their respective views. */
public final class TouchControlGraphics {
    private final Resources resources;
    private final SparseArray<Bitmap> bitmaps = new SparseArray<>();
    private final Paint bitmapPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint fallbackFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fallbackStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fallbackText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint highlightPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF scratch = new RectF();

    public TouchControlGraphics(Context context) {
        resources = context.getResources();
        fallbackStroke.setStyle(Paint.Style.STROKE);
        fallbackText.setTextAlign(Paint.Align.CENTER);
        fallbackText.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        highlightPaint.setStyle(Paint.Style.STROKE);
    }

    private static int clampAlpha(float opacity) {
        return Math.max(0, Math.min(255, Math.round(opacity * 255.0f)));
    }

    private Bitmap bitmap(int id) {
        if (id == 0) return null;
        Bitmap cached = bitmaps.get(id);
        if (cached != null) return cached;
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inScaled = false;
        Bitmap image = BitmapFactory.decodeResource(resources, id, options);
        if (image != null) bitmaps.put(id, image);
        return image;
    }

    private void drawImage(Canvas canvas, int id, RectF bounds, float opacity) {
        Bitmap image = bitmap(id);
        if (image == null) return;
        bitmapPaint.setAlpha(clampAlpha(opacity));
        canvas.drawBitmap(image, null, bounds, bitmapPaint);
    }

    private static int drawable(String id) {
        if (id == null) return 0;
        switch (id) {
            case "lmb_main":
            case "lmb_left": return R.drawable.touch_fire;
            case "rmb_main": return R.drawable.touch_aim;
            case "r": return R.drawable.touch_reload;
            case "f": return R.drawable.touch_f;
            case "ammo": return R.drawable.touch_ammo;
            case "gl": return R.drawable.touch_gl;
            case "jump": return R.drawable.touch_jump;
            case "crouch": return R.drawable.touch_crouch;
            case "shift": return R.drawable.touch_shift;
            case "sprint": return R.drawable.touch_sprint;
            case "q": return R.drawable.touch_q;
            case "e": return R.drawable.touch_e;
            case "medkit": return R.drawable.touch_medkit;
            case "bandage": return R.drawable.touch_bandage;
            case "wpn_1": return R.drawable.touch_slot1;
            case "wpn_2": return R.drawable.touch_slot2;
            case "wpn_3": return R.drawable.touch_slot3;
            case "wpn_4": return R.drawable.touch_slot4;
            case "wpn_5": return R.drawable.touch_slot5;
            case "wpn_6": return R.drawable.touch_slot6;
            case "esc": return R.drawable.touch_esc;
            case "inv": return R.drawable.touch_inventory;
            case "pda": return R.drawable.touch_pda;
            case "torch": return R.drawable.touch_torch;
            case "detector": return R.drawable.touch_detector;
            case "qsave": return R.drawable.touch_qsave;
            case "qload": return R.drawable.touch_qload;
            default: return 0;
        }
    }

    public void drawButton(Canvas canvas, String id, String label, RectF hitbox,
                           boolean pressed, float opacity) {
        float radius = Math.min(hitbox.width(), hitbox.height()) * 0.5f;
        // All icons use the same centered, uncropped 100x100 design grid.
        scratch.set(hitbox.centerX() - radius, hitbox.centerY() - radius,
                    hitbox.centerX() + radius, hitbox.centerY() + radius);
        int imageId = drawable(id);
        if (imageId != 0 && bitmap(imageId) != null) {
            drawImage(canvas, imageId, scratch, opacity);
        } else {
            // Consistent round fallback, not the old rounded-square button.
            int alpha = clampAlpha(opacity);
            fallbackFill.setColor(Color.argb(Math.round(alpha * 0.83f), 34, 36, 39));
            canvas.drawCircle(hitbox.centerX(), hitbox.centerY(), radius * 0.925f, fallbackFill);
            fallbackStroke.setColor(Color.argb(Math.round(alpha * 0.75f), 197, 197, 197));
            fallbackStroke.setStrokeWidth(Math.max(1.0f, radius * 0.035f));
            canvas.drawCircle(hitbox.centerX(), hitbox.centerY(), radius * 0.925f, fallbackStroke);
            fallbackText.setColor(Color.argb(alpha, 222, 222, 222));
            String visibleLabel = label != null ? label : id;
            float size = radius * (visibleLabel.length() > 5 ? 0.38f
                    : visibleLabel.length() > 3 ? 0.48f : 0.77f);
            fallbackText.setTextSize(size);
            float y = hitbox.centerY() - (fallbackText.ascent() + fallbackText.descent()) / 2.0f;
            canvas.drawText(visibleLabel, hitbox.centerX(), y, fallbackText);
        }
        if (pressed) drawHighlight(canvas, hitbox.centerX(), hitbox.centerY(), radius, opacity);
    }

    public void drawJoystick(Canvas canvas, float cx, float cy, float radius,
                             float thumbX, float thumbY, float opacity) {
        scratch.set(cx-radius, cy-radius, cx+radius, cy+radius);
        drawImage(canvas, R.drawable.touch_joy_base, scratch, opacity);
        float thumbRadius = radius * 0.45f;
        scratch.set(thumbX-thumbRadius, thumbY-thumbRadius,
                    thumbX+thumbRadius, thumbY+thumbRadius);
        drawImage(canvas, R.drawable.touch_joy_thumb, scratch, opacity);
    }

    public void drawHighlight(Canvas canvas, float cx, float cy, float radius, float opacity) {
        highlightPaint.setColor(Color.argb(clampAlpha(Math.max(0.65f, opacity)), 232, 232, 232));
        highlightPaint.setStrokeWidth(Math.max(2.0f, radius * 0.06f));
        canvas.drawCircle(cx, cy, radius * 0.945f, highlightPaint);
    }
}
