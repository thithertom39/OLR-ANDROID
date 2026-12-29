-- LuaJIT. Compare 0.2.3 with the current item registration path. Inputs are
-- private task_manager.ltx, effective.ltx, class_registrator.script, saves.txt.
local function read(path)
    local f=assert(io.open(path,"rb"))
    local s=f:read("*a")
    f:close()
    return s
end
local function manager(path)
    local src=read(path):gsub("\r","")
    local i=src:find("local function register_matches",1,true) or assert(src:find("function CRandomTask:register_target",1,true))
    local j=assert(src:find("local function remove_registered_target",i,true))
    local t={task_id_by_type={find_item={}},task_info={}}
    setfenv(assert(loadstring(src:sub(i,j-1))),setmetatable({CRandomTask=t},{__index=_G}))()
    local ids=t.task_id_by_type.find_item
    local ini=read("task_manager.ltx"):gsub(";[^\n]*","")
    local list=ini:match("%[list%]([^%[]+)")
    for id,section in ini:gmatch("%[([%w_]+)%]([^%[]*)") do
        if list:find("%f[%w_]"..id.."%f[^%w_]") and section:find("type%s*=%s*find_item") then
            t.task_info[id]={target=assert(section:match("target%s*=%s*([%w_]+)"))}
            table.insert(ids,id)
        end
    end
    assert(#ids>1)
    return t
end
local classes,items={},{}
for se,cls in read("class_registrator.script"):gmatch('"se_item%.([%w_]+)"%s*,%s*"([%w_]+)"') do
    if se~="se_physic" then classes[cls]=true end
end
for name,section in read("effective.ltx"):gmatch("%[([^%]\n]+)%]([^%[]*)") do
    items[name]=classes[section:match("\nclass=([^\r\n]+)")]
end
function IsStalker() return false end
clsid={smart_terrain=2}
local function run(path)
    local m=manager(path)
    local calls=0
    local obj={clsid=function() return 1 end,section_name=function(self) calls=calls+1 return self.name end}
    local rows=0
    for file in io.lines("saves.txt") do
        local raw=read((file:gsub("\r","")))
        local offset=1
        local function int(n)
            local v=0
            for i=n-1,0,-1 do v=v*256+assert(raw:byte(offset+i)) end
            offset=offset+n
            return v
        end
        while true do
            local tag,n=int(4),int(4)
            if tag==2 then break end
            offset=offset+n
        end
        for _=1,int(4) do
            local n=int(2)
            local start=offset
            local name,after=raw:match("^(.-)%z.-%z()",start+2)
            if items[name] then
                obj.name=name
                offset=after+28
                obj.id=int(2)
                m:register_target(obj)
                rows=rows+1
            end
            offset=start+n
            local nu=int(2)
            offset=offset+nu
        end
    end
    local count=0
    for _,desc in pairs(m.task_info) do count=count+#(desc.target_objects or {}) end
    assert(count>0 and rows>0)
    print(path,#m.task_id_by_type.find_item,rows,calls,count)
    return m,calls,rows
end
local old,before=run("previous.script")
local new,after,rows=run("task_manager.script")
for k,v in pairs(old.task_info) do
    assert(table.concat(v.target_objects or {},",")==table.concat(new.task_info[k].target_objects or {},","),k)
end
assert(before>after and rows==after)
print("PASS target ID sequences and getter counts")
