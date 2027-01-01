// SPDX-License-Identifier: GPL-3.0-only
// The camera behind a car, on an authored course: a road with a meadow on one
// side and a bank, a cliff and a tunnel on the other.
#undef NDEBUG
#include "../Sources/RallyArm.hpp"
#include <cassert>
#include <cstdio>

using RallyArm::Arm;
using RallyArm::Ground;
using RallyArm::Hang;
using RallyGround::Corner;
using RallyGround::Triangle;

namespace {

void quad(std::vector<Triangle> &to,const Corner &a,const Corner &b,const Corner &c,const Corner &d) {
    to.push_back({a,b,c});to.push_back({a,c,d});
}
// Something level, in pieces as small as those of a course.
void level(std::vector<Triangle> &to,float x0,float x1,float z0,float z1,float y) {
    for(float x=x0;x<x1;x+=500)for(float z=z0;z<z1;z+=500){
        const float u=std::min(x+500,x1),v=std::min(z+500,z1);
        quad(to,{x,y,z},{u,y,z},{u,y,v},{x,y,v});
    }
}
bool near(float a,float b,float by) {return std::fabs(a-b)<by;}

} // namespace

int main() {
    // The road runs along x, 4000 wide. Beside it, z from 2000 on: a bank 600 high, then a cliff of
    // 5000, then the hill that the tunnel goes through. A roof covers the road there.
    std::vector<Triangle> solid,land;std::vector<Corner> road;
    level(solid,0,30000,-6000,2000,0);
    quad(solid,{0,0,2000},{10000,0,2000},{10000,600,2700},{0,600,2700});
    level(land,0,10000,2600,9000,580);
    quad(solid,{10000,0,2000},{20000,0,2000},{20000,5000,2010},{10000,5000,2010});
    level(solid,10000,20000,2010,9000,5000);
    level(solid,20000,30000,-6000,9000,1200);
    for(float x=500;x<30000;x+=500)road.push_back({x,0,0});
    const Ground ground=Ground::build(solid,land,road,1024);
    assert(near(ground.at(5000,0),0,1) && near(ground.at(5000,5000),580,2) && near(ground.at(15000,5000),5000,2));
    assert(near(ground.at(25000,0),0,1) && ground.at(90000,0)==Ground::none);

    // Land that goes on for miles does not make the map coarser: it is drawn around the road.
    level(land,-400000,400000,8000,9000,580);
    assert(Ground::build(solid,land,road,1024).texel==ground.texel && ground.texel<50);

    // A car that drives along the road at a pace of 12000, sixty pictures a second, and what its camera does.
    const auto behind=[](Corner car,float x,float z){return Corner{car.x+x,car.y+565,car.z+z};};
    Arm arm;double at=0;Corner car={600,0,0};Corner eye{};Hang now;float turnPace=0,quickest=0,jolt=0;
    const auto drive=[&](float z,float back,float aside,int pictures,int cut){
        for(int n=0;n<pictures;n++){
            car={car.x+200,0,car.z+std::clamp(z-car.z,-60.f,60.f)};eye=behind(car,-back,aside);at+=1/60.;
            const Hang next=arm.follow(ground,car,eye,at,cut);
            const float pace=(next.turn-now.turn)*60;
            if(n){quickest=std::max(quickest,std::fabs(pace));jolt=std::max(jolt,std::fabs(pace-turnPace));}
            turnPace=pace;now=next;
        }
    };
    // Over the open road it hangs as the race wants it, and where it is free it may hang beside the way of the car.
    drive(0,1200,0,10,1);assert(now.turn==0 && now.lift==0);
    drive(0,1200,500,5,1);assert(now.turn==0 && now.lift==0);
    // Beside the bank and over it: it goes where the car came from, no further than it has to, and sees the car.
    Arm fresh;arm=fresh;car={1000,0,1600};now={};turnPace=0;quickest=jolt=0;
    drive(1600,1000,0,8,2);assert(std::fabs(now.turn)<.02f);
    drive(1600,1000,1250,34,2);
    const auto free=RallyArm::place(now,car,eye);
    assert(now.turn>.1f && now.lift<200 && free.eye.z<car.z+1130 && near(std::hypot(free.eye.x-car.x,free.eye.z-car.z),std::hypot(1000,1250),2));
    for(float s=.55f;s<1;s+=.02f)assert(130+(free.eye.y-130)*s>ground.at(car.x+(free.eye.x-car.x)*s,car.z+(free.eye.z-car.z)*s));
    assert(quickest<4 && jolt<.9f);                     // in radians a second: nobody sees it start or stop
    // Away from the bank it comes back, as softly.
    quickest=jolt=0;car.x=3000;arm=fresh;now={};turnPace=0;drive(1600,1000,0,4,3);drive(-1500,1000,300,30,3);
    assert(std::fabs(now.turn)<.05f && now.lift<5 && jolt<.9f);
    // With its back to a cliff it comes closer and looks down, but not too close. After a cut it is there at once.
    const Corner below={15000,0,1250};Arm high;const Hang up=high.follow(ground,below,behind(below,0,1363),0,1);
    assert(up.turn==0 && up.share<.8f && up.lift<900);
    const auto steep=RallyArm::place(up,below,behind(below,0,1363));
    assert(steep.down>0 && steep.eye.z<2000 && std::hypot(steep.eye.z-below.z,steep.eye.y-130)>1090);
    // Under the roof of the tunnel the ground is the road.
    const Corner inside={25000,0,0};Arm low;const Hang in=low.follow(ground,inside,behind(inside,0,1363),0,1);
    assert(in.turn==0 && in.lift==0 && in.share==1 && RallyArm::place(in,inside,behind(inside,0,1363)).down==0);
    std::puts("Camera arm: open road, bank, cliff, tunnel, and no jolt OK");
}
