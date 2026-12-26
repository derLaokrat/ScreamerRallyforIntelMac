// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

// A map of a course from above, with the height of the ground and how close the
// next wall stands. Walls and grounds darken where they meet, as everything does
// that keeps the light of the sky from each other. Ground is what can be reached
// on foot from the road: a roof with snow or grass on it is none, or the walls
// below it would be dark at its height. Nothing of the system here.
namespace RallyGround {

struct Corner { float x,y,z; };
struct Triangle { Corner a,b,c; };
struct Shade { float x,y,z,radius,dark; };  // below a tree
struct Map {
    int width=0,height=0;
    float left=0,top=0,texel=0;             // the place of the first pixel, and units per pixel
    float lowest=0,range=1;                 // heights are stored as shares of this range
    std::vector<uint16_t> pixels;           // two each: height and closeness of a wall
    bool empty()const{return pixels.empty();}
};

inline Corner normal(const Triangle &t){
    const float ux=t.b.x-t.a.x,uy=t.b.y-t.a.y,uz=t.b.z-t.a.z,vx=t.c.x-t.a.x,vy=t.c.y-t.a.y,vz=t.c.z-t.a.z;
    const Corner n={uy*vz-uz*vy,uz*vx-ux*vz,ux*vy-uy*vx};const float l=std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
    return l>0?Corner{n.x/l,n.y/l,n.z/l}:Corner{0,0,0};
}

// Everything level above each place of the map, and which of it is the ground.
class Levels {
    struct Level { float height;int next; };
    static constexpr float same=60;         // units between two levels that count as one
    int width,height;
    std::vector<Level> all;std::vector<int> first;

    template<class Test> int find(size_t place,Test test)const {
        for(int n=first[place];n>=0;n=all[(size_t)n].next)if(test(all[(size_t)n].height))return n;
        return -1;
    }
public:
    static constexpr float none=-1e30f;
    Levels(int width,int height):width(width),height(height),first((size_t)width*height,-1){}

    void add(int x,int z,float level) {
        const size_t place=(size_t)z*width+x;
        const int known=find(place,[&](float at){return std::fabs(at-level)<same;});
        if(known>=0){all[(size_t)known].height=std::max(all[(size_t)known].height,level);return;}
        all.push_back({level,first[place]});first[place]=(int)all.size()-1;
    }
    // From the road on, one step after the other. A step leads up or down by so much at most.
    std::vector<float> reached(const std::vector<Corner> &road,const Map &map,float step)const {
        std::vector<float> heights(first.size(),none);
        std::deque<int> open;
        const auto visit=[&](int x,int z,float from,float most){
            if(x<0 || z<0 || x>=width || z>=height)return;
            const size_t place=(size_t)z*width+x;
            if(heights[place]!=none)return;
            const int level=find(place,[&](float at){return std::fabs(at-from)<most;});
            if(level<0)return;
            heights[place]=all[(size_t)level].height;open.push_back((int)place);
        };
        for(const Corner &c:road)visit((int)std::floor((c.x-map.left)/map.texel),(int)std::floor((c.z-map.top)/map.texel),c.y,300);
        for(;!open.empty();open.pop_front()){
            const int x=open.front()%width,z=open.front()/width;const float from=heights[(size_t)open.front()];
            visit(x-1,z,from,step);visit(x+1,z,from,step);visit(x,z-1,from,step);visit(x,z+1,from,step);
        }
        return heights;
    }
};

// The frame of a map over some triangles. Nothing of it is drawn yet.
inline Map frame(const std::vector<Triangle> &grounds,int most) {
    Map map;
    float low[3]={1e30f,1e30f,1e30f},high[3]={-1e30f,-1e30f,-1e30f};
    for(const auto &t:grounds)for(const Corner &c:{t.a,t.b,t.c}){
        const float p[3]={c.x,c.y,c.z};
        for(int n=0;n<3;n++){low[n]=std::min(low[n],p[n]);high[n]=std::max(high[n],p[n]);}
    }
    if(grounds.empty() || !(high[0]>low[0]) || !(high[2]>low[2]))return map;
    const float rim=600;
    map.texel=std::max({(high[0]-low[0]+2*rim)/most,(high[2]-low[2]+2*rim)/most,48.f});
    map.left=low[0]-rim;map.top=low[2]-rim;
    map.width=std::max(1,(int)std::ceil((high[0]-low[0]+2*rim)/map.texel));map.height=std::max(1,(int)std::ceil((high[2]-low[2]+2*rim)/map.texel));
    map.lowest=low[1]-1000;map.range=high[1]-map.lowest+10;    // where there is no ground, it is far below everything
    return map;
}

constexpr float steepest=.45f;              // the upright share of the direction that a ground must have

// Every triangle that one could stand on: its height at the middle of each pixel, and a bit around it.
template<class Visit> void eachHeight(const std::vector<Triangle> &grounds,const Map &map,Visit visit,float least=steepest) {
    for(const auto &t:grounds){
        if(std::fabs(normal(t).y)<least)continue;
        const float ax=(t.a.x-map.left)/map.texel,az=(t.a.z-map.top)/map.texel,bx=(t.b.x-map.left)/map.texel,bz=(t.b.z-map.top)/map.texel,
                    cx=(t.c.x-map.left)/map.texel,cz=(t.c.z-map.top)/map.texel;
        const float area=(bx-ax)*(cz-az)-(cx-ax)*(bz-az);
        if(area==0)continue;
        const int x0=std::max(0,(int)std::floor(std::min({ax,bx,cx})-.5f)),x1=std::min(map.width-1,(int)std::ceil(std::max({ax,bx,cx})+.5f)),
                  z0=std::max(0,(int)std::floor(std::min({az,bz,cz})-.5f)),z1=std::min(map.height-1,(int)std::ceil(std::max({az,bz,cz})+.5f));
        for(int z=z0;z<=z1;z++)for(int x=x0;x<=x1;x++){
            const float u=((bx-x-.5f)*(cz-z-.5f)-(cx-x-.5f)*(bz-z-.5f))/area,v=((cx-x-.5f)*(az-z-.5f)-(ax-x-.5f)*(cz-z-.5f))/area,q=1-u-v;
            if(std::max({-u,-v,-q})<=.02f)visit(x,z,u*t.a.y+v*t.b.y+q*t.c.y);
        }
    }
}

// The height of the ground at each pixel, or none.
inline std::vector<float> reachable(const std::vector<Triangle> &grounds,const std::vector<Corner> &road,const Map &map) {
    Levels levels(map.width,map.height);
    eachHeight(grounds,map,[&](int x,int z,float height){levels.add(x,z,height);});
    return levels.reached(road,map,2*map.texel+40);
}

inline Map build(const std::vector<Triangle> &grounds,const std::vector<Triangle> &walls,const std::vector<Corner> &road,int most=2048,const std::vector<Shade> &shades={}){
    Map map=frame(grounds,most);
    if(!map.width)return map;
    const int w=map.width,h=map.height;const size_t count=(size_t)w*h;
    const float none=Levels::none;
    std::vector<float> heights=reachable(grounds,road,map);
    if(std::all_of(heights.begin(),heights.end(),[&](float at){return at==none;}))return Map();
    // Around the ground its height goes on for a bit, ring by ring, for the walls that stand at its edge.
    const auto around=[&](int place,auto visit){
        const int x=place%w,z=place/w;
        for(int j=std::max(0,z-1);j<=std::min(h-1,z+1);j++)for(int i=std::max(0,x-1);i<=std::min(w-1,x+1);i++)visit(j*w+i);
    };
    std::vector<int> ring,next;std::vector<bool> asked(count);
    for(size_t n=0;n<count;n++)if(heights[n]!=none)ring.push_back((int)n);
    for(int rings=0;rings<6;rings++,ring.swap(next)){
        next.clear();
        for(const int known:ring)around(known,[&](int place){if(heights[(size_t)place]==none && !asked[(size_t)place]){asked[(size_t)place]=true;next.push_back(place);}});
        std::vector<float> means;means.reserve(next.size());
        for(const int place:next){
            float sum=0;int found=0;
            around(place,[&](int beside){if(heights[(size_t)beside]!=none){sum+=heights[(size_t)beside];found++;}});
            means.push_back(sum/found);
        }
        for(size_t n=0;n<next.size();n++)heights[(size_t)next[n]]=means[n];
    }
    // Where walls touch it: every point of a wall close above the ground counts.
    std::vector<float> close(count,0);
    for(const auto &t:walls){
        const Corner n=normal(t);
        if(std::fabs(n.y)>steepest)continue;
        const float longest=std::max({std::hypot(t.b.x-t.a.x,t.b.z-t.a.z),std::hypot(t.c.x-t.b.x,t.c.z-t.b.z),std::hypot(t.a.x-t.c.x,t.a.z-t.c.z)});
        const int steps=std::min(4096,(int)std::ceil(longest/(map.texel*.5f))+1);
        const Corner corners[3]={t.a,t.b,t.c};
        // The lower edge of the triangle above each place on the map.
        for(int k=0;k<3;k++){
            const Corner &p=corners[k],&q=corners[(k+1)%3];
            for(int s=0;s<=steps;s++){
                const float f=(float)s/steps,x=p.x+(q.x-p.x)*f,y=p.y+(q.y-p.y)*f,z=p.z+(q.z-p.z)*f;
                const int i=(int)std::floor((x-map.left)/map.texel),j=(int)std::floor((z-map.top)/map.texel);
                if(i<0 || j<0 || i>=w || j>=h)continue;
                const float ground=heights[(size_t)j*w+i];
                if(ground!=none && y>ground-300 && y<ground+90)close[(size_t)j*w+i]=1;
            }
        }
    }
    // Soften, in both directions, twice.
    std::vector<float> line(std::max(w,h));
    for(int pass=0;pass<2;pass++){
        for(int z=0;z<h;z++){float *row=close.data()+(size_t)z*w;for(int x=0;x<w;x++)line[x]=.25f*row[std::max(0,x-1)]+.5f*row[x]+.25f*row[std::min(w-1,x+1)];std::copy(line.begin(),line.begin()+w,row);}
        for(int x=0;x<w;x++){for(int z=0;z<h;z++)line[z]=.25f*close[(size_t)std::max(0,z-1)*w+x]+.5f*close[(size_t)z*w+x]+.25f*close[(size_t)std::min(h-1,z+1)*w+x];for(int z=0;z<h;z++)close[(size_t)z*w+x]=line[z];}
    }
    for(float &share:close)share=std::clamp(share*2.1f,0.f,1.f);
    // The shade below a tree is darkest in its middle. Where two meet it does not get darker, but wider.
    for(const Shade &s:shades){
        const float x=(s.x-map.left)/map.texel,z=(s.z-map.top)/map.texel,r=s.radius/map.texel;
        for(int j=std::max(0,(int)std::floor(z-r));j<=std::min(h-1,(int)std::ceil(z+r));j++)for(int i=std::max(0,(int)std::floor(x-r));i<=std::min(w-1,(int)std::ceil(x+r));i++){
            const float away=std::hypot(i+.5f-x,j+.5f-z)/std::max(r,.5f);const size_t n=(size_t)j*w+i;
            if(away<1 && heights[n]!=none && std::fabs(heights[n]-s.y)<1500)close[n]=std::max(close[n],s.dark*(1-away*away));
        }
    }
    map.pixels.resize(count*2);
    for(size_t n=0;n<count;n++){
        const float share=heights[n]==none?0:std::clamp((heights[n]-map.lowest)/map.range,0.f,1.f);
        map.pixels[2*n]=(uint16_t)std::lround(share*65535);
        map.pixels[2*n+1]=(uint16_t)std::lround(close[n]*65535);
    }
    return map;
}

} // namespace RallyGround
