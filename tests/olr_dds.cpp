// Host-only. olr_dxt.inc is extracted from glTexture.cpp by olr_dds.ps1.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
#include <gli/gli.hpp>
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"
using u8 = std::uint8_t;
using u32 = std::uint32_t;
#define CopyMemory std::memcpy
#include "olr_dxt.inc"

// Independent alpha oracle for BC1, explicit 4-bit BC2 and interpolated BC3.
int alpha(const u8* p, FastDxtKind kind, int i)
{
    uint64_t block=0;
    std::memcpy(&block,p,8);
    if (kind==FastDxtKind::BC1)
        return (block&65535)<=((block>>16)&65535) && ((block>>(32+2*i))&3)==3 ? 0 : 255;
    if (kind==FastDxtKind::BC2)
        return ((block>>(4*i))&15)*17;
    int index=(block>>(16+3*i))&7;
    if (index<2) return p[index];
    int n=p[0]>p[1]?7:5;
    if (index>n) return index==6?0:255;
    return ((n+1-index)*p[0]+(index-1)*p[1])/n;
}
int main(int argc,char** argv)
{
    assert(argc==2);
    unsigned count=0,bad=0,dxt=0,trans=0,pitch=0,levels=0;
    uint64_t pixels=0;
    for (auto& entry: std::filesystem::recursive_directory_iterator(argv[1]))
    {
        auto ext=entry.path().extension();
        if (ext!=".dds" && ext!=".DDS") continue;
        ++count;
        std::ifstream f(entry.path(),std::ios::binary|std::ios::ate);
        std::vector<char> raw(f.tellg());
        f.seekg(0);
        f.read(raw.data(),raw.size());
        auto src=gli::load_dds(raw.data(),raw.size());
        if (src.empty()) { std::cout<<"rejected "<<entry.path()<<std::endl; ++bad; continue; }
        if(entry.path().filename()=="light.dds" && entry.path().parent_path().filename()=="effects")
        {
            assert(src.levels()==1 && src.size()==16384 && !memcmp(src.data(),raw.data()+128,src.size()));
            assert(gli::load_dds(raw.data(),raw.size()-1).empty());
            raw.push_back(0);
            assert(gli::load_dds(raw.data(),raw.size()).empty());
            std::cout<<"PASS effects/light and size guards"<<std::endl;
        }
        auto kind=fast_dxt_kind(src.format());
        if (kind==FastDxtKind::None)
        {
            gli::detail::dds_header h{};
            std::memcpy(&h,raw.data()+4,sizeof(h));
            if (!gli::is_compressed(src.format()) && (h.Flags&8) && h.Pitch>h.Width*gli::block_size(src.format()))
                { std::cout<<"pitch "<<entry.path()<<std::endl; ++pitch; }
            continue;
        }
        bool volume=src.target()==gli::TARGET_3D;
        assert(!volume || src.extent().z==1);
        ++dxt;
        gli::texture dst;
        if (volume) dst=gli::convert(gli::texture3d(src),gli::FORMAT_RGBA8_UNORM_PACK8);
        else dst=fast_dxt_decode(src);
        assert(!dst.empty() && dst.faces()==src.faces() && dst.levels()==src.levels());
        bool transparent=false;
        for (size_t face=0;face<src.faces();++face)
        for (size_t level=0;level<src.levels();++level)
        {
            ++levels;
            unsigned w=src.extent(level).x,h=src.extent(level).y;
            auto data=static_cast<const u8*>(src.data(0,face,level));
            auto rgba=static_cast<const u8*>(dst.data(0,face,level));
            std::vector<u8> tmp(w*4*32);
            for (unsigned y=0;!volume && y<h;y+=32)
            {
                unsigned rows=std::min(32u,h-y);
                fast_dxt_rows(kind,src,face,level,y,rows,tmp.data());
                assert(!memcmp(tmp.data(),rgba+w*y*4,w*rows*4));
            }
            for (unsigned y=0;y<h;++y)
            for (unsigned x=0;x<w;++x)
            {
                auto p=data+((y/4)*((w+3)/4)+x/4)*(kind==FastDxtKind::BC1?8:16);
                int a=rgba[4*(w*y+x)+3];
                transparent|=a<255;
                if (std::abs(a-alpha(p,kind,4*(y%4)+x%4))>1)
                    { std::cerr<<"alpha mismatch "<<entry.path()<<" "<<level<<" "<<x<<" "<<y<<std::endl; return 1; }
            }
            pixels+=uint64_t(w)*h;
        }
        trans+=transparent;
    }
    std::cout<<"DDS="<<count<<" rejected="<<bad<<" pitch="<<pitch<<" DXT="<<dxt<<" nonopaque="<<trans
             <<" mip_faces="<<levels<<" alpha_pixels="<<pixels<<std::endl;
    return (!count || bad || !dxt);
}
