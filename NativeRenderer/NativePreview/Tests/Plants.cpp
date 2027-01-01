// SPDX-License-Identifier: GPL-3.0-only
// Which plants are drawn, and how (RallyPlants.hpp), without a Mac: what is
// close has its shape, what is far its picture, and nothing behind the eye.
#include "../Sources/RallyPlants.hpp"
#include <cassert>
#include <cstdio>
#include <set>
#include <tuple>

using namespace RallyPlants;

int main() {
    // An eye at the origin that looks along -z, as wide as it is high: a right angle.
    const float eye[3]={0,0,0},toScreen[16]={1,0,0,0, 0,1,0,0, 0,0,0,-1, 0,0,128,0};
    Kind tree;tree.parts={{0,30,0,false},{30,60,1,true}};tree.afar=2;tree.near=10000;tree.half=1000;tree.top=3000;
    Kind grass;grass.parts={{90,6,3,true}};grass.near=4000;grass.end=4200;grass.half=200;grass.top=400;
    Kind people;people.afar=4;people.crowd=true;people.half=200;people.top=800;
    const std::vector<Kind> kinds={tree,grass,people};
    const auto look=[&](const std::vector<Plant> &plants){return seen(plants,kinds,eye,toScreen);};

    {   // close by the shape alone, far away the picture alone, and both on the last part of the way
        const auto near=look({{0,0,-5000,1,0,1,0,0}}),far=look({{0,0,-20000,1,0,1,0,0}}),both=look({{0,0,-9250,1,0,1,0,0}});
        assert(near.groups.size()==1 && !near.groups[0].afar && near.places[0].share==1);
        assert(far.groups.size()==1 && far.groups[0].afar && far.places[0].share==0);
        assert(both.groups.size()==2 && !both.groups[0].afar && both.groups[1].afar);
        assert(both.places[0].share==both.places[1].share && std::fabs(both.places[0].share-.5f)<1e-4f);
        // A plant of twice the size keeps its shape for twice as long.
        assert(!look({{0,0,-15000,2,0,1,0,0}}).groups[0].afar);
    }
    {   // nothing behind the eye or beside the view, but what still reaches into it
        assert(look({{0,0,5000,1,0,1,0,0}}).places.empty());
        assert(look({{9000,0,-5000,1,0,1,0,0}}).places.empty() && look({{0,-10000,-5000,1,0,1,0,0}}).places.empty());
        assert(look({{5900,0,-5000,1,0,1,0,0}}).places.size()==1);
    }
    {   // grass ends, and before that it gets lower
        const auto full=look({{0,0,-2000,1,0,1,0,1}}),low=look({{0,0,-3700,1,0,1,0,1}});
        assert(full.places[0].scale==1 && low.places[0].scale>.3f && low.places[0].scale<.9f && low.places[0].share==1);
        assert(look({{0,0,-4100,1,0,1,0,1}}).places.empty());
    }
    {   // so does a low bush that has a picture from afar, if it ends somewhere; a tree never does
        Kind bush=tree;bush.near=2000;bush.end=8000;
        const auto at=[&](float away){return seen({{0,0,-away,1,0,1,0,0}},{bush},eye,toScreen);};
        assert(at(1000).places[0].scale==1 && at(5000).places[0].scale==1 && at(5000).groups[0].afar);
        assert(at(7600).places[0].scale>.3f && at(7600).places[0].scale<.9f && at(7990).places[0].scale<.05f && at(8100).places.empty());
        assert(look({{0,0,-200000,1,0,1,0,0}}).places[0].scale==1);
    }
    {   // people are pictures wherever they stand, and keep who they are
        for(float away:{200.f,3000.f,60000.f}){
            const auto one=look({{0,0,-away,1,11,1,0,2}});
            assert(one.groups.size()==1 && one.groups[0].afar && one.places[0].share==0 && one.places[0].turn==11);
        }
        assert(look({{0,0,3000,1,0,1,0,2}}).places.empty());
        // Their number also says how the ground below them leans, and that stays too.
        const float leaning=3+16*(40+64*22);
        assert(look({{0,0,-3000,1,leaning,1,0,2}}).places[0].turn==leaning);
    }
    {   // one group for each kind and way in a ring, the closest first, ring after ring, and every plant in one of them
        std::vector<Plant> plants;
        for(int n=0;n<400;n++)plants.push_back({(float)(n*37%3000-1500),0,-(float)(500+n*61%24000),1,.1f*n,1,0,(float)(n%2)});
        const auto all=look(plants);
        std::set<std::tuple<size_t,size_t,bool>> known;size_t next=0,last=0;
        const auto away=[&](uint32_t n){const Place &p=all.places[n];return std::hypot(p.x,p.y,p.z);};
        for(const auto &group:all.groups){
            size_t ring=0;
            while(ring<std::size(rings) && away(group.first)>=rings[ring])ring++;
            assert(ring>=last && known.insert({ring,group.kind,group.afar}).second && group.first==next && group.count);
            next+=group.count;last=ring;
            for(uint32_t n=group.first+1;n<group.first+group.count;n++)assert(away(n-1)<=away(n)+.01f);
            assert(ring==std::size(rings) || away(group.first+group.count-1)<rings[ring]);
        }
        assert(last==2);
        assert(next==all.places.size() && all.places.size()>200);
    }
    {   // too many: those farthest away are left out
        std::vector<Plant> plants;
        for(size_t n=0;n<most+500;n++)plants.push_back({0,0,-1000-(float)n,1,0,1,0,0});
        const auto all=look(plants);
        assert(all.places.size()==most);
        for(const auto &p:all.places)assert(p.z>=-1000-(float)most);
    }
    puts("Plants: shape and picture, sides of the view, grass, people, groups, most of them passed");
}
