#include "stdafx.h"
#pragma hdrstop

#include "xr_input.h"
#include "AndroidDialogCursor.h"
#include "IInputReceiver.h"
#include "GameFont.h"
#include "XR_IOConsole.h"
#include "xrCore/Text/StringConversion.hpp"

#include <locale>

CInput* pInput = nullptr;

class DummyReceiver : public IInputReceiver
{
public:
    void IR_OnKeyboardPress(int dik) override
    {
        switch (GetBindedAction(dik))
        {
        case kQUIT:
            if (Console)
                Console->Execute("main_menu");
            return;

        case kCONSOLE:
            if (Console)
                Console->Show();
            return;

        case kEDITOR:
            if (Device.b_is_Ready)
                Device.editor().SwitchToNextState();
            return;
        }
    }
} dummyController;

ENGINE_API float psMouseSens = 1.f;
ENGINE_API float psMouseSensScale = 1.f;
ENGINE_API Flags32 psMouseInvert = {};

ENGINE_API float psControllerStickSensX = 0.12f;
ENGINE_API float psControllerStickSensY = 0.7f;
ENGINE_API float psControllerStickSensScale = 1.f;
ENGINE_API float psControllerStickInnerDeadZone = 0.15f;
ENGINE_API float psControllerStickOuterDeadZone = 0.96f;
ENGINE_API float psControllerStickAngularDeadZone = 0.95f;
ENGINE_API float psControllerSensorSens = 0.5f;
ENGINE_API float psControllerSensorDeadZone = 0.005f;
ENGINE_API Flags32 psControllerFlags = { ControllerEnableSensors };

ENGINE_API float psControllerCursorAutohideTime = 1.5f;

static bool AltF4Pressed = false;

// Max events per frame
constexpr size_t MAX_KEYBOARD_EVENTS = 64;
constexpr size_t MAX_MOUSE_EVENTS = 256;
constexpr size_t MAX_CONTROLLER_EVENTS = 256;

CInput::CInput(const bool exclusive)
{
    ZoneScoped;

    exclusiveInput = exclusive;

    Log("Starting INPUT device...");

    mouseState.reset();
    keyboardState.reset();

    //===================== Dummy pack
    iCapture(&dummyController);

    SDL_SetHint(SDL_HINT_WINDOWS_NO_CLOSE_ON_ALT_F4, "1"); // We need to handle it manually
#ifdef XR_PLATFORM_ANDROID
    // Android dialogs consume normalized touch coordinates directly.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif

    Device.seqAppActivate.Add(this);
    Device.seqAppDeactivate.Add(this, REG_PRIORITY_HIGH);
    Device.seqFrame.Add(this, REG_PRIORITY_HIGH);

    mouseCursors[SDL_SYSTEM_CURSOR_ARROW]     = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    mouseCursors[SDL_SYSTEM_CURSOR_IBEAM]     = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_IBEAM);
    mouseCursors[SDL_SYSTEM_CURSOR_WAIT]      = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
    mouseCursors[SDL_SYSTEM_CURSOR_CROSSHAIR] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
    mouseCursors[SDL_SYSTEM_CURSOR_WAITARROW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAITARROW);
    mouseCursors[SDL_SYSTEM_CURSOR_SIZENWSE]  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENWSE);
    mouseCursors[SDL_SYSTEM_CURSOR_SIZENESW]  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENESW);
    mouseCursors[SDL_SYSTEM_CURSOR_SIZEWE]    = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEWE);
    mouseCursors[SDL_SYSTEM_CURSOR_SIZENS]    = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENS);
    mouseCursors[SDL_SYSTEM_CURSOR_SIZEALL]   = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEALL);
    mouseCursors[SDL_SYSTEM_CURSOR_NO]        = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NO);
    mouseCursors[SDL_SYSTEM_CURSOR_HAND]      = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);

    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        OpenController(i);
}

CInput::~CInput()
{
    ZoneScoped;

    GrabInput(false);

    for (auto& controller : controllers)
        SDL_GameControllerClose(controller);

    for (auto& cursor : mouseCursors)
    {
        SDL_FreeCursor(cursor);
        cursor = nullptr;
    }
    lastCursor = nullptr;

    Device.seqFrame.Remove(this);
    Device.seqAppDeactivate.Remove(this);
    Device.seqAppActivate.Remove(this);
}

void CInput::OpenController(int idx)
{
    if (!SDL_IsGameController(idx))
        return;

    const auto controller = SDL_GameControllerOpen(idx);
    if (!controller)
        return;

    if (psControllerFlags.test(ControllerEnableSensors))
        SDL_GameControllerSetSensorEnabled(controller, SDL_SENSOR_GYRO, SDL_TRUE);

    controllers.emplace_back(controller);
}

//-----------------------------------------------------------------------

void CInput::DumpStatistics(IGameFont& font, IPerformanceAlert* alert)
{
    font.OutNext("*** INPUT:    %2.2fms", GetStats().FrameTime.result);
}

void CInput::SetCurrentInputType(InputType type)
{
    currentInputType = type;

    switch (type)
    {
    case KeyboardMouse:
        controllerState.id = -1;
        if (psControllerFlags.test(ControllerEnableSensors))
        {
            for (auto controller : controllers)
                SDL_GameControllerSetSensorEnabled(controller, SDL_SENSOR_GYRO, SDL_FALSE);
        }
        break;

    case Controller:
        if (psControllerFlags.test(ControllerEnableSensors))
        {
            for (auto controller : controllers)
                SDL_GameControllerSetSensorEnabled(controller, SDL_SENSOR_GYRO, SDL_TRUE);
        }
        break;
    }
    // Always flush it. On the first controller invocation,
    // prefer to receive sensor updates "from scratch",
    // on the next frame.
    SDL_FlushEvent(SDL_CONTROLLERSENSORUPDATE);
}

#ifdef XR_PLATFORM_ANDROID
namespace
{
struct DialogCursor
{
    bool active = false;
    bool restoreRelative = false;
    bool restoreCursor = false;
    const void* holder = nullptr;
    const void* dialog = nullptr;
    unsigned generation = 0;
    unsigned buttons[5]{};
    Fvector2 pos{ 0.5f, 0.5f };
    struct Gesture
    {
        IInputReceiver* receiver = nullptr;
        SDL_TouchID device{};
        SDL_FingerID finger{};
        Uint32 downTime{};
        Fvector2 last{};
        bool moved = false;
        bool dragging = false;
        bool context = false;
        SDL_FingerID second{};
        float scrollY{};
        bool scrolled = false;
    } gesture;
} dialogCursor;

Fvector2 toContent(float x, float y)
{
    // The SDL surface can include letterboxing and differ from the render resolution.
    const SDL_Rect viewport = Device.GetWindowPresentationRect();
    return { (x - viewport.x) / float(std::max(1, viewport.w)),
        (y - viewport.y) / float(std::max(1, viewport.h)) };
}

bool positionDialogCursor(IInputReceiver* ir, Fvector2 pos, bool motion)
{
    pos.x = std::clamp(pos.x, 0.f, 1.f);
    pos.y = std::clamp(pos.y, 0.f, 1.f);
    dialogCursor.pos = pos;
    if (!ir || !ir->IR_OnTouchPosition(pos.x, pos.y, motion))
        return false;
    return true;
}
}

bool AndroidDialogCursorActive() { return dialogCursor.active; }

void SyncAndroidCursorPosition(float x, float y)
{
    dialogCursor.pos = {std::clamp(x, 0.f, 1.f), std::clamp(y, 0.f, 1.f)};
}

void SetAndroidDialogCursor(const void* holder, const void* dialog)
{
    auto& state = dialogCursor;
    if ((!dialog && state.holder != holder) || (state.holder == holder && state.dialog == dialog))
        return;
    // A new modal can share the same IInputReceiver. Never finish the old
    // gesture in it, even when the parent opens again in the same frame.
    ++state.generation;
    state.holder = dialog ? holder : nullptr;
    state.dialog = dialog;
    state.gesture = {};
    if (state.active == bool(dialog))
        return;
    state.active = dialog != nullptr;
    if (state.active)
    {
        state.pos = {0.5f, 0.5f};
        state.restoreRelative = SDL_GetRelativeMouseMode() == SDL_TRUE;
        state.restoreCursor = SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE;
        if (state.restoreRelative)
            SDL_SetRelativeMouseMode(SDL_FALSE);
        SDL_ShowCursor(SDL_DISABLE);
    }
    else
    {
        if (state.restoreRelative)
            SDL_SetRelativeMouseMode(SDL_TRUE);
        SDL_ShowCursor(state.restoreCursor ? SDL_ENABLE : SDL_DISABLE);
    }
}
#endif

void CInput::MouseUpdate()
{
    ZoneScoped;

    // Mouse2 is a middle button in SDL,
    // but in X-Ray this is a right button
    constexpr int RemapIdx[] = { 0, 2, 1, 3, 4 };
    constexpr int IdxToKey[] = { MOUSE_1, MOUSE_2, MOUSE_3, MOUSE_4, MOUSE_5 };
    static_assert(std::size(RemapIdx) == COUNT_MOUSE_BUTTONS);
    static_assert(std::size(IdxToKey) == COUNT_MOUSE_BUTTONS);

    bool mouseMoved = false;
#ifdef XR_PLATFORM_ANDROID
    const auto generation = dialogCursor.generation;
    static_assert(std::size(dialogCursor.buttons) == COUNT_MOUSE_BUTTONS);
#endif
    int offs[2]{};
    float scroll[2]{};
    const auto mousePrev = mouseState;
    mouseAxisState[2] = 0;
    mouseAxisState[3] = 0;

    SDL_Event events[MAX_MOUSE_EVENTS];
    SDL_PumpEvents();
    const auto count = SDL_PeepEvents(events, MAX_MOUSE_EVENTS,
        SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEWHEEL);

    for (int i = 0; i < count; ++i)
    {
        const SDL_Event& event = events[i];

        switch (event.type)
        {
        case SDL_MOUSEMOTION:
#ifdef XR_PLATFORM_ANDROID
            if (dialogCursor.active)
            {
                if (event.motion.which != SDL_TOUCH_MOUSEID)
                    positionDialogCursor(CurrentIR(), toContent(event.motion.x, event.motion.y), true);
                break;
            }
#endif
            mouseMoved = true;
            offs[0] += event.motion.xrel;
            offs[1] += event.motion.yrel;
            mouseAxisState[0] = event.motion.x;
            mouseAxisState[1] = event.motion.y;
            break;

        case SDL_MOUSEBUTTONDOWN:
        {
            if (event.button.button >= 1 && event.button.button <= COUNT_MOUSE_BUTTONS)
            {
                const auto idx = RemapIdx[event.button.button - 1];
#ifdef XR_PLATFORM_ANDROID
                if (dialogCursor.active && (event.button.which == SDL_TOUCH_MOUSEID ||
                    !positionDialogCursor(CurrentIR(), toContent(event.button.x, event.button.y), false)))
                    break;
                dialogCursor.buttons[idx] = dialogCursor.generation;
#endif
                mouseState[idx] = true;
                if (auto* ir = CurrentIR())
                    ir->IR_OnMousePress(IdxToKey[idx]);
            }
            break;
        }
        case SDL_MOUSEBUTTONUP:
        {
            if (event.button.button >= 1 && event.button.button <= COUNT_MOUSE_BUTTONS)
            {
                const auto idx = RemapIdx[event.button.button - 1];
#ifdef XR_PLATFORM_ANDROID
                if (dialogCursor.active && event.button.which == SDL_TOUCH_MOUSEID)
                    break;
                const bool paired = mouseState[idx] && dialogCursor.buttons[idx] == dialogCursor.generation;
                mouseState[idx] = false;
                if (!paired || (dialogCursor.active &&
                    !positionDialogCursor(CurrentIR(), toContent(event.button.x, event.button.y), false)))
                    break;
#else
                mouseState[idx] = false;
#endif
                if (auto* ir = CurrentIR())
                    ir->IR_OnMouseRelease(IdxToKey[idx]);
            }
            break;
        }
        case SDL_MOUSEWHEEL:
#ifdef XR_PLATFORM_ANDROID
            if (dialogCursor.active)
            {
                if (auto* ir = CurrentIR(); ir && ir->IR_OnTouchPosition(dialogCursor.pos.x, dialogCursor.pos.y, false))
                    ir->IR_OnMouseWheel(event.wheel.preciseX, event.wheel.preciseY);
                break;
            }
#endif
            mouseMoved = true;
            scroll[0] += event.wheel.preciseX;
            scroll[1] += event.wheel.preciseY;
            mouseAxisState[2] += event.wheel.x;
            mouseAxisState[3] += event.wheel.y;
            break;
        }
    }

    if (auto* ir = CurrentIR())
    {
        for (int i = 0; i < MOUSE_COUNT; ++i)
        {
#ifdef XR_PLATFORM_ANDROID
            if (dialogCursor.buttons[i] != dialogCursor.generation)
                continue;
#endif
            if (mouseState[i] && mousePrev[i])
                ir->IR_OnMouseHold(IdxToKey[i]);
        }

#ifdef XR_PLATFORM_ANDROID
        if (generation != dialogCursor.generation)
            return;
#endif
        if (mouseMoved)
        {
            if (offs[0] || offs[1])
                ir->IR_OnMouseMove(offs[0], offs[1]);

            if (!fis_zero(scroll[0]) || !fis_zero(scroll[1]))
                ir->IR_OnMouseWheel(scroll[0], scroll[1]);
        }
    }
}

#ifdef XR_PLATFORM_ANDROID
void CInput::ClearUiTouch()
{
    dialogCursor.gesture = {};
    uiFinger.reset();
    uiTouchReceiver = nullptr;
    uiTouchMoved = false;
    uiTouchContextClick = false;
}

void CInput::TouchUpdate()
{
    SDL_Event events[MAX_MOUSE_EVENTS];
    const auto count = SDL_PeepEvents(events, MAX_MOUSE_EVENTS, SDL_GETEVENT, SDL_FINGERDOWN, SDL_FINGERMOTION);
    auto& gesture = dialogCursor.gesture;
    // A stationary finger must produce a real down before the first drag delta.
    if (count <= 0 && dialogCursor.active && gesture.receiver && gesture.receiver == CurrentIR() &&
        (!gesture.moved || gesture.dragging) && !gesture.context && SDL_GetTicks() - gesture.downTime >= 350)
    {
        if (gesture.dragging)
            gesture.receiver->IR_OnMouseHold(MOUSE_1);
        else
        {
            gesture.dragging = true;
            gesture.receiver->IR_OnMousePress(MOUSE_1);
        }
    }
    if (count <= 0)
        return;

    const auto touchPosition = [](float x, float y) {
        return toContent(x * Device.m_rcWindowClient.w, y * Device.m_rcWindowClient.h);
    };
    for (int i = 0; i < count; ++i)
    {
        const auto& touch = events[i].tfinger;
        const auto finger = std::pair{ touch.touchId, touch.fingerId };
        auto* ir = CurrentIR();
        const auto position = touchPosition(touch.x, touch.y);
        if (touch.touchId == SDL_MOUSE_TOUCHID && dialogCursor.active)
            continue;
        if (dialogCursor.active)
        {
            // Trackpad. A second finger scrolls or, on a tap, sends one right click.
            const auto generation = dialogCursor.generation;
            const auto current = [&] { return generation == dialogCursor.generation && CurrentIR() == ir; };
            if (touch.type == SDL_FINGERDOWN && !gesture.receiver)
            {
                if (position.x < 0.f || position.x > 1.f || position.y < 0.f || position.y > 1.f ||
                    !positionDialogCursor(ir, dialogCursor.pos, false) || !current())
                    continue;
                gesture = {ir, touch.touchId, touch.fingerId, touch.timestamp, position};
                SetCurrentInputType(KeyboardMouse);
            }
            else if (ir && ir == gesture.receiver && gesture.device == touch.touchId)
            {
                if (touch.fingerId != gesture.finger)
                {
                    if (touch.type == SDL_FINGERDOWN && !gesture.context && !gesture.dragging)
                    {
                        gesture.context = true;
                        gesture.second = touch.fingerId;
                        gesture.scrollY = position.y;
                    }
                    else if (gesture.context && gesture.second == touch.fingerId)
                    {
                        if (touch.type == SDL_FINGERUP)
                        {
                            const bool click = !gesture.scrolled;
                            gesture = {};
                            if (click)
                            {
                                ir->IR_OnMousePress(MOUSE_2);
                                if (current())
                                    ir->IR_OnMouseRelease(MOUSE_2);
                            }
                        }
                        else if (touch.type == SDL_FINGERMOTION && std::abs(position.y - gesture.scrollY) >= 0.035f)
                        {
                            const float delta = position.y - gesture.scrollY;
                            gesture.scrolled = true;
                            gesture.scrollY = position.y;
                            ir->IR_OnMouseWheel(0.f, delta > 0.f ? 1.f : -1.f);
                        }
                    }
                }
                else if (touch.type == SDL_FINGERUP)
                {
                    const bool click = !gesture.moved && !gesture.context && !gesture.dragging;
                    const bool release = click || gesture.dragging;
                    const bool right = gesture.context && !gesture.scrolled;
                    gesture = {};
                    if (click || right)
                        ir->IR_OnMousePress(right ? MOUSE_2 : MOUSE_1);
                    if ((release || right) && current())
                        ir->IR_OnMouseRelease(right ? MOUSE_2 : MOUSE_1);
                }
                else if (!gesture.context)
                {
                    const float dx = position.x - gesture.last.x;
                    const float dy = position.y - gesture.last.y;
                    if (!gesture.moved)
                    {
                        if (dx * dx / (0.004f * 0.004f) + dy * dy / (0.007f * 0.007f) <= 1.f)
                            continue;
                        gesture.moved = true;
                        if (!gesture.dragging && touch.timestamp - gesture.downTime >= 350)
                        {
                            gesture.dragging = true;
                            ir->IR_OnMousePress(MOUSE_1);
                        }
                    }
                    if (current())
                    {
                        gesture.last = position;
                        positionDialogCursor(ir, {dialogCursor.pos.x + dx, dialogCursor.pos.y + dy}, true);
                    }
                }
            }
            continue;
        }
        const float contentX = std::clamp(position.x, 0.f, 1.f);
        const float contentY = std::clamp(position.y, 0.f, 1.f);
        if (touch.type == SDL_FINGERDOWN)
        {
            if (position.x < 0.f || position.x > 1.f || position.y < 0.f || position.y > 1.f)
                continue;

            const auto start = touchPosition(uiTouchStartX, uiTouchStartY);
            const float startX = std::clamp(start.x, 0.f, 1.f);
            const float startY = std::clamp(start.y, 0.f, 1.f);
            if (!uiFinger && ir && ir->IR_OnTouchPosition(contentX, contentY, false) && CurrentIR() == ir)
            {
                uiFinger = finger;
                uiTouchReceiver = ir;
                uiTouchStartX = touch.x;
                uiTouchStartY = touch.y;
                uiTouchMoved = false;
                uiTouchContextClick = false;
                SetCurrentInputType(KeyboardMouse);
                ir->IR_OnMousePress(MOUSE_1);
            }
            else if (uiFinger && *uiFinger != finger && uiFinger->first == finger.first &&
                     ir && ir == uiTouchReceiver && !uiTouchMoved && !uiTouchContextClick &&
                     ir->IR_OnTouchPosition(startX, startY, false))
            {
                // Hold a finger on an item and tap with a second finger.
                // End the existing left press first, then send one right click
                // at the first finger's position. Never start a drag with it.
                uiTouchContextClick = true;
                ir->IR_OnMouseRelease(MOUSE_1);
                if (CurrentIR() == ir && ir->IR_OnTouchPosition(startX, startY, false))
                {
                    ir->IR_OnMousePress(MOUSE_2);
                    if (CurrentIR() == ir && ir->IR_OnTouchPosition(startX, startY, false))
                        ir->IR_OnMouseRelease(MOUSE_2);
                }
            }
        }
        else if (uiFinger == finger)
        {
            if (touch.type == SDL_FINGERUP)
            {
                const bool releaseLeft = ir && ir == uiTouchReceiver && !uiTouchContextClick;
                ClearUiTouch();
                if (releaseLeft && ir->IR_OnTouchPosition(contentX, contentY, false) && CurrentIR() == ir)
                    ir->IR_OnMouseRelease(MOUSE_1);
            }
            else if (ir && ir == uiTouchReceiver && !uiTouchContextClick)
            {
                // Ignore a few pixels of finger jitter as drag input. The
                // absolute cursor still follows the finger without a delay.
                const float dx = touch.x - uiTouchStartX;
                const float dy = touch.y - uiTouchStartY;
                if (dx * dx / (0.004f * 0.004f) + dy * dy / (0.007f * 0.007f) > 1.0f)
                    uiTouchMoved = true;
                ir->IR_OnTouchPosition(contentX, contentY, uiTouchMoved);
            }
        }
    }
}

#endif

void CInput::KeyUpdate()
{
    ZoneScoped;

    SDL_Event events[MAX_KEYBOARD_EVENTS];
    const auto count = SDL_PeepEvents(events, MAX_KEYBOARD_EVENTS,
        SDL_GETEVENT, SDL_KEYDOWN, SDL_KEYMAPCHANGED);

    // Let iGetAsyncKeyState work correctly during this frame immediately
    for (int i = 0; i < count; ++i)
    {
        const SDL_Event& event = events[i];

        switch (event.type)
        {
        case SDL_KEYDOWN:
            if (event.key.repeat)
                continue;
            keyboardState[event.key.keysym.scancode] = true;
            break;

        case SDL_KEYUP:
            keyboardState[event.key.keysym.scancode] = false;
            break;
        }
    }

    if (keyboardState[SDL_SCANCODE_F4] && (keyboardState[SDL_SCANCODE_LALT] || keyboardState[SDL_SCANCODE_RALT]))
    {
        AltF4Pressed = true;
        Engine.Event.Defer("KERNEL:disconnect");
        Engine.Event.Defer("KERNEL:quit");
        return;
    }

    if (count)
        SetCurrentInputType(KeyboardMouse);

    // If textInputCounter has changed,
    // we assume that text input target changed.
    // Theoretically, this is not always true, though.
    // But we always can change the solution.
    // If we find out something not work as expected.
    const auto cnt = textInputCounter;

    for (int i = 0; i < count; ++i)
    {
        const SDL_Event& event = events[i];

        switch (event.type)
        {
        case SDL_KEYDOWN:
            if (event.key.repeat)
                continue;
            if (auto* ir = CurrentIR())
                ir->IR_OnKeyboardPress(event.key.keysym.scancode);
            break;

        case SDL_KEYUP:
            if (auto* ir = CurrentIR())
                ir->IR_OnKeyboardRelease(event.key.keysym.scancode);
            break;

        case SDL_TEXTINPUT:
            if (cnt != textInputCounter)
                continue; // if input target changed, skip this frame
            if (auto* ir = CurrentIR())
                ir->IR_OnTextInput(event.text.text);
            break;

        case SDL_KEYMAPCHANGED:
            seqKeyMapChanged.Process();
            break;
        }
    }

    if (auto* ir = CurrentIR())
    {
        for (u32 i = 0; i < COUNT_KB_BUTTONS; ++i)
            if (keyboardState[i])
                ir->IR_OnKeyboardHold(i);
    }
}

bool ControllerState::attitude_changed() const
{
    // XXX: maybe check if magnitude is 0 instead?
    return gyroscope.similar(Fvector{ 0.f, 0.f, 0.f }, psControllerSensorDeadZone);
}

void CInput::ControllerUpdate()
{
    ZoneScoped;

    constexpr int ControllerButtonToKey[] =
    {
        XR_CONTROLLER_BUTTON_A,
        XR_CONTROLLER_BUTTON_B,
        XR_CONTROLLER_BUTTON_X,
        XR_CONTROLLER_BUTTON_Y,
        XR_CONTROLLER_BUTTON_BACK,
        XR_CONTROLLER_BUTTON_GUIDE,
        XR_CONTROLLER_BUTTON_START,
        XR_CONTROLLER_BUTTON_LEFTSTICK,
        XR_CONTROLLER_BUTTON_RIGHTSTICK,
        XR_CONTROLLER_BUTTON_LEFTSHOULDER,
        XR_CONTROLLER_BUTTON_RIGHTSHOULDER,
        XR_CONTROLLER_BUTTON_DPAD_UP,
        XR_CONTROLLER_BUTTON_DPAD_DOWN,
        XR_CONTROLLER_BUTTON_DPAD_LEFT,
        XR_CONTROLLER_BUTTON_DPAD_RIGHT,
        XR_CONTROLLER_BUTTON_MISC1,
        XR_CONTROLLER_BUTTON_PADDLE1,
        XR_CONTROLLER_BUTTON_PADDLE2,
        XR_CONTROLLER_BUTTON_PADDLE3,
        XR_CONTROLLER_BUTTON_PADDLE4,
        XR_CONTROLLER_BUTTON_TOUCHPAD,
    };

    SDL_Event events[MAX_CONTROLLER_EVENTS];
    auto count = SDL_PeepEvents(events, MAX_CONTROLLER_EVENTS,
        SDL_GETEVENT, SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMAPPED);

    for (int i = 0; i < count; ++i)
    {
        const SDL_Event& event = events[i];
        switch (event.type)
        {
        case SDL_CONTROLLERDEVICEADDED:
            OpenController(event.cdevice.which);
            break;

        case SDL_CONTROLLERDEVICEREMOVED:
        {
            const auto controller = SDL_GameControllerFromInstanceID(event.cdevice.which);
            const auto it = std::find(controllers.begin(), controllers.end(), controller);
            if (it != controllers.end())
            {
                SDL_GameControllerClose(*it);
                controllers.erase(it);
            }
            break;
        }

        case SDL_CONTROLLERDEVICEREMAPPED:
            // We are skipping it,
            // but it's in the SDL_PeepEvents call
            // to make sure it's removed from event queue
            break;
        } // switch (event.type)
    }

    if (!IsControllerAvailable())
        return;

    count = SDL_PeepEvents(nullptr, 0,
        SDL_PEEKEVENT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERTOUCHPADUP);

    if (count)
        SetCurrentInputType(Controller);
    else if (currentInputType != Controller)
        return;

    SDL_PumpEvents();
    count = SDL_PeepEvents(events, MAX_CONTROLLER_EVENTS,
        SDL_GETEVENT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERSENSORUPDATE);

    constexpr ControllerAxisState pressedAxis{ 1.0f };
    constexpr ControllerAxisState releasedAxis{};

    static_assert(SDL_CONTROLLER_AXIS_MAX == 6, "Align the depending code with the changes in SDL_GameControllerAxis.");
    static float axes[SDL_CONTROLLER_AXIS_MAX]{};
    bool axisMoved[SDL_CONTROLLER_AXIS_MAX]{};
    const auto controllerPrev = controllerState;

    for (int i = 0; i < count; ++i)
    {
        const SDL_Event& event = events[i];

        switch (event.type)
        {
        case SDL_CONTROLLERAXISMOTION:
        {
            if (controllerState.id != event.caxis.which) // don't write if don't really need to
                controllerState.id = event.caxis.which;

            axisMoved[event.caxis.axis] = true;
            axes[event.caxis.axis] = event.caxis.value;
            break;
        }

        case SDL_CONTROLLERBUTTONDOWN:
            if (controllerState.id != event.cbutton.which) // don't write if don't really need to
                controllerState.id = event.cbutton.which;

            controllerState.buttons[event.cbutton.button] = true;
            if (auto* ir = CurrentIR())
                ir->IR_OnControllerPress(ControllerButtonToKey[event.cbutton.button], pressedAxis);
            break;

        case SDL_CONTROLLERBUTTONUP:
            if (controllerState.id != event.cbutton.which) // don't write if don't really need to
                controllerState.id = event.cbutton.which;

            controllerState.buttons[event.cbutton.button] = false;
            if (auto* ir = CurrentIR())
                ir->IR_OnControllerRelease(ControllerButtonToKey[event.cbutton.button], releasedAxis);
            break;

        case SDL_CONTROLLERSENSORUPDATE:
        {
            if (controllerState.id != event.csensor.which)
                break; // only use data from the recently used controller
            if (event.csensor.sensor != SDL_SENSOR_GYRO)
                break;

            controllerState.gyroscope = Fvector{ -event.csensor.data[1], -event.csensor.data[0], -event.csensor.data[2] };
            if (controllerState.attitude_changed())
            {
                if (auto* ir = CurrentIR())
                    ir->IR_OnControllerAttitudeChange(controllerState.gyroscope);
            }
            break;
        }
        } // switch (event.type)
    }

    if (auto* ir = CurrentIR())
    {
        for (int i = 0; i < XR_CONTROLLER_BUTTON_COUNT; ++i)
        {
            if (controllerState.buttons[i] && controllerPrev.buttons[i])
                ir->IR_OnControllerHold(ControllerButtonToKey[i], pressedAxis);
        }
    }

    const float innerDeadZone = psControllerStickInnerDeadZone * SDL_JOYSTICK_AXIS_MAX;
    const float outerDeadZone = psControllerStickOuterDeadZone * SDL_JOYSTICK_AXIS_MAX;

    const auto applyStickDeadZone = [&](Fvector2 axis) -> ControllerAxisState
    {
        float magnitude = axis.magnitude();

        if (magnitude <= innerDeadZone || psControllerStickInnerDeadZone >= 1.0f)
            return {};

        axis.div(magnitude);

        if (magnitude > outerDeadZone)
            magnitude = outerDeadZone;

        const float normalizedMagnitude = (magnitude - innerDeadZone) / (outerDeadZone - innerDeadZone);
        axis.mul(normalizedMagnitude);
        return { axis, normalizedMagnitude };
    };

    const auto applyTriggerDeadZone = [](float value) -> ControllerAxisState
    {
        return value / SDL_JOYSTICK_AXIS_MAX;
    };

    if (axisMoved[0] || axisMoved[1])
        controllerState.axis.left = applyStickDeadZone({ axes[0], axes[1] });
    if (axisMoved[2] || axisMoved[3])
        controllerState.axis.right = applyStickDeadZone({ axes[2], axes[3] });
    if (axisMoved[4])
        controllerState.axis.trigger_left = applyTriggerDeadZone(axes[4]);
    if (axisMoved[5])
        controllerState.axis.trigger_right = applyTriggerDeadZone(axes[5]);

    const auto checkAxis = [this](int axis, const ControllerAxisState& state, const ControllerAxisState& prevState)
    {
        auto* ir = CurrentIR();
        if (!ir)
            return;

        const bool isActive = !fis_zero(state.magnitude);
        const bool isPrevActive = !fis_zero(prevState.magnitude);

        if (isActive && isPrevActive)
            ir->IR_OnControllerHold(axis, state);
        else if (isActive)
            ir->IR_OnControllerPress(axis, state);
        else if (isPrevActive)
            ir->IR_OnControllerRelease(axis, state);
    };

    checkAxis(XR_CONTROLLER_AXIS_LEFT,          controllerState.axis.left,          controllerPrev.axis.left);
    checkAxis(XR_CONTROLLER_AXIS_RIGHT,         controllerState.axis.right,         controllerPrev.axis.right);
    checkAxis(XR_CONTROLLER_AXIS_TRIGGER_LEFT,  controllerState.axis.trigger_left,  controllerPrev.axis.trigger_left);
    checkAxis(XR_CONTROLLER_AXIS_TRIGGER_RIGHT, controllerState.axis.trigger_right, controllerPrev.axis.trigger_right);
}

bool KbdKeyToButtonName(const int dik, xr_string& result)
{
    static std::locale locale("");

    if (dik >= 0)
    {
        cpcstr name = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)dik));
        if (name && name[0])
        {
            result = StringFromUTF8(name, locale);
            return true;
        }
    }

    return false;
}

bool OtherDevicesKeyToButtonName(const int btn, xr_string& /*result*/)
{
    if (btn > CInput::COUNT_KB_BUTTONS)
    {
        // XXX: Not implemented
        return false;
    }

    return false;
}

bool CInput::GetKeyName(const int dik, pstr dest_str, int dest_sz)
{
    xr_string keyname;
    bool result;

    if (dik < COUNT_KB_BUTTONS)
        result = KbdKeyToButtonName(dik, keyname);
    else
        result = OtherDevicesKeyToButtonName(dik, keyname);

    if (keyname.empty())
        return false;

    xr_strcpy(dest_str, dest_sz, keyname.c_str());
    return result;
}

bool CInput::iGetAsyncKeyState(const int key)
{
    if (key < COUNT_KB_BUTTONS)
        return keyboardState[key];

    if (key > MOUSE_INVALID && key < MOUSE_MAX)
    {
#ifdef XR_PLATFORM_ANDROID
        if (key == MOUSE_1 && (dialogCursor.gesture.dragging || (uiFinger && !uiTouchContextClick)))
            return true;
#endif
        const int idx = key - (MOUSE_INVALID + 1);
#ifdef XR_PLATFORM_ANDROID
        if (dialogCursor.buttons[idx] != dialogCursor.generation)
            return false;
#endif
        return mouseState[idx];
    }

    if (key > XR_CONTROLLER_BUTTON_INVALID && key < XR_CONTROLLER_BUTTON_MAX)
    {
        const int idx = key - (XR_CONTROLLER_BUTTON_INVALID + 1);
        return controllerState.buttons[idx];
    }

    if (key > XR_CONTROLLER_AXIS_INVALID && key < XR_CONTROLLER_AXIS_MAX)
    {
        return !fis_zero(controllerState.get_axis(key).magnitude);
    }

    // unknown key ???
    return false;
}

void CInput::iGetAsyncScrollPos(Ivector2& p) const
{
    p = { mouseAxisState[2], mouseAxisState[3] };
}

bool CInput::iGetAsyncMousePos(Ivector2& p, bool global /*= false*/) const
{
    if (global)
    {
#if SDL_HAS_CAPTURE_AND_GLOBAL_MOUSE
        SDL_GetGlobalMouseState(&p.x, &p.y);
        return true;
#endif
        // if SDL_HAS_CAPTURE_AND_GLOBAL_MOUSE unavailable
        // fallback to SDL_GetMouseState
        // but report false
    }
    SDL_GetMouseState(&p.x, &p.y);
#ifdef XR_PLATFORM_ANDROID
    const SDL_Rect content = Device.GetWindowPresentationRect();
    p.x -= content.x;
    p.y -= content.y;
#endif
    return !global;
}

bool CInput::iSetMousePos(const Ivector2& p, bool global /*= false*/) const
{
    if (global)
    {
#if SDL_HAS_CAPTURE_AND_GLOBAL_MOUSE
        SDL_WarpMouseGlobal(p.x, p.y);
        return true;
#endif
        // if SDL_HAS_CAPTURE_AND_GLOBAL_MOUSE unavailable
        // fallback to SDL_WarpMouseInWindow
        // but report false
    }

#ifdef XR_PLATFORM_ANDROID
    const SDL_Rect content = Device.GetWindowPresentationRect();
    SDL_WarpMouseInWindow(Device.m_sdlWnd, p.x + content.x, p.y + content.y);
#else
    SDL_WarpMouseInWindow(Device.m_sdlWnd, p.x, p.y);
#endif
    return !global;
}

void CInput::GrabInput(const bool grab)
{
    // Self descriptive
    ShowCursor(!grab);

    // Clip cursor to the current window
    // If SDL_HINT_GRAB_KEYBOARD is set then the keyboard will be grabbed too
    SDL_SetWindowGrab(Device.m_sdlWnd, grab ? SDL_TRUE : SDL_FALSE);

    // Grab the mouse
    if (exclusiveInput)
    {
#ifdef XR_PLATFORM_ANDROID
        if (dialogCursor.active)
            dialogCursor.restoreRelative = grab;
        else
#endif
            SDL_SetRelativeMouseMode(grab ? SDL_TRUE : SDL_FALSE);
    }

    // We're done here.
    inputGrabbed = grab;
}

bool CInput::InputIsGrabbed() const
{
    return inputGrabbed;
}

void CInput::ShowCursor(const bool show)
{
#ifdef XR_PLATFORM_ANDROID
    if (dialogCursor.active)
    {
        dialogCursor.restoreCursor = show;
        return;
    }
#endif
    SDL_ShowCursor(show ? SDL_TRUE : SDL_FALSE);
}

void CInput::SetCursor(const SDL_SystemCursor cursor)
{
    SDL_Cursor* expected_cursor = mouseCursors[cursor] ? mouseCursors[cursor] : mouseCursors[ImGuiMouseCursor_Arrow];
    if (lastCursor != expected_cursor) // SDL function doesn't have an early out
    {
        SDL_SetCursor(expected_cursor);
        lastCursor = expected_cursor;
    }
}

void CInput::EnableTextInput()
{
    ++textInputCounter;

    if (textInputCounter == 1)
        SDL_StartTextInput();

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_TEXTEDITING, SDL_TEXTINPUT);
}

void CInput::DisableTextInput()
{
    --textInputCounter;
    if (textInputCounter < 0)
        textInputCounter = 0;

    if (textInputCounter == 0)
        SDL_StopTextInput();

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_TEXTEDITING, SDL_TEXTINPUT);
}

bool CInput::IsTextInputEnabled() const
{
    return textInputCounter > 0;
}

void CInput::RegisterKeyMapChangeWatcher(pureKeyMapChanged* watcher, int priority /*= REG_PRIORITY_NORMAL*/)
{
    seqKeyMapChanged.Add(watcher, priority);
}

void CInput::RemoveKeyMapChangeWatcher(pureKeyMapChanged* watcher)
{
    seqKeyMapChanged.Remove(watcher);
}

void CInput::iCapture(IInputReceiver* p)
{
    VERIFY(p);

    // change focus
    if (!cbStack.empty())
    {
        cbStack.back()->IR_OnDeactivate();
#ifdef XR_PLATFORM_ANDROID
        ClearUiTouch();
#endif
    }
    cbStack.push_back(p);
    cbStack.back()->IR_OnActivate();

    // prepare for _new_ controller
    controllerState = {};
}

void CInput::iRelease(IInputReceiver* p)
{
    if (cbStack.empty())
        return;

    if (p == cbStack.back())
    {
        cbStack.back()->IR_OnDeactivate();
#ifdef XR_PLATFORM_ANDROID
        ClearUiTouch();
#endif
        cbStack.pop_back();
        if (!cbStack.empty())
            cbStack.back()->IR_OnActivate();
    }
    else
    {
        // we are not topmost receiver, so remove the nearest one
        for (size_t cnt = cbStack.size(); cnt > 0; --cnt)
            if (cbStack[cnt - 1] == p)
            {
                xr_vector<IInputReceiver*>::iterator it = cbStack.begin();
                std::advance(it, cnt - 1);
                cbStack.erase(it);
                break;
            }
    }
}

void CInput::OnAppActivate(void)
{
    if (CurrentIR())
        CurrentIR()->IR_OnActivate();

    mouseState.reset();
    keyboardState.reset();
    controllerState = {};
}

void CInput::OnAppDeactivate(void)
{
    if (CurrentIR())
        CurrentIR()->IR_OnDeactivate();

    mouseState.reset();
#ifdef XR_PLATFORM_ANDROID
    ClearUiTouch();
    SDL_FlushEvents(SDL_FINGERDOWN, SDL_FINGERMOTION);
#endif
    keyboardState.reset();
    controllerState = {};
}

void CInput::OnFrame(void)
{
    ZoneScoped;

    if (AltF4Pressed)
        return;

    stats.FrameStart();
    stats.FrameTime.Begin();

    if (Device.dwPrecacheFrame == 0 && !Device.IsAnselActive)
    {
        ControllerUpdate();
        KeyUpdate();
        MouseUpdate();
#ifdef XR_PLATFORM_ANDROID
        TouchUpdate();
#endif
    }

    stats.FrameTime.End();
    stats.FrameEnd();
}

IInputReceiver* CInput::CurrentIR()
{
    if (cbStack.size())
        return cbStack.back();

    return nullptr;
}

void CInput::ExclusiveMode(const bool exclusive)
{
    GrabInput(false);

    exclusiveInput = exclusive;

    GrabInput(true);
}

bool CInput::IsExclusiveMode() const
{
    return exclusiveInput;
}

void CInput::Feedback(FeedbackType type, float s1, float s2, float duration)
{
    const u16 s1_rumble = iFloor(u16(-1) * clampr(s1, 0.0f, 1.0f));
    const u16 s2_rumble = iFloor(u16(-1) * clampr(s2, 0.0f, 1.0f));
    const u32 duration_ms = duration < 0.f ? 0 : iFloor(duration * 1000.f);

    switch (type)
    {
    case FeedbackController:
    {
        if (controllerState.id != -1)
        {
            const auto controller = SDL_GameControllerFromInstanceID(controllerState.id);
            SDL_GameControllerRumble(controller, s1_rumble, s2_rumble, duration_ms);
        }
        break;
    }

    case FeedbackTriggers:
    {
        if (controllerState.id != -1)
        {
            const auto controller = SDL_GameControllerFromInstanceID(controllerState.id);
            SDL_GameControllerRumbleTriggers(controller, s1_rumble, s2_rumble, duration_ms);
        }
        break;
    }

    default: NODEFAULT;
    }
}
