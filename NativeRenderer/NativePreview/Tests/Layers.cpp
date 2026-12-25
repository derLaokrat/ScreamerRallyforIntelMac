// SPDX-License-Identifier: GPL-3.0-only
// The order of surfaces in one plane (RallyLayers.hpp), without a Mac: a wall
// with a window and its handle, a row of trees, a road and what only looks close.
#include "../Sources/RallyLayers.hpp"
#include <cassert>
#include <cstdio>
#include <random>

using namespace RallyLayers;

struct Scene {
    std::vector<float> corners;std::vector<uint32_t> indices;std::vector<Range> ranges;
    // A quad gets corners of its own, as every polygon of a course.
    int quad(Point a,Point b,Point c,Point d,bool bothSides=false){
        const auto first=(uint32_t)(corners.size()/3);
        for(const Point &p:{a,b,c,d})for(double value:{p.x,p.y,p.z})corners.push_back((float)value);
        ranges.push_back({(uint32_t)indices.size(),6,bothSides});
        for(uint32_t n:{0u,1u,2u,0u,2u,3u})indices.push_back(first+n);
        return (int)first;
    }
    int wall(double x0,double y0,double x1,double y1,double z,bool bothSides=false){return quad({x0,y0,z},{x1,y0,z},{x1,y1,z},{x0,y1,z},bothSides);}
    std::vector<float> layers()const {return find(corners.data(),3,corners.size()/3,indices.data(),ranges);}
};

int main() {
    {   // a window on its wall, its handle on the window, all in one plane and in any order
        Scene s;
        const int handle=s.wall(1400,1400,1450,1420,500),wall=s.wall(0,0,4000,3000,500),window=s.wall(1000,1000,2000,2000,500),far=s.wall(5000,0,9000,3000,500);
        const auto layer=s.layers();
        assert(layer[(size_t)wall]==0 && layer[(size_t)window]==1 && layer[(size_t)handle]==2 && layer[(size_t)far]==0);
        for(int n=1;n<4;n++)assert(layer[(size_t)(window+n)]==1);
    }
    {   // what stands in front counts more than size, and what stands apart needs no layer
        Scene s;
        const int small=s.wall(1000,1000,2000,2000,500),large=s.wall(0,0,4000,3000,502),free=s.wall(0,0,4000,3000,530),back=s.quad({4000,0,500},{0,0,500},{0,3000,500},{4000,3000,500});
        const auto layer=s.layers();
        assert(layer[(size_t)small]==0 && layer[(size_t)large]==1 && layer[(size_t)free]==0 && layer[(size_t)back]==0);
    }
    {   // the back of something with two sides is there too
        Scene s;
        const int one=s.wall(0,0,4000,3000,500),two=s.quad({3000,0,500},{1000,0,500},{1000,3000,500},{3000,3000,500},true);
        const auto layer=s.layers();
        assert(layer[(size_t)one]==0 && layer[(size_t)two]==1);
    }
    {   // a row of trees that overlap at their sides, and a road in pieces that only touch
        Scene s;
        std::vector<int> trees,road;
        for(int n=0;n<9;n++)trees.push_back(s.wall(n*3000,0,n*3000+3400,6000,-700));
        for(int n=0;n<9;n++)road.push_back(s.quad({n*3000.,0,0},{n*3000.,0,2000},{n*3000.+3000,0,2000},{n*3000.+3000,0,0}));
        const auto layer=s.layers();
        for(int n=0;n<9;n++){
            assert(layer[(size_t)road[(size_t)n]]==0);
            if(n)assert(layer[(size_t)trees[(size_t)n]]!=layer[(size_t)trees[(size_t)n-1]]);
        }
    }
    {   // many of them at once: two that lie over each other never share a layer
        Scene s;std::mt19937 random(7);
        std::uniform_real_distribution<double> place(0,40000),size(300,2500);
        struct Box { double x0,y0,x1,y1;int corner; };
        std::vector<Box> boxes;
        for(int n=0;n<300;n++){const double x=place(random),y=place(random),w=size(random),h=size(random);boxes.push_back({x,y,x+w,y+h,s.wall(x,y,x+w,y+h,0)});}
        const auto layer=s.layers();int both=0;
        for(const auto &a:boxes)for(const auto &b:boxes)if(&a<&b){
            const double w=std::min(a.x1,b.x1)-std::max(a.x0,b.x0),h=std::min(a.y1,b.y1)-std::max(a.y0,b.y0);
            if(w>0 && h>0 && w*h>500){both++;assert(layer[(size_t)a.corner]!=layer[(size_t)b.corner]);}
        }
        assert(both>50);
    }
    assert(find(nullptr,3,0,nullptr,{}).empty());
    std::puts("Layers OK");
}
