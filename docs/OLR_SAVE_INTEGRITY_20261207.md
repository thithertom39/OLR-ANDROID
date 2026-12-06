# OLR save integrity — review candidate (2026-12-07)

Base: f51f77d255c91fc9a69de214729f4bf7f11edbaf (PR #12, R2 + touch controls).
Local final-polish HEAD 71351d2 is not available on GitHub. Cherry-pick the two commits onto the local final-polish branch.

## Changes
- Checked LZO compression (documented worst-case allocation) and safe decompression with exact decoded size.
- Common v7 decoder for menu preview, load preflight and actual ALife load; bounded 256 MiB allocation, exact version, chunk framing and required sizes, spawn header, object packet boundaries, IDs and terminated names. Rejects legacy v3 and unknown versions. No new on-disk format.
- Actual load uses validated bytes before unload/reload. Server refuses invalid load requests rather than broadcasting restart.
- Unique same-directory temporary file; check write, flush, sync, close and size; atomic replace, then VFS register; best-effort directory sync on POSIX.
- Restore slot/last-save name on failed writes; no success notification or new screenshot before commit; cancel level transition if its autosave fails.
- Existing Lua before_save hook may have independent side effects. DDS preview and Lua companion files are not part of the native file transaction.
- LZO v7 format has no checksum. Structural validation does not prove semantic validity of all entity/registry fields or spawn GUID. Corruption which still passes decompression and framing may reach legacy assertion-based semantic readers. Do not claim arbitrary damaged-save recovery.
- Directory fsync may be unavailable on emulated storage; process termination safety does not imply guaranteed power-loss durability on every filesystem. Orphan temporary files may remain after kill; their suffix is not a save extension.

## Required regression gate before release
Not yet compiled or device-tested. Use disposable QA copies only.
1. Read known-good v7 saves, quicksave/manual/autosave, verify metadata and actual load; verify old v3 refusal.
2. Corrupt copies: short header, wrong magic/version, zero/oversized length, truncated compressed body, trailing bytes, wrong decoded size, malformed chunk length, missing required chunks, oversized object packet or missing name terminator. Reject in preview and load; test direct start/autoload as well as menu/console.
3. Fault-inject write, flush, sync, close and rename failures; kill process before/after rename. Existing slot SHA must remain unchanged before commit; after commit old or new complete file; no false success, preview replacement or unintended level transition.
4. Check Cyrillic/space paths, actual OLR emulated storage, new/overwritten slots, VFS listing, save/load after transition, quick-load, sleep. Test Windows if supported.
5. Review save HUD/screenshot thread, startup failure flow, Lua companion callbacks, menu preview overhead. Test spawn GUID and semantic packet corruption separately.
