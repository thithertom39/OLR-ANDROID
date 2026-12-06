# OLR release UI and touch smoothing

- Control editor: use original launcher_ui_frame_t/b DDS-derived strips, mirrored tiling at uniform scale, clipped last tile, original beveled corners and button materials. Only the editor frame uses this draw path.
- Launcher: fourth slider, Touch smoothing 0–100%, default 0, SharedPreferences and Intent extra, original SeekBar skin and wrapping panel.
- Touch overlay: 1–100 ms exponential displacement smoothing, UI display callbacks only while motion is pending, monotonic elapsed time, integer quantization with retained fractional carry. Zero percent bypasses filter. Physical mouse/gamepad paths unchanged. Pending motion discarded on menu/dialog, cancel, focus loss, pause, detach, resize and quick-load. Releasing the camera finger also cancels unsent motion so the camera stops with the gesture.
- Android cursor: sprite draw suppressed; UI cursor state, touch hit testing, button hints and contextual clicks untouched.
- Host regression source: `engine/android/host-tests/TouchLookSmootherTest.java`. Run with Java 17 from repository root:
  ```
  javac -d /tmp/olr-touch-test engine/android/app/src/main/java/org/openxray/TouchLookSmoother.java engine/android/host-tests/TouchLookSmootherTest.java
  java -cp /tmp/olr-touch-test org.openxray.TouchLookSmootherTest
  ```
- Device checks pending: verify new frame at multiple aspect ratios, slider saving after restart, 0/1/25/50/100%, slow and fast swipes, abrupt reversal, firing and ADS, menu/inventory two-finger clicks, pause/resume and save/load. Check camera behavior at 30/60/120 FPS and different touch/display rates. No assertion of in-game validation from the mathematical test alone.
