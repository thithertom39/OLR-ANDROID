-- Mock the actor, HUD and the server's packet source only. Load both actual HUD
-- scripts and the relevant functions from the user's m_net_utils.
local read=assert(package.loadlib("./host.so","packetRead"))
local calls=0
function net_packet()
    calls=calls+1
    local p={i=1}
    function p:r_seek(pos) self.i=pos+1 end
    function p:w_tell() return #self.d end
    function p:r_tell() return self.i-1 end
    for k,fmt in pairs{u8="B",u16="<I2",u32="<I4",s32="<i4",float="<f",stringZ="z"} do
        p["r_"..k]=function(self)
            read(self.d,self.i-1,fmt=="z" and 0 or string.packsize(fmt))
            local value,i=string.unpack(fmt,self.d,self.i);self.i=i
            return value
        end
    end
    return p
end
local utils="\n"..assert(io.open("utils.lua")):read("*a"):gsub("\r","").."\n"
m_net_utils=setmetatable({},{__index=_G})
for _,fn in ipairs{"get_sobj_full_params","parse_object_packet","parse_visual_packet",
    "parse_dynamic_object_visual_packet","parse_item_packet","parse_item_weapon_packet",
    "parse_item_weapon_w_gl_full_packet","get_weapon_w_gl_full_data"} do
    local body=assert(utils:match("\n(function "..fn.."%([^\n]*\n.-\nend)%s"),fn)
    assert(load(body,"@"..fn,"t",m_net_utils))()
end
local state,update,cls,sec,animation,move,attached,gl
local id=0
local server={STATE_Write=function(_,p) p.d=state end,UPDATE_Write=function(_,p) p.d=update end}
function alife() return {object=function() return server end} end
clsid=setmetatable({},{__index=function(_,k)return k end})
local item={
    clsid=function() return cls end, id=function() return id end, section=function() return sec end,
    is_weapon=function() return not cls:find("grenade") end,
    weapon_is_grenadelauncher=function(self) assert(self:is_weapon());return attached end,
    weapon_in_grenade_mode=function() return gl end,
    get_state=function() return 1 end, get_ammo_in_magazine=function() return 5 end,
    play_hud_animation=function(_,name) animation=name end
}
db={actor={active_item=function() return item end,accuracy=function() return 1 end,
           active_slot=function() return 1 end,item_in_slot=function() return item end}}
level={get_actor_body_state=function() return move end}
function system_ini() return {line_exist=function()return true end,r_float=function()return 2 end} end
local function loadHud(path)
    local env=setmetatable({},{__index=_G})
    assert(loadfile(path,"t",env))()
    return env.Update
end
local old,new=loadHud("old.lua"),loadHud("new.lua")
local function unhex(s)return (s:gsub("..",function(t)return string.char(tonumber(t,16))end))end
local stats={}
move=0
for line in io.lines("items") do
    local c,s,a,b=line:match("^(%S+) (%S+) (%x+) (%x+)$")
    cls,sec,state,update,id=c,s,unhex(a),unhex(b),id+1
    local t=stats[cls] or {n=0,bad=0};stats[cls]=t
    t.n=t.n+1
    local ok,msg=pcall(old)
    if not ok then
        assert(msg:find("Packet read exceeds written data",1,true),msg)
        t.bad=t.bad+1
        if t.bad==1 then print("old",cls,sec,msg) end
    end
    local before=calls
    new();assert(calls==before)
end
for c,t in pairs(stats) do print(c,"cases",t.n,"old failures",t.bad,"new failures",0) end
for _,c in ipairs{"wpn_knife","wpn_grenade_f1","wpn_grenade_rgd5"} do
    assert(stats[c].n>0 and stats[c].bad==stats[c].n)
end
cls,sec,move="wpn_ak74","wpn_ak74",1
for _,test in ipairs{{false,false,"raskachka"},{true,false,"raskachka_w_gl"},{true,true,"raskachka_g"}} do
    id,attached,gl,animation=id+1,test[1],test[2],nil
    new()
    assert(animation==test[3],tostring(animation))
end
print("PASS HUD old/new, animation cases and no packet calls")
