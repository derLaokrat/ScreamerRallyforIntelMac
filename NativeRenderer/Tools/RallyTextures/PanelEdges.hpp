// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <simd/simd.h>
#include <vector>

// Offline only. Always read from the unmodified atlases. A panel can touch
// several others and its correction must be independent of bake order.
namespace panel {
using simd::float2;
using simd::float4;
struct Map {
    const uint8_t *rgba;
    int w,h;
    float4 at(int x,int y) const {
        auto p=rgba+4*(std::clamp(y,0,h-1)*w+std::clamp(x,0,w-1));
        return float4{float(p[0]),float(p[1]),float(p[2]),float(p[3])};
    }
    float4 read(float2 p) const {
        int x=int(floorf(p.x)), y=int(floorf(p.y));
        float2 f=p-float2{float(x),float(y)};
        return simd_mix(simd_mix(at(x,y),at(x+1,y),f.x),
                        simd_mix(at(x,y+1),at(x+1,y+1),f.x),f.y);
    }
    float2 texel(float x,float y) const {return float2{x*w,y*h}/256.f-.5f;}
};
struct Segment {
    float2 a,b;
    float2 sample(float t) const {return a+(b-a)*t;}
};
struct Stats {
    double difference=0;
    size_t samples=0;
    double mean() const {return difference/std::max(size_t(1),samples);}
};
static void compare(Map a,Segment u,Map b,Segment v,Stats &stats) {
    int n=int(std::ceil(std::min(simd_length(u.b-u.a),simd_length(v.b-v.a))));
    for(int i=0;i<n;i++){
        float t=(i+.5f)/n;
        float4 x=a.read(u.sample(t)),y=b.read(v.sample(t));
        if(std::min(x.w,y.w)<250.f)continue;
        stats.difference+=simd_reduce_add(simd_abs(x.xyz-y.xyz))/3.f;
        ++stats.samples;
    }
}
struct Correction {
    float weight=0;
    uint8_t rgb[3]={};
};
static void match(Map current, Map intact, Segment u, Map other, Segment v,
                  std::vector<Correction> &patch) {
    float2 direction=u.b-u.a;
    float len2=simd_length_squared(direction);
    if(len2<4 || simd_length_squared(v.b-v.a)<4)return;
    // Taper into the panel within two original texels. Keep contrasting
    // details such as a lamp against white paint sharp at the join.
    constexpr int radius=16;
    float2 lo=simd_min(u.a,u.b)-radius, hi=simd_max(u.a,u.b)+radius;
    for(int y=std::max(0,int(lo.y));y<=std::min(current.h-1,int(hi.y));y++){
        for(int x=std::max(0,int(lo.x));x<=std::min(current.w-1,int(hi.x));x++){
            float2 pixel={float(x),float(y)};
            float t=std::clamp(simd_dot(pixel-u.a,direction)/len2,0.f,1.f);
            float2 p=u.sample(t);
            float distance=simd_distance(pixel,p);
            if(distance>=radius)continue;
            float4 from=intact.read(p),to=other.read(v.sample(t)),base=current.at(x,y);
            if(std::min({from.w,to.w,base.w})<250.f)continue;
            float contrast=simd_reduce_max(simd_abs(from.xyz-to.xyz));
            float width=radius-12.f*std::clamp((contrast-45.f)/135.f,0.f,1.f);
            float f=std::clamp((width-distance)/(width-1.25f),0.f,1.f);
            // A brake lamp or a dent must survive, even on a panel boundary.
            float change=simd_reduce_max(simd_abs(base.xyz-intact.at(x,y).xyz));
            float w=f*f*(3.f-2.f*f)*std::clamp(1.f-change/45.f,0.f,1.f);
            auto &entry=patch[y*current.w+x];
            if(w<=entry.weight)continue;
            float4 color=simd_mix(base,(from+to)*.5f,w);
            entry.weight=w;
            for(int c=0;c<3;c++)entry.rgb[c]=uint8_t(std::round(color[c]));
        }
    }
}
} // namespace panel
