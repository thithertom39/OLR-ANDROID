#pragma once

// Debug-only frame-stall tracing hooks (Android release builds).
// The implementation lives in device.cpp inside `namespace ft`.

#if defined(XR_PLATFORM_ANDROID) && !defined(_EDITOR)

namespace ft
{
// Slots for mainloop_mark(); must stay in sync with PH_MAIN_LOOP_* in device.cpp.
enum MainLoopSlot
{
    ML_PRE = 0,
    ML_EVENTS,
    ML_ACTIVATE,
    ML_POST,
};

void mainloop_mark(int slot, const char* tag);
void reset_mark(const char* tag);
void set_background(bool background);
void set_level_loading(bool loading);
void shutdown(); // SDL/frame thread, before engine resources are destroyed.
} // namespace ft

#define FT_ML(slot, tag) ::ft::mainloop_mark((slot), (tag))
#define FT_RESET(tag) ::ft::reset_mark(tag)
#define FT_BACKGROUND(background) ::ft::set_background(background)
#define FT_LEVEL_LOADING(loading) ::ft::set_level_loading(loading)
#define FT_SHUTDOWN() ::ft::shutdown()

#else

#define FT_ML(slot, tag) ((void)0)
#define FT_RESET(tag) ((void)0)
#define FT_BACKGROUND(background) ((void)0)
#define FT_LEVEL_LOADING(loading) ((void)0)
#define FT_SHUTDOWN() ((void)0)

#endif

namespace ft
{
enum class TextureLoadPhase
{
    Read,
    Decode,
    Allocate,
    Upload,
};

#if defined(XR_PLATFORM_ANDROID) && !defined(_EDITOR)

ENGINE_API bool texture_load_begin(const char* path, bool detailed);
ENGINE_API void texture_load_mark(TextureLoadPhase phase, int face, int mip);
ENGINE_API void texture_load_end();

class TextureLoadScope
{
public:
    TextureLoadScope(bool detailed, const char* path) : enabled(texture_load_begin(path, detailed)) {}
    ~TextureLoadScope() { finish(); }

    TextureLoadScope(const TextureLoadScope&) = delete;
    TextureLoadScope& operator=(const TextureLoadScope&) = delete;

    void fallback(const char* path) const
    {
        if (enabled)
            texture_load_begin(path, true);
    }

    void mark(TextureLoadPhase phase, int face = -1, int mip = -1) const
    {
        if (enabled)
            texture_load_mark(phase, face, mip);
    }

    void finish()
    {
        if (enabled)
        {
            texture_load_end();
            enabled = false;
        }
    }

private:
    bool enabled;
};

#else

class TextureLoadScope
{
public:
    TextureLoadScope(bool, const char*) {}
    void fallback(const char*) const {}
    void mark(TextureLoadPhase, int = -1, int = -1) const {}
    void finish() {}
};

#endif
} // namespace ft
