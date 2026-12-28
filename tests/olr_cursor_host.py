"""Replay synthetic SDL events through the actual Android CInput methods.
No device, real SDL queue, OS mouse, or rendering required.
"""
import subprocess,tempfile
from pathlib import Path
source = Path(__file__).resolve().parents[1]/'engine/src'
s=(source/'xrEngine/xr_input.cpp').read_text()
body=s[s.index('namespace\n{\nstruct DialogCursor'):s.index('void CInput::KeyUpdate()')]
h=(source/'xrGame/UIDialogHolder.cpp').read_text()
holder=h[h.index('void CDialogHolder::MarkForemost'):h.index('void CDialogHolder::UpdateCursorVisibility')]
code=r'''
#include <cassert>
#include <algorithm>
#include <optional>
#include <cmath>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <vector>
#include <iostream>
#define XR_PLATFORM_ANDROID
#define ZoneScoped
using Uint32=uint32_t; using SDL_TouchID=long long; using SDL_FingerID=long long;
struct Fvector2 { float x,y; };
struct SDL_Rect { int x,y,w,h; };
struct {
    SDL_Rect m_rcWindowClient{0,0,2400,1080};
    SDL_Rect GetWindowPresentationRect(){ return {240,0,1920,1080}; }
} Device;
enum { SDL_MOUSEMOTION=1, SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP, SDL_MOUSEWHEEL,
       SDL_FINGERDOWN, SDL_FINGERUP, SDL_FINGERMOTION, SDL_GETEVENT, KeyboardMouse };
enum { MOUSE_1=1, MOUSE_2, MOUSE_3, MOUSE_4, MOUSE_5, MOUSE_COUNT=5, COUNT_MOUSE_BUTTONS=5 };
constexpr int SDL_TRUE=1, SDL_FALSE=0,SDL_QUERY=-1,SDL_ENABLE=1,SDL_DISABLE=0;
constexpr int SDL_MOUSE_TOUCHID=-1,SDL_TOUCH_MOUSEID=-1;
constexpr int MAX_MOUSE_EVENTS=32;
struct SDL_Event {
    int type{};
    struct {int x,y,xrel,yrel,which;} motion{};
    struct {int button,x,y,which;} button{};
    struct {int x,y;float preciseX,preciseY;} wheel{};
    struct {int type;Uint32 timestamp;SDL_TouchID touchId;SDL_FingerID fingerId;float x,y;} tfinger{};
};
int relative=1,visible=1;
int SDL_GetRelativeMouseMode(){return relative;}
void SDL_SetRelativeMouseMode(int v){relative=v;}
int SDL_ShowCursor(int v){if(v!=-1)visible=v;return visible;}
bool fis_zero(float v){return v==0;}
Uint32 now=1000;
Uint32 SDL_GetTicks(){return now;}
void SDL_PumpEvents(){}
std::vector<SDL_Event> events;
int SDL_PeepEvents(SDL_Event* dst,int n,int,int,int){
    assert(int(events.size())<=n);int count=events.size();
    std::copy(events.begin(),events.end(),dst);events.clear();return count;
}
struct IInputReceiver {
    bool enabled=true;
    int down=0,up=0,hold=0,right=0,ru=0,wheel=0,camera=0;
    float x=0,y=0;
    void (*onclick)()=nullptr;
    bool IR_OnTouchPosition(float a,float b,bool){x=a;y=b;return enabled;}
    void IR_OnMousePress(int k){if(k==1)++down;else ++right;if(onclick)onclick();}
    void IR_OnMouseRelease(int k){if(k==1)++up;else ++ru;}
    void IR_OnMouseHold(int){++hold;}
    void IR_OnMouseWheel(float,float){++wheel;}
    void IR_OnMouseMove(int,int){++camera;}
} ir;
struct CInput {
    std::bitset<5> mouseState;
    int mouseAxisState[4]{};
    std::optional<std::pair<SDL_TouchID,SDL_FingerID>> uiFinger;
    IInputReceiver* uiTouchReceiver=nullptr;
    bool uiTouchMoved=false,uiTouchContextClick=false;
    float uiTouchStartX{},uiTouchStartY{};
    IInputReceiver* CurrentIR(){return &ir;}
    void ClearUiTouch();void MouseUpdate();void TouchUpdate();void SetCurrentInputType(int){}
} input;
#ifdef XR_PLATFORM_ANDROID
''' + body + r'''
struct { const char* Params; } Core;
CInput* pInput=&input;
IInputReceiver* g_pGameLevel=&ir;
IInputReceiver& Level(){return ir;}
struct Dialog {bool needs=true;bool NeedCursor(){return needs;}};
struct Cursor {void SetTouchPosition(float,float){} void Show(){}} cursor;
Cursor& GetUICursor(){return cursor;}
struct CDialogHolder {
    bool m_is_foremost=false,game=false;
    Dialog* top=nullptr;
    bool UseIndicators(){return game;}
    Dialog* TopInputReceiver(){return top;}
    void MarkForemost(bool);
    void SyncAndroidCursor();
};
''' + holder + r'''
CDialogHolder menu,game;
Dialog mainWindow,modal,inventory;
void finger(int type,int id=1,float x=.5f,float y=.5f,int dev=1) {
    SDL_Event e{};e.tfinger={type,now,dev,id,x,y};events.push_back(e);input.TouchUpdate();now+=5;
}
void mouse(int type,int x,int which=0) {
    SDL_Event e{};e.type=type;e.motion={x,270,4,3,which};e.button={1,x,270,which};
    e.wheel.preciseY=1;events.push_back(e);input.MouseUpdate();
}
int main(int argc,char**){
    Core.Params=argc>1?"-olr":"-olr -olr_dialog_cursor";
    menu.top=&mainWindow;menu.MarkForemost(true);
    if(argc>1) {
        assert(!AndroidDialogCursorActive());
        finger(SDL_FINGERDOWN,1,.3f);finger(SDL_FINGERUP,1,.3f);
        assert(ir.down==1 && ir.up==1 && std::abs(ir.x-.25f)<.001f && relative);
        std::cout<<"PASS direct\n";return 0;
    }
    assert(AndroidDialogCursorActive() && !relative && !visible);
    mouse(SDL_MOUSEMOTION,720);assert(ir.x==.25f && ir.y==.25f && !ir.camera);
    mouse(SDL_MOUSEBUTTONDOWN,1680);mouse(SDL_MOUSEBUTTONUP,1680);
    assert(ir.x==.75f && ir.down==1 && ir.up==1);
    mouse(SDL_MOUSEWHEEL,720);assert(ir.wheel==1);
    mouse(SDL_MOUSEBUTTONDOWN,720,SDL_TOUCH_MOUSEID);
    finger(SDL_FINGERDOWN,1,.5f,.5f,SDL_MOUSE_TOUCHID); assert(ir.down==1);
    finger(SDL_FINGERDOWN);finger(SDL_FINGERUP);assert(ir.down==2 && ir.up==2);
    finger(SDL_FINGERDOWN);finger(SDL_FINGERMOTION,1,.58f);finger(SDL_FINGERUP);
    assert(std::abs(ir.x-.85f)<.001f && ir.down==2);
    finger(SDL_FINGERDOWN);now+=360;input.TouchUpdate();input.TouchUpdate();
    finger(SDL_FINGERMOTION,1,.6f);finger(SDL_FINGERUP);
    assert(ir.down==3 && ir.hold==1 && ir.up==3);
    finger(SDL_FINGERDOWN);finger(SDL_FINGERDOWN,2);finger(SDL_FINGERUP,2);finger(SDL_FINGERUP);
    assert(ir.right==1 && ir.ru==1 && ir.down==3);
    finger(SDL_FINGERDOWN);finger(SDL_FINGERDOWN,2);finger(SDL_FINGERMOTION,2,.5f,.6f);
    finger(SDL_FINGERUP);finger(SDL_FINGERUP,2);assert(ir.wheel==2 && ir.right==1 && ir.down==3);
    ir.onclick=[](){menu.top=&modal;menu.SyncAndroidCursor();};
    finger(SDL_FINGERDOWN);finger(SDL_FINGERUP);assert(ir.down==4 && ir.up==3);
    ir.onclick=nullptr;
    mouse(SDL_MOUSEBUTTONDOWN,720);menu.top=&mainWindow;menu.SyncAndroidCursor();
    mouse(SDL_MOUSEBUTTONUP,720);assert(ir.down==5 && ir.up==3);
    ir.enabled=false;mouse(SDL_MOUSEMOTION,720);assert(!ir.camera);ir.enabled=true;
    menu.MarkForemost(false);game.game=true;game.top=&inventory;game.SyncAndroidCursor();
    menu.SyncAndroidCursor();assert(AndroidDialogCursorActive());
    inventory.needs=false;game.SyncAndroidCursor();
    assert(!AndroidDialogCursorActive() && relative && visible);
    mouse(SDL_MOUSEMOTION,720);assert(ir.camera==1);
    std::cout<<"PASS cursor, nested ownership, viewport, taps, drag, hold, scroll, camera\n";
}
'''
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,'events.cpp').write_text(code)
    subprocess.run(['g++','-std=c++17','events.cpp','-o','events.exe'],cwd=tmp,check=True)
    for args in [[],['direct']]:
        subprocess.run([str(Path(tmp,'events.exe')),*args],cwd=tmp,check=True)
