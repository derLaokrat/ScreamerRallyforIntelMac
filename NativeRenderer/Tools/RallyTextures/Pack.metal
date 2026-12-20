// SPDX-License-Identifier: GPL-3.0-only
#include <metal_stdlib>
using namespace metal;
struct Region { float4 rect; uint mode,flip,variant; };
constexpr sampler source(coord::normalized, filter::linear, address::clamp_to_edge);
constexpr sampler paint(coord::normalized, filter::linear, mip_filter::linear, address::clamp_to_edge);
float3 panel(texture2d<float,access::sample> art, float2 uv, float4 region, float lod) {
    return art.sample(paint,mix(region.xy,region.zw,saturate(uv)),level(lod)).rgb;
}
// Reconstruct the silhouette from the original straight-alpha mask. A gently
// smoothed contour is thresholded at output resolution, with a narrow rubber
// seal on the inside and a highlight along the painted edge.
float4 glazing(texture2d<float,access::sample> base, float2 uv, float4 orig) {
    float2 texel=1.f/float2(base.get_width(),base.get_height());
    float4 sum=0.f;
    float3 paintSum=0.f;
    float weight=0.f;
    for(int y=-2;y<=2;y++)for(int x=-2;x<=2;x++){
        float4 tap=base.sample(source,uv+float2(x,y)*texel*.72f,level(0.f));
        float f=exp(-.39f*float(x*x+y*y));
        sum+=f*tap;
        paintSum+=f*tap.rgb*smoothstep(.6f,.96f,tap.a);
        weight+=f;
    }
    sum/=weight;
    float a=smoothstep(.62f,.75f,sum.a);
    float seal=smoothstep(.48f,.57f,sum.a)*(1.f-a);
    float3 body=paintSum/max(.04f,weight*saturate((sum.a-.4f)/.6f));
    body=mix(saturate(body),orig.rgb,smoothstep(.79f,.995f,sum.a));
    float3 tint=mix(float3(.035f,.058f,.095f),orig.rgb,.40f);
    tint+=float3(.045f,.065f,.085f)*(1.f-uv.y);
    float3 color=mix(mix(tint,float3(.045f),seal),body,a);
    float opacity=mix(mix(.46f,.94f,seal),1.f,a);
    return float4(color,opacity);
}
// Keep the game's single-channel alpha masks in their original UV space.
// This shader is used by the offline pack compiler, never on the race loop.
kernel void bake(texture2d<float,access::sample> base [[texture(0)]],
                 texture2d<float,access::sample> reference [[texture(1)]],
                 texture2d<float,access::sample> art [[texture(2)]],
                 texture2d<float,access::write> result [[texture(3)]],
                 texture2d<float,access::sample> wear [[texture(4)]],
                 constant Region &r [[buffer(0)]],uint2 gid [[thread_position_in_grid]]) {
    if(gid.x>=result.get_width()||gid.y>=result.get_height())return;
    float2 size(result.get_width(),result.get_height()), uv=(float2(gid)+.5f)/size;
    float4 orig=base.sample(source,uv,level(0.f));
    float2 p=r.flip?float2(1.f-uv.x,uv.y):uv;
    float2 ratio=(r.rect.zw-r.rect.xy)*float2(art.get_width(),art.get_height())/size;
    float lod=clamp(log2(min(ratio.x,ratio.y)),0.f,2.f);
    // UVs on the upper door edges start below the top of the atlas.
    // Reserve that margin for paint so the windows never clip lettering.
    if(base.get_width()==254u && r.variant>1u){
        float inset=r.variant==3u ? .21f : (r.variant==5u ? .025f : .104f);
        float body=smoothstep(.11f,.24f,uv.x)*(1.f-smoothstep(.72f,.8f,uv.x));
        float pad=inset*body;
        p.y=saturate((p.y-pad)/(1.f-pad));
    }
    // Center the rear quarter lettering behind the Motrail's door crease.
    // The opposite side uses an independently painted, mirrored atlas.
    if(base.get_width()==254u && r.variant==1u && !r.flip){
        float shift=smoothstep(.175f,.319f,uv.x)*(1.f-smoothstep(.350f,.435f,uv.x));
        p.x+=.046f*shift;
    }
    float3 hd=panel(art,p,r.rect,lod);
    if(r.mode==10u) {
        // Keep the original light positions and track palette. Add fine
        // cloud structure only within daylight sky pixels, fading at seams.
        constexpr sampler wrap(coord::normalized,filter::linear,address::repeat);
        float3 coarse=base.sample(wrap,uv,level(2.f)).rgb;
        float3 detail=hd-art.sample(paint,uv,level(4.f)).rgb;
        float2 edge=min(uv,1.f-uv);
        float sky=float(r.variant)*smoothstep(.36f,.75f,coarse.b)*smoothstep(.006f,.045f,min(edge.x,edge.y));
        float3 skyRGB=mix(orig.rgb,hd,.52f)+detail*.44f;
        float3 lampRGB=orig.rgb+.48f*(orig.rgb-coarse)+.10f*max(coarse-.48f,0.f);
        result.write(float4(mix(lampRGB,skyRGB,sky),1.f),gid);
        return;
    }
    if(r.mode==3u || r.mode==8u || r.mode==9u || r.mode==11u){
        orig=glazing(base,uv,orig);
        // The original green livery split a decal between the glass
        // material and the quarter panel. The new version is all on the door.
        if(r.variant==3u && base.get_width()==128u && base.get_height()==32u){
            float mask=smoothstep(.63f,.77f,uv.y)*(1.f-smoothstep(.37f,.46f,uv.x));
            float split=smoothstep(.104f,.12f,uv.x+.076f*(uv.y-1.f));
            float3 color=mix(float3(.03f,.38f,.07f),float3(1.f,.81f,.014f),split);
            orig.rgb=mix(orig.rgb,color,mask*step(.999f,orig.a));
        }
        if(r.mode==11u)hd=orig.rgb;
    }
    if(r.variant==1u && base.get_width()==254u){
        // Both UV islands meet on the same front corner. A common neutral
        // silver return avoids wrapping half a sponsor name over the join.
        float3 edge=mix(float3(.92f,.925f,.94f),float3(.53f,.535f,.55f),smoothstep(.34f,.96f,uv.y));
        float2 pos=(uv-float2(.941f,.478f))/float2(.028f,.06f);
        float dist=length(max(abs(pos)-.78f,0.f));
        float signal=1.f-smoothstep(.15f,.25f,dist);
        edge=mix(edge,float3(.105f,.105f,.102f),1.f-smoothstep(.45f,.53f,dist));
        float line=1.f-smoothstep(.008f,.018f,abs(uv.y-.613f));
        edge=mix(edge,float3(.18f),line);
        edge=mix(edge,float3(1.f,.42f,.043f)*(.9f+.22f*cos(uv.y*425.f))+.18f*saturate(-pos.y),signal);
        hd=mix(hd,edge,smoothstep(.877f,.891f,uv.x)*smoothstep(.29f,.352f,uv.y));
    }
    float3 delta=orig.rgb-reference.sample(source,uv,level(0.f)).rgb;
    if(r.mode==1) {
        // Preserve the original lamp state. Spread the light to adjacent
        // lens pixels while suppressing bleed onto paint and bumper text.
        float3 lamp=base.sample(source,uv,level(1.f)).rgb-reference.sample(source,uv,level(1.f)).rgb;
        float red=smoothstep(.06f,.24f,hd.r-max(hd.g,hd.b));
        float mask=smoothstep(.035f,.24f,max(lamp.r,delta.r));
        hd=saturate(hd+mix(delta*.55f,delta+float3(.29f,.076f,.022f)*mask,red));
    } else if(r.mode==2) {
        // Apply the actual damage frame where it diverges from the intact paint.
        float severity=smoothstep(.10f,.65f,length(delta));
        // Recover creases and bare metal at the original impact sites.
        // Warp the new paint instead of fading back to a pixelated panel.
        float2 aspect=float2(size.x/size.y,1.f);
        float2 q=fract((uv-.5f)*aspect*.78f+.5f);
        float dent=wear.sample(paint,q,level(.25f)).r-.49f;
        float cavity=wear.sample(paint,q,level(4.f)).r-.49f;
        float2 offset=(delta.rg*.038f+float2(cavity,dent)*.16f)/max(aspect,.5f);
        float3 crushed=panel(art,p+offset,r.rect,lod);
        float chip=smoothstep(.04f,.18f,abs(dent-cavity))*severity;
        float3 steel=(.4f+dent)*float3(.95f,.975f,1.f);
        hd=mix(hd,crushed,severity);
        hd=mix(hd,steel,chip)+severity*(delta*.50f+dent*.8f);
        hd*=1.f-severity*.22f;
    } else if(r.mode==3) {
        // The hatch lettering and the rear glass share a single material.
        float band=smoothstep(.721f,.737f,uv.y)*(1.f-smoothstep(.963f,.99f,uv.y));
        band*=smoothstep(.07f,.15f,uv.x)*(1.f-smoothstep(.85f,.94f,uv.x));
        hd=mix(orig.rgb,hd,band*step(.999f,orig.a));
    } else if(r.mode==4 || r.mode==5) {
        float2 radial=uv-.5f;
        if(r.mode==5) {
            // Original game selects this baked rotating state with its wheel animation.
            hd=float3(0.f);
            for(int i=0;i<48;i++) {
                float a=(float(i)-23.5f)*.030f;
                float2 q=radial*cos(a)+float2(-radial.y,radial.x)*sin(a);
                hd+=panel(art,q+.5f,r.rect,1.5f)/48.f;
            }
        }
        // Restrict the brushed steel disc to dark openings behind the
        // spokes. It rotates with the wheel. The blurred state integrates
        // the slots around a ring instead of freezing the hole pattern.
        float radius=length(radial);
        float theta=atan2(radial.y,radial.x+.00001f);
        float disc=smoothstep(.095f,.104f,radius)*(1.f-smoothstep(.225f,.238f,radius));
        float opening=1.f-smoothstep(.115f,.34f,max(hd.r,max(hd.g,hd.b)));
        float ring=.26f+.025f*sin(radius*580.f)+.013f*sin(radius*810.f);
        float holes=(1.f-smoothstep(.004f,.008f,abs(radius-.195f)))*
                    (1.f-smoothstep(.075f,.15f,abs(fract(theta*(16.f/6.2831853f))-.5f)));
        float metal=ring-(r.mode==5?.008f:.135f*holes);
        hd=mix(hd,float3(metal,metal*.97f,metal*.90f),disc*opening*.58f);
        // Raised lettering stays in the artwork. Add two molded beads
        // and a shallow tread shoulder to the dark outer sidewall.
        float lip=1.f-smoothstep(.0012f,.0048f,min(abs(radius-.385f),abs(radius-.451f)));
        float blocks=r.mode==5?.5f:smoothstep(.18f,.31f,abs(fract(theta*(28.f/6.2831853f))-.5f));
        float shoulder=smoothstep(.456f,.468f,radius)*(1.f-smoothstep(.483f,.49f,radius));
        float rubber=1.f-smoothstep(.15f,.37f,max(hd.r,max(hd.g,hd.b)));
        hd=hd*(1.f-rubber*shoulder*.32f*blocks)+rubber*.052f*lip;
        // Avoid isolated color-key holes in the old tire sidewalls.
        orig.a=1.f-smoothstep(.486f,.493f,length(radial));
    } else if(r.mode==6) {
        // Small spoiler endplates and returns retain their own color field.
        // Reconstruct the edge highlight and recessed lip at pack resolution.
        float2 border=min(uv,1.f-uv)*size;
        float edge=min(border.x,border.y);
        float bevel=smoothstep(.5f,3.f,edge);
        float sheen=exp(-.25f*pow(abs(edge-3.f),2.f));
        float3 pigment=mix(orig.rgb,base.sample(source,uv,level(1.f)).rgb,.23f);
        hd=pigment*(.74f+.26f*bevel)+.115f*sheen*(1.f-uv.y);
    } else if(r.mode==7) {
        hd*=.78f;
    }
    if(r.mode==8) {
        hd=mix(orig.rgb,panel(art,float2(uv.x,uv.y*5.25f),r.rect,1.f),1.f-smoothstep(.176f,.19f,uv.y));
    } else if(r.mode==9) {
        float2 banner=(uv-float2(.222f,0.f))/float2(.56f,.191f);
        float blend=smoothstep(0.f,.04f,banner.x)*(1.f-smoothstep(.96f,1.f,banner.x))*(1.f-smoothstep(.89f,1.f,banner.y));
        hd=mix(orig.rgb,panel(art,1.f-banner,r.rect,1.f)*.47f,blend);
    }
    if(base.get_width()==254u) {
        // Restore the arch contour in source space. Smoothing alpha before
        // thresholding closes isolated key holes without cutting the sill.
        float coverage=0.f;
        for(int y=-2;y<=2;y++)for(int x=-2;x<=2;x++){
            float2 stepUV=float2(x,y)*6.f/size;
            float weight=float((3-abs(x))*(3-abs(y)));
            coverage+=weight*base.sample(source,uv+stepUV,level(0.f)).a;
        }
        orig.a=smoothstep(.44f,.53f,coverage/81.f);
        // Isolated keyed runs on doors and stripes are paint.
        if((uv.x>.31f && uv.x<.68f) || uv.y<.20f ||
           (r.variant==2u && uv.y<.32f))orig.a=1.f;
    }
    result.write(float4(hd,orig.a),gid);
}
