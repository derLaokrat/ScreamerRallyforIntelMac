// Native Metal preview renderer. Game data is supplied separately from owned assets.
#include <metal_stdlib>
using namespace metal;
struct VertexIn {
    float3 position [[attribute(0)]];
    float2 uv [[attribute(1)]];
    float4 color [[attribute(2)]];
    float3 normal [[attribute(3)]];
};
// Must match ConditionsUniforms in Conditions.inc. These are presentation-only.
struct ConditionsUniforms {
    float4 weights; // night haze, original fog, reserved, Glide W scale
    float4 fogColor;
    float4 nightTable[16];
    float4 fogTable[16];
};
struct Uniforms {
    float4x4 relativeWorldToClip;
    float4 eye;
    float4 options; // textured, alpha threshold, original blend equation, S1 A0 reflection
    float4x4 localToWorld;
    float4x4 reflectionWorldToView;
    float4 reflectionScroll;
    ConditionsUniforms conditions;
};
struct VertexOut {
    float4 position [[position]];
    float2 uv;
    float4 color;
    float3 relativeWorld;
    float viewDepth;
};
// Original S1 C2270/C24E0 and DBB raster path. Preserve signed UVs
// through interpolation; the repeating sampler wraps only at texture access.
float2 originalS1ReflectionUV(float3 view, float3 normal, float2 scroll) {
    float3 incident = view * rsqrt(max(dot(view, view), 1.0e-20));
    float3 reflected = 2.0 * dot(normal, incident) * normal - incident;
    // FNINIT + FIST rounds nearest with ties-to-even; source normals stay unnormalized.
    return (127.0 + rint(127.0 * reflected.xz)) / 256.0 - scroll;
}
vertex VertexOut worldVertex(VertexIn v [[stage_in]], constant Uniforms &u [[buffer(1)]]) {
    VertexOut o;
    o.relativeWorld = (u.localToWorld * float4(v.position, 1.0)).xyz - u.eye.xyz;
    o.position = u.relativeWorldToClip * float4(o.relativeWorld, 1.0);
    o.viewDepth = o.position.w;
    // Only adjust clip depth. UV projection and original W fog remain intact.
    float pull = u.reflectionScroll.z;
    if (pull != 0.0 && o.position.w > 128.0)
        o.position.z -= min(o.position.z, pull * 128.0 / max(o.position.w - pull, 128.0));
    o.uv = v.uv;
    o.color = v.color;
    if (u.options.w > 0.5) {
        float3 world = (u.localToWorld * float4(v.position, 1.0)).xyz;
        float3 view = (u.reflectionWorldToView * float4(world, 1.0)).xyz;
        float3 n = (u.reflectionWorldToView * u.localToWorld * float4(v.normal, 0.0)).xyz;
        o.uv = originalS1ReflectionUV(view, n, u.reflectionScroll.xy);
    }
    return o;
}
// Night artwork is selected from the owned original texture/model banks.
// Preserve its colors; the original 3dfx night mode only adds black distance haze.
float originalFogAmount(float depth, constant float4 *table) {
    // Original Glide table coordinates (guFogTableIndexToW), interpolated in
    // camera W depth. World-space radial distance is a different fog model.
    float w=clamp(depth,1.0,52428.0);
    float exponent=floor(log2(w)),mantissa=w/exp2(exponent);
    uint lane=mantissa>=1.6?3u:mantissa>=4.0/3.0?2u:mantissa>=8.0/7.0?1u:0u;
    uint a=min(uint(exponent)*4u+lane,62u),b=a+1u;
    float wa=exp2(3.0+float(a/4u))/float(8u-a%4u);
    float wb=exp2(3.0+float(b/4u))/float(8u-b%4u);
    return mix(table[a/4u][a%4u],table[b/4u][b%4u],saturate((w-wa)/(wb-wa)));
}
float3 conditionsWorldRGB(float3 color, float viewDepth, constant ConditionsUniforms &conditions) {
    float night=saturate(conditions.weights.x),fog=saturate(conditions.weights.y);
    if(night<=0 && fog<=0)return color; // Preserve the original Day result exactly.
    if(night>0)color*=1-originalFogAmount(viewDepth,conditions.nightTable)*night;
    if(fog>0){
        float amount=originalFogAmount(viewDepth*conditions.weights.w,conditions.fogTable)*fog;
        color=mix(color,conditions.fogColor.rgb,amount);
    }
    return color;
}
float3 conditionsSkyRGB(float3 color, constant ConditionsUniforms &conditions) {
    // Original Fog disables the sky and draws RGB565 BDF7 as a flat fill.
    // That quantized fill is distinct from Glide's B8B8B8 fog blend color.
    return conditions.weights.y>0 ? float3(184.0,188.0,184.0)/255.0 : color;
}
fragment float4 worldFragment(VertexOut v [[stage_in]], constant Uniforms &u [[buffer(1)]],
                              texture2d<float> tex [[texture(0)]], sampler sampling [[sampler(0)]]) {
    float4 color = v.color;
    if (u.options.x > 0.5) color *= tex.sample(sampling, v.uv);
    if (color.a < u.options.y) discard_fragment();
    // Original textures contain authored shading. Opaque and keyed world
    // materials both write an opaque result after the key test.
    // Original mode 7 grey light cones use 2*source*destination and disable fog.
    float3 rgb=abs(u.options.z-2.0)<0.1?color.rgb:conditionsWorldRGB(color.rgb,v.viewDepth,u.conditions);
    return float4(rgb, u.options.z > 0.5 ? color.a : 1.0);
}
// Original Screamer E0 programmable blending. The destination is the
// current render attachment, so sorted overlapping effects compose in order.
struct S1PaletteTable {
    uchar nearest[64*64*64];
    uchar4 rgba[64*256];
};
fragment float4 s1PaletteFragment(VertexOut v [[stage_in]], float4 destination [[color(0)]],
                                  texture2d<uint,access::read> mask [[texture(0)]],
                                  device const S1PaletteTable &table [[buffer(2)]]) {
    uint2 extent=uint2(mask.get_width(),mask.get_height());
    uint2 pixel=min(uint2(saturate(v.uv)*float2(extent)),extent-1u);
    uint row=mask.read(pixel).r;
    // The three zero-strength rows are identity maps in all six tracks.
    // Preserve high-resolution background colors outside the effect.
    if(row==0u || row==32u || row==48u)return destination;
    uint3 rgb=uint3(saturate(destination.rgb)*63.0f+0.5f);
    uint index=table.nearest[(rgb.r*64u+rgb.g)*64u+rgb.b];
    return float4(table.rgba[row*256u+index])/255.0f;
}
struct FramebufferOut { float4 position [[position]]; float2 uv; };
struct FramebufferUniforms { float4 destination;float4 source; };
vertex FramebufferOut framebufferVertex(uint id [[vertex_id]],constant FramebufferUniforms &u [[buffer(0)]]) {
    const float2 positions[6]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(-1,1),float2(1,-1),float2(1,1)};
    FramebufferOut result;result.position=float4(u.destination.xy+positions[id]*u.destination.zw,0,1);
    result.uv=u.source.xy+float2((positions[id].x+1)*.5,(1-positions[id].y)*.5)*u.source.zw;return result;
}
fragment float4 framebufferFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],sampler sampling [[sampler(0)]]) {
    return float4(tex.sample(sampling,v.uv).rgb,1);
}
fragment float4 overlayFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],sampler sampling [[sampler(0)]]) {
    return tex.sample(sampling,v.uv);
}
// Outside the 4:3 cockpit, continue a few columns of the original trim.
// Alpha follows the live silhouette. Curve and darken it towards the doors
// without copying a dial or stretching the center of the dashboard.
fragment float4 dashboardSideFragment(FramebufferOut v [[stage_in]],
                                       texture2d<float> tex [[texture(0)]],
                                       sampler sampling [[sampler(0)]]) {
    bool left = v.uv.x < 0.0;
    float distance = saturate(left ? -v.uv.x : v.uv.x - 1.0);
    float inset = (0.5 + 5.0 * smoothstep(0.0, 0.65, distance)) / 640.0;
    float2 uv = float2(left ? inset : 1.0 - inset, v.uv.y - 0.04 * distance * distance);
    float4 trim = tex.sample(sampling, uv);
    trim.rgb *= 1.0 - 0.60 * smoothstep(0.0, 1.0, distance);
    return trim;
}
fragment float4 backgroundFragment(FramebufferOut v [[stage_in]],constant float4 &color [[buffer(0)]],constant Uniforms &u [[buffer(1)]],texture2d<float> tex [[texture(0)]],sampler sampling [[sampler(0)]]) {
    float4 result=color.a>=0 ? color : float4(tex.sample(sampling,v.uv).rgb,1);
    return float4(conditionsSkyRGB(result.rgb,u.conditions),result.a);
}

// The private Rally pack supplies straight-alpha glass paint plus a repeating
// environment. Interpolate normals, not already reflected texture coordinates.
struct RallyPane {
    float4 position [[position]];
    float2 uv;
    float3 normal;
    float3 view;
};
vertex RallyPane rallyGlassVertex(VertexIn v [[stage_in]], constant Uniforms &u [[buffer(1)]]) {
    float4 world=u.localToWorld*float4(v.position,1);
    RallyPane out;
    out.position=u.relativeWorldToClip*float4(world.xyz-u.eye.xyz,1);
    out.uv=v.uv;
    out.normal=(u.reflectionWorldToView*u.localToWorld*float4(v.normal,0)).xyz;
    out.view=(u.reflectionWorldToView*world).xyz;
    return out;
}
fragment float4 rallyGlassFragment(RallyPane in [[stage_in]], constant Uniforms &u [[buffer(1)]],
        texture2d<float> paint [[texture(0)]],texture2d<float> sky [[texture(1)]],
        sampler surface [[sampler(0)]], sampler wrap [[sampler(1)]]) {
    float3 v=in.view*rsqrt(max(dot(in.view,in.view),1e-10f));
    float3 n=in.normal*rsqrt(max(dot(in.normal,in.normal),1e-10f));
    float3 ray=2.f*dot(n,v)*n-v;
    // Use pane coordinates to keep the footprint two-dimensional at grazing
    // angles. The reflected ray and original scroll move the sky as we turn.
    float2 stretch=float2(paint.get_width(),paint.get_height());
    stretch=max(float2(.38f),stretch*.82f/max(stretch.x,stretch.y));
    float2 uv=.5f+(in.uv-.5f)*stretch+ray.xz*.16f-u.reflectionScroll.xy;
    float4 tint=paint.sample(surface,in.uv);
    float3 reflected=sky.sample(wrap,uv).rgb;
    float grazing=powr(saturate(1.f-abs(dot(v,n))),4.f);
    float visibility=(1.f-tint.a)*(1.f+.20f*grazing);
    float3 rgb=mix(tint.rgb,reflected,saturate(visibility));
    return float4(conditionsWorldRGB(rgb,in.position.w>0 ? 1.f/in.position.w : 0.f,u.conditions),1.f);
}

// Grayscale material detail rides on the original track colors. Keep the
// texture footprint stationary across sector joins, camera changes and fog.
fragment float4 rallyTerrainFragment(VertexOut v [[stage_in]], constant Uniforms &u [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> gravel [[texture(1)]],
        texture2d<float> verge [[texture(2)]],sampler surface [[sampler(0)]],
        sampler tile [[sampler(1)]]) {
    float3 albedo=base.sample(surface,v.uv).rgb;
    float3 normal=cross(dfdx(v.relativeWorld),dfdy(v.relativeWorld));
    float slope=abs(normal.y)*rsqrt(max(dot(normal,normal),1.e-12f));
    float2 pos=v.relativeWorld.xz+u.eye.xz;
    float2 uv=float2(pos.x*.8f+pos.y*.6f,pos.y*.8f-pos.x*.6f)/1750.f;
    float2 lawn=float2(pos.x*.6f-pos.y*.8f,pos.y*.6f+pos.x*.8f)/1480.f;
    // Local contrast removes brightness variations between the two source
    // scans. Mirror repeat avoids a hard join at the edge of either tile.
    float chips=gravel.sample(tile,uv).r-gravel.sample(tile,uv,bias(3.f)).r;
    float grass=verge.sample(tile,lawn).r-verge.sample(tile,lawn,bias(3.f)).r;
    float green=smoothstep(-.045f,.03f,albedo.g-albedo.r)*smoothstep(.015f,.14f,albedo.g-albedo.b);
    float detail=mix(chips*1.25f,grass*1.36f,green);
    float mask=smoothstep(.46f,.77f,slope)*(1.f-smoothstep(5000.f,18500.f,v.viewDepth));
    float3 rgb=v.color.rgb*albedo*(1.f+mask*clamp(detail,-.42f,.42f));
    return float4(conditionsWorldRGB(rgb,v.viewDepth,u.conditions),1.f);
}
