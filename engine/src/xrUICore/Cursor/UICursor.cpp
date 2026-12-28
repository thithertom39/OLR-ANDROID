#include "pch.hpp"

#include "UICursor.h"

#include "Static/UIStatic.h"
#include "Buttons/UIBtnHint.h"
#include "xrEngine/xr_input.h"
#include "xrEngine/AndroidDialogCursor.h"

void CUICursor::InitInternal()
{
    m_static = xr_new<CUIStatic>("ui_ani_cursor");
    m_static->InitTextureEx("ui" DELIMITER "ui_ani_cursor", "hud" DELIMITER "cursor");
    Frect rect;
#ifdef XR_PLATFORM_ANDROID
    // OLR 2.5's ui_ani_cursor.seq references a 16x16 texture. Keep the
    // original on-screen cursor size, but sample only valid texture pixels.
    rect.set(0.0f, 0.0f, 16.0f, 16.0f);
#else
    rect.set(0.0f, 0.0f, 40.0f, 40.0f);
#endif
    m_static->SetTextureRect(rect);
    Fvector2 sz;
    sz.set(40.0f, 40.0f);
    sz.x *= UICore::get_current_kx();

    m_static->SetWndSize(sz);
    m_static->SetStretchTexture(true);

    OnDeviceReset();
}

void CUICursor::OnDeviceReset()
{
#ifndef XR_PLATFORM_ANDROID
    correction.x = UI_BASE_WIDTH  / (float)Device.m_rcWindowClient.w;
    correction.y = UI_BASE_HEIGHT / (float)Device.m_rcWindowClient.h;
#endif

    SDL_Rect display;
    if (0 == SDL_GetDisplayBounds(0, &display))
    {
        const u32 screen_size_x = display.w - display.x;
        const u32 screen_size_y = display.h - display.y;
        m_bound_to_system_cursor = screen_size_y >= Device.dwHeight && screen_size_x >= Device.dwWidth;
    }
    if (m_bound_to_system_cursor) // sanity
        Device.UpdateWindowRects();
}

void CUICursor::OnUIReset()
{
    xr_delete(m_static);
    InitInternal();
}

CUICursor::CUICursor()
{
    InitInternal();
    Device.seqRender.Add(this, -3 /*2*/);
}
//--------------------------------------------------------------------
CUICursor::~CUICursor()
{
    xr_delete(m_static);
    Device.seqRender.Remove(this);
}

//--------------------------------------------------------------------
u32 last_render_frame = 0;
void CUICursor::OnRender()
{
    g_btnHint->OnRender();
    g_statHint->OnRender();

    if (!IsVisible())
        return;
#ifdef DEBUG
    VERIFY(last_render_frame != Device.dwFrame);
    last_render_frame = Device.dwFrame;

    if (bDebug)
    {
        CGameFont* F = UI().Font().pFontDI;
        F->SetAligment(CGameFont::alCenter);
        F->SetHeightI(0.02f);
        F->OutSetI(0.f, -0.9f);
        F->SetColor(0xffffffff);
        Fvector2 pt = GetCursorPosition();
        F->OutNext("%f-%f", pt.x, pt.y);
    }
#endif

#ifdef XR_PLATFORM_ANDROID
    if (!AndroidDialogCursorActive())
        return;
#endif
    m_static->SetWndPos(vPos);
    m_static->Update();
    m_static->Draw();
}

void CUICursor::SetUICursorPosition(Fvector2 pos)
{
    vPos = pos;
#ifdef XR_PLATFORM_ANDROID
    if (AndroidDialogCursorActive())
    {
        SyncAndroidCursorPosition(vPos.x / UI_BASE_WIDTH, vPos.y / UI_BASE_HEIGHT);
        return;
    }
#endif
    const auto scale = GetCorrection();
    Ivector2 p;
    p.x = iFloor(vPos.x / scale.x);
    p.y = iFloor(vPos.y / scale.y);
    std::ignore = pInput->iSetMousePos(p);
}

Fvector2 CUICursor::GetCorrection() const
{
#ifdef XR_PLATFORM_ANDROID
    const SDL_Rect content = Device.GetWindowPresentationRect();
    return {UI_BASE_WIDTH / float(std::max(1, content.w)), UI_BASE_HEIGHT / float(std::max(1, content.h))};
#else
    return correction;
#endif
}

#ifdef XR_PLATFORM_ANDROID
void CUICursor::SetTouchPosition(float x, float y)
{
    vPrevPos = vPos;
    vPos.set(x * UI_BASE_WIDTH, y * UI_BASE_HEIGHT);
    clamp(vPos.x, 0.f, UI_BASE_WIDTH);
    clamp(vPos.y, 0.f, UI_BASE_HEIGHT);
}
#endif

void CUICursor::UpdateCursorPosition(Fvector2 pos)
{
    vPrevPos = vPos;
    const auto scale = GetCorrection();
    if (pInput->IsExclusiveMode() || !m_bound_to_system_cursor
#ifdef XR_PLATFORM_ANDROID
        || AndroidDialogCursorActive()
#endif
    )
    {
        constexpr float sens = 1.0f;
        vPos.x += pos.x * sens * scale.x;
        vPos.y += pos.y * sens * scale.y;
    }
    else
    {
        Ivector2 pti;
        pInput->iGetAsyncMousePos(pti);
        vPos.x = (float)pti.x * scale.x;
        vPos.y = (float)pti.y * scale.y;
    }
    clamp(vPos.x, 0.f, UI_BASE_WIDTH);
    clamp(vPos.y, 0.f, UI_BASE_HEIGHT);
#ifdef XR_PLATFORM_ANDROID
    if (AndroidDialogCursorActive())
        SyncAndroidCursorPosition(vPos.x / UI_BASE_WIDTH, vPos.y / UI_BASE_HEIGHT);
#endif
}

void CUICursor::WarpToWindow(const CUIWindow* wnd, bool center /*= false*/)
{
    if (!wnd)
    {
        SetUICursorPosition({ UI_BASE_WIDTH / 2.0f, UI_BASE_HEIGHT / 2.0f });
        return;
    }

    Fvector2 pos;
    wnd->GetAbsolutePos(pos);
    Fvector2 size = wnd->GetWndSize();
    if (center)
    {
        size.mul(0.5f);
        pos.add(size);
    }
    else
    {
        const Fvector2 sizeOfThird = Fvector2(size).div(3.0f);
        pos.add(size).sub(sizeOfThird);
    }
    SetUICursorPosition(pos);
}

Fvector2 CUICursor::GetCursorPosition() const
{
    return vPos;
}

Fvector2 CUICursor::GetCursorPositionDelta() const
{
    return
    {
        vPos.x - vPrevPos.x,
        vPos.y - vPrevPos.y
    };
}
