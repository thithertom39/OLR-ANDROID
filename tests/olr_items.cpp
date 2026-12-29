// Usage: exported OLR scripts and a private scratch folder, C++17.
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <string>
using xr_string = std::string;
#include "../engine/src/xrScriptEngine/olr_item_editors.hpp"
#include "../engine/src/xrScriptEngine/olr_state_packets.hpp"
int main(int argc, char** argv)
{
    assert(argc == 3);
    for (const std::string name : {"amk","xrs_utils","m_net_utils","rx_utils","arc_containers","arc_1containers","arc_8containers"})
    {
        std::ifstream input(std::string(argv[1]) + "/" + name + ".script",std::ios::binary);
        assert(input);
        std::string src((std::istreambuf_iterator<char>(input)),{});
        auto result = patch_olr_item_editors(src, name);
        int count = 0;
        for (auto at = result.find("olr_item_codec.read"); at != result.npos; at = result.find("olr_item_codec.read",at+1))
            ++count;
        std::cout << name << " pairs=" << count << std::endl;
        assert(count == (name=="m_net_utils" ? 7 : name=="amk" || name=="xrs_utils" ? 2 : 1));
        assert(std::count(src.begin(),src.end(),'\n')==std::count(result.begin(),result.end(),'\n'));
        assert(patch_olr_item_editors(result,name).empty() && patch_olr_item_editors(src,"custom").empty());
        if (name=="rx_utils")
        {
            src.insert(src.find("fill_item_weapon_packet(t,stpk)"),"custom_hook() ");
            assert(patch_olr_item_editors(src,name).empty());
        }
        auto creatures=patch_olr_creature_packets(result,name);
        if(!creatures.empty()) result=creatures;
        auto tail=patch_olr_state_packets(result,name);
        if(!tail.empty()) result=tail;
        std::ofstream output(std::string(argv[2])+"/"+name+".lua",std::ios::binary);
        output<<result;
        assert(output);
    }
}
