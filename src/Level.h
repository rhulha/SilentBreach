#pragma once
#include "WorldCollision.h"
#include "TextureGen.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

// Counterpart of editor/Level.cs. SBL1 arrays start at the northwest corner.
struct Level {
    enum Surface : unsigned char { Grass, Road, Water, Stone };
    bool custom = false, camp = true;
    WorldPoint spawn{}, offset{}; // compound model was authored around (0,46)
    std::vector<WorldPoint> soldiers;
    std::vector<unsigned char> heights, ground;

    Surface at(float x,float z) const {
        auto cell=[](float v) { return std::clamp(int((120+v)*256/240),0,255); };
        return static_cast<Surface>(ground[cell(-z)*256+cell(x)]);
    }
    Texture mask() const {
        Texture t{{},256,256};
        for(auto s:ground)
            t.data.push_back(TextureGen::rgba(s==Road?255:0,s==Water?255:0,s==Stone?255:0));
        return t;
    }
    bool clearOfObjects(float x,float z) const {
        auto nearby=[&](WorldPoint p){return (x-p.x)*(x-p.x)+(z-p.z)*(z-p.z)<16;};
        if(camp && std::abs(x-offset.x)<26 && std::abs(z-offset.z-41)<31) return false;
        return !nearby(spawn) && std::none_of(soldiers.begin(),soldiers.end(),nearby);
    }
    explicit Level(const std::filesystem::path& path) {
        if(path.empty()) return;
        custom=true;
        std::ifstream in(path,std::ios::binary);
        auto read=[&](void* p,size_t n) {
            if(!in.read(static_cast<char*>(p),n)) throw std::runtime_error("Cannot read level file");
        };
        auto byte=[&]() { unsigned char v; read(&v,1); return v; };
        auto point=[&](float limit) {
            WorldPoint p;
            read(&p.x,4); read(&p.z,4);
            if(!(std::abs(p.x)<=limit && std::abs(p.z)<=limit))
                throw std::runtime_error("Level position outside map");
            return p;
        };
        uint32_t magic;
        read(&magic,4);
        if(magic!=0x314C4253) throw std::runtime_error("Expected SBL1 level");
        heights.resize(129*129); ground.resize(256*256);
        read(heights.data(),heights.size()); read(ground.data(),ground.size());
        if(*std::max_element(ground.begin(),ground.end())>Stone) throw std::runtime_error("Invalid surface");
        spawn=point(116);
        auto flag=byte();
        if(flag>1) throw std::runtime_error("Invalid compound flag");
        camp=flag!=0;
        if(camp) { offset=point(84); offset.z-=46; }
        auto count=byte();
        if(count>30) throw std::runtime_error("Too many soldiers");
        for(int i=0;i<count;++i) soldiers.push_back(point(116));
        if(in.peek()!=EOF) throw std::runtime_error("Unexpected level data");
    }
};
