// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RallyGround.hpp"

// What the camera behind a car hangs on. It keeps its distance and its height, as
// the race wants it, as long as it hangs in the air. Where the ground beside the
// road is higher than that, it is lifted over it or comes closer to the car.
// Nothing of the system here.
namespace RallyArm {

// All that a camera must not dive into: the ground that is reached from the road,
// and beyond it whatever is highest, rocks, roofs or land. A bridge or a tunnel
// above the road is not in it.
class Ground {
public:
    static constexpr float none=RallyGround::Levels::none;
    int width=0,height=0;
    float left=0,top=0,texel=1;

    static Ground build(const std::vector<RallyGround::Triangle> &solid,const std::vector<RallyGround::Triangle> &land,
                        const std::vector<RallyGround::Corner> &road,int most=2048) {
        const RallyGround::Map map=RallyGround::frame(solid,most);
        Ground ground;
        if(!map.width)return ground;
        ground.width=map.width;ground.height=map.height;ground.left=map.left;ground.top=map.top;ground.texel=map.texel;
        ground.heights=RallyGround::reachable(solid,road,map);
        std::vector<float> beyond(ground.heights.size(),none);
        for(const auto *all:{&solid,&land})
            RallyGround::eachHeight(*all,map,[&](int x,int z,float at){auto &known=beyond[(size_t)z*map.width+x];known=std::max(known,at);},.1f);
        for(size_t n=0;n<beyond.size();n++)if(ground.heights[n]==none)ground.heights[n]=beyond[n];
        return ground;
    }
    // Between the pixels, of those that are known.
    float at(float x,float z)const {
        const float u=(x-left)/texel-.5f,v=(z-top)/texel-.5f;const int i=(int)std::floor(u),j=(int)std::floor(v);
        float sum=0,weight=0;
        for(int b=0;b<2;b++)for(int a=0;a<2;a++){
            const int m=i+a,n=j+b;
            if(m<0 || n<0 || m>=width || n>=height)continue;
            const float known=heights[(size_t)n*width+m],share=(a?u-i:1-u+i)*(b?v-j:1-v+j);
            if(known!=none){sum+=known*share;weight+=share;}
        }
        return weight>.02f?sum/weight:none;
    }
private:
    std::vector<float> heights;
};

// How the camera hangs: the share of its distance to the car that is left to it, how
// much higher it is than the race wants it, and how far it swung round the car, in
// radians. As a rule all of it, and nothing.
struct Hang { float share=1,lift=0,turn=0; };

inline RallyGround::Corner swung(RallyGround::Corner car,RallyGround::Corner eye,float turn) {
    const float c=std::cos(turn),s=std::sin(turn),x=eye.x-car.x,z=eye.z-car.z;
    return {car.x+x*c-z*s,eye.y,car.z+x*s+z*c};
}

// The best place on the way back to the car from which the car can be seen over the
// ground. Never so close that the car would fill the picture: with its back to a cliff
// it is seen from above.
inline Hang onTheWay(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye,float &price) {
    constexpr int steps=24;
    constexpr float middle=130,nearest=1150;            // of the car, above the road, and how close the camera may come: a car is 1400 long
    constexpr float up=4;                               // a picture that rises is much worse than one that comes closer
    constexpr float beside=700;                         // here the car itself stands. The map is coarse, and a bank beside the car would seem to be under it
    const float length=std::hypot(eye.x-car.x,eye.z-car.z),base=car.y+middle;
    const float closest=std::min(nearest,std::hypot(length,eye.y-base));
    float steep=-1e30f;                                 // of the line of sight that just clears the ground so far
    Hang found;price=1e30f;
    for(int n=1;n<=steps;n++){
        const float share=(float)n/steps,away=share*length;
        const float at=ground.at(car.x+(eye.x-car.x)*share,car.z+(eye.z-car.z)*share);
        if(at!=Ground::none && away>beside)steep=std::max(steep,(at+30+120*share-base)/away);
        if(n<3)continue;
        const float self=at==Ground::none?eye.y:at+30+120*share;      // where it hangs it is never under the ground
        const float high=std::max({eye.y,self,base+steep*away,base+std::sqrt(std::max(0.f,closest*closest-away*away))});
        const float here=length-away+up*(high-eye.y);
        if(here<=price){price=here;found={share,high-eye.y,0};}
    }
    return found;
}
// Beside a bank it swings round the car, to where the road is, before it rises or comes closer.
inline Hang best(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye) {
    constexpr float step=.0873f,most=9;                 // five degrees, and how many of them
    const float length=std::hypot(eye.x-car.x,eye.z-car.z);
    if(length<1 || !ground.width)return {};
    float least=0;Hang found=onTheWay(ground,car,eye,least);
    for(float n=1;n<=most && least>.15f*step*n*length;n++)for(const float turn:{n*step,-n*step}){
        float price=0;Hang hang=onTheWay(ground,car,swung(car,eye,turn),price);
        price+=.15f*step*n*length;
        if(price<least){least=price;found=hang;found.turn=turn;}
    }
    return found;
}

// It gets out of the way soon, and comes back slowly.
class Arm {
    Hang now;double last=0;int cuts=-1;
    static float towards(float from,float to,bool away,double seconds) {
        return from+(to-from)*(float)(1-std::exp(-seconds/(away?.14:.6)));
    }
public:
    // At a time in seconds. After a cut there is nothing to come from.
    Hang follow(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye,double at,int cut) {
        const Hang goal=best(ground,car,eye);
        const double seconds=at-last;
        if(cut!=cuts || seconds<0 || seconds>1)now=goal;
        else now={towards(now.share,goal.share,goal.share<now.share,seconds),towards(now.lift,goal.lift,goal.lift>now.lift,seconds),
                  towards(now.turn,goal.turn,std::abs(goal.turn)>std::abs(now.turn),seconds)};
        last=at;cuts=cut;
        return now;
    }
};

// The eye of the hanging camera, and how much further down it looks to keep the car where it was in the picture.
struct Placed { RallyGround::Corner eye;float down; };
inline Placed place(const Hang &hang,RallyGround::Corner car,RallyGround::Corner eye) {
    const float length=std::hypot(eye.x-car.x,eye.z-car.z);
    const RallyGround::Corner side=swung(car,eye,hang.turn),moved={car.x+(side.x-car.x)*hang.share,eye.y+hang.lift,car.z+(side.z-car.z)*hang.share};
    return {moved,std::atan2(moved.y-car.y,length*hang.share)-std::atan2(eye.y-car.y,length)};
}

} // namespace RallyArm
