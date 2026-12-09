#include "StdAfx.h"
#include "xrEngine/XR_IOConsole.h"
#include "entity_alive.h"
#include "game_sv_single.h"
#include "alife_simulator.h"
#include "alife_simulator_header.h"
#include "xrAICore/Navigation/level_graph.h"
#include "xrEngine/FDemoRecord.h"
#include "Level.h"
#include "xrEngine/xr_level_controller.h"
#include "game_cl_base.h"
#include "stalker_movement_manager_smart_cover.h"
#include "Inventory.h"
#include "xrServer.h"
#include "autosave_manager.h"
#include "xrScriptEngine/script_callback_ex.h"
#include "xrScriptEngine/script_space.hpp"

#include "Actor.h"
#include "HudItem.h"
#include "UIGameCustom.h"
#include "ui/UIDialogWnd.h"
#include "xrEngine/xr_input.h"
#include "xrEngine/xr_object.h"
#include "saved_game_wrapper.h"
#include "xrNetServer/NET_Messages.h"

#include "Include/xrRender/DebugRender.h"

#ifdef XR_PLATFORM_ANDROID
#include <SDL_system.h>
#include <cmath>
#include "Bolt.h"
#endif

#ifdef DEBUG
#include "ai/monsters/basemonster/base_monster.h"

// Lain: add
#include "level_debug.h"
#endif

#ifdef DEBUG
extern void try_change_current_entity();
extern void restore_actor();
#endif

namespace
{
#ifdef XR_PLATFORM_ANDROID
// Keep the radial state on the game thread. Android receives presentation only.
constexpr Uint32 AndroidPadWheelCommand = 0x8002;
bool padWheelOpen = false;
bool padRightNeedsNeutral = false;
int padWheelSector = -1;
int padWheelDevice = -1;
int padHeldKeys[XR_CONTROLLER_BUTTON_COUNT]{};
bool padViewPending = false;
u32 padViewPressedAt = 0;
int padViewDevice = -1;
bool padBoltPending = false;
u32 padBoltRequestedAt = 0;
int padBoltDevice = -1;
u16 padBoltActor = u16(-1);

bool OlrPadEnabled()
{
    return Core.Params && std::strstr(Core.Params, "-olr");
}

void ClosePadWheel(bool requireNeutral)
{
    if (padWheelOpen)
        SDL_AndroidSendMessage(AndroidPadWheelCommand, -2);
    padWheelOpen = false;
    padWheelSector = -1;
    padWheelDevice = -1;
    padRightNeedsNeutral = requireNeutral;
}

void UpdatePadWheel(const ControllerAxisState& state)
{
    int sector = -1;
    if (state.magnitude >= 0.28f)
    {
        constexpr float radToDeg = 57.295779513f;
        const float angle = std::atan2(state.y, state.x) * radToDeg;
        sector = static_cast<int>((angle + 90.f + 22.5f + 360.f) / 45.f) % 8;
    }
    if (sector != padWheelSector)
    {
        padWheelSector = sector;
        SDL_AndroidSendMessage(AndroidPadWheelCommand, sector);
    }
}

int OlrPadKey(int button)
{
    // These are the same key paths used by the existing touch overlay.
    switch (button)
    {
    case XR_CONTROLLER_BUTTON_A: return SDL_SCANCODE_SPACE;
    case XR_CONTROLLER_BUTTON_B: return SDL_SCANCODE_LCTRL;
    case XR_CONTROLLER_BUTTON_X: return SDL_SCANCODE_R;
    case XR_CONTROLLER_BUTTON_Y: return SDL_SCANCODE_F;
    case XR_CONTROLLER_BUTTON_RIGHTSHOULDER: return SDL_SCANCODE_6;
    case XR_CONTROLLER_BUTTON_LEFTSTICK: return SDL_SCANCODE_X;
    case XR_CONTROLLER_BUTTON_RIGHTSTICK: return SDL_SCANCODE_1;
    case XR_CONTROLLER_BUTTON_DPAD_UP: return SDL_SCANCODE_LEFTBRACKET;
    case XR_CONTROLLER_BUTTON_DPAD_DOWN: return SDL_SCANCODE_RIGHTBRACKET;
    case XR_CONTROLLER_BUTTON_DPAD_LEFT: return SDL_SCANCODE_L;
    case XR_CONTROLLER_BUTTON_DPAD_RIGHT:
    {
        const int primary = GetActionDik(kWPN_FIREMODE_NEXT, 0);
        if (primary != SDL_SCANCODE_UNKNOWN) return primary;
        return GetActionDik(kWPN_FIREMODE_NEXT, 1);
    }
    case XR_CONTROLLER_BUTTON_BACK: return SDL_SCANCODE_I;
    case XR_CONTROLLER_BUTTON_START: return SDL_SCANCODE_ESCAPE;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

bool IsPadButton(int key)
{
    return key > XR_CONTROLLER_BUTTON_INVALID && key < XR_CONTROLLER_BUTTON_MAX;
}
#endif

bool olrInputCallbacks = false;
u32 olrExtensionsFlags = 0;

class OlrInputScript
{
    DECLARE_SCRIPT_REGISTER_FUNCTION();
};

void OlrInputScript::script_register(lua_State* state)
{
    olrInputCallbacks = Core.Params && std::strstr(Core.Params, "-olr");
    if (!olrInputCallbacks)
        return;

    olrExtensionsFlags = 0;
    lua_pushcfunction(state, +[](lua_State* state) -> int
    {
        olrExtensionsFlags = static_cast<u32>(luaL_checkinteger(state, 1));
        return 0;
    });
    lua_setglobal(state, "set_extensions_flags");

    lua_pushcfunction(state, +[](lua_State* state) -> int
    {
        lua_pushinteger(state, olrExtensionsFlags);
        return 1;
    });
    lua_setglobal(state, "get_extensions_flags");
}

bool ActorInputCallbackEnabled(GameObject::ECallbackType callback)
{
    // OLR uses bits 0–4 for key press, release, hold, wheel, and mouse move.
    return !olrInputCallbacks || (olrExtensionsFlags & (1u << (callback - GameObject::eKeyPress)));
}
}

bool g_bDisableAllInput = false;
extern float g_fTimeFactor;

#define CURRENT_ENTITY() (game ? ((GameID() == eGameIDSingle) ? CurrentEntity() : CurrentControlEntity()) : NULL)

void CLevel::IR_OnMouseWheel(float x, float y)
{
    if (g_bDisableAllInput)
        return;

    /* avo: script callback */
    if (g_actor && ActorInputCallbackEnabled(GameObject::eMouseWheel))
    {
        g_actor->callback(GameObject::eMouseWheel)(y, x);
    }

    if (CurrentGameUI()->IR_UIOnMouseWheel(x, y))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnMouseWheel(x, y);
    }
}

void CLevel::IR_OnMousePress(int btn) {
#ifdef XR_PLATFORM_ANDROID
    if (padWheelOpen) ClosePadWheel(true);
#endif
    IR_OnKeyboardPress(btn);
}
void CLevel::IR_OnMouseRelease(int btn) { IR_OnKeyboardRelease(btn); }
void CLevel::IR_OnMouseHold(int btn) { IR_OnKeyboardHold(btn); }

#ifdef XR_PLATFORM_ANDROID
bool CLevel::IR_OnTouchPosition(float x, float y, bool motion)
{
    if (g_bDisableAllInput)
        return false;
    auto* ui = CurrentGameUI();
    return ui && ui->IR_UIOnTouchPosition(x, y, motion);
}
#endif

void CLevel::IR_OnMouseMove(int dx, int dy)
{
#ifdef XR_PLATFORM_ANDROID
    if (padWheelOpen) ClosePadWheel(true);
#endif
    if (g_bDisableAllInput)
        return;

    /* avo: script callback */
    if (g_actor && ActorInputCallbackEnabled(GameObject::eMouseMove))
    {
        g_actor->callback(GameObject::eMouseMove)(dx, dy);
    }

    if (CurrentGameUI()->IR_UIOnMouseMove(dx, dy))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnMouseMove(dx, dy);
    }
}

// Обработка нажатия клавиш
extern bool g_block_pause;

// Lain: added TEMP!!!
#ifdef DEBUG
extern float g_separate_factor;
extern float g_separate_radius;
#endif

#include "xrScriptEngine/script_engine.hpp"
#include "ai_space.h"

void CLevel::IR_OnKeyboardPress(int key)
{
#ifdef XR_PLATFORM_ANDROID
    if (padWheelOpen && (key == SDL_SCANCODE_ESCAPE || !pInput->IsCurrentInputTypeController())) ClosePadWheel(true);
#endif
    if (Device.dwPrecacheFrame)
        return;

    bool b_ui_exist = !!CurrentGameUI();

    EGameActions _curr = GetBindedAction(key);

    /* avo: script callback */
    if (!g_bDisableAllInput && g_actor && ActorInputCallbackEnabled(GameObject::eKeyPress))
    {
        g_actor->callback(GameObject::eKeyPress)(key);
    }

    if (_curr == kPAUSE)
    {
        if (Device.editor_mode())
            return;

        if (!g_block_pause && (IsGameTypeSingle() || IsDemoPlay()))
        {
#ifdef MASTER_GOLD
            pcstr reason = "li_pause_key";
#else
            pcstr reason = psActorFlags.test(AF_NO_CLIP) ? "li_pause_key_no_clip" : "li_pause_key";
#endif
            Device.Pause(!Device.Paused(), TRUE, TRUE, reason);
        }
        return;
    }

    if (_curr == kEDITOR)
    {
        Device.editor().SwitchToNextState();
        return;
    }

    if (g_bDisableAllInput)
        return;

    switch (_curr)
    {
    case kSCREENSHOT:
        GEnv.Render->Screenshot();
        return;

    case kCONSOLE:
        Console->Show();
        return;

    case kQUIT:
    {
        if (b_ui_exist && CurrentGameUI()->TopInputReceiver() && !Device.Paused())
        {
            if (CurrentGameUI()->IR_UIOnKeyboardPress(key))
                return; // special case for mp and main_menu
            CurrentGameUI()->TopInputReceiver()->HideDialog();
        }
        else
        {
            Console->Execute("main_menu");
        }
        return;
    }
    case kALIFE_CMD:
    {
        luabind::functor<void> functor;
        if (GEnv.ScriptEngine->functor("sim_combat.start_attack", functor))
            functor();
#ifndef MASTER_GOLD
        else
        {
            Log("! failed to get sim_combat.start_attack functor");
        }
#endif
        break;
    }
    } // switch (_curr)

    if (!bReady || !b_ui_exist)
        return;

    if (b_ui_exist && CurrentGameUI()->IR_UIOnKeyboardPress(key))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (game && game->OnKeyboardPress(GetBindedAction(key)))
        return;

    luabind::functor<bool> funct;
    if (GEnv.ScriptEngine->functor("level_input.on_key_press", funct))
    {
        if (funct(key, _curr))
            return;
    }

    if (_curr == kQUICK_SAVE && IsGameTypeSingle())
    {
        Console->Execute("save");
        return;
    }
    if (_curr == kQUICK_LOAD && IsGameTypeSingle())
    {
#ifdef DEBUG
        FS.get_path("$game_config$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
        FS.get_path("$game_scripts$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
        FS.rescan_pathes();
#endif // DEBUG
        string_path saved_game, command;
        strconcat(sizeof(saved_game), saved_game, Core.UserName, " - ", "quicksave");
        if (!CSavedGameWrapper::valid_saved_game(saved_game))
            return;

        strconcat(sizeof(command), command, "load ", saved_game);
        Console->Execute(command);
        return;
    }

#ifndef MASTER_GOLD
    switch (key)
    {
    case SDL_SCANCODE_F7:
    {
        if (GameID() != eGameIDSingle)
            return;
        FS.get_path("$game_config$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
        FS.get_path("$game_scripts$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
        FS.rescan_pathes();
        NET_Packet net_packet;
        net_packet.w_begin(M_RELOAD_GAME);
        Send(net_packet, net_flags(TRUE));
        return;
    }
    case SDL_SCANCODE_KP_5:
    {
        if (GameID() != eGameIDSingle)
        {
            Msg("For this game type Demo Record is disabled.");
            ///				return;
        };
        if (!pInput->iGetAsyncKeyState(SDL_SCANCODE_LSHIFT))
        {
            Console->Hide();
            Console->Execute("demo_record 1");
        }
    }
    break;

#ifdef DEBUG

    // Lain: added TEMP!!!
    case SDL_SCANCODE_UP:
    {
        g_separate_factor /= 0.9f;
        break;
    }
    case SDL_SCANCODE_DOWN:
    {
        g_separate_factor *= 0.9f;
        if (g_separate_factor < 0.1f)
        {
            g_separate_factor = 0.1f;
        }
        break;
    }
    case SDL_SCANCODE_LEFT:
    {
        g_separate_radius *= 0.9f;
        if (g_separate_radius < 0)
        {
            g_separate_radius = 0;
        }
        break;
    }
    case SDL_SCANCODE_RIGHT:
    {
        g_separate_radius /= 0.9f;
        break;
    }

    case SDL_SCANCODE_RETURN:
    {
        bDebug = !bDebug;
        return;
    }
    case SDL_SCANCODE_BACKSPACE:
        if (GameID() == eGameIDSingle)
            GEnv.DRender->NextSceneMode();
        // HW.Caps.SceneMode			= (HW.Caps.SceneMode+1)%3;
        return;

    case SDL_SCANCODE_F4:
    {
        if (pInput->iGetAsyncKeyState(SDL_SCANCODE_LALT))
            break;

        if (pInput->iGetAsyncKeyState(SDL_SCANCODE_RALT))
            break;

        bool bOk = false;
        u32 i = 0, j, n = Objects.o_count();
        if (pCurrentEntity)
            for (; i < n; ++i)
                if (Objects.o_get_by_iterator(i) == pCurrentEntity)
                    break;
        if (i < n)
        {
            j = i;
            bOk = false;
            for (++i; i < n; ++i)
            {
                CEntityAlive* tpEntityAlive = smart_cast<CEntityAlive*>(Objects.o_get_by_iterator(i));
                if (tpEntityAlive)
                {
                    bOk = true;
                    break;
                }
            }
            if (!bOk)
                for (i = 0; i < j; ++i)
                {
                    CEntityAlive* tpEntityAlive = smart_cast<CEntityAlive*>(Objects.o_get_by_iterator(i));
                    if (tpEntityAlive)
                    {
                        bOk = true;
                        break;
                    }
                }
            if (bOk)
            {
                IGameObject* tpObject = CurrentEntity();
                IGameObject* __I = Objects.o_get_by_iterator(i);
                IGameObject** I = &__I;

                SetEntity(*I);
                if (tpObject != *I)
                {
                    CActor* pActor = smart_cast<CActor*>(tpObject);
                    if (pActor)
                        pActor->inventory().Items_SetCurrentEntityHud(false);
                }
                if (tpObject)
                {
                    Engine.Sheduler.Unregister(tpObject);
                    Engine.Sheduler.Register(tpObject, TRUE);
                };
                Engine.Sheduler.Unregister(*I);
                Engine.Sheduler.Register(*I, TRUE);

                CActor* pActor = smart_cast<CActor*>(*I);
                if (pActor)
                {
                    pActor->inventory().Items_SetCurrentEntityHud(true);

                    CHudItem* pHudItem = smart_cast<CHudItem*>(pActor->inventory().ActiveItem());
                    if (pHudItem)
                    {
                        pHudItem->OnStateSwitch(pHudItem->GetState(), pHudItem->GetState());
                    }
                }
            }
        }
        return;
    }
    // Lain: added
    case SDL_SCANCODE_F5:
    {
        if (smart_cast<CBaseMonster*>(CurrentEntity()))
        {
            DBG().log_debug_info();
        }
        break;
    }

    case MOUSE_1:
    {
        if (GameID() != eGameIDSingle)
            break;

        if (pInput->iGetAsyncKeyState(SDL_SCANCODE_LALT))
        {
            if (smart_cast<CActor*>(CurrentEntity()))
                try_change_current_entity();
            else
                restore_actor();
            return;
        }
        break;
    }

#endif
    } // switch (key)
#endif // MASTER_GOLD

    if (g_consoleBindCmds.execute(key))
        return;

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnKeyboardPress(GetBindedAction(key));
    }

#ifdef _DEBUG
    IGameObject* obj = Level().Objects.FindObjectByName("monster");
    if (obj)
    {
        CBaseMonster* monster = smart_cast<CBaseMonster*>(obj);
        if (monster)
            monster->debug_on_key(key);
    }
#endif
}

void CLevel::IR_OnKeyboardRelease(int key)
{
    if (!bReady || g_bDisableAllInput)
        return;

    /* avo: script callback */
    if (g_actor && ActorInputCallbackEnabled(GameObject::eKeyRelease))
    {
        g_actor->callback(GameObject::eKeyRelease)(key);
    }

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnKeyboardRelease(key))
        return;
    if (game && game->OnKeyboardRelease(GetBindedAction(key)))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnKeyboardRelease(GetBindedAction(key));
    }
}

void CLevel::IR_OnKeyboardHold(int key)
{
    if (g_bDisableAllInput)
        return;

    /* avo: script callback */
    if (g_actor && ActorInputCallbackEnabled(GameObject::eKeyHold))
    {
        g_actor->callback(GameObject::eKeyHold)(key);
    }

#ifdef DEBUG
    // Lain: added
    if (key == SDL_SCANCODE_UP)
    {
        static u32 time = Device.dwTimeGlobal;
        if (Device.dwTimeGlobal - time > 20)
        {
            if (smart_cast<CBaseMonster*>(CurrentEntity()))
            {
                DBG().debug_info_up();
                time = Device.dwTimeGlobal;
            }
        }
    }
    else if (key == SDL_SCANCODE_DOWN)
    {
        static u32 time = Device.dwTimeGlobal;
        if (Device.dwTimeGlobal - time > 20)
        {
            if (smart_cast<CBaseMonster*>(CurrentEntity()))
            {
                DBG().debug_info_down();
                time = Device.dwTimeGlobal;
            }
        }
    }

#endif // DEBUG

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnKeyboardHold(key))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnKeyboardHold(GetBindedAction(key));
    }
}

void CLevel::IR_OnTextInput(pcstr text)
{
    if (!bReady || g_bDisableAllInput)
        return;

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnTextInput(text))
        return;

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnTextInput(text);
    }
}

#ifdef XR_PLATFORM_ANDROID
void CLevel::UpdateOlrGamepad()
{
    if (!padBoltPending) return;
    if (!pInput || !pInput->IsCurrentInputTypeController()
        || pInput->iGetAsyncControllerState().id != padBoltDevice
        || !g_actor || g_actor->ID() != padBoltActor || !g_actor->g_Alive()
        || !bReady || Device.Paused() || g_bDisableAllInput || !CurrentGameUI()
        || CurrentGameUI()->TopInputReceiver() || Device.dwTimeContinual - padBoltRequestedAt > 3000u)
    {
        padBoltPending = false;
        return;
    }

    auto* bolt = smart_cast<CBolt*>(g_actor->inventory().ActiveItem());
    if (!bolt || bolt->GetState() != CHudItem::eIdle || bolt->IsPending())
        return;
    // A bolt's normal fire action starts the standard fixed-power throw.
    // Never send a fire command to an item of any other type.
    padBoltPending = false;
    if (GetBindedAction(MOUSE_1) == kWPN_FIRE)
    {
        IR_OnKeyboardPress(MOUSE_1);
        IR_OnKeyboardRelease(MOUSE_1);
    }
    else
    {
        g_actor->IR_OnKeyboardPress(kWPN_FIRE);
        g_actor->IR_OnKeyboardRelease(kWPN_FIRE);
    }
}
#endif

void CLevel::IR_OnControllerPress(int key, const ControllerAxisState& state)
{
#ifdef XR_PLATFORM_ANDROID
    if (OlrPadEnabled())
    {
        const bool playing = bReady && !g_bDisableAllInput && !Device.Paused()
            && CurrentGameUI() && !CurrentGameUI()->TopInputReceiver() && g_actor && g_actor->g_Alive();
        if (!playing && padWheelOpen)
            ClosePadWheel(true);
        if (key == XR_CONTROLLER_BUTTON_RIGHTSHOULDER && playing)
        {
            if (padWheelOpen) ClosePadWheel(true);
            // Slot 6 is the bolt slot in the existing OLR radial selector.
            auto* bolt = smart_cast<CBolt*>(g_actor->inventory().ItemFromSlot(6));
            if (bolt)
            {
                padBoltPending = true;
                padBoltRequestedAt = Device.dwTimeContinual;
                padBoltDevice = pInput->iGetAsyncControllerState().id;
                padBoltActor = g_actor->ID();
                if (g_actor->inventory().ActiveItem() != bolt)
                {
                    IR_OnKeyboardPress(SDL_SCANCODE_6);
                    IR_OnKeyboardRelease(SDL_SCANCODE_6);
                }
                UpdateOlrGamepad();
            }
            return;
        }
        if (key == XR_CONTROLLER_BUTTON_DPAD_RIGHT && playing && OlrPadKey(key) == SDL_SCANCODE_UNKNOWN)
        {
            // Old OLR user.ltx files may not bind fire mode to a keyboard key.
            g_actor->IR_OnKeyboardPress(kWPN_FIREMODE_NEXT);
            g_actor->IR_OnKeyboardRelease(kWPN_FIREMODE_NEXT);
            return;
        }
        if (playing && (key == XR_CONTROLLER_BUTTON_LEFTSHOULDER || key == XR_CONTROLLER_BUTTON_BACK
            || key == XR_CONTROLLER_BUTTON_START || key == XR_CONTROLLER_BUTTON_RIGHTSTICK
            || key == XR_CONTROLLER_AXIS_TRIGGER_RIGHT))
            padBoltPending = false;
        if (key == XR_CONTROLLER_BUTTON_BACK && playing)
        {
            if (padWheelOpen) ClosePadWheel(true);
            padViewPending = true;
            padViewPressedAt = Device.dwTimeContinual;
            padViewDevice = pInput->iGetAsyncControllerState().id;
            return;
        }
        if (key == XR_CONTROLLER_BUTTON_LEFTSHOULDER && playing)
        {
            padWheelOpen = true;
            padWheelSector = -1;
            padWheelDevice = pInput->iGetAsyncControllerState().id;
            SDL_AndroidSendMessage(AndroidPadWheelCommand, -1);
            UpdatePadWheel(pInput->iGetAsyncControllerState().axis.right);
            return;
        }
        if (key == XR_CONTROLLER_AXIS_RIGHT && (padWheelOpen || padRightNeedsNeutral))
        {
            if (padWheelOpen) UpdatePadWheel(state);
            else if (state.magnitude < 0.15f) padRightNeedsNeutral = false;
            return;
        }
        if (IsPadButton(key) && (playing || key == XR_CONTROLLER_BUTTON_START || key == XR_CONTROLLER_BUTTON_BACK))
        {
            const int mapped = OlrPadKey(key);
            if (mapped != SDL_SCANCODE_UNKNOWN)
            {
                if (padWheelOpen && (key == XR_CONTROLLER_BUTTON_START || key == XR_CONTROLLER_BUTTON_BACK))
                    ClosePadWheel(true);
                padHeldKeys[key - XR_CONTROLLER_BUTTON_INVALID - 1] = mapped;
                IR_OnKeyboardPress(mapped);
                return;
            }
        }
    }
#endif
    if (g_bDisableAllInput)
        return;

    if (key > XR_CONTROLLER_BUTTON_INVALID && key < XR_CONTROLLER_BUTTON_MAX)
    {
        IR_OnKeyboardPress(key);
        return;
    }

    /* avo: script callback */
    if (g_actor)
    {
        g_actor->callback(GameObject::eControllerPress)(key, state);
    }

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnControllerPress(key, state))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnControllerPress(GetBindedAction(key), state);
    }

}

void CLevel::IR_OnControllerRelease(int key, const ControllerAxisState& state)
{
#ifdef XR_PLATFORM_ANDROID
    if (OlrPadEnabled())
    {
        if (key == XR_CONTROLLER_BUTTON_RIGHTSHOULDER && !padHeldKeys[key - XR_CONTROLLER_BUTTON_INVALID - 1]
            && (!CurrentGameUI() || !CurrentGameUI()->TopInputReceiver()))
            return;
        if (key == XR_CONTROLLER_BUTTON_DPAD_RIGHT && OlrPadKey(key) == SDL_SCANCODE_UNKNOWN
            && (!CurrentGameUI() || !CurrentGameUI()->TopInputReceiver()))
            return;
        if (key == XR_CONTROLLER_BUTTON_BACK && padViewPending)
        {
            padViewPending = false;
            if (padViewDevice == pInput->iGetAsyncControllerState().id && bReady && !g_bDisableAllInput
                && !Device.Paused() && CurrentGameUI() && !CurrentGameUI()->TopInputReceiver())
            {
                IR_OnKeyboardPress(SDL_SCANCODE_I);
                IR_OnKeyboardRelease(SDL_SCANCODE_I);
            }
            return;
        }
        if (key == XR_CONTROLLER_BUTTON_LEFTSHOULDER && padWheelOpen)
        {
            const int sector = padWheelSector;
            const bool confirm = bReady && !g_bDisableAllInput && !Device.Paused()
                && CurrentGameUI() && !CurrentGameUI()->TopInputReceiver()
                && g_actor && g_actor->g_Alive()
                && padWheelDevice == pInput->iGetAsyncControllerState().id;
            ClosePadWheel(pInput->iGetAsyncControllerState().axis.right.magnitude >= 0.15f);
            constexpr int keys[] = {SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3,
                SDL_SCANCODE_4, SDL_SCANCODE_5, SDL_SCANCODE_6,
                SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET};
            if (confirm && sector >= 0 && sector < 8)
            {
                IR_OnKeyboardPress(keys[sector]);
                IR_OnKeyboardRelease(keys[sector]);
            }
            return;
        }
        if (key == XR_CONTROLLER_AXIS_RIGHT && (padWheelOpen || padRightNeedsNeutral))
        {
            padRightNeedsNeutral = false;
            if (padWheelOpen) UpdatePadWheel(state);
            return;
        }
        if (IsPadButton(key))
        {
            int& mapped = padHeldKeys[key - XR_CONTROLLER_BUTTON_INVALID - 1];
            if (mapped)
            {
                const int released = mapped;
                mapped = 0;
                IR_OnKeyboardRelease(released);
                return;
            }
        }
    }
#endif
    if (g_bDisableAllInput)
        return;

    if (key > XR_CONTROLLER_BUTTON_INVALID && key < XR_CONTROLLER_BUTTON_MAX)
    {
        IR_OnKeyboardRelease(key);
        return;
    }

    /* avo: script callback */
    if (g_actor)
    {
        g_actor->callback(GameObject::eControllerRelease)(key, state);
    }

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnControllerRelease(key, state))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnControllerRelease(GetBindedAction(key), state);
    }
}

void CLevel::IR_OnControllerHold(int key, const ControllerAxisState& state)
{
#ifdef XR_PLATFORM_ANDROID
    if (OlrPadEnabled())
    {
        if (padWheelOpen && (g_bDisableAllInput || Device.Paused() || !CurrentGameUI()
            || CurrentGameUI()->TopInputReceiver() || !g_actor || !g_actor->g_Alive()
            || padWheelDevice != pInput->iGetAsyncControllerState().id))
            ClosePadWheel(true);
        if ((key == XR_CONTROLLER_BUTTON_RIGHTSHOULDER
            || (key == XR_CONTROLLER_BUTTON_DPAD_RIGHT && OlrPadKey(key) == SDL_SCANCODE_UNKNOWN))
            && (!CurrentGameUI() || !CurrentGameUI()->TopInputReceiver()))
            return;
        if (key == XR_CONTROLLER_BUTTON_BACK && padViewPending)
        {
            if (g_bDisableAllInput || Device.Paused() || !CurrentGameUI() || CurrentGameUI()->TopInputReceiver()
                || padViewDevice != pInput->iGetAsyncControllerState().id)
                padViewPending = false;
            else if (Device.dwTimeContinual - padViewPressedAt >= 500u)
            {
                padViewPending = false;
                IR_OnKeyboardPress(SDL_SCANCODE_P);
                IR_OnKeyboardRelease(SDL_SCANCODE_P);
            }
            return;
        }
        if (key == XR_CONTROLLER_BUTTON_LEFTSHOULDER && padWheelOpen)
            return;
        if (key == XR_CONTROLLER_AXIS_RIGHT && (padWheelOpen || padRightNeedsNeutral))
        {
            if (padWheelOpen) UpdatePadWheel(state);
            else if (state.magnitude < 0.15f) padRightNeedsNeutral = false;
            return;
        }
        if (IsPadButton(key))
        {
            const int mapped = padHeldKeys[key - XR_CONTROLLER_BUTTON_INVALID - 1];
            if (mapped)
            {
                IR_OnKeyboardHold(mapped);
                return;
            }
        }
    }
#endif
    if (g_bDisableAllInput)
        return;

    if (key > XR_CONTROLLER_BUTTON_INVALID && key < XR_CONTROLLER_BUTTON_MAX)
    {
        IR_OnKeyboardHold(key);
        return;
    }

    /* avo: script callback */
    if (g_actor)
    {
        g_actor->callback(GameObject::eControllerHold)(key, state);
    }

    if (CurrentGameUI() && CurrentGameUI()->IR_UIOnControllerHold(key, state))
        return;

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnControllerHold(GetBindedAction(key), state);
    }
}

void CLevel::IR_OnControllerAttitudeChange(Fvector change)
{
#ifdef XR_PLATFORM_ANDROID
    if (padWheelOpen) return;
#endif
    if (g_bDisableAllInput)
        return;

    if (g_actor)
    {
        g_actor->callback(GameObject::eControllerAttitudeChange)(change);
    }

#ifndef MASTER_GOLD
    if (!psActorFlags.test(AF_NO_CLIP))
#endif
    {
        if (Device.Paused() && !IsDemoPlay())
            return;
    }

    if (CURRENT_ENTITY())
    {
        IInputReceiver* IR = smart_cast<IInputReceiver*>(smart_cast<CGameObject*>(CURRENT_ENTITY()));
        if (IR)
            IR->IR_OnControllerAttitudeChange(change);
    }
}

void CLevel::IR_OnActivate()
{
    if (CUIGameCustom* ui = CurrentGameUI())
        ui->MarkForemost(true);

    if (!pInput)
        return;

    for (int i = 0; i < CInput::COUNT_KB_BUTTONS; i++)
    {
        if (IR_GetKeyState(i))
        {
            EGameActions action = GetBindedAction(i);
            switch (action)
            {
            case kFWD:
            case kBACK:
            case kL_STRAFE:
            case kR_STRAFE:
            case kLEFT:
            case kRIGHT:
            case kUP:
            case kDOWN:
            case kCROUCH:
            case kACCEL:
            case kL_LOOKOUT:
            case kR_LOOKOUT:
            case kWPN_FIRE:
                IR_OnKeyboardPress(i);
                break;
            };
        };
    }
}

void CLevel::IR_OnDeactivate()
{
#ifdef XR_PLATFORM_ANDROID
    ClosePadWheel(false);
    padViewPending = false;
    padBoltPending = false;
    for (int& mapped : padHeldKeys) mapped = 0;
#endif
    if (CUIGameCustom* ui = CurrentGameUI())
        ui->MarkForemost(false);
}
