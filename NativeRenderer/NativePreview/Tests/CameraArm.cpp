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

    // Over the open road and in the tunnel it hangs as the race wants it.
    const auto behind=[](Corner car,float x,float z){return Corner{car.x+x,car.y+565,car.z+z};};
    for(const Corner car:{Corner{5000,0,0},Corner{15000,0,0},Corner{25000,0,0},Corner{25000,0,-2500}})for(const float z:{-1300.f,0.f,1300.f}){
        const Hang hang=RallyArm::best(ground,car,behind(car,400,z));
        assert(hang.share==1 && hang.lift==0);
        const auto placed=RallyArm::place(hang,car,behind(car,400,z));
        assert(placed.down==0 && placed.eye.y==565);
    }
    // Above the bank it is lifted, and sees the car over its edge.
    const Corner beside={5000,0,1600};const Hang over=RallyArm::best(ground,beside,behind(beside,0,1363));
    const auto high=RallyArm::place(over,beside,behind(beside,0,1363));
    assert(high.eye.y>ground.at(high.eye.x,high.eye.z)+100 && over.lift<900 && high.down>0);
    for(float s=.2f;s<1;s+=.02f){
        const float z=beside.z+(high.eye.z-beside.z)*s;
        assert(130+(high.eye.y-130)*s>ground.at(5000,z));
    }
    // A cliff brings it closer to the car, but not too close.
    const Corner below={15000,0,1500};const Hang close=RallyArm::best(ground,below,behind(below,0,1363));
    const auto steep=RallyArm::place(close,below,behind(below,0,1363));
    assert(close.share<.6f && steep.eye.z<2010 && steep.eye.y<1500);
    assert(std::hypot(steep.eye.z-below.z,steep.eye.y-130)>1100);

    // It gives way within a tenth of a second or two, and takes longer to come back. After a cut it is there at once.
    Arm arm;const Corner open={5000,0,-1000};
    arm.follow(ground,open,behind(open,0,1363),0,1);
    float last=0,most=0;
    for(int n=1;n<=60;n++){
        const Hang now=arm.follow(ground,beside,behind(beside,0,1363),n/60.,1);
        most=std::max(most,std::fabs(now.lift-last));last=now.lift;
        if(n==15)assert(now.lift>.9f*over.lift);
    }
    assert(most<.2f*over.lift && near(last,over.lift,1));
    const Hang later=arm.follow(ground,open,behind(open,0,1363),1.1,1);
    assert(later.lift>.7f*over.lift);
    const Hang cut=arm.follow(ground,open,behind(open,0,1363),1.2,2);
    assert(cut.lift==0 && cut.share==1);
    std::puts("Camera arm: open road, tunnel, bank, cliff and its pace OK");
}
