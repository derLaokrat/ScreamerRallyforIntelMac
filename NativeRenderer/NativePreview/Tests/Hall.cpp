// SPDX-License-Identifier: GPL-3.0-only
// The hall around the stadium (RallyHall.hpp), without a Mac: every surface
// shows its face to the arena, nothing stands in the way of a car or a camera,
// and the line of sight through a stand meets its rows where they are.
#include "../Sources/RallyHall.hpp"
#include <cassert>
#include <cstdio>

using namespace RallyHall;

int main() {
    const Hall hall=build();
    size_t triangles=0;
    for(const auto &faces:hall.faces){
        assert(!faces.empty() && faces.size()%3==0);
        triangles+=faces.size()/3;
        for(uint32_t n:faces)assert(n<hall.corners.size());
    }
    assert(triangles<20000);
    for(const Corner &c:hall.corners)for(float value:{c.x,c.y,c.z,c.u,c.v,c.r,c.g,c.b,c.a})assert(std::isfinite(value) && std::fabs(value)<2e5f);

    // The arena goes from -83800 to 72000 and from -46400 to 46200 units. Something is left for whoever leaves it.
    const Run around=longRun(),right=rightRun();
    assert(around.front.size()==size_t(sidePieces*2+endPieces+1) && right.front.size()==size_t(rightPieces+1));
    for(const Run *run:{&around,&right})for(size_t n=0;n<run->front.size();n++){
        const Spot p=run->front[n];
        assert(p.x*unitsPerMeter>74500 || std::fabs(p.z)*unitsPerMeter>49000 || length({(p.x*unitsPerMeter+40000)/46500,p.z*unitsPerMeter/49000})>1);
        if(!n)continue;
        // Every piece is as wide as a picture, more or less, and goes the same way around.
        const Spot from=run->front[n-1],along=p-from,one=along*(1/length(along)),out={-one.z,one.x};
        assert(std::fabs(length(along)/width-1)<.04f);
        assert(std::fabs(dot(run->out[n],out)-1)<1e-3f && std::fabs(dot(run->out[n-1],out)-1)<1e-3f);
    }
    // A stand: what its corners say about themselves agrees with where they are.
    const auto &stand=hall.faces[Stand];
    for(size_t n=0;n<stand.size();n+=3){
        const Corner &a=hall.corners[stand[n]],&b=hall.corners[stand[n+1]],&c=hall.corners[stand[n+2]];
        const Spot way={a.g,a.b};const float stretch=length(way);const Spot out=Spot{-way.z,way.x}*(1/stretch);
        assert(stretch>.75f && stretch<1.1f && a.a-std::floor(a.a)>=.25f && a.a-std::floor(a.a)<.3f && a.a>=0 && a.a<256);
        for(const Corner *q:{&b,&c}){
            assert(q->a==a.a && q->g==a.g && q->b==a.b);
            const Spot from={(q->x-a.x)/unitsPerMeter,(q->z-a.z)/unitsPerMeter};
            assert(std::fabs(dot(from,way)-(q->u-a.u))<.01f && std::fabs(dot(from,out)-(q->r-a.r))<.01f && std::fabs((q->y-a.y)/unitsPerMeter-(q->v-a.v))<.01f);
        }
        for(const Corner *q:{&a,&b,&c})assert(q->v>=-below-1e-4f && q->v<=rows*rise+above+1e-3f && q->r>=-1e-4f && q->r<=rows*depth+1e-3f
            && std::fabs(q->u)<=width/2*(1+(q->a-std::floor(q->a)-.25f)*q->r)+.4f);
    }
    // Seen from the middle of the arena, two meters up, no wall and no lamp of the walls turns its back.
    for(int look:{Boxes,Band,Rail,Lamps})for(size_t n=0;n<hall.faces[(size_t)look].size();n+=3){
        const uint32_t *k=&hall.faces[(size_t)look][n];const Corner &a=hall.corners[k[0]],&b=hall.corners[k[1]],&c=hall.corners[k[2]];
        const float x[3]={b.x-a.x,b.y-a.y,b.z-a.z},y[3]={c.x-a.x,c.y-a.y,c.z-a.z},eye[3]={-10*unitsPerMeter-a.x,2*unitsPerMeter-a.y,-a.z};
        assert((x[1]*y[2]-x[2]*y[1])*eye[0]+(x[2]*y[0]-x[0]*y[2])*eye[1]+(x[0]*y[1]-x[1]*y[0])*eye[2]>0);
    }
    // The vault stays above everybody, and the banners hang in front of bare walls, between the lower tier and the vault.
    for(const Run *run:{&around,&right})for(size_t n=0;n<=run->pieces();n++)assert(roofAt(run->at(n,back))>upper+rows*rise+5);
    assert(mounts().size()==12);
    for(const Mount &m:mounts()){
        assert(std::fabs(length(m.facing)-1)<1e-4f && dot(m.facing,Spot{-20,0}-m.place)>0);
        assert(m.height-bannerTall/2>lower+rows*rise+above && m.height+bannerTall/2<roofAt(m.place)-10);
    }
    std::printf("Hall OK, %zu triangles\n",triangles);
}
