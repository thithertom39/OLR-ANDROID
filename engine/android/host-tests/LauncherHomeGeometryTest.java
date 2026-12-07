package org.openxray;

public final class LauncherHomeGeometryTest {
    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void viewport(int w, int h, int pw, int ph, float density) {
        int start = LauncherHomeGeometry.margin(w, Math.round(26 * density), .026f);
        int end = LauncherHomeGeometry.margin(w, Math.round(16 * density), .025f);
        int bottom = LauncherHomeGeometry.margin(h, Math.round(30 * density), .04f);
        float s = LauncherHomeGeometry.scale(w, h, pw, ph, density, start, end, bottom);
        check(s > 0 && s <= 1, "invalid scale");
        check(start + pw * s + end <= w + .01f, "horizontal clipping");
        check(bottom + ph * s + 8 * density <= h + .01f, "vertical clipping");
        check(pw * s <= w * .36f + .01f, "oversized width");
        check(ph * s <= h * .50f + .01f, "oversized height");
        System.out.printf("%dx%d panel %.1fx%.1f scale %.3f%n", w, h, pw*s, ph*s, s);
    }

    public static void main(String[] args) {
        viewport(2560, 1600, 800, 420, 2);
        viewport(1920, 1080, 660, 420, 2);
        viewport(2400, 1080, 990, 630, 3);
        viewport(1536, 680, 660, 420, 2);
        viewport(1024, 768, 400, 220, 1);
        viewport(640, 360, 330, 280, 1); // increased font scale / wrapped credits
        viewport(320, 240, 330, 420, 1); // extreme small window
        check(LauncherHomeGeometry.scale(1280, 800, 400, 210, 1, 26, 16, 30) == 1f,
                "reference tablet should retain original panel size");
        System.out.println("LauncherHomeGeometryTest passed");
    }
}
