-- Host Lua 5.3, unpacked v7 saves. Run twice with stock and patched module sources.
-- Emulate only the primitive packet API, execute the actual OLR parser/writer bodies.
local function file(n)
    local f=assert(io.open(n,"rb")); local s=f:read("*a"); f:close(); return s
end
local cfg=file("effective.ltx"):gsub("\r","")
local stalker,monster={},{}
for id,section in cfg:gmatch("%[([^%]\n]+)%]([^%[]*)") do
    if section:find("\nclass=AI_STL_S\n",1,true) then stalker[id]=true end
    if section:find("\nclass=SM_",1,true) then monster[id]=true end
end
local function packet(d)
    local p={d=d or "",i=1}
    function p:w_tell() return #self.d end
    function p:r_tell() return self.i-1 end
    function p:r_elapsed() return #self.d-self.i+1 end
    for k,fmt in pairs{u8="B",u16="<I2",s32="<i4",u32="<I4",stringZ="z",float="<f",vec3="c12"} do
        p["r_"..k]=function(self)
            local v,i=string.unpack(fmt,self.d,self.i); assert(i<=#self.d+1,k..' read past end at '..self.i); self.i=i;return v
        end
        p["w_"..k]=function(self,v) self.d=self.d..string.pack(fmt,v) end
    end
    return p
end
local modes={}
for _,name in ipairs{"amk","xrs_utils","esc","m_net_utils"} do
    local src="\n"..file(name..".lua"):gsub("\r","").."\n"
    local env=setmetatable({},{__index=_G});env[name]=env
    table.getn=function(t) return #t end
    for fn in src:gmatch("\nfunction (%w[%w_]*)%(") do
        if fn:match("^parse_") or fn:match("^fill_") or fn:match("vu%d") or fn:match("_rest$") then
            local body=src:match("\n(function "..fn.."%([^\n]*\n.-\nend)%s")
            if body then assert(load(body,"@"..fn,"t",env))() end
        end
    end
    local function mode(kind,full,mob)
        local m={mob=mob,name=name.."."..kind,n=0,errors=0}
        function m.run(state,update)
            local s,u=packet(state),packet(update)
            local t=env["parse_"..kind]({},s,u,#state)
            if not mob then
                local ref=packet(state)
                ref:r_s32();ref:r_stringZ();ref:r_s32();ref:r_stringZ()
                ref:r_s32();ref:r_s32();ref:r_s32();ref:r_stringZ()
                local take,closed=ref:r_u8(),ref:r_u8()
                assert(t.gvid==ref:r_u16(),"wrong graph ID")
                ref.i=ref.i+16
                assert(t.custom==ref:r_stringZ(),"wrong custom data")
                assert(t.olr_can_take==take and t.olr_closed==closed,"lost flags")
            end
            assert(s:r_elapsed()==0 and (not full or u:r_elapsed()==0),"unconsumed data")
            s,u=packet(),packet()
            env["fill_"..kind](t,s,u)
            assert(s.d==state and (not full or u.d==update),"byte mismatch")
            local old=t.custom
            t.custom=old.."\n; test"
            s,u=packet(),packet()
            env["fill_"..kind](t,s,u)
            local changed=env["parse_"..kind]({},packet(s.d),packet(u.d),#s.d)
            assert(changed.custom==t.custom and changed.gvid==t.gvid)
            changed.custom=old
            s,u=packet(),packet()
            env["fill_"..kind](changed,s,u)
            assert(s.d==state and (not full or u.d==update),"repeated edit changed unrelated bytes")
        end
        table.insert(modes,m)
    end
    if name=="m_net_utils" then mode("se_stalker_packet",false);mode("se_stalker_full_packet",true)
    else mode("stalker_packet",true) end
    if name=="m_net_utils" then mode("se_monster_packet",false,true);mode("se_monster_full_packet",true,true)
    elseif name=="amk" then mode("se_monster_packet",true,true) end
end
local function test(raw)
    local p=packet(raw)
    while true do
        local id,n=p:r_u32(),p:r_u32()
        if id==2 then break end
        p.i=p.i+n
    end
    for i=1,p:r_u32() do
        local n=p:r_u16()
        local q=packet(raw:sub(p.i+2,p.i+n-1));p.i=p.i+n
        local nu=p:r_u16()
        local u=raw:sub(p.i+2,p.i+nu-1);p.i=p.i+nu
        local sec=q:r_stringZ()
        if stalker[sec] or monster[sec] then
            q:r_stringZ(); q.i=q.i+34
            q:r_u16(); local ver=q:r_u16();assert(ver>124)
            q.i=q.i+4;local size=q:r_u16();q.i=q.i+size+2
            assert(q:r_u16()==q:r_elapsed()+2)
            local state=q.d:sub(q.i)
            for _,m in ipairs(modes) do
                if (m.mob and monster[sec]) or (not m.mob and stalker[sec]) then
                    m.n=m.n+1
                    local ok,msg=pcall(m.run,state,u)
                    if not ok then
                        m.errors=m.errors+1
                        if m.errors==1 then print(m.name,sec,ver,#state,#u,msg) end
                    end
                end
            end
        end
    end
end
for path in io.lines("saves.txt") do test(file((path:gsub("\r","")))) end
local errors=0
for _,m in ipairs(modes) do
    print(m.name,m.n,m.errors);assert(m.n>0);errors=errors+m.errors
end
assert(errors==0)
