package org.openxray;

/** Geometry in physical pixels; no Android dependencies, so it is host-testable. */
final class LauncherHomeGeometry {
    private LauncherHomeGeometry() {}

    static float scale(int width, int height, int panelWidth, int panelHeight,
            float density, int startMargin, int endMargin, int bottomMargin) {
        if (width <= 0 || height <= 0 || panelWidth <= 0 || panelHeight <= 0) return 1f;
        float horizontalRoom = Math.max(1f, width - startMargin - endMargin);
        float verticalRoom = Math.max(1f, height - bottomMargin - 8f * density);
        float hardFit = Math.min(horizontalRoom / panelWidth, verticalRoom / panelHeight);

        // Preserve the original tablet panel, but bound its footprint on shorter phones.
        float preferred = Math.min(1f, Math.min(hardFit,
                Math.min(width * .32f / panelWidth, height * .38f / panelHeight)));

        // The reference buttons are 57dp high. Prefer 48dp touch targets if
        // they fit without letting the panel dominate the photograph.
        float touchScale = 48f / 57f;
        float compactLimit = Math.min(hardFit, Math.min(width * .36f / panelWidth,
                height * .50f / panelHeight));
        if (preferred < touchScale && compactLimit >= touchScale) {
            preferred = touchScale;
        }
        return preferred;
    }

    static int margin(int viewport, int original, float fraction) {
        return Math.max(0, Math.min(original, Math.round(viewport * fraction)));
    }
}
