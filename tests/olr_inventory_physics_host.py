"""Exercise production inventory save/load and PHLoadState on Linux.
Stub the shell and encode its documented 36-byte header and 8-byte states.
The sentinel represents the first derived-class field after the physics block.
"""
from pathlib import Path
import tempfile
import subprocess

game = Path(__file__).resolve().parents[1] / 'engine/src/xrGame'


def method(file, name):
    data = (game / file).read_text(encoding='utf-8-sig')
    start = data.index('void ' + name + '(')
    return data[start:data.index('\n}', start) + 2] + '\n'


code = r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
using u8=uint8_t; using u16=uint16_t; using u64=uint64_t;
#define CHECK_OR_EXIT(x,msg) do { if(!(x)) throw msg; } while(0)
#define VERIFY assert
constexpr bool ShadowOfChernobylMode=false;
constexpr int eItemPlaceSlot=1;
struct Fvector {
    float x,y,z;
    bool similar(Fvector v) {return x==v.x && y==v.y && z==v.z;}
};
struct Bytes {
    std::vector<u8> b;
    int p=0;
    int elapsed(){return int(b.size())-p;}
    template<class T> void put(T v){
        auto* ptr=reinterpret_cast<const u8*>(&v);
        b.insert(b.end(),ptr,ptr+sizeof(v));
    }
    template<class T> T get(){
        assert(elapsed()>=int(sizeof(T)));
        T v; memcpy(&v,b.data()+p,sizeof(T)); p+=sizeof(T); return v;
    }
    void w_u8(u8 v){put(v);}
    void w_u16(u16 v){put(v);}
    void w_float(float v){put(v);}
    u8 r_u8(){return get<u8>();}
    u16 r_u16(){return get<u16>();}
    u64 r_u64(){return get<u64>();}
    float r_float(){return get<float>();}
    Fvector r_vec3(){return get<Fvector>();}
};
using IReader=Bytes; using NET_Packet=Bytes;
struct SPHNetState {
    void net_Load(Bytes& p,Fvector,Fvector){assert(p.r_u64()==42);}
};
struct IKinematics {
    IKinematics* dcast_PKinematics(){return this;}
    void LL_SetBonesVisible(u64 v){assert(v==123);}
    void LL_SetBoneRoot(u16 v){assert(v==7);}
};
struct CPhysicsShellHolder {
    IKinematics k;
    bool skeleton=true, parent=false, missing=false, nullsync=false;
    int count=0, applied=0;
    bool H_Parent(){return parent;}
    IKinematics* Visual(){return skeleton?&k:nullptr;}
    void set_State(SPHNetState){++applied;}
    void setup_physic_shell(){}
    void Disable(){}
    CPhysicsShellHolder* PPhysicsShell(){return missing?nullptr:this;}
    u16 PHGetSyncItemsNumber(){return count;}
    CPhysicsShellHolder* PHGetSyncItem(u16 i){assert(i<count);return nullsync?nullptr:this;}
    void PHSaveState(Bytes& p){
        p.put(u64(123)); p.put(u16(7));
        p.put(Fvector{0,0,0}); p.put(Fvector{1,1,1}); p.put(u16(count));
        for(int i=0;i<count;++i)p.put(u64(42));
    }
    void PHLoadState(IReader&);
};
struct CInventoryItem: CPhysicsShellHolder {
    CPhysicsShellHolder& object(){return *this;}
    struct { u16 value=0,base_slot_id=0,slot_id=0,type=0; } m_ItemCurrPlace;
    float m_fCondition=.75f;
    void save(NET_Packet&);
    void load(IReader&);
};
"""
code += method('inventory_item.cpp', 'CInventoryItem::save')
code += method('inventory_item.cpp', 'CInventoryItem::load')
code += method('PhysicsShellHolder.cpp', 'CPhysicsShellHolder::PHLoadState')
code += r"""
int main(){
    for(bool parent:{true,false}) for(bool skeleton:{true,false}) for(int count:{0,1,2,255}){
        CInventoryItem a,b;
        a.parent=parent; b.skeleton=skeleton; a.count=b.count=count;
        Bytes p; a.save(p); p.w_u16(0xbeef);
        b.load(p);
        assert(p.r_u16()==0xbeef && !p.elapsed() && b.applied==(parent?0:count));
    }
    CInventoryItem src;
    src.count=1;
    Bytes ref; src.save(ref);
    assert(ref.b.size()==7+36+8);
    for(int i=7;i<51;++i){
        Bytes p=ref; p.b.resize(i);
        CInventoryItem dest; dest.count=1;
        try {dest.load(p); assert(false);} catch(const char*){}
        assert(!dest.applied);
    }
    for(int i=0;i<3;++i){
        Bytes p=ref; CInventoryItem dest;
        dest.count=i!=0; dest.missing=i==1; dest.nullsync=i==2;
        try {dest.load(p); assert(false);} catch(const char*){}
        assert(!dest.applied);
    }
    src.count=256; Bytes p;
    try {src.save(p); assert(false);} catch(const char*){}
    puts("PASS inventory physics, 16 round trips, 44 truncations, 4 shell/count errors");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp, 'test.cpp').write_text(code)
    subprocess.run(['g++', '-std=c++17', '-O1', '-no-pie', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', 'test.cpp', '-o', 'test'], cwd=tmp, check=True)
    subprocess.run(['./test'], cwd=tmp, check=True)
