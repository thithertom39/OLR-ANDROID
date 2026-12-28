"""Linux + liblua5.3. Arguments: old APK's olr_rask.script, extracted
m_net_utils.script, effective.ltx (resolved class=), unpacked v7 save(s).
Do not distribute game data. Reuses production NET_Packet binary reads.
"""
from olr_packet_host import packet_source, src
import ctypes as c
from pathlib import Path
import subprocess, sys, tempfile, struct, os, re

def objects(raw):
    p = 0
    while True:
        tag, size = struct.unpack_from('<II',raw,p)
        p += 8
        if tag == 2:
            break
        p += size
    count, = struct.unpack_from('<I',raw,p)
    p += 4
    for _ in range(count):
        n, = struct.unpack_from('<H',raw,p)
        q = raw[p+4:p+2+n]
        p += 2+n
        n, = struct.unpack_from('<H',raw,p)
        u = raw[p+4:p+2+n]
        p += 2+n
        section, alias, fields = q.split(b'\0',2)
        version, = struct.unpack_from('<H',fields,36)
        assert version == 128
        client, = struct.unpack_from('<H',fields,42)
        state = fields[46+client:]
        assert struct.unpack_from('<H',state)[0] == len(state)
        yield section,state[2:],u

module = r'''
extern "C" {
struct lua_State;
const char* lua_tolstring(lua_State*,int,size_t*);
long long lua_tointegerx(lua_State*,int,int*);
int luaL_error(lua_State*,const char*,...);
int packetRead(lua_State* L) {
    size_t n;
    const char* s=lua_tolstring(L,1,&n);
    unsigned pos=lua_tointegerx(L,2,nullptr),size=lua_tointegerx(L,3,nullptr);
    NET_Packet p;
    char buf[NET_PacketSizeLimit];
    const char* failure=nullptr;
    try {
        p.construct(s,n);p.r_seek(pos);
        if (size) p.r(buf,size); else p.r_stringZ_s(buf);
    } catch(const char* msg) { failure=msg; }
    if (failure)
        return luaL_error(L,"%s pos=%d written=%d request=%d",failure,(int)pos,(int)n,(int)size);
    return 0;
}
}
'''
classes = {b'WP_KNIFE':'wpn_knife',b'G_F1':'wpn_grenade_f1',b'G_RGD5':'wpn_grenade_rgd5',
           b'WP_AK74':'wpn_ak74',b'WP_PM':'wpn_pm',b'WP_BINOC':'wpn_binocular'}
old, utils, config, *files = map(Path, sys.argv[1:])
cfg = config.read_bytes().replace(b'\r',b'')
selected = {}
for sec,body in re.findall(rb'\[([^\]\n]+)\]([^\[]*)',cfg):
    cls = re.search(rb'\nclass=([^\n]+)',body)
    if cls and cls[1] in classes:
        selected[sec] = classes[cls[1]]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root/'host.cpp').write_text(packet_source + module)
    subprocess.run(['g++','-std=c++17','-O1','-fPIC','-shared','-I'+str(src/'xrCore'),'host.cpp',
                    '-ldl','-l:liblua5.3.so.0','-o','host.so'],cwd=tmp,check=True)
    (root/'old.lua').write_bytes(old.read_bytes())
    (root/'new.lua').write_bytes((src.parent/'res/olr/gamedata/scripts/olr_rask.script').read_bytes())
    (root/'utils.lua').write_bytes(utils.read_bytes())
    with (root/'items').open('w') as out:
        for file in files:
            for sec,state,upd in objects(file.read_bytes()):
                if sec in selected:
                    print(selected[sec],sec.decode('ascii'),state.hex(),upd.hex(),file=out)
    lua = c.CDLL("liblua5.3.so.0")
    lua.luaL_newstate.restype=c.c_void_p
    lua.lua_tolstring.restype=c.c_char_p
    L=c.c_void_p(lua.luaL_newstate())
    lua.luaL_openlibs(L)
    before = os.getcwd()
    try:
        os.chdir(tmp)
        if lua.luaL_loadfilex(L,bytes(Path(__file__).with_suffix('.lua')),None) or lua.lua_pcallk(L,0,0,0,0,None):
            raise RuntimeError(lua.lua_tolstring(L,-1,None))
    finally:
        lua.lua_close(L)
        os.chdir(before)
