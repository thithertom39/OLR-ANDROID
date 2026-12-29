-- Run using the game's LuaJIT, from the private output of olr_inventory_box.cpp.
-- Keep fixed-size primitives opaque. Use actual bytes for the variable-length
-- fields, including the zero terminator and any non-ASCII hint.
-- OLR disables decimal escapes in its LuaJIT lexer.
local byte=string.char
local zero=byte(0)
local function packet()
    local p = {pos=0, data=""}
    function p:w_tell() return #self.data end
    function p:r_tell() return self.pos end
    function p:r_elapsed() return #self.data-self.pos end
    function p:r_seek(i) self.pos=i end
    function p:w_stringZ(s) self.data=self.data..s..zero end
    function p:r_stringZ()
        local i=assert(self.data:find(zero,self.pos+1,true))
        local s=self.data:sub(self.pos+1,i-1)
        self.pos=i
        return s
    end
    for k,n in pairs({u8=1,u16=2,s32=4,float=4}) do
        p["r_"..k]=function(self)
            assert(self:r_elapsed()>=n)
            self.pos=self.pos+n
            return self.data:sub(self.pos-n+1,self.pos)
        end
        p["w_"..k]=function(self,s)
            assert(#s==n)
            self.data=self.data..s
        end
    end
    function p:r_u8() self.pos=self.pos+1 return assert(self.data:byte(self.pos)) end
    function p:w_u8(v) self.data=self.data..string.char(v) end
    return p
end

for _,name in ipairs({"m_net_utils","amk","xrs_utils"}) do
    local file=assert(io.open(name..".lua","rb"))
    local src=file:read("*a"):gsub("\r","")
    file:close()
    assert(loadstring(src))
    local env=setmetatable({net_packet=packet,fake_net_packet=packet,wmx=8}, {__index=_G})
    env[name]=env
    local function include(func)
        local body=assert(src:match("\n(function "..func.."%([^\n]*\n.-\nend)\n"),func)
        setfenv(assert(loadstring(body)),env)()
    end
    for _,prefix in ipairs({"parse_","fill_"}) do
        include(prefix.."object_packet")
        include(prefix.."visual_packet")
        if name=="m_net_utils" then include(prefix.."dynamic_object_visual_packet") end
    end
    for _,func in ipairs(name=="m_net_utils" and
        {"get_sobj_params","set_sobj_params","get_rest","set_rest"} or {"readvu8uN","writevu8uN"}) do
        include(func)
    end
    include("get_invbox_data")
    include("set_invbox_data")
    local function box(tail)
        local obj={tail=tail}
        function obj:STATE_Write(p)
            p.data=string.rep("X",18)..("cfg"..zero)..string.rep("Y",8)..("old"..byte(0,1))..self.tail
        end
        function obj:STATE_Read(p,size)
            assert(size==#p.data and p.pos==0)
            assert(p.data==string.rep("X",18)..("cfg"..zero)..string.rep("Y",8)..("new_visual"..byte(0,1))..self.tail)
            self.done=true
        end
        function obj:UPDATE_Write() end
        function obj:UPDATE_Read() end
        return obj
    end
    local a,b=box(byte(1,0).."inventory_box_use"..zero),box(byte(0,1,255,192,0))
    local x,y=env.get_invbox_data(a),env.get_invbox_data(b)
    x.visual,y.visual="new_visual","new_visual"
    env.set_invbox_data(x,a)
    env.set_invbox_data(y,b)
    assert(a.done and b.done)
    include("parse_shape_packet")
    include("fill_shape_packet")
    include("parse_trader_packet")
    include("fill_trader_packet")
    if name=="m_net_utils" then
        include("get_restrictor_params")
        include("set_restrictor_params")
    end
    local cases={
        breakable="vis"..byte(0,1)..byte(0,0,128,63),
        trader="vis"..byte(0,1)..string.rep("M",4).."profile"..zero..string.rep("F",4).."class"..zero..
            string.rep("R",12).."name"..byte(0,0,1),
        spawner=byte(0,1,2,23,0,44,0),
        anomaly=byte(0,1)..string.rep("T",30)..byte(1).."timestamp"
    }
    for kind,suffix in pairs(cases) do
        if name=="m_net_utils" then
            include("get_"..kind.."_params")
            include("set_"..kind.."_params")
        end
        include("get_"..kind.."_data")
        include("set_"..kind.."_data")
        local obj=box("")
        local function bytes(value) return string.rep("X",18)..value..zero..string.rep("Y",8)..suffix end
        function obj:STATE_Write(p) p.data=bytes("before") end
        function obj:STATE_Read(p,size)
            assert(size==#p.data and p.pos==0 and p.data==bytes("after"), kind)
            self.done=true
        end
        local data=env["get_"..kind.."_data"](obj)
        data.custom="after"
        env["set_"..kind.."_data"](data,obj)
        assert(obj.done)
    end
    print("PASS",name,"invbox breakable trader spawner anomaly")
end
