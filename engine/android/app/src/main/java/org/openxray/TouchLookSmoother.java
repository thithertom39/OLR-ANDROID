package org.openxray;

/** UI-thread-only displacement filter. SDL's Android relative mouse bridge
 * casts floats to ints, so explicitly preserve subpixel motion until emitted.
 */
final class TouchLookSmoother {
    private int strength;
    private double pendingX, pendingY;
    private double carryX, carryY;
    private int outX, outY;

    void setStrength(int percent) {
        strength = Math.max(0, Math.min(100, percent));
        reset();
    }

    boolean enabled() { return strength > 0; }

    void add(double dx, double dy) {
        if (!enabled()) return;
        pendingX += dx;
        pendingY += dy;
    }

    boolean hasPending() { return pendingX != 0.0 || pendingY != 0.0; }

    void advance(double seconds) {
        outX = outY = 0;
        if (!enabled() || seconds <= 0.0 || !hasPending()) return;
        // 1..100 ms time constant, exponential in real elapsed time.
        double fraction = -Math.expm1(-seconds / (strength * 0.001));
        double stepX = pendingX * fraction;
        double stepY = pendingY * fraction;
        pendingX -= stepX;
        pendingY -= stepY;
        // Drain a subpixel tail without a permanent animation callback.
        if (Math.abs(pendingX) < 0.01) { stepX += pendingX; pendingX = 0.0; }
        if (Math.abs(pendingY) < 0.01) { stepY += pendingY; pendingY = 0.0; }
        carryX += stepX;
        carryY += stepY;
        outX = (int) Math.round(carryX);
        outY = (int) Math.round(carryY);
        carryX -= outX;
        carryY -= outY;
    }

    int dx() { return outX; }
    int dy() { return outY; }

    void reset() {
        pendingX = pendingY = carryX = carryY = 0.0;
        outX = outY = 0;
    }
}
