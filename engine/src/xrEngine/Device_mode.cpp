#include "stdafx.h"

#include "xrCore/xr_token.h"
#include "xr_input.h"

xr_vector<xr_token> vid_monitor_token;
xr_map<u32, xr_vector<xr_token>> vid_mode_token;

namespace
{
void FitWindowedResolutionToDisplay(u32& width, u32& height, const u32 monitor, SDL_Window* window)
{
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(static_cast<int>(monitor), &usable) != 0 || usable.w <= 0 || usable.h <= 0)
        return;

    int top = 0;
    int left = 0;
    int bottom = 0;
    int right = 0;
    SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);

    const u32 maxWidth = static_cast<u32>(std::max(256, usable.w - left - right));
    const u32 maxHeight = static_cast<u32>(std::max(192, usable.h - top - bottom));
    if (width <= maxWidth && height <= maxHeight)
        return;

    const float scale = std::min(float(maxWidth) / float(width), float(maxHeight) / float(height));
    width = std::max<u32>(256, iFloor(float(width) * scale));
    height = std::max<u32>(192, iFloor(float(height) * scale));
}
} // namespace

#ifdef XR_PLATFORM_ANDROID
void AddAndroidRenderResolution(u32 monitorID, u32 width, u32 height)
{
    auto& modes = vid_mode_token[monitorID];
    if (modes.empty())
        modes.emplace_back(nullptr, -1);
    if (width < 2 || height < 2)
        return;

    string32 name;
    xr_sprintf(name, "%ux%u", width, height);
    const auto sentinel = modes.end() - 1;
    if (std::any_of(modes.begin(), sentinel, [&name](const xr_token& mode) { return xr_strcmp(mode.name, name) == 0; }))
        return;

    const int id = static_cast<int>(modes.size() - 1);
    modes.insert(sentinel, xr_token{xr_strdup(name), id});
}

static void FillAndroidRenderResolutions(int monitorID)
{
    SDL_DisplayMode display{};
    if (SDL_GetCurrentDisplayMode(monitorID, &display) == 0 && display.w > 0 && display.h > 0)
    {
        const u32 width = std::max(display.w, display.h);
        const u32 height = std::min(display.w, display.h);
        AddAndroidRenderResolution(monitorID, width, height);
        for (const u32 renderHeight : {1080u, 720u, 540u})
        {
            const u32 renderWidth = static_cast<u32>((u64(width) * renderHeight + height / 2) / height);
            AddAndroidRenderResolution(monitorID, renderWidth, renderHeight);
        }
    }

    constexpr std::pair<u32, u32> fixedModes[] = {{1920, 1080}, {1280, 720}, {960, 540}, {800, 600}, {640, 480}};
    for (const auto& [width, height] : fixedModes)
        AddAndroidRenderResolution(monitorID, width, height);

    if (static_cast<u32>(monitorID) == psDeviceMode.Monitor)
        AddAndroidRenderResolution(monitorID, psDeviceMode.Width, psDeviceMode.Height);
}
#endif

void FillResolutionsForMonitor(const int monitorID)
{
#ifdef XR_PLATFORM_ANDROID
    if (strstr(Core.Params, "-olr"))
    {
        FillAndroidRenderResolutions(monitorID);
        return;
    }
#endif
    const int modeCount = SDL_GetNumDisplayModes(monitorID);
    R_ASSERT3(modeCount > 0, "Failed to find display modes", SDL_GetError());

    for (int i = modeCount - 1; i >= 0; --i)
    {
        SDL_DisplayMode mode;
        const int result = SDL_GetDisplayMode(monitorID, i, &mode);
        R_ASSERT3(result == 0, "Failed to find specified display mode", SDL_GetError());

        string256 buf;
        xr_sprintf(buf, sizeof(buf), "%ux%u (%dHz)", mode.w, mode.h, mode.refresh_rate);
        vid_mode_token[monitorID].emplace_back(xr_strdup(buf), i);
    }

    vid_mode_token[monitorID].emplace_back(nullptr, -1);
}

void FillImGuiMonitorData(const int monitorID)
{
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    // Warning: the validity of monitor DPI information on Windows
    // depends on the application DPI awareness settings,
    // which generally needs to be set in the manifest or at runtime.
    ImGuiPlatformMonitor monitor;
    SDL_Rect r;
    SDL_GetDisplayBounds(monitorID, &r);
    monitor.MainPos = monitor.WorkPos = ImVec2((float)r.x, (float)r.y);
    monitor.MainSize = monitor.WorkSize = ImVec2((float)r.w, (float)r.h);

    SDL_GetDisplayUsableBounds(monitorID, &r);
    monitor.WorkPos = ImVec2((float)r.x, (float)r.y);
    monitor.WorkSize = ImVec2((float)r.w, (float)r.h);

    // FIXME-VIEWPORT: On MacOS SDL reports actual monitor DPI scale, ignoring OS configuration. We may want to set
    //  DpiScale to cocoa_window.backingScaleFactor here.
    float dpi = 0.0f;
    if (!SDL_GetDisplayDPI(monitorID, &dpi, nullptr, nullptr))
        monitor.DpiScale = dpi / 96.0f;

    monitor.PlatformHandle = (void*)(intptr_t)monitorID;
    platform_io.Monitors.push_back(monitor);
}

void CRenderDevice::FillVideoModes()
{
    ZoneScoped;

    const int displayCount = SDL_GetNumVideoDisplays();
    R_ASSERT3(displayCount > 0, "Failed to find display", SDL_GetError());

    for (int i = 0; i < displayCount; ++i)
    {
        string256 buf;
        xr_sprintf(buf, "%d. %s", i, SDL_GetDisplayName(i));
        vid_monitor_token.emplace_back(xr_strdup(buf), i);

        FillResolutionsForMonitor(i);
        FillImGuiMonitorData(i);
    }
    vid_monitor_token.emplace_back(nullptr, -1);
}

void CRenderDevice::CleanupVideoModes()
{
    ZoneScoped;

    for (auto& [monitor_id, tokens] : vid_mode_token)
    {
        for (auto& token : tokens)
        {
            auto tokenName = const_cast<pstr>(token.name);
            xr_free(tokenName);
        }
        tokens.clear();
    }
    vid_mode_token.clear();

    for (auto& token : vid_monitor_token)
    {
        pstr tokenName = const_cast<pstr>(token.name);
        xr_free(tokenName);
    }
    vid_monitor_token.clear();

    ImGui::GetPlatformIO().Monitors.resize(0);
}

void CRenderDevice::SetWindowDraggable(bool draggable)
{
    // Only draggable if resizable too
    const bool windowed = psDeviceMode.WindowStyle == rsWindowed || psDeviceMode.WindowStyle == rsWindowedBorderless;
    const bool resizable = SDL_GetWindowFlags(Device.m_sdlWnd) & SDL_WINDOW_RESIZABLE;
    m_allowWindowDrag = draggable && windowed && resizable;

    SDL_SetWindowOpacity(Device.m_sdlWnd, m_allowWindowDrag ? 0.95f : 1.0f);
}

void CRenderDevice::UpdateWindowProps()
{
    ZoneScoped;

    const bool windowed = psDeviceMode.WindowStyle != rsFullscreen;

    // SDL window sizes describe the client area. Apply native borders first
    // so SelectResolution can also reserve space for the macOS title bar.
    if (psDeviceMode.WindowStyle == rsWindowed)
    {
        SDL_SetWindowFullscreen(m_sdlWnd, SDL_DISABLE);
        SDL_SetWindowBordered(m_sdlWnd, SDL_TRUE);
        SDL_SetWindowResizable(m_sdlWnd, SDL_TRUE);
        SDL_PumpEvents();
    }

#ifndef XR_PLATFORM_ANDROID
    SelectResolution(windowed);
#endif

    // Changing monitor, unset fullscreen for the previous monitor
    // and move the window to the new monitor
    if (SDL_GetWindowDisplayIndex(m_sdlWnd) != static_cast<int>(psDeviceMode.Monitor))
    {
        SDL_SetWindowFullscreen(m_sdlWnd, SDL_DISABLE);

        SDL_Rect rect{};
        if (SDL_GetDisplayBounds(psDeviceMode.Monitor, &rect) == 0)
            SDL_SetWindowPosition(m_sdlWnd, rect.x, rect.y);
    }

#ifdef __ANDROID__
    // On Android there is no windowed mode: shrinking the SDL window to
    // psDeviceMode shrinks the EGL surface and the game renders in a
    // corner. Force the window to the display size; the engine renders
    // to the smaller FBO and CHW::Present fits it to the window.
    SDL_DisplayMode current{};
    if (SDL_GetCurrentDisplayMode(psDeviceMode.Monitor, &current) == 0 && current.w > 0 && current.h > 0)
        SDL_SetWindowSize(m_sdlWnd, current.w, current.h);
#else
    if (psDeviceMode.WindowStyle != rsFullscreenBorderless)
        SDL_SetWindowSize(m_sdlWnd, psDeviceMode.Width, psDeviceMode.Height);
    else
    {
        SDL_DisplayMode current;
        SDL_GetCurrentDisplayMode(psDeviceMode.Monitor, &current);

        SDL_SetWindowSize(m_sdlWnd, current.w, current.h);
    }
#endif

    if (windowed)
    {
        const bool drawBorders = psDeviceMode.WindowStyle == rsWindowed;
        const bool useDesktopFullscreen = b_is_Ready && psDeviceMode.WindowStyle == rsFullscreenBorderless;

        SDL_SetWindowBordered(m_sdlWnd, drawBorders ? SDL_TRUE : SDL_FALSE);
        SDL_SetWindowResizable(m_sdlWnd, !useDesktopFullscreen ? SDL_TRUE : SDL_FALSE);
        SDL_SetWindowFullscreen(m_sdlWnd, useDesktopFullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_DISABLE);
    }
    else if (b_is_Ready)
    {
        SDL_SetWindowResizable(m_sdlWnd, SDL_FALSE);
        SDL_SetWindowFullscreen(m_sdlWnd, SDL_WINDOW_FULLSCREEN);

#ifndef __ANDROID__
        SDL_DisplayMode mode;
        SDL_GetWindowDisplayMode(m_sdlWnd, &mode);
        mode.w = psDeviceMode.Width;
        mode.h = psDeviceMode.Height;
        mode.refresh_rate = psDeviceMode.RefreshRate;
        SDL_SetWindowDisplayMode(m_sdlWnd, &mode);
#endif
    }

    SDL_PumpEvents();
    UpdateWindowRects();
    UpdateImGuiDisplaySize();
}

void CRenderDevice::UpdateImGuiDisplaySize()
{
    ImGuiIO& io = ImGui::GetIO();

#ifdef XR_PLATFORM_ANDROID
    const SDL_Rect content = GetWindowPresentationRect();
#else
    const SDL_Rect& content = m_rcWindowClient;
#endif
    io.DisplaySize = { static_cast<float>(content.w), static_cast<float>(content.h) };
    io.DisplayFramebufferScale = ImVec2{
        content.w ? float(dwWidth) / float(content.w) : 1.0f,
        content.h ? float(dwHeight) / float(content.h) : 1.0f
    };
}

#ifdef XR_PLATFORM_ANDROID
SDL_Rect CRenderDevice::GetPresentationRect(int width, int height) const
{
    SDL_Rect rect{0, 0, width, height};
    if (width <= 0 || height <= 0 || !dwWidth || !dwHeight)
        return rect;

    const u64 scaledWidth = u64(height) * dwWidth;
    const u64 scaledHeight = u64(width) * dwHeight;
    if (scaledWidth < scaledHeight)
    {
        rect.w = std::max(1, int((scaledWidth + dwHeight / 2) / dwHeight));
        rect.x = (width - rect.w) / 2;
    }
    else if (scaledWidth > scaledHeight)
    {
        rect.h = std::max(1, int((scaledHeight + dwWidth / 2) / dwWidth));
        rect.y = (height - rect.h) / 2;
    }
    return rect;
}

SDL_Rect CRenderDevice::GetWindowPresentationRect() const
{
    return GetPresentationRect(m_rcWindowClient.w, m_rcWindowClient.h);
}
#endif

void CRenderDevice::UpdateWindowRects()
{
    m_rcWindowClient.x = 0;
    m_rcWindowClient.y = 0;
    SDL_GetWindowSize(m_sdlWnd, &m_rcWindowClient.w, &m_rcWindowClient.h);

    SDL_GetWindowPosition(m_sdlWnd, &m_rcWindowBounds.x, &m_rcWindowBounds.y);
    SDL_GetWindowSize(m_sdlWnd, &m_rcWindowBounds.w, &m_rcWindowBounds.h);

    int top, left, bottom, right;
    SDL_GetWindowBordersSize(m_sdlWnd, &top, &left, &bottom, &right);
    m_rcWindowBounds.x -= left;
    m_rcWindowBounds.y -= top;
    m_rcWindowBounds.w += right;
    m_rcWindowBounds.h += bottom;
}

void CRenderDevice::SelectResolution([[maybe_unused]] const bool windowed)
{
    // Dedicated server hardcoded resolution
    // XXX: to be removed
    if (GEnv.isDedicatedServer)
    {
        psDeviceMode.Width = 640;
        psDeviceMode.Height = 480;
    }
    else if (psDeviceMode.Width == 0 && psDeviceMode.Height == 0 && psDeviceMode.RefreshRate == 0)
    {
        SDL_DisplayMode current{};
        if (SDL_GetCurrentDisplayMode(psDeviceMode.Monitor, &current) == 0 && current.w > 0 && current.h > 0)
        {
            psDeviceMode.Width = current.w;
            psDeviceMode.Height = current.h;
            psDeviceMode.RefreshRate = current.refresh_rate;
        }
        else
        {
            int width = 0, height = 0;
            SDL_GetWindowSize(m_sdlWnd, &width, &height);
            psDeviceMode.Width = width > 0 ? width : 640;
            psDeviceMode.Height = height > 0 ? height : 480;
        }
    }
#ifndef __ANDROID__
    // Android keeps the SDL/EGL drawable at the display size. Its requested
    // vid_mode is an offscreen framebuffer size, independent of display modes.
    else if (windowed && psDeviceMode.WindowStyle == rsWindowed)
    {
        FitWindowedResolutionToDisplay(psDeviceMode.Width, psDeviceMode.Height, psDeviceMode.Monitor, m_sdlWnd);
    }
    else if (!windowed) // check if safe for fullscreen
    {
        string256 buf;
        xr_sprintf(buf, "%ux%u (%dHz)", psDeviceMode.Width, psDeviceMode.Height, psDeviceMode.RefreshRate);

        auto modes = vid_mode_token[psDeviceMode.Monitor];
        const auto it = std::find_if(modes.begin(), modes.end(), [&buf](const xr_token& token)
        {
            return token.name && xr_strcmp(token.name, buf) == 0;
        });

        if (it == modes.end()) // not found
        {
            SDL_DisplayMode current =
            {
                SDL_PIXELFORMAT_UNKNOWN,
                (int)psDeviceMode.Width,
                (int)psDeviceMode.Height,
                (int)psDeviceMode.RefreshRate,
                nullptr
            };

            SDL_DisplayMode closest; // try closest or fallback to desktop mode
            if (!SDL_GetClosestDisplayMode(psDeviceMode.Monitor, &current, &closest))
            {
                SDL_GetCurrentDisplayMode(psDeviceMode.Monitor, &closest);
            }

            psDeviceMode.Width = closest.w;
            psDeviceMode.Height = closest.h;
            psDeviceMode.RefreshRate = closest.refresh_rate;
        }
    }

#endif

#ifdef XR_PLATFORM_ANDROID
    if (strstr(Core.Params, "-olr"))
        AddAndroidRenderResolution(psDeviceMode.Monitor, psDeviceMode.Width, psDeviceMode.Height);
#endif

    // psDeviceMode.* stays the *requested* size; dwWidth/dwHeight are what the
    // renderer actually uses, and everything downstream (every R2 render
    // target, the screen-space command-list constants, the UI scale) is derived
    // from those two numbers. Applying the scale here rather than in psDeviceMode
    // keeps window/present code comparing against the true output resolution.
    const float render_scale = _min(_max(ps_render_scale, 0.25f), 1.0f);

    if (render_scale >= 0.999f)
    {
        dwWidth = psDeviceMode.Width;
        dwHeight = psDeviceMode.Height;
    }
    else
    {
        // Keep both axes even and clamped to something a render target can
        // actually hold, otherwise rounding can collapse a dimension to 0 on
        // tiny windows and every RT allocation below fails.
        const u32 scaled_w = (u32)_max(64.0f, std::round(psDeviceMode.Width * render_scale));
        const u32 scaled_h = (u32)_max(64.0f, std::round(psDeviceMode.Height * render_scale));
        dwWidth = scaled_w & ~1u;
        dwHeight = scaled_h & ~1u;

        // One line per change, so a support log can tell whether the user is
        // actually rendering below native.
        static u32 s_logged_w = 0, s_logged_h = 0;
        if (dwWidth != s_logged_w || dwHeight != s_logged_h)
        {
            s_logged_w = dwWidth;
            s_logged_h = dwHeight;
            Msg("* RENDER SCALE %.2f: render %ux%u -> window %ux%u",
                render_scale, dwWidth, dwHeight, psDeviceMode.Width, psDeviceMode.Height);
        }
    }
}

SDL_Window* CRenderDevice::GetApplicationWindow()
{
    return m_sdlWnd;
}

void CRenderDevice::OnErrorDialog(bool beforeDialog)
{
#ifndef __ANDROID__
    const bool restore = !beforeDialog;
    const bool needUpdateInput = pInput && pInput->IsExclusiveMode();

    if (restore)
        UpdateWindowProps();
    else
        SDL_SetWindowFullscreen(m_sdlWnd, SDL_FALSE);

    if (needUpdateInput)
        pInput->GrabInput(restore);
#endif
}

void CRenderDevice::OnFatalError()
{
#ifndef __ANDROID__
    // make it sure window will hide in any way
    SDL_SetWindowFullscreen(m_sdlWnd, SDL_FALSE);
    SDL_SetWindowAlwaysOnTop(m_sdlWnd, SDL_FALSE);
    SDL_ShowWindow(m_sdlWnd);
    SDL_MinimizeWindow(m_sdlWnd);
    SDL_HideWindow(m_sdlWnd);
#endif
}
