"""Run from repo root. Args: private stock scripts and scratch directory. Needs C++17."""
from pathlib import Path
import subprocess
import sys

scripts, out = map(Path, sys.argv[1:])
out.mkdir(exist_ok=True)
engine = Path("engine/src")
def extract(path, start, end):
    src = (engine / path).read_text(encoding="utf-8")
    i = src.index(start)
    j = src.index(end, i)
    return src[i:j+len(end)]

code = r"""
#include <cassert>
#include <vector>
#include <fstream>
#include <string>
#include <iostream>
using xr_string = std::string;
using namespace std;
namespace ALife { using _OBJECT_ID = unsigned; }
struct Node {
    unsigned ID=42, ID_Parent=0, m_tGraphID=1, visits=0, adds=0, clears=0, releases=0;
    bool m_bOnline=true, keep=true;
    Node& objects(){return *this;}
    Node& alife(){return *this;}
    Node& server(){return *this;}
    Node& graph(){return *this;}
    Node* base(){return this;}
    bool can_save(){return keep;}
    void clear_client_data(){++clears;}
    void add(Node* n,unsigned,bool){++n->adds;}
    void remove(Node*,unsigned){}
    void attach(Node& parent,Node* n,unsigned,bool){ n->ID_Parent=parent.ID; }
    void release(Node* n){ ++n->releases; }
    unsigned PerformIDgen(unsigned id){return id+100;}
    Node* object(unsigned id,bool);
};
Node nodes[5], owner;
Node* Node::object(unsigned id,bool){assert(id<5 && ++nodes[id].visits==1);return nodes+id;}
Node& ai(){return owner;}
Node& alife(){return owner;}
using CSE_ALifeDynamicObject = Node;
using CSE_ALifeInventoryItem = Node;
#define smart_cast static_cast
#define R_ASSERT assert
#define VERIFY2(x,y) assert(x)
"""
code += extract("xrScriptEngine/script_engine.cpp", "static xr_string patch_olr_car_menu", "\n}")
for mode, name in enumerate(["dynamic_object","trader_abstract"]):
    code += "\nvoid run%d(const vector<unsigned>& saved_children) {" % mode
    code += "Node* object=&owner; unsigned ID=owner.ID; vector<unsigned> children;\n"
    code += extract("xrGame/alife_"+name+".cpp","    for (const auto childId : saved_children)", "\n    }")
    code += "\n}\n"
code += r"""
int main(int argc, char** argv) {
    for (auto fn : {run0, run1}) {
        fn({});
        for (unsigned mask=0; mask<32; ++mask) {
            for(unsigned i=0;i<5;++i){
                nodes[i]=Node{};
                nodes[i].ID=i;
                nodes[i].keep=(mask>>i)&1;
            }
            fn({4,1,3,0,2});
            for (auto& n:nodes){
                assert(n.visits==1 && !n.m_bOnline && n.releases==!n.keep);
                assert(n.clears==n.keep && n.adds==n.keep && n.ID_Parent==(n.keep?42:0));
            }
        }
    }
    cout<<"PASS offline child loops, 64 masks and 2 empty snapshots\n";
    ifstream file(argv[1], ios::binary);
    string input((istreambuf_iterator<char>(file)),{});
    auto patched=patch_olr_car_menu(input);
    assert(patched.find("box:iterate_inventory_box(")!=string::npos);
    assert(patched.find("box:inv_box_count(")==string::npos);
    assert(patch_olr_car_menu(patched).empty());
    ofstream(argv[2],ios::binary)<<patched;
}
"""
cpp = out/"offline.cpp"
cpp.write_text(code,encoding="utf-8")
exe = out/"offline.exe"
subprocess.run(["g++","-std=c++17",cpp,"-o",exe],check=True)
subprocess.run([exe,scripts/"bind_car.script",out/"bind_car.lua"],check=True)
