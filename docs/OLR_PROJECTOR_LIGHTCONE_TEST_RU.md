# OLR 2.5 — black projector cone, release candidate

Status: candidate fix, NOT verified on Adreno / in game.

Evidence from user-provided December 4 files:
- openxray_u0_a373.log: line 1281 reports a version conflict for models\\lightcone. Many other materials also report conflicts; this warning alone is not proof of the defect.
- Lines 2495–2496 and 2813 list lights\\lights_cone, lights\\lights_cone_m1 and lights\\lights_cone2 among resident textures. Missing DDS is not established.
- lights.zip: lights_cone.dds decodes to 32x32 with RGB all zero, alpha 0–248. lights_cone_m1 and lights_cone2 contain nonzero color. Do not globally rewrite DDS or RGB/alpha decoding.
- lvl1_escape/level.spawn includes equipments\\projector, but no exact mesh material-to-texture binding is established from the level archive alone.
- The OLR GL overlay has models_lightplanes.s but no models_lightcone.s at the baseline. ResourceManager::Create prefers a Lua material and otherwise falls back to the C++ blender. Generic deferred model paths are not equivalent to additive light planes.

Candidate: OLR-only models_lightcone.s reuses model_def_lplanes and existing base_lplanes for colored textures. For precisely lights/lights_cone, a dedicated fragment shader uses the original alpha mask and fade with neutral white emission. Depth test on, depth writes off, src-alpha/one additive blending, sorted forward pass. Other materials, textures, render targets, light/shadow passes and engine code unchanged. The white tint is a hypothesis; verify against original PC OLR or original shader library before claiming visual parity.

Host test: six mocked Lua material calls passed using Lua 5.4 (both path separators, colored cone2, cone_m1, hanging lamp and unrelated texture), asserting shader selection and render states. This is NOT a test of LuaJIT bindings, GLSL compilation or game rendering.

APK integration: engine/android/app/build.gradle includes ../../res as assets; OpenXRayActivity extracts the OLR gamedata overlay. Verify the new files are installed at gamedata/shaders/gl and that the shader cache is invalidated as required. Test the same Cordon checkpoint at night, Native GLES R2: original vs candidate, several camera angles, projector on/off, adjacent light sources, alpha surfaces, no GL errors. If the cone is still invisible or incorrectly colored, capture projector.ogf material names, original shaders.xr entry and exact draw shader/texture/bindings before changing further. Do not accept the candidate as confirmed release fix without device verification.
