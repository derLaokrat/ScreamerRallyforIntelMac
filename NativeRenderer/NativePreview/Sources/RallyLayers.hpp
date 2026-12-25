// SPDX-License-Identifier: GPL-3.0-only
// Which of two surfaces in one plane lies on the other? The original painted
// one after the other, so nobody had to know. With a depth buffer such a place
// flickers. Here every surface gets a layer, and the card moves the depth of
// the higher ones a hair towards the eye. What lies apart does not need one.
// Nothing of the system here.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <vector>

namespace RallyLayers {
struct Point {
    double x,y,z;
    Point operator+(Point p)const {return {x+p.x,y+p.y,z+p.z};}
    Point operator-(Point p)const {return {x-p.x,y-p.y,z-p.z};}
    Point operator*(double by)const {return {x*by,y*by,z*by};}
};
inline double dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Point cross(Point a,Point b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}

struct Range { uint32_t first,count;bool bothSides; };          // of the indices
constexpr double apart=10;                                      // units between two planes that count as one
constexpr int most=7;

struct Triangle { Point corners[3],normal;double level;int polygon;bool bothSides; };
struct Overlap { double area=0,height=0; };                     // of the second above the first, times the area

// Where the second lies over the first, seen along the normal of the first.
inline Overlap overlap(const Triangle &a,const Triangle &b) {
    const Point along=a.corners[1]-a.corners[0],right=along*(1/std::sqrt(dot(along,along))),up=cross(a.normal,right);
    struct Flat { double x,y; };
    const auto flat=[&](Point p){const Point from=p-a.corners[0];return Flat{dot(from,right),dot(from,up)};};
    Flat shape[8],cut[8];int count=3;
    for(int n=0;n<3;n++)shape[n]=flat(b.corners[n]);
    for(int n=0;n<3 && count;n++){
        const Flat from=flat(a.corners[n]),to=flat(a.corners[(n+1)%3]);
        const auto inside=[&](Flat p){return (to.x-from.x)*(p.y-from.y)-(to.y-from.y)*(p.x-from.x);};
        int kept=0;
        for(int k=0;k<count;k++){
            const Flat p=shape[k],q=shape[(k+1)%count];const double sp=inside(p),sq=inside(q);
            if(sp>=0)cut[kept++]=p;
            if((sp>0 && sq<0) || (sp<0 && sq>0)){const double t=sp/(sp-sq);cut[kept++]={p.x+(q.x-p.x)*t,p.y+(q.y-p.y)*t};}
        }
        std::copy(cut,cut+kept,shape);count=kept;
    }
    Overlap result;Flat middle={0,0};
    for(int k=0;k<count;k++){
        const Flat p=shape[k],q=shape[(k+1)%count];
        result.area+=(p.x*q.y-p.y*q.x)/2;middle.x+=p.x/count;middle.y+=p.y/count;
    }
    result.area=std::fabs(result.area);
    const Point place=a.corners[0]+right*middle.x+up*middle.y;
    result.height=result.area*(b.level-dot(b.normal,place))/dot(b.normal,a.normal);
    return result;
}

// A layer for each corner, 0 for almost all of them. A polygon is what shares its corners.
inline std::vector<float> find(const float *corners,size_t numbers,size_t count,const uint32_t *indices,const std::vector<Range> &ranges) {
    std::vector<uint32_t> parent(count);
    std::iota(parent.begin(),parent.end(),0u);
    const auto root=[&](uint32_t n){while(parent[n]!=n)n=parent[n]=parent[parent[n]];return n;};
    std::vector<Triangle> triangles;std::vector<double> areas(count,0);
    for(const Range &range:ranges)for(size_t n=range.first;n+2<(size_t)range.first+range.count;n+=3){
        const uint32_t *index=indices+n;
        Triangle t{};
        for(int k=0;k<3;k++){const float *p=corners+numbers*index[k];t.corners[k]={p[0],p[1],p[2]};}
        const Point normal=cross(t.corners[1]-t.corners[0],t.corners[2]-t.corners[0]);const double length=std::sqrt(dot(normal,normal));
        for(int k=1;k<3;k++){const uint32_t one=root(index[0]),other=root(index[k]);parent[std::max(one,other)]=std::min(one,other);}
        if(length<1)continue;
        t.normal=normal*(1/length);t.level=dot(t.normal,t.corners[0]);t.polygon=(int)index[0];t.bothSides=range.bothSides;
        triangles.push_back(t);
    }
    for(Triangle &t:triangles){
        t.polygon=(int)root((uint32_t)t.polygon);
        const Point normal=cross(t.corners[1]-t.corners[0],t.corners[2]-t.corners[0]);areas[(size_t)t.polygon]+=std::sqrt(dot(normal,normal))/2;
    }

    // ---- every pair of polygons over each other in one plane
    const double cell=1500;
    std::unordered_map<uint64_t,std::vector<int>> cells;
    std::vector<int> asked(triangles.size(),-1);
    std::map<std::pair<int,int>,Overlap> pairs;                 // the lower number first
    for(int n=0;n<(int)triangles.size();n++){
        const Triangle &t=triangles[(size_t)n];
        int64_t low[3],high[3];
        const auto range=[&](int axis,double a,double b,double c){low[axis]=(int64_t)std::floor((std::min({a,b,c})-apart)/cell);high[axis]=(int64_t)std::floor((std::max({a,b,c})+apart)/cell);};
        range(0,t.corners[0].x,t.corners[1].x,t.corners[2].x);range(1,t.corners[0].y,t.corners[1].y,t.corners[2].y);range(2,t.corners[0].z,t.corners[1].z,t.corners[2].z);
        if((high[0]-low[0]+1)*(high[1]-low[1]+1)*(high[2]-low[2]+1)>20000)continue;
        for(int64_t x=low[0];x<=high[0];x++)for(int64_t y=low[1];y<=high[1];y++)for(int64_t z=low[2];z<=high[2];z++){
            auto &here=cells[(uint64_t)(x&0x1fffff)<<42|(uint64_t)(y&0x1fffff)<<21|(uint64_t)(z&0x1fffff)];
            for(const int m:here){
                const Triangle &other=triangles[(size_t)m];
                if(asked[(size_t)m]==n || other.polygon==t.polygon)continue;
                asked[(size_t)m]=n;
                const double facing=dot(t.normal,other.normal);
                if((t.bothSides || other.bothSides?std::fabs(facing):facing)<.9998)continue;
                double far=0;
                for(const Point &p:other.corners)far=std::max(far,std::fabs(dot(t.normal,p)-t.level));
                if(far>apart)continue;
                const bool ahead=t.polygon<other.polygon;
                const Overlap found=ahead?overlap(t,other):overlap(other,t);
                if(found.area<200)continue;                     // smaller than a coin
                auto &pair=pairs[{std::min(t.polygon,other.polygon),std::max(t.polygon,other.polygon)}];
                pair.area+=found.area;pair.height+=found.height;
            }
            here.push_back(n);
        }
    }

    // ---- what lies on what: the one in front, or the smaller one, as a window on its wall, or the later one
    std::vector<std::pair<int,int>> order;                      // below, above
    for(const auto &[pair,found]:pairs){
        const double height=found.height/found.area,one=areas[(size_t)pair.first],two=areas[(size_t)pair.second];
        const bool second=std::fabs(height)>.25?height>0:std::fabs(one-two)>.01*std::max(one,two)?two<one:true;
        order.push_back(second?pair:std::pair(pair.second,pair.first));
    }
    std::vector<int> layers(count,0);
    for(int round=0;round<most;round++){
        bool settled=true;
        for(const auto &[below,above]:order)if(layers[(size_t)above]<=layers[(size_t)below] && layers[(size_t)below]<most){layers[(size_t)above]=layers[(size_t)below]+1;settled=false;}
        if(settled)break;
    }
    std::vector<float> result(count);
    for(size_t n=0;n<count;n++)result[n]=(float)layers[root((uint32_t)n)];
    return result;
}
}
