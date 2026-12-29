#pragma once
// Match complete pairs of stock editor bodies. A customized reader or writer
// leaves both functions alone. Keep script line numbers for crash reports.
static xr_string patch_olr_item_editors(std::string_view source, std::string_view module)
{
    const bool net = module == "m_net_utils";
    const bool rx = module == "rx_utils";
    const bool arc = module == "arc_containers" || module == "arc_1containers" || module == "arc_8containers";
    if ((!arc && !rx && !net && module != "amk" && module != "xrs_utils") ||
        source.find("olr_item_codec.") != source.npos)
        return {};
    xr_string text(source.data(), source.size());
    bool changed = false;
    auto match = [&](const xr_string& name, const xr_string& expected)
    {
        const auto key = "\nfunction " + name + "(";
        auto start = text.find(key);
        if (start == text.npos || text.find(key, start + 1) != text.npos)
            return text.npos;
        // Both the parameter names and order are part of the wrapper contract.
        const auto close = text.find(')', start + key.size());
        if (close == text.npos)
            return text.npos;
        xr_string args;
        for (size_t i = start + key.size(); i < close; ++i)
            if (text[i] != ' ' && text[i] != '\t')
                args += text[i];
        if (args != (name[0] == 'g' ? "sobj" : "t,sobj"))
            return text.npos;
        start = text.find('\n', close);
        if (start == text.npos)
            return text.npos;
        const auto end = text.find("\nend", start);
        if (end == text.npos)
            return text.npos;
        xr_string body;
        for (auto i = start; i < end; ++i)
        {
            if (text[i] == '-' && text[i + 1] == '-')
            {
                i = text.find('\n', i);
                if (i >= end)
                    break;
            }
            else if (text[i] != ' ' && text[i] != '\t' && text[i] != '\r' && text[i] != '\n')
                body += text[i];
        }
        return body == expected ? start : text.npos;
    };
    auto replace = [&](size_t start, const xr_string& code)
    {
        const auto end = text.find("\nend", start);
        xr_string replacement = "\n    " + code;
        for (auto i = start + 1; i < end; ++i)
            if (text[i] == '\n')
                replacement += '\n';
        text.replace(start, end - start, replacement);
    };
    auto pair = [&](const xr_string& kind, const xr_string& key, bool full, const xr_string& read, const xr_string& write)
    {
        const auto r = match("get_" + key + (key == "ammo" && !net ? "_params" : "_data"), read);
        const auto w = match("set_" + key + "_data", write);
        if (r == text.npos || w == text.npos || r >= w)
            return;
        const auto args = "sobj,\"" + kind + "\"," + (full ? "true" : "false") + (net ? ",true)" : ",false)");
        const xr_string guard = rx ? "if not sobj then return end " : "";
        replace(w, guard + (net ? "return " : "") + "olr_item_codec.write(t," + args);
        replace(r, xr_string(rx ? "if not sobj then return {} end " : "") + "return olr_item_codec.read(" + args);
        changed = true;
    };
    if (net)
    {
        auto editor = [&](const xr_string& key, const xr_string& kind, const xr_string& packet, bool full)
        {
            const xr_string suffix = full ? "_full" : "";
            const auto args = packet + suffix + "_packet,\"" + kind + "\")";
            pair(kind, key + suffix, full, "returnget_sobj" + suffix + "_params(sobj,parse_" + args,
                "returnset_sobj" + suffix + "_params(t,sobj,fill_" + args);
        };
        for (bool full : {false, true})
        {
            editor("item", "item", "item", full);
            editor("ammo", "ammo", "item_ammo", full);
            editor("weapon", "weapon", "item_weapon", full);
        }
        editor("weapon_w_gl", "weapon", "item_weapon_w_gl", true);
    }
    else if (rx)
    {
        pair("weapon", "weapon", false,
            "ifnotsobjthenreturn{}endlocalstpk=net_packet()sobj:STATE_Write(stpk)localsize=stpk:w_tell()"
            "stpk:r_seek(0)localt={}parse_object_packet(t,stpk)parse_visual_packet(t,stpk)"
            "parse_item_packet(t,stpk)parse_item_weapon_packet(t,stpk)returnt",
            "ifsobjthenlocalstpk=net_packet()fill_object_packet(t,stpk)fill_visual_packet(t,stpk)"
            "fill_item_packet(t,stpk)fill_item_weapon_packet(t,stpk)localsize=stpk:w_tell()"
            "stpk:r_seek(0)sobj:STATE_Read(stpk,size)end");
    }
    else
    {
        auto editor = [&](const xr_string& kind)
        {
            const xr_string prefix = module == "xrs_utils" ? "xrs_utils." : "amk.";
            const xr_string local = arc ? "" : prefix;
            const xr_string init = "localstpk=net_packet()localuppk=net_packet()";
            const xr_string seek = "localsize=stpk:w_tell()localsize1=uppk:w_tell()stpk:r_seek(0)uppk:r_seek(0)";
            pair(kind, arc ? "art_container" : kind, true,
                init + "sobj:STATE_Write(stpk)sobj:UPDATE_Write(uppk)" + seek + "localt={}" +
                prefix + "parse_object_packet(t,stpk,uppk,size)" + prefix + "parse_visual_packet(t,stpk,uppk,size)" +
                local + "parse_item_packet(t,stpk,uppk,size)" +
                (arc ? xr_string{} : prefix + "parse_item_" + kind + "_packet(t,stpk,uppk,size)") + "returnt",
                init + prefix + "fill_object_packet(t,stpk,uppk)" + prefix + "fill_visual_packet(t,stpk,uppk)" +
                local + "fill_item_packet(t,stpk,uppk)" +
                (arc ? xr_string{} : prefix + "fill_item_" + kind + "_packet(t,stpk,uppk)") + seek +
                "sobj:STATE_Read(stpk,size)sobj:UPDATE_Read(uppk)");
        };
        if (arc)
            editor("item");
        else
        {
            editor("ammo");
            editor("weapon");
        }
    }
    if (rx && changed)
    {
        // NPC equipment scans only need one field. Keep the original
        // no-server-object fallback and the script's attachment policy.
        const xr_string query = "local flag = get_weapon_data(alife():object(wpn:id())).addon_flags or 0";
        const auto at = text.find(query);
        if (at != text.npos && text.find(query, at + 1) == text.npos)
            text.replace(at, query.size(), "local se = alife():object(wpn:id()) local flag = se and se:olr_addon_flags() or 0");
    }
    return changed ? text : xr_string{};
}
