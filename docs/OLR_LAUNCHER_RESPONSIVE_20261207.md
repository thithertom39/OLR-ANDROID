# OLR launcher home: adaptive viewport

The reported phone screenshot is the Android launcher home page (SETTINGS / MAIN MENU), not the in-engine MAIN_MNU. Do not change X-Ray's UI coordinate system.

- Keep the original DDS textures, typography, buttons, credits and lower-start anchor.
- Measure the complete menu at its natural size, then apply one uniform view transform based on the actual available width and height. Android's ordinary transformed-view event dispatch is retained.
- Target 32% of available width / 38% of height; prefer 48dp button targets where the compact envelope permits (36% width / 50% height). Extremely small windows prioritize fitting the complete panel.
- Recalculate on measurement/layout, including changed screen dimensions. Margins are capped relative to viewport.
- On ultra-wide home screens only, top-anchor the existing aspect-preserving full-bleed background when it overflows vertically. This is still a crop, not a stretch; the lower part can be cropped. Settings backdrop and settings layout are unchanged.
- No changes to native renderer, in-game UI, touch overlay, camera smoothing or save logic.

Host geometry test:
```
javac -d /tmp/olr-home-test engine/android/app/src/main/java/org/openxray/LauncherHomeGeometry.java engine/android/host-tests/LauncherHomeGeometryTest.java
java -cp /tmp/olr-home-test org.openxray.LauncherHomeGeometryTest
```

Before release: Android compile and screenshots on Tab S9 plus a wide phone, 4:3, 16:10, 16:9, 19.5:9, 20:9; settings/back/main menu taps, focus, font scale, configuration changes, cutout/navigation-bar insets. Check the transformed ScrollView's complete content, actual button hit targets and whether the new crop preserves the intended composition. This patch does not change fullscreen flags or draw behind system insets.
