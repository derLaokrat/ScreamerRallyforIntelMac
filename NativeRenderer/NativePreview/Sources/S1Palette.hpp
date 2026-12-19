// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace S1Palette {
constexpr size_t colors=256, rows=64, levels=64;
constexpr size_t tableBytes=3*colors+rows*colors;

// Matches S1PaletteTable in World.metal. Expand the small original table
// once on load, keeping per-fragment work to two indexed reads.
struct Table {
    uint8_t nearest[levels*levels*levels];
    uint8_t rgba[rows*colors][4];
};
static_assert(sizeof(Table)==levels*levels*levels+rows*colors*4);

inline void build(Table &table,const uint8_t *col,size_t bytes) {
    if(bytes!=tableBytes || !col || *std::max_element(col,col+3*colors)>=levels)
        throw std::runtime_error("Invalid original Screamer COL/SMG table");
    const auto *smg=col+3*colors;
    for(size_t i=0;i<rows*colors;++i){
        for(int c=0;c<3;++c)table.rgba[i][c]=(col[3*smg[i]+c]*259+33)>>6;
        table.rgba[i][3]=255;
    }
    // The original has an indexed framebuffer. Filtered Metal pixels need
    // a nearest RGB666 index. The low byte breaks ties by palette order.
    for(int r=0;r<64;++r)for(int g=0;g<64;++g){
        unsigned best[64];
        std::fill_n(best,64,~0u);
        for(unsigned i=0;i<colors;++i){
            int dr=r-col[3*i], dg=g-col[3*i+1], blue=col[3*i+2];
            int rg=dr*dr+dg*dg;
            for(int b=0;b<64;++b){
                unsigned key=((rg+(b-blue)*(b-blue))<<8)|i;
                best[b]=std::min(best[b],key);
            }
        }
        for(int b=0;b<64;++b)table.nearest[(r*64+g)*64+b]=uint8_t(best[b]);
    }
}

inline void validateRows(const uint8_t *data,size_t bytes,size_t w,size_t h) {
    if(!data || !w || !h || w>256 || h>256 || bytes!=w*h || *std::max_element(data,data+bytes)>=rows)
        throw std::runtime_error("Invalid original Screamer SMG mask");
}
} // namespace S1Palette
