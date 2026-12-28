// SPDX-License-Identifier: GPL-3.0-only
// Dust, smoke, snow and clods in the air, as one eye sees them at one moment. The game
// says where each comes from (Rally/dust.hpp). Here it becomes a small painting that
// looks at the eye. World.metal draws it.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "dust.hpp"

namespace RallyDust {
// The pictures: nine clouds of dust and nine of snow, sixteen clods of earth and sixteen lumps of snow.
inline constexpr unsigned clouds=9,clods=16;
inline constexpr float nearest=160;             // units before the eye

// As in World.metal.
struct Grain {
    float place[4];     // from the eye; from the middle to the edge
    float color[4];     // and how much of what is behind it hides
    float look[4];      // its picture, and for a cloud a second one, and how far it has dissolved
    float turn[4];      // of both pictures, each as its cosine and sine
};

// Numbers from 0 to 1 that belong to a grain and never change.
struct Own {
    uint32_t seed;
    float next(){seed=(seed^seed>>15)*0x2c1b3c6du;seed=(seed^seed>>12)*0x297a2d39u;seed^=seed>>15;return (float)(seed>>8)/(float)(1<<24);}
};

// All that can be seen: first the clouds, then the clods, and of both the farthest first.
struct Air { std::vector<Grain> grains;size_t clouds=0; };
inline Air seen(const std::vector<rally::Grain> &all,double clock,rally::Vec3 eye,rally::Vec3 ahead) {
    struct Found { bool clod;float distance;Grain grain; };
    std::vector<Found> found;found.reserve(all.size());
    for(const auto &g:all){
        const float life=(float)((clock-g.born)/g.lasts),t=(float)(clock-g.born);
        if(life<0 || life>=1)continue;
        const rally::Vec3 at=g.place_at(clock)-eye;
        const float distance=at.x*ahead.x+at.y*ahead.y+at.z*ahead.z,size=g.size_at(clock);
        if(distance<nearest)continue;
        // What would cover a good part of the view thins out, and so does a clod that would look like a rock. Nobody wants to look through it, and it costs the most.
        const float most=g.cloud()?.2f:.004f,wide=std::clamp((size/distance/most-1)/.95f,0.f,1.f),room=1-wide*wide*(3-2*wide);
        if(room<.02f)continue;
        Own own{g.number*2654435761u+1};
        const bool snow=g.look==rally::Grain::kPowder || g.look==rally::Grain::kSnow;
        const float kinds=(float)(g.cloud()?clouds:clods),first=snow?kinds:0,picture=first+std::min(std::floor(own.next()*kinds),kinds-1);
        const float way=own.next()<.5f?-1.f:1.f,start=6.2831853f*own.next();
        Grain one={{at.x,at.y,at.z,size},{(float)(g.color>>16&255)/255,(float)(g.color>>8&255)/255,(float)(g.color&255)/255,room},{picture,0,0,0},{1,0,1,0}};
        float turn=start+way*(6+9*own.next())*t,back=0;
        if(g.cloud()){
            // Both pictures turn slowly, one against the other, so no two moments look the same.
            one.look[1]=first+std::min(std::floor(own.next()*kinds),kinds-1);
            one.look[2]=life*std::sqrt(life);
            one.color[3]=g.thick*room*std::min(life/.03f,1.f)*(1-life*life);
            turn=start+way*.45f*t;back=6.2831853f*own.next()-way*.8f*t;
        }
        one.turn[0]=std::cos(turn);one.turn[1]=std::sin(turn);one.turn[2]=std::cos(back);one.turn[3]=std::sin(back);
        found.push_back({!g.cloud(),distance,one});
    }
    std::sort(found.begin(),found.end(),[](const Found &a,const Found &b){return a.clod!=b.clod?b.clod:a.distance>b.distance;});
    Air air;air.grains.reserve(found.size());
    for(const Found &one:found){air.grains.push_back(one.grain);air.clouds+=!one.clod;}
    return air;
}
}
