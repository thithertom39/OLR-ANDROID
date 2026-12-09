# OLR Android gamepad — integration test checklist

Base: 7e75a1556a5c380d9e864d46e4616be806f4cbbb (release polish). Development branch only; no APK or device test is implied by this source change.

## Test on actual Android hardware

- Connect/disconnect Bluetooth and USB Xbox/PlayStation controllers before and after startup. Verify hot-plug, no stuck movement/fire/aim, and pause/resume.
- Left stick: circular movement, gradual speed, diagonals, center drift, L3 sprint. Right stick: look, ADS multiplier, axis inversion and acceleration at 30/60+ FPS.
- LT/RT: aim/fire, dead-zone at rest, release. A/B/X/Y: jump/crouch/reload/use; R3 knife; D-pad quick medicine/bandage/torch/fire mode. RB: bolt equip and normal fixed-power throw (no fire on another item), repeat and interrupt with pause/touch/weapon change.
- LB: hold, all eight sectors, neutral cancel, release confirms, no camera motion while held, left stick stays active; no camera jump when stick is still deflected. Disconnect/pause/cutscene cancels.
- View: tap inventory, hold 500 ms PDA. Menu: pause/resume. Right stick cursor, RT left-click, LT context click, A/B accept/back where the native dialog supports it, D-pad focus, LB/RB tabs. Test main menu, inventory grid, loot/trade, PDA, dialogs, save/load.
- Touch auto-hide and first tap restoration; no sprite for touch, controller-only cursor in dialogs; with auto-hide off, touch buttons and wheel remain available.
- Launcher: persistence of each slider/toggle, restart game, no overlap on phone/tablet. Check gyro disabled by default and rumble opt-out. Actual rumble availability depends on the Android/SDL device driver.
- Build both render paths; compare baseline performance and verify no per-frame allocation or logging introduced by gamepad input.
- Known unverified area: native bindings and inventory scripts differ between OLR builds. The initial mapping is fixed, not a full user remapping editor. No build or physical controller test has been run through the GitHub connector.
