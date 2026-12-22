#pragma once
#include <string_view>

// These OLR helpers only edit the CSE_ALifeDynamicObjectVisual prefix.
// The native writer also emits can_take, closed and tip_text. Keep the
// original bytes with each Lua table, including across nested calls.
static xr_string patch_olr_inventory_box(std::string_view source, std::string_view module)
{
    constexpr auto missing = std::string_view::npos;
    const auto get = source.find("\nfunction get_invbox_data(sobj)");
    const auto set = source.find("\nfunction set_invbox_data(t,sobj)");
    if (get == missing || set == missing || get >= set || source.find("olr_box_tail") != missing)
        return {};
    const auto getEnd = source.find("\nend", get);
    const auto setEnd = source.find("\nend", set);
    if (getEnd >= set || setEnd == missing)
        return {};

    const auto getter = source.substr(get, getEnd - get);
    const auto setter = source.substr(set, setEnd - set);
    xr_string result(source.data(), source.size());
    if (module == "m_net_utils")
    {
        constexpr std::string_view read = "return get_sobj_params(sobj,parse_dynamic_object_visual_packet,\"invbox\")";
        constexpr std::string_view write = "return set_sobj_params(t,sobj,fill_dynamic_object_visual_packet,\"invbox\")";
        const auto r = getter.find(read);
        const auto w = setter.find(write);
        if (r == missing || w == missing || source.find("function get_rest(pk)") == missing ||
            source.find("function set_rest(pk,v)") == missing)
            return {};

        // set_sobj_params runs this callback on both counting and real packets.
        result.replace(set + w, write.size(), R"(return set_sobj_params(t,sobj,function(data,p)
        fill_dynamic_object_visual_packet(data,p)
        set_rest(p,assert(data.olr_box_tail))
    end,"invbox"))");
        result.replace(get + r, read.size(), R"(return get_sobj_params(sobj,function(data,p)
        parse_dynamic_object_visual_packet(data,p)
        data.olr_box_tail = get_rest(p)
    end,"invbox"))");
    }
    else
    {
        if (module != "amk" && module != "xrs_utils")
            return {};
        const xr_string prefix(module.data(), module.size());
        const auto r = getter.find((prefix + ".parse_visual_packet(t,stpk,uppk,size)").c_str());
        const auto w = setter.find((prefix + ".fill_visual_packet(t,stpk,uppk)").c_str());
        if (r == missing || w == missing || source.find("function readvu8uN(packet,n)") == missing ||
            source.find("function writevu8uN(pk,v)") == missing)
            return {};
        const auto rEnd = getter.find('\n', r);
        const auto wEnd = setter.find('\n', w);
        if (rEnd == missing || wEnd == missing || getter.find("return t", rEnd) == missing ||
            setter.find("local size=stpk:w_tell()", wEnd) == missing)
            return {};
        result.insert(set + wEnd, "\n  writevu8uN(stpk,assert(t.olr_box_tail))");
        result.insert(get + rEnd, "\n  t.olr_box_tail=readvu8uN(stpk,stpk:r_elapsed())");
    }
    return result;
}
