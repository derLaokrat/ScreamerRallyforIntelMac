// SPDX-License-Identifier: GPL-3.0-only
// Night and fog as the original computes them, and rain, for the shaders.
#include <array>
#include <cmath>
#include <cstdint>
#include <simd/simd.h>

struct ConditionsUniforms {
    simd::float4 weights;  // night haze, original fog, haze in the hall, Glide W scale
    simd::float4 fogColor;
    simd::float4 nightTable[16]; // Black haze uses a separate endpoint.
    simd::float4 fogTable[16]; // Original 64-byte Glide table, normalized for Metal.
    simd::float4 rain;     // how wet the ground is, 1 while it rains, seconds for what moves in it
    simd::float4 air;      // the color of the air by day, and how much of it lies over a unit of the way
    simd::float4 sun;      // from where it shines on leaves, and how golden the evening is; less than 0 in another light
};
static_assert(sizeof(ConditionsUniforms)==592,"Conditions uniform layout must match Metal");

namespace Conditions {
enum class Light { Day, Night, Fog, Rain };
// The table that the original gives to its 3dfx card (5527A): how much of the
// haze lies over a distance, in 64 steps of 1/w. The first 35 are clear.
inline std::array<uint8_t,64> hazeTable(int distance) {
    const float far=-(float)distance;
    std::array<uint8_t,64> table{};
    for(int index=3;index<32;index++){
        float depth=-800.f*(index-3);
        if(depth<far)depth=far-1;
        table[32+index]=static_cast<uint8_t>(255.0*std::sin(static_cast<double>(depth)/far*1.570796327));
    }
    return table;
}
// The dark begins earlier for the cameras beside the course. The air of the
// stadium's hall is our own: the far end lies in a light haze. A road stays wet
// for a while after the rain. In a wide land one sees the air by day; at night, in
// fog and in the rain it has its own way to hide what is far.
constexpr simd::float4 kNoon={.46011f,.72017f,.52012f,0};
inline ConditionsUniforms makeUniforms(Light light,bool hall=false,bool beside=false,float wet=0,double seconds=0,simd::float4 air={0,0,0,0},simd::float4 sun=kNoon) {
    static const auto fog=hazeTable(25000),night=hazeTable(35000*3/2),near=hazeTable(27000*3/2);
    ConditionsUniforms result={(simd::float4){light==Light::Night?1.f:0.f,light==Light::Fog?1.f:0.f,hall?.30f:0.f,1},
                               (simd::float4){184.f/255,184.f/255,184.f/255,0},{},{},
                               (simd::float4){wet,light==Light::Rain?1.f:0.f,(float)std::fmod(seconds,512.),0},light==Light::Day?air:(simd::float4){0,0,0,0},
                               light==Light::Day?sun:(simd::float4){kNoon.x,kNoon.y,kNoon.z,-sun.w}};          // less than 0: the land was painted for the evening, but it is another time
    for(int index=0;index<64;index++){
        result.fogTable[index/4][index%4]=fog[(size_t)index]/255.f;
        result.nightTable[index/4][index%4]=(beside?near:night)[(size_t)index]/255.f;
    }
    return result;
}
} // namespace Conditions
