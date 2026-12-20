// SPDX-License-Identifier: GPL-3.0-only
#include "PanelEdges.hpp"
#include <cassert>
int main() {
    using namespace panel;
    constexpr int w=48,h=48;
    std::vector<uint8_t> dark(w*h*4,50), light(w*h*4,125);
    for(int i=3;i<w*h*4;i+=4)dark[i]=light[i]=255;
    const Segment left={{4,24},{43,24}},right={{43,11},{4,11}};
    Map a={dark.data(),w,h},b={light.data(),w,h};
    std::vector<Correction> ca(w*h),cb(w*h);
    match(a,a,left,b,right,ca);
    match(b,b,right,a,left,cb);
    assert(ca[24*w+14].rgb[0]==cb[11*w+33].rgb[0]);
    assert(ca[24*w+14].rgb[0]==88);
    assert(ca[5*w+14].weight==0);
    Stats before;
    compare(a,left,b,right,before);
    assert(before.mean()==75);
    auto variant=dark;
    variant[4*(24*w+20)]=250;
    variant[4*(24*w+21)+3]=0;
    std::vector<Correction> protectedPixels(w*h);
    match({variant.data(),w,h},a,left,b,right,protectedPixels);
    assert(protectedPixels[24*w+20].weight==0);
    assert(protectedPixels[24*w+21].weight==0);
}
