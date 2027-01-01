// SPDX-License-Identifier: GPL-3.0-only
// Everything that the graphics card draws and computes for Screamer Rally.
#include <metal_stdlib>
using namespace metal;

// ---- structures that the app fills (RallyView.inc, Conditions.inc) ----------
struct ConditionsUniforms {
    float4 weights;             // darkness far away at night, fog, haze in the hall, scale of the fog's depth
    float4 fogColor;
    float4 nightTable[16];
    float4 fogTable[16];
    float4 rain;                // how wet the ground is, 1 while it rains, seconds for what moves in it
    float4 air;                 // the color of the air by day, and how much of it lies over a unit. On most courses none
    float4 sun;                 // from where it shines on leaves, and how golden the evening is
};
// The same for everything in one view.
struct View {
    float4x4 toScreen;          // from places relative to the eye
    float4x4 toEye;             // from the world to the axes of the camera, for reflections
    float4 eye;
    ConditionsUniforms conditions;
};
// What is drawn just now.
struct Thing {
    float4x4 place;             // from its model to the world
    float4 look;                // 1 with a picture; the opacity where a cut-out ends; how colors mix, 0 for opaque; 1 for a reflection
    float4 extra;               // the scroll of a reflection, or a moment on a stand; how far it comes to the front. A wheel has its own
};
struct CourseVertex {
    float3 position [[attribute(0)]];
    float2 uv [[attribute(1)]];
    float4 color [[attribute(2)]];
    float layer [[attribute(3)]];               // RallyLayers.hpp: what lies on something in the same plane
};
struct CarVertex {
    float3 position [[attribute(0)]];
    float2 uv [[attribute(1)]];
    float4 color [[attribute(2)]];
    float3 normal [[attribute(3)]];
};
struct VertexOut {
    float4 position [[position,invariant]];     // the pass for the depth and the one for the colors agree on it
    float2 uv;
    float4 color;
    float3 relativeWorld;
    float viewDepth;
};

// ---- courses and cars -------------------------------------------------------
// The depth is the near end of the view divided by the distance: 1 there, and 0
// where nothing ends. So a number says the same far away as close by.
constant float nearest=128.f;
// The corners of a course bring the light on them. Where this is the gold of an evening, it is
// only there on a clear evening: at night, in fog and in the rain it has hardly any color.
static float3 lightAtThisTime(float3 light,constant ConditionsUniforms &conditions) {
    return conditions.sun.w<0.f?mix(light,float3(dot(light,float3(.30f,.59f,.11f))),-.85f*conditions.sun.w):light;
}
vertex VertexOut courseVertex(CourseVertex v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    VertexOut o;
    o.relativeWorld=(thing.place*float4(v.position,1.f)).xyz-view.eye.xyz;
    o.position=view.toScreen*float4(o.relativeWorld,1.f);
    o.viewDepth=o.position.w;
    // A hair to the front for each layer: an inch in a hundred meters.
    o.position.z*=1.f+(v.layer+thing.extra.z)*2.4e-4f;
    o.uv=v.uv;
    o.color=float4(lightAtThisTime(v.color.rgb,view.conditions),v.color.a);
    return o;
}
// The paint of a car shows its surroundings as the original computed it: from
// the reflected direction, with a scroll that follows the way of the car.
static float2 reflectionUV(float3 toward,float3 normal,float2 scroll) {
    const float3 incident=toward*rsqrt(max(dot(toward,toward),1e-20f));
    const float3 reflected=2.f*dot(normal,incident)*normal-incident;
    return (127.f+rint(127.f*reflected.xz))/256.f-scroll;
}
// In the evening the side of a car that looks to the sun is golden.
static float3 eveningOn(float3 normal,constant ConditionsUniforms &conditions) {
    const float facing=.5f+.5f*dot(normal,conditions.sun.xyz)*rsqrt(max(dot(normal,normal),1e-10f));
    return mix(float3(1.f),mix(float3(.84f,.87f,.95f),float3(1.16f,1.02f,.80f),facing),max(conditions.sun.w,0.f));
}
vertex VertexOut carVertex(CarVertex v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    const float3 world=(thing.place*float4(v.position,1.f)).xyz;
    VertexOut o;
    o.relativeWorld=world-view.eye.xyz;
    o.position=view.toScreen*float4(o.relativeWorld,1.f);
    o.viewDepth=o.position.w;
    // Only what hides what changes, neither the place on the screen nor the fog.
    const float pull=thing.extra.z;
    if(pull!=0.f && o.position.w>nearest)o.position.z*=o.position.w/max(o.position.w-pull,nearest);
    o.uv=v.uv;
    o.color=v.color;
    if(thing.look.z<1.5f)o.color.rgb*=eveningOn((thing.place*float4(v.normal,0.f)).xyz,view.conditions);      // not beams of light
    if(thing.look.w>.5f)
        o.uv=reflectionUV((view.toEye*float4(world,1.f)).xyz,(view.toEye*thing.place*float4(v.normal,0.f)).xyz,thing.extra.xy);
    return o;
}
// The fog of the original, from its own table over the depth of the view.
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
constant float3 rainLight=float3(.72f,.725f,.735f),rainFar=float3(.627f,.651f,.675f);
float3 conditionsWorldRGB(float3 color, float viewDepth, constant ConditionsUniforms &conditions) {
    float night=saturate(conditions.weights.x),fog=saturate(conditions.weights.y),haze=saturate(conditions.weights.z);
    if(conditions.air.w>0.f)color=mix(color,conditions.air.rgb,1.f-exp(-viewDepth*conditions.air.w));
    if(conditions.rain.y>0){
        // Under the clouds the light is weak, but the land keeps its colors. Only far away the rain hides them.
        return mix(color*rainLight,rainFar,.80f*(1.f-exp(-viewDepth/300000.f)));
    }
    if(night<=0 && fog<=0 && haze<=0)return color;
    if(haze>0)color=mix(color,float3(.243f,.259f,.282f),haze*(1.f-exp(-viewDepth/60000.f)));
    if(night>0)color*=1-originalFogAmount(viewDepth,conditions.nightTable)*night;
    if(fog>0){
        float amount=originalFogAmount(viewDepth*conditions.weights.w,conditions.fogTable)*fog;
        color=mix(color,conditions.fogColor.rgb,amount);
    }
    return color;
}
static float everywhere(constant ConditionsUniforms &conditions) {return saturate(conditions.weights.x+conditions.weights.y+conditions.rain.y);}
float3 conditionsSkyRGB(float3 color,constant ConditionsUniforms &conditions) {
    // In fog the original draws no sky, but one color.
    return conditions.weights.y>0.f?float3(184.f,188.f,184.f)/255.f:color;
}
fragment float4 pictureFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]],
                                texture2d<float> picture [[texture(0)]],sampler sampling [[sampler(0)]]) {
    float4 color=v.color;
    if(thing.look.x>.5f)color*=picture.sample(sampling,v.uv);
    if(color.a<thing.look.y)discard_fragment();
    // Beams of light brighten what is behind them. Fog does not dim them.
    const float3 rgb=abs(thing.look.z-2.f)<.1f?color.rgb:conditionsWorldRGB(color.rgb,v.viewDepth,view.conditions);
    return float4(rgb,thing.look.z>.5f?color.a:1.f);
}
// ---- wheels: at speed they turn by a third of the way round between two pictures.
// Drawn where they just are, their spokes would jump about. So a picture shows what
// an eye sees: the wheel on its way for a thirtieth of a second. thing.extra has
// that way as an angle, the axle in the picture of a rim, and the width of a tire.
vertex VertexOut rallyWheelVertex(CarVertex v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    VertexOut o;
    o.relativeWorld=(thing.place*float4(v.position,1.f)).xyz-view.eye.xyz;
    o.position=view.toScreen*float4(o.relativeWorld,1.f);
    o.viewDepth=o.position.w;
    o.uv=thing.extra.w>0.f?v.position.yz:v.uv-thing.extra.yz;       // from the axle
    o.color=float4(v.color.rgb*eveningOn((thing.place*float4(v.normal,0.f)).xyz,view.conditions),v.color.a);
    if(thing.extra.w>0.f)o.color.a=abs(v.position.x)/thing.extra.w;
    return o;
}
fragment float4 rallyRimFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]],
                                 texture2d<float> picture [[texture(0)]],sampler sampling [[sampler(0)]]) {
    constexpr int looks=12;
    const float pixel=max(length(dfdx(v.uv)),length(dfdy(v.uv)))+1e-6f,away=length(v.uv)+1e-6f,share=thing.extra.x/looks;
    float4 color=0.f;
    for(int n=0;n<looks;n++){
        const float angle=(n-.5f*(looks-1))*share,c=cos(angle),s=sin(angle);
        const float2 at=float2(c*v.uv.x-s*v.uv.y,s*v.uv.x+c*v.uv.y),out=at/away;
        // Each look reaches to the next one, so that no edge shows a dozen times.
        color+=picture.sample(sampling,thing.extra.yz+at,gradient2d(float2(-out.y,out.x)*max(pixel,share*away),out*pixel));
    }
    color*=v.color/looks;
    if(color.a<thing.look.y)discard_fragment();
    return float4(conditionsWorldRGB(color.rgb,v.viewDepth,view.conditions),1.f);
}
fragment float4 rallyTireFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    // The tread: blocks around it, a whole number of them. They fade before they get
    // smaller than the pixels, and what lies between two of them when it goes by too fast.
    constexpr float blocks=28.f/6.2831853f;
    const float radius=length(v.uv),angle=atan2(v.uv.y,v.uv.x+.00001f),across=saturate(v.color.a);
    const float footprint=max(length(dfdx(v.uv)),length(dfdy(v.uv)))/max(radius,1.f);
    const float rib=abs(fract(across*4.f)-.5f),joint=abs(fract(angle*blocks+abs(across-.5f)*1.55f)-.5f);
    const float gap=mix(1.f-smoothstep(.06f,.15f,joint),.21f,smoothstep(.15f,.9f,thing.extra.x*blocks));
    const float groove=max(1.f-smoothstep(.04f,.12f,rib),gap);
    const float tread=(1.f-smoothstep(.035f,.14f,footprint))*smoothstep(70.f,92.f,radius);
    return float4(conditionsWorldRGB(v.color.rgb*(1.f+tread*(.16f-.55f*groove)),v.viewDepth,view.conditions),1.f);
}
// A tree is a picture and another one that stands across it. Of the two, the one
// that is seen from its edge has only streaks to show. It leaves the tree to the
// other one, beginning where the look along it is the flattest.
fragment float4 rallyTreeFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]],
                                  texture2d<float> picture [[texture(0)]],sampler sampling [[sampler(0)]]) {
    const float4 color=v.color*picture.sample(sampling,v.uv);
    const float2 side=cross(dfdx(v.relativeWorld),dfdy(v.relativeWorld)).xz,look=v.relativeWorld.xz;
    const float facing=abs(dot(side,look))*rsqrt(max(dot(side,side)*dot(look,look),1e-20f));
    if(color.a*smoothstep(.20f,.52f,facing)<thing.look.y)discard_fragment();
    return float4(conditionsWorldRGB(color.rgb,v.viewDepth,view.conditions),1.f);
}
// A course is a stage: its houses and rocks have no back where nobody was ever to
// look. The original showed only what is near. Now everything is there, and from
// afar the inside of the front closes such a thing. Close by nothing changes, or a
// wall behind the camera would hide the road.
fragment float4 rallyBackFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]],
                                  texture2d<float> picture [[texture(0)]],sampler sampling [[sampler(0)]]) {
    if(v.viewDepth<thing.extra.x)discard_fragment();
    float3 rgb=.82f*v.color.rgb;
    if(thing.look.x>.5f)rgb*=picture.sample(sampling,v.uv).rgb;
    return float4(conditionsWorldRGB(rgb,v.viewDepth,view.conditions),1.f);
}
// A box around a car, of which the card counts the points that nothing hides.
vertex float4 rallySightVertex(uint id [[vertex_id]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    const uint faces[6]={0x014154u,0x236376u,0x024264u,0x135375u,0x012132u,0x456576u};    // the corners by number: 1 right, 2 up, 4 back
    const uint corner=(faces[id/6u]>>(4u*(5u-id%6u)))&7u;
    const float3 side=float3(corner&1u?1.f:-1.f,corner&2u?1.f:-.45f,corner&4u?1.f:-1.f)*thing.extra.xyz;
    return view.toScreen*float4((thing.place*float4(side,1.f)).xyz-view.eye.xyz,1.f);
}

// ---- what the wheels throw up (RallyDust.hpp) -------------------------------
struct RallyGrain {
    float4 place;               // from the eye; from the middle to the edge
    float4 color;               // and how much of what is behind it hides
    float4 look;                // its picture, and for a cloud a second one, and how far it has dissolved
    float4 turn;                // of both pictures, each as its cosine and sine
};
struct RallyGrainOut {
    float4 position [[position]];
    float2 uv,other;
    float up,size,viewDepth;
    float4 color [[flat]];
    float4 look [[flat]];
};
vertex RallyGrainOut rallyGrainVertex(uint id [[vertex_id]],uint which [[instance_id]],
                                      const device RallyGrain *grains [[buffer(0)]],constant View &view [[buffer(1)]]) {
    const RallyGrain g=grains[which];
    const float2 side=float2((0x32u>>id)&1u?1.f:-1.f,(0x2cu>>id)&1u?1.f:-1.f);
    const float3 right=float3(view.toEye[0].x,view.toEye[1].x,view.toEye[2].x),up=float3(view.toEye[0].y,view.toEye[1].y,view.toEye[2].y);
    RallyGrainOut o;
    o.position=view.toScreen*float4(g.place.xyz+g.place.w*(side.x*right+side.y*up),1.f);
    o.uv=.5f+.5f*float2(side.x*g.turn.x-side.y*g.turn.y,side.x*g.turn.y+side.y*g.turn.x);
    o.other=.5f+.5f*float2(side.x*g.turn.z-side.y*g.turn.w,side.x*g.turn.w+side.y*g.turn.z);
    o.up=side.y;o.size=g.place.w;o.viewDepth=o.position.w;
    o.color=g.color;o.look=g.look;
    return o;
}
// Drawn over the finished view. Its depth tells what is hidden, and how much room a cloud
// has before the ground, a wall or the car: where there is little it thins out, or it would
// show that it is flat. Close to the eye it does the same. Clouds are soft, so half as many
// rows and columns are enough for them.
static float rallyRoom(depth2d<float,access::read> scene,float2 place,float viewDepth) {
    const uint2 at=min(uint2(place),uint2(scene.get_width(),scene.get_height())-1u);
    return nearest/max(scene.read(at),1e-7f)-viewDepth;
}
fragment float4 rallyCloudFragment(RallyGrainOut v [[stage_in]],constant View &view [[buffer(1)]],depth2d<float,access::read> scene [[texture(0)]],
                                   texture2d_array<float> clouds [[texture(1)]],sampler sampling [[sampler(0)]]) {
    const float room=rallyRoom(scene,2.f*v.position.xy,v.viewDepth);
    if(room<=0.f)discard_fragment();
    const float own=clouds.sample(sampling,v.uv,uint(v.look.x)).r,other=clouds.sample(sampling,v.other,uint(v.look.y)).r;
    // The thin parts dissolve first.
    const float dense=own*(.55f+.9f*other),thin=.45f*v.look.z;
    const float alpha=.72f*v.color.a*smoothstep(thin,thin+.75f,dense)*saturate(room/(.7f*v.size))*smoothstep(200.f,900.f,v.viewDepth);
    // Thick parts and the upper side get more of the light.
    const float3 rgb=v.color.rgb*(.80f+.24f*saturate(dense)+.09f*v.up);
    return float4(conditionsWorldRGB(rgb,v.viewDepth,view.conditions)*alpha,alpha);
}
fragment float4 rallyClodFragment(RallyGrainOut v [[stage_in]],constant View &view [[buffer(1)]],depth2d<float,access::read> scene [[texture(0)]],
                                  texture2d_array<float> clods [[texture(1)]],sampler sampling [[sampler(0)]]) {
    if(rallyRoom(scene,v.position.xy,v.viewDepth)<=0.f)discard_fragment();
    // Its own light and shade, mostly in the color of the ground.
    const float4 clod=clods.sample(sampling,v.uv,uint(v.look.x));
    const float3 own=clod.rgb/max(clod.a,.02f);
    const float3 rgb=mix(own,v.color.rgb*(.25f+1.05f*dot(own,float3(.30f,.59f,.11f))),.65f);
    const float alpha=clod.a*v.color.a;
    return float4(conditionsWorldRGB(rgb,v.viewDepth,view.conditions)*alpha,alpha);
}

// ---- rain ----------------------------------------------------------------------
// The drops fill a box around the eye. In the world each has its own place, and one that the eye
// leaves behind comes in again on the other side. What one sees of it is a line: its way past the
// eye in a moment.
struct RallyRain {
    float4 size,offset;         // of the box; how far the drops have come, in boxes
    float4 streak;              // the way past the eye; how much of all of it is there, 0 in a tunnel
    float4 pixels;              // half of the view; how wide a drop is, and the least that can be drawn
};
struct RallyRainOut { float4 position [[position]];float2 uv;float viewDepth;float alpha [[flat]]; };
vertex RallyRainOut rallyRainVertex(uint id [[vertex_id]],uint which [[instance_id]],constant RallyRain &rain [[buffer(0)]],constant View &view [[buffer(1)]]) {
    uint3 chance=which*uint3(747796405u,2891336453u,1597334677u)+uint3(277803737u,3812015801u,2654435769u);
    chance^=chance>>15u;chance*=0x2c1b3c6du;chance^=chance>>12u;chance*=0x297a2d39u;chance^=chance>>15u;
    const float3 place=fract(float3(chance>>8u)/16777216.f+rain.offset.xyz)-.5f;
    const float4 head=view.toScreen*float4(place*rain.size.xyz,1.f),tail=view.toScreen*float4(place*rain.size.xyz-rain.streak.xyz,1.f);
    const float2 side=float2((0x32u>>id)&1u?1.f:-1.f,(0x2cu>>id)&1u?1.f:0.f);
    RallyRainOut o;
    o.uv=side;o.alpha=0.f;o.viewDepth=0.f;o.position=float4(0.f,0.f,-1.f,1.f);
    if(min(head.w,tail.w)<120.f)return o;
    const float2 a=head.xy/head.w*rain.pixels.xy,b=tail.xy/tail.w*rain.pixels.xy,way=b-a;
    const float2 beside=float2(-way.y,way.x)/max(length(way),1.f);
    const float real=rain.pixels.z*rain.pixels.x/head.w,wide=max(real,rain.pixels.w);
    const float4 end=mix(head,tail,side.y);
    o.position=end;o.position.xy+=beside*side.x*wide/rain.pixels.xy*end.w;
    o.viewDepth=end.w;
    // Near the walls of the box they fade, so nobody sees one come in.
    o.alpha=rain.streak.w*(1.f-smoothstep(.62f,1.f,2.f*length(place.xz)))*smoothstep(150.f,700.f,head.w)*min(real/wide,1.f);
    return o;
}
fragment float4 rallyRainFragment(RallyRainOut v [[stage_in]],depth2d<float,access::read> scene [[texture(0)]]) {
    if(rallyRoom(scene,v.position.xy,v.viewDepth)<=0.f)discard_fragment();
    const float alpha=v.alpha*(1.f-v.uv.x*v.uv.x)*(1.f-.75f*v.uv.y);
    return float4(float3(.80f,.84f,.88f)*alpha,alpha);
}

// ---- flat things on the screen ------------------------------------------------
struct Quad { float4 destination,source; };         // middle and half its size, from -1 to 1; the part of the picture
struct QuadOut { float4 position [[position]];float2 uv; };
vertex QuadOut quadVertex(uint id [[vertex_id]],constant Quad &u [[buffer(0)]]) {
    const float2 corners[6]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(-1,1),float2(1,-1),float2(1,1)};
    QuadOut o;
    o.position=float4(u.destination.xy+corners[id]*u.destination.zw,0.f,1.f);
    o.uv=u.source.xy+float2((corners[id].x+1.f)*.5f,(1.f-corners[id].y)*.5f)*u.source.zw;
    return o;
}
// The clouds, which have half of the rows and columns, over the view.
fragment float4 rallyHazeFragment(QuadOut v [[stage_in]],texture2d<float> haze [[texture(0)]]) {
    constexpr sampler smooth(filter::linear,address::clamp_to_edge);
    return haze.sample(smooth,.5f*v.position.xy/float2(haze.get_width(),haze.get_height()));
}
fragment float4 plainFragment(QuadOut v [[stage_in]],texture2d<float> picture [[texture(0)]]) {
    constexpr sampler smooth(filter::linear,address::clamp_to_edge);
    return float4(picture.sample(smooth,v.uv).rgb,1.f);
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
// ---- the country around a course -------------------------------------------
// The painting stands still around the course, a few times side by side, with its
// horizon at the height of the eye.
struct RallySky {
    float4 painting;        // the row of its horizon, rows for one radian (both as shares of its height), 1 if there is one, times around
    float4 right,up,ahead;  // from the middle of the view to its edges
};
static float3 rallySky(texture2d<float> painting,constant RallySky &sky,float3 direction,float pixel) {
    constexpr sampler around(coord::normalized,filter::linear,mip_filter::linear,s_address::repeat,t_address::mirrored_repeat);
    const float turns=sky.painting.w/6.2831853f;
    const float2 at=float2(turns*atan2(direction.x,direction.z),sky.painting.x-sky.painting.y*atan2(direction.y,length(direction.xz)));
    return painting.sample(around,at,level(max(0.f,log2(pixel*turns*float(painting.get_width())+1e-6f)))).rgb;
}
struct RallySkyOut { float4 position [[position]];float3 direction; };
vertex RallySkyOut rallySkyVertex(uint id [[vertex_id]],constant RallySky &sky [[buffer(0)]]) {
    const float2 corner=float2(id==1?3.f:-1.f,id==2?3.f:-1.f);
    RallySkyOut out;
    out.position=float4(corner,0.f,1.f);        // behind everything
    out.direction=sky.ahead.xyz+corner.x*sky.right.xyz+corner.y*sky.up.xyz;
    return out;
}
fragment float4 rallySkyFragment(RallySkyOut v [[stage_in]],constant RallySky &sky [[buffer(0)]],
        constant View &view [[buffer(1)]],texture2d<float> painting [[texture(0)]]) {
    const float pixel=length(dfdx(v.direction))/length(v.direction);
    return float4(conditionsSkyRGB(rallySky(painting,sky,v.direction,pixel),view.conditions),1.f);
}
// ---- windows: their paint, what the original reflects in them, and what the
// course really looks like in that direction, as far as it is on the screen.
// Save only opaque scenery. Alpha is positive linear view depth in game
// units, with zero reserved for the sky and distant terrain.
// ---- the stands of the hall (RallyHall.hpp) ----------------------------------
// People on a sloping picture lean over as soon as one looks along the stand. So
// every row has a strip of its own, which stands upright behind the one before
// it, and the line of sight goes from row to row until it meets somebody.
constant int standRows=17,standStrips=34;       // of one stand, and in the pictures
constant float standRise=.49f,standDepth=.80f,standAbove=1.49f,standBelow=.583f,standWidth=12.44f;
static float standChance(float own,float n) {return fract(sin(own*12.9898f+n*78.233f)*43758.547f);}
static float standSpark(float3 p) {
    p=fract(p*.1031f);p+=dot(p,p.zyx+31.32f);
    return fract((p.x+p.y)*p.z);
}
fragment float4 rallyStandFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]],
                                   texture2d_array<float> people [[texture(0)]],sampler sampling [[sampler(0)]]) {
    const float3 at=float3(v.uv,v.color.r);                                 // along, up and back, in meters
    const float2 along=v.color.gb,back=float2(-along.y,along.x)*rsqrt(dot(along,along));
    const float own=floor(v.color.a),wider=v.color.a-own-.25f;
    const float3 sight=float3(dot(v.relativeWorld.xz,along),v.relativeWorld.y,dot(v.relativeWorld.xz,back))/355.f;
    const float2 slope=sight.xy/max(sight.z,1e-3f),right=dfdx(slope),down=dfdy(slope);      // for each meter to the back
    const float eye=at.z-sight.z;
    float4 seen=float4(0.f);
    const bool upper=v.relativeWorld.y+view.eye.y-at.y*355.f>7000.f;         // where the first row of its tier is
    bool below=false;
    int row=max(0,int(ceil(at.z/standDepth-1e-3f)));
    for(int looks=0;looks<12 && row<standRows && seen.a<.97f;looks++,row++){
        const float deep=float(row)*standDepth,rise=float(row)*standRise;
        const float2 place=at.xy+slope*(deep-at.z);
        const float high=(rise+standAbove-place.y)/(standAbove+standBelow);
        if(high>1.f){below=true;break;}
        if(high<0.f)continue;
        // Which strip sits here? Those with a flag come more rarely.
        const float who=standChance(own,float(row))*float(standStrips);
        int strip=int(who);
        if((strip==6 || strip==10 || strip==24 || strip==28) && standChance(own,float(row)+40.f)<.75f)strip=(strip+5)%standStrips;
        const float wide=standWidth*(1.f+wider*deep),turned=fract(who)<.5f?-1.f:1.f,far=deep-eye;
        const float2 scale=float2(turned/wide,-1.f/(standAbove+standBelow));
        float4 one=people.sample(sampling,float2(place.x*scale.x+.5f,high),uint(strip),gradient2d(right*far*scale,down*far*scale));
        if(one.a>.5f){
            // Now and then somebody takes a picture with a flash.
            const float2 spot=(v.relativeWorld.xz*(far/max(sight.z,1e-3f))+view.eye.xz)/200.f,seat=floor(spot);
            if(standSpark(float3(seat.x,seat.y+float(row)*7.f,thing.extra.x))>1.f-4e-5f){
                const float2 from=float2(length(spot-seat-.5f)*.5f,place.y-rise-.25f);
                one.rgb+=1.6f*exp(-dot(from,from)/.02f);
            }
        }
        // The lamps shine on the arena. Some of it reaches the first rows, less the last ones and the upper tier.
        one.rgb*=(upper?.88f:1.16f)-.022f*float(row)-(upper || row<13?0.f:.05f*float(row-12));
        seen+=(1.f-seen.a)*one;
    }
    // Between two rows there is shadow. Above the last one the wall behind it shows.
    if(below)seen+=(1.f-seen.a)*float4(.045f,.045f,.05f,1.f);
    else if(seen.a<.5f)discard_fragment();
    return float4(conditionsWorldRGB(seen.rgb/max(seen.a,.01f),v.viewDepth,view.conditions),1.f);
}

kernel void rallyCaptureScenery(texture2d<float,access::read> color [[texture(0)]],
        depth2d<float,access::read> depth [[texture(1)]],texture2d<half,access::write> map [[texture(2)]],
        constant uint &firstRow [[buffer(1)]],
        uint2 threadId [[thread_position_in_grid]]) {
    uint2 id=threadId+uint2(0,firstRow);
    uint2 p=min(id*2u+1u,uint2(color.get_width(),color.get_height())-1u);
    float d=depth.read(p);
    float z=d>0.f ? nearest/d:0.f;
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
vertex RallyPane rallyGlassVertex(CarVertex v [[stage_in]],constant View &view [[buffer(1)]],constant Thing &thing [[buffer(5)]]) {
    float4 world=thing.place*float4(v.position,1);
    RallyPane out;
    out.relative=world.xyz-view.eye.xyz;
    out.position=view.toScreen*float4(out.relative,1);
    out.uv=v.uv;
    out.normal=(view.toEye*thing.place*float4(v.normal,0)).xyz;
    out.view=(view.toEye*world).xyz;
    return out;
}
fragment float4 rallyGlassFragment(RallyPane in [[stage_in]], constant View &view [[buffer(1)]],
        texture2d<float> paint [[texture(0)]],texture2d<float> lamps [[texture(1)]],
        texture2d<float> panorama [[texture(2)]],texture2d<float> scene [[texture(3)]],
        constant float4 &region [[buffer(2)]],constant RallySky &sky [[buffer(6)]],constant Thing &thing [[buffer(5)]],sampler surface [[sampler(0)]], sampler wrap [[sampler(1)]]) {
    float3 v=in.view*rsqrt(max(dot(in.view,in.view),1e-10f));
    float3 n=in.normal*rsqrt(max(dot(in.normal,in.normal),1e-10f));
    float3 ray=2.f*dot(n,v)*n-v;
    // Use pane coordinates to keep the footprint two-dimensional at grazing
    // angles. The reflected ray and original scroll move the sky as we turn.
    float2 stretch=float2(paint.get_width(),paint.get_height());
    stretch=max(float2(.38f),stretch*.82f/max(stretch.x,stretch.y));
    float2 uv=.5f+(in.uv-.5f)*stretch+ray.xz*.16f-thing.extra.xy;
    float4 tint=paint.sample(surface,in.uv);
    float3 reflected=lamps.sample(wrap,uv).rgb;
    float grazing=powr(saturate(1.f-abs(dot(v,n))),5.f);
    if(sky.painting.z>0.f){
        // Take the sky lobe from the active weather bank, in world space.
        // Keep the original scrolling environment and lamp reflections.
        float3 worldRay=(float4(-ray,0.f)*view.toEye).xyz;
        const float3 skyTint=rallySky(panorama,sky,worldRay,.004f);
        float coverage=smoothstep(.015f,.38f,worldRay.y);
        reflected=mix(reflected,skyTint,coverage*(.23f+.15f*grazing));
        if(region.z>0.f){
            float4 hit=sceneryHit(scene,region,view.toScreen*float4(in.relative,1),
                                  view.toScreen*float4(worldRay,0));
            reflected=mix(reflected,hit.rgb,hit.a*(.46f+.22f*grazing));
        }
    }
    float visibility=(1.f-tint.a)*(1.f+.48f*grazing);
    float3 rgb=mix(tint.rgb,reflected,saturate(visibility));
    return float4(conditionsWorldRGB(rgb,in.position.w>0 ? 1.f/in.position.w : 0.f,view.conditions),1.f);
}

// What the cars take from the ground: the light of the sky below their bodies, and
// more of it where their tires stand. The shadow is a part of the ground, so it goes
// over every bump with it.
struct CarShade {float4 right,up,ahead,middle,wheels[4];};
struct Shades {float4 count;CarShade cars[6];};
static float carShade(float3 p,constant Shades &shades) {
    float light=1.f;
    for(int i=0;i<int(shades.count.x);i++){
        constant CarShade &car=shades.cars[i];
        const float3 way=p-car.middle.xyz;
        if(dot(way.xz,way.xz)>1400.f*1400.f)continue;
        // Below a car in the air it is wide and pale. A bridge above one has none.
        const float up=dot(way,car.up.xyz),wide=1.f+max(-up,0.f)/260.f;
        const float2 beside=max(float2(abs(dot(way,car.right.xyz))-215.f,abs(dot(way,car.ahead.xyz))-585.f),0.f);
        const float body=(1.f-smoothstep(0.f,1.f,length(beside/(float2(185.f,205.f)*wide))))*(1.f-smoothstep(120.f,260.f,up));
        float tires=0.f;
        for(int j=0;j<4;j++){
            const float3 d=car.wheels[j].xyz-p;
            // The middle of a tire is about a hundred units above the road.
            const float height=smoothstep(10.f,76.f,d.y)*(1.f-smoothstep(128.f,245.f,d.y));
            tires=max(tires,height*max(0.f,1.f-dot(d.xz,d.xz)/(108.f*108.f)));
        }
        light*=(1.f-.80f*body/(wide*wide))*(1.f-.38f*tires*tires);
    }
    return light;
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
    float4 rules;           // the second grain is for 1: plants, 2: snow; how uneven both are; how the first one shines in the rain
    float4 map,heights;     // RallyGround.hpp: its place, points per unit, a step off a wall in points; lowest, range, with a map 1 and on top of it how much of the sun comes through the crowns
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
    // With only a few pixels for a whole tile nothing of it is left to see, and nobody has to look.
    const float there=1.f-smoothstep(.05f,.16f,max(dot(right,right),dot(below,below)));
    if(there<=0.f)return 0.f;
    const float3 g=there*(grain.sample(tile,place,gradient2d(right,below)).rgb*2.f-1.f);
    return float3(turn.x*g.r+turn.y*g.g,turn.x*g.g-turn.y*g.r,g.b);
}
static float3 rallyGrain(texture2d<float> grain,sampler tile,float2 at,float2 dx,float2 dy,float size,float uneven) {
    return .80f*rallyLayer(grain,tile,at,dx,dy,size,float2(1.f,0.f))
          +(.30f+.55f*uneven)*rallyLayer(grain,tile,at,dx,dy,size*.2309f,float2(.7986f,.6018f))
          +(.20f+.45f*uneven)*rallyLayer(grain,tile,at,dx,dy,size*.0571f,float2(.9336f,-.3584f));
}
// Less of the sky reaches the foot of a wall, and the ground in front of it. The
// four points of the map around a place each say how dark it is, and what they
// say is mixed, not their heights: between a terrace and the ground below it
// there is nothing in the middle. What lies behind a wall has no say.
static float rallyContact(texture2d<float> above,constant RallySurface &s,float3 place,float3 n) {
    if(s.heights.z<=0.f)return 1.f;
    // The map calls everything ground that is less steep than this.
    const float steep=1.f-smoothstep(.30f,.45f,abs(n.y));
    const float2 at=(place.xz-s.map.xy)*s.map.z-.5f,from=at+steep*n.xz*s.map.w,part=fract(from);
    const int2 corner=int2(floor(from)),last=int2(above.get_width(),above.get_height())-1;
    float dark=0.f,all=0.f;
    for(int k=0;k<4;k++){
        const int2 point=corner+int2(k&1,k>>1);
        const float2 here=above.read(uint2(clamp(point,int2(0),last))).rg;
        const float height=place.y-(s.heights.x+here.x*s.heights.y);
        const float below=.36f*here.y*(1.f-smoothstep(90.f,220.f,abs(height)));
        const float beside=.48f*exp(-max(height,0.f)/140.f)*smoothstep(-300.f,-80.f,height);
        const float ahead=mix(1.f,smoothstep(0.f,.25f,dot(float2(point)-at,n.xz)),steep);
        const float share=(k&1?part.x:1.f-part.x)*(k>>1?part.y:1.f-part.y)*ahead+1e-5f;
        dark+=share*mix(below,beside,steep);all+=share;
    }
    return 1.f-dark/all;
}
// Where crowns meet over a road it is dark, and the sun comes through in patches. These have their
// places in the world, drawn out the way the light falls. pixel: how far it is from one to the next.
static float rallyCalm(float2 p) {
    const float2 cell=floor(p),part=p-cell,t=part*part*(3.f-2.f*part);
    #define RALLY_NUMBER(x,y) fract(sin(dot(cell+float2(x,y),float2(12.9898f,78.233f)))*43758.547f)
    return mix(mix(RALLY_NUMBER(0.f,0.f),RALLY_NUMBER(1.f,0.f),t.x),mix(RALLY_NUMBER(0.f,1.f),RALLY_NUMBER(1.f,1.f),t.x),t.y);
    #undef RALLY_NUMBER
}
static float3 rallyFlecks(float3 rgb,float2 place,float pixel,float light,float much) {
    const float dark=much*(1.f-smoothstep(.50f,.74f,light));
    if(dark<=0.f)return rgb;
    const float2 p=place/426.f,q=float2(.66f*p.x+.75f*p.y,.66f*p.y-.75f*p.x);
    const float leaves=.44f*rallyCalm(q*float2(.62f,1.15f))+.34f*rallyCalm(q*float2(1.9f,3.3f)+float2(7.3f,1.7f))+.22f*rallyCalm(q*float2(.13f,.16f)+float2(3.1f,9.2f));
    const float sun=dark*mix(smoothstep(.545f,.635f,leaves),.20f,saturate(1.6f*pixel/426.f-.25f));
    return rgb*(1.f+sun*(min(.96f/max(light,.2f),2.1f)*float3(1.05f,1.f,.90f)-1.f));
}
// How much of the second grain is there: the picture shows where plants or snow lie.
static float rallyCover(float3 albedo,constant RallySurface &s) {
    if(s.rules.x>1.5f)return smoothstep(.50f,.72f,min(albedo.r,albedo.b));
    if(s.rules.x>.5f)return smoothstep(-.045f,.03f,albedo.g-albedo.r)*smoothstep(.015f,.14f,albedo.g-albedo.b);
    return 0.f;
}
// The color of a solid surface at a place in the world. n is its own direction.
static float3 rallyRelief(float3 albedo,float3 place,float3 toward,float3 right,float3 below,float3 n,
        texture2d<float> one,texture2d<float> two,sampler tile,constant RallySurface &s,constant View &view) {
    // The grain is laid on from above, or along the nearer axis of the map.
    const float3 facing=abs(n);
    const bool ground=facing.y>.62f;
    const float3 across=ground?float3(.8f,0.f,.6f):facing.x>facing.z?float3(0.f,0.f,1.f):float3(1.f,0.f,0.f);
    const float3 down=ground?float3(-.6f,0.f,.8f):float3(0.f,-1.f,0.f);
    const float2 at=float2(dot(place,across),dot(place,down));
    const float2 dx=float2(dot(right,across),dot(right,down)),dy=float2(dot(below,across),dot(below,down));
    const float share=rallyCover(albedo,s);
    const float4 look=mix(s.first,s.second,share);
    float3 grain=0.f;
    if(share<.98f)grain+=(1.f-share)*rallyGrain(one,tile,at,dx,dy,s.first.x,s.rules.y);
    if(share>.02f)grain+=share*rallyGrain(two,tile,at,dx,dy,s.second.x,s.rules.z);
    // Left at its length, the bent normal keeps the average brightness.
    const float3 bent=n+look.y*(grain.r*across+grain.g*down);
    // At night, in fog and in the rain the light comes from everywhere.
    const float4 sun=float4(s.sun.xyz,s.sun.w*(1.f-.6f*everywhere(view.conditions)));
    const float lit=clamp(rallyLight(bent,sun)/max(rallyLight(n,sun),.05f),.45f,1.7f);
    float3 rgb=albedo*lit*(1.f+look.z*grain.b);
    // Wet or icy ground shines as a whole. A light on each grain would glitter.
    if(ground && look.w>0.f)rgb+=.35f*look.w*powr(1.f-saturate(-dot(n,toward)),5.f);
    return rgb;
}
// Drops draw rings on water. p: in cells of a hand's breadth, each of which has a beat of its own.
static float2 rallyRings(float2 p,float seconds) {
    const float2 cell=floor(p);
    const float own=fract(sin(dot(cell,float2(12.9898f,78.233f)))*43758.547f),time=1.9f*seconds+7.f*own,beat=floor(time),age=time-beat;
    const float2 middle=.34f+.32f*fract(sin(beat*float2(12.99f,78.23f)+own*float2(41.3f,97.1f))*4375.85f),way=fract(p)-middle;
    const float far=length(way),ring=(far-.32f*age)*28.f;
    return way/max(far,.01f)*exp(-ring*ring)*ring*(1.f-age);
}
// Rain on the ground: it is darker, and at a flat angle a road shines with the sky. In its hollows
// water stands. All of that has its place in the world. gloss: 1 asphalt, next to nothing for grass.
static float3 rallyWet(float3 rgb,float3 place,float3 toward,float3 n,float depth,float gloss,float wet,float seconds,texture2d<float> painting,constant RallySky &sky) {
    if(n.y<.62f)return rgb*(1.f-.14f*wet);
    const float2 at=place.xz/900.f;
    const float2 bent=at+float2(1.3f*sin(.71f*at.y+.9f),1.1f*sin(.83f*at.x));
    const float hollow=.62f*sin(bent.x)*sin(1.07f*bent.y)+.38f*sin(2.9f*bent.x+1.7f*sin(at.y))*sin(3.1f*bent.y+1.1f);
    const float water=saturate(1.6f*gloss)*wet*smoothstep(.17f,.40f,hollow)*smoothstep(.93f,.985f,n.y);
    float3 up=n;
    if(water>0.f && depth<4200.f){const float2 rings=rallyRings(place.xz/70.f,seconds);up=normalize(n+.35f*(1.f-depth/4200.f)*float3(rings.x,0.f,rings.y));}
    const float flat=powr(1.f-saturate(-dot(up,toward)),5.f);
    const float shine=wet*(.03f+.97f*flat)*mix(.72f*gloss,.95f,water);
    // The light of the clouds comes on top of it (conditionsWorldRGB), and the sky has it already.
    const float3 mirrored=sky.painting.z>0.f?rallySky(painting,sky,reflect(toward,up),mix(.09f,.012f,water)):rainFar;
    return mix(rgb*(1.f-wet*mix(.16f+.18f*gloss,.50f,water)),mirrored/rainLight,shine);
}
static float4 rallySurface(float3 albedo,VertexOut v,constant View &view,texture2d<float> one,texture2d<float> two,texture2d<float> above,
        texture2d<float> painting,sampler tile,constant Shades &shades,constant RallySurface &s,constant RallySky &sky) {
    const float3 place=v.relativeWorld+view.eye.xyz,toward=normalize(v.relativeWorld);
    const float3 right=dfdx(v.relativeWorld),below=dfdy(v.relativeWorld);
    float3 n=cross(right,below);
    n=dot(n,n)>0.f?normalize(n):float3(0.f,1.f,0.f);
    if(dot(n,toward)>0.f)n=-n;
    float3 rgb=v.color.rgb*rallyRelief(albedo,place,toward,right,below,n,one,two,tile,s,view);
    rgb*=rallyContact(above,s,place,n);
    // The corners of a road say how dark it is there.
    if(s.heights.z>1.f && n.y>.55f)rgb=rallyFlecks(rgb,place.xz,max(length(right.xz),length(below.xz)),max(v.color.r,max(v.color.g,v.color.b)),(s.heights.z-1.f)*(1.f-everywhere(view.conditions)));
    if(view.conditions.rain.x>0.f)rgb=rallyWet(rgb,place,toward,n,v.viewDepth,s.rules.w*(1.f-rallyCover(albedo,s)),view.conditions.rain.x,view.conditions.rain.z,painting,sky);
    if(abs(n.y)>.62f)rgb*=carShade(place,shades);
    return float4(conditionsWorldRGB(saturate(rgb),v.viewDepth,view.conditions),1.f);
}
fragment float4 rallySurfaceFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> one [[texture(1)]],texture2d<float> two [[texture(2)]],
        texture2d<float> above [[texture(3)]],texture2d<float> painting [[texture(4)]],sampler picture [[sampler(0)]],sampler tile [[sampler(1)]],
        constant Shades &shades [[buffer(3)]],constant RallySurface &s [[buffer(4)]],constant RallySky &sky [[buffer(6)]]) {
    return rallySurface(base.sample(picture,v.uv).rgb,v,view,one,two,above,painting,tile,shades,s,sky);
}
// Where a road ends in the ground beside it, or in another road. Its corners say how much of it is there, and
// its picture brings a noise as opacity: both together make an edge with bays and crumbs.
fragment float4 rallyEdgeFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> one [[texture(1)]],texture2d<float> two [[texture(2)]],
        texture2d<float> above [[texture(3)]],texture2d<float> painting [[texture(4)]],sampler picture [[sampler(0)]],sampler tile [[sampler(1)]],
        constant Shades &shades [[buffer(3)]],constant RallySurface &s [[buffer(4)]],constant RallySky &sky [[buffer(6)]]) {
    const float4 picked=base.sample(picture,v.uv);
    if(v.color.a+.7f*(picked.a-.5f)<.5f){discard_fragment();return 0.f;}
    return rallySurface(picked.rgb,v,view,one,two,above,painting,tile,shades,s,sky);
}
// The land beyond the verges (course_files.py). Its vertices bring their normal
// as a color, and how much of the land there is: at its rim it becomes the painting.
fragment float4 rallyLandFragment(VertexOut v [[stage_in]],constant View &view [[buffer(1)]],
        texture2d<float> base [[texture(0)]],texture2d<float> one [[texture(1)]],texture2d<float> two [[texture(2)]],
        texture2d<float> painting [[texture(3)]],sampler picture [[sampler(0)]],sampler tile [[sampler(1)]],
        constant RallySky &sky [[buffer(6)]],constant RallySurface &s [[buffer(4)]]) {
    const float3 place=v.relativeWorld+view.eye.xyz,toward=normalize(v.relativeWorld);
    const float3 right=dfdx(v.relativeWorld),below=dfdy(v.relativeWorld);
    const float3 rgb=(1.f-.18f*view.conditions.rain.x)*rallyRelief(base.sample(picture,v.uv).rgb,place,toward,right,below,normalize(v.color.rgb*2.f-1.f),one,two,tile,s,view);
    float3 color=conditionsWorldRGB(saturate(rgb),v.viewDepth,view.conditions);
    if(v.color.a<1.f && sky.painting.z>0.f){
        const float pixel=length(right)/length(v.relativeWorld);
        color=mix(conditionsSkyRGB(rallySky(painting,sky,toward,pixel),view.conditions),color,smoothstep(0.f,1.f,v.color.a));
    }
    return float4(color,1.f);
}

// ---- land made of matters (RallyTerrain.inc) ---------------------------------
// Meadows, the floor of a wood, scree, rock and snow, each of them one picture that
// repeats. The corners of the land say how much there is of each and how much light
// reaches them, and a noise of the world decides where one ends and the next begins.
struct TerrainCorner { packed_float3 place;uint normal,cover,light; };
struct Terrain {
    float4 sizes[2];            // tiles per unit: meadow, high meadow, wood, scree; rock, snow, the noise from near and from afar
    float4 edges[4];            // for wood, scree, rock and snow: what the small, the middle and the wide noise move, and the most there is of it
    float4 tints[4];            // colors of the sunlight and of the sky; how much the noises vary the light of a meadow; whether snow melts here (a sharp edge, brown grass before it), -, -, how much of the sun comes through the crowns
};
struct TerrainOut {
    float4 position [[position,invariant]];
    float3 relativeWorld,normal;
    float4 cover;               // wood, scree, rock, snow. Half of the ground is under it at .5
    float4 light;               // from the sun, from the sky; how high a meadow lies; -
    float viewDepth;
};
vertex TerrainOut rallyTerrainVertex(uint id [[vertex_id]],const device TerrainCorner *corners [[buffer(0)]],constant View &view [[buffer(1)]]) {
    const device TerrainCorner &corner=corners[id];
    TerrainOut o;
    o.relativeWorld=float3(corner.place)-view.eye.xyz;
    o.position=view.toScreen*float4(o.relativeWorld,1.f);
    o.viewDepth=o.position.w;
    o.normal=unpack_snorm4x8_to_float(corner.normal).xyz;
    o.cover=unpack_unorm4x8_to_float(corner.cover);
    o.light=unpack_unorm4x8_to_float(corner.light);
    return o;
}
// A place on a surface, and the steps from one pixel to the next.
struct TerrainSpot { float2 at,dx,dy; };
static float3 matterAt(texture2d_array<float> matters,sampler tile,uint which,TerrainSpot p,float size) {
    return matters.sample(tile,p.at*size,which,gradient2d(p.dx*size,p.dy*size)).rgb;
}
// How much of a tile of this size one can still see.
static float matterThere(TerrainSpot p,float size) {
    return 1.f-smoothstep(.12f,.60f,size*size*max(dot(p.dx,p.dx),dot(p.dy,p.dy)));
}
// The same ground in a second, larger size and turned a little: nobody sees that it repeats.
static float3 matterOn(texture2d_array<float> matters,sampler tile,uint which,TerrainSpot p,float size) {
    TerrainSpot q;const float2 a=float2(.957f,.290f)*.137f,b=float2(-.290f,.957f)*.137f;
    q.at=float2(dot(p.at,a),dot(p.at,b));q.dx=float2(dot(p.dx,a),dot(p.dx,b));q.dy=float2(dot(p.dy,a),dot(p.dy,b));
    // Where a pixel holds a whole tile of the small one, it has but one color, and the large one has the same.
    const float there=.62f*matterThere(p,size);
    float3 color=(1.f-there)*matterAt(matters,tile,which,q,size);
    if(there>0.f)color+=there*matterAt(matters,tile,which,p,size);
    return color;
}
static float terrainNoise(texture2d<float> noise,sampler tile,TerrainSpot p,float size,float2 aside) {
    return noise.sample(tile,p.at*size+aside,gradient2d(p.dx*size,p.dy*size)).r*8.f-4.f;          // its mean is 0, and its spread 1
}
static float3 rallyLandOf(float3 place,float3 right,float3 below,float3 normal,float4 cover,float4 light,constant ConditionsUniforms &conditions,
        texture2d_array<float> matters,texture2d<float> noise,sampler tile,sampler fine,constant Terrain &land) {
    const float3 n=normalize(normal);
    TerrainSpot top;top.at=place.xz;top.dx=right.xz;top.dy=below.xz;
    const float small=terrainNoise(noise,fine,top,land.sizes[1].z,float2(.7f,.1f)),middle=terrainNoise(noise,fine,top,land.sizes[1].z*.135f,float2(.3f,.6f)),
        wide=terrainNoise(noise,fine,top,land.sizes[1].w,float2(0.f,0.f));
    // How much of each cover lies here. Each one hides what came before it.
    // Where nothing of it was sown, chance does not bring it either.
    float4 share;
    for(int k=0;k<4;k++)share[k]=land.edges[k].w*smoothstep(.25f,.75f,cover[k]+saturate(6.f*cover[k])*dot(land.edges[k].xyz,float3(small,middle,wide)));
    // Snow that melts ends at a sharp edge. Before it the ground is wet, and then brown from
    // last year's grass, which has not had any light yet.
    float thawed=0.f,wet=0.f;
    if(land.tints[3].x>0.f){
        const float tiny=terrainNoise(noise,fine,top,land.sizes[1].z*5.3f,float2(.2f,.9f));
        const float lies=cover.w+saturate(6.f*cover.w)*(dot(land.edges[3].xyz,float3(small,middle,wide))+.018f*tiny);
        const float soft=clamp(.8f*fwidth(lies),.012f,.25f);
        share.w=land.edges[3].w*smoothstep(.5f-soft,.5f+soft,lies);
        thawed=land.tints[3].x*smoothstep(.06f,.40f,lies+.05f*middle);wet=land.tints[3].x*smoothstep(.40f,.5f,lies);
    }
    const float open=(1.f-share.z)*(1.f-share.w),high=smoothstep(.25f,.75f,light.z+.09f*middle+.06f*wide);
    float3 color=0.f;
    if(open>.004f){
        float3 ground=0.f;
        if(share.x<.99f || share.y<.99f){
            if(high<.99f)ground+=(1.f-high)*matterOn(matters,tile,0,top,land.sizes[0].x);
            if(high>.01f)ground+=high*matterOn(matters,tile,1,top,land.sizes[0].y);
            ground*=1.f+land.tints[2].x*small+land.tints[2].y*middle+land.tints[2].z*wide;
        }
        if(share.x>.01f)ground=mix(ground,matterOn(matters,tile,2,top,land.sizes[0].z),share.x);
        if(share.y>.01f)ground=mix(ground,matterOn(matters,tile,3,top,land.sizes[0].w),share.y);
        if(thawed>0.f){
            const float3 straw=dot(ground,float3(.30f,.59f,.11f))*float3(1.34f,1.04f,.62f)+float3(.035f,.022f,.006f);
            ground=mix(ground,straw,.90f*thawed)*(1.f-.26f*wet);
        }
        color+=open*ground;
    }
    if(share.z>.004f && share.w<.996f){
        // Rock is seen from the side, in three sizes, along the nearer axis of the map or between both.
        const float2 facing=n.xz*n.xz,much=saturate((facing/max(facing.x+facing.y,1e-6f)-.5f)*3.f+.5f);
        float3 rock=0.f;
        for(int k=0;k<2;k++){
            const float part=k?much.y:much.x;
            if(part<.01f)continue;
            TerrainSpot side;
            side.at=float2(k?place.x:place.z,-place.y);side.dx=float2(k?right.x:right.z,-right.y);side.dy=float2(k?below.x:below.z,-below.y);
            const float size=land.sizes[1].x;
            const float there=.40f*matterThere(side,size);
            float3 face=(.74f-there)*matterAt(matters,tile,4,side,size*.164f)+.26f*matterAt(matters,tile,4,side,size*.027f);
            if(there>0.f)face+=there*matterAt(matters,tile,4,side,size);
            rock+=part*face;
        }
        color+=share.z*(1.f-share.w)*rock*(1.f+.09f*middle+.07f*wide);
    }
    if(share.w>.004f)color+=share.w*matterOn(matters,tile,5,top,land.sizes[1].y)*(1.f-.26f*light.x);
    // At night, in fog and in the rain the light comes from everywhere.
    const float every=everywhere(conditions),sun=mix(light.x,.45f,.6f*every);
    color*=lightAtThisTime(sun*land.tints[0].rgb+light.y*land.tints[1].rgb,conditions);
    return land.tints[3].w>0.f?rallyFlecks(color,place.xz,max(length(right.xz),length(below.xz)),.75f*light.x+.5f*light.y,land.tints[3].w*(1.f-every)):color;
}
fragment float4 rallyTerrainFragment(TerrainOut v [[stage_in]],constant View &view [[buffer(1)]],
        texture2d_array<float> matters [[texture(0)]],texture2d<float> noise [[texture(1)]],sampler tile [[sampler(0)]],sampler fine [[sampler(1)]],
        texture2d<float> painting [[texture(2)]],constant RallySky &sky [[buffer(6)]],
        constant Shades &shades [[buffer(3)]],constant Terrain &land [[buffer(4)]]) {
    const float3 place=v.relativeWorld+view.eye.xyz,right=dfdx(v.relativeWorld);
    float3 rgb=rallyLandOf(place,right,dfdy(v.relativeWorld),v.normal,v.cover,v.light,view.conditions,matters,noise,tile,fine,land);
    rgb*=1.f-.20f*view.conditions.rain.x;
    if(v.viewDepth<16000.f)rgb*=carShade(place,shades);
    float3 color=conditionsWorldRGB(saturate(rgb),v.viewDepth,view.conditions);
    // At its rim the land goes over into the landscape of the painting behind it.
    if(v.light.w>0.f && sky.painting.z>0.f){
        const float pixel=length(right)/length(v.relativeWorld);
        color=mix(color,conditionsSkyRGB(rallySky(painting,sky,normalize(v.relativeWorld),pixel),view.conditions),smoothstep(0.f,1.f,v.light.w));
    }
    return float4(color,1.f);
}

// ---- plants with a shape of their own (RallyPlants.hpp) ---------------------
// The corners of their models bring a normal in place of a color, and how much
// of the sky they see. It is that of the whole crown rather than of a leaf, so
// that a tree looks round and the picture of one from afar gets the same light.
struct PlantCorner { packed_float3 place;packed_float2 uv;packed_float3 normal;float open; };
struct PlantPlace { packed_float3 foot;float scale,turn,light,warm,share; };
struct Plant { float4 frame; };         // half as wide, up to here, from here; 1 for a model that is cut out, or for a crowd
struct PlantOut {
    float4 position [[position]];
    float2 uv;
    float3 normal;
    float open,viewDepth;
    float2 tint [[flat]];               // light, warmth
    float share [[flat]];               // how much of the shape is there
    float side [[flat]];                // from afar: which side one sees, in eighths of a turn, or which one of a crowd
};
static float3 plantColor(float3 rgb,PlantOut v,constant View &view) {
    const float facing=saturate(.5f+.5f*dot(normalize(v.normal),view.conditions.sun.xyz));
    // At night, in fog and in the rain the light comes from everywhere.
    float3 light=mix(.50f+.58f*powr(facing,1.4f),.80f,.6f*everywhere(view.conditions));
    // In the evening it is gold on one side, and the blue of the sky on the other.
    if(view.conditions.sun.w>0.f)light=mix(light,float3(.60f,.61f,.65f)+powr(facing,2.2f)*float3(1.10f,.82f,.47f),view.conditions.sun.w);
    return conditionsWorldRGB(saturate(rgb*light*v.tint.x*v.open*float3(1.f+v.tint.y,1.f,1.f-v.tint.y)),v.viewDepth,view.conditions);
}
// A person is round like a column: lit from one side, and darker towards the feet. Where
// somebody stands in the shade is in the light of the place (tint.x), and the photographs
// that they are made of lose a little of their own colors.
static float3 personColor(float3 rgb,float2 out,float2 toward,PlantOut v,constant View &view) {
    const float around=clamp(out.x/.44f,-.97f,.97f),front=sqrt(1.f-around*around);
    const float3 normal=normalize(float3(toward.y*around+toward.x*front,.28f+.16f*out.y,-toward.x*around+toward.y*front));
    const float facing=saturate(.5f+.5f*dot(normal,view.conditions.sun.xyz)),same=everywhere(view.conditions);
    const float sunny=saturate((v.tint.x-.66f)*2.7f)*(1.f-same);
    const float gold=view.conditions.sun.w;
    const float3 shade=mix(float3(.53f,.56f,.61f),float3(.46f,.49f,.57f),gold),light=mix(float3(.58f,.55f,.50f),float3(.88f,.67f,.40f),gold);
    const float3 lit=mix(shade+light*sunny*smoothstep(.30f,.92f,facing),float3(.74f),.6f*same)*mix(1.f,v.tint.x,same);
    const float grey=dot(rgb,float3(.30f,.59f,.11f));
    rgb=mix(float3(grey),rgb,.82f);
    rgb*=mix(.74f,1.f,smoothstep(-1.f,-.35f,out.y));
    return conditionsWorldRGB(saturate(rgb*lit*float3(1.f+v.tint.y,1.f,1.f-v.tint.y)),v.viewDepth,view.conditions);
}
// Thin leaves would vanish in the smaller copies of a picture. There less of them is enough.
static bool plantThere(float alpha,float2 across,float2 down) {
    const float a=dot(across,across),b=dot(down,down);
    const float level=.5f*log2(max(max(min(a,b),max(a,b)/64.f),1.f));
    return alpha*(1.f+.22f*level)>=.5f;
}
// Shape and picture share the pixels where they take turns.
static float plantOrder(float4 position) {
    const float order[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    const uint2 at=uint2(position.xy)&3u;
    return (order[at.y*4u+at.x]+.5f)/16.f;
}
static float3 plantTurned(float3 p,float turn) {
    const float c=cos(turn),s=sin(turn);
    return float3(p.x*c-p.z*s,p.y,p.x*s+p.z*c);
}
vertex PlantOut rallyPlantVertex(uint id [[vertex_id]],uint number [[instance_id]],const device PlantCorner *corners [[buffer(0)]],
                                 constant View &view [[buffer(1)]],const device PlantPlace *places [[buffer(2)]]) {
    const device PlantCorner &corner=corners[id];const device PlantPlace &plant=places[number];
    const float3 world=float3(plant.foot)+plant.scale*plantTurned(float3(corner.place),plant.turn);
    PlantOut o;
    o.position=view.toScreen*float4(world-view.eye.xyz,1.f);
    o.uv=float2(corner.uv);o.normal=plantTurned(float3(corner.normal),plant.turn);
    o.open=corner.open;o.viewDepth=o.position.w;
    o.tint=float2(plant.light,plant.warm);o.share=plant.share;o.side=0.f;
    return o;
}
fragment float4 rallyPlantFragment(PlantOut v [[stage_in]],constant View &view [[buffer(1)]],constant Plant &plant [[buffer(4)]],
                                   texture2d<float> picture [[texture(0)]],sampler tile [[sampler(0)]]) {
    const float2 size=float2(picture.get_width(),picture.get_height()),across=dfdx(v.uv),down=dfdy(v.uv);
    const float4 color=picture.sample(tile,v.uv);
    if(plantOrder(v.position)>v.share || (plant.frame.w>0.f && !plantThere(color.a,across*size,down*size))){discard_fragment();return 0.f;}
    return float4(plantColor(color.rgb,v,view),1.f);
}
// From afar: a picture that turns to the eye around the stem. Each of a crowd is one of its people, from 8 on the other way round.
vertex PlantOut rallyFarPlantVertex(uint id [[vertex_id]],uint number [[instance_id]],constant View &view [[buffer(1)]],
                                    const device PlantPlace *places [[buffer(2)]],constant Plant &plant [[buffer(4)]]) {
    const float2 corners[6]={float2(0,1),float2(1,1),float2(1,0),float2(0,1),float2(1,0),float2(0,0)};
    const device PlantPlace &here=places[number];
    const float3 foot=float3(here.foot)-view.eye.xyz;
    const float2 toward=-foot.xz/max(length(foot.xz),1.f);
    const float2 uv=corners[id];const float aside=(uv.x*2.f-1.f)*plant.frame.x*here.scale;
    PlantOut o;
    o.position=view.toScreen*float4(foot+float3(toward.y*aside,here.scale*mix(plant.frame.y,plant.frame.z,uv.y),-toward.x*aside),1.f);
    o.uv=uv;o.normal=float3(toward.x,0.f,toward.y);o.open=plant.frame.w>0.f?-1.f:1.f;          // below nothing: a person
    o.viewDepth=o.position.w;
    o.tint=float2(here.light,here.warm);o.share=here.share;
    const float side=(atan2(toward.y,toward.x)-here.turn)*1.27323954f;
    o.side=plant.frame.w>0.f?fmod(here.turn,16.f):side-8.f*floor(side/8.f);
    return o;
}
fragment float4 rallyFarPlantFragment(PlantOut v [[stage_in]],constant View &view [[buffer(1)]],
                                      texture2d<float> sides [[texture(0)]],sampler picture [[sampler(0)]]) {
    // Four sides beside each other in two rows. The two next to the eye's mix.
    const float2 cell=float2(.25f,.5f);const float rim=1.f/128.f;
    const float2 turned=float2(v.side<8.f?v.uv.x:1.f-v.uv.x,v.uv.y);
    const float2 at=clamp(turned,rim,1.f-rim),across=dfdx(turned)*cell,down=dfdy(turned)*cell,size=float2(sides.get_width(),sides.get_height());
    const uint one=uint(v.side)&7u,two=(one+1u)&7u;
    const float4 a=sides.sample(picture,(float2(one&3u,one>>2)+at)*cell,gradient2d(across,down)),
                 b=sides.sample(picture,(float2(two&3u,two>>2)+at)*cell,gradient2d(across,down));
    const float4 color=mix(a,b,saturate((fract(v.side)-.3f)/.4f));
    if(plantOrder(v.position)<=v.share || !plantThere(color.a,across*size,down*size)){discard_fragment();return 0.f;}
    const float2 out=float2(v.uv.x*2.f-1.f,1.f-2.f*v.uv.y),toward=v.normal.xz;
    if(v.open<0.f)return float4(personColor(color.rgb,out,toward,v,view),1.f);
    // Round like the crown in it.
    const float front=sqrt(max(.08f,1.f-dot(out,out)));
    v.normal=float3(toward.y*out.x+toward.x*front,out.y+.35f,-toward.x*out.x+toward.y*front);
    return float4(plantColor(color.rgb,v,view),1.f);
}
// What a person takes from the light on the ground: a dark spot around the feet, and
// behind them, away from the sun, a soft shade as long as the sun is low.
// How much the ground below a person rises to the east and to the south: two numbers from
// 0 to 63, with 31 for level ground and a slope of one fiftieth for each step.
static float2 personGround(float turn) {
    const float2 steps=floor(float2(turn/16.f,turn/1024.f));
    return turn<16.f?float2(0.f):(float2(fmod(steps.x,64.f),steps.y)-31.f)*.02f;
}
struct ShadeOut { float4 position [[position]];float2 at;float length [[flat]],much [[flat]],sunny [[flat]]; };
vertex ShadeOut rallyPersonShadeVertex(uint id [[vertex_id]],uint number [[instance_id]],constant View &view [[buffer(1)]],const device PlantPlace *places [[buffer(2)]]) {
    const float2 corners[6]={float2(-1,0),float2(1,0),float2(1,1),float2(-1,0),float2(1,1),float2(-1,1)};
    const device PlantPlace &here=places[number];
    const float3 sun=view.conditions.sun.xyz;const float flat=max(length(sun.xz),.001f);
    const float2 away=-sun.xz/flat;const float metre=426.f;
    ShadeOut o;
    o.sunny=saturate((here.light-.70f)*4.f)*(1.f-everywhere(view.conditions));
    o.length=clamp(1.15f*flat/max(sun.y,.2f),.5f,1.9f);
    const float2 c=corners[id];
    o.at=float2(c.x*.62f,mix(-.55f,o.length+.35f,c.y));
    float3 from=float3(here.foot)-view.eye.xyz;
    const float2 aside=metre*(away*o.at.y+float2(-away.y,away.x)*o.at.x);
    from+=float3(aside.x,dot(aside,personGround(here.turn))+.04f*metre,aside.y);
    const float far=length(from);from*=1.f-min(34.f/max(far,1.f),.02f);         // a little closer to the eye than the ground
    o.position=view.toScreen*float4(from,1.f);
    o.much=saturate((metre*75.f-far)/(metre*25.f));
    return o;
}
fragment float4 rallyPersonShadeFragment(ShadeOut v [[stage_in]]) {
    const float2 feet=v.at/float2(.34f,.24f);
    const float spot=exp(-dot(feet,feet)),wide=.17f+.06f*saturate(v.at.y/v.length);
    const float body=exp(-(v.at.x*v.at.x)/(wide*wide))*smoothstep(-.12f,.10f,v.at.y)*(1.f-smoothstep(.72f*v.length,v.length+.25f,v.at.y));
    const float a=saturate(.50f*spot+.46f*v.sunny*body)*v.much;
    return float4(float3(.035f,.045f,.07f)*a,a);
}

// A private pack brings a cutout as two pictures: its colors, which go on below
// the see-through parts, and its outline.
kernel void rallyCutout(texture2d<float> colors [[texture(0)]],texture2d<float> outline [[texture(1)]],
        texture2d<float, access::write> output [[texture(2)]],uint2 gid [[thread_position_in_grid]]) {
    if(gid.x<output.get_width() && gid.y<output.get_height())
        output.write(float4(colors.read(gid).rgb,outline.read(gid).r),gid);
}

// Finer pictures for a course. The numbers of the roles are those of PictureRoles.inc.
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
    if(role==25){
        // The modulate-2x intensity of the original headlights. The
        // source's half-gray neutral must stay neutral.
        float2 stepUV=1.f/float2(base.get_width(),base.get_height());
        float4 blur=0.f;
        for(int i=-2;i<=2;++i)for(int j=-2;j<=2;++j){
            float w=float((3-abs(i))*(3-abs(j)))/81.f;
            blur+=base.sample(atlas,uv+stepUV*float2(i,j),level(0.f))*w;
        }
        float3 lamp=mix(original.rgb,blur.rgb,.77f);
        float strength=smoothstep(.56f,.88f,luminanceChina(lamp));
        float3 warm=float3(.010f,.001f,-.016f)*strength;
        output.write(float4(mix(color,lamp+warm,weight),original.a),gid);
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

// ---- the menus -------------------------------------------------------------
// The painting of a course fills the screen behind them. It has fewer pixels
// than the screen, so it is enlarged with a cubic spline, and the page above it
// gets its contrast from a shade at the left, the top and the bottom.
struct MenuPainting { float4 part,look; };
struct MenuBackdrop { float4 view;MenuPainting now,before; };
static float3 menuSpline(texture2d<float> art,sampler wrap,float2 uv) {
    const float2 size=float2(art.get_width(),art.get_height());
    const float2 p=uv*size-.5f,f=fract(p),base=floor(p);
    const float2 w0=(1.f-f)*(1.f-f)*(1.f-f)/6.f,w1=(4.f-6.f*f*f+3.f*f*f*f)/6.f,w3=f*f*f/6.f,w2=1.f-w0-w1-w3;
    const float2 a=w0+w1,b=w2+w3,lo=(base-.5f+w1/a)/size,hi=(base+1.5f+w3/b)/size;
    return a.y*(a.x*art.sample(wrap,lo,level(0)).rgb+b.x*art.sample(wrap,float2(hi.x,lo.y),level(0)).rgb)
          +b.y*(a.x*art.sample(wrap,float2(lo.x,hi.y),level(0)).rgb+b.x*art.sample(wrap,hi,level(0)).rgb);
}
static float3 menuPainting(texture2d<float> art,sampler wrap,constant MenuPainting &p,float2 at,float aspect) {
    if(p.look.z<=0.f)return float3(.045f,.053f,.069f);
    // The screen shows most of the painting and moves slowly from one side to
    // the other. It never reaches the edges, which do not fit each other.
    const float2 share=.93f*float2(min(1.f,aspect/p.part.z),min(1.f,p.part.z/aspect));
    const float2 uv=float2(.5f+(at.x-.5f)*share.x+.48f*(1.f-share.x)*p.look.y,p.part.x+p.part.y*((1.f-share.y)*p.part.w+at.y*share.y));
    const float light=p.look.x*(.62f+.38f*smoothstep(0.f,.55f,at.x))*(.70f+.30f*(1.f-smoothstep(.62f,1.02f,at.y)))*(.86f+.14f*smoothstep(-.05f,.35f,at.y));
    return menuSpline(art,wrap,uv)*light;
}
fragment float4 menuBackdropFragment(QuadOut v [[stage_in]],constant MenuBackdrop &u [[buffer(0)]],
                                     texture2d<float> now [[texture(0)]],texture2d<float> before [[texture(1)]],sampler wrap [[sampler(0)]]) {
    float3 color=menuPainting(now,wrap,u.now,v.uv,u.view.x);
    if(u.view.y<1.f)color=mix(menuPainting(before,wrap,u.before,v.uv,u.view.x),color,smoothstep(0.f,1.f,u.view.y));
    // Half a step of noise, or the shades would show bands.
    color+=(fract(52.9829189f*fract(dot(v.position.xy,float2(.06711056f,.00583715f))))-.5f)/255.f;
    return float4(color,1.f);
}
float edgeLuma(float3 rgb){return dot(rgb,float3(.25f,.62f,.13f));}
// ---- the last step of a view: soft edges, without a history and without
// drawing anything twice. Each pixel looks along the edge that runs through it,
// stays within the range of its neighbours, and leaves gravel alone. The view
// can be a part of its texture, up to last. It is then brought to its full size
// here, a little sharpened.
static float3 rallySmooth(texture2d<float> tex,float2 uv,float row,constant float4 *options) {
    const float night=options[0].x,divider=options[0].y,sharp=options[0].w;
    const float2 last=options[1].xy;
    constexpr sampler aa(filter::linear,coord::normalized,address::clamp_to_edge);
    const float2 one=1.f/float2(tex.get_width(),tex.get_height()),p=min(uv,last);
    const float3 center=tex.sample(aa,p,level(0.f)).rgb;
    // The farthest look goes two and a half pixels, never into the other player's half.
    if(divider>0.f && abs(row-divider)<options[0].z)return center;
    const float3 nw=tex.sample(aa,p-one,level(0.f)).rgb;
    const float3 se=tex.sample(aa,min(p+one,last),level(0.f)).rgb;
    const float3 ne=tex.sample(aa,min(p+float2(one.x,-one.y),last),level(0.f)).rgb;
    const float3 sw=tex.sample(aa,min(p+float2(-one.x,one.y),last),level(0.f)).rgb;
    const float4 lum=float4(edgeLuma(nw),edgeLuma(ne),edgeLuma(sw),edgeLuma(se));
    const float mean=edgeLuma(center);
    const float low=min(mean,min(min(lum.x,lum.y),min(lum.z,lum.w))),high=max(mean,max(max(lum.x,lum.y),max(lum.z,lum.w)));
    const float range=high-low;
    float3 rgb=center;
    if(range>max(.065f,.16f*high)){
        float2 along=float2(lum.z+lum.w-lum.x-lum.y,lum.x+lum.z-lum.y-lum.w);
        along=clamp(along/(min(abs(along.x),abs(along.y))+.09f),-5.f,5.f)*one;
        const float3 near=.5f*(tex.sample(aa,min(p-along*.167f,last),level(0.f)).rgb+tex.sample(aa,min(p+along*.167f,last),level(0.f)).rgb);
        const float3 far=.5f*near+.25f*(tex.sample(aa,min(p-along*.5f,last),level(0.f)).rgb+tex.sample(aa,min(p+along*.5f,last),level(0.f)).rgb);
        const float luma=edgeLuma(far);
        rgb=mix(center,(luma<low || luma>high)?near:far,.86f*smoothstep(.065f,.24f,range));
    }
    if(sharp>0.f){
        const float3 crisp=rgb+sharp*(rgb-.25f*(nw+ne+sw+se));
        rgb=clamp(crisp,min(center,min(min(nw,ne),min(sw,se))),max(center,max(max(nw,ne),max(sw,se))));
    }
    if(night>0.f){
        // A short halo around bright lights, only where it is dark beside them.
        const float amount=smoothstep(.72f,.98f,high)*(1.f-smoothstep(.20f,.69f,mean));
        rgb+=max(max(nw,se),max(ne,sw))*(.047f*night*amount);
    }
    return rgb;
}
fragment float4 rallyResolve(QuadOut v [[stage_in]],texture2d<float> tex [[texture(0)]],constant float4 *options [[buffer(0)]]) {
    return float4(rallySmooth(tex,v.uv,v.position.y,options),1.f);
}
// The same as a window in a page, with round corners.
struct MenuWindow { float4 rect,round; };       // in pixels; the radius of the corners
fragment float4 menuWindowFragment(QuadOut v [[stage_in]],texture2d<float> tex [[texture(0)]],constant float4 *options [[buffer(0)]],
                                   constant MenuWindow &window [[buffer(1)]]) {
    const float2 middle=.5f*window.rect.zw,q=abs(v.position.xy-window.rect.xy-middle)-middle+window.round.x;
    const float cover=saturate(.5f-(length(max(q,0.f))+min(max(q.x,q.y),0.f)-window.round.x));
    return float4(rallySmooth(tex,v.uv,v.position.y,options)*cover,cover);
}
