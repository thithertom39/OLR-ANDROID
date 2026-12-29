-- Lua 5.3, run next to task_manager.script and bind_car.lua produced by olr_offline.py
local function file(name)
    local f=assert(io.open(name,"rb"))
    local t=f:read("*a"):gsub("\r","")
    f:close()
    return t
end
local src=file("task_manager.script")
local function part(a,b)
    local i=assert(src:find(a,1,true))
    return src:sub(i,assert(src:find(b,i,true))-1)
end
CRandomTask={}
assert(load(src:match("(local parent_by_story.-local story_by_parent.-\n})").."\n"..
    src:match("(local function read_defend_target.-\nend)").."\n"..
    part("function CRandomTask:save(","local function read_defend_target")..
    part("function CRandomTask:load(","function CRandomTask:gen_phrase_id")..
    part("local function active_target","function CRandomTask:task_callback")..
    part("local function eligible_target","function CRandomTask:action_refuse_task")..
    part("function CRandomTask:check_task_props","function CRandomTask:active_task(")..
    part("function CRandomTask:register_target","function CRandomTask:stats"),"@tasks"))()
local T=CRandomTask
T.task_info={}
T.task_id_by_type={}
T.active_task_by_type={}
T.task_id_by_yes_phrase_id={}
for _,k in ipairs{"kill_stalker","find_item","defend_lager","eliminate_lager"} do
    T.task_id_by_type[k]={k}
    T.task_id_by_yes_phrase_id[k]=k
    T.task_info[k]={type=k,complex_type=k,enabled=true,status="normal",target="goal",yes_phrase_id=k}
end
local objects,grants={},0
local parent={id=711}
local sim={object=function(_,id) return objects[id] end,story_object=function(_,i) if i==3 then return parent end end}
function alife() return sim end
clsid={smart_terrain=1}
function IsStalker(o) return o.kind=="npc" end
function printf() end
xr_logic={pick_section_from_condlist=function() return true end}
db={actor={give_task=function() grants=grants+1 end}}
local function noop() end
function SGameTaskObjective()
    return {set_description=noop,set_article_id=noop,set_object_id=noop,set_map_location=noop,
        set_map_hint=noop,add_complete_func=noop}
end
function CGameTask()
    return {load=noop,set_title=noop,get_objective=SGameTaskObjective,add_objective=noop}
end
local function register(id,kind)
    local o={id=id,kind=kind,alive=function() return true end,profile_name=function() return "goal" end,
        clsid=function() return kind=="camp" and 1 or 2 end,name=function() return "goal" end,
        section_name=function() return "goal" end}
    objects[id]=o
    T:register_target(o)
    return o
end
local dead=register(51234,"npc")
local n=register(12345,"npc")
T:register_target(dead)
T:unregister_target(dead)
local d=T.task_info.kill_stalker
assert(#d.target_objects==1 and d.target_objects[1]==12345)
T:check_task_props(d.type)
assert(d.enabled_props)
objects[n.id]=nil
assert(T:action_give_task(nil,nil,nil,d.type)==false and grants==0)
local item=register(n.id,"item")
item.parent_id=711
T:check_task_props("find_item")
assert(not T.task_info.find_item.enabled_props)
item.parent_id=65535
T:check_task_props("find_item")
assert(T.task_info.find_item.enabled_props)
T.task_id_self_inited={d.type}
T:actor_update()
assert(grants==0)
local other=register(60000,"npc")
other.alive=function() return false end
T:actor_update()
assert(grants==0)
register(60001,"npc")
d.need_return=true
d.parent="trader"
parent=nil
T:actor_update()
assert(grants==0)
parent={id=711}
return_task_by_type={kill_stalker="return"}
T:actor_update()
T:actor_update()
assert(grants==1 and d.selected_target==60001)
local camp=register(129,"camp")
camp.gulag={get_population_comed=function() return 2 end}
camp.spawn_ini=function() return {line_exist=function() return true end} end
utils={cfg_get_number=function() return 42 end}
xr_gulag={getGulagState=function(id) assert(id==42) return 1 end}
for _,k in ipairs{"defend_lager","eliminate_lager"} do
    T:check_task_props(k)
    assert(T.task_info[k].enabled_props)
end
T:unregister_target(camp)
assert(#T.task_info.defend_lager.target_objects==0 and #T.task_info.eliminate_lager.target_objects==0)
print("PASS task registration, delayed assignment, missing giver, ID reuse, camp and trader")
-- Run the actual save/load callbacks between removal and the next task tick.
game={get_game_time=function() return 27 end}
utils.w_CTime=function(p,v) p:w_s32(v or -1) end
utils.r_CTime=function(p) local v=p:r_s32() if v~=-1 then return v end end
local function cycle()
    local p={s="",i=1}
    for k,fmt in pairs{u8="B",s32="<i4",stringZ="z"} do
        p["w_"..k]=function(self,v) self.s=self.s..string.pack(fmt,v) end
        p["r_"..k]=function(self) local v;v,self.i=string.unpack(fmt,self.s,self.i);return v end
    end
    function p:w_bool(v) self:w_u8(v and 1 or 0) end
    function p:r_bool() return self:r_u8()==1 end
    T:save(p)
    p:w_u8(173)
    T.active_task_by_type={}
    for _,v in pairs(T.task_info) do v.status=nil;v.selected_target=nil end
    T:load(p)
    assert(p:r_u8()==173 and p.i==#p.s+1)
end
local id=d.selected_target
assert(not T:task_fail(d.type,0) and not T:task_complete(d.type,1))
objects[id].alive=function() return false end
T:unregister_target(objects[id])
objects[id]=nil
cycle()
assert(d.status=="completed" and T:task_complete(d.type,1) and not T:task_fail(d.type,0))
assert(not T:task_complete(d.type,0)) -- reward still required
d.status="rewarded"
assert(T:task_complete(d.type,0))
for _,case in ipairs{"missing","other_profile","item","removed_alive"} do
    d.status="selected"
    objects[id]=nil
    if case=="other_profile" then
        local reused=register(id,"npc")
        reused.profile_name=function() return "someone_else" end
        reused.alive=function() return false end
    elseif case=="item" then register(id,"item")
    elseif case=="removed_alive" then
        T:unregister_target(register(id,"npc"))
        register(id,"npc").alive=function() return false end
    end
    cycle()
    assert(not T:task_complete(d.type,1) and T:task_fail(d.type,0) and d.status=="failed",case)
end
local campTask=T.task_info.eliminate_lager
T.active_task_by_type.eliminate_lager="eliminate_lager"
campTask.status="selected"
campTask.selected_target=camp.id
campTask.parent="trader"
camp.gulag=nil
assert(not T:task_fail(campTask.type,0) and not T:task_complete(campTask.type,1))
camp.gulag={get_population_comed=function() return 0 end}
assert(T:task_complete(campTask.type,1))
print("PASS active NPC removal, reused IDs, reward gating, 5 save cycles and camp startup")
car_binder={box_id=23}
assert(load(file("bind_car.lua"):match("(function car_binder:BagazhnikDeath%(%)[:%s].-\nend)")))()
local box={items={}}
level={object_by_id=function(id) assert(id==23) return box end}
function box:iterate_inventory_box(fn,list)
    for _,it in ipairs(self.items) do assert(fn(list,it)==false) end
end
function box:drop_item(it)
    for i,v in ipairs(self.items) do if v==it then table.remove(self.items,i) return end end
    error("duplicate drop")
end
hit=setmetatable({strike=1},{__call=function() return {} end})
function vector() return {set=noop} end
quest_section={quest=true}
local rolls={0.9,0.9,0.1,0.1,0.9}
math.random=function() return assert(table.remove(rolls,1)) end
local hits={}
for i,s in ipairs{"quest","other","other","quest"} do
    box.items[i]={section=function() return s end,condition=function() return 1 end,
        hit=function(it,h) assert(h.draftsman==it) table.insert(hits,i) end,
        set_condition=function(_,v) assert(i==3 and v==0.5) end}
end
objects[23]=box
function sim:release(b,force) assert(b==box and force and #hits==3) objects[23]=nil end
car_binder:BagazhnikDeath()
assert(not objects[23] and table.concat(hits,",")=="1,3,4" and #box.items==1 and #rolls==0)
print("PASS vehicle trunk snapshot, quest items, rolls and release order")
