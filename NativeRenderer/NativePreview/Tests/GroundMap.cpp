// SPDX-License-Identifier: GPL-3.0-only
// The map for the shade between walls and ground, tried on an authored course
// without a Mac: a sloping meadow, a wall across it and a bridge above it.
#undef NDEBUG
#include "../Sources/RallyGround.hpp"
#include <cassert>
#include <cstdio>

using namespace RallyGround;

namespace {

float slope(float x) {return 1000+x/50;}
void quad(std::vector<Triangle> &to,const Corner &a,const Corner &b,const Corner &c,const Corner &d) {
    to.push_back({a,b,c});to.push_back({a,c,d});
}
struct Reading { float height,close; };
Reading read(const Map &map,float x,float z) {
    const int i=(int)std::floor((x-map.left)/map.texel),j=(int)std::floor((z-map.top)/map.texel);
    assert(i>=0 && j>=0 && i<map.width && j<map.height);
    const uint16_t *at=map.pixels.data()+2*((size_t)j*map.width+i);
    return {map.lowest+at[0]/65535.f*map.range,at[1]/65535.f};
}

} // namespace

int main() {
    std::vector<Triangle> grounds,walls;
    quad(grounds,{0,slope(0),0},{40000,slope(40000),0},{40000,slope(40000),30000},{0,slope(0),30000});
    walls=grounds;
    // A wall over the meadow at x=20000, from one end to the middle, and a bridge high above.
    quad(walls,{20000,slope(20000)-40,0},{20000,slope(20000)+400,0},{20000,slope(20000)+400,15000},{20000,slope(20000)-40,15000});
    quad(walls,{30000,slope(30000)+900,0},{30000,slope(30000)+1300,0},{30000,slope(30000)+1300,30000},{30000,slope(30000)+900,30000});
    const Map map=build(grounds,walls,1024);
    assert(!map.empty() && map.width<=1024 && map.height<=1024);
    assert(map.pixels.size()==2*(size_t)map.width*map.height);
    for(float x=500;x<40000;x+=1500)for(float z=500;z<30000;z+=1500)
        assert(std::fabs(read(map,x,z).height-slope(x))<2);
    // The ground goes on a little beyond its edge, for what stands there.
    assert(std::fabs(read(map,-map.texel,9000).height-slope(0))<3);
    assert(read(map,20000,7000).close>.7f);
    assert(read(map,20000-map.texel,7000).close>.4f);
    assert(read(map,20000-6*map.texel,7000).close==0);
    assert(read(map,20000+6*map.texel,7000).close==0);
    assert(read(map,20000,22000).close==0);
    // What does not reach down to the ground casts no shade on it.
    assert(read(map,30000,7000).close==0);
    // Courses without ground, or with one that has no extent, get no map.
    assert(build({},walls).empty());
    assert(build({{{0,5,0},{0,5,0},{0,5,0}}},walls).empty());
    // A larger course keeps to the size that was asked for.
    for(auto &t:grounds)for(Corner *c:{&t.a,&t.b,&t.c}){c->x*=12;c->z*=12;}
    const Map large=build(grounds,walls);
    assert(large.width<=2048 && large.height<=2048 && large.texel>200);
    std::puts("Ground map OK");
}
