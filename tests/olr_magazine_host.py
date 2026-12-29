"""Linux. Arguments: effective.ltx, class_registrator.script, decoded v7 saves.
Exercise production WGL client callbacks and NET_Packet. Mock the base weapon,
mode switch, settings and IReader. No game resources are in this test.
"""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

from olr_packet_host import packet_source, part, src

def records(raw):
    pos = 0
    while True:
        tag, size = struct.unpack_from("<II", raw, pos)
        pos += 8
        if tag == 2:
            break
        pos += size
    count, = struct.unpack_from("<I", raw, pos)
    pos += 4
    for _ in range(count):
        n, = struct.unpack_from("<H", raw, pos)
        pos += 2
        section, _, fields = raw[pos+2:pos+n].split(b"\0", 2)
        pos += n
        nu, = struct.unpack_from("<H", raw, pos)
        pos += 2
        size, = struct.unpack_from("<H", fields, 42)
        yield section, fields[44:44+size], raw[pos+2:pos+nu]
        pos += nu

callbacks = part("xrGame/WeaponMagazinedWGrenade.cpp", "void CWeaponMagazinedWGrenade::save(",
                 "void CWeaponMagazinedWGrenade::net_Export(")
code = packet_source + r"""
template<class T> void save_data(const T& v, NET_Packet& p) {p.w(&v,sizeof(T));}
void load_data(bool& b,IReader& r) {assert(r.elapsed()>0);b=*r.pointer()!=0;r.advance(1);}
struct CCartridge {void Load(pcstr,u8) {}};
struct inherited {
    static void save(NET_Packet&) {}
    static void load(IReader&) {}
};
struct CWeaponMagazinedWGrenade {
    bool m_bGrenadeMode=false,bound=false;
    u8 m_ammoType2=0;
    std::vector<CCartridge> m_magazine2;
    std::vector<std::string> m_ammoTypes2={"bullet","grenade"};
    bool GetScriptBinderObject() const {return bound;}
    void SwitchMode(){m_bGrenadeMode=!m_bGrenadeMode;}
    void save(NET_Packet&);
    void load(IReader&);
};
""" + callbacks + r"""
void check(const u8* data, unsigned len, unsigned count, bool bound=false) {
    IReader r{data,len};
    CWeaponMagazinedWGrenade weapon;
    weapon.bound=bound;
    weapon.load(r);
    assert(weapon.m_bGrenadeMode==bool(*data));
    assert(weapon.m_magazine2.size()==count && r.elapsed()==(bound?4:0));
    if(bound)assert(r.r_u32()==0x78563412);
    NET_Packet out;
    weapon.save(out);
    assert(out.B.count==5 && !memcmp(out.B.data,data,5));
}
int main(int argc,char** argv) {
    for(unsigned mode : {0,1}) for(unsigned count : {0,1,30,255,65535}){
        NET_Packet p;
        p.w_u8(mode);p.w_u32(count);
        check(p.B.data,5,count);
        p.w_u32(0);
        check(p.B.data,9,count);
        u32 sentinel=0x78563412;
        p.w_seek(5,&sentinel,4);
        check(p.B.data,9,count,true);
    }
    for (unsigned i=0;i<3;++i){
        NET_Packet p;p.w_u8(0);p.w_u32(i==0?65536:1);
        if(i==1)p.w_u32(1);
        IReader r{p.B.data,p.B.count};
        CWeaponMagazinedWGrenade w;
        if(i==2)w.m_ammoType2=2;
        bool rejected=false;
        try {w.load(r);} catch(const char*) {rejected=true;}
        assert(rejected && w.m_magazine2.empty());
    }
    unsigned n=0;
    std::ifstream input(argv[1],std::ios::binary);
    u8 bytes[9];
    while(input.read((char*)bytes,9)){
        u32 count;
        memcpy(&count,bytes+1,4);
        check(bytes,9,count);++n;
    }
    std::cout<<"PASS WGL compact/wide/binder/invalid, legacy samples="<<n<<"\n";
}
"""
config, registry, *paths = map(Path,sys.argv[1:])
classes = set(re.findall(rb'"se_item\.se_weapon_magazined_w_gl"\s*,\s*"(\w+)"',registry.read_bytes()))
mapping = {}
for name,body in re.findall(rb"\[([^\]\n]+)\]([^\[]*)",config.read_bytes().replace(b"\r",b"")):
    settings = dict(line.split(b"=",1) for line in body.splitlines() if b"=" in line)
    if settings.get(b"class") in classes:
        mapping[name]=settings
samples = bytearray()
sizes = {}
for path in paths:
    for key,client,update in records(path.read_bytes()):
        if key not in mapping:
            continue
        sizes[len(client)] = sizes.get(len(client),0)+1
        if len(client)==38 and client[7]==0 and not mapping[key].get(b"script_binding"):
            assert client[-9] in (0,1) and client[-4:]==bytes(4), (key,client[-9:].hex())
            samples.extend(client[-9:])
print("WGL client sizes",sizes)
if paths:
    assert samples
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    (root/"samples").write_bytes(samples)
    (root/"host.cpp").write_text(code)
    subprocess.run(["g++","-std=c++17","-O1","-I"+str(src),"-I"+str(src/"xrCore"),"host.cpp","-o","host"],cwd=tmp,check=True)
    subprocess.run(["./host","samples"],cwd=tmp,check=True)
