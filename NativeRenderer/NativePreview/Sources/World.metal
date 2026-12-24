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
    if(u.reflectionScroll.w>0.f){
        // Only opaque, flat-shaded tire barrels carry these coordinates.
        o.uv=v.position.yz;
        o.color.a=abs(v.position.x)/u.reflectionScroll.w;
    }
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
    if(u.reflectionScroll.w>0.f){
        float width=saturate(color.a);
        float2 phase=u.reflectionScroll.xy;
        float2 local=float2(dot(v.uv,phase),dot(v.uv,float2(-phase.y,phase.x)));
        float radius=length(local);
        float angle=atan2(local.y,local.x+.00001f);
        // A whole number of herringbone blocks around the circumference.
        // Use position derivatives to avoid a discontinuity at ±pi.
        float footprint=max(length(dfdx(local)),length(dfdy(local)))/max(radius,1.f);
        float fade=1.f-smoothstep(.035f,.14f,footprint);
        float rib=abs(fract(width*4.f)-.5f);
        float joint=abs(fract(angle*(28.f/6.2831853f)+abs(width-.5f)*1.55f)-.5f);
        float groove=max(1.f-smoothstep(.04f,.12f,rib),1.f-smoothstep(.06f,.15f,joint));
        float tread=fade*smoothstep(70.f,92.f,radius);
        color.rgb*=1.f+tread*(.16f-.55f*groove);
        color.a=1.f;
    }
    if (color.a < u.options.y) discard_fragment();
    // Original textures contain authored shading. Opaque and keyed world
    // materials both write an opaque result after the key test.
    // Original mode 7 grey light cones use 2*source*destination and disable fog.
    float3 rgb=abs(u.options.z-2.0)<0.1?color.rgb:conditionsWorldRGB(color.rgb,v.viewDepth,u.conditions);
    return float4(rgb, u.options.z > 0.5 ? color.a : 1.0);
}
#ifndef SCREAMER_NO_FRAMEBUFFER_FETCH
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
#endif
struct FramebufferOut { float4 position [[position]]; float2 uv; };
struct FramebufferUniforms { float4 destination;float4 source; };
vertex FramebufferOut framebufferVertex(uint id [[vertex_id]],constant FramebufferUniforms &u [[buffer(0)]]) {
    const float2 positions[6]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(-1,1),float2(1,-1),float2(1,1)};
    FramebufferOut result;result.position=float4(u.destination.xy+positions[id]*u.destination.zw,0,1);
    result.uv=u.source.xy+float2((positions[id].x+1)*.5,(1-positions[id].y)*.5)*u.source.zw;return result;
}
// Covers the view at the greatest depth, for the stencil to cut out of.
vertex float4 farthestVertex(uint id [[vertex_id]]) {return float4(id==1?3.f:-1.f,id==2?3.f:-1.f,1.f,1.f);}
fragment float4 farthestFragment() {return float4(0.f);}
fragment float4 framebufferFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],sampler sampling [[sampler(0)]]) {
    return float4(tex.sample(sampling,v.uv).rgb,1);
}
fragment float4 overlayFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],sampler sampling [[sampler(0)]]) {
    return tex.sample(sampling,v.uv);
}
// ---- The app's own instruments: letters from a sheet, and a few shapes that
// are computed from their distance, so that every edge is one pixel soft.
struct RaceHudQuad { float4 rect,source,color,kind; };
struct RaceHudOut {
    float4 position [[position]];
    float2 at;
    float4 source [[flat]];
    float4 color [[flat]];
    float4 kind [[flat]];
};
vertex RaceHudOut raceHudVertex(uint id [[vertex_id]],uint which [[instance_id]],
                                const device RaceHudQuad *quads [[buffer(0)]],constant float2 &size [[buffer(1)]]) {
    const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    const RaceHudQuad q=quads[which];
    const float2 pixel=q.rect.xy+corners[id]*q.rect.zw;
    RaceHudOut v;
    v.position=float4(pixel.x/size.x*2-1,1-pixel.y/size.y*2,0,1);
    v.at=q.kind.x<1.5f?q.source.xy+corners[id]*q.source.zw:corners[id]*q.rect.zw;
    v.source=q.source;v.color=q.color;v.kind=q.kind;
    return v;
}
fragment float4 raceHudFragment(RaceHudOut v [[stage_in]],texture2d<float> glyphs [[texture(0)]]) {
    constexpr sampler smooth(filter::linear,address::clamp_to_edge);
    const float2 letter=glyphs.sample(smooth,v.at,level(0)).rg;
    const float4 s=v.source;
    float cover;
    if(v.kind.x<1.5f)cover=v.kind.x<.5f?letter.x:letter.y;
    else if(v.kind.x<2.5f){
        // A box with round corners, or only its border.
        const float r=min(s.z,min(s.x,s.y));
        const float2 q=abs(v.at-s.xy-1.f)-s.xy+r;
        float d=length(max(q,0.f))+min(max(q.x,q.y),0.f)-r;
        if(s.w>0)d=abs(d+.5f*s.w)-.5f*s.w;
        cover=saturate(.5f-d);
    }else if(v.kind.x<3.5f){
        // A piece of a ring with round ends.
        const float2 p=v.at-(s.x+s.y+1.f);
        float a=atan2(p.y,p.x)-s.z;
        a-=6.2831853f*floor(a/6.2831853f);
        const float d=a<=s.w?abs(length(p)-s.x):
            min(distance(p,s.x*float2(cos(s.z),sin(s.z))),distance(p,s.x*float2(cos(s.z+s.w),sin(s.z+s.w))));
        cover=saturate(.5f+s.y-d);
    }else if(v.kind.x>4.5f){
        // A leaf: two arcs that meet in a tip at either end.
        const float2 half_=.5f*(s.zw-s.xy),p=v.at-.5f*(s.xy+s.zw);
        const float h=max(length(half_),1e-3f),w=min(v.kind.y,h);
        const float along=abs(dot(p,half_))/h,across=abs(p.x*half_.y-p.y*half_.x)/h;
        const float radius=(h*h+w*w)/(2*w),out=radius-w;
        const float d=(along-h)*out>across*h?length(float2(across,along-h)):length(float2(across+out,along))-radius;
        cover=saturate(.5f-d);
    }else{
        // A straight line with round or square ends.
        const float2 p=v.at-s.xy,b=s.zw-s.xy;
        const float l2=dot(b,b);
        float d;
        if(v.kind.z>.5f || l2<1e-6f)d=length(p-saturate(dot(p,b)/max(l2,1e-6f))*b)-v.kind.y;
        else {
            const float l=sqrt(l2),along=dot(p,b)/l;
            d=max(abs(p.x*b.y-p.y*b.x)/l-v.kind.y,max(-along,along-l));
        }
        cover=saturate(.5f-d);
    }
    return float4(v.color.rgb,1)*(v.color.a*cover);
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
// ---- the country around a course -------------------------------------------
// The painting stands still around the course, a few times side by side, with its
// horizon at the height of the eye.
struct RallySky {
    float4 painting;        // the row of its horizon, rows for one radian (both as shares of its height), 1 if there is one, times around
    float4 right,up,ahead;  // from the middle of the view to its edges
};
static float3 rallySky(texture2d<float> painting,constant RallySky &sky,float3 direction,float pixel) {
    constexpr sampler around(coord::normalized,filter::linear,mip_filter::linear,s_address::repeat,t_address::clamp_to_edge);
    const float turns=sky.painting.w/6.2831853f;
    const float2 at=float2(turns*atan2(direction.x,direction.z),sky.painting.x-sky.painting.y*atan2(direction.y,length(direction.xz)));
    return painting.sample(around,at,level(max(0.f,log2(pixel*turns*float(painting.get_width())+1e-6f)))).rgb;
}
struct RallySkyOut { float4 position [[position]];float3 direction; };
vertex RallySkyOut rallySkyVertex(uint id [[vertex_id]],constant RallySky &sky [[buffer(0)]]) {
    const float2 corner=float2(id==1?3.f:-1.f,id==2?3.f:-1.f);
    RallySkyOut out;
    out.position=float4(corner,0.f,1.f);
    out.direction=sky.ahead.xyz+corner.x*sky.right.xyz+corner.y*sky.up.xyz;
    return out;
}
fragment float4 rallySkyFragment(RallySkyOut v [[stage_in]],constant RallySky &sky [[buffer(0)]],
        constant Uniforms &u [[buffer(1)]],texture2d<float> painting [[texture(0)]]) {
    const float pixel=length(dfdx(v.direction))/length(v.direction);
    return float4(conditionsSkyRGB(rallySky(painting,sky,v.direction,pixel),u.conditions),1.f);
}
fragment float4 backgroundFragment(FramebufferOut v [[stage_in]],constant float4 &color [[buffer(0)]],constant Uniforms &u [[buffer(1)]]) {
    return float4(conditionsSkyRGB(color.rgb,u.conditions),color.a);
}

// The private Rally pack supplies straight-alpha glass paint plus a repeating
// environment. Interpolate normals, not already reflected texture coordinates.
// Save only opaque scenery. Alpha is positive linear view depth in game
// units, with zero reserved for the sky and distant terrain.
kernel void rallyCaptureScenery(texture2d<float,access::read> color [[texture(0)]],
        depth2d<float,access::read> depth [[texture(1)]],texture2d<half,access::write> map [[texture(2)]],
        constant float2 &terms [[buffer(0)]],constant uint &firstRow [[buffer(1)]],
        uint2 threadId [[thread_position_in_grid]]) {
    uint2 id=threadId+uint2(0,firstRow);
    uint2 p=min(id*2u+1u,uint2(color.get_width(),color.get_height())-1u);
    float d=depth.read(p);
    float z=d<1.f ? terms.x/(d+terms.y):0.f;
    map.write(half4(half3(color.read(p).rgb),half(z>0.f && z<60000.f?z:0.f)),id);
}

// Trace the reflected world direction against the current camera only.
// Stop at the first crossing. Reject silhouettes, sky and off-screen rays,
// allowing the scrolling environment to cover those directions.
float4 sceneryHit(texture2d<float> map,float4 region,float4 origin,float4 ray) {
    float previous=0.f;
    for(int step=0;step<13;step++){
        float distance=105.f*exp2(float(step)*.58f);
        float4 p=origin+distance*ray;
        if(p.w<128.f)break;
        float2 uv=p.xy/p.w*float2(.5f,-.5f)+.5f;
        float edge=min(min(uv.x,uv.y),min(1.f-uv.x,1.f-uv.y));
        if(edge<.007f)break;
        float2 pixel=region.xy+region.zw*uv;
        if(any(pixel<region.xy+1.f) || any(pixel>=region.xy+region.zw-1.f))break;
        float4 surface=map.read(uint2(pixel*.5f));
        if(surface.a==0.f){previous=0.f;continue;}
        float behind=p.w-surface.a;
        if(behind>=0.f){
            float tolerance=110.f+.24f*(distance-previous);
            float confidence=(1.f-smoothstep(.25f*tolerance,tolerance,behind))*smoothstep(.008f,.095f,edge);
            return float4(surface.rgb,confidence);
        }
        previous=distance;
    }
    return 0.f;
}
struct RallyPane {
    float4 position [[position]];
    float2 uv;
    float3 normal;
    float3 view;
    float3 relative;
};
vertex RallyPane rallyGlassVertex(VertexIn v [[stage_in]], constant Uniforms &u [[buffer(1)]]) {
    float4 world=u.localToWorld*float4(v.position,1);
    RallyPane out;
    out.relative=world.xyz-u.eye.xyz;
    out.position=u.relativeWorldToClip*float4(out.relative,1);
    out.uv=v.uv;
    out.normal=(u.reflectionWorldToView*u.localToWorld*float4(v.normal,0)).xyz;
    out.view=(u.reflectionWorldToView*world).xyz;
    return out;
}
fragment float4 rallyGlassFragment(RallyPane in [[stage_in]], constant Uniforms &u [[buffer(1)]],
        texture2d<float> paint [[texture(0)]],texture2d<float> lamps [[texture(1)]],
        texture2d<float> panorama [[texture(2)]],texture2d<float> scene [[texture(3)]],
        constant float4 &region [[buffer(2)]],constant RallySky &sky [[buffer(3)]],sampler surface [[sampler(0)]], sampler wrap [[sampler(1)]]) {
    float3 v=in.view*rsqrt(max(dot(in.view,in.view),1e-10f));
    float3 n=in.normal*rsqrt(max(dot(in.normal,in.normal),1e-10f));
    float3 ray=2.f*dot(n,v)*n-v;
    // Use pane coordinates to keep the footprint two-dimensional at grazing
    // angles. The reflected ray and original scroll move the sky as we turn.
    float2 stretch=float2(paint.get_width(),paint.get_height());
    stretch=max(float2(.38f),stretch*.82f/max(stretch.x,stretch.y));
    float2 uv=.5f+(in.uv-.5f)*stretch+ray.xz*.16f-u.reflectionScroll.xy;
    float4 tint=paint.sample(surface,in.uv);
    float3 reflected=lamps.sample(wrap,uv).rgb;
    float grazing=powr(saturate(1.f-abs(dot(v,n))),5.f);
    if(sky.painting.z>0.f){
        // Take the sky lobe from the active weather bank, in world space.
        // Keep the original scrolling environment and lamp reflections.
        float3 worldRay=(float4(-ray,0.f)*u.reflectionWorldToView).xyz;
        const float3 skyTint=rallySky(panorama,sky,worldRay,.004f);
        float coverage=smoothstep(.015f,.38f,worldRay.y);
        reflected=mix(reflected,skyTint,coverage*(.23f+.15f*grazing));
        if(region.z>0.f){
            float4 hit=sceneryHit(scene,region,u.relativeWorldToClip*float4(in.relative,1),
                                  u.relativeWorldToClip*float4(worldRay,0));
            reflected=mix(reflected,hit.rgb,hit.a*(.46f+.22f*grazing));
        }
    }
    float visibility=(1.f-tint.a)*(1.f+.48f*grazing);
    float3 rgb=mix(tint.rgb,reflected,saturate(visibility));
    return float4(conditionsWorldRGB(rgb,in.position.w>0 ? 1.f/in.position.w : 0.f,u.conditions),1.f);
}

// Tires darken the ground that they stand on.
struct ContactGroup {float4 center,wheels[4];};
struct Contacts {float4 info;ContactGroup groups[6];};
float tireContact(float3 p,constant Contacts &contacts) {
    float shadow=0.f;
    for(int i=0;i<int(contacts.info.x);i++){
        constant ContactGroup &car=contacts.groups[i];
        float3 delta=car.center.xyz-p;
        if(dot(delta,delta)>850.f*850.f)continue;
        for(int j=0;j<4;j++){
            float3 d=car.wheels[j].xyz-p;
            // Tire centers are normally about 105 units above the road.
            float height=smoothstep(10.f,76.f,d.y)*(1.f-smoothstep(128.f,245.f,d.y));
            float radius=108.f+.28f*max(0.f,d.y-108.f);
            float r2=dot(d.xz,d.xz)/(radius*radius);
            shadow=max(shadow,height*max(0.f,1.f-r2));
        }
    }
    return shadow*shadow;
}
// ---- walls and grounds -----------------------------------------------------
// The original pictures have a few pixels for a hand's breadth. A grain of the
// same material lies over them: its slopes catch the light and its pits stay
// dark. It has its place in the world, in three sizes that never change, and it
// is neutral on average, so every color stays. From afar the pictures of the
// grain fade by themselves, the finest first. Nothing moves over a surface, and
// nothing in here may depend on where the eye is.
struct RallySurface {
    float4 first,second;    // two grains: tiles per unit, relief, contrast, sheen
    float4 sun;             // where the light comes from, and its share
    float4 rules;           // the second grain is for 1: plants, 2: snow; how uneven both are
    float4 map,heights;     // RallyGround.hpp: its place and size; lowest, range, 1 with a map, a step off a wall
};
static float rallyLight(float3 n,float4 sun) {
    return (1.f-sun.w)*(.60f+.40f*n.y)+sun.w*max(dot(n,sun.xyz),0.f);
}
static float3 rallyLayer(texture2d<float> grain,sampler tile,float2 at,float2 dx,float2 dy,float size,float2 turn) {
    // Turned by its own angle, or the three would show the same rows.
    #define RALLY_TURNED(p) float2(turn.x*p.x-turn.y*p.y,turn.y*p.x+turn.x*p.y)
    // A little softer than the screen could show, for a picture that stands still.
    const float soft=1.3f*size;
    const float2 place=RALLY_TURNED(at)*size,right=RALLY_TURNED(dx)*soft,below=RALLY_TURNED(dy)*soft;
    #undef RALLY_TURNED
    const float3 g=grain.sample(tile,place,gradient2d(right,below)).rgb*2.f-1.f;
    return float3(turn.x*g.r+turn.y*g.g,turn.x*g.g-turn.y*g.r,g.b);
}
static float3 rallyGrain(texture2d<float> grain,sampler tile,float2 at,float2 dx,float2 dy,float size,float uneven) {
    return .80f*rallyLayer(grain,tile,at,dx,dy,size,float2(1.f,0.f))
          +(.30f+.55f*uneven)*rallyLayer(grain,tile,at,dx,dy,size*.2309f,float2(.7986f,.6018f))
          +(.20f+.45f*uneven)*rallyLayer(grain,tile,at,dx,dy,size*.0571f,float2(.9336f,-.3584f));
}
// Less of the sky reaches the foot of a wall, and the ground in front of it.
static float rallyContact(texture2d<float> above,constant RallySurface &s,float3 place,float3 n) {
    if(s.heights.z<=0.f)return 1.f;
    constexpr sampler between(coord::normalized,filter::linear,address::clamp_to_edge);
    // The map calls everything ground that is less steep than this.
    const float steep=1.f-smoothstep(.30f,.45f,abs(n.y));
    const float2 from=place.xz+steep*n.xz*s.heights.w;
    const float2 here=above.sample(between,(from-s.map.xy)*s.map.zw,level(0.f)).rg;
    const float height=place.y-(s.heights.x+here.x*s.heights.y);
    const float below=.36f*here.y*(1.f-smoothstep(90.f,220.f,abs(height)));
    const float beside=.48f*exp(-max(height,0.f)/140.f)*smoothstep(-300.f,-80.f,height);
    return 1.f-mix(below,beside,steep);
}
// The color of a solid surface at a place in the world. n is its own direction.
static float3 rallyRelief(float3 albedo,float3 place,float3 toward,float3 right,float3 below,float3 n,
        texture2d<float> one,texture2d<float> two,sampler tile,constant RallySurface &s,constant Uniforms &u) {
    // The grain is laid on from above, or along the nearer axis of the map.
    const float3 facing=abs(n);
    const bool ground=facing.y>.62f;
    const float3 across=ground?float3(.8f,0.f,.6f):facing.x>facing.z?float3(0.f,0.f,1.f):float3(1.f,0.f,0.f);
    const float3 down=ground?float3(-.6f,0.f,.8f):float3(0.f,-1.f,0.f);
    const float2 at=float2(dot(place,across),dot(place,down));
    const float2 dx=float2(dot(right,across),dot(right,down)),dy=float2(dot(below,across),dot(below,down));
    float share=0.f;
    if(s.rules.x>1.5f)share=smoothstep(.50f,.72f,min(albedo.r,albedo.b));
    else if(s.rules.x>.5f)share=smoothstep(-.045f,.03f,albedo.g-albedo.r)*smoothstep(.015f,.14f,albedo.g-albedo.b);
    const float4 look=mix(s.first,s.second,share);
    float3 grain=0.f;
    if(share<.98f)grain+=(1.f-share)*rallyGrain(one,tile,at,dx,dy,s.first.x,s.rules.y);
    if(share>.02f)grain+=share*rallyGrain(two,tile,at,dx,dy,s.second.x,s.rules.z);
    // Left at its length, the bent normal keeps the average brightness.
    const float3 bent=n+look.y*(grain.r*across+grain.g*down);
    // At night and in fog the light comes from everywhere.
    const float4 sun=float4(s.sun.xyz,s.sun.w*(1.f-.6f*saturate(u.conditions.weights.x+u.conditions.weights.y)));
    const float lit=clamp(rallyLight(bent,sun)/max(rallyLight(n,sun),.05f),.45f,1.7f);
    float3 rgb=albedo*lit*(1.f+look.z*grain.b);
    // Wet or icy ground shines as a whole. A light on each grain would glitter.
    if(ground && look.w>0.f)rgb+=.35f*look.w*powr(1.f-saturate(-dot(n,toward)),5.f);
    return rgb;
}
fragment float4 rallySurfaceFragment(VertexOut v [[stage_in]],constant Uniforms &u [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> one [[texture(1)]],texture2d<float> two [[texture(2)]],
        texture2d<float> above [[texture(3)]],sampler picture [[sampler(0)]],sampler tile [[sampler(1)]],
        constant Contacts &contacts [[buffer(3)]],constant RallySurface &s [[buffer(4)]]) {
    const float3 albedo=base.sample(picture,v.uv).rgb,place=v.relativeWorld+u.eye.xyz,toward=normalize(v.relativeWorld);
    const float3 right=dfdx(v.relativeWorld),below=dfdy(v.relativeWorld);
    float3 n=cross(right,below);
    n=dot(n,n)>0.f?normalize(n):float3(0.f,1.f,0.f);
    if(dot(n,toward)>0.f)n=-n;
    float3 rgb=v.color.rgb*rallyRelief(albedo,place,toward,right,below,n,one,two,tile,s,u);
    rgb*=rallyContact(above,s,place,n);
    if(abs(n.y)>.62f && contacts.info.x>0.f)rgb*=1.f-.38f*tireContact(place,contacts);
    return float4(conditionsWorldRGB(saturate(rgb),v.viewDepth,u.conditions),1.f);
}
// The land beyond the verges (course_files.py). Its vertices bring their normal
// as a color, and how much of the land there is: at its rim it becomes the painting.
fragment float4 rallyLandFragment(VertexOut v [[stage_in]],constant Uniforms &u [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> one [[texture(1)]],texture2d<float> two [[texture(2)]],
        texture2d<float> painting [[texture(3)]],sampler picture [[sampler(0)]],sampler tile [[sampler(1)]],
        constant RallySky &sky [[buffer(3)]],constant RallySurface &s [[buffer(4)]]) {
    const float3 place=v.relativeWorld+u.eye.xyz,toward=normalize(v.relativeWorld);
    const float3 right=dfdx(v.relativeWorld),below=dfdy(v.relativeWorld);
    const float3 rgb=rallyRelief(base.sample(picture,v.uv).rgb,place,toward,right,below,normalize(v.color.rgb*2.f-1.f),one,two,tile,s,u);
    float3 color=conditionsWorldRGB(saturate(rgb),v.viewDepth,u.conditions);
    if(v.color.a<1.f && sky.painting.z>0.f){
        const float pixel=length(right)/length(v.relativeWorld);
        color=mix(conditionsSkyRGB(rallySky(painting,sky,toward,pixel),u.conditions),color,smoothstep(0.f,1.f,v.color.a));
    }
    return float4(color,1.f);
}

// A private pack brings a cutout as two pictures: its colors, which go on below
// the see-through parts, and its outline.
kernel void rallyCutout(texture2d<float> colors [[texture(0)]],texture2d<float> outline [[texture(1)]],
        texture2d<float, access::write> output [[texture(2)]],uint2 gid [[thread_position_in_grid]]) {
    if(gid.x<output.get_width() && gid.y<output.get_height())
        output.write(float4(colors.read(gid).rgb,outline.read(gid).r),gid);
}

// Material roles correspond to ChinaMaterials.inc. Generate in private GPU
// memory from the player's current bank. No scene data is saved by this pass.
constexpr sampler atlas(coord::normalized,filter::linear,mip_filter::linear,address::clamp_to_edge);
float3 chinaTile(texture2d<float> sheet,float2 origin,float2 uv,float lod=0.f){
    // Inset the four charts so a neighbouring chart never bleeds through.
    return sheet.sample(atlas,origin*.5f+.014f+.472f*uv,level(lod)).rgb;
}
float luminanceChina(float3 c){return dot(c,float3(.26f,.63f,.11f));}
kernel void rallyMaterial(texture2d<float> base [[texture(0)]],
                texture2d<float, access::write> output [[texture(1)]],
                texture2d<float> building [[texture(2)]],texture2d<float> ground [[texture(3)]],
                texture2d<float> hillside [[texture(4)]],texture2d<float> woodland [[texture(5)]],
                texture2d<float> crowd [[texture(6)]],constant uint &role [[buffer(0)]],
                // course, row of the chart, how many times a pack doubles the
                // size of the original, and whether grain follows on the screen
                constant uint4 &chartInfo [[buffer(1)]],
                uint2 gid [[thread_position_in_grid]]) {
    float2 size=float2(output.get_width(),output.get_height());
    if(any(float2(gid)>=size))return;
    float2 uv=(float2(gid)+.5f)/size;
    float4 original=base.sample(atlas,uv,level(0.f));
    float3 color=original.rgb;
    const float finer=float(chartInfo.z),strength=chartInfo.w?.35f:1.f;
    float3 low=base.sample(atlas,uv,level(1.5f+finer)).rgb;
    // An enlarged picture has sharp edges of its own.
    const float crisp=finer>0.f?.25f:1.f;
    float3 sharp=color+crisp*clamp((color-low)*.46f,-.11f,.11f);
    float brightness=luminanceChina(low);
    // Return to the authored border on tiled surfaces. Neighboring assets
    // can have different crops, rotations and lighting.
    float2 border=min(1.f-uv,uv)*size;
    float weight=smoothstep(.5f,10.f,min(border.x,border.y));
    float3 hd=sharp;
    if(role==21 || role==22){
        // Reconstruct local detail from the original material at each UV.
        // Broad color and text survive. Add surface grain primarily in
        // already textured areas, never across a high-contrast sign edge.
        float2 d=1.f/float2(base.get_width(),base.get_height());
        float4 left=base.sample(atlas,uv-float2(d.x,0),level(0.f));
        float4 right=base.sample(atlas,uv+float2(d.x,0),level(0.f));
        float4 top=base.sample(atlas,uv-float2(0,d.y),level(0.f));
        float4 bottom=base.sample(atlas,uv+float2(0,d.y),level(0.f));
        float4 mean=.25f*(left+right+top+bottom);
        float contrast=max(length(left.rgb-right.rgb),length(top.rgb-bottom.rgb));
        float mask=smoothstep(.015f,.12f,contrast)*(1.f-smoothstep(.32f,.73f,contrast));
        float3 edge=crisp*clamp(.52f*(color-mean.rgb),-.064f,.064f);
        float green=smoothstep(.008f,.076f,low.g-max(low.r*.87f,low.b));
        float2 wall=float2(1,chartInfo.y),organic=float2(0,chartInfo.y);
        float3 grit=chinaTile(ground,wall,uv)-chinaTile(ground,wall,uv,3.4f);
        float3 leaves=chinaTile(ground,organic,uv)-chinaTile(ground,organic,uv,3.4f);
        float arid=smoothstep(.08f,.30f,low.r-low.b);
        float foliage=chartInfo.x==1 ? smoothstep(.50f,.84f,brightness) :
                       chartInfo.x==5 ? 1.f-arid : chartInfo.x==6 ? 0.f : green;
        float detail=strength*luminanceChina(mix(grit,leaves,foliage));
        float3 enhanced=color+edge+mask*clamp(detail,-.16f,.16f)*(.25f+brightness*.52f);
        float opacity=original.a;
        if(role==22){
            // Use alpha for coverage only. Carry nearby colors into keyed
            // pixels before mip generation to avoid dark fringes at distance.
            float3 fringe=max(max(left.rgb,right.rgb),max(top.rgb,bottom.rgb));
            enhanced=mix(fringe,enhanced,smoothstep(.20f,.92f,opacity));
            opacity=smoothstep(.18f,.82f,mix(opacity,mean.a,.14f));
        }
        output.write(float4(mix(color,enhanced,weight),opacity),gid);
        return;
    }
    if(role==23 || role==25){
        // Reconstruct the penumbra and original modulate-2x headlight
        // intensity. The source's half-gray neutral must stay neutral.
        float2 stepUV=1.f/float2(base.get_width(),base.get_height());
        float4 blur=0.f;
        for(int i=-2;i<=2;++i)for(int j=-2;j<=2;++j){
            float w=float((3-abs(i))*(3-abs(j)))/81.f;
            blur+=base.sample(atlas,uv+stepUV*float2(i,j),level(0.f))*w;
        }
        if(role==23){
            float a=mix(blur.a,original.a,smoothstep(.18f,.8f,original.a)*.58f);
            float rim=min(min(uv.x,uv.y),min(1.f-uv.x,1.f-uv.y));
            output.write(float4(original.rgb,saturate(a*(1.01f+.035f*a))*smoothstep(0.f,.036f,rim)),gid);
        }else{
            float3 lamp=mix(original.rgb,blur.rgb,.77f);
            float strength=smoothstep(.56f,.88f,luminanceChina(lamp));
            float3 warm=float3(.010f,.001f,-.016f)*strength;
            output.write(float4(mix(color,lamp+warm,weight),original.a),gid);
        }
        return;
    }
    if(role==24){
        // The original tire marks are short triangles. Keep their endpoints
        // and depth and add a fine streak along the authored travel axis.
        float2 p=float2(uv.x,uv.y*.18f+.38f);
        float bands=chinaTile(ground,float2(0,0),p).r-chinaTile(ground,float2(0,0),p,3.f).r;
        float flecks=chinaTile(ground,float2(0,0),uv).r-chinaTile(ground,float2(0,0),uv,2.f).r;
        output.write(float4(color+weight*clamp(bands*.38f+flecks*.25f,-.065f,.065f),original.a),gid);
        return;
    }
    if(role==19){
        // Straight-alpha dust has a small number of opacity steps. Average
        // neighboring coverage in source space without darkening its rim.
        float2 t=.62f/float2(base.get_width(),base.get_height());
        float coverage=0.f;
        float3 pigment=original.rgb;
        for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j){
            float4 tap=base.sample(atlas,uv+t*float2(i,j),level(0.f));
            coverage+=tap.a;
            if(tap.a>0.f)pigment=max(pigment,tap.rgb);
        }
        float3 grain=chinaTile(ground,float2(0,0),uv);
        float variation=luminanceChina(grain-chinaTile(ground,float2(0,0),uv,3.f));
        float a=mix(original.a,coverage/9.f,.38f);
        output.write(float4(pigment,saturate(a*(1.f+variation*.68f))),gid);
        return;
    }
    if(role>=11 && role<=17){
        // A real alpha silhouette replaces the old solid chroma key.
        float2 span=role==11 ? float2(.028f,.294f) :
                    role==12 ? float2(.296f,.690f) : float2(.695f,.990f);
        if(role>=14)span=role==14 ? float2(0.f,1.f) : role==15 ? float2(.41f,.701f) :
                         role==16 ? float2(.315f,.419f) : float2(.674f,.796f);
        float2 q=float2(mix(span.x,span.y,uv.x),uv.y);
        float4 pixel=role<=13 ? woodland.sample(atlas,q,level(0.f)) : crowd.sample(atlas,q,level(0.f));
        pixel.a=smoothstep(.18f,.68f,pixel.a);
        pixel.rgb*=role<=13 ? float3(.88f,.87f,.85f) : float3(.94f);
        output.write(pixel,gid);
        return;
    }
    if(role==1){
        float3 dirt=chinaTile(ground,float2(0,0),uv);
        float3 avg=chinaTile(ground,float2(0,0),uv,3.f);
        float clay=smoothstep(.045f,.24f,low.r-low.b)*smoothstep(-.04f,.07f,low.r-low.g);
        if(chartInfo.x==2)hd+=strength*clay*(dirt-avg)*.85f;
        else {
            float2 tile=float2(0,chartInfo.y);
            float3 relief=chinaTile(ground,tile,uv)-chinaTile(ground,tile,uv,3.f);
            float vegetation=smoothstep(.005f,.09f,low.g-max(low.r*.90f,low.b));
            float soil=chartInfo.x==1?smoothstep(.42f,.8f,brightness):
                       chartInfo.x==5?clay:chartInfo.x==6?.7f:vegetation;
            hd+=strength*clamp(luminanceChina(relief),-.15f,.15f)*soil*.78f;
        }
    }else if(role==2 || role==3 || role==4 || role==9){
        float2 quadrant=role==3 ? float2(1,0) : role==4 ? float2(1,1) : float2(0,1);
        float3 sampleRGB=role==2 ? chinaTile(building,quadrant,uv) : chinaTile(ground,quadrant,uv);
        float3 avg=role==2 ? chinaTile(building,quadrant,uv,3.7f) : chinaTile(ground,quadrant,uv,3.7f);
        float detail=luminanceChina(sampleRGB-avg);
        hd+=detail*mix(.22f,1.12f,saturate(brightness*1.8f));
        if(role==2 && original.a>.98f){
            float3 stone=low*(sampleRGB+.09f)/(avg+.09f);
            hd=mix(hd,stone,.45f*smoothstep(.22f,.6f,brightness));
        }
    }else if(role==5 || role==6){
        float3 tile=chinaTile(building,float2(0,0),uv);
        float relief=luminanceChina(tile)/.47f;
        hd=mix(sharp,low*relief,role==5 ? .8f : .49f);
    }else if(role==7 || role==8){
        float3 design=chinaTile(building,float2(1,role==7?1:0),uv);
        float light=clamp(.48f+brightness*1.65f,.48f,1.15f);
        // Only borrow broad illumination for the new arch. Blending the
        // original outlines would draw two doorways with different spans.
        float gateLight=clamp(.60f+luminanceChina(base.sample(atlas,uv,level(3.f+finer)).rgb),.64f,1.10f);
        hd=role==7 ? design*gateLight : mix(sharp,design*light,.83f);
    }else if(role==10){
        float3 leaves=hillside.sample(atlas,uv,level(1.f)).rgb;
        float3 avg=hillside.sample(atlas,uv,level(5.f)).rgb;
        hd=low*clamp((leaves+.11f)/(avg+.11f),.52f,1.65f)+.38f*(color-low);
    }else if(role==20){
        float3 stones=chinaTile(building,float2(0,1),uv);
        float3 tint=base.sample(atlas,uv,level(3.f+finer)).rgb;
        hd=mix(stones*(tint+.04f)/float3(.76f,.625f,.49f),sharp,.12f);
    }else if(role==18){
        // Retain the original wording on the player's machine.
        hd=color+crisp*clamp(.8f*(color-low),-.14f,.14f);
    }
    output.write(float4(mix(color,hd,weight),original.a),gid);
}

// Reconstruct at output resolution. Favor the diagonal whose endpoints
// agree, keeping the exact value at each source pixel center and a
// continuous boundary between cells. Work in premultiplied RGBA, including
// the alpha edge of a black glyph. Menu images are always opaque.
float uiDistance(float4 a,float4 b) {
    float4 d=abs(a-b);
    return max(d.a,dot(d.rgb,float3(.27f,.58f,.15f)));
}
float4 rallyInterface(texture2d<float> tex,float2 uv,bool overlay) {
    int2 size=int2(tex.get_width(),tex.get_height());
    float2 pos=clamp(uv*float2(size)-.5f,0.f,float2(size-1));
    int2 lo=int2(pos),hi=min(lo+1,size-1);
    float4 a=tex.read(uint2(lo)),b=tex.read(uint2(hi.x,lo.y));
    float4 c=tex.read(uint2(lo.x,hi.y)),d=tex.read(uint2(hi));
    if(!overlay){a.a=1.f;b.a=1.f;c.a=1.f;d.a=1.f;}
    float2 t=fract(pos);
    float ad=uiDistance(a,d),bc=uiDistance(b,c);
    // The horizontal and vertical weights are edge-local. Neighboring
    // cells agree at every point along their shared boundary.
    float2 edge=float2(mix(uiDistance(a,b),uiDistance(c,d),t.y),
                       mix(uiDistance(a,c),uiDistance(b,d),t.x));
    float2 gain=smoothstep(.055f,.36f,edge)*(overlay?.56f:.33f);
    t=mix(t,smoothstep(0.f,1.f,t),gain);
    float4 result=mix(mix(a,b,t.x),mix(c,d,t.x),t.y);
    float diagonal=smoothstep(.04f,.33f,abs(ad-bc));
    // The bilinear-to-triangle correction vanishes at all four boundaries.
    float weight=ad<bc ? min(t.x,t.y)-t.x*t.y : max(t.x+t.y-1.f,0.f)-t.x*t.y;
    result+=(a-b-c+d)*(weight*diagonal*.77f);
    if(overlay){
        float opacity=mix(result.a,smoothstep(.16f,.84f,result.a),.68f);
        result.rgb*=opacity/max(result.a,.0001f);
        result.a=opacity;
        result.rgb=clamp(result.rgb,0.f,opacity);
    }
    return result;
}
// The material sheet is divided into vinyl, carbon, steel and woven red cloth.
// Inset the sampling window so filtering cannot pick up the next quadrant.
float3 cabinMaterial(texture2d<float> sheet,float2 cell,float2 uv) {
    constexpr sampler detail(filter::linear,coord::normalized,address::clamp_to_edge);
    return sheet.sample(detail,.5f*cell+.008f+.484f*fract(uv),level(0.f)).rgb;
}
fragment float4 rallyMenuFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],
                                  texture2d<float> sheet [[texture(1)]]) {
    float x=abs(v.uv.x-.5f)-.5f;
    if(x<=0.f)return rallyInterface(tex,v.uv,false);
    float2 uv=float2(x*1.33333f,v.uv.y);
    float3 carbon=cabinMaterial(sheet,float2(1,0),uv*1.55f);
    float3 belt=cabinMaterial(sheet,float2(1,1),float2(uv.x,uv.y+uv.x*.38f)*1.9f);
    float d=abs(uv.y+uv.x*.38f-.795f);
    float3 panel=mix(.47f*carbon,belt*.78f,1.f-smoothstep(.034f,.036f,d));
    panel+=.44f*(1.f-smoothstep(.001f,.0025f,abs(d-.044f)));
    panel*=.47f+.53f*smoothstep(0.f,.04f,x);
    panel+=float3(.96f,.32f,.09f)*(1.f-smoothstep(.001f,.002f,abs(x-.005f)));
    return float4(panel,1.f);
}

// ---- the menus -------------------------------------------------------------
// The painting of a course fills the screen behind them. It has fewer pixels
// than the screen, so it is enlarged with a cubic spline, and the page above it
// gets its contrast from a shade at the left, the top and the bottom.
struct MenuPainting { float4 part,look; };
struct MenuBackdrop { float4 view;MenuPainting now,before; };
static float3 menuSpline(texture2d<float> art,sampler wrap,float2 uv,float lod) {
    const float2 size=float2(art.get_width(),art.get_height())/exp2(floor(lod));
    const float2 p=uv*size-.5f,f=fract(p),base=floor(p);
    const float2 w0=(1.f-f)*(1.f-f)*(1.f-f)/6.f,w1=(4.f-6.f*f*f+3.f*f*f*f)/6.f,w3=f*f*f/6.f,w2=1.f-w0-w1-w3;
    const float2 a=w0+w1,b=w2+w3,lo=(base-.5f+w1/a)/size,hi=(base+1.5f+w3/b)/size;
    return a.y*(a.x*art.sample(wrap,lo,level(lod)).rgb+b.x*art.sample(wrap,float2(hi.x,lo.y),level(lod)).rgb)
          +b.y*(a.x*art.sample(wrap,float2(lo.x,hi.y),level(lod)).rgb+b.x*art.sample(wrap,hi,level(lod)).rgb);
}
static float3 menuPainting(texture2d<float> art,sampler wrap,constant MenuPainting &p,float2 at,float aspect) {
    if(p.look.w<=0.f)return float3(.045f,.053f,.069f);
    // The screen shows most of the painting and moves slowly from one side to
    // the other. It never reaches the edges, which do not fit each other.
    const float2 share=.93f*float2(min(1.f,aspect/p.part.z),min(1.f,p.part.z/aspect));
    const float2 uv=float2(.5f+(at.x-.5f)*share.x+.48f*(1.f-share.x)*p.look.z,p.part.x+p.part.y*((1.f-share.y)*p.part.w+at.y*share.y));
    const float light=p.look.x*(.62f+.38f*smoothstep(0.f,.55f,at.x))*(.70f+.30f*(1.f-smoothstep(.62f,1.02f,at.y)))*(.86f+.14f*smoothstep(-.05f,.35f,at.y));
    return menuSpline(art,wrap,uv,p.look.y)*light;
}
fragment float4 menuBackdropFragment(FramebufferOut v [[stage_in]],constant MenuBackdrop &u [[buffer(0)]],
                                     texture2d<float> now [[texture(0)]],texture2d<float> before [[texture(1)]],sampler wrap [[sampler(0)]]) {
    float3 color=menuPainting(now,wrap,u.now,v.uv,u.view.x);
    if(u.view.y<1.f)color=mix(menuPainting(before,wrap,u.before,v.uv,u.view.x),color,smoothstep(0.f,1.f,u.view.y));
    // Half a step of noise, or the shades would show bands.
    color+=(fract(52.9829189f*fract(dot(v.position.xy,float2(.06711056f,.00583715f))))-.5f)/255.f;
    return float4(color,1.f);
}
// A piece of the original picture with round corners.
struct MenuPicture { float4 rect,part,round; };
fragment float4 menuPictureFragment(FramebufferOut v [[stage_in]],constant MenuPicture &u [[buffer(0)]],
                                    texture2d<float> tex [[texture(0)]]) {
    const float2 middle=.5f*u.rect.zw,q=abs(v.position.xy-u.rect.xy-middle)-middle+u.round.x;
    const float cover=saturate(.5f-(length(max(q,0.f))+min(max(q.x,q.y),0.f)-u.round.x));
    return float4(rallyInterface(tex,u.part.xy+v.uv*u.part.zw,false).rgb*cover,cover);
}

// Seven straight strokes in instrument coordinates. These are fixed scale
// markings only. RPM, speed, units and gear are always supplied by the game.
float dialGlyph(float2 p,int digit,float aa) {
    const ushort segments[11]={63,6,91,79,102,109,125,7,127,111,63};
    int mask=segments[clamp(digit,0,10)];
    float2 q=abs(p);
    float h=max(q.x-1.55f,0.f);
    float upper=abs(p.y+3.f),lower=abs(p.y-3.f);
    float dx=abs(q.x-1.8f),dy=max(abs(q.y-1.5f)-1.15f,0.f);
    int side=p.x>0.f?(p.y<0.f?2:4):(p.y<0.f?32:16);
    float distanceToStroke=(mask&side)?length(float2(dx,dy)):12.f;
    float bar=min((mask&1)?upper:12.f,(mask&8)?lower:12.f);
    if(mask&64)bar=min(bar,q.y);
    distanceToStroke=min(distanceToStroke,length(float2(h,bar)));
    return 1.f-smoothstep(.5f-aa,.5f+aa,distanceToStroke);
}
float4 rallyInstrument(float4 source,float2 point,texture2d<float> sheet,float aa) {
    // Original LFB rows are vertically expanded from 400 to 480.
    float2 q=(point-float2(544.f,406.f))/float2(1.f,1.2f);
    float r=length(q);
    if(point.x>=527.f && point.y>=418.f){
        // Metal lip outside the digital figures and unit labels.
        float2 u=abs(point-float2(576,437))-float2(43,12);
        float rim=abs(length(max(u,0.f))+min(max(u.x,u.y),0.f)-4.f);
        float3 steel=cabinMaterial(sheet,float2(0,1),point/123.f);
        source.rgb=mix(source.rgb,.6f*steel*source.a,1.f-smoothstep(.45f,.45f+aa,rim));
        return source;
    }
    if(r<49.f || r>70.f || q.y>47.f)return source;
    float a=atan2(q.x,-q.y);
    if(a< -2.37f || a>1.75f)return source;
    const float pitch=.392699082f;
    float index=a/pitch+6.f;
    float marks=abs(index*4.f-round(index*4.f))*pitch*r*.25f;
    bool major=abs(index-round(index))<.12f;
    float3 steel=cabinMaterial(sheet,float2(0,1),point/160.f);
    float3 face=mix(float3(.56f)+steel*.32f,float3(.94f,.16f,.035f),smoothstep(7.45f,7.5f,index));
    face*=.97f-.16f*q.x/r;
    float band=smoothstep(53.f-aa,53.f+aa,r)*(1.f-smoothstep(66.3f-aa,66.3f+aa,r));
    float3 dial=mix(float3(.052f,.063f,.073f),face,band);
    float tick=(1.f-smoothstep(.34f-aa,.34f+aa,marks))*(1.f-smoothstep(major?56.5f:54.7f,major?57.f:55.2f,r));
    dial=mix(dial,float3(.034f),tick);
    int label=clamp(int(round(.5f*index))*2,0,10);
    float theta=(label-6)*pitch;
    float2 glyph=q-61.3f*float2(sin(theta),-cos(theta));
    float ink=label==10 ? max(dialGlyph(glyph+float2(3.5f,0),1,aa),dialGlyph(glyph-float2(1.7f,0),0,aa)):
                         dialGlyph(glyph,label,aa);
    dial=mix(dial,float3(.025f),ink);
    // Retain the live silhouette, including the transparent center and
    // any part of the blue moving hand that crosses the inner tick ring.
    float needle=smoothstep(.055f,.21f,source.b-max(source.r,source.g));
    source.rgb=mix(dial*source.a,source.rgb,needle);
    return source;
}
fragment float4 rallyOverlayFragment(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],
                                     texture2d<float> sheet [[texture(1)]],constant float4 &layout [[buffer(0)]]) {
    float2 p=layout.xy+v.uv*float2(tex.get_width(),tex.get_height());
    float aa=clamp(.55f*fwidth(p.x),.07f,.6f);
    float4 color=rallyInterface(tex,v.uv,true);
    if(layout.z>0.f && p.x>472.f && p.y>320.f)return rallyInstrument(color,p,sheet,aa);
    if(layout.w>0.f && p.y>245.f && color.a>.995f){
        float hi=max(max(color.r,color.g),color.b),lo=min(min(color.r,color.g),color.b);
        float trim=smoothstep(.026f,.095f,lo)*(1.f-smoothstep(.28f,.46f,hi))*(1.f-smoothstep(.05f,.12f,hi-lo));
        float carbon=smoothstep(74.f,106.f,abs(p.x-320.f));
        float3 grain=mix(cabinMaterial(sheet,float2(0,0),p/158.f),cabinMaterial(sheet,float2(1,0),p/189.f),carbon);
        float relief=clamp(dot(grain,float3(.3f,.6f,.1f))-.15f,-.11f,.11f);
        color.rgb=clamp(color.rgb+trim*relief*.62f,0.f,color.a);
    }
    return color;
}

float edgeLuma(float3 rgb){return dot(rgb,float3(.25f,.62f,.13f));}
// Spatial edge antialiasing after the rear view, before the HUD. No motion
// history or additional world draws. Sample along a local contour, confine
// the blend to the local range, and leave low-contrast gravel alone.
// The scene can be a part of its texture, up to last. It is then brought to the
// full size here, a little sharpened.
fragment float4 rallyResolve(FramebufferOut v [[stage_in]],texture2d<float> tex [[texture(0)]],
                             constant float4 *options [[buffer(0)]]) {
    float night=options[0].x,divider=options[0].y,sharp=options[0].w;
    float2 last=options[1].xy;
    constexpr sampler aa(filter::linear,coord::normalized,address::clamp_to_edge);
    float2 stepUV=1.f/float2(tex.get_width(),tex.get_height());
    float2 p=min(v.uv,last);
    float3 center=tex.sample(aa,p,level(0.f)).rgb;
    // The longest AA tap reaches 2.5 pixels. Never sample across players.
    if(divider>0.f && abs(v.position.y-divider)<options[0].z)return float4(center,1.f);
    float3 nw=tex.sample(aa,p-stepUV,level(0.f)).rgb;
    float3 se=tex.sample(aa,min(p+stepUV,last),level(0.f)).rgb;
    float3 ne=tex.sample(aa,min(p+float2(stepUV.x,-stepUV.y),last),level(0.f)).rgb;
    float3 sw=tex.sample(aa,min(p+float2(-stepUV.x,stepUV.y),last),level(0.f)).rgb;
    float4 lum=float4(edgeLuma(nw),edgeLuma(ne),edgeLuma(sw),edgeLuma(se));
    float mean=edgeLuma(center);
    float low=min(mean,min(min(lum.x,lum.y),min(lum.z,lum.w)));
    float high=max(mean,max(max(lum.x,lum.y),max(lum.z,lum.w)));
    float3 rgb=center;
    float range=high-low;
    if(range>max(.065f,.16f*high)){
        float2 tangent=float2(lum.z+lum.w-lum.x-lum.y,lum.x+lum.z-lum.y-lum.w);
        tangent=clamp(tangent/(min(abs(tangent.x),abs(tangent.y))+.09f),-5.f,5.f)*stepUV;
        float3 nearPair=.5f*(tex.sample(aa,min(p-tangent*.167f,last),level(0.f)).rgb+
                              tex.sample(aa,min(p+tangent*.167f,last),level(0.f)).rgb);
        float3 farPair=.5f*nearPair+.25f*(tex.sample(aa,min(p-tangent*.5f,last),level(0.f)).rgb+
                                           tex.sample(aa,min(p+tangent*.5f,last),level(0.f)).rgb);
        float luma=edgeLuma(farPair);
        float3 smooth=(luma<low || luma>high)?nearPair:farPair;
        rgb=mix(center,smooth,.86f*smoothstep(.065f,.24f,range));
    }
    if(sharp>0.f){
        float3 crisp=rgb+sharp*(rgb-.25f*(nw+ne+sw+se));
        rgb=clamp(crisp,min(center,min(min(nw,ne),min(sw,se))),max(center,max(max(nw,ne),max(sw,se))));
    }
    if(night>0.f){
        // A short halo around bright night lights, restricted to dark
        // neighbors. Never apply gain to the HUD or to the fog fill.
        float3 bright=max(max(nw,se),max(ne,sw));
        float amount=smoothstep(.72f,.98f,high)*(1.f-smoothstep(.20f,.69f,mean));
        rgb+=bright*(.047f*night*amount);
    }
    return float4(rgb,1.f);
}
