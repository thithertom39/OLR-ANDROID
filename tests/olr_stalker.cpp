// Usage: exported OLR scripts directory, private output directory.
#include <cassert>
#include <fstream>
#include <string>
using xr_string = std::string;
#include "../engine/src/xrScriptEngine/olr_state_packets.hpp"
int main(int argc, char** argv)
{
    assert(argc == 3);
    for (const std::string name : {"amk", "xrs_utils", "esc", "m_net_utils"})
    {
        std::ifstream input(std::string(argv[1]) + "/" + name + ".script", std::ios::binary);
        std::string src((std::istreambuf_iterator<char>(input)), {});
        auto fixed = patch_olr_creature_packets(src, name);
        assert(!fixed.empty() && patch_olr_creature_packets(fixed, name).empty());
        assert(patch_olr_creature_packets(src, "mod").empty());
        auto tail = patch_olr_state_packets(fixed, name);
        std::ofstream output(std::string(argv[2]) + "/" + name + ".lua", std::ios::binary);
        output << (tail.empty() ? fixed : tail);
        assert(output);
    }
}
