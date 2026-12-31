// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

// The plants of a course that brings some with a shape of their own. Close by
// each of them is drawn as its model. Farther away it is a picture, from the one
// of eight sides that it is seen from. Where the two take turns, they share the
// pixels. Grass has no such picture: it gets lower and ends. People stand on a
// course in the same way: a crowd is a picture of eight of them that always turn
// to the eye. Nothing of the system here.
namespace RallyPlants {

// As plants.bin has them: the foot, how large, which way round, how light and
// warm its leaves are, and which kind of plant it is.
struct Plant { float x,y,z,scale,turn,light,warm,kind; };
static_assert(sizeof(Plant)==32,"A plant of the library has 32 bytes");

struct Part { uint32_t first=0,count=0;int picture=-1;bool cut=false; };        // triangles with one picture
struct Kind {
    std::vector<Part> parts;
    int afar=-1;                                // the picture with its eight sides, or none
    bool crowd=false;                           // eight people instead: a place's turn says which one, from 8 on the other way round
    float near=0,end=0;                         // where its shape ends, and where it does; 0: never
    float half=0,top=0,foot=0;                  // the frame of these sides: half as wide, up to here, from here
};
// What the card gets for each: the same, and how much of it is there.
struct Place { float x,y,z,scale,turn,light,warm,share; };
struct Group { size_t kind;bool afar;uint32_t first,count; };
struct Seen { std::vector<Place> places;std::vector<Group> groups; };

constexpr size_t most=16384;                    // in one look
constexpr float crossing=.15f;                  // the last part of the way to the edge, where shape and picture take turns
constexpr float rings[]={5112,12780,29820};     // what stands within 12, 30 and 70 meters comes first, whatever kind it is

// What is in front of an eye. toScreen has four columns of four numbers, for
// places relative to the eye, as the card gets them.
inline Seen seen(const std::vector<Plant> &plants,const std::vector<Kind> &kinds,const float (&eye)[3],const float (&toScreen)[16]) {
    // The four sides of the view, and the plane of the eye.
    float sides[5][4];
    for(int n=0;n<4;n++){
        const float x=toScreen[4*n],y=toScreen[4*n+1],w=toScreen[4*n+3];
        sides[0][n]=w+x;sides[1][n]=w-x;sides[2][n]=w+y;sides[3][n]=w-y;sides[4][n]=w;
    }
    for(auto &side:sides){
        const float length=std::sqrt(side[0]*side[0]+side[1]*side[1]+side[2]*side[2]);
        if(length>0)for(float &value:side)value/=length;
    }
    struct Found { uint32_t ring,group;float distance;Place place; };
    std::vector<Found> found;
    for(const Plant &p:plants){
        const auto number=(size_t)p.kind;
        const Kind &kind=kinds[number];
        const float x=p.x-eye[0],y=p.y-eye[1],z=p.z-eye[2],distance=std::sqrt(x*x+y*y+z*z);
        const float edge=kind.near*p.scale,end=kind.end*p.scale;
        if(end>0 && distance>=end)continue;
        if(kind.afar<0 && distance>=edge)continue;
        const float middle=y+.5f*(kind.top+kind.foot)*p.scale,radius=p.scale*std::hypot(kind.half,.5f*(kind.top-kind.foot));
        bool outside=false;
        for(const auto &side:sides)outside|=side[0]*x+side[1]*middle+side[2]*z+side[3]<-radius;
        if(outside)continue;
        const float shape=kind.crowd?0:std::clamp((edge-distance)/(crossing*edge),0.f,1.f);
        const auto ring=(uint32_t)(std::upper_bound(std::begin(rings),std::end(rings),distance)-rings);
        const Place here={p.x,p.y,p.z,p.scale,p.turn,p.light,p.warm,shape};
        if(kind.afar<0){
            // It gets lower towards its end.
            Place low=here;low.scale*=shape*(2-shape);low.share=1;
            found.push_back({ring,(uint32_t)(2*number),distance,low});
            continue;
        }
        if(shape>0)found.push_back({ring,(uint32_t)(2*number),distance,here});
        if(shape<1)found.push_back({ring,(uint32_t)(2*number+1),distance,here});
    }
    // What is closest matters most, and it hides what is behind it. So the kinds of
    // one ring come after each other, and then those of the next one.
    const auto closer=[](const Found &a,const Found &b){return a.distance<b.distance;};
    if(found.size()>most){std::nth_element(found.begin(),found.begin()+most,found.end(),closer);found.resize(most);}
    std::sort(found.begin(),found.end(),[&](const Found &a,const Found &b){return a.ring!=b.ring?a.ring<b.ring:a.group!=b.group?a.group<b.group:closer(a,b);});
    Seen result;
    result.places.reserve(found.size());
    for(size_t n=0;n<found.size();n++){
        const Found &f=found[n];
        if(!n || found[n-1].ring!=f.ring || found[n-1].group!=f.group)result.groups.push_back({f.group/2,f.group%2==1,(uint32_t)n,0});
        result.groups.back().count++;result.places.push_back(f.place);
    }
    return result;
}

} // namespace RallyPlants
