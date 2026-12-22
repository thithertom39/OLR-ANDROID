#pragma once
#include <string_view>

// OLR's Lua editors rewrite a known prefix of the native STATE packet.
// Carry the unedited suffix with the specific table, never in a global.
// Apply only to paired, recognizable getter/setter implementations.
static xr_string patch_olr_state_packets(std::string_view source, std::string_view module)
{
    constexpr auto missing = std::string_view::npos;
    const bool net = module == "m_net_utils";
    if (source.find("olr_state_tail") != missing || (!net && module != "amk" && module != "xrs_utils"))
        return {};
    if (net ? (source.find("function get_rest(pk)") == missing || source.find("function set_rest(pk,v)") == missing)
            : (source.find("function readvu8uN(packet,n)") == missing || source.find("function writevu8uN(pk,v)") == missing))
        return {};

    xr_string result(source.data(), source.size());
    const xr_string prefix(module.data(), module.size());
    auto patch = [&](const xr_string& kind, const xr_string& read, const xr_string& write)
    {
        const auto get = result.find("\nfunction get_" + kind + "_data(sobj)");
        const auto set = result.find("\nfunction set_" + kind + "_data(t,sobj)");
        if (get == missing || set == missing || get >= set)
            return;
        const auto getEnd = result.find("\nend", get);
        const auto setEnd = result.find("\nend", set);
        if (getEnd >= set || setEnd == missing)
            return;

        if (net)
        {
            const xr_string reader = kind == "invbox" ? "parse_dynamic_object_visual_packet" : "get_" + kind + "_params";
            const xr_string writer = kind == "invbox" ? "fill_dynamic_object_visual_packet" : "set_" + kind + "_params";
            const auto tag = ",\"" + kind + "\")";
            const auto r = result.find("return get_sobj_params(sobj," + reader + tag, get);
            const auto w = result.find("return set_sobj_params(t,sobj," + writer + tag, set);
            if (r >= getEnd || w >= setEnd)
                return;
            // set_sobj_params runs this callback on counting and real packets.
            result.replace(result.find(writer, w), writer.size(),
                "function(data,p) " + writer + "(data,p) set_rest(p,assert(data.olr_state_tail)) end");
            result.replace(result.find(reader, r), reader.size(),
                "function(data,p) " + reader + "(data,p) data.olr_state_tail=get_rest(p) end");
        }
        else
        {
            const auto r = result.find(read, get);
            const auto w = result.find(write, set);
            if (r >= getEnd || w >= setEnd || result.find("return t", r) >= getEnd)
                return;
            const auto size = result.find_first_not_of(" \t\r\n", w + write.size());
            if (size >= setEnd || result.find("local size=stpk:w_tell()", size) != size)
                return;
            result.insert(w + write.size(), "\n  writevu8uN(stpk,assert(t.olr_state_tail))");
            result.insert(r + read.size(), "\n  t.olr_state_tail=readvu8uN(stpk,stpk:r_elapsed())");
        }
    };

    // can_take, closed, tip_text
    patch("invbox", prefix + ".parse_visual_packet(t,stpk,uppk,size)", prefix + ".fill_visual_packet(t,stpk,uppk)");
    // deadbody_can_take and deadbody_closed
    patch("trader", prefix + ".parse_trader_packet(t,stpk,uppk,size)", prefix + ".fill_trader_packet(t,stpk,uppk)");
    // spawned_obj_count u16 IDs and the optional last-spawn timestamp
    patch("spawner", "t.spawned_obj_count = stpk:r_u8()", "stpk:w_u8(t.spawned_obj_count)");
    patch("anomaly", "t.last_spawn_time_present = stpk:r_u8()", "stpk:w_u8(t.last_spawn_time_present)");
    return result.size() != source.size() ? result : xr_string{};
}
