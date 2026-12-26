// SPDX-License-Identifier: GPL-3.0-only
// The new shape of a car, tried on an authored model without a Mac: a box with
// openings for four wheels, crooked side windows below a roof, a hatch, a loose
// spoiler and flat wheels.
#undef NDEBUG
#include "../Sources/RallyShape.hpp"
#include <cassert>
#include <cstdio>
#include <tuple>

using namespace RallyShape;

namespace {

constexpr double axleY=103,frontZ=-340,rearZ=360,flankX=260,track=214;
Mesh mesh;
std::vector<Batch> batches;
std::vector<Part> parts={{"MV_mauto",{0,0,0}},{"fauto",{0,0,0}},{"rauto",{0,0,0}},{"fai",{0,0,0}},
    {"fli",{track,axleY,frontZ}},{"flx",{track,axleY,frontZ}},{"fri",{-track,axleY,frontZ}},{"frx",{-track,axleY,frontZ}},
    {"rli",{track,axleY,rearZ}},{"blx",{track,axleY,rearZ}},{"rri",{-track,axleY,rearZ}},{"brx",{-track,axleY,rearZ}}};

void begin(int part,int image,bool cutout=false,bool glass=false,bool reflection=false) {
    Batch b;b.first=(uint32_t)mesh.indices.size();b.part=part;b.image=image;b.cutout=cutout;b.glass=glass;b.reflection=reflection;
    batches.push_back(b);
}
void corner(const Vec &p,double u,double v) {
    mesh.points.push_back({(float)p[0],(float)p[1],(float)p[2],(float)u,(float)v,1,1,1,1});
    mesh.normals.insert(mesh.normals.end(),{0,1,0});
}
void quad(const Vec &a,const Vec &b,const Vec &c,const Vec &d) {
    const uint32_t n=(uint32_t)mesh.points.size();
    corner(a,0,0);corner(b,1,0);corner(c,1,1);corner(d,0,1);
    mesh.indices.insert(mesh.indices.end(),{n,n+1,n+2,n,n+2,n+3});
    batches.back().count+=6;
}
// The flank carries its picture by position, over the whole length of the car.
void flank(int side,double z0,double z1) {
    const uint32_t n=(uint32_t)mesh.points.size();
    for(double z:{z0,z1})for(double y:{40.,300.})corner({side*flankX,y,z},(z+520)/1060,(300-y)/260);
    if(side>0)mesh.indices.insert(mesh.indices.end(),{n,n+1,n+2,n+1,n+3,n+2});
    else mesh.indices.insert(mesh.indices.end(),{n,n+2,n+1,n+1,n+2,n+3});
    batches.back().count+=6;
}

void triangle(const Vec &a,const Vec &b,const Vec &c) {
    const uint32_t n=(uint32_t)mesh.points.size();
    corner(a,0,0);corner(b,1,0);corner(c,1,1);
    mesh.indices.insert(mesh.indices.end(),{n,n+1,n+2});batches.back().count+=3;
}

void author(std::vector<Image> &images) {
    Image side;side.width=256;side.height=64;side.rgba.resize(256*64*4,255);
    for(int y=0;y<64;y++)for(int x=0;x<256;x++)for(double axle:{frontZ,rearZ}){
        const double z=(x+.5)/256*1060-520,height=300-(y+.5)/64*260;
        if(std::hypot(z-axle,height-axleY)<120)side.rgba[(size_t)(y*256+x)*4+3]=0;
    }
    Image disc;disc.width=disc.height=64;disc.rgba.resize(64*64*4,0);
    for(int y=0;y<64;y++)for(int x=0;x<64;x++){
        const double r=std::hypot((x+.5)/32-1,(y+.5)/32-1);uint8_t *p=&disc.rgba[(size_t)(y*64+x)*4];
        if(r<1){p[0]=p[1]=p[2]=r>.78?51:204;p[3]=255;}
    }
    images={side,disc};
    for(int side_:{1,-1})for(int part:{1,0,2}){
        begin(part,0,true);flank(side_,part==1?-520:part==0?-160:200,part==1?-160:part==0?200:540);
    }
    // No two corners of the windows lie on the same plane with a third one of them.
    const auto roof=[](int side_,int n){static const double x[]={202,178,201},z[]={-100,60,160};return Vec{side_*x[n],400,z[n]};};
    begin(0,-2,false,true);
    for(int side_:{1,-1}){
        const Vec from={side_*flankX,300,-160},to={side_*flankX,300,200};
        const auto face=[&](const Vec &a,const Vec &b,const Vec &c){if(side_>0)triangle(a,b,c);else triangle(a,c,b);};
        face(from,roof(side_,0),roof(side_,1));face(from,roof(side_,1),to);face(to,roof(side_,1),roof(side_,2));
    }
    begin(0,-2);for(int n=0;n<2;n++)quad(roof(-1,n),roof(1,n),roof(1,n+1),roof(-1,n+1));
    quad({-flankX,300,-160},{flankX,300,-160},roof(1,0),roof(-1,0));quad(roof(-1,2),roof(1,2),{flankX,300,200},{-flankX,300,200});
    begin(1,-2);quad({-flankX,300,-520},{flankX,300,-520},{flankX,300,-160},{-flankX,300,-160});quad({flankX,40,-520},{flankX,300,-520},{-flankX,300,-520},{-flankX,40,-520});
    begin(2,-2);quad({-flankX,300,200},{flankX,300,200},{flankX,300,540},{-flankX,300,540});quad({-flankX,40,540},{-flankX,300,540},{flankX,300,540},{flankX,40,540});
    // The spoiler belongs to the same material as the hatch, like on some cars.
    quad({-200,380,480},{200,380,480},{200,400,560},{-200,400,560});quad({-200,400,560},{200,400,560},{200,380,480},{-200,380,480});
    begin(0,-2,false,true);quad({-150,340,-100},{150,340,-100},{150,340,100},{-150,340,100});     // a window that touches nothing
    begin(3,-2);quad({-200,40,-500},{-200,40,500},{200,40,500},{200,40,-500});
    begin(3,-1);quad({-120,60,-200},{-120,60,200},{120,60,200},{120,60,-200});
    for(int slot=4;slot<12;slot+=2){
        const int side_=parts[(size_t)slot].position[0]>0?1:-1;const double x=side_*70.;
        begin(slot,-1);quad({x,-103,-103},{x,103,-103},{0,103,-103},{0,-103,-103});quad({x,103,103},{x,-103,103},{0,-103,103},{0,103,103});
        begin(slot+1,1,true);quad({x,-103,-103},{x,-103,103},{x,103,103},{x,103,-103});
    }
}

template<class Each> void each(const Batch &b,Each use) {
    for(uint32_t n=b.first;n<b.first+b.count;n++)use(mesh.points.at(mesh.indices.at(n)));
}

// The edges of the bodywork that only one triangle has. Points count as one within a hundredth.
size_t seams(size_t known) {
    std::map<std::tuple<int,int,int>,std::vector<std::pair<Vec,int>>> cells;int points=0;
    const auto number=[&](const Point &p){
        const auto cell=[](double v){return (int)std::floor(v);};
        for(int x=-1;x<2;x++)for(int y=-1;y<2;y++)for(int z=-1;z<2;z++){
            const auto near=cells.find({cell(p.x)+x,cell(p.y)+y,cell(p.z)+z});if(near==cells.end())continue;
            for(const auto &[at,n]:near->second)if(length(at-Vec{p.x,p.y,p.z})<.01)return n;
        }
        cells[{cell(p.x),cell(p.y),cell(p.z)}].push_back({{p.x,p.y,p.z},points});return points++;
    };
    std::map<std::pair<int,int>,int> edges;
    for(size_t n=0;n<std::min(known,batches.size());n++)if(batches[n].part<3)for(uint32_t t=batches[n].first;t<batches[n].first+batches[n].count;t+=3){
        const Point *p[3];int k[3];double low=1e9;
        for(int c=0;c<3;c++){p[c]=&mesh.points[mesh.indices[t+(uint32_t)c]];low=std::min(low,(double)p[c]->y);}
        if(batches[n].part==2 && low>370)continue;          // the spoiler
        for(int c=0;c<3;c++)k[c]=number(*p[c]);
        for(int c=0;c<3;c++)edges[std::minmax(k[c],k[(c+1)%3])]++;
    }
    size_t open=0;for(const auto &edge:edges)open+=edge.second==1;
    return open;
}
// How far apart the directions of the side windows are: the cosine of the largest angle.
double evenness(int side) {
    std::vector<Vec> all;
    for(const Batch &b:batches)if(b.glass)for(uint32_t t=b.first;t<b.first+b.count;t+=3){
        Vec p[3];for(int c=0;c<3;c++){const Point &q=mesh.points[mesh.indices[t+(uint32_t)c]];p[c]={q.x,q.y,q.z};}
        const Vec n=cross(p[1]-p[0],p[2]-p[0]);
        if(p[0][0]*side>160 && length(n)>1)all.push_back(n*(1/length(n)));
    }
    double least=1;for(const Vec &a:all)for(const Vec &b:all)least=std::min(least,dot(a,b));
    return least;
}

} // namespace

int main() {
    std::vector<Image> images;author(images);
    const auto oldPoints=mesh.points.size();const auto oldBatches=batches.size();const auto before=batches;
    const size_t open=seams(oldBatches);
    for(int side:{1,-1})assert(evenness(side)<.97);
    assert(reshape(mesh,batches,parts,images));
    // The windows of a side are one pane now, and nothing has come apart.
    for(int side:{1,-1})assert(evenness(side)>.997);
    assert(seams(oldBatches)==open*4);
    assert(mesh.normals.size()==mesh.points.size()*3 && batches.size()>oldBatches);
    for(size_t n=0;n<batches.size();n++){
        const auto &b=batches[n];
        assert(b.count%3==0 && (size_t)b.first+b.count<=mesh.indices.size());
        assert(b.source<(int)oldBatches && (n<oldBatches)==(b.source<0));
        // Nothing may point into the old mesh, because the caller only takes the new part.
        if(b.changed)for(uint32_t i=b.first;i<b.first+b.count;i++)assert(mesh.indices[i]>=oldPoints && mesh.indices[i]<mesh.points.size());
        each(b,[](const Point &p){for(float v:{p.x,p.y,p.z,p.u,p.v,p.r,p.g,p.b,p.a})assert(std::isfinite(v));});
    }
    // Every wheel is round now, stands a little further in and keeps its picture.
    for(size_t n=0;n<oldBatches;n++){
        const auto &name=parts[(size_t)batches[n].part].name;
        if(name.back()=='x'){
            double radius=0,edge=1e9;
            each(batches[n],[&](const Point &p){
                const double r=std::hypot(p.y,p.z);radius=std::max(radius,r);
                if(r>100)edge=std::min(edge,std::fabs((double)p.x));
                assert(std::fabs(p.x)<70);
                const double u=.5-p.y/206,v=.5-p.z/206;(void)v;
                if(r>90)assert(std::fabs(std::hypot(p.u-.5,p.v-.5)*206-r)<1.5);
                (void)u;
            });
            assert(radius>102 && radius<103.5 && edge>40);
            assert(batches[n].count>before[n].count*20);
        }else if(name=="fli" || name=="rri"){
            assert(batches[n].doubleSided);
            each(batches[n],[](const Point &p){assert(std::hypot(p.y,p.z)<103.5 && std::fabs(p.r-p.g)<1e-4 && p.r<.21);});
        }
    }
    // Four arches: dark wells behind them and lips in the paint of the flank.
    const auto &wells=*std::find_if(batches.begin(),batches.end(),[](const Batch &b){return b.part==3 && b.image==-1;});
    int corners[2][2]={};
    each(wells,[&](const Point &p){assert(p.r<.12);corners[p.x>0][p.z>0]++;});
    for(auto &row:corners)for(int count:row)assert(count>200);
    int lips=0;double highest=0;
    for(size_t n=oldBatches;n<batches.size();n++)if(batches[n].cutout){lips++;each(batches[n],[&](const Point &p){highest=std::max(highest,(double)p.y);});}
    assert(lips>=4 && highest>axleY+120 && highest<axleY+150);
    // The spoiler has got a thickness, and the tail is as angular as before.
    bool spoiler=false;
    for(size_t n=0;n<batches.size();n++){
        const auto &b=batches[n];
        if(n>=oldBatches && b.cutout)continue;      // a lip stands out of the flank
        double low=1e9,high=-1e9;each(b,[&](const Point &p){low=std::min(low,(double)p.y);high=std::max(high,(double)p.y);});
        if(low>370 && b.part==2){spoiler=true;assert(b.count>12 && low<377 && high>403);}
        if(b.part==2 && low<=370)each(b,[](const Point &p){assert(p.z<=540.01 && p.y<=300.01 && std::fabs(p.x)<=flankX+4);});
    }
    assert(spoiler);
    // The window on its own is only divided: it stays a flat pane.
    for(const auto &b:batches)if(b.glass)each(b,[](const Point &p){assert(std::fabs(p.x)>151 || std::fabs(p.y-340)<.01);});
    printf("%zu points and %zu pieces became %zu and %zu\n",oldPoints,oldBatches,mesh.points.size(),batches.size());
}
