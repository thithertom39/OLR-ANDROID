package org.openxray;

/** Standalone Java host regression; no Android runtime required. */
public final class TouchLookSmootherTest {
    private static void check(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }

    private static int at100ms(int hz) {
        TouchLookSmoother s = new TouchLookSmoother();
        s.setStrength(100);
        s.add(1000, 0);
        int total = 0;
        for (int i = 0; i < hz / 10; i++) {
            s.advance(1.0 / hz);
            total += s.dx();
        }
        return total;
    }

    public static void main(String[] args) {
        check(at100ms(30) == at100ms(60) && at100ms(60) == at100ms(120), "time invariance");
        check(at100ms(60) == 632, "100ms response");
        for (int strength : new int[]{1, 25, 50, 100}) {
            TouchLookSmoother s = new TouchLookSmoother();
            s.setStrength(strength);
            int x = 0, y = 0;
            for (int i = 0; i < 100; i++) {
                s.add(0.35, -0.73);
                s.advance(1.0 / 60);
                x += s.dx(); y += s.dy();
            }
            for (int i = 0; i < 180 && s.hasPending(); i++) {
                s.advance(1.0 / 120);
                x += s.dx(); y += s.dy();
            }
            check(!s.hasPending() && x == 35 && y == -73, "displacement/idle " + strength);
            s.add(1000, 1000);
            s.reset();
            s.advance(1);
            check(!s.hasPending() && s.dx() == 0 && s.dy() == 0, "reset");
        }
        TouchLookSmoother s = new TouchLookSmoother();
        s.setStrength(0);
        s.add(100, 100);
        s.advance(1);
        check(!s.enabled() && !s.hasPending() && s.dx() == 0, "disabled");
        System.out.println("TouchLookSmoother tests passed");
    }
}
