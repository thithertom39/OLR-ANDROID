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

    // O_BRKBL inherits DynamicObjectVisual, not ObjectPhysic. Its entire
    // suffix is health (one float). The AMK helpers used a different class's
    // type/mass/fixed_bones layout. Keep health opaque when editing visuals.
    if (!net)
    {
        const auto getter = result.find("\nfunction get_breakable_data(sobj)");
        const auto setter = result.find("\nfunction set_breakable_data(t,sobj)");
        const auto read = prefix + ".parse_object_physic_packet(t,stpk,uppk,size)";
        const auto write = prefix + ".fill_object_physic_packet(t,stpk,uppk)";
        const auto r = result.find(read, getter);
        const auto w = result.find(write, setter);
        if (getter < setter && r < result.find("\nend", getter) && w < result.find("\nend", setter) &&
            result.find(prefix + ".parse_visual_packet(t,stpk,uppk,size)", getter) < r &&
            result.find(prefix + ".fill_visual_packet(t,stpk,uppk)", setter) < w &&
            result.find("return t", r) < setter && r < w)
        {
            result.replace(w, write.size(), "writevu8uN(stpk,assert(t.olr_state_tail))");
            result.replace(r, read.size(), "t.olr_state_tail=readvu8uN(stpk,stpk:r_elapsed())");
        }
    }
    else
        patch("breakable", "", "");

    // can_take, closed, tip_text
    patch("invbox", prefix + ".parse_visual_packet(t,stpk,uppk,size)", prefix + ".fill_visual_packet(t,stpk,uppk)");
    // deadbody_can_take and deadbody_closed
    patch("trader", prefix + ".parse_trader_packet(t,stpk,uppk,size)", prefix + ".fill_trader_packet(t,stpk,uppk)");
    // spawned_obj_count u16 IDs and the optional last-spawn timestamp
    patch("spawner", "t.spawned_obj_count = stpk:r_u8()", "stpk:w_u8(t.spawned_obj_count)");
    patch("anomaly", "t.last_spawn_time_present = stpk:r_u8()", "stpk:w_u8(t.last_spawn_time_present)");
    return result.size() != source.size() ? result : xr_string{};
}

// STATE_Write(Human) embeds TraderAbstract before MonsterAbstract. The two
// access flags are an interior field here, not the tail of a standalone trader.
static xr_string patch_olr_creature_packets(std::string_view source, std::string_view module)
{
    const bool net = module == "m_net_utils";
    if ((!net && module != "amk" && module != "xrs_utils" && module != "esc") ||
        source.find("olr_can_take") != source.npos)
        return {};

    xr_string result(source.data(), source.size());
    const auto newline = source.find("\r\n") == source.npos ? "\n" : "\r\n";
    const auto paired = [&](const xr_string& read, const xr_string& write,
                            const xr_string& readFix, const xr_string& writeFix)
    {
        const auto r = result.find(read), w = result.find(write);
        if (r == result.npos || w == result.npos ||
            result.find(read, r + 1) != result.npos || result.find(write, w + 1) != result.npos)
            return;
        if (r < w)
        {
            result.replace(w, write.size(), writeFix);
            result.replace(r, read.size(), readFix);
        }
        else
        {
            result.replace(r, read.size(), readFix);
            result.replace(w, write.size(), writeFix);
        }
    };
    const xr_string pk = net ? "spk" : "stpk";
    const xr_string args = net ? "(ret,spk)" : "(ret,stpk,updpk)";
    const xr_string indent = xr_string(newline) + (net ? "\t" : "  ");
    const auto reader = result.find(net ? "ret.charname    = spk:r_stringZ()" : "ret.charname=stpk:r_stringZ()");
    const auto writer = result.find(pk + ":w_stringZ(ret.charname)");
    if (reader == result.npos || writer == result.npos ||
        result.find_first_not_of(" \r\n\t", result.find('\n', reader)) != result.find("return ret", reader) ||
        result.find_first_not_of(" \r\n\t", result.find('\n', writer)) != result.find("end", writer))
        return {};

    auto human = [&](const xr_string& monster)
    {
        const auto r = "parse_trader_packet" + args + indent;
        const auto w = "fill_trader_packet" + args + indent;
        paired(r + "parse_" + monster, w + "fill_" + monster,
            r + "ret.olr_can_take=" + pk + ":r_u8() ret.olr_closed=" + pk + ":r_u8()" + indent + "parse_" + monster,
            w + pk + ":w_u8(ret.olr_can_take) " + pk + ":w_u8(ret.olr_closed)" + indent + "fill_" + monster);
    };
    human("monster_packet" + args);
    if (net)
    {
        human("monster_full_packet(ret,spk,upk)");

        // CSE_ALifeMonsterBase owns the only spec_object_id. se_monster
        // follows it with job_online and was_in_smart_terrain.
        const xr_string readId = indent + "ret.spec_obj_id = spk:r_u16()";
        const xr_string writeId = indent + "spk:w_u16(ret.spec_obj_id)";
        auto monster = [&](const xr_string& suffix)
        {
            const auto base = "monster_base_" + suffix;
            const auto inner = "monster_" + suffix;
            if (result.find("parse_" + inner + indent + "parse_skeleton_packet(ret,spk)" + readId) == result.npos ||
                result.find("fill_" + inner + indent + "fill_skeleton_packet(ret,spk)" + writeId) == result.npos)
                return;
            const auto parse = "parse_" + base;
            const auto fill = "fill_" + base;
            paired(parse + readId, fill + writeId, parse, fill);
        };
        monster("packet(ret,spk)");
        monster("full_packet(ret,spk,upk)");
        // HumanStalker already consumes/writes the single start dialog.
        const xr_string parse = "parse_human_stalker_full_packet(ret,spk,upk)";
        const xr_string fill = "fill_human_stalker_full_packet(ret,spk,upk)";
        if (result.find("ret.updstart_dialog = upk:r_stringZ()") != result.npos &&
            result.find("upk:w_stringZ(ret.updstart_dialog)") != result.npos)
            paired(parse + indent + "ret.hellodlg = upk:r_stringZ()", fill + indent + "upk:w_stringZ(ret.hellodlg)",
                parse + indent + "ret.hellodlg = ret.updstart_dialog", fill);
    }
    return result.size() == source.size() ? xr_string{} : result;
}
