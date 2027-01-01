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
    // Above the bank it swings round the car to the road, neither up nor closer, and sees the car.
    const Corner beside={5000,0,1600};const Hang over=RallyArm::best(ground,beside,behind(beside,300,1330));
    const auto free=RallyArm::place(over,beside,behind(beside,300,1330));
    assert(over.turn!=0 && std::fabs(over.turn)<.8f && over.lift<60 && over.share>.9f);
    assert(near(std::hypot(free.eye.x-beside.x,free.eye.z-beside.z),std::hypot(300,1330)*over.share,2) && free.eye.z<beside.z+1330);
    for(float s=.55f;s<1;s+=.02f)assert(130+(free.eye.y-130)*s>ground.at(beside.x+(free.eye.x-beside.x)*s,beside.z+(free.eye.z-beside.z)*s));
    // The same when the bank is on the other side of the picture.
    const Hang other=RallyArm::best(ground,beside,behind(beside,-300,1330));
    assert(near(other.turn,-over.turn,.1f));
    // With its back to a cliff it has nowhere to go but up and closer, but not too close.
    const Corner below={15000,0,1500};const Hang close=RallyArm::best(ground,below,behind(below,0,1363));
    const auto steep=RallyArm::place(close,below,behind(below,0,1363));
    assert(close.share<1 && steep.eye.z<2010 && steep.eye.y<1900);
    assert(std::hypot(std::hypot(steep.eye.z-below.z,steep.eye.x-below.x),steep.eye.y-130)>1100);

    // It gives way within a moment, and takes longer to come back. After a cut it is there at once.
    Arm arm;const Corner open={5000,0,-1000};
    arm.follow(ground,open,behind(open,300,1330),0,1);
    float last=0,most=0;
    for(int n=1;n<=90;n++){
        const Hang now=arm.follow(ground,beside,behind(beside,300,1330),n/60.,1);
        most=std::max(most,std::fabs(now.turn-last));last=now.turn;
        if(n==30)assert(std::fabs(now.turn)>.9f*std::fabs(over.turn));
    }
    assert(most<.2f*std::fabs(over.turn) && near(last,over.turn,.01f));
    const Hang later=arm.follow(ground,open,behind(open,300,1330),1.6,1);
    assert(std::fabs(later.turn)>.7f*std::fabs(over.turn));
    const Hang cut=arm.follow(ground,open,behind(open,300,1330),1.7,2);
    assert(cut.turn==0 && cut.lift==0 && cut.share==1);
    std::puts("Camera arm: open road, tunnel, bank, cliff and its pace OK");
}
