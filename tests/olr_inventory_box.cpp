// C++17. Arguments: exported scripts directory, private scratch directory.
// Output is for LuaJIT tests only. Never distribute the exported scripts.
#include <cassert>
#include <fstream>
#include <string>
using xr_string = std::string;
#include "../engine/src/xrScriptEngine/olr_inventory_box.hpp"

int main(int argc, char** argv)
{
    assert(argc == 3);
    for (const std::string name : {"amk", "xrs_utils", "m_net_utils"})
    {
        std::ifstream input(std::string(argv[1]) + "/" + name + ".script", std::ios::binary);
        assert(input);
        const std::string source((std::istreambuf_iterator<char>(input)), {});
        auto patched = patch_olr_inventory_box(source, name);
        assert(!patched.empty());
        assert(patch_olr_inventory_box(patched, name).empty());
        assert(patch_olr_inventory_box(source, "other").empty());
        auto partial = source;
        partial.erase(partial.find("\nfunction set_invbox_data"));
        assert(patch_olr_inventory_box(partial, name).empty());
        std::ofstream output(std::string(argv[2]) + "/" + name + ".lua", std::ios::binary);
        output << patched;
        assert(output);
    }
}
