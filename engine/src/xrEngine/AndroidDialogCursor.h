#pragma once

#ifdef XR_PLATFORM_ANDROID
// The foremost dialog owns this mode. Other input receivers keep SDL's usual routing.
ENGINE_API void SetAndroidDialogCursor(bool active);
ENGINE_API bool AndroidDialogCursorActive();
#endif
