#pragma once

#ifdef XR_PLATFORM_ANDROID
// The foremost dialog owns this mode. Other input receivers keep SDL's usual routing.
ENGINE_API void SetAndroidDialogCursor(const void* holder, const void* dialog);
ENGINE_API void SyncAndroidCursorPosition(float x, float y);
ENGINE_API bool AndroidDialogCursorActive();
#endif
