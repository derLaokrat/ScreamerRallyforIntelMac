// SPDX-License-Identifier: GPL-3.0-only
// The map for the shade between walls and ground, tried on an authored course
// without a Mac: a sloping meadow, a wall across it, a bridge above it and a
// house with grass on its roof.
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
    quad(grounds,{5000,slope(5000)+1200,20000},{7000,slope(5000)+1200,20000},{7000,slope(5000)+1200,22000},{5000,slope(5000)+1200,22000});
    quad(walls,{5100,slope(5100)-50,20100},{6900,slope(6900)-50,20100},{6900,slope(5000)+1200,20100},{5100,slope(5000)+1200,20100});
    const std::vector<Corner> road={{1000,slope(1000),1000},{12000,slope(12000)+30,9000}};
    const Map map=build(grounds,walls,road,1024);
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
    // A roof is no ground, and the house stands on the meadow below it.
    assert(read(map,6000,20100).close>.7f);
    // Far away from the ground there is none: far below everything.
    const std::vector<Corner> foot={{500,slope(500),500}};
    const Map corner=build({{{0,slope(0),0},{9000,slope(9000),0},{0,slope(0),9000}}},walls,foot,1024);
    assert(read(corner,8500,8500).height<slope(0)-900 && std::fabs(read(corner,2000,2000).height-slope(2000))<2);
    // Courses without ground, without a road on it, or with one that has no extent, get no map.
    assert(build({},walls,road).empty());
    assert(build(grounds,walls,{}).empty() && build(grounds,walls,{{1000,90000,1000}}).empty());
    assert(build({{{0,5,0},{0,5,0},{0,5,0}}},walls,road).empty());
    // A larger course keeps to the size that was asked for.
    for(auto &t:grounds)for(Corner *c:{&t.a,&t.b,&t.c}){c->x*=12;c->z*=12;}
    {   // a tree darkens the ground around its foot, and none that is far above or below
        const std::vector<Shade> shades={{4000,slope(4000),4000,900,.8f},{7000,90000,4000,900,.8f}};
        const Map shaded=build(grounds,walls,road,1024,shades);
        const auto dark=[&](const Map &m,float x,float z){return m.pixels[2*((size_t)((z-m.top)/m.texel)*m.width+(size_t)((x-m.left)/m.texel))+1]/65535.f;};
        assert(dark(shaded,4000,4000)>dark(map,4000,4000) && dark(shaded,4000,4000)>.7f);
        assert(dark(shaded,5200,4000)==dark(map,5200,4000) && dark(shaded,7000,4000)==dark(map,7000,4000));
    }
    const Map large=build(grounds,walls,road);
    assert(large.width<=2048 && large.height<=2048 && large.texel>200);
    std::puts("Ground map OK");
}
