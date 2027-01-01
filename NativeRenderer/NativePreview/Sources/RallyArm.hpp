// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RallyGround.hpp"
#include <deque>

// What the camera behind a car hangs on. It keeps its distance and its height, as
// the race wants it, as long as it hangs in the air. Where the ground beside the
// road is higher than that, it goes the way that the car came: where a car could
// drive there is room for a camera. Nothing of the system here.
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
        const RallyGround::Map map=around(road,most);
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
    // Close around the road, where a camera can come. The land goes on for miles: on a map
    // of all of it a bank and the road beside it would be one.
    static RallyGround::Map around(const std::vector<RallyGround::Corner> &road,int most) {
        constexpr float rim=20*426;
        RallyGround::Map map;
        if(road.empty())return map;
        const auto x=std::minmax_element(road.begin(),road.end(),[](const auto &a,const auto &b){return a.x<b.x;}),
                   z=std::minmax_element(road.begin(),road.end(),[](const auto &a,const auto &b){return a.z<b.z;});
        map.left=x.first->x-rim;map.top=z.first->z-rim;
        const float wide=x.second->x+rim-map.left,deep=z.second->z+rim-map.top;
        map.texel=std::max({wide/most,deep/most,48.f});
        map.width=(int)std::ceil(wide/map.texel);map.height=(int)std::ceil(deep/map.texel);
        return map;
    }
};

// How the camera hangs: how far it swung round the car, in radians, how much higher it is
// than the race wants it, and the share of its distance that is left to it. As a rule
// nothing, nothing and all.
struct Hang { float turn=0,lift=0,share=1; };

inline RallyGround::Corner swung(RallyGround::Corner car,RallyGround::Corner eye,float turn) {
    const float c=std::cos(turn),s=std::sin(turn),x=eye.x-car.x,z=eye.z-car.z;
    return {car.x+x*c-z*s,eye.y,car.z+x*s+z*c};
}

// How much higher the camera must be there, for the car to be seen over the ground.
inline float over(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye) {
    constexpr int steps=16;
    constexpr float middle=130;                         // of the car, above the road
    constexpr float beside=700;                         // here the car itself stands. The map is coarse, and a bank beside the car would seem to be under it
    const float length=std::hypot(eye.x-car.x,eye.z-car.z),base=car.y+middle;
    float high=eye.y;
    for(int n=1;n<=steps && ground.width;n++){
        const float share=(float)n/steps;
        if(share*length<=beside)continue;
        const float at=ground.at(car.x+(eye.x-car.x)*share,car.z+(eye.z-car.z)*share);
        if(at!=Ground::none)high=std::max(high,base+(at+30+120*share-base)/share);
    }
    return high-eye.y;
}

// Up, if that is enough. With its back to a wall it comes closer and looks down on the car,
// but never so close that the car would fill the picture.
inline Hang above(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye) {
    constexpr float little=250,nearest=1100;            // units
    const float length=std::hypot(eye.x-car.x,eye.z-car.z);
    Hang found={0,over(ground,car,eye),1};
    if(found.lift<=little)return found;
    float price=2*found.lift;
    for(float share=.9f;share>.35f;share-=.1f){
        const RallyGround::Corner there={car.x+(eye.x-car.x)*share,eye.y,car.z+(eye.z-car.z)*share};
        const float away=share*length,lift=std::max(over(ground,car,there),car.y+130+std::sqrt(std::max(0.f,nearest*nearest-away*away))-eye.y),here=2*lift+length-away;
        if(here<price){price=here;found={0,lift,share};}
    }
    return found;
}

// Where the car was. Short stretches of it, the newest last.
class Way {
    static constexpr float stretch=60,longest=2600;
    std::deque<RallyGround::Corner> places;
    static float between(const RallyGround::Corner &a,const RallyGround::Corner &b) {return std::hypot(a.x-b.x,a.z-b.z);}
public:
    void leave(RallyGround::Corner car) {places.assign(1,car);}
    void go(RallyGround::Corner car) {
        if(places.empty() || between(places.back(),car)>1000)return leave(car);
        if(between(places.back(),car)<stretch)return;
        places.push_back(car);
        while(places.size()>longest/stretch)places.pop_front();
    }
    // How far the camera has to swing round the car to hang where the car was, as far away from it
    // as now. Nothing where the car has not come so far yet, or not from about there.
    float turn(RallyGround::Corner car,RallyGround::Corner eye)const {
        const float length=between(car,eye);RallyGround::Corner nearer=car;float a=0;
        for(auto place=places.rbegin();place!=places.rend();++place){
            const float b=between(car,*place);
            if(b>=length && b>a){
                const float share=(length-a)/(b-a),x=nearer.x+(place->x-nearer.x)*share-car.x,z=nearer.z+(place->z-nearer.z)*share-car.z,
                            u=eye.x-car.x,v=eye.z-car.z,turn=std::atan2(u*z-v*x,u*x+v*z),far=std::clamp((std::fabs(turn)-1.2f)/.5f,0.f,1.f);
                return turn*(1-far);
            }
            nearer=*place;a=b;
        }
        return 0;
    }
};

// The part of a turn that is enough to see the car over the ground.
inline float share(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye,float turn) {
    constexpr int steps=8;constexpr float fine=40;      // so much higher is not worth it
    float before=over(ground,car,eye);
    if(before<=fine)return 0;
    for(int n=1;n<=steps;n++){
        const float here=over(ground,car,swung(car,eye,turn*n/steps));
        if(here<=fine)return (n-1+(before-fine)/(before-here))/steps;
        before=here;
    }
    return 1;
}

// It sees a moment ahead that it has to get out of the way, goes there without a jolt, and comes back as softly.
class Arm {
    static constexpr float ahead=.35f;                  // seconds
    Way way;Hang now,pace={0,0,0};RallyGround::Corner lastCar{},lastEye{};double last=0;int cuts=-1;
    // Towards a goal that moves, without any sudden change of pace: a spring that does not swing over.
    static void towards(float &value,float &pace,float goal,float time,float seconds) {
        const float w=2/time,x=w*seconds,keep=1/(1+x+.48f*x*x+.235f*x*x*x),off=value-goal,push=(pace+w*off)*seconds;
        pace=(pace-w*push)*keep;value=goal+(off+push)*keep;
    }
public:
    // At a time in seconds. After a cut there is nothing to come from.
    Hang follow(const Ground &ground,RallyGround::Corner car,RallyGround::Corner eye,double at,int cut) {
        const float seconds=(float)(at-last);
        if(cut!=cuts || seconds<0 || seconds>1){
            way.leave(car);pace={0,0,0};now=above(ground,car,eye);
        }else{
            way.go(car);
            const float soon=seconds>0?std::min(ahead/seconds,100.f):0;
            const auto later=[&](const RallyGround::Corner &from,const RallyGround::Corner &to){
                const float way=std::hypot(to.x-from.x,to.z-from.z),on=std::min(soon,900/std::max(way,1.f));     // never far away
                return RallyGround::Corner{to.x+(to.x-from.x)*on,to.y+(to.y-from.y)*on,to.z+(to.z-from.z)*on};
            };
            // As far round as the ground is in the way: now, or where both will be in a moment.
            const float turn=way.turn(car,eye),part=std::max(share(ground,car,eye,turn),share(ground,later(lastCar,car),later(lastEye,eye),turn));
            towards(now.turn,pace.turn,part*turn,.45f,seconds);
            const Hang goal=above(ground,car,swung(car,eye,now.turn));
            towards(now.lift,pace.lift,goal.lift,.35f,seconds);towards(now.share,pace.share,goal.share,.35f,seconds);
        }
        last=at;cuts=cut;lastCar=car;lastEye=eye;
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
