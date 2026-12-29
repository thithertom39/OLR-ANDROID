-- Lua 5.3 host with original parser bodies, patched wrappers and raw v7 saves.
local function file(n)
    local f=assert(io.open(n,"rb"))
    local s=f:read("*a");f:close();return s
end
function net_packet(d)
    local p={d=d or "",i=1}
    function p:w_tell() return #self.d end
    function p:r_tell() return self.i-1 end
    function p:r_elapsed() return #self.d-self.i+1 end
    function p:r_seek(n) assert(n<=#self.d);self.i=n+1 end
    for k,fmt in pairs{u8="B",u16="<I2",s32="<i4",u32="<I4",stringZ="z",float="<f",vec3="c12"} do
        p["r_"..k]=function(self)
            local v,i=string.unpack(fmt,self.d,self.i);assert(i<=#self.d+1);self.i=i;return v
        end
        p["w_"..k]=function(self,v) self.d=self.d..string.pack(fmt,v) end
    end
    return p
end
olr_item_codec=setmetatable({},{__index=_G})
assert(loadfile("olr_item_codec.script","t",olr_item_codec))()
local envs={}
for _,name in ipairs{"amk","xrs_utils","m_net_utils","rx_utils","arc_containers","arc_1containers","arc_8containers"} do
    local src="\n"..file(name..".lua"):gsub("\r","").."\n"
    local env=setmetatable({},{__index=_G});envs[name]=env;_G[name]=env
    for fn in src:gmatch("\nfunction (%w[%w_]*)%(") do
        local body=src:match("\n(function "..fn.."%([^\n]*\n.-\nend)%s")
        if body and (body:find("olr_item_codec",1,true) or fn:match("^[pf].-_object_packet$") or fn:match("^[pf].-_visual_packet$")) then
            assert(load(body,"@"..fn,"t",env))()
        end
    end
end
local count,records=0,{}
local function check(state,upd,kind,layout)
    local obj={s=state,u=upd}
    function obj:STATE_Write(p) p.d=self.s end
    function obj:UPDATE_Write(p) p.d=self.u end
    function obj:STATE_Read(p,n) assert(n==#p.d and p.i==1);self.s=p.d end
    function obj:UPDATE_Read(p) assert(p.i==1);self.u=p.d end
    function obj:olr_restore_condition(value) self.condition=value end
    function obj:olr_weapon_layout() return layout end
    local function run(mod,label)
        local key=label or kind
        local get=mod["get_"..key..((key=="ammo" and mod~=m_net_utils) and "_params" or "_data")]
        local set=mod["set_"..key.."_data"]
        local data=get(obj)
        set(data,obj)
        assert(obj.s==state and obj.u==upd,key.." round trip")
        local custom,flags=data.custom,data.addon_flags
        data.custom=custom..";test"
        if flags then data.addon_flags=flags ~ 2 end
        set(data,obj)
        local changed=get(obj)
        assert(changed.custom==data.custom and changed.addon_flags==data.addon_flags)
        if data.updaddon_flags then
            assert(changed.updaddon_flags==data.addon_flags and obj.condition==data.condition)
            changed.updaddon_flags=data.updaddon_flags
        else
            assert(obj.u==upd)
        end
        changed.custom,changed.addon_flags=custom,flags
        set(changed,obj)
        assert(obj.s==state and obj.u==upd,key.." repeated")
        count=count+1
    end
    if kind=="item" then
        for _,m in ipairs{arc_containers,arc_1containers,arc_8containers} do run(m,"art_container") end
    else
        run(amk);run(xrs_utils)
    end
    run(m_net_utils);run(m_net_utils,kind.."_full")
    if kind=="weapon" then
        run(rx_utils)
        if layout=="wgl" then run(m_net_utils,"weapon_w_gl_full") end
    end
end
local cfg=file("effective.ltx"):gsub("\r","")
local classes={}
for id,section in cfg:gmatch("%[([^%]\n]+)%]([^%[]*)") do
    classes[id]=section:match("\nclass=([^\n]+)")
end
local kinds={}
for se,cls in file("class_registrator.script"):gmatch('se_item%.(se_weapon[%w_]*)"%s*,%s*"([%w_]+)"') do
    kinds[cls]=se=="se_weapon" and "base" or se=="se_weapon_magazined_w_gl" and "wgl" or "mag"
end
for path in io.lines("saves.txt") do
    local p=net_packet(file((path:gsub("\r",""))))
    while true do
        local id,n=p:r_u32(),p:r_u32()
        if id==2 then break end
        p.i=p.i+n
    end
    local parents,objects,children={},0,0
    for i=1,p:r_u32() do
        local n=p:r_u16()
        local q=net_packet(p.d:sub(p.i+2,p.i+n-1));p.i=p.i+n
        local nu=p:r_u16()
        local u=p.d:sub(p.i+2,p.i+nu-1);p.i=p.i+nu
        local sec=q:r_stringZ()
        local labelEnd=assert(q.d:find(string.char(0),q.i,true))
        local id,parent=string.unpack('<I2I2',q.d,labelEnd+1+28)
        assert(not parents[id] and id~=65535,'duplicate or invalid object')
        parents[id]=parent
        objects=objects+1
        if parent~=65535 then children=children+1 end
        local cls=classes[sec]
        local kind=kinds[cls] and "weapon" or cls=="AMMO" and "ammo" or sec:match("^arc_art_box") and "item"
        if kind then
            q:r_stringZ();q.i=q.i+36;assert(q:r_u16()==128)
            q.i=q.i+4;local size=q:r_u16();q.i=q.i+size+2
            assert(q:r_u16()==q:r_elapsed()+2)
            check(q.d:sub(q.i),u,kind,kinds[cls])
            local key=kinds[cls] or kind
            records[key]=(records[key] or 0)+1
        end
    end
    for id in pairs(parents) do
        local seen={}
        while id~=65535 do
            assert(not seen[id] and parents[id], 'cycle or missing parent '..id)
            seen[id]=true
            id=parents[id]
        end
    end
    print('PASS ownership graph',objects,children)
end
for k,v in pairs(records) do print(k,v) end
assert(records.base and records.mag and records.wgl and records.ammo)
print("PASS real records, editor cases",count)
local zero=string.char(0)
local s=zero:rep(18).."custom"..zero:rep(9).."visual"..zero:rep(2)..string.pack("<fI4zz",.8,2,"up_a","up_b")
for _,h in ipairs{0,1,65,129,193} do
    local u=string.char(h)..(h==0 and "" or zero:rep(53+(h%128<64 and 12 or 0)+(h<128 and 12 or 0)))
    check(s.."tail",u.."ext","item")
    check(s..string.pack("<I2",19),u..string.pack("<I2",19),"ammo")
    check(s..string.pack("<I2I2BBBB",3,30,5,2,1,17),string.char(1)..u..string.pack("<BBI2BBBBB",204,0,30,2,1,5,0,0).."ext","weapon","wgl")
end
print("PASS synthetic variable updates, nonempty upgrades and opaque extensions",count)
