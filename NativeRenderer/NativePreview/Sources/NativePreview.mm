#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAMetalDisplayLink.h>
#include <simd/simd.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <deque>
#include <memory>
#include <map>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include <set>
#include <tuple>
#include <atomic>
#include <unistd.h>

using simd::float2; using simd::float3; using simd::float4; using simd::float4x4;
#include "Conditions.inc"
#include "FrameMetrics.hpp"
#include "S1Palette.hpp"
#include "SpareGraphics.inc"
#include "RaceHud.hpp"
#include "MenuHud.hpp"
#include "RallyShape.hpp"
#include "RallyGround.hpp"
#include "Playback.hpp"
#include "SceneScale.hpp"
#include "LiveChannel.inc"
struct Vertex { float x,y,z,u,v,r,g,b,a; };
static_assert(sizeof(Vertex)==36, "Scene vertex layout must remain 36 bytes");
struct Uniforms { float4x4 matrix; float4 eye; float4 options; float4x4 model; float4x4 reflectionWorldToView; float4 reflectionScroll; ConditionsUniforms conditions; };
struct LocalPart {
    float3 position;
    simd::quatf rotation;
    bool wheel=false;
    float spinRate=0; // signed radians per unit of forward travel
};
struct IndependentWheel {
    LocalPart chassis,axle;
};
struct Pose {
    uint32_t model;
    float3 position;
    simd::quatf rotation;
    float2 reflectionScroll={0,0};
    uint32_t reflectionPhase=0;
    int32_t animation=-1;
    std::map<int,LocalPart> parts={};
    bool billboard=false;
    float3 angles={0,0,0};
    std::optional<IndependentWheel> wheel={};
};
struct CarInstance { std::string id; Pose captured; bool effect=false; };
#include "ChinaMaterials.inc"
enum class BlendMode { Opaque, Alpha, Modulate2x, SourceColor, Additive, Multiply };
struct Batch { uint32_t first,count; NSInteger texture; float alphaTest; bool blend=false; NSInteger instance=-1; float3 center={0,0,0};bool s1Reflection=false;std::vector<NSInteger> reflectionTextures={};bool doubleSided=false;BlendMode blendMode=BlendMode::Opaque;
    int partSlot=-1;
    int treadFace=-1;
    float treadWidth=0;
    float decalBias=0;
    float layerBias=0;
    NSInteger glassEnvironment=-1;
    bool combinedGlass=false;
    bool overReflection=false; // paint of a window that has its own reflection layer
    bool ground=false;
    bool gear=false; // wheels and what carries them, which Rally paints before the body
    bool groundDetail=false;
    int grain=-1; // Rally's HD walls and grounds, see RallySurfaces.inc
    ChinaRole rallyEffect=ChinaRole::None;
    bool grandstand=false;
    int32_t animation=-1;
    std::vector<float4x4> placements={};
    std::vector<NSInteger> animationTextures={};
};
// The original smoke, dust and impact sprites represent a volume around
// the wheel. Test the front of that volume, keeping the billboard itself
// in the original position. Never change depth policy for the whole pass.
static float particleDepthBias(NSString *effect, BlendMode mode, float3 extent) {
    // One sprite width covers the captured tyre plumes. Cap the bias at
    // the largest observed width so distant occluders still reject them.
    if ([effect isEqual:@"smoke"] && mode == BlendMode::Alpha)
        return std::clamp(std::max(extent.x,extent.y), 0.f, 600.f);
    return 0;
}

// The small aztri / az1tri chips use the same pool as surface marks.
// Retain the normal surface offset for shadows and larger road geometry.
static float decalDepthBias(NSString *effect, BlendMode mode, float3 extent) {
    if ([effect isEqual:@"mark"] && mode == BlendMode::Opaque && simd_reduce_max(extent) <= 32)
        return 384.f;
    return [effect isEqual:@"mark"] || [effect isEqual:@"shadow"] ? 16.f : 0.f;
}

// S1 also uses the name "fai" on scenery. Only a car with spinning
// wheel parts has the black panels that back the wheel openings.
static NSSet<NSString *> *s1WheelWellIDs(NSDictionary *scene) {
    NSMutableSet *models=[NSMutableSet set];
    NSMutableSet *panels=[NSMutableSet set];
    for (NSDictionary *part in scene[@"dynamic_instances"])
        if ([part[@"wheel"] isEqual:@YES] && [part[@"model"] isKindOfClass:NSNumber.class])
            [models addObject:part[@"model"]];
    NSArray *parts=scene[@"instances"];
    if (![parts isKindOfClass:NSArray.class]) return panels;
    for (NSDictionary *part in parts)
        if ([part isKindOfClass:NSDictionary.class] && [part[@"part_names"] isEqual:@[@"fai"]] &&
            [models containsObject:part[@"model"]] && [part[@"id"] isKindOfClass:NSString.class])
            [panels addObject:part[@"id"]];
    return panels;
}

// S1 source material offsets survive texture deduplication and the switch
// to the night bank. Only these opaque crowd atlases lose their fine rows
// when the steep banking selects a blurred mip level.
static bool isGrandstand(NSDictionary *batch) {
    if ([batch[@"source_material_type"] intValue] != 0x10) return false;
    int offset = [batch[@"source_material_offset"] intValue];
    switch ([batch[@"source_track"] intValue]) {
        case 1: case 4: return offset == 1312;
        case 2: return offset == 848;
        case 3: return offset == 1936;
        case 6: return offset == 432;
        default: return false;
    }
}

// Original 3dfx cars draw a translucent tint over coincident environment
// triangles. Different triangulations can put one side of a pane just
// behind its reflection. Offset the tint in clip depth only, and keep it
// in the sorted transparency pass so other solid surfaces still occlude it.
// The two layers can lie 30 units apart along a flat line of sight, and a
// hatch window is a part of its own. drawBatch therefore keeps the original
// order wherever the reflection of the same car is the surface in front.
static void separateWindowTint(std::vector<Batch> &batches) {
    std::set<NSInteger> reflective;
    for (const auto &b : batches)
        if (b.instance >= 0 && b.partSlot >= 0 && b.s1Reflection && !b.combinedGlass)
            reflective.insert(b.instance);
    for (auto &b : batches)
        if (b.blendMode == BlendMode::Alpha && !b.decalBias && !b.layerBias &&
            b.partSlot >= 0 && reflective.count(b.instance)) {
            b.layerBias = .5f;
            b.overReflection = true;
        }
}

// Rally never had a depth buffer. It painted each car over the road, first its
// wheels, then the body over them, and the paint of a window over its
// reflection. The models rely on that order: tires stand up to 50 units deep in
// the road and stick out of the wheel arches. The stencil keeps which surface is
// in front of a pixel, so that depth decides everything else.
enum : uint32_t {
    GroundSurface=0,
    SceneSurface=0x20,       // walls, trees, effects: always hide a car behind them
    CarSurface=0x40,         // the lower bits name the car, but only for its body
    SunkSurface=0x80,        // ground that a car standing in it has to cover
    ReflectiveSurface=0x10,
    SurfaceKind=0x60, SurfaceOwner=0x1f
};
static bool paintedCar(const Batch &b) {return b.instance>=0 && b.instance<8 && b.partSlot>=0;}
static bool runningGear(id name) {
    static NSSet *names=[NSSet setWithObjects:@"fai",@"fli",@"fri",@"rli",@"rri",@"flx",@"frx",@"blx",@"brx",nil];
    return [names containsObject:name];
}
static uint32_t surfaceOwner(const Batch &b) {return (b.s1Reflection||b.overReflection?ReflectiveSurface:0u)|uint32_t(b.instance+1);}
static uint32_t surfaceMark(const Batch &b) {
    if(paintedCar(b))return CarSurface|surfaceOwner(b);
    return b.ground?GroundSurface:SceneSurface;
}

#include "RallyGlass.inc"

struct Projection { float width=640,height=480,fx=256,fy=307.2f,cx=319,cy=312,nearZ=128; };
struct ViewCamera {
    bool valid=false;
    float3 eye={0,0,0};
    simd::float3x3 rotation=matrix_identity_float3x3;
    Projection projection;
};
using AnimationClock=std::optional<uint16_t>;
// Each picture looks at the last few states of the game. They share their cars
// instead of copying them. Whoever changes some gets a set of their own.
class Actors {
    using Map=std::map<std::string,Pose>;
    std::shared_ptr<Map> cars;
    const Map &seen()const{static const Map none;return cars?*cars:none;}
    Map &own(){
        if(!cars)cars=std::make_shared<Map>();
        else if(cars.use_count()>1)cars=std::make_shared<Map>(*cars);
        return *cars;
    }
public:
    Actors()=default;
    Actors(std::initializer_list<Map::value_type> items):cars(std::make_shared<Map>(items)){}
    Map::const_iterator begin()const{return seen().begin();}
    Map::const_iterator end()const{return seen().end();}
    Map::iterator begin(){return own().begin();}
    Map::iterator end(){return own().end();}
    Map::const_iterator find(const std::string &id)const{return seen().find(id);}
    Map::iterator find(const std::string &id){return own().find(id);}
    const Pose &at(const std::string &id)const{return seen().at(id);}
    Pose &at(const std::string &id){return own().at(id);}
    Pose &operator[](const std::string &id){return own()[id];}
    size_t count(const std::string &id)const{return seen().count(id);}
    size_t size()const{return seen().size();}
    bool empty()const{return seen().empty();}
    void clear(){cars=nullptr;}
    template<class... A> auto emplace(A &&...item){return own().emplace(std::forward<A>(item)...);}
};
struct CameraSample { double t; float3 eye; simd::float3x3 rotation; Actors cars; AnimationClock animationClock={}; ViewCamera rear={}; double gameClock=-1; };
struct HudRect {float x,y,width,height;std::string anchor;};
struct HudLayer { HudRect rect;NSString *path=nil,*format=nil;NSUInteger stride=0; };
static bool sameHudLayout(const std::vector<HudLayer> &a,const std::vector<HudLayer> &b) {
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i) {
        const auto &x=a[i],&y=b[i];
        if(x.stride!=y.stride||![x.path isEqual:y.path]||x.rect.anchor!=y.rect.anchor||
           x.rect.x!=y.rect.x||x.rect.y!=y.rect.y||x.rect.width!=y.rect.width||x.rect.height!=y.rect.height)return false;
    }
    return true;
}
struct NightAssets {
    bool known=false,available=false,originalNight=false,fogEnabled=true;
    std::string worldScene,carsScene,reason;
    NSString *skyPath=nil;std::string skyKind="rally";
    bool hasSky=false,skyEnabled=false;float3 skyGround={0,0,0},skyFlat={0,0,0};
    float skyCenterY=260,skyViewLastY=400,fogNear=6000,fogFar=35000;
};
struct FogAssets {
    bool known=false,available=false,originalFog=false;
    std::string worldScene,carsScene,reason;
    float3 color={184.f/255,184.f/255,184.f/255},flat={184.f/255,188.f/255,184.f/255};
    std::array<uint8_t,64> table=Conditions::originalFogTable();
    float wScale=1,farDistance=25000;
};
enum class RaceGame { Screamer, Screamer2, Rally };
enum class RaceUpdate { Complete, CameraPending, DisplayPending, Expired };
struct RaceCameraSample {
    std::string session, scene;
    double captured=0;
    int view=-1;

    RaceGame game=RaceGame::Screamer2;
    RaceUpdate update=RaceUpdate::Complete;

    bool matches(const RaceCameraSample &next) const {
        return !session.empty() && !scene.empty() && view>=0 && captured>0 &&
               next.session==session && next.scene==scene && next.view==view && next.game==game;
    }

    // A missed camera wait on a responsive feed gets 100 ms past the cutoff.
    bool canHold(const RaceCameraSample &next,double poseAge,double publicationAge,bool holding=false) const {
        if(!matches(next)||game==RaceGame::Screamer||next.update==RaceUpdate::Expired||publicationAge>=.150)
            return false;
        // A fresh camera may precede its display pair. Only extend an existing
        // Rally hold and keep the deadline anchored to the last drawn pose.
        if(next.update==RaceUpdate::DisplayPending){
            if(!holding||game!=RaceGame::Rally||next.captured<=captured||poseAge>=.150)return false;
        }else if(next.captured!=captured)return false;
        const double age=poseAge+(next.captured-captured);
        return age>=.150 && age<.250;
    }
};

// A starved publisher can miss multiple camera AND display updates. Distinguish
// this from a paused game, where the bridge keeps publishing on schedule.
// All times are on the producer's monotonic clock.
struct RaceFeedGap {
    static constexpr double late=.075, silenceLimit=.5, recoveryLimit=.250, ageLimit=2.;
    double lastPublication=0, lastDelay=0;
    bool active=false;

    bool hold(const RaceCameraSample &shown,const RaceCameraSample &next,
              double published,double now) {
        const double age=now-shown.captured;
        if(!shown.matches(next) || next.captured<shown.captured || published<next.captured ||
           published<lastPublication || now<published || now-published>=silenceLimit || age>=ageLimit)
            return false;
        // Never delay a usable camera. Only an existing hold may wait for
        // the matching dashboard on the first fresh pose after starvation.
        if(next.update==RaceUpdate::DisplayPending){
            if(!active || next.captured<=shown.captured)return false;
        }else if(now-next.captured<.150)return false;
        // A sequence of fresh timeout notifications cannot start a hold.
        // Once started, tolerate intermittent progress while the backlog clears.
        if(!active && now-published<late)return false;
        if(now-published>=late || published-lastPublication>=late)lastDelay=now;
        lastPublication=published;
        if(now-lastDelay>=recoveryLimit)return false;
        active=true;
        return true;
    }
};
struct LiveFrame {
    uint64_t seq=0; double sampleAt=0,publishedAt=0,period=.03;
    std::string epoch,mode,status,worldScene,carsScene,assetsEpoch,rendererNotice;
    CameraSample pose{};Projection projection;bool hasCamera=false;float originalDrawDistance=0;
    NSString *framePath=nil,*frameFormat=nil;NSUInteger frameWidth=0,frameHeight=0,frameStride=0;
    uint64_t frameSequence=0;
    bool hudComplete=false,hudPrimaryValidated=false;std::vector<HudRect> hud;
    std::vector<HudLayer> hudLayers;uint64_t hudSequence=0;
    // Only while the bridge leaves the original overlay out for the app's own.
    // Two views where two share the screen, each with the car it looks out for.
    std::vector<RaceHud::Values> raceHuds;std::array<std::string,2> raceLeaders;
    double gameClock=-1;            // seconds of the race, below zero without one
    bool originalHidden=false;      // the original draws nothing, and its last picture is an old one
    std::optional<MenuHud::Values> menu;    // a page that the app draws instead of the original one
    NSString *skyPath=nil;std::string skyKind="rally";float skyCenterY=260,skyViewLastY=400;bool skyEnabled=false;float3 skyGround={0,0,0},skyFlat={0,0,0};
    bool hasSky=false,cullBackFaces=false,diagnosticCapture=false;std::set<std::string> hiddenInstanceIds;
    std::set<std::string> rearHidden;
    int cameraMode=-1, screamerHudMode=-1;
    bool screamer2=false,rally=false;
    // The second camera slot is either a mirror or player two, never both.
    bool split=false;
    int secondMode=-1;
    RaceCameraSample raceSample;
    NightAssets night;
    FogAssets fog;
};
struct FramebufferUniforms { float4 destination;float4 source; };

static CGSize synchronizeGameDrawable(MTKView *view) {
    // CAMetalDisplayLink bypasses MTKView's lazy currentDrawable updates.
    // Keep the actual layer in sync, including after fullscreen/backing changes.
    CGSize size=[view convertRectToBacking:view.bounds].size;
    if(!std::isfinite(size.width)||!std::isfinite(size.height)||size.width<=0||size.height<=0)return CGSizeZero;
    size.width=std::max(1.0,round(size.width));size.height=std::max(1.0,round(size.height));
    view.autoResizeDrawable=NO;
    if(!CGSizeEqualToSize(view.drawableSize,size))view.drawableSize=size;
    if([view.layer isKindOfClass:CAMetalLayer.class]){
        CAMetalLayer *layer=(CAMetalLayer *)view.layer;
        if(!CGSizeEqualToSize(layer.drawableSize,size))layer.drawableSize=size;
    }
    return size;
}


static double nowSeconds() { return CACurrentMediaTime(); }
// "stage" is a car on show in a menu.
static bool nativeMode(const std::string &mode) { return mode=="race"||mode=="attract"||mode=="stage"; }
static NSString *applicationTitle() {
    id title=NSBundle.mainBundle.infoDictionary[@"CFBundleDisplayName"];
    return [title isKindOfClass:NSString.class]&&[title length] ? title : @"Screamer Metal";
}
// The app speaks two languages. The start window can choose one with --language.
static NSString *say(NSString *english,NSString *german) {return RaceHud::german?german:english;}
static float3 vector3(NSArray *a) {
    if (![a isKindOfClass:NSArray.class] || a.count!=3) throw std::runtime_error("Expected three coordinates");
    for(id value in a)if(![value isKindOfClass:NSNumber.class])throw std::runtime_error("Coordinates must be numeric");
    float3 v={(float)[a[0] doubleValue],(float)[a[1] doubleValue],(float)[a[2] doubleValue]};
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) throw std::runtime_error("Non-finite coordinate");
    return v;
}
static int32_t integerField(id value,int32_t minimum=INT32_MIN,int32_t maximum=INT32_MAX) {
    if(![value isKindOfClass:NSNumber.class])throw std::runtime_error("Missing animation value");
    double v=[value doubleValue];
    if(!std::isfinite(v)||floor(v)!=v||v<minimum||v>maximum)throw std::runtime_error("Invalid animation value");
    return (int32_t)v;
}
static simd::quatf objectOrientation(NSDictionary *j) {
    NSArray *values=j[@"rotation"];
    if(![values isKindOfClass:NSArray.class]||values.count!=9)throw std::runtime_error("Car rotation requires nine numbers");
    simd::float3x3 rotation;
    for(int col=0;col<3;col++)for(int row=0;row<3;row++){
        id value=values[row*3+col];if(![value isKindOfClass:NSNumber.class]||!std::isfinite([value floatValue]))throw std::runtime_error("Invalid car rotation value");
        rotation.columns[col][row]=[value floatValue];
    }
    auto identity=simd_transpose(rotation)*rotation;float error=0;
    for(int col=0;col<3;col++)for(int row=0;row<3;row++)error=std::max(error,fabsf(identity.columns[col][row]-(row==col?1.f:0.f)));
    if(error>.01f||fabsf(simd_determinant(rotation)-1)>.01f)throw std::runtime_error("Car rotation must be proper and orthogonal");
    return simd_normalize(simd_quaternion(rotation));
}
static Pose poseFromJSON(NSDictionary *j) {
    if(![j isKindOfClass:NSDictionary.class] || ![j[@"model"] isKindOfClass:NSNumber.class])throw std::runtime_error("Invalid car pose/model");
    double model=[j[@"model"] doubleValue];
    if(!std::isfinite(model)||model<0||model>4095||floor(model)!=model)throw std::runtime_error("Invalid car model index");
    float2 scroll={0,0};id scrollValues=j[@"reflection_scroll"];
    if(scrollValues){
        if(![scrollValues isKindOfClass:NSArray.class]||[scrollValues count]!=2)throw std::runtime_error("Invalid reflection scroll");
        for(int n=0;n<2;n++){id v=scrollValues[n];if(![v isKindOfClass:NSNumber.class]||!std::isfinite([v floatValue])||[v floatValue]<0||[v floatValue]>=1)throw std::runtime_error("Reflection scroll exceeds source range");scroll[n]=[v floatValue];}
    }
    uint32_t phase=0;id phaseValue=j[@"reflection_phase"];
    if(phaseValue){double value=[phaseValue isKindOfClass:NSNumber.class]?[phaseValue doubleValue]:-1;
        if(!std::isfinite(value)||value<0||value>65535||floor(value)!=value)throw std::runtime_error("Invalid original reflection phase");phase=(uint32_t)value;}
    Pose pose{(uint32_t)model,vector3(j[@"position"]),objectOrientation(j),scroll,phase};
    if(NSDictionary *root=j[@"wheel_root"]){
        if(![root isKindOfClass:NSDictionary.class]||![j[@"wheel"] isEqual:@YES])
            throw std::runtime_error("Invalid independent wheel chassis");
        LocalPart chassis{vector3(root[@"position"]),objectOrientation(root)};
        auto inverse=simd_conjugate(chassis.rotation);
        pose.wheel=IndependentWheel{chassis,{simd_act(inverse,pose.position-chassis.position),
                                            simd_mul(inverse,pose.rotation),true}};
    }
    if(j[@"billboard_angles"]){
        pose.angles=vector3(j[@"billboard_angles"]);
        for(int k=0;k<3;k++)if(pose.angles[k]<0||pose.angles[k]>2047||floorf(pose.angles[k])!=pose.angles[k])
            throw std::runtime_error("Invalid original billboard angle");
        pose.billboard=true;
    }
    if(j[@"animation"])pose.animation=integerField(j[@"animation"]);
    NSArray *parts=j[@"parts"]?:@[];
    if(![parts isKindOfClass:NSArray.class]||parts.count>65)throw std::runtime_error("Invalid car part table");
    for(NSDictionary *p in parts){
        if(![p isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid car part");
        int slot=integerField(p[@"slot"],0,64);
        LocalPart part{vector3(p[@"position"]),objectOrientation(p),[p[@"wheel"] boolValue] != NO};
        if(!pose.parts.emplace(slot,part).second)throw std::runtime_error("Duplicate part slot");
    }
    return pose;
}
#include "Motion.inc"
static float4x4 poseMatrix(const Pose &a,const Pose &b,float alpha) {
    if(a.wheel&&b.wheel&&alpha>0&&alpha!=1){
        const auto &from=*a.wheel,&to=*b.wheel;
        return partMatrix(from.chassis,to.chassis,alpha,0)*
               partMatrix(from.axle,to.axle,alpha,forwardTravel(from.chassis,to.chassis));
    }
    auto rotation=simd_slerp(a.rotation,b.rotation,std::max(alpha,0.f));
    float4x4 matrix=simd_matrix4x4(rotation);float3 p=simd_mix(a.position,b.position,alpha);
    matrix.columns[3]=(float4){p.x,p.y,p.z,1};return matrix;
}
static NSDictionary *jsonFile(NSString *path,NSData *__strong *previous=nullptr) {
    NSDictionary *attributes=[NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if(!attributes||[attributes fileSize]>64*1024*1024)throw std::runtime_error("Missing or oversized JSON input");
    NSError *e=nil; NSData *d=[NSData dataWithContentsOfFile:path options:0 error:&e];
    // The live reader polls at 100 Hz, often seeing the same atomic file.
    // Compare the bytes before parsing any JSON or building actor maps.
    if(previous && [d isEqualToData:*previous])return nil;
    id j=d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:&e] : nil;
    if (![j isKindOfClass:NSDictionary.class]) throw std::runtime_error([[NSString stringWithFormat:@"Cannot read JSON %@: %@",path,e.localizedDescription] UTF8String]);
    if(previous)*previous=d;
    return j;
}
static NSString *assetPath(NSString *base, NSString *relative) {
    if (![relative isKindOfClass:NSString.class] || relative.isAbsolutePath || [relative.pathComponents containsObject:@".."])
        throw std::runtime_error("Scene assets must use safe relative paths");
    return [base stringByAppendingPathComponent:relative];
}
static BlendMode blendModeFromJSON(NSDictionary *batch) {
    if(![batch[@"blend"] boolValue])return BlendMode::Opaque;
    id mode=batch[@"blend_mode"];
    if(!mode)return BlendMode::Alpha; // Earlier source-alpha scene exports.
    if([mode isEqual:@"alpha"])return BlendMode::Alpha;
    if([mode isEqual:@"modulate2x"])return BlendMode::Modulate2x;
    if([mode isEqual:@"source_color"])return BlendMode::SourceColor;
    if([mode isEqual:@"additive"])return BlendMode::Additive;
    if([mode isEqual:@"multiply"])return BlendMode::Multiply;
    throw std::runtime_error("Unknown original material blend equation");
}
static void configureBlend(MTLRenderPipelineColorAttachmentDescriptor *attachment,BlendMode mode) {
    attachment.blendingEnabled=mode!=BlendMode::Opaque;
    attachment.rgbBlendOperation=MTLBlendOperationAdd;attachment.alphaBlendOperation=MTLBlendOperationAdd;
    attachment.sourceAlphaBlendFactor=MTLBlendFactorOne;
    attachment.destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
    switch(mode){
        case BlendMode::Modulate2x:attachment.sourceRGBBlendFactor=MTLBlendFactorDestinationColor;attachment.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        case BlendMode::SourceColor:attachment.sourceRGBBlendFactor=MTLBlendFactorOne;attachment.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        case BlendMode::Additive:attachment.sourceRGBBlendFactor=MTLBlendFactorOne;attachment.destinationRGBBlendFactor=MTLBlendFactorOne;break;
        case BlendMode::Multiply:attachment.sourceRGBBlendFactor=MTLBlendFactorZero;attachment.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        default:attachment.sourceRGBBlendFactor=MTLBlendFactorSourceAlpha;attachment.destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;break;
    }
}
// Intel and AMD GPUs cannot allocate textures in shared storage. Metal keeps
// both copies of a managed texture current for replaceRegion uploads.
static MTLStorageMode uploadStorage(id<MTLDevice> device) {
    return [device supportsFamily:MTLGPUFamilyApple1]?MTLStorageModeShared:MTLStorageModeManaged;
}
// A managed copy also spares a discrete GPU from fetching meshes over PCIe.
static MTLResourceOptions meshStorage(id<MTLDevice> device) {
    return [device supportsFamily:MTLGPUFamilyApple1]?MTLResourceStorageModeShared:MTLResourceStorageModeManaged;
}
static id<MTLTexture> loadSceneTexture(id metadata,NSString *base,id<MTLDevice> device,MTKTextureLoader *loader) {
    // PNG loaders may premultiply RGB. Original light masks require their
    // straight source color for alpha and destination-color blend equations.
    if([metadata isKindOfClass:NSDictionary.class]&&metadata[@"rgba_file"]){
        NSUInteger width=[metadata[@"width"] unsignedIntegerValue],height=[metadata[@"height"] unsignedIntegerValue];
        NSData *rgba=[NSData dataWithContentsOfFile:assetPath(base,metadata[@"rgba_file"])];
        if(!width||!height||width>4096||height>4096||rgba.length!=width*height*4)throw std::runtime_error("Invalid straight RGBA scene texture");
        auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:width height:height mipmapped:NO];
        descriptor.storageMode=uploadStorage(device);id<MTLTexture> texture=[device newTextureWithDescriptor:descriptor];
        if(!texture)throw std::runtime_error("Could not allocate original material texture");
        [texture replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0 withBytes:rgba.bytes bytesPerRow:width*4];return texture;
    }
    NSString *name=[metadata isKindOfClass:NSString.class]?metadata:metadata[@"path"];
    NSError *error=nil;id<MTLTexture> texture=[loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:assetPath(base,name)] options:@{MTKTextureLoaderOptionSRGB:@NO,MTKTextureLoaderOptionGenerateMipmaps:@YES} error:&error];
    if(!texture)throw std::runtime_error([[NSString stringWithFormat:@"Cannot load texture %@: %@",name,error.localizedDescription] UTF8String]);
    return texture;
}
// A race brings several hundred small images. Decode them on all cores.
// Indexed Screamer masks keep their own loader and stay empty here.
static bool indexedTexture(id metadata) {
    return [metadata isKindOfClass:NSDictionary.class]&&(metadata[@"smg_rows"]||metadata[@"smg_table"]);
}
static std::vector<id<MTLTexture>> loadSceneTextures(NSArray *items,NSString *base,id<MTLDevice> device,MTKTextureLoader *loader) {
    if(![items isKindOfClass:NSArray.class])return {};
    std::vector<id<MTLTexture>> textures(items.count);
    std::mutex guard;std::string problem;
    __strong id<MTLTexture> *loaded=textures.data();
    std::mutex *failing=&guard;std::string *reason=&problem;
    dispatch_apply(items.count,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t n){@autoreleasepool{
        if(indexedTexture(items[n]))return;
        try{
            loaded[n]=loadSceneTexture(items[n],base,device,loader);
        }catch(const std::exception &error){
            std::lock_guard<std::mutex> lock(*failing);
            if(reason->empty())*reason=error.what();
        }
    }});
    if(!problem.empty())throw std::runtime_error(problem);
    return textures;
}
// Every race and every change of weather builds a new scene, but always with
// the same shaders. Compile them once.
static id<MTLLibrary> shaderLibrary(id<MTLDevice> device,NSString *source,MTLCompileOptions *options,NSError **error) {
    struct Compiled{id<MTLDevice> device=nil;NSString *source=nil;id<MTLLibrary> library=nil;};
    static std::mutex guard;
    static auto &last=*new Compiled;
    std::lock_guard<std::mutex> lock(guard);
    if(last.library&&last.device==device&&[last.source isEqualToString:source])return last.library;
    id<MTLLibrary> library=[device newLibraryWithSource:source options:options error:error];
    if(library){last.device=device;last.source=[source copy];last.library=library;}
    return library;
}
// Set once while parsing argv, before starting the renderer or asset workers.
static bool hdCarsRequested=false;
static bool hdTracksRequested=false;

// Restrict the detail pass to large, mostly horizontal static terrain. Do
// this once at load time, retaining the original draw order and index buffer.
static bool rallyTerrain(const Batch &b,const Vertex *v,const uint32_t *idx) {
    if(b.instance>=0||b.texture<0||b.alphaTest||b.blend||b.s1Reflection||b.grandstand||
       b.count<24||!b.placements.empty()||!b.animationTextures.empty())return false;
    auto position=[&](size_t i){auto &p=v[idx[i]];return float3{p.x,p.y,p.z};};
    double horizontal=0,total=0;
    for(size_t j=b.first;j<size_t(b.first)+b.count;j+=3){
        auto normal=simd_cross(position(j+1)-position(j),position(j+2)-position(j));
        horizontal+=std::fabs(normal.y);
        total+=simd_length(normal);
    }
    return horizontal>=8000000 && horizontal>=.5*total;
}

// Roads and meadows are materials of their own, and walls hardly face up.
static bool facesUp(const Batch &b,const Vertex *v,const uint32_t *idx) {
    if(b.instance>=0 || b.blend || !b.placements.empty())return false;
    double horizontal=0,total=0;
    for(size_t j=b.first;j+2<size_t(b.first)+b.count;j+=3){
        float3 p[3];
        for(int k=0;k<3;k++){auto &q=v[idx[j+k]];p[k]=(float3){q.x,q.y,q.z};}
        auto normal=simd_cross(p[1]-p[0],p[2]-p[0]);
        horizontal+=std::fabs(normal.y);
        total+=simd_length(normal);
    }
    return horizontal>.5*total;
}

static id<MTLTexture> rallyTile(NSString *name,MTKTextureLoader *loader,bool square=true) {
    // A restart or a change of weather needs the same paintings again, and
    // each one takes a while to decode. Keep as many as one course can use.
    static std::mutex guard;
    static auto &recent=*new std::deque<std::pair<std::string,id<MTLTexture>>>;
    const std::string key=std::to_string(loader.device.registryID)+(square?"/square/":"/")+name.UTF8String;
    {
        std::lock_guard<std::mutex> lock(guard);
        auto known=std::find_if(recent.begin(),recent.end(),[&](const auto &tile){return tile.first==key;});
        if(known!=recent.end()){
            auto tile=*known;
            recent.erase(known);
            recent.push_back(tile);
            return tile.second;
        }
    }
    NSString *root=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyTracksHD"];
    NSString *path=[root stringByAppendingPathComponent:name];
    auto attributes=[NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if(!attributes.fileSize || attributes.fileSize>16*1024*1024)return nil;
    id<MTLTexture> tile=[loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:path]
        options:@{MTKTextureLoaderOptionSRGB:@NO,MTKTextureLoaderOptionGenerateMipmaps:@YES} error:nil];
    if(!tile || (square && tile.width!=tile.height) || tile.width<512 || tile.width>2048 ||
       tile.height<512 || tile.height>2048)return nil;
    std::lock_guard<std::mutex> lock(guard);
    recent.emplace_back(key,tile);
    if(recent.size()>20)recent.pop_front();
    return tile;
}

#include "RallySurfaces.inc"
#include "RallyScenery.inc"
#include "RaceHud.inc"
#include "MenuHud.inc"
#include "RallyCars.inc"

// The optional private pack stores straight RGBA by original texture digest.
// Texture order varies with the track, weather, player and animation state.
static std::set<NSInteger> installRallyCarTextures(NSDictionary *cars,NSUInteger start,
        NSMutableArray<id<MTLTexture>> *textures,id<MTLCommandQueue> queue) {
    if(!hdCarsRequested || ![cars[@"title"] isKindOfClass:NSString.class] ||
       ![cars[@"title"] hasPrefix:@"Screamer Rally: original "])return {};
    NSString *root=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyCarsHD"];
    NSCharacterSet *invalid=[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet];
    NSMutableDictionary<NSString *,id<MTLTexture>> *cache=[NSMutableDictionary dictionary];
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *pending=[NSMutableDictionary dictionary];
    id<MTLCommandBuffer> command=[queue commandBuffer];
    id<MTLBlitCommandEncoder> blit=[command blitCommandEncoder];
    if(!blit)return {};
    NSUInteger bytes=0, i=start;
    for(id entry in cars[@"textures"]){
        NSUInteger index=i++;
        if(![entry isKindOfClass:NSDictionary.class])continue;
        // Upstream's packs name a picture after its PNG file, newer ones after its pixels.
        NSString *path=entry[@"path"], *key=entry[@"picture_sha256"]?:entry[@"sha256"], *png=entry[@"sha256"];
        if(![path isKindOfClass:NSString.class]||![path hasPrefix:@"car-"])continue;
        NSArray *parts=path.pathComponents;
        if(!((parts.count==3 && [parts[1] isEqual:@"textures"]) ||
             (parts.count==4 && [parts[1] isEqual:@"environment"] && [parts[2] isEqual:@"textures"])))continue;
        if(![key isKindOfClass:NSString.class]||key.length!=64||[key rangeOfCharacterFromSet:invalid].location!=NSNotFound)continue;
        id<MTLTexture> original=textures[index];
        NSUInteger w=original.width*8,h=original.height*8;
        if(w>2048||h>2048)continue;
        id<MTLTexture> replacement=cache[key];
        if(!replacement){
            if(bytes+w*h*4>192*1024*1024)break;
            NSString *file=[root stringByAppendingPathComponent:[key stringByAppendingPathExtension:@"rgba"]];
            NSData *data=[NSData dataWithContentsOfFile:file options:NSDataReadingMappedIfSafe error:nil];
            if(!data && [png isKindOfClass:NSString.class] && png.length==64 && [png rangeOfCharacterFromSet:invalid].location==NSNotFound)
                data=[NSData dataWithContentsOfFile:[root stringByAppendingPathComponent:[png stringByAppendingPathExtension:@"rgba"]] options:NSDataReadingMappedIfSafe error:nil];
            if(data.length!=w*h*4)continue;
            auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:YES];
            desc.storageMode=uploadStorage(queue.device);
            replacement=[queue.device newTextureWithDescriptor:desc];
            if(!replacement)continue;
            [replacement replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:data.bytes bytesPerRow:w*4];
            [blit generateMipmapsForTexture:replacement];
            cache[key]=replacement;
            bytes+=w*h*4;
        }
        if(replacement.width==w&&replacement.height==h)pending[@(index)]=replacement;
    }
    [blit endEncoding];
    if(!pending.count)return {};
    // The prepared scene can move to a different queue. Publish only complete mip chains.
    [command commit];[command waitUntilCompleted];
    if(command.status!=MTLCommandBufferStatusCompleted)return {};
    std::set<NSInteger> installed;
    for(NSNumber *index in pending){
        textures[index.unsignedIntegerValue]=pending[index];
        installed.insert(index.integerValue);
    }
    return installed;
}
// Inner tire walls are shaded polygons, separate from the rotating quad.
// Front wheels also steer. Project the face basis onto the tire frame so
// chassis motion and steering drop out and only relative axle spin remains.
static float2 treadPhase(float4x4 tire,float4x4 face) {
    float2 phase={simd_dot(tire.columns[1].xyz,face.columns[1].xyz),
                  simd_dot(tire.columns[2].xyz,face.columns[1].xyz)};
    return simd_length_squared(phase)>.0001f?simd_normalize(phase):float2{1,0};
}

static int pairedWheelFace(NSArray *names,int slot,const Pose &bind) {
    if(![names isKindOfClass:NSArray.class] || slot<0 || slot>=(int)names.count)return -1;
    id name=names[slot];
    if(![name isKindOfClass:NSString.class])return -1;
    NSString *pair=@{@"fli":@"flx",@"fri":@"frx",@"rli":@"blx",@"rri":@"brx"}[name];
    if(!pair)return -1;
    NSUInteger face=[names indexOfObject:pair];
    if(face>64)return -1;
    auto it=bind.parts.find((int)face);
    return it!=bind.parts.end() && it->second.wheel?(int)face:-1;
}

static std::vector<float> sceneNormals(NSDictionary *scene,NSString *base,size_t count) {
    std::vector<float> normals(count*3,0);id header=scene[@"normals"];
    if(!header)return normals;
    if(![header isKindOfClass:NSDictionary.class]||![header[@"format"] isEqual:@"float32-le"]||![header[@"space"] isEqual:@"vertex-local"]||[header[@"stride"] unsignedIntegerValue]!=12||[header[@"count"] unsignedLongLongValue]!=count)throw std::runtime_error("Invalid authored normal buffer header");
    NSData *raw=[NSData dataWithContentsOfFile:assetPath(base,header[@"file"])];
    if(raw.length!=normals.size()*sizeof(float))throw std::runtime_error("Invalid authored normal buffer length");
    memcpy(normals.data(),raw.bytes,raw.length);
    for(float value:normals)if(!std::isfinite(value)||fabsf(value)>8)throw std::runtime_error("Invalid authored normal component");
    return normals;
}
static bool s1ReflectionBatch(NSDictionary *batch,NSDictionary *scene) {
    if(![batch[@"texgen"] isEqual:@"s1-reflection"]&&![batch[@"texgen"] isEqual:@"original-reflection"])return false;
    if([batch[@"source_material_type"] unsignedIntegerValue]!=0xa0||!scene[@"normals"]||[batch[@"blend"] boolValue]||[batch[@"alpha_test"] boolValue]||![batch[@"texture"] isKindOfClass:NSNumber.class]||[batch[@"texture"] integerValue]<0)throw std::runtime_error("Original reflections require authored normals and an opaque environment texture");
    return true;
}
static std::vector<NSInteger> reflectionTextures(NSDictionary *batch,NSUInteger count,NSInteger offset) {
    id frames=batch[@"reflection_textures"];if(!frames)return {};
    if(![frames isKindOfClass:NSArray.class]||[frames count]<1||[frames count]>256)throw std::runtime_error("Invalid reflection texture frame list");
    std::vector<NSInteger> result;
    for(id frame in frames){double value=[frame isKindOfClass:NSNumber.class]?[frame doubleValue]:-1;
        if(!std::isfinite(value)||value<0||value>=count||floor(value)!=value)throw std::runtime_error("Reflection texture frame exceeds scene table");result.push_back(offset+(NSInteger)value);}
    return result;
}
static NSInteger reflectionTexture(const Batch &batch,uint32_t phase) {
    if(!batch.s1Reflection||batch.reflectionTextures.empty())return batch.texture;
    return batch.reflectionTextures[((size_t)phase*batch.reflectionTextures.size())>>16];
}
static float2 interpolatedReflectionScroll(const Pose &a,const Pose &b,float alpha) {
    float2 delta=b.reflectionScroll-a.reflectionScroll;
    for(int n=0;n<2;n++)delta[n]-=roundf(delta[n]);
    return a.reflectionScroll+alpha*delta;
}
static float4x4 perspective(float fovy,float aspect,float nearZ,float farZ) {
    float sy=1.0f/tanf(fovy*0.5f),sx=sy/aspect,z=farZ/(nearZ-farZ);
    return (float4x4){(float4){sx,0,0,0},(float4){0,sy,0,0},(float4){0,0,z,-1},(float4){0,0,z*nearZ,0}};
}
static float4x4 replayProjection(const Projection &p,float aspect,float farZ) {
    // Preserve vertical framing and extend horizontal field of view for wide windows.
    float sx=2*p.fx/p.height/aspect,sy=2*p.fy/p.height;
    float ox=(2*p.cx/p.width-1)*(p.width/p.height)/aspect,oy=1-2*p.cy/p.height;
    float z=farZ/(p.nearZ-farZ);
    return (float4x4){(float4){sx,0,0,0},(float4){0,sy,0,0},(float4){-ox,-oy,z,-1},(float4){0,0,z*p.nearZ,0}};
}

// The original rear view negates camera X before applying the principal
// point. Its 640 by 70 grid is mapped into the HUD after projection.
static float4x4 mirrorProjection(const Projection &p,float farZ) {
    auto projection=replayProjection(p,p.width/p.height,farZ);
    projection.columns[0].x*=-1;
    return projection;
}

// Reflecting X reverses projected winding for every world-space triangle.
// The source's exceptions for double-sided geometry apply to both views.
static MTLWinding worldWinding(bool rear) {
    return rear?MTLWindingCounterClockwise:MTLWindingClockwise;
}
static MTLCullMode worldCullMode(bool cullBackFaces,bool doubleSided) {
    return cullBackFaces&&!doubleSided?MTLCullModeBack:MTLCullModeNone;
}

static float hudLeft(const HudRect &rect,float scale,float sourceWidth,float width) {
    if(rect.anchor=="right")return width-(sourceWidth-rect.x)*scale;
    if(rect.anchor=="center")return width*.5f+(rect.x-sourceWidth*.5f)*scale;
    if(rect.anchor=="stretch")return 0;
    return rect.x*scale;
}

// Match the live transparent overlay, not a particular track, car or RPM.
// A different layout or a covered instrument keeps its own raster artwork.
static bool hasRallyDial(const HudLayer &layer, NSData *pixels) {
    const auto &r=layer.rect;
    if(r.anchor=="stretch" || floorf(r.x)!=r.x || floorf(r.y)!=r.y ||
       r.x>476 || r.y>326 || r.x+r.width<614 || r.y+r.height<452 ||
       layer.stride<4*r.width || pixels.length!=layer.stride*(NSUInteger)r.height)return false;
    auto at=[&](int x,int y){
        return static_cast<const uint8_t *>(pixels.bytes)+(y-(int)r.y)*layer.stride+4*(x-(int)r.x);
    };
    auto light=[&](int x,int y){auto p=at(x,y);return p[3]==255 && p[0]>135 && p[1]>135 && p[2]>135;};
    auto red=[&](int x,int y){auto p=at(x,y);return p[3]==255 && p[2]>p[1]+50;};
    return light(479,402) && light(521,332) && red(584,352) && red(602,390) &&
           !at(513,398)[3] && !at(572,379)[3] && at(534,422)[3] && at(613,451)[3];
}

// The position strip is darkened by the original 3D pass. LFB coverage
// contains its markers and solid three-row baseline. Only shade a verified
// strip, never copy the old sky into the live view.
static bool hasPositionStrip(const HudLayer &layer, NSData *pixels, bool s2) {
    const auto &r=layer.rect;
    int baseline=s2 ? 25 : 29;
    if (r.anchor!="center" || r.x!=floorf(r.x) || r.y!=floorf(r.y) ||
        r.x>220 || r.x+r.width<420 || r.y>baseline-15 || r.y+r.height<baseline+3 ||
        layer.stride<4*r.width || pixels.length!=layer.stride*(NSUInteger)r.height) return false;
    auto alpha=[&](int x,int y){
        auto bytes=static_cast<const uint8_t *>(pixels.bytes);
        return bytes[(y-(int)r.y)*layer.stride+4*(x-(int)r.x)+3];
    };
    int empty=0;
    for(int x=220;x<420;x++){
        for(int y=baseline;y<baseline+3;y++)
            if(alpha(x,y)!=255)return false;
        if(alpha(x,baseline-5)==0)empty++;
    }
    return empty>=64;
}

struct RallyPresentation {
    bool interface=false;
    bool antialias=false;
};

static RallyPresentation rallyPresentation(bool enabled,bool original,bool isRally,
                                           bool native,bool sceneOnly,size_t width,size_t height) {
    if(!enabled || original || !isRally)return {};
    // One additional BGRA8 buffer up to 64 MiB. Keep the native renderer
    // and overlays available if an unusually large window exceeds that.
    constexpr size_t maxPixels=64*1024*1024/4;
    bool fits=height && width && width<=maxPixels/height;
    return {!native || !sceneOnly,native && fits};
}

static bool extendDashboard(const LiveFrame &frame, const HudRect &rect, float margin) {
    bool cockpit=(frame.screamer2 && frame.cameraMode==6) ||
                 (frame.skyKind=="s1" && frame.screamerHudMode==1);
    return margin > 0 && cockpit && frame.mode=="race" &&
           frame.hudComplete && rect.anchor=="center" && rect.x==0 && rect.y==0 &&
           rect.width==640 && rect.height==480 && frame.frameWidth==640 && frame.frameHeight==480;
}

static bool isRearView(const HudRect &r) {
    return r.anchor=="center"&&r.x==161&&r.y==34&&r.width==320&&r.height==84;
}
static void checkProjectionMath() {
    Projection p;
    auto close=[](float a,float b){if(!std::isfinite(a)||fabsf(a-b)>.0001f)throw std::runtime_error("Projection reference check failed");};
    float4x4 matrix=replayProjection(p,4.f/3.f,100000);
    // Identity game camera looks toward negative world Z; X is reflected.
    float4 center=matrix*(float4){0,0,-1000,1};
    close((center.x/center.w+1)*320,319);close((1-center.y/center.w)*240,312);
    float4 right=matrix*(float4){1000,0,-1000,1};
    close((right.x/right.w+1)*320,575);
    float4 up=matrix*(float4){0,500,-1000,1};
    close((1-up.y/up.w)*240,158.4f);
    float4 nearPoint=matrix*(float4){0,0,-128,1},farPoint=matrix*(float4){0,0,-100000,1};
    close(nearPoint.z/nearPoint.w,0);close(farPoint.z/farPoint.w,1);
    auto wide=replayProjection(p,16.f/9.f,100000);
    close(wide.columns[1].y,matrix.columns[1].y);
    close(wide.columns[0].x/matrix.columns[0].x,.75f);
    Pose a{1,{0,0,0},simd_quaternion(0.f,(float3){0,1,0})};
    Pose b{1,{10,20,30},simd_quaternion((float)M_PI_2,(float3){0,1,0})};
    auto midpoint=poseMatrix(a,b,.5f);close(midpoint.columns[3].x,5);close(midpoint.columns[3].y,10);close(midpoint.columns[3].z,15);
    auto direction=midpoint*(float4){1,0,0,0};close(direction.x,sqrtf(.5f));close(direction.z,-sqrtf(.5f));
}
static float4x4 orbitRotation(float3 eye,float3 target) {
    float3 z=simd_normalize(eye-target),x=simd_normalize(simd_cross((float3){0,1,0},z)),y=simd_cross(z,x);
    return (float4x4){(float4){x.x,y.x,z.x,0},(float4){x.y,y.y,z.y,0},(float4){x.z,y.z,z.z,0},(float4){0,0,0,1}};
}
static double percentile(std::vector<double> v,double fraction) {
    if (v.empty()) return 0; std::sort(v.begin(),v.end());
    return v[(size_t)std::floor((v.size()-1)*fraction)];
}
static LiveFrame liveFrameFromJSON(NSDictionary *j,NSString *base) {
    if(![j[@"schema"] isEqual:@"screamer-live/v1"]||![j[@"epoch"] isKindOfClass:NSString.class]||![j[@"seq"] isKindOfClass:NSNumber.class])throw std::runtime_error("Invalid live state contract");
    LiveFrame frame;frame.epoch=[j[@"epoch"] UTF8String];frame.seq=[j[@"seq"] unsignedLongLongValue];
    if(frame.epoch.empty()||frame.epoch.size()>128)throw std::runtime_error("Invalid live epoch");
    frame.mode=[j[@"mode"] isKindOfClass:NSString.class]?[j[@"mode"] UTF8String]:"framebuffer";
    frame.status=[j[@"status"] isKindOfClass:NSString.class]?[j[@"status"] UTF8String]:"loading";
    if([j[@"renderer_notice"] isKindOfClass:NSString.class]&&[j[@"renderer_notice"] length]<=512)frame.rendererNotice=[j[@"renderer_notice"] UTF8String];
    frame.sampleAt=j[@"sample_monotonic_ns"]?[j[@"sample_monotonic_ns"] doubleValue]*1e-9:[j[@"timestamp_monotonic"] doubleValue];
    frame.publishedAt=j[@"published_monotonic_ns"]?[j[@"published_monotonic_ns"] doubleValue]*1e-9:frame.sampleAt;
    frame.period=j[@"physics_period_ms"]?[j[@"physics_period_ms"] doubleValue]*.001:.03;
    if(!std::isfinite(frame.sampleAt)||frame.sampleAt<=0||!std::isfinite(frame.publishedAt)||!std::isfinite(frame.period)||frame.period<.01||frame.period>.2)throw std::runtime_error("Invalid live clock");
    auto resolved=[&](id value)->NSString *{if(![value isKindOfClass:NSString.class])return nil;return [value isAbsolutePath]?value:assetPath(base,value);};
    NSDictionary *assets=j[@"assets"];
    if([assets isKindOfClass:NSDictionary.class]){
        NSString *world=resolved(assets[@"world_scene"]),*cars=resolved(assets[@"cars_scene"]);
        if([assets[@"epoch"] isKindOfClass:NSString.class])frame.assetsEpoch=[assets[@"epoch"] UTF8String];
        if(world)frame.worldScene=world.UTF8String;if(cars)frame.carsScene=cars.UTF8String;
        frame.skyPath=resolved(assets[@"sky_texture"]);
    }
    NSDictionary *sky=j[@"sky"];
    if([sky isKindOfClass:NSDictionary.class]){
        frame.hasSky=true;frame.skyEnabled=[sky[@"enabled"] boolValue];
        if([sky[@"kind"] isEqual:@"s1"]){
            frame.skyKind="s1";frame.skyCenterY=[sky[@"center_y"] floatValue];frame.skyViewLastY=[sky[@"view_last_y"] floatValue];
            if(!std::isfinite(frame.skyCenterY)||!std::isfinite(frame.skyViewLastY)||frame.skyCenterY<=0||frame.skyCenterY>=400||frame.skyViewLastY<=0||frame.skyViewLastY>400)throw std::runtime_error("Invalid original S1 sky viewport");
        }
        frame.skyGround=vector3(sky[@"ground_rgb"])/255.f;frame.skyFlat=vector3(sky[@"flat_rgb"])/255.f;
    }
    NSDictionary *variants=[assets isKindOfClass:NSDictionary.class]?assets[@"condition_variants"]:nil;
    if([variants isKindOfClass:NSDictionary.class]){
        if(![variants[@"schema"] isEqual:@"screamer-original-conditions/v1"])throw std::runtime_error("Unknown original condition asset schema");
        NightAssets &night=frame.night;night.known=true;night.originalNight=[variants[@"original"] isEqual:@"night"];
        NSDictionary *entry=variants[@"night"];
        if(![entry isKindOfClass:NSDictionary.class])throw std::runtime_error("Missing original night availability");
        night.available=[entry[@"available"] boolValue];
        if([entry[@"reason"] isKindOfClass:NSString.class]&&[entry[@"reason"] length]<=512)night.reason=[entry[@"reason"] UTF8String];
        if(night.available){
            NSString *world=resolved(entry[@"world_scene"]),*cars=resolved(entry[@"cars_scene"]);
            if(!world||!cars)throw std::runtime_error("Original night requires complete scene assets");
            night.worldScene=world.UTF8String;night.carsScene=cars.UTF8String;night.skyPath=resolved(entry[@"sky_texture"]);
            NSDictionary *nightSky=entry[@"sky"];
            if([nightSky isKindOfClass:NSDictionary.class]){
                night.hasSky=true;night.skyEnabled=[nightSky[@"enabled"] boolValue];
                night.skyGround=vector3(nightSky[@"ground_rgb"])/255.f;night.skyFlat=vector3(nightSky[@"flat_rgb"])/255.f;
                if([nightSky[@"kind"] isEqual:@"s1"]){
                    night.skyKind="s1";night.skyCenterY=[nightSky[@"center_y"] floatValue];night.skyViewLastY=[nightSky[@"view_last_y"] floatValue];
                    if(!std::isfinite(night.skyCenterY)||!std::isfinite(night.skyViewLastY)||night.skyCenterY<=0||night.skyCenterY>=400||night.skyViewLastY<=0||night.skyViewLastY>400)throw std::runtime_error("Invalid original night sky viewport");
                }
            }
            NSDictionary *fog=entry[@"night_fog"];
            if([fog isKindOfClass:NSDictionary.class]){
                if(fog[@"enabled"])night.fogEnabled=[fog[@"enabled"] boolValue];
                if(fog[@"near"])night.fogNear=[fog[@"near"] floatValue];if(fog[@"far"])night.fogFar=[fog[@"far"] floatValue];
                if(!std::isfinite(night.fogNear)||!std::isfinite(night.fogFar)||night.fogNear<0||night.fogFar<=night.fogNear||night.fogFar>1e7)throw std::runtime_error("Invalid original night distance haze");
            }
        }
        FogAssets &fog=frame.fog;fog.known=true;fog.originalFog=[variants[@"original"] isEqual:@"fog"];
        NSDictionary *fogEntry=variants[@"fog"];
        fog.reason="Original fog assets have not been prepared for this race.";
        if([fogEntry isKindOfClass:NSDictionary.class]){
            fog.available=[fogEntry[@"available"] boolValue];
            if([fogEntry[@"reason"] isKindOfClass:NSString.class]&&[fogEntry[@"reason"] length]<=512)fog.reason=[fogEntry[@"reason"] UTF8String];
            if(fog.available){
                NSString *world=resolved(fogEntry[@"world_scene"]),*cars=resolved(fogEntry[@"cars_scene"]);
                if(!world||!cars)throw std::runtime_error("Original fog requires its Day scene assets");
                fog.worldScene=world.UTF8String;fog.carsScene=cars.UTF8String;
                NSDictionary *sky=fogEntry[@"sky"],*glide=fogEntry[@"glide_fog"];
                if(![sky isKindOfClass:NSDictionary.class]||[sky[@"enabled"] boolValue]||![glide isKindOfClass:NSDictionary.class])throw std::runtime_error("Original fog requires a disabled sky and a Glide table");
                fog.flat=vector3(sky[@"flat_rgb"])/255.f;fog.color=vector3(glide[@"color_rgb"])/255.f;
                for(int axis=0;axis<3;axis++)if(fog.color[axis]<0||fog.color[axis]>1||fog.flat[axis]<0||fog.flat[axis]>1)throw std::runtime_error("Invalid original fog color");
                NSArray *table=glide[@"table"];
                if(![table isKindOfClass:NSArray.class]||table.count!=64)throw std::runtime_error("Original Glide fog requires 64 table bytes");
                for(int index=0;index<64;index++){
                    id entry=table[index];double value=[entry isKindOfClass:NSNumber.class]?[entry doubleValue]:-1;
                    if(!std::isfinite(value)||value<0||value>255||floor(value)!=value)throw std::runtime_error("Invalid original Glide fog table byte");
                    fog.table[index]=static_cast<uint8_t>(value);
                }
                fog.wScale=glide[@"w_scale"]?[glide[@"w_scale"] floatValue]:1.f;
                fog.farDistance=[glide[@"far_distance"]?:glide[@"far_plane"] floatValue];
                if(!std::isfinite(fog.wScale)||fog.wScale<=0||fog.wScale>1024||!std::isfinite(fog.farDistance)||fog.farDistance<=128||fog.farDistance>1e7)throw std::runtime_error("Invalid original fog depth mapping");
                fog.reason.clear();
            }
        }
    }
    frame.rally=[j[@"profile"] isEqual:@"screamerrally-3dfx-v1"];
    if(id clock=j[@"real_clock"];frame.rally && [clock isKindOfClass:NSNumber.class] && std::isfinite([clock doubleValue]))
        frame.gameClock=[clock doubleValue];
    frame.originalHidden=frame.rally && [j[@"original_hidden"] isEqual:@YES];
    frame.screamer2=[j[@"profile"] isEqual:@"screamer2-3dfx-v1"];
    if([j[@"camera_mode"] isKindOfClass:NSNumber.class])frame.cameraMode=[j[@"camera_mode"] intValue];
    // S1 publishes its view as a HUD mode. The S2/Rally camera numbers
    // also select night haze, so keep the two numbering schemes separate.
    if(frame.skyKind=="s1" && [j[@"original_hud_mode"] isKindOfClass:NSNumber.class])
        frame.screamerHudMode=[j[@"original_hud_mode"] intValue];
    frame.cullBackFaces=[j[@"cull_back_faces"] boolValue];frame.diagnosticCapture=[j[@"diagnostic_capture_replay"] boolValue];
    auto readHidden=[](NSDictionary *view,std::set<std::string> &ids){
        NSArray *hidden=view[@"hidden_instance_ids"]?:@[];
        if(![hidden isKindOfClass:NSArray.class]||hidden.count>32)throw std::runtime_error("Invalid hidden instance table");
        for(id value in hidden){if(![value isKindOfClass:NSString.class]||[value length]>128)throw std::runtime_error("Invalid hidden instance ID");ids.insert([value UTF8String]);}
    };
    readHidden(j,frame.hiddenInstanceIds);
    NSDictionary *fb=j[@"framebuffer"];
    if([fb isKindOfClass:NSDictionary.class]){
        frame.framePath=resolved(fb[@"path"]);frame.frameFormat=fb[@"format"]?:@"png";
        frame.frameWidth=[fb[@"width"] unsignedIntegerValue];frame.frameHeight=[fb[@"height"] unsignedIntegerValue];frame.frameStride=[fb[@"stride"] unsignedIntegerValue];
        frame.frameSequence=fb[@"sequence"]?[fb[@"sequence"] unsignedLongLongValue]:frame.seq;
    }
    if(frame.rally)frame.menu=menuFromJSON(j[@"menu"]);
    NSDictionary *hud=j[@"hud"];
    if([hud isKindOfClass:NSDictionary.class]&&([hud[@"complete"] boolValue]||[hud[@"primary_hud_validated"] boolValue])){
        NSArray *rects=hud[@"rects"]?:@[];
        if(![rects isKindOfClass:NSArray.class]||rects.count>64)throw std::runtime_error("Invalid HUD rectangle table");
        for(NSDictionary *rect in rects){
            if(![rect isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid HUD rectangle");
            HudRect h{[rect[@"x"] floatValue],[rect[@"y"] floatValue],[rect[@"width"] floatValue],[rect[@"height"] floatValue],"center"};
            if(!std::isfinite(h.x)||!std::isfinite(h.y)||!std::isfinite(h.width)||!std::isfinite(h.height)||h.x<0||h.y<0||h.width<=0||h.height<=0||h.x+h.width>frame.frameWidth||h.y+h.height>frame.frameHeight)throw std::runtime_error("HUD rectangle outside original framebuffer");
            if([rect[@"anchor"] isKindOfClass:NSString.class])h.anchor=[rect[@"anchor"] UTF8String];
            if(h.anchor!="left"&&h.anchor!="right"&&h.anchor!="center"&&h.anchor!="stretch")throw std::runtime_error("Invalid HUD anchor");frame.hud.push_back(h);
        }
        NSArray *layers=hud[@"layers"]?:@[];
        if(![layers isKindOfClass:NSArray.class]||layers.count>16)throw std::runtime_error("Invalid HUD layer table");
        for(NSDictionary *layer in layers){
            if(![layer isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid HUD layer");
            HudLayer value;value.rect={[layer[@"x"] floatValue],[layer[@"y"] floatValue],[layer[@"width"] floatValue],[layer[@"height"] floatValue],"center"};
            auto &r=value.rect;
            if(!std::isfinite(r.x)||!std::isfinite(r.y)||!std::isfinite(r.width)||!std::isfinite(r.height)||r.x<0||r.y<0||r.width<=0||r.height<=0||r.x+r.width>frame.frameWidth||r.y+r.height>frame.frameHeight||floorf(r.width)!=r.width||floorf(r.height)!=r.height)throw std::runtime_error("HUD layer outside source frame");
            if([layer[@"anchor"] isKindOfClass:NSString.class])r.anchor=[layer[@"anchor"] UTF8String];
            if(r.anchor!="left"&&r.anchor!="right"&&r.anchor!="center"&&r.anchor!="stretch")throw std::runtime_error("Invalid HUD layer anchor");
            value.path=resolved(layer[@"path"]);value.format=layer[@"format"]?:@"bgra8";value.stride=[layer[@"stride"] unsignedIntegerValue];
            if(!value.path||![value.format isEqual:@"bgra8"]||value.stride<(NSUInteger)r.width*4||value.stride>65536)throw std::runtime_error("Invalid HUD layer pixels");
            frame.hudLayers.push_back(value);
        }
        NSNumber *revision=hud[@"layer_revision"]?:hud[@"sequence"];
        frame.hudSequence=revision?[revision unsignedLongLongValue]:frame.frameSequence;
        // Then the app writes over the race: its instruments, or the results after the finish.
        const bool own=[hud[@"instruments"] isEqual:@NO];
        if(own){
            NSArray *pair=j[@"race_huds"];
            const bool two=[pair isKindOfClass:NSArray.class] && pair.count==2;
            for(id one in two?pair:@[j[@"race_hud"]?:NSNull.null])
                if(auto values=raceHudFromJSON(one,frame.raceLeaders[frame.raceHuds.size()]))frame.raceHuds.push_back(std::move(*values));
            if(two && frame.raceHuds.size()!=2)frame.raceHuds.clear();
        }
        bool anyOverlay=!frame.hud.empty()||!frame.hudLayers.empty()||!frame.raceHuds.empty()||(own&&frame.menu);
        frame.hudComplete=[hud[@"complete"] boolValue]&&anyOverlay;
        frame.hudPrimaryValidated=[hud[@"primary_hud_validated"] boolValue]&&anyOverlay;
    }
    NSDictionary *camera=j[@"camera"];
    const bool rally=frame.rally &&
                     [j[@"is_split_screen"] isEqual:@NO] && [j[@"is_attract"] isEqual:@NO] &&
                     [j[@"race_flags"] isKindOfClass:NSNumber.class] && !([j[@"race_flags"] intValue]&0xc0);
    const bool screamer=[j[@"profile"] isEqual:@"screamer1-original"] && frame.skyKind=="s1" &&
                        [j[@"is_attract"] isEqual:@NO] && (frame.screamerHudMode==1||frame.screamerHudMode==2);
    const bool s2Race=frame.screamer2 && (!j[@"is_attract"] || [j[@"is_attract"] isEqual:@NO]) &&
        (!j[@"race_flags"] || ([j[@"race_flags"] isKindOfClass:NSNumber.class] && !([j[@"race_flags"] intValue]&0xc0)));
    if((s2Race||rally||screamer) && [camera isKindOfClass:NSDictionary.class] && [j[@"running"] isEqual:@YES] &&
       [j[@"scene_epoch"] isKindOfClass:NSString.class] && [j[@"scene_epoch"] length]<=128 &&
       (!j[@"error"] || j[@"error"]==NSNull.null) && (!j[@"asset_error"] || j[@"asset_error"]==NSNull.null)){
        const std::string scene=[j[@"scene_epoch"] UTF8String];
        const bool racing=frame.mode=="race" && frame.status=="race" &&
                          frame.hudComplete && frame.assetsEpoch==scene;
        const bool missed=!screamer && frame.mode=="framebuffer" && frame.status=="paused" &&
                          [j[@"camera_wait_missed"] isEqual:@YES];
        const bool pending=(rally||s2Race) && frame.mode=="framebuffer" && frame.status=="race" &&
                           [j[@"display_wait_missed"] isEqual:@YES];
        const bool expired=frame.mode=="framebuffer" &&
            ((screamer && frame.status=="race" && frame.publishedAt-frame.sampleAt>=.150) ||
             (!screamer && frame.status=="paused" && [j[@"race_pose_expired"] isEqual:@YES]));
        const bool dashboard=screamer && frame.status=="race" && !frame.hudComplete &&
            (frame.mode=="race"||frame.mode=="framebuffer") && frame.assetsEpoch==scene;
        if(racing||missed||pending||expired||dashboard){
            const auto game=screamer?RaceGame::Screamer:(rally?RaceGame::Rally:RaceGame::Screamer2);
            const auto update=racing?RaceUpdate::Complete:missed?RaceUpdate::CameraPending:
                              pending||dashboard?RaceUpdate::DisplayPending:RaceUpdate::Expired;
            frame.raceSample={frame.epoch,scene,frame.sampleAt,screamer?frame.screamerHudMode:frame.cameraMode,
                              game,update};
        }
    }
    if(nativeMode(frame.mode)&&[camera isKindOfClass:NSDictionary.class]){
        auto readCamera=[](NSDictionary *camera){
            NSArray *matrix=camera[@"rotation"];
            if(![matrix isKindOfClass:NSArray.class]||matrix.count!=9)throw std::runtime_error("Invalid live camera rotation");
            simd::float3x3 proper;
            for(int col=0;col<3;col++)for(int row=0;row<3;row++){
                id v=matrix[row*3+col];if(![v isKindOfClass:NSNumber.class]||!std::isfinite([v floatValue]))throw std::runtime_error("Invalid live camera component");
                proper.columns[col][row]=-[v floatValue];
            }
            auto identity=simd_transpose(proper)*proper;float error=0;
            for(int col=0;col<3;col++)for(int row=0;row<3;row++)error=std::max(error,fabsf(identity.columns[col][row]-(row==col?1.f:0.f)));
            if(error>.01f||fabsf(simd_determinant(proper)-1)>.01f)throw std::runtime_error("Invalid live camera handedness");
            NSDictionary *projection=camera[@"projection"];
            if(![projection isKindOfClass:NSDictionary.class])throw std::runtime_error("Missing live projection");
            NSArray *keys=@[@"width",@"height",@"fx",@"fy",@"cx",@"cy",@"near"];float p[7];
            for(int n=0;n<7;n++){id v=projection[keys[n]];if(![v isKindOfClass:NSNumber.class]||!std::isfinite([v floatValue]))throw std::runtime_error("Invalid live projection component");p[n]=[v floatValue];}
            if(p[0]<=0||p[1]<=0||p[2]<=0||p[3]<=0||p[6]<=0)throw std::runtime_error("Invalid live projection scale");
            return ViewCamera{true,vector3(camera[@"position"]),proper,{p[0],p[1],p[2],p[3],p[4],p[5],p[6]}};
        };
        auto main=readCamera(camera);
        frame.pose={frame.sampleAt,main.eye,main.rotation,{}};
        frame.projection=main.projection;frame.hasCamera=true;frame.pose.gameClock=frame.gameClock;
        if(j[@"animation_clock"])frame.pose.animationClock=integerField(j[@"animation_clock"],0,65535);
        NSDictionary *mirror=j[@"mirror_camera"];
        // A car on show in the menus is no race, whatever the last one was.
        bool splitFlag=frame.rally && frame.mode!="stage" && [j[@"race_flags"] isKindOfClass:NSNumber.class] && ([j[@"race_flags"] intValue]&0x40);
        if(frame.rally && (splitFlag || [j[@"is_split_screen"] isEqual:@YES])){
            frame.hasCamera=false;
            NSDictionary *second=j[@"second_camera"];
            auto grid=[](const Projection &p){
                return p.width==640 && p.height==240 && p.fx==256 && fabsf(p.fy-307.2f)<.001f &&
                       p.cx==319 && fabsf(p.cy-153.6f)<.001f && p.nearZ==128;
            };
            // Instruments for both halves, from the original or our own. A page of ours covers both.
            bool upper=frame.raceHuds.size()==2 || (frame.menu && frame.hudLayers.empty()),lower=upper;
            for(const auto &layer:frame.hudLayers){
                if(layer.rect.anchor!="center")continue;
                upper|=layer.rect.y<240;
                lower|=layer.rect.y+layer.rect.height>240;
            }
            if(upper && lower && splitFlag && [j[@"is_split_screen"] isEqual:@YES] && [j[@"is_attract"] isEqual:@NO] &&
               !([j[@"race_flags"] intValue]&0x80) && frame.status=="race" && frame.mode=="race" &&
               frame.hudComplete && frame.hud.empty() && frame.frameWidth==640 && frame.frameHeight==480 &&
               frame.cameraMode>=0 && frame.cameraMode<=6 && grid(main.projection) &&
               [camera[@"source_view"] isEqual:@"player_one"] && [second isKindOfClass:NSDictionary.class] &&
               [second[@"source_view"] isEqual:@"player_two"] && [second[@"camera_mode"] isKindOfClass:NSNumber.class]){
                try {
                    auto view=readCamera(second);
                    int mode=integerField(second[@"camera_mode"],0,6);
                    if(grid(view.projection)){
                        readHidden(second,frame.rearHidden);
                        frame.secondMode=mode;
                        frame.pose.rear=view;
                        frame.split=frame.hasCamera=true;
                    }
                }catch(const std::exception &){
                    // A malformed secondary view must not leave a single
                    // camera covering both players or revive an earlier pair.
                    frame.rearHidden.clear();
                }
            }
        }else if([mirror isKindOfClass:NSDictionary.class]&&[mirror[@"source_view"] isEqual:@"mirror"]){
            auto rear=readCamera(mirror);
            const Projection &p=rear.projection;
            if(p.width==640&&p.height==70&&p.nearZ==128&&p.fx==256&&p.fy==128&&p.cx==319&&p.cy==45){
                readHidden(mirror,frame.rearHidden);
                frame.pose.rear=rear;
            }
        }
        id distance=camera[@"original_draw_distance"];
        if([distance isKindOfClass:NSNumber.class]&&std::isfinite([distance floatValue])&&[distance floatValue]>frame.projection.nearZ&&[distance floatValue]<=10000000)frame.originalDrawDistance=[distance floatValue];
        NSArray *instances=j[@"instances"];
        if(![instances isKindOfClass:NSArray.class]||instances.count>1024)throw std::runtime_error("Invalid live instance table");
        for(NSDictionary *pose in instances){
            if(![pose isKindOfClass:NSDictionary.class]||![pose[@"id"] isKindOfClass:NSString.class])throw std::runtime_error("Invalid live instance");
            std::string id=[pose[@"id"] UTF8String];if(frame.pose.cars.count(id))throw std::runtime_error("Duplicate live instance");frame.pose.cars.emplace(id,poseFromJSON(pose));
        }
    }
    return frame;
}
static LiveFrame frameWithOriginalNight(const LiveFrame &source,bool useNight) {
    LiveFrame result=source;
    if(!useNight||!source.night.available)return result;
    const NightAssets &night=source.night;
    result.worldScene=night.worldScene;result.carsScene=night.carsScene;
    result.skyPath=night.skyPath;result.hasSky=night.hasSky;result.skyKind=night.skyKind;result.skyEnabled=night.skyEnabled;
    result.skyGround=night.skyGround;result.skyFlat=night.skyFlat;result.skyCenterY=night.skyCenterY;result.skyViewLastY=night.skyViewLastY;
    if(source.hasSky&&source.skyKind=="s1"&&night.skyKind=="s1"){
        result.skyCenterY=source.skyCenterY;result.skyViewLastY=source.skyViewLastY;
    }
    return result;
}
static LiveFrame frameWithOriginalFog(const LiveFrame &source,bool useFog) {
    LiveFrame result=source;
    if(!useFog||!source.fog.available)return result;
    result.worldScene=source.fog.worldScene;result.carsScene=source.fog.carsScene;
    result.hasSky=true;result.skyEnabled=false;result.skyPath=nil;
    result.skyGround=source.fog.flat;result.skyFlat=source.fog.flat;
    return result;
}
static constexpr MTLPixelFormat depthFormat=MTLPixelFormatDepth32Float_Stencil8;
struct State {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLRenderPipelineState> pipeline;
    std::map<BlendMode,id<MTLRenderPipelineState>> blendPipelines;
    id<MTLRenderPipelineState> palettePipeline=nil;
    std::map<NSInteger,id<MTLBuffer>> paletteTables;
    id<MTLRenderPipelineState> framebufferPipeline;
    id<MTLRenderPipelineState> presentationPipeline;
    id<MTLRenderPipelineState> hdResolve,hdOverlay,hdMenu;
    id<MTLTexture> hdTarget,interior,reflectionMap;
    id<MTLComputePipelineState> captureScenery;
    bool reflectedScene=false;
    unsigned contactWheels=0;
    NSInteger dialLayer=-1;
    id<MTLSamplerState> roadSampler;
    bool hdAAActive=false,hdInterfaceActive=false;
    id<MTLRenderPipelineState> overlayPipeline,skyPipeline,dashboardPipeline;
    RaceInstruments race;
    MenuPages pages;
    bool pagesActive=false;
    id<MTLDepthStencilState> depthState;
    id<MTLDepthStencilState> blendDepthState;
    id<MTLDepthStencilState> flatDepthState;
    id<MTLDepthStencilState> gearState,sunkState,clearSunkState,decalState,overReflectionState,besideReflectionState;
    id<MTLRenderPipelineState> markPipeline,clearDepthPipeline;
    id<MTLSamplerState> sampler;
    id<MTLSamplerState> skySampler,grandstandSampler;
    id<MTLBuffer> vertexBuffer,indexBuffer,normalBuffer;
    NSMutableArray<id<MTLTexture>> *textures;
    NSUInteger hdCarTextures=0,hdPanes=0,hdTreads=0,reshapedCars=0;
    id<MTLRenderPipelineState> glassPipeline,terrainPipeline;
    std::vector<RallyGrain> grains;
    id<MTLSamplerState> terrainSampler;
    NSUInteger hdTerrainBatches=0;
    RallyScenery scenery;
    bool hdSkyActive=false;
    id<MTLTexture> whiteTexture,depthTexture,stripShade;
    bool positionStrip=false;
    id<MTLTexture> render4KTexture;
    id<MTLTexture> widescreenTexture,skyTexture;
    NSString *loadedSkyPath=nil,*hudEpoch=nil;uint64_t loadedHudSequence=UINT64_MAX;
    NSMutableArray<id<MTLTexture>> *hudTextures;
    std::vector<HudLayer> loadedHudLayout;
    bool hudLayersReady=false,skyActive=false,mirrorActive=false,splitActive=false;
    bool cullBackFaces=false,diagnosticCapture=false;
    bool render4K=false,widescreen=true,extendedDistance=true;float activeFarPlane=0;
    Conditions::Transition displayedConditions;
    Conditions::Transition conditionsTransition;float2 conditionsWeights={0,0};bool conditionsApplied=false;
    bool nightKnown=false,nightAvailable=false,originalNight=false,nightActive=false;std::string nightReason;
    bool fogKnown=false,fogAvailable=false,originalFog=false,fogActive=false;std::string fogReason;
    std::vector<Batch> batches;
    AnimationClock worldClock,carClock;
    std::vector<CameraSample> replay,replayActors;
    std::vector<CarInstance> cars;
    uint64_t visibleEffects=0;
    uint64_t carTriangles=0,carPoseSamples=0,visibleCars=0,reflectionTriangles=0,reflectionDraws=0;bool independentParts=false,articulatedCars=false;
    NSString *carsPath;
    Projection projection;
    NSString *shaderPath,*livePath,*inputPath,*liveEpoch;
    NSTask *sessionTask=nil;NSFileHandle *sessionLog=nil;NSString *sessionDirectory=nil,*startupError=nil;
    dispatch_source_t livePoller=nil,inputHeartbeat=nil;
    NSData *lastLiveData=nil; // owned by the serial poller
    std::mutex liveLock;
    std::deque<LiveFrame> liveFrames;
    LiveChannel *channel=nil;                   // to the bridge; its files are the second choice
    dispatch_queue_t files=nil;                 // writes them, so that nobody has to wait for a disk
    double inputFiled=0,heldSince=0;
    // The game's time, between its steps and the pictures of the display. Under the lock.
    Playback::Line timeLine;Playback::Clock playback;
    double placedAt=0,place=0;
    uint64_t raceSteps=0,lateSteps=0;double steppedAt=0,longestStep=0;     // how evenly they arrive in a race
    double presentAt=0;                         // when the picture in work will be seen
    bool originalUnseen=false;                  // nothing of the original picture is on the screen
    uint64_t waitingPictures=0,staleHolds=0;
    SceneScale sceneScale;double shownScale=1;  // fewer pixels for a course that asks too much of the card
    FrameMetrics::Hitches hitches;double callbackGap=0;bool racing=false;
    int frameLatency=0;
    std::string liveParseProblem;
    uint64_t liveParseErrors=0,liveStates=0,inputSeq=0,framebufferSeq=UINT64_MAX;
    NSMutableSet<NSString *> *pressedKeys;
    NSMutableDictionary<NSNumber *,NSString *> *pressedCodes;
    NSMutableDictionary<NSString *,NSNumber *> *pressCounts;
    bool sessionStopping=false,inputFocused=false,liveNative=false,liveAssetsReady=false,liveAssetLoading=false,liveSceneOnly=false;
    bool allowPartialHud=false,livePartialHud=false,originalView=false,bundledGameUI=false;
    NSString *liveNotice=nil;
    double liveAge=0,livePoseAge=0,liveDelay=.03,liveClockOffset=0;bool liveClockInitialized=false;
    id<MTLTexture> framebufferTexture=nil;
    NSString *framebufferEpoch=nil;
    NSString *loadedWorldScene,*loadedCarsScene,*loadedAssetsEpoch;
    NSArray<NSString *> *requestedAssets;
    double retryAssetsAfter=0,sceneLoadMs=0;
    float3 center={0,0,0}; float radius=1,distance=1,yaw=0.5f,pitch=0.85f;
    bool animate=true,followReplay=true;
    double started=nowSeconds(),lastTitle=0;
    uint64_t frames=0,nativeFrames=0,fallbackFrames=0,triangles=0,vertices=0;
    RaceCameraSample lastRacePresentation;
    RaceFeedGap feedGap;
    uint64_t cameraHolds=0,feedHolds=0;
    bool holdingCamera=false;
    NSUInteger renderWidth=0,renderHeight=0;
    NSUInteger drawableWidth=0,drawableHeight=0;double windowContentWidth=0,windowContentHeight=0;
    CGSize viewBoundsSize={},viewFrameSize={},viewBackingSize={},viewDrawableSize={},layerBoundsSize={},layerDrawableSize={},windowLayoutSize={};
    uint64_t staleDrawableDrops=0;bool fullScreen=false;
    NSString *scenePath,*reportPath,*sceneName;
    std::mutex metricsLock;
    FrameMetrics::Samples gpuMs,encodeMs,drawableWaitMs,foregroundIntervals;
    FrameMetrics::Clock drawTimes,displayTargetTimes;
    FrameMetrics::Presentations presentedTimes;
    uint64_t gpuErrors=0,gpuErrorsInARow=0;
    NSString *lastGpuError=nil;
    NSString *displayScheduler=@"MTKView-60";
    std::atomic<bool> foreground{false};std::atomic<uint64_t> foregroundGeneration{0};
    uint64_t foregroundPresented=0,lastForegroundGeneration=UINT64_MAX;double lastForegroundPresent=0;
    double duration=0,fixedTime=-1;
    dispatch_semaphore_t inFlight=dispatch_semaphore_create(3);
};

// Day and Fog normally share a bank. Use both paths and the race identity:
// Rally can change only the cars, and a restart can reuse both paths.
static bool matchesLiveAssets(const State &s,const LiveFrame &frame) {
    return !frame.worldScene.empty() && [s.loadedWorldScene isEqual:@(frame.worldScene.c_str())] &&
           (frame.carsScene.empty() ? !s.loadedCarsScene : [s.loadedCarsScene isEqual:@(frame.carsScene.c_str())]) &&
           (frame.assetsEpoch.empty() ? !s.loadedAssetsEpoch.length : [s.loadedAssetsEpoch isEqual:@(frame.assetsEpoch.c_str())]);
}

static LiveFrame weatherFrame(const LiveFrame &source,Conditions::Preset preset) {
    if(preset==Conditions::Preset::Night)return frameWithOriginalNight(source,true);
    if(preset==Conditions::Preset::Fog||source.fog.originalFog)return frameWithOriginalFog(source,true);
    return source;
}

// Resolve against the newest pose, never a saved frame. While the loader is
// busy the active bank keeps its own sky, haze, mirror and HUD composition.
static bool selectLoadedWeather(State &s,const LiveFrame &source,LiveFrame &frame,double now) {
    using Conditions::Preset;
    const auto &request=s.conditionsTransition;
    if(matchesLiveAssets(s,frame)){
        if(request.started==0)s.displayedConditions.setImmediate(request.target);
        else s.displayedConditions.select(request.target,now);
    }else{
        if(source.mode!="race"||source.assetsEpoch.empty()||![s.liveEpoch isEqual:@(source.epoch.c_str())])
            return false;
        LiveFrame active=weatherFrame(source,s.displayedConditions.target);
        if(!matchesLiveAssets(s,active))return false;
        frame=std::move(active);
    }
    const auto visible=s.displayedConditions.target;
    s.nightActive=visible==Preset::Night&&source.night.available;
    s.fogActive=source.fog.available&&(visible==Preset::Fog||(source.fog.originalFog&&visible==Preset::Day));
    return !(source.fog.originalFog&&visible==Preset::Day&&!source.fog.available);
}

static id<MTLTexture> loadSky(const State &s,NSString *path) {
    MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:s.device];
    auto base=[loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:path]
                                        options:@{MTKTextureLoaderOptionSRGB:@NO} error:nil];
    return base;
}

@interface PreviewRenderer : NSObject<MTKViewDelegate> {
    PreviewRenderer *preparedAssets;
    @public std::unique_ptr<State> state;
}
- (instancetype)initWithScene:(NSString *)scene shader:(NSString *)shader replay:(NSString *)replay cars:(NSString *)cars report:(NSString *)report;
- (id<MTLCommandBuffer>)encodeTo:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable;
- (NSDictionary *)metrics;
- (void)writeReport;
- (void)writeMetrics:(NSDictionary *)metrics;
- (void)startLive:(NSString *)path input:(NSString *)input;
- (void)publishInput;
- (void)noteOriginalUnseen:(bool)unseen;
- (void)releaseInput;
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down;
- (void)pollLive;
- (void)takeState:(NSDictionary *)j;
- (void)updateFramebuffer:(const LiveFrame &)frame;
- (void)updateOverlays:(const LiveFrame &)frame;
- (void)requestLiveAssets:(const LiveFrame &)frame;
- (void)requestPainting:(const MenuHud::Values &)menu;
- (void)warmUp;
- (void)stopSession;
- (void)renderDrawable:(id<CAMetalDrawable>)drawable inView:(MTKView *)view callbackAt:(double)begin drawableWait:(double)wait;
- (void)setForeground:(BOOL)active;
@end
@implementation PreviewRenderer
- (instancetype)initWithScene:(NSString *)scene shader:(NSString *)shader replay:(NSString *)replay cars:(NSString *)cars report:(NSString *)report {
    self=[super init]; if (!self) return nil;
    state=std::make_unique<State>(); State &s=*state;
    s.shaderPath=shader;s.loadedWorldScene=scene;s.loadedCarsScene=cars;
    s.pressedKeys=[NSMutableSet set];s.pressedCodes=[NSMutableDictionary dictionary];s.pressCounts=[NSMutableDictionary dictionary];
    s.scenePath=scene;s.reportPath=report;s.sceneName=@"Screamer Rally";
    s.device=graphicsCard();
    if (!s.device) throw std::runtime_error("No Metal device available");
    s.queue=[s.device newCommandQueue];
    NSDictionary *j=jsonFile(scene);NSString *base=scene.stringByDeletingLastPathComponent;
    s.worldClock=readAnimationClock(j);
    // Exports that declare sidedness use the same per-face policy as live play.
    s.cullBackFaces=[j[@"cull_back_faces"] boolValue];
    s.sceneName=j[@"title"] ?: @"Screamer Rally track";
    id vertexInfo=j[@"vertices"],indexInfo=j[@"indices"];
    NSString *vertexName=[vertexInfo isKindOfClass:NSDictionary.class] ? vertexInfo[@"file"] : (vertexInfo ?: @"vertices.bin");
    NSString *indexName=[indexInfo isKindOfClass:NSDictionary.class] ? indexInfo[@"file"] : (indexInfo ?: @"indices.bin");
    NSData *v=[NSData dataWithContentsOfFile:assetPath(base,vertexName)],*i=[NSData dataWithContentsOfFile:assetPath(base,indexName)];
    if (!v.length || v.length%sizeof(Vertex) || !i.length || i.length%sizeof(uint32_t)) throw std::runtime_error("Invalid mesh buffer lengths");
    s.vertices=v.length/sizeof(Vertex);s.triangles=i.length/sizeof(uint32_t)/3;
    const uint32_t *indices=(const uint32_t *)i.bytes;
    for (NSUInteger n=0;n<i.length/4;n++) if (indices[n]>=s.vertices) throw std::runtime_error("Mesh index out of bounds");
    const Vertex *vv=(const Vertex *)v.bytes;
    for (NSUInteger n=0;n<s.vertices;n++) if (!std::isfinite(vv[n].x)||!std::isfinite(vv[n].y)||!std::isfinite(vv[n].z)) throw std::runtime_error("Non-finite mesh vertex");
    std::vector<float> normals=sceneNormals(j,base,s.vertices);
    s.normalBuffer=[s.device newBufferWithBytes:normals.data() length:normals.size()*sizeof(float) options:meshStorage(s.device)];
    s.vertexBuffer=[s.device newBufferWithBytes:v.bytes length:v.length options:meshStorage(s.device)];
    s.indexBuffer=[s.device newBufferWithBytes:i.bytes length:i.length options:meshStorage(s.device)];
    float3 lo=vector3(j[@"bounds"][@"min"]),hi=vector3(j[@"bounds"][@"max"]);
    s.center=(lo+hi)*0.5f;s.radius=std::max(simd_length(hi-lo)*0.5f,1.f);s.distance=s.radius*1.65f;
    size_t placementBudget=65536;
    for (NSDictionary *b in j[@"batches"]) {
        if(!j[@"cull_back_faces"]&&b[@"double_sided"])s.cullBackFaces=true;
        uint64_t first=[b[@"first_index"] unsignedLongLongValue],count=[b[@"index_count"] unsignedLongLongValue];
        if (!count || count%3 || first>i.length/4 || count>i.length/4-first || first>UINT32_MAX || count>UINT32_MAX) throw std::runtime_error("Invalid draw batch");
        NSInteger texture=[b[@"texture"] isKindOfClass:NSNumber.class] ? [b[@"texture"] integerValue] : -1;
        s.batches.push_back({(uint32_t)first,(uint32_t)count,texture,[b[@"alpha_test"] boolValue] ? 0.5f : 0.f});
        s.batches.back().blendMode=blendModeFromJSON(b);s.batches.back().blend=s.batches.back().blendMode!=BlendMode::Opaque;
        float3 low={INFINITY,INFINITY,INFINITY},high={-INFINITY,-INFINITY,-INFINITY};
        for(uint64_t n=first;n<first+count;n++){const Vertex &vertex=vv[indices[n]];float3 point={vertex.x,vertex.y,vertex.z};low=simd_min(low,point);high=simd_max(high,point);}
        s.batches.back().center=(low+high)*.5f;
        s.batches.back().s1Reflection=s1ReflectionBatch(b,j);s.batches.back().doubleSided=[b[@"double_sided"] boolValue];
        auto &world=s.batches.back();
        world.grandstand=isGrandstand(b);
        world.placements=placementFrames(b[@"transform_frames"],placementBudget);
        world.animationTextures=textureFrames(b[@"animation_textures"],[j[@"textures"] count],0);
        if(b[@"animation"])world.animation=integerField(b[@"animation"]);
        world.ground=facesUp(world,vv,indices);
        if(s.batches.back().s1Reflection)s.batches.back().reflectionTextures=reflectionTextures(b,[j[@"textures"] count],0);
    }
    if (s.batches.empty()) s.batches.push_back({0,(uint32_t)(i.length/4),-1,0});
    s.textures=[NSMutableArray array];MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:s.device];
    // World, dynamic and night materials can point at different palettes.
    // Key by content so matching tables across scene folders share one buffer.
    NSMutableDictionary<NSData *,id<MTLBuffer>> *paletteCache=[NSMutableDictionary dictionary];
    auto appendTexture=[&](id metadata,NSString *folder,id<MTLTexture> loaded) {
        if(loaded){
            [s.textures addObject:loaded];
            return;
        }
        NSUInteger w=[metadata[@"width"] unsignedIntegerValue],h=[metadata[@"height"] unsignedIntegerValue];
        NSData *mask=[NSData dataWithContentsOfFile:assetPath(folder,metadata[@"smg_rows"])];
        S1Palette::validateRows(static_cast<const uint8_t *>(mask.bytes),mask.length,w,h);
        NSData *table=[NSData dataWithContentsOfFile:assetPath(folder,metadata[@"smg_table"])];
        if(table.length!=S1Palette::tableBytes)throw std::runtime_error("Missing Screamer palette data");
        id<MTLBuffer> buffer=paletteCache[table];
        if(!buffer){
            if(paletteCache.count>=6)throw std::runtime_error("Too many Screamer track palettes");
            buffer=[s.device newBufferWithLength:sizeof(S1Palette::Table) options:MTLResourceStorageModeShared];
            if(!buffer)throw std::runtime_error("Could not allocate Screamer palette");
            S1Palette::build(*static_cast<S1Palette::Table *>(buffer.contents),
                             static_cast<const uint8_t *>(table.bytes),table.length);
            paletteCache[table]=buffer;
        }
        auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:w height:h mipmapped:NO];
        descriptor.storageMode=uploadStorage(s.device);
        id<MTLTexture> texture=[s.device newTextureWithDescriptor:descriptor];
        if(!texture)throw std::runtime_error("Could not allocate Screamer effect mask");
        [texture replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:mask.bytes bytesPerRow:w];
        s.paletteTables[(NSInteger)s.textures.count]=buffer;
        [s.textures addObject:texture];
    };
    auto appendTextures=[&](NSArray *items,NSString *folder) {
        auto loaded=loadSceneTextures(items,folder,s.device,loader);
        for(size_t n=0;n<loaded.size();++n)appendTexture(items[n],folder,loaded[n]);
    };
    appendTextures(j[@"textures"],base);
    std::future<RallyGround::Map> groundMap;
    if(hdTracksRequested && [s.sceneName isEqual:@"Screamer Rally: captured original track"]){
        for(auto &batch:s.batches){
            if(!rallyTerrain(batch,vv,indices) || (NSUInteger)batch.texture>=s.textures.count)continue;
            auto map=s.textures[(NSUInteger)batch.texture];
            if(map.width<32 || map.height<32)continue;
            batch.groundDetail=true;
            ++s.hdTerrainBatches;
        }
        s.grains=rallyGrains(rallyTrack(j),j,s.batches,loader);
        groundMap=rallyGroundMap(s.grains,s.batches,vv,indices);
    }
    for(const Batch &b:s.batches)if(b.texture>=0 && b.texture>=(NSInteger)s.textures.count)throw std::runtime_error("Texture index out of bounds");
    if(cars){
        s.carsPath=cars;NSDictionary *cj=jsonFile(cars);s.independentParts=[cj[@"statistics"][@"dynamic_part_instances"] unsignedIntegerValue]>0;NSString *carBase=cars.stringByDeletingLastPathComponent;
        s.carClock=readAnimationClock(cj);
        NSArray *instances=cj[@"dynamic_instances"];
        if(![instances isKindOfClass:NSArray.class]||instances.count<1||instances.count>256)throw std::runtime_error("Invalid car instance table");
        std::map<std::string,NSInteger> instanceIndices;
        NSArray *effects=cj[@"effect_instances"]?:@[];
        if(![effects isKindOfClass:NSArray.class]||effects.count>384)throw std::runtime_error("Invalid effect pool");
        for(NSDictionary *instance in [instances arrayByAddingObjectsFromArray:effects]){
            if(![instance isKindOfClass:NSDictionary.class]||![instance[@"id"] isKindOfClass:NSString.class])throw std::runtime_error("Invalid car instance ID");
            std::string id=[instance[@"id"] UTF8String];
            if(id.empty()||id.size()>128||instanceIndices.count(id))throw std::runtime_error("Duplicate/invalid car instance ID");
            instanceIndices[id]=(NSInteger)s.cars.size();s.cars.push_back({id,poseFromJSON(instance),s.cars.size()>=instances.count});
        }
        NSData *cv=[NSData dataWithContentsOfFile:assetPath(carBase,cj[@"vertices"][@"file"])],*ci=[NSData dataWithContentsOfFile:assetPath(carBase,cj[@"indices"][@"file"])];
        if(!cv.length||cv.length%sizeof(Vertex)||!ci.length||ci.length%4||ci.length/4%3)throw std::runtime_error("Invalid car mesh buffer lengths");
        uint64_t vertexBase=s.vertices,indexBase=i.length/4;
        if(vertexBase+cv.length/sizeof(Vertex)>UINT32_MAX)throw std::runtime_error("Combined mesh too large");
        s.articulatedCars=std::any_of(s.cars.begin(),s.cars.end(),[](const auto &car){return !car.captured.parts.empty();});
        const Vertex *carVertices=(const Vertex *)cv.bytes;
        for(NSUInteger n=0;n<cv.length/sizeof(Vertex);n++)if(!std::isfinite(carVertices[n].x)||!std::isfinite(carVertices[n].y)||!std::isfinite(carVertices[n].z))throw std::runtime_error("Nonfinite car vertex");
        const uint32_t *carIndices=(const uint32_t *)ci.bytes;std::vector<uint32_t> adjusted;
        for(NSUInteger n=0;n<ci.length/4;n++){if(carIndices[n]>=cv.length/sizeof(Vertex))throw std::runtime_error("Car index out of bounds");adjusted.push_back((uint32_t)vertexBase+carIndices[n]);}
        NSMutableData *combinedVertices=[v mutableCopy],*combinedIndices=[i mutableCopy];
        [combinedVertices appendData:cv];[combinedIndices appendBytes:adjusted.data() length:adjusted.size()*4];
        s.vertexBuffer=[s.device newBufferWithBytes:combinedVertices.bytes length:combinedVertices.length options:meshStorage(s.device)];
        s.indexBuffer=[s.device newBufferWithBytes:combinedIndices.bytes length:combinedIndices.length options:meshStorage(s.device)];
        auto carNormals=sceneNormals(cj,carBase,cv.length/sizeof(Vertex));normals.insert(normals.end(),carNormals.begin(),carNormals.end());
        s.vertices+=cv.length/sizeof(Vertex);s.carTriangles=ci.length/12;s.triangles+=s.carTriangles;
        NSInteger textureBase=(NSInteger)s.textures.count;
        appendTextures(cj[@"textures"],carBase);
        const auto installed=installRallyCarTextures(cj,textureBase,s.textures,s.queue);
        s.hdCarTextures=installed.size();
        const size_t firstCar=s.batches.size();
        NSSet *wheelWells=s.independentParts?s1WheelWellIDs(cj):nil;
        for(NSDictionary *batch in cj[@"batches"]){
            uint64_t first=[batch[@"first_index"] unsignedLongLongValue],count=[batch[@"index_count"] unsignedLongLongValue];
            if(!count||count%3||first>ci.length/4||count>ci.length/4-first||indexBase+first>UINT32_MAX||count>UINT32_MAX)throw std::runtime_error("Invalid car draw batch");
            NSString *name=batch[@"instance_id"];
            if(![name isKindOfClass:NSString.class]||!instanceIndices.count(name.UTF8String))throw std::runtime_error("Car batch references unknown instance");
            NSInteger texture=[batch[@"texture"] isKindOfClass:NSNumber.class]?[batch[@"texture"] integerValue]:-1;
            if(texture< -1||texture>=(NSInteger)[cj[@"textures"] count])throw std::runtime_error("Car texture index out of bounds");
            BlendMode blendMode=blendModeFromJSON(batch);bool blend=blendMode!=BlendMode::Opaque;
            float3 low={INFINITY,INFINITY,INFINITY},high={-INFINITY,-INFINITY,-INFINITY};
            for(uint64_t n=first;n<first+count;n++){const Vertex &vv=carVertices[carIndices[n]];float3 point={vv.x,vv.y,vv.z};low=simd_min(low,point);high=simd_max(high,point);}
            s.batches.push_back({(uint32_t)(indexBase+first),(uint32_t)count,texture<0?-1:textureBase+texture,
                [batch[@"alpha_test"] boolValue]?.5f:0.f,blend,instanceIndices[name.UTF8String],(low+high)*.5f});
            s.batches.back().s1Reflection=s1ReflectionBatch(batch,cj);s.batches.back().doubleSided=[batch[@"double_sided"] boolValue];
            s.batches.back().blendMode=blendMode;
            auto &b=s.batches.back();
            NSString *effect=batch[@"effect"];
            if(hdTracksRequested)b.rallyEffect=rallyEffectRole(effect,blendMode);
            b.decalBias=decalDepthBias(effect,blendMode,high-low);
            b.layerBias=particleDepthBias(effect,blendMode,high-low);
            // The original backing panels protrude up to 24 units past
            // the rims. Recess only their depth, leaving tire poses intact.
            if (!blend && texture<0 && [wheelWells containsObject:name] &&
                [batch[@"source_material_type"] intValue]==0x80) b.layerBias=-32.f;
            // Some S1 tires have a solid cap exactly coplanar with the
            // spinning, alpha-tested rim. Resolve ties on the rim side.
            if (s.independentParts && b.alphaTest && texture>=0 && !blend &&
                s.cars.at(b.instance).captured.wheel) b.layerBias=.5f;
            if(b.decalBias||[effect isEqual:@"smoke"]||s.cars.at(b.instance).captured.billboard)b.doubleSided=true;
            if(batch[@"part_slot"]){
                b.partSlot=integerField(batch[@"part_slot"],0,64);
                if(!s.cars.at(b.instance).captured.parts.count(b.partSlot))throw std::runtime_error("Missing original car part");
                NSArray *names=(NSUInteger)b.instance<instances.count?instances[b.instance][@"part_names"]:nil;
                b.gear=[names isKindOfClass:NSArray.class] && (NSUInteger)b.partSlot<names.count && runningGear(names[b.partSlot]);
            }
            b.animationTextures=textureFrames(batch[@"animation_textures"],[cj[@"textures"] count],textureBase);
            if(s.batches.back().s1Reflection)s.batches.back().reflectionTextures=reflectionTextures(batch,[cj[@"textures"] count],textureBase);
        }
        s.hdPanes=prepareRallyGlass(s.batches,firstCar,(const Vertex *)combinedVertices.bytes,
                                    (const uint32_t *)combinedIndices.bytes,normals,installed);
        // The windows are matched on the original corners, so the shape follows.
        if(hdTracksRequested && [cj[@"title"] isKindOfClass:NSString.class] && [cj[@"title"] hasPrefix:@"Screamer Rally:"])
            s.reshapedCars=reshapeRallyCars(s.batches,firstCar,cj,carBase,instances,textureBase,combinedVertices,combinedIndices,normals);
        if(s.reshapedCars){
            const NSUInteger total=combinedVertices.length/sizeof(Vertex),faces=combinedIndices.length/12;
            s.vertices=total;s.carTriangles+=faces-s.triangles;s.triangles=faces;
            s.vertexBuffer=[s.device newBufferWithBytes:combinedVertices.bytes length:combinedVertices.length options:meshStorage(s.device)];
            s.indexBuffer=[s.device newBufferWithBytes:combinedIndices.bytes length:combinedIndices.length options:meshStorage(s.device)];
        }
        if(!installed.empty()){
            std::set<std::pair<NSInteger,int>> faces;
            for(size_t i=firstCar;i<s.batches.size();++i){
                const auto &b=s.batches[i];
                if(b.partSlot>=0 && b.alphaTest && installed.count(b.texture))
                    faces.emplace(b.instance,b.partSlot);
            }
            for(size_t i=firstCar;i<s.batches.size();++i){
                auto &b=s.batches[i];
                if(b.texture>=0 || b.partSlot<0 || b.blend || b.instance<0 ||
                   (NSUInteger)b.instance>=instances.count)continue;
                NSArray *names=instances[b.instance][@"part_names"];
                int slot=pairedWheelFace(names,b.partSlot,s.cars[b.instance].captured);
                if(slot<0 || !faces.count({b.instance,slot}))continue;
                // Rally tire meshes start at the axle and extend along local ±X.
                float width=std::abs(b.center.x)*2.f;
                if(width<20 || width>160)continue;
                b.treadFace=slot;b.treadWidth=width;s.hdTreads++;
            }
        }
        s.normalBuffer=[s.device newBufferWithBytes:normals.data() length:normals.size()*sizeof(float) options:meshStorage(s.device)];
    }
    separateWindowTint(s.batches);
    for(const auto &batch:s.batches)if(batch.s1Reflection)s.reflectionTriangles+=batch.count/3;
    MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
    s.whiteTexture=[s.device newTextureWithDescriptor:td];uint32_t white=0xffffffff;
    [s.whiteTexture replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:&white bytesPerRow:4];
    // Matched frames retain approximately 61% of the backdrop under the strip.
    const uint8_t shade[4]={0,0,0,100};
    s.stripShade=[s.device newTextureWithDescriptor:td];
    [s.stripShade replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:shade bytesPerRow:4];
    NSError *error=nil;NSString *source=[NSString stringWithContentsOfFile:shader encoding:NSUTF8StringEncoding error:&error];
    // Only the first Screamer's indexed smoke reads the render target inside a
    // shader, which Apple GPUs alone support. Leave it out elsewhere.
    MTLCompileOptions *shaderOptions=[MTLCompileOptions new];
    if(![s.device supportsFamily:MTLGPUFamilyApple1])shaderOptions.preprocessorMacros=@{@"SCREAMER_NO_FRAMEBUFFER_FETCH":@1};
    id<MTLLibrary> library=source ? shaderLibrary(s.device,source,shaderOptions,&error) : nil;
    if (!library) throw std::runtime_error([[NSString stringWithFormat:@"Metal shader compilation failed: %@",error.localizedDescription] UTF8String]);
    s.scenery=prepareRallyScenery(j,s.batches,s.textures,s.queue,library,loader);
    if(groundMap.valid())rallyShade(s.grains,groundMap.get(),s.device);
    MTLRenderPipelineDescriptor *pd=[MTLRenderPipelineDescriptor new];pd.label=@"Rally world";
    pd.vertexFunction=[library newFunctionWithName:@"worldVertex"];pd.fragmentFunction=[library newFunctionWithName:@"worldFragment"];
    pd.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;pd.depthAttachmentPixelFormat=pd.stencilAttachmentPixelFormat=depthFormat;
    MTLVertexDescriptor *vd=[MTLVertexDescriptor vertexDescriptor];
    vd.attributes[0].format=MTLVertexFormatFloat3;vd.attributes[0].offset=0;vd.attributes[0].bufferIndex=0;
    vd.attributes[1].format=MTLVertexFormatFloat2;vd.attributes[1].offset=12;vd.attributes[1].bufferIndex=0;
    vd.attributes[2].format=MTLVertexFormatFloat4;vd.attributes[2].offset=20;vd.attributes[2].bufferIndex=0;
    vd.attributes[3].format=MTLVertexFormatFloat3;vd.attributes[3].offset=0;vd.attributes[3].bufferIndex=2;
    vd.layouts[2].stride=12;
    vd.layouts[0].stride=sizeof(Vertex);pd.vertexDescriptor=vd;
    s.pipeline=[s.device newRenderPipelineStateWithDescriptor:pd error:&error];
    if (!s.pipeline) throw std::runtime_error(error.localizedDescription.UTF8String);
    // The same picture without its colors, to mark surfaces in the stencil.
    pd.colorAttachments[0].writeMask=MTLColorWriteMaskNone;
    s.markPipeline=[s.device newRenderPipelineStateWithDescriptor:pd error:&error];
    pd.colorAttachments[0].writeMask=MTLColorWriteMaskAll;
    if(!s.markPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    if(!s.grains.empty()){
        MTLRenderPipelineDescriptor *terrain=[pd copy];
        terrain.fragmentFunction=[library newFunctionWithName:@"rallySurfaceFragment"];
        s.terrainPipeline=[s.device newRenderPipelineStateWithDescriptor:terrain error:&error];
        if(!s.terrainPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
        MTLSamplerDescriptor *tile=[MTLSamplerDescriptor new];
        tile.minFilter=tile.magFilter=MTLSamplerMinMagFilterLinear;
        tile.mipFilter=MTLSamplerMipFilterLinear;
        tile.sAddressMode=tile.tAddressMode=MTLSamplerAddressModeRepeat;
        tile.maxAnisotropy=8;
        s.terrainSampler=[s.device newSamplerStateWithDescriptor:tile];
    }
    if(s.hdPanes){
        MTLRenderPipelineDescriptor *glass=[pd copy];
        [glass setVertexFunction:[library newFunctionWithName:@"rallyGlassVertex"]];
        [glass setFragmentFunction:[library newFunctionWithName:@"rallyGlassFragment"]];
        s.glassPipeline=[s.device newRenderPipelineStateWithDescriptor:glass error:&error];
        if(!s.glassPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    }
    for(BlendMode mode:{BlendMode::Alpha,BlendMode::Modulate2x,BlendMode::SourceColor,BlendMode::Additive,BlendMode::Multiply}){
        configureBlend(pd.colorAttachments[0],mode);
        id<MTLRenderPipelineState> pipeline=[s.device newRenderPipelineStateWithDescriptor:pd error:&error];
        if(!pipeline)throw std::runtime_error(error.localizedDescription.UTF8String);s.blendPipelines[mode]=pipeline;
    }
    if(!s.paletteTables.empty()){
        pd.label=@"Screamer indexed smoke and shadows";
        pd.colorAttachments[0].blendingEnabled=NO;
        pd.fragmentFunction=[library newFunctionWithName:@"s1PaletteFragment"];
        s.palettePipeline=[s.device newRenderPipelineStateWithDescriptor:pd error:&error];
        if(!s.palettePipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    }
    MTLRenderPipelineDescriptor *fp=[MTLRenderPipelineDescriptor new];
    fp.vertexFunction=[library newFunctionWithName:@"framebufferVertex"];fp.fragmentFunction=[library newFunctionWithName:@"framebufferFragment"];
    fp.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;fp.depthAttachmentPixelFormat=fp.stencilAttachmentPixelFormat=depthFormat;
    s.framebufferPipeline=[s.device newRenderPipelineStateWithDescriptor:fp error:&error];if(!s.framebufferPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    MTLRenderPipelineDescriptor *clear=[fp copy];
    clear.vertexFunction=[library newFunctionWithName:@"farthestVertex"];clear.fragmentFunction=[library newFunctionWithName:@"farthestFragment"];
    clear.colorAttachments[0].writeMask=MTLColorWriteMaskNone;
    s.clearDepthPipeline=[s.device newRenderPipelineStateWithDescriptor:clear error:&error];
    if(!s.clearDepthPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    if(hdTracksRequested){
        // These pipelines belong to the renderer, including the bootstrap
        // scene. Availability must not depend on a track having loaded yet.
        auto hd=[&](NSString *name){
            MTLRenderPipelineDescriptor *pass=[fp copy];
            pass.fragmentFunction=[library newFunctionWithName:name];
            return pass.fragmentFunction?[s.device newRenderPipelineStateWithDescriptor:pass error:nil]:nil;
        };
        s.interior=rallyTile(@"interior.png",loader,false);
        id<MTLFunction> capture=[library newFunctionWithName:@"rallyCaptureScenery"];
        if(capture)s.captureScenery=[s.device newComputePipelineStateWithFunction:capture error:nil];
        s.hdMenu=hd(@"rallyMenuFragment");
        s.hdResolve=hd(@"rallyResolve");
    }
    fp.fragmentFunction=[library newFunctionWithName:@"overlayFragment"];
    fp.colorAttachments[0].blendingEnabled=YES;
    fp.colorAttachments[0].sourceRGBBlendFactor=MTLBlendFactorOne;fp.colorAttachments[0].destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
    fp.colorAttachments[0].sourceAlphaBlendFactor=MTLBlendFactorOne;fp.colorAttachments[0].destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
    s.overlayPipeline=[s.device newRenderPipelineStateWithDescriptor:fp error:&error];if(!s.overlayPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    if(hdTracksRequested){
        MTLRenderPipelineDescriptor *pass=[fp copy];
        pass.fragmentFunction=[library newFunctionWithName:@"rallyOverlayFragment"];
        if(pass.fragmentFunction)s.hdOverlay=[s.device newRenderPipelineStateWithDescriptor:pass error:nil];
    }
    {
        MTLRenderPipelineDescriptor *pass=[fp copy];
        pass.vertexFunction=[library newFunctionWithName:@"raceHudVertex"];pass.fragmentFunction=[library newFunctionWithName:@"raceHudFragment"];
        if(pass.vertexFunction && pass.fragmentFunction)s.race.pipeline=[s.device newRenderPipelineStateWithDescriptor:pass error:nil];
        pass=[fp copy];pass.fragmentFunction=[library newFunctionWithName:@"menuPictureFragment"];
        if(pass.fragmentFunction)s.pages.picture=[s.device newRenderPipelineStateWithDescriptor:pass error:nil];
        pass.fragmentFunction=[library newFunctionWithName:@"menuBackdropFragment"];pass.colorAttachments[0].blendingEnabled=NO;
        if(pass.fragmentFunction)s.pages.backdrop=[s.device newRenderPipelineStateWithDescriptor:pass error:nil];
    }
    fp.fragmentFunction=[library newFunctionWithName:@"dashboardSideFragment"];
    s.dashboardPipeline=[s.device newRenderPipelineStateWithDescriptor:fp error:&error];
    if(!s.dashboardPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    fp.colorAttachments[0].blendingEnabled=NO;fp.fragmentFunction=[library newFunctionWithName:@"backgroundFragment"];
    s.skyPipeline=[s.device newRenderPipelineStateWithDescriptor:fp error:&error];if(!s.skyPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    fp.fragmentFunction=[library newFunctionWithName:@"framebufferFragment"];
    fp.depthAttachmentPixelFormat=fp.stencilAttachmentPixelFormat=MTLPixelFormatInvalid;
    s.presentationPipeline=[s.device newRenderPipelineStateWithDescriptor:fp error:&error];if(!s.presentationPipeline)throw std::runtime_error(error.localizedDescription.UTF8String);
    MTLDepthStencilDescriptor *dd=[MTLDepthStencilDescriptor new];dd.depthCompareFunction=MTLCompareFunctionLessEqual;dd.depthWriteEnabled=YES;
    auto surfaces=[&](MTLCompareFunction compare,uint32_t read,uint32_t write)->id<MTLDepthStencilState>{
        MTLStencilDescriptor *test=[MTLStencilDescriptor new];
        test.stencilCompareFunction=compare;test.readMask=read;test.writeMask=write;
        test.depthStencilPassOperation=write?MTLStencilOperationReplace:MTLStencilOperationKeep;
        dd.frontFaceStencil=test;dd.backFaceStencil=test;
        return [s.device newDepthStencilStateWithDescriptor:dd];
    };
    s.depthState=surfaces(MTLCompareFunctionAlways,0xff,0xff);
    // Anywhere but on the body of the same car. The name of a body in the
    // lower bits stays, since a test and the value it writes are one number.
    s.gearState=surfaces(MTLCompareFunctionNotEqual,CarSurface|0x0f,CarSurface|ReflectiveSurface);
    dd.depthWriteEnabled=NO;
    s.sunkState=surfaces(MTLCompareFunctionEqual,SurfaceKind,SunkSurface);
    // Marks and shadows belong on the ground, also where a tire stands in it.
    s.decalState=surfaces(MTLCompareFunctionEqual,CarSurface,0);
    s.overReflectionState=surfaces(MTLCompareFunctionEqual,SurfaceOwner,0);
    s.besideReflectionState=surfaces(MTLCompareFunctionNotEqual,SurfaceOwner,0);
    dd.depthWriteEnabled=YES;dd.depthCompareFunction=MTLCompareFunctionAlways;
    s.clearSunkState=surfaces(MTLCompareFunctionEqual,SunkSurface,0);
    dd.depthWriteEnabled=NO;dd.depthCompareFunction=MTLCompareFunctionLessEqual;
    dd.frontFaceStencil=nil;dd.backFaceStencil=nil;
    s.blendDepthState=[s.device newDepthStencilStateWithDescriptor:dd];
    // For backgrounds and overlays. AMD's driver crashes when it is given nil instead.
    dd.depthCompareFunction=MTLCompareFunctionAlways;s.flatDepthState=[s.device newDepthStencilStateWithDescriptor:dd];
    MTLSamplerDescriptor *sd=[MTLSamplerDescriptor new];sd.minFilter=MTLSamplerMinMagFilterLinear;sd.magFilter=MTLSamplerMinMagFilterLinear;sd.mipFilter=MTLSamplerMipFilterLinear;sd.sAddressMode=MTLSamplerAddressModeClampToEdge;sd.tAddressMode=MTLSamplerAddressModeClampToEdge;s.sampler=[s.device newSamplerStateWithDescriptor:sd];
    if(hdTracksRequested){
        MTLSamplerDescriptor *road=[sd copy];
        road.maxAnisotropy=8;
        s.roadSampler=[s.device newSamplerStateWithDescriptor:road];
    }
    sd.mipFilter=MTLSamplerMipFilterNotMipmapped;
    s.grandstandSampler=[s.device newSamplerStateWithDescriptor:sd];
    sd.mipFilter=MTLSamplerMipFilterLinear;
    sd.sAddressMode=MTLSamplerAddressModeRepeat;sd.tAddressMode=MTLSamplerAddressModeRepeat;s.skySampler=[s.device newSamplerStateWithDescriptor:sd];
    if (replay) {
        NSDictionary *r=jsonFile(replay);double previous=-1;
        if (![r[@"schema"] isEqual:@"screamer-replay/v1"] || ![r[@"coordinates"] isEqual:@"game-x-left-y-up-z-back"])
            throw std::runtime_error("Unsupported replay coordinate contract");
        if(![r[@"samples"] isKindOfClass:NSArray.class]||[r[@"samples"] count]>100000)throw std::runtime_error("Invalid/oversized replay sample table");
        bool separateActors=[r[@"actor_timeline"] isEqual:@"captured_samples"];
        if(r[@"cull_back_faces"])s.cullBackFaces=[r[@"cull_back_faces"] boolValue];
        auto readActors=[&](NSDictionary *sample,CameraSample &frame,const std::vector<CameraSample> &previousFrames){
            id poses=sample[@"instances"];
            if(poses&&![poses isKindOfClass:NSArray.class])throw std::runtime_error("Invalid replay instance table");
            if([poses count]>1024)throw std::runtime_error("Oversized replay instance table");
            for(NSDictionary *pose in poses){
                if(![pose isKindOfClass:NSDictionary.class]||![pose[@"id"] isKindOfClass:NSString.class])throw std::runtime_error("Invalid replay instance");
                std::string id=[pose[@"id"] UTF8String];if(frame.cars.count(id))throw std::runtime_error("Duplicate replay instance ID");
                frame.cars.emplace(id,poseFromJSON(pose));s.carPoseSamples++;
            }
            if(!previousFrames.empty())learnWheelRates(previousFrames.back(),frame);
        };
        const auto recorded=recordedClocks(r[@"captured_samples"]);
        for (NSDictionary *sample in r[@"samples"]) {
            if(![sample isKindOfClass:NSDictionary.class]||![sample[@"camera"] isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid replay sample/camera");
            if(![sample[@"t"] isKindOfClass:NSNumber.class])throw std::runtime_error("Replay time must be numeric");
            double t=[sample[@"t"] doubleValue];NSDictionary *c=sample[@"camera"];NSArray *matrix=c[@"rotation"];
            if (!std::isfinite(t)||t<0||t<=previous||![matrix isKindOfClass:NSArray.class]||matrix.count!=9) throw std::runtime_error("Invalid replay time or camera matrix");
            simd::float3x3 rot;
            for (int col=0;col<3;col++) for (int row=0;row<3;row++) {
                if(![matrix[row*3+col] isKindOfClass:NSNumber.class])throw std::runtime_error("Camera rotation must be numeric");
                float value=[matrix[row*3+col] floatValue];
                if(!std::isfinite(value))throw std::runtime_error("Non-finite replay camera rotation");
                rot.columns[col][row]=-value;
            }
            simd::float3x3 identity=simd_transpose(rot)*rot;
            float error=0;
            for(int col=0;col<3;col++) for(int row=0;row<3;row++) error=std::max(error,fabsf(identity.columns[col][row]-(col==row ? 1.f : 0.f)));
            if (!std::isfinite(error)||error>.01f||fabsf(simd_determinant(rot)-1)>.01f)
                throw std::runtime_error("Replay camera must contain a finite orthogonal rotation");
            if (s.replay.empty()) {
                NSDictionary *p=c[@"projection"];
                if(![p isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid camera projection object");
                float values[7];NSArray *keys=@[@"width",@"height",@"fx",@"fy",@"cx",@"cy",@"near"];
                for(int n=0;n<7;n++) { if(![p[keys[n]] isKindOfClass:NSNumber.class])throw std::runtime_error("Projection must be numeric");values[n]=[p[keys[n]] floatValue];if(!std::isfinite(values[n]))throw std::runtime_error("Invalid replay projection"); }
                if(values[0]<=0||values[1]<=0||values[2]<=0||values[3]<=0||values[6]<=0)throw std::runtime_error("Invalid replay projection scale");
                s.projection={values[0],values[1],values[2],values[3],values[4],values[5],values[6]};
            }
            CameraSample frame{t,vector3(c[@"position"]),rot,{}};
            frame.animationClock=replayClock(sample,recorded);
            if(!separateActors)readActors(sample,frame,s.replay);
            s.replay.push_back(std::move(frame));previous=t;
        }
        if (s.replay.size()<2) throw std::runtime_error("Replay requires at least two camera samples");
        if(separateActors){
            NSArray *captured=r[@"captured_samples"];
            if(![captured isKindOfClass:NSArray.class]||captured.count<2||captured.count>10000)
                throw std::runtime_error("Invalid actor capture count");
            double last=-1;
            for(NSDictionary *sample in captured){
                if(![sample isKindOfClass:NSDictionary.class]||![sample[@"t"] isKindOfClass:NSNumber.class]||
                   ![sample[@"instances"] isKindOfClass:NSArray.class])
                    throw std::runtime_error("Missing actor capture");
                CameraSample frame{};
                frame.t=[sample[@"t"] doubleValue];
                if(!std::isfinite(frame.t)||frame.t<0||frame.t<=last)
                    throw std::runtime_error("Invalid actor capture time");
                last=frame.t;
                frame.animationClock=replayClock(sample,recorded);
                readActors(sample,frame,s.replayActors);
                s.replayActors.push_back(std::move(frame));
            }
            if(s.replayActors.front().t!=s.replay.front().t||last!=s.replay.back().t)
                throw std::runtime_error("Actor and camera capture intervals disagree");
        }
    }
    return self;
}
- (void)startLive:(NSString *)path input:(NSString *)input {
    State &s=*state;s.livePath=path;s.inputPath=input;s.followReplay=true;s.replay.clear();s.replayActors.clear();
    __weak PreviewRenderer *weakSelf=self;
    auto priority=dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INITIATED,0);
    dispatch_queue_t queue=dispatch_queue_create("local.screamer.live-state-reader",priority);
    s.livePoller=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,queue);
    dispatch_source_set_timer(s.livePoller,DISPATCH_TIME_NOW,10*NSEC_PER_MSEC,2*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(s.livePoller,^{@autoreleasepool{PreviewRenderer *r=weakSelf;if(r)[r pollLive];}});dispatch_resume(s.livePoller);
    s.files=dispatch_queue_create("local.screamer.files",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    s.channel=[[LiveChannel alloc] initOnQueue:queue received:^(NSData *message){
        PreviewRenderer *r=weakSelf;
        id j=r?[NSJSONSerialization JSONObjectWithData:message options:0 error:nil]:nil;
        if([j isKindOfClass:NSDictionary.class])[r takeState:j];
    }];
    s.inputHeartbeat=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    dispatch_source_set_timer(s.inputHeartbeat,DISPATCH_TIME_NOW,100*NSEC_PER_MSEC,10*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(s.inputHeartbeat,^{PreviewRenderer *r=weakSelf;if(r)[r publishInput];});dispatch_resume(s.inputHeartbeat);
}
- (void)pollLive {
    // Everything comes through the socket once the bridge has found it.
    State &s=*state;if(s.channel.connected)return;
    try{
        if(![NSFileManager.defaultManager fileExistsAtPath:s.livePath])return;
        NSDictionary *j=jsonFile(s.livePath,&s.lastLiveData);
        if(j)[self takeState:j];
    }catch(const std::exception &error){std::lock_guard<std::mutex> guard(s.liveLock);s.liveParseErrors++;s.liveParseProblem=error.what();}
}
- (void)takeState:(NSDictionary *)j {
    State &s=*state;
    try{
        LiveFrame frame=liveFrameFromJSON(j,s.livePath.stringByDeletingLastPathComponent);
        std::lock_guard<std::mutex> guard(s.liveLock);
        if(!s.liveFrames.empty()&&s.liveFrames.back().epoch==frame.epoch&&s.liveFrames.back().seq>=frame.seq)return;
        if(s.liveFrames.empty()||s.liveFrames.back().epoch!=frame.epoch){s.liveFrames.clear();s.liveClockInitialized=false;}
        if(!s.liveClockInitialized){double difference=nowSeconds()-frame.publishedAt;s.liveClockOffset=fabs(difference)<5?0:difference;s.liveClockInitialized=true;}
        if(!s.liveFrames.empty()&&frame.sampleAt<s.liveFrames.back().sampleAt)throw std::runtime_error("Live sample time moved backwards");
        if(frame.rally){
            // The same step can come several times, with something else that is new.
            if(frame.sampleAt!=s.placedAt){
                s.place=s.timeLine.place(frame.status=="race"?frame.gameClock:-1,frame.sampleAt);
                const double arrived=nowSeconds(),since=arrived-s.steppedAt;
                s.playback.step(s.place,arrived);
                s.placedAt=frame.sampleAt;s.steppedAt=arrived;
                if(frame.status=="race" && frame.gameClock>0 && !frame.menu && since<.5){
                    s.raceSteps++;s.lateSteps+=since>.045;s.longestStep=std::max(s.longestStep,since);
                }
            }
            frame.pose.t=s.place;
        }
        // Never blend a bumper camera with a frame where its car was visible.
        if(!s.liveFrames.empty()&&(frame.hiddenInstanceIds!=s.liveFrames.back().hiddenInstanceIds||
                frame.rearHidden!=s.liveFrames.back().rearHidden||frame.cameraMode!=s.liveFrames.back().cameraMode||
                frame.split!=s.liveFrames.back().split||frame.secondMode!=s.liveFrames.back().secondMode||
                frame.screamerHudMode!=s.liveFrames.back().screamerHudMode||
                frame.assetsEpoch!=s.liveFrames.back().assetsEpoch||frame.mode!=s.liveFrames.back().mode))
            s.liveFrames.clear();
        if(!s.liveFrames.empty())learnWheelRates(s.liveFrames.back().pose,frame.pose);
        if(!s.liveFrames.empty()&&frame.sampleAt==s.liveFrames.back().sampleAt)s.liveFrames.back()=std::move(frame);
        else s.liveFrames.push_back(std::move(frame));
        while(s.liveFrames.size()>8)s.liveFrames.pop_front();s.liveStates++;
    }catch(const std::exception &error){std::lock_guard<std::mutex> guard(s.liveLock);s.liveParseErrors++;s.liveParseProblem=error.what();}
}
- (void)publishInput {
    State &s=*state;if(!s.livePath||!s.inputPath||!s.liveEpoch.length)return;
    const bool seen=s.liveNative&&!s.originalView&&!s.sessionStopping;
    NSDictionary *j=@{@"schema":@"screamer-input/v1",@"epoch":s.liveEpoch,@"seq":@(++s.inputSeq),
        @"published_monotonic_ns":@((uint64_t)(nowSeconds()*1e9)),@"focused":@(s.inputFocused),
        @"native_renderer_ready":@(seen),@"original_unseen":@(seen&&s.originalUnseen),@"native_assets_ready":@(s.liveAssetsReady&&!s.sessionStopping),@"native_assets_epoch":s.loadedAssetsEpoch?:@"",@"native_render_requested":@(!s.originalView),
        @"own_instruments":@(s.race.ready()&&!s.originalView&&!s.sessionStopping),@"language":RaceHud::german?@"de":@"en",
        @"pressed_keys":s.inputFocused?[[s.pressedKeys allObjects] sortedArrayUsingSelector:@selector(compare:)]:@[],@"press_counts":[s.pressCounts copy]};
    NSData *data=[NSJSONSerialization dataWithJSONObject:j options:0 error:nil];
    if(!data)return;
    // A disk can take its time. Neither a key nor a picture waits for it.
    const bool sent=s.channel.connected;const double now=nowSeconds();
    if(sent)[s.channel send:data];
    if(sent && now-s.inputFiled<1 && !s.sessionStopping)return;
    s.inputFiled=now;
    NSString *path=s.inputPath;
    if(!s.files){[data writeToFile:path options:NSDataWritingAtomic error:nil];return;}
    dispatch_async(s.files,^{[data writeToFile:path options:NSDataWritingAtomic error:nil];});
}
// Nobody has to draw what nobody sees. The bridge has to know at once, though,
// when the original picture is needed again.
- (void)noteOriginalUnseen:(bool)unseen {
    if(state->originalUnseen==unseen)return;
    state->originalUnseen=unseen;[self publishInput];
}
- (void)releaseInput {
    State &s=*state;[s.pressedKeys removeAllObjects];[s.pressedCodes removeAllObjects];s.inputFocused=false;[self publishInput];
}
- (void)stopSession {
    State &s=*state;s.sessionStopping=true;[self releaseInput];
    if(s.inputHeartbeat){dispatch_source_cancel(s.inputHeartbeat);s.inputHeartbeat=nil;}
    if(s.livePoller){dispatch_source_cancel(s.livePoller);s.livePoller=nil;}
    if(s.files)dispatch_sync(s.files,^{});
    [s.channel close];
    if(s.sessionTask.running)[s.sessionTask terminate];
    if(s.sessionLog){[s.sessionLog closeFile];s.sessionLog=nil;}
}
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down {
    State &s=*state;if(!s.livePath||!key.length)return;NSNumber *number=@(code);
    if(down){
        if(s.pressedCodes[number])return;
        // A quick pause or menu tap can begin and end between display callbacks.
        if([key isEqual:@"escape"]||[key isEqual:@"p"])s.lastRacePresentation={};
        s.pressedCodes[number]=key;[s.pressedKeys addObject:key];s.pressCounts[key]=@([s.pressCounts[key] unsignedLongLongValue]+1);
    }else{
        NSString *existing=s.pressedCodes[number];if(!existing)return;[s.pressedCodes removeObjectForKey:number];
        if(![[s.pressedCodes allValues] containsObject:existing])[s.pressedKeys removeObject:existing];
    }
    [self publishInput];
}
- (void)updateFramebuffer:(const LiveFrame &)frame {
    State &s=*state;NSString *epoch=[NSString stringWithUTF8String:frame.epoch.c_str()];
    if(!frame.framePath||(frame.frameSequence==s.framebufferSeq&&[epoch isEqual:s.framebufferEpoch]))return;
    // A ring file can still be incomplete on first read. Mark the revision
    // as consumed only after the replacement texture has been filled.
    auto publish=[&](id<MTLTexture> texture){
        s.framebufferTexture=texture;s.framebufferSeq=frame.frameSequence;s.framebufferEpoch=epoch;
    };
    try{
        if([frame.frameFormat isEqual:@"png"]){
            NSError *error=nil;id<MTLTexture> texture=[[[MTKTextureLoader alloc] initWithDevice:s.device] newTextureWithContentsOfURL:[NSURL fileURLWithPath:frame.framePath] options:@{MTKTextureLoaderOptionSRGB:@NO,MTKTextureLoaderOptionGenerateMipmaps:@NO} error:&error];
            if(!texture)throw std::runtime_error("Incomplete PNG framebuffer");
            publish(texture);return;
        }
        NSUInteger width=frame.frameWidth,height=frame.frameHeight;
        if(!width||!height||width>4096||height>4096)throw std::runtime_error("Invalid framebuffer dimensions");
        bool rgb565=[frame.frameFormat isEqual:@"rgb565"],bgra=[frame.frameFormat isEqual:@"bgra8"];
        if(!rgb565&&!bgra&&![frame.frameFormat isEqual:@"rgba8"])throw std::runtime_error("Unsupported framebuffer format");
        NSUInteger bpp=rgb565?2:4,stride=frame.frameStride?frame.frameStride:width*bpp;
        if(stride<width*bpp||stride>65536)throw std::runtime_error("Invalid framebuffer stride");
        NSData *data=[NSData dataWithContentsOfFile:frame.framePath];if(data.length!=stride*height)throw std::runtime_error("Incomplete framebuffer file");
        std::vector<uint8_t> converted;
        const void *pixels=data.bytes;NSUInteger row=stride;
        if(rgb565){
            converted.resize(width*height*4);const uint8_t *source=(const uint8_t *)data.bytes;
            for(NSUInteger y=0;y<height;y++)for(NSUInteger x=0;x<width;x++){uint16_t pixel=source[y*stride+x*2]|source[y*stride+x*2+1]<<8;NSUInteger at=(y*width+x)*4;
                unsigned r=pixel>>11,g=(pixel>>5)&63,b=pixel&31;converted[at]=(r<<3)|(r>>2);converted[at+1]=(g<<2)|(g>>4);converted[at+2]=(b<<3)|(b>>2);converted[at+3]=255;}
            pixels=converted.data();row=width*4;
        }
        MTLPixelFormat format=bgra?MTLPixelFormatBGRA8Unorm:MTLPixelFormatRGBA8Unorm;
        auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];descriptor.storageMode=uploadStorage(s.device);
        id<MTLTexture> texture=[s.device newTextureWithDescriptor:descriptor];
        if(!texture)throw std::runtime_error("Failed to allocate framebuffer");
        [texture replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0 withBytes:pixels bytesPerRow:row];
        publish(texture);
    }catch(const std::exception &error){std::lock_guard<std::mutex> guard(s.liveLock);s.liveParseErrors++;s.liveParseProblem=error.what();}
}
- (void)requestPainting:(const MenuHud::Values &)menu {
    // Decoding one takes a while. The last one stays until the next is ready.
    State &s=*state;
    const auto next=MenuPages::behind(menu.track,menu.night);
    NSString *name=[NSString stringWithFormat:@"%d/%d",menu.track,menu.night];
    if([s.pages.wanted isEqual:name])return;
    s.pages.wanted=name;
    id<MTLDevice> device=s.device;__weak PreviewRenderer *weakSelf=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
        id<MTLTexture> art=rallyTile(next.name,[[MTKTextureLoader alloc] initWithDevice:device],false);
        dispatch_async(dispatch_get_main_queue(),^{
            PreviewRenderer *r=weakSelf;
            if(r && art && [r->state->pages.wanted isEqual:name])r->state->pages.show(art,next);
        });
    }});
}
- (void)requestLiveAssets:(const LiveFrame &)frame {
    State &s=*state;
    // Record every selection, including a return to the already loaded bank.
    // Main-thread completions may install only the still-requested identity.
    if(frame.worldScene.empty()){s.requestedAssets=nil;preparedAssets=nil;return;}
    NSString *world=[NSString stringWithUTF8String:frame.worldScene.c_str()],*cars=frame.carsScene.empty()?nil:[NSString stringWithUTF8String:frame.carsScene.c_str()];
    NSString *assetsEpoch=[NSString stringWithUTF8String:frame.assetsEpoch.c_str()];
    NSString *sky=frame.hasSky&&frame.skyEnabled ? frame.skyPath : nil;
    NSArray *key=@[@(frame.epoch.c_str()),assetsEpoch,world,cars?:@"",sky?:@""];
    if(![s.requestedAssets isEqual:key]){
        preparedAssets=nil;
        s.requestedAssets=key;
        s.retryAssetsAfter=0;
    }
    if(s.liveAssetLoading||nowSeconds()<s.retryAssetsAfter)return;
    // Commit only on a frame that still requests this exact selection.
    // A menu event can supersede a finished worker between display callbacks.
    if(preparedAssets){
        State &source=*preparedAssets->state;
        __block PreviewRenderer *finished=preparedAssets;
        __block NSArray *before=s.textures;
        s.vertexBuffer=source.vertexBuffer;s.indexBuffer=source.indexBuffer;s.normalBuffer=source.normalBuffer;s.reflectionTriangles=source.reflectionTriangles;s.textures=source.textures;s.batches=source.batches;s.cars=source.cars;
        s.paletteTables=source.paletteTables;s.palettePipeline=source.palettePipeline;
        s.scenery=source.scenery;
        s.hdTerrainBatches=source.hdTerrainBatches;
        s.terrainPipeline=source.terrainPipeline;s.terrainSampler=source.terrainSampler;
        s.grains=source.grains;
        s.hdTreads=source.hdTreads;s.reshapedCars=source.reshapedCars;s.hdCarTextures=source.hdCarTextures;s.hdPanes=source.hdPanes;s.glassPipeline=source.glassPipeline;
        s.worldClock=source.worldClock;s.carClock=source.carClock;
        s.independentParts=source.independentParts;s.articulatedCars=source.articulatedCars;s.vertices=source.vertices;s.triangles=source.triangles;s.carTriangles=source.carTriangles;s.center=source.center;s.radius=source.radius;
        s.loadedWorldScene=world;s.loadedCarsScene=cars;s.loadedAssetsEpoch=assetsEpoch;s.scenePath=world;s.carsPath=cars;
        if(sky){s.loadedSkyPath=sky;s.skyTexture=source.skyTexture;}
        preparedAssets=nil;
        // Giving back everything of the last course takes a moment, too.
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{finished=nil;before=nil;});
    }
    if(matchesLiveAssets(s,frame))return;
    if(![NSFileManager.defaultManager fileExistsAtPath:world])return;
    s.liveAssetLoading=true;
    NSString *shader=s.shaderPath;__weak PreviewRenderer *weakSelf=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
        try{
            const double began=nowSeconds();
            PreviewRenderer *replacement=[[PreviewRenderer alloc] initWithScene:world shader:shader replay:nil cars:cars report:nil];
            if(sky){
                replacement->state->skyTexture=loadSky(*replacement->state,sky);
                if(!replacement->state->skyTexture)throw std::runtime_error("Cannot load weather sky");
            }
            [replacement warmUp];
            const double took=(nowSeconds()-began)*1000;
            dispatch_async(dispatch_get_main_queue(),^{
                PreviewRenderer *r=weakSelf;if(!r)return;
                State &target=*r->state;
                target.liveAssetLoading=false;
                if(![target.requestedAssets isEqual:key])return;
                r->preparedAssets=replacement;
                target.sceneLoadMs=took;
            });
        }catch(const std::exception &){
            dispatch_async(dispatch_get_main_queue(),^{
                PreviewRenderer *r=weakSelf;if(!r)return;
                State &target=*r->state;
                target.liveAssetLoading=false;
                if([target.requestedAssets isEqual:key])target.retryAssetsAfter=nowSeconds()+1;
            });
        }
    }});
}
// The first picture of a course makes the card fetch all of its textures. Do
// that behind the scenes, before anybody waits for a picture.
- (void)warmUp {
    auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:320 height:180 mipmapped:NO];
    d.storageMode=MTLStorageModePrivate;d.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> picture=[state->device newTextureWithDescriptor:d];
    if(picture)[[self encodeTo:picture drawable:nil] waitUntilCompleted];
    // Nobody may give up this renderer before the last handler is through.
    for(int n=0;n<3;n++)dispatch_semaphore_wait(state->inFlight,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC));
    for(int n=0;n<3;n++)dispatch_semaphore_signal(state->inFlight);
}
- (void)updateOverlays:(const LiveFrame &)frame {
    State &s=*state;NSString *epoch=[NSString stringWithUTF8String:frame.epoch.c_str()];
    // Usually the sky comes with its course. This is for one that changes alone.
    if(frame.skyPath&&![frame.skyPath isEqual:s.loadedSkyPath]&&matchesLiveAssets(s,frame)){
        id<MTLTexture> texture=loadSky(s,frame.skyPath);
        if(texture){s.skyTexture=texture;s.loadedSkyPath=frame.skyPath;}
    }
    if(frame.hudLayers.empty()){
        s.dialLayer=-1;s.positionStrip=false;s.hudTextures=nil;s.loadedHudLayout.clear();s.hudLayersReady=true;return;
    }
    if(s.hudLayersReady&&frame.hudSequence==s.loadedHudSequence&&[epoch isEqual:s.hudEpoch]
       &&s.hudTextures.count==frame.hudLayers.size()&&sameHudLayout(frame.hudLayers,s.loadedHudLayout))return;
    s.positionStrip=false;
    s.dialLayer=-1;s.hudLayersReady=false;NSMutableArray<id<MTLTexture>> *textures=[NSMutableArray array];
    for(const auto &layer:frame.hudLayers){
        NSData *pixels=[NSData dataWithContentsOfFile:layer.path];NSUInteger width=(NSUInteger)layer.rect.width,height=(NSUInteger)layer.rect.height;
        if(pixels.length!=layer.stride*height)return;
        if(s.interior && frame.rally && frame.frameWidth==640 && frame.frameHeight==480 &&
           hasRallyDial(layer,pixels))s.dialLayer=(NSInteger)textures.count;
        if(frame.frameWidth==640 && frame.frameHeight==480 && frame.skyKind!="s1" &&
           hasPositionStrip(layer,pixels,frame.screamer2))s.positionStrip=true;
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];d.storageMode=uploadStorage(s.device);
        id<MTLTexture> texture=[s.device newTextureWithDescriptor:d];if(!texture)return;
        [texture replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:layer.stride];[textures addObject:texture];
    }
    s.hudTextures=textures;s.loadedHudLayout=frame.hudLayers;s.loadedHudSequence=frame.hudSequence;s.hudEpoch=epoch;s.hudLayersReady=true;
}
- (id<MTLCommandBuffer>)encodeTo:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable {
    State &s=*state;double cpu=nowSeconds();dispatch_semaphore_wait(s.inFlight,DISPATCH_TIME_FOREVER);
    const bool wasHolding=s.holdingCamera;
    s.holdingCamera=false;
    const bool sameSize=s.renderWidth==target.width && s.renderHeight==target.height;
    s.renderWidth=target.width;s.renderHeight=target.height;
    if (!s.depthTexture || s.depthTexture.width!=target.width || s.depthTexture.height!=target.height) {
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:depthFormat width:target.width height:target.height mipmapped:NO];
        d.storageMode=MTLStorageModePrivate;d.usage=MTLTextureUsageRenderTarget;
        if(hdTracksRequested)d.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        s.depthTexture=[s.device newTextureWithDescriptor:d];
    }
    float aspect=(float)target.width/(float)target.height;
    LiveFrame latest,source;double liveOffset=0,playAt=0;
    bool waiting=false;
    std::vector<CameraSample> liveSamples;
    if(s.livePath){
        std::lock_guard<std::mutex> guard(s.liveLock);
        if(!s.liveFrames.empty()){
            const auto &head=s.liveFrames.back();
            liveOffset=s.liveClockOffset;
            const double now=nowSeconds()-liveOffset;
            s.liveAge=std::max(0.,now-head.publishedAt);
            s.livePoseAge=std::max(0.,now-head.sampleAt);
            s.liveDelay=head.period;
            const bool canWait=sameSize && !s.originalView && !s.sessionStopping && !s.liveSceneOnly &&
                               ![s.pressedKeys containsObject:@"escape"] && ![s.pressedKeys containsObject:@"p"];
            const bool starved=canWait && s.feedGap.hold(s.lastRacePresentation,head.raceSample,head.publishedAt,now);
            if(canWait && (starved || s.lastRacePresentation.canHold(head.raceSample,s.livePoseAge,s.liveAge,wasHolding))){
                // No snapshot copies, HUD upload or frame credit during a wait.
                s.holdingCamera=true;
                s.cameraHolds++;
                if(starved)s.feedHolds++;
                s.liveNative=s.liveAssetsReady=false;
                dispatch_semaphore_signal(s.inFlight);
                return nil;
            }
            source=head;
            if(head.rally){
                playAt=s.playback.show(cpu,s.presentAt>cpu?s.presentAt:cpu);
                waiting=s.playback.waits();
                s.liveDelay=s.playback.behind();
            }
            // Weather variants share the original track's actor identities.
            // Copy the pose history once and leave old HUDs and assets behind.
            liveSamples.reserve(s.liveFrames.size());
            for(const auto &frame:s.liveFrames)
                if(frame.hasCamera && nativeMode(frame.mode) && frame.mode==head.mode && frame.worldScene==head.worldScene)
                    liveSamples.push_back(frame.pose);
        }
    }
    const bool hasLive=!source.epoch.empty();
    if(hasLive){
        s.nightKnown=source.night.known;s.nightAvailable=source.night.available;s.originalNight=source.night.originalNight;s.nightReason=source.night.reason;
        s.fogKnown=source.fog.known;s.fogAvailable=source.fog.available;s.originalFog=source.fog.originalFog;s.fogReason=source.fog.reason;
        if(s.nightKnown&&!s.nightAvailable&&s.conditionsTransition.target==Conditions::Preset::Night)s.conditionsTransition.setImmediate(Conditions::Preset::Day);
        if(s.fogKnown&&!s.fogAvailable&&s.conditionsTransition.target==Conditions::Preset::Fog)s.conditionsTransition.setImmediate(Conditions::Preset::Day);
        latest=weatherFrame(source,s.conditionsTransition.target);
        [self requestLiveAssets:latest];
        const bool assetsMatch=selectLoadedWeather(s,source,latest,cpu);
        NSString *epoch=@(latest.epoch.c_str());
        if(![epoch isEqual:s.liveEpoch]){[self releaseInput];s.liveEpoch=epoch;[s.pressCounts removeAllObjects];[self publishInput];}
        [self updateFramebuffer:latest];[self updateOverlays:latest];
        if(latest.rally && !s.originalView)s.race.prepare(s.device,target.width,target.height,latest.raceHuds.empty()?latest.split:latest.raceHuds.size()==2);
        if(latest.menu && s.race.ready()){
            if(s.pages.backdrop && s.pages.picture)s.pages.canvas.prepare(s.device,MenuHud::fonts(),RaceHud::unitsFor(target.width,target.height,false));
            [self requestPainting:*latest.menu];
        }
        s.liveAssetsReady=assetsMatch&&latest.hasCamera&&nativeMode(latest.mode)&&s.liveAge<.5&&s.livePoseAge<.15;
        // A page that is up already says what the game is doing.
        s.liveNotice=latest.menu && s.race.ready() && s.pages.ready()?nil:!latest.rendererNotice.empty()?[NSString stringWithUTF8String:latest.rendererNotice.c_str()]:
            latest.rally&&s.liveAssetLoading?say(@"Preparing the HD view…",@"Die HD-Ansicht wird vorbereitet …"):nil;
        s.livePartialHud=!latest.hudComplete&&latest.hudPrimaryValidated&&s.allowPartialHud;
        s.cullBackFaces=latest.cullBackFaces;s.diagnosticCapture=latest.diagnosticCapture;
        const bool complete=latest.mode=="stage"?latest.menu && s.race.ready() && s.pages.ready():
            (latest.hudComplete||s.livePartialHud||s.liveSceneOnly)&&s.hudLayersReady&&s.hudTextures.count==latest.hudLayers.size();
        s.liveNative=!s.originalView&&nativeMode(latest.mode)&&latest.hasCamera&&complete&&s.framebufferTexture&&assetsMatch&&s.liveAge<.5&&s.livePoseAge<.15;
        if(latest.split && (!hdTracksRequested || liveSamples.empty() || target.height<2))s.liveNative=false;
        s.projection=latest.projection;if(s.liveAge>.75&&s.inputFocused)[self releaseInput];
        // While the original draws nothing, its last picture is from long ago.
        // Leave ours on the screen for the moment that the next one takes.
        const bool page=latest.menu && s.race.ready() && s.pages.ready();
        if(!s.liveNative && latest.originalHidden && !page){
            [self noteOriginalUnseen:false];
            if(s.heldSince==0)s.heldSince=cpu;
            if(cpu-s.heldSince<1.5){s.staleHolds++;dispatch_semaphore_signal(s.inFlight);return nil;}
        }else s.heldSince=0;
    }else {s.liveNative=false;s.liveAssetsReady=false;s.requestedAssets=nil;preparedAssets=nil;}
    const bool counted=s.livePath && latest.rally;
    if(waiting && s.liveNative && latest.mode=="race" && !latest.menu)s.waitingPictures++;
    const auto &samples=s.livePath?liveSamples:s.replay;
    double elapsed=s.fixedTime>=0 ? s.fixedTime : nowSeconds()-s.started;
    size_t sampleA=0,sampleB=0;float replayAlpha=0;double at=0;
    if(!samples.empty()){
        double total=samples.back().t-samples.front().t;
        at=counted?playAt:s.livePath?nowSeconds()-liveOffset-s.liveDelay:samples.front().t+(total>0?fmod(std::max(elapsed,0.0),total):0);
        double span=sampleInterval(samples,at,sampleA,sampleB,replayAlpha,counted?1+(float)Playback::Clock::reach:1.f);
        if(s.livePath&&(span>.1||simd_distance(samples[sampleA].eye,samples[sampleB].eye)>3000.f))replayAlpha=1;
    }
    bool replaying=!samples.empty() && (s.livePath||s.followReplay);
    id<MTLCommandBuffer> cb=[s.queue commandBuffer];cb.label=@"Screamer frame";
    id<MTLRenderCommandEncoder> e=nil;
    // Only opt in on Rally frames. The title check covers diagnostic
    // replays, while the profile also covers menus before the first race.
    bool isRally=s.livePath?latest.rally:[s.sceneName isEqual:@"Screamer Rally: captured original track"];
    auto plan=rallyPresentation(hdTracksRequested,s.originalView,isRally,
                                !s.livePath || s.liveNative,s.liveSceneOnly,target.width,target.height);
    s.hdInterfaceActive=plan.interface && s.livePath && s.framebufferTexture &&
        (s.liveNative ? s.hdOverlay!=nil : s.hdMenu!=nil);
    // Its pause and its results lie over a race. A loading page gives way to it.
    const bool pages=s.livePath && latest.menu && !s.originalView && s.race.ready() && s.pages.ready();
    const bool stage=pages && s.liveNative && latest.mode=="stage";
    s.pagesActive=pages && (stage || !s.liveNative);
    const bool pausing=pages && s.liveNative && MenuHud::overRace(latest.menu->screen);
    s.hdAAActive=false;
    id<MTLTexture> worldTarget=target;
    if(plan.antialias && s.hdResolve){
        if(s.hdTarget.width!=target.width || s.hdTarget.height!=target.height){
            auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                         width:target.width height:target.height mipmapped:NO];
            desc.storageMode=MTLStorageModePrivate;
            desc.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
            s.hdTarget=[s.device newTextureWithDescriptor:desc];
        }
        if(s.hdTarget){worldTarget=s.hdTarget;s.hdAAActive=true;}
    }else if(!plan.antialias && !s.holdingCamera){
        s.hdTarget=nil;
    }
    // The course takes a part of its picture when the card is short of time.
    // The last pass brings it to full size, below the letters.
    const bool adaptive=s.hdAAActive && (s.livePath?s.liveNative && latest.mode=="race":true);
    double zoom=1;
    if(adaptive){std::lock_guard<std::mutex> guard(s.metricsLock);zoom=s.sceneScale.scale();}
    s.shownScale=zoom;
    const double sceneWidth=round(target.width*zoom),sceneHeight=round(target.height*zoom);
    const float2 sceneShare={(float)(sceneWidth/target.width),(float)(sceneHeight/target.height)};
    s.reflectedScene=false;s.contactWheels=0;
    // The color+linear depth snapshot has one quarter as many pixels as the
    // world target. Use only this frame, never the previous HUD or menu.
    if(s.hdAAActive && s.hdPanes && s.captureScenery && s.liveNative){
        NSUInteger w=(target.width+1)/2,h=(target.height+1)/2;
        if(s.reflectionMap.width!=w || s.reflectionMap.height!=h){
            s.reflectionMap=nil;
            if(w && h && w<=(32u*1024u*1024u/8u)/h){
                auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
                d.storageMode=MTLStorageModePrivate;
                d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
                s.reflectionMap=[s.device newTextureWithDescriptor:d];
            }
        }
    }else if(!s.holdingCamera)s.reflectionMap=nil;
    // A camera resample can entirely skip one effect emission. Bracket the
    // original actor ticks independently, using the same playback timestamp.
    const auto &actors=s.replayActors.empty()?samples:s.replayActors;
    size_t actorA=sampleA,actorB=sampleB;
    float actorAlpha=replayAlpha;
    if(!s.replayActors.empty())sampleInterval(actors,at,actorA,actorB,actorAlpha);
    const AnimationClock sampleClock=actors.empty()?std::nullopt:actors[actorAlpha<1?actorA:actorB].animationClock;
    // Standalone world and car exports can be opened independently.
    // A recorded tick (including zero) takes precedence over both.
    const AnimationClock worldClock=sampleClock?sampleClock:s.worldClock;
    const AnimationClock carClock=sampleClock?sampleClock:s.carClock;
    s.splitActive=s.liveNative && latest.split;
    auto renderView=[&](bool rear,MTLViewport viewport){
        const bool mirror=rear && !s.splitActive;
        const int viewMode=rear && s.splitActive?latest.secondMode:latest.cameraMode;
        float3 eye;float4x4 rotation;simd::float3x3 properCamera=matrix_identity_float3x3;
        if (replaying) {
            eye=simd_mix(samples[sampleA].eye,samples[sampleB].eye,replayAlpha);
            simd::float3x3 rr=simd_matrix3x3(simd_slerp(simd_quaternion(samples[sampleA].rotation),simd_quaternion(samples[sampleB].rotation),replayAlpha));
            if(rear){
                const auto &first=samples[sampleA].rear,&last=samples[sampleB].rear;
                const auto &current=latest.pose.rear;
                if(first.valid&&last.valid&&simd_distance(first.eye,last.eye)<=3000.f){
                    eye=simd_mix(first.eye,last.eye,replayAlpha);
                    rr=simd_matrix3x3(simd_slerp(simd_quaternion(first.rotation),simd_quaternion(last.rotation),replayAlpha));
                }else{
                    eye=current.eye;
                    rr=current.rotation;
                }
            }
            properCamera=rr;
            // Replay rotations include a handedness flip (-Rc^T). Interpolate Rc^T, then restore the view conversion.
            rotation=matrix_identity_float4x4;
            for (int col=0;col<3;col++) {rotation.columns[col].x=-rr.columns[col].x;rotation.columns[col].y=rr.columns[col].y;rotation.columns[col].z=rr.columns[col].z;}
        } else {
            float yaw=s.yaw+(s.animate ? (float)elapsed*0.07f : 0);
            eye=s.center+s.distance*(float3){cosf(s.pitch)*sinf(yaw),sinf(s.pitch),cosf(s.pitch)*cosf(yaw)};
            rotation=orbitRotation(eye,s.center);
        }
        float farPlane=s.radius*12.f;
        if(replaying&&!s.extendedDistance&&latest.originalDrawDistance>0)farPlane=latest.originalDrawDistance+128.f;
        s.activeFarPlane=farPlane;
        float viewAspect=s.splitActive?(float)(viewport.width/viewport.height):aspect;
        float4x4 projection=replaying ? replayProjection(s.projection,viewAspect,farPlane) : perspective(0.82f,aspect,std::max(16.f,s.radius/3000.f),s.radius*12.f);
        if(!s.splitActive){
            if(rear)projection=mirrorProjection(latest.pose.rear.projection,farPlane);
        }
        // S1 texgen uses the original, unflipped view basis and unshifted camera origin.
        // Projection's eye includes +128 along camera Z; reflection input does not.
        float4x4 reflectionView=matrix_identity_float4x4;
        for(int col=0;col<3;col++)reflectionView.columns[col]=(float4){properCamera.columns[col].x,properCamera.columns[col].y,properCamera.columns[col].z,0};
        if(!replaying)reflectionView=rotation;
        reflectionView.columns[3]=-(reflectionView*(float4){eye.x,eye.y,eye.z,0});reflectionView.columns[3].w=1;
        if(replaying)reflectionView.columns[3].z+=128.f;
        s.conditionsWeights=(hasLive?s.displayedConditions:s.conditionsTransition).sample(cpu);
        // S2 23535 and Rally 23575 select black haze by view, independently of clipping.
        int nightFar=viewMode==1?27000:static_cast<int>(latest.night.fogFar);
        float2 visualWeights=s.conditionsWeights;
        if(hasLive){
            if(!latest.night.fogEnabled||(!s.nightActive&&!s.originalNight))visualWeights.x=0;
            else if(s.originalNight&&s.displayedConditions.target!=Conditions::Preset::Fog)visualWeights.x=1;
            if(!s.fogActive)visualWeights.y=0;
            else if(s.originalFog&&s.displayedConditions.target==Conditions::Preset::Day)visualWeights.y=1;
        }
        ConditionsUniforms conditions=Conditions::makeUniforms(visualWeights,nightFar,latest.fog.table,latest.fog.color,latest.fog.wScale);
        s.conditionsApplied=(!s.livePath||s.liveNative)&&(visualWeights.x>0||visualWeights.y>0);
        Uniforms uniforms={projection*rotation,(float4){eye.x,eye.y,eye.z,0},(float4){0,0,0,0},matrix_identity_float4x4,reflectionView,(float4){0,0,0,0},conditions};
        std::vector<float2> carScrolls(s.cars.size(),(float2){0,0});std::vector<uint32_t> carPhases(s.cars.size(),0);
        std::vector<float4x4> carMatrices(s.cars.size(),matrix_identity_float4x4);std::vector<bool> carVisible(s.cars.size(),true);
        std::vector<int32_t> animations(s.cars.size(),-1);
        std::vector<std::map<int,float4x4>> partTransforms(s.cars.size());
        if(!rear){s.visibleCars=0;s.visibleEffects=0;}
        const auto &hidden=rear?latest.rearHidden:latest.hiddenInstanceIds;
        for(size_t index=0;index<s.cars.size();index++){
            const auto &car=s.cars[index];
            if((car.effect&&samples.empty())||(s.livePath&&hidden.count(car.id))){carVisible[index]=false;continue;}
            const Pose *previous=&car.captured,*next=&car.captured;
            if(!samples.empty()){
                const auto &from=actors[actorA].cars,&to=actors[actorB].cars;
                auto first=from.find(car.id),last=to.find(car.id);
                previous=first==from.end()?nullptr:&first->second;
                next=last==to.end()?nullptr:&last->second;
                // Effect slots are a pool. An emission can live for a single
                // sample. Hold its actual pose until the engine disables it.
                // Screamer also presents smoke/shadows as independent slots.
                if(car.effect||s.independentParts){
                    if(actorAlpha<1&&!next)next=previous;
                    if(actorAlpha>=1&&!previous)previous=next;
                }
                if(!previous||!next||previous->model!=car.captured.model||next->model!=car.captured.model){
                    carVisible[index]=false;continue;
                }
            }
            const Pose &a=*previous,&b=*next;
            float t=simd_distance(a.position,b.position)>4000.f?1.f:actorAlpha;
            carMatrices[index]=poseMatrix(a,b,t);
            carScrolls[index]=interpolatedReflectionScroll(a,b,t);
            carPhases[index]=t<1?a.reflectionPhase:b.reflectionPhase;
            const Pose &selected=t<1?a:b;
            animations[index]=selected.animation;
            if(selected.billboard){
                auto orientation=billboardRotation(selected.angles,properCamera);
                for(int col=0;col<3;col++)carMatrices[index].columns[col]=orientation.columns[col];
            }
            for(const auto &[slot,bind]:car.captured.parts){
                const auto pa=a.parts.find(slot),pb=b.parts.find(slot);
                if(pa==a.parts.end()||pb==b.parts.end()){
                    // Older root-only recordings still have a valid captured placement.
                    if(!a.parts.empty()||!b.parts.empty()){carVisible[index]=false;break;}
                    partTransforms[index][slot]=carMatrices[index]*partMatrix(bind,bind,0,0);
                }else partTransforms[index][slot]=carMatrices[index]*partMatrix(pa->second,pb->second,t,forwardTravel(a,b));
            }
            if(!rear&&carVisible[index]){
                if(car.effect)s.visibleEffects++;
                else s.visibleCars++;
            }
        }
        if(!mirror){
            // The label of the first car, or of the other player's, stands on its roof.
            auto &view=s.race.views[rear?1:0];
            const auto &wanted=latest.raceLeaders[rear?1:0];
            view.leaderSeen=false;
            if(!latest.raceHuds.empty() && !wanted.empty())for(size_t i=0;i<s.cars.size();i++){
                if(s.cars[i].id!=wanted || !carVisible[i])continue;
                float4 at=carMatrices[i].columns[3]+(float4){-eye.x,300.f-eye.y,-eye.z,0};
                float4 clip=uniforms.matrix*(float4){at.x,at.y,at.z,1};
                if(clip.w<=128)continue;
                view.leaderX=(float)(viewport.originX+(clip.x/clip.w*.5f+.5f)*viewport.width)/sceneShare.x;
                view.leaderY=(float)(viewport.originY+(.5f-clip.y/clip.w*.5f)*viewport.height)/sceneShare.y;
                view.leaderSeen=fabsf(clip.x)<clip.w && fabsf(clip.y)<clip.w;
            }
        }
        // The existing suspension pose is the only source of tire placement.
        // Group contacts by car so distant fragments can skip four wheels.
        struct ContactGroup {float4 center,wheels[4];};
        struct Contacts {float4 info;ContactGroup groups[6];} contacts{};
        unsigned groupCount=0;
        if(!s.grains.empty())for(size_t i=0;i<s.cars.size() && groupCount<6;i++){
            if(!carVisible[i] || s.cars[i].effect)continue;
            const auto &center=carMatrices[i].columns[3];
            if(simd_distance(center.xyz,eye)>18000.f)continue;
            ContactGroup group{};group.center=center;unsigned count=0;
            for(const auto &[slot,part]:s.cars[i].captured.parts){
                if(!part.wheel || count==4)continue;
                auto transform=partTransforms[i].find(slot);
                if(transform!=partTransforms[i].end())group.wheels[count++]=transform->second.columns[3];
            }
            if(count==4)contacts.groups[groupCount++]=group;
        }
        contacts.info.x=(float)groupCount;
        if(!rear)s.contactWheels=4*groupCount;
        bool capture=!mirror && s.reflectionMap && s.liveNative && s.hdAAActive && s.hdPanes &&
                     s.visibleCars && !s.fogActive && !s.originalFog;
        float4 sceneRegion={0,0,0,0};
        MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=worldTarget;pass.colorAttachments[0].loadAction=MTLLoadActionClear;pass.colorAttachments[0].storeAction=MTLStoreActionStore;pass.colorAttachments[0].clearColor=MTLClearColorMake(0.26,0.42,0.58,1);
        pass.depthAttachment.texture=s.depthTexture;pass.depthAttachment.loadAction=MTLLoadActionClear;pass.depthAttachment.storeAction=capture?MTLStoreActionStore:MTLStoreActionDontCare;pass.depthAttachment.clearDepth=1;
        pass.stencilAttachment.texture=s.depthTexture;pass.stencilAttachment.loadAction=MTLLoadActionClear;pass.stencilAttachment.storeAction=pass.depthAttachment.storeAction;pass.stencilAttachment.clearStencil=SceneSurface;
        if(rear){
            [e endEncoding];
            pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
        }
        e=[cb renderCommandEncoderWithDescriptor:pass];
        [e setViewport:viewport];
        if(rear || s.splitActive || zoom<1){
            NSUInteger x=floor(viewport.originX),y=floor(viewport.originY);
            [e setScissorRect:(MTLScissorRect){x,y,(NSUInteger)ceil(viewport.originX+viewport.width)-x,
                                                   (NSUInteger)ceil(viewport.originY+viewport.height)-y}];
        }
        float viewHeight=viewport.height;
        id<MTLTexture> reflectionSky=nil;
        float reflectionBank=0.f;
        if(!rear){s.skyActive=false;s.hdSkyActive=false;}
        if(stage){
            [e setDepthStencilState:s.flatDepthState];
            s.pages.drawBackdrop(e,s.skySampler,s.whiteTexture,target.width,target.height);
        }else if((s.liveNative&&latest.hasSky)||s.conditionsApplied){
            [e setRenderPipelineState:s.skyPipeline];[e setDepthStencilState:s.flatDepthState];[e setCullMode:MTLCullModeNone];
            [e setFragmentSamplerState:s.skySampler atIndex:0];
            [e setFragmentTexture:s.skyTexture?:s.whiteTexture atIndex:1];
            [e setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
            auto background=[&](float y,float height,float4 uv,float4 color,id<MTLTexture> texture){
                if(height<=0)return;
                FramebufferUniforms quad{(float4){0,1-2*(y+height*.5f)/viewHeight,1,height/viewHeight},uv};
                [e setVertexBytes:&quad length:sizeof(quad) atIndex:0];[e setFragmentBytes:&color length:sizeof(color) atIndex:0];[e setFragmentTexture:texture?:s.whiteTexture atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
            };
            if(s.liveNative&&latest.hasSky&&latest.skyEnabled&&s.skyTexture&&[latest.skyPath isEqual:s.loadedSkyPath]){
                float sinePitch=-properCamera.columns[1].z;
                double heading=atan2(-properCamera.columns[0].z,properCamera.columns[2].z)*2048/(2*M_PI);
                float horizon=0;float4 uv;
                if(latest.skyKind=="s1"){
                    double s0=fmod((2047-heading)*.5,512);if(s0<0)s0+=512;
                    double h=128*sinePitch+latest.skyCenterY-470;
                    double rows=std::max(0.0,512+std::min(h,0.0)-std::max(0.0,h+512-latest.skyViewLastY));
                    double extension=320*(aspect/(4.f/3.f)-1)*.5;
                    horizon=std::clamp((float)(rows/400*viewHeight),0.f,(float)viewHeight);
                    uv=(float4){(float)((512+s0-extension)/1536),(float)(fabs(h)*.5/256),(float)((320+2*extension)/1536),(float)(rows*.5/256)};
                }else{
                    double s0=fmod(2047-heading,1024);if(s0<0)s0+=1024;s0*=.25;
                    double rows=mirror?70:s.splitActive?200:400;
                    double center=mirror?latest.pose.rear.projection.cy:s.projection.cy/1.2;
                    double h=128*sinePitch+center-470,rawBottom=511-fabs(h),bottom=std::min(rawBottom,rows-1);
                    double te=std::max(0.0,(rawBottom-(rows-1))*.5);
                    horizon=std::clamp((float)(bottom/rows*viewHeight),0.f,(float)viewHeight);
                    double extension=mirror?0:159*(aspect/(4.f/3.f)-1)*.5;
                    uv=(float4){(float)((s0-extension)/256),(float)(fabs(h)*.5/256),(float)((159+2*extension)/256),(float)((255-te-fabs(h)*.5)/256)};
                }
                if(mirror){uv.x+=uv.z;uv.z=-uv.z;}
                // Keep the original camera, horizon, UV progression and fog sky-off rule.
                bool night=s.nightActive || (s.originalNight&&s.displayedConditions.target==Conditions::Preset::Day);
                id<MTLTexture> panorama=night?s.scenery.night:s.scenery.day;
                if(!rear)s.hdSkyActive=panorama!=nil && horizon>0;
                // 1 selects the legacy texture, 2 a full painting, 3/4 the
                // top/bottom strip. Glass and sky share this exact bank.
                reflectionBank=!panorama?1.f:s.scenery.pairedSky?(night?4.f:3.f):
                               s.scenery.track==6?5.f:2.f;
                float skyMode=-reflectionBank;
                reflectionSky=panorama?:s.skyTexture;
                background(0,horizon,uv,(float4){0,0,0,skyMode},reflectionSky);
                background(horizon,viewHeight-horizon,(float4){0,0,1,1},(float4){latest.skyGround.x,latest.skyGround.y,latest.skyGround.z,1},nil);if(!rear)s.skyActive=true;
            }else {float3 flat=s.liveNative&&latest.hasSky?latest.skyFlat:(float3){.26f,.42f,.58f};background(0,viewHeight,(float4){0,0,1,1},(float4){flat.x,flat.y,flat.z,1},nil);}
        }
        [e setRenderPipelineState:s.pipeline];[e setDepthStencilState:s.depthState];
        [e setFrontFacingWinding:worldWinding(mirror)];
        [e setCullMode:worldCullMode(s.cullBackFaces,false)];
        if(!rear)s.reflectionDraws=0;
        [e setVertexBuffer:s.normalBuffer offset:0 atIndex:2];[e setVertexBuffer:s.vertexBuffer offset:0 atIndex:0];[e setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];[e setFragmentSamplerState:s.sampler atIndex:0];
        if(!s.grains.empty())[e setFragmentBytes:&contacts length:sizeof(contacts) atIndex:3];
        auto batchModel=[&](const Batch &b)->float4x4{
            if(b.instance<0)return placementAt(b.placements,worldClock.value_or(0));
            return b.partSlot<0?carMatrices[b.instance]:partTransforms[b.instance].at(b.partSlot);
        };
        // How far behind the ground a car still counts as standing in it: 60 units
        // of height, seen along the line of sight. Hilltops still hide it.
        std::vector<float> reach(s.cars.size(),0.f);
        std::vector<bool> closeBy(s.cars.size(),false);
        if(isRally)for(size_t i=0;i<s.cars.size();i++){
            float3 offset=carMatrices[i].columns[3].xyz-eye;
            float depth=(uniforms.matrix*(float4){offset.x,offset.y,offset.z,1}).w;
            reach[i]=std::clamp(60.f*depth/std::max(-offset.y,60.f),60.f,500.f);
            closeBy[i]=depth>-1000.f && depth<20000.f;
        }
        enum class Layer {Usual,Again,Gear,Sunk,OverReflection};
        auto drawBatch=[&](const Batch &b,Layer layer=Layer::Usual){
            if(b.combinedGlass)return;
            if(b.instance>=0&&!carVisible[(size_t)b.instance])return;
            NSInteger texture=reflectionTexture(b,b.instance>=0?carPhases[(size_t)b.instance]:0);
            if(!b.animationTextures.empty()){
                if(b.instance<0)texture=animatedTextureOrDefault(b,b.animation,worldClock);
                else texture=animatedTextureOrDefault(b,animations.at(b.instance),carClock);
            }
            BOOL textured=texture>=0 && texture<(NSInteger)s.textures.count;
            uniforms.options.x=textured ? 1.f : 0.f;uniforms.options.y=b.alphaTest;uniforms.options.z=static_cast<float>(b.blendMode);uniforms.options.w=b.s1Reflection?1.f:0.f;
            float2 scroll=b.instance>=0?carScrolls[(size_t)b.instance]:(float2){0,0};uniforms.reflectionScroll=(float4){scroll.x,scroll.y,b.decalBias+b.layerBias,0};
            // The gap between the layers of a window grows with a flat line of sight.
            if(layer==Layer::Sunk || layer==Layer::OverReflection)
                uniforms.reflectionScroll.z+=reach[(size_t)b.instance]+(layer==Layer::OverReflection?128.f:0.f);
            if(!rear&&b.s1Reflection&&layer==Layer::Usual)s.reflectionDraws++;
            uniforms.model=batchModel(b);
            if(b.treadFace>=0){
                auto phase=treadPhase(uniforms.model,partTransforms.at(b.instance).at(b.treadFace));
                uniforms.reflectionScroll=(float4){phase.x,phase.y,uniforms.reflectionScroll.z,b.treadWidth};
            }
            // Source-authored zero/folded-normal exceptions retain their previous
            // two-sided rendering without disabling culling for the rest of a material.
            [e setCullMode:worldCullMode(s.cullBackFaces,b.doubleSided)];
            // Walls reach up to the eye. Cut off half a meter before it, as in the
            // original, a wide picture shows at its edge what is behind them. The
            // cameras beside the course may stand close behind something, though.
            const bool closeWalls=isRally && s.extendedDistance && viewMode!=1 && b.instance<0 && !b.blend && !b.alphaTest;
            [e setDepthClipMode:closeWalls?MTLDepthClipModeClamp:MTLDepthClipModeClip];
            auto palette=s.paletteTables.find(texture);
            if(b.grain>=0){
                const auto &grain=s.grains.at((size_t)b.grain);
                [e setRenderPipelineState:s.terrainPipeline];
                [e setFragmentTexture:grain.one atIndex:1];
                [e setFragmentTexture:grain.two atIndex:2];
                [e setFragmentTexture:grain.above?:s.whiteTexture atIndex:3];
                [e setFragmentSamplerState:s.terrainSampler atIndex:1];
                [e setFragmentBytes:&grain.look length:sizeof(grain.look) atIndex:4];
            }else if(b.glassEnvironment>=0){
                const auto &env=s.batches.at(b.glassEnvironment);
                NSInteger index=reflectionTexture(env,carPhases.at(b.instance));
                [e setRenderPipelineState:s.glassPipeline];
                [e setFragmentTexture:s.textures[index] atIndex:1];
                // Preserve secondary tunnel and floodlight environment frames.
                bool outdoor=reflectionSky && (env.reflectionTextures.empty() ||
                                              index==env.reflectionTextures.front());
                [e setFragmentTexture:outdoor?reflectionSky:s.whiteTexture atIndex:2];
                [e setFragmentTexture:sceneRegion.z>0?s.reflectionMap:s.whiteTexture atIndex:3];
                [e setFragmentBytes:&sceneRegion length:sizeof(sceneRegion) atIndex:2];
                uniforms.reflectionScroll.w=outdoor?-reflectionBank:0.f;
                [e setFragmentSamplerState:s.skySampler atIndex:1];
                if(!rear)s.reflectionDraws++;
            }else if(palette!=s.paletteTables.end()){
                [e setRenderPipelineState:s.palettePipeline];
                [e setFragmentBuffer:palette->second offset:0 atIndex:2];
            }else{
                [e setRenderPipelineState:layer==Layer::Sunk?s.markPipeline:b.blend?s.blendPipelines.at(b.blendMode):s.pipeline];
            }
            const bool pane=isRally && b.overReflection;
            if(layer==Layer::Sunk){
                [e setDepthStencilState:s.sunkState];
                [e setStencilReferenceValue:SunkSurface];
            }else if(layer==Layer::Gear){
                [e setDepthStencilState:s.gearState];
                [e setStencilReferenceValue:CarSurface|uint32_t(b.instance+1)];
            }else if(pane){
                [e setDepthStencilState:layer==Layer::OverReflection?s.overReflectionState:s.besideReflectionState];
                [e setStencilReferenceValue:surfaceOwner(b)];
            }else if(b.blend || b.decalBias){
                [e setDepthStencilState:isRally && b.decalBias?s.decalState:s.blendDepthState];
                [e setStencilReferenceValue:GroundSurface];
            }else{
                [e setDepthStencilState:s.depthState];
                [e setStencilReferenceValue:surfaceMark(b)];
            }
            [e setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
            [e setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
            id<MTLSamplerState> sampler=b.s1Reflection?s.skySampler:s.sampler;
            if(b.grain>=0 && s.roadSampler)sampler=s.roadSampler;
            if(b.grandstand)sampler=s.grandstandSampler;
            [e setFragmentSamplerState:sampler atIndex:0];
            [e setFragmentTexture:textured ? s.textures[(NSUInteger)texture] : s.whiteTexture atIndex:0];
            [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:b.count indexType:MTLIndexTypeUInt32 indexBuffer:s.indexBuffer indexBufferOffset:(NSUInteger)b.first*4];
        };
        auto opaque=[&](const Batch &b){return !b.blend && !b.decalBias && !(isRally && b.gear && paintedCar(b));};
        if(capture){
            // Split the existing opaque pass at the world/actor boundary.
            // No duplicate geometry and no read/write alias with the target.
            for(const auto &b:s.batches)if(b.instance<0 && opaque(b))drawBatch(b);
            [e endEncoding];
            auto compute=[cb computeCommandEncoder];
            if(compute){
                [compute setComputePipelineState:s.captureScenery];
                [compute setTexture:worldTarget atIndex:0];
                [compute setTexture:s.depthTexture atIndex:1];
                [compute setTexture:s.reflectionMap atIndex:2];
                float2 depthTerms={projection.columns[3].z,projection.columns[2].z};
                [compute setBytes:&depthTerms length:sizeof(depthTerms) atIndex:0];
                uint32_t row=(uint32_t)viewport.originY/2;
                NSUInteger rows=((NSUInteger)(viewport.originY+viewport.height)+1)/2-row;
                [compute setBytes:&row length:sizeof(row) atIndex:1];
                [compute dispatchThreads:MTLSizeMake(((NSUInteger)sceneWidth+1)/2,rows,1)
                   threadsPerThreadgroup:MTLSizeMake(8,8,1)];
                [compute endEncoding];
                sceneRegion=(float4){(float)viewport.originX,(float)viewport.originY,(float)viewport.width,(float)viewport.height};
                s.reflectedScene=true;
            }
            pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
            pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionLoad;
            pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=MTLStoreActionDontCare;
            e=[cb renderCommandEncoderWithDescriptor:pass];
            [e setViewport:viewport];
            if(s.splitActive || zoom<1)[e setScissorRect:(MTLScissorRect){0,(NSUInteger)viewport.originY,(NSUInteger)sceneWidth,(NSUInteger)viewport.height}];
            [e setFrontFacingWinding:worldWinding(mirror)];
            [e setVertexBuffer:s.normalBuffer offset:0 atIndex:2];
            [e setVertexBuffer:s.vertexBuffer offset:0 atIndex:0];
            if(!s.grains.empty())[e setFragmentBytes:&contacts length:sizeof(contacts) atIndex:3];
            for(const auto &b:s.batches)if(b.instance>=0 && opaque(b))drawBatch(b);
        }else if(!s.livePath||s.liveNative)for(const Batch &b:s.batches)if(opaque(b))drawBatch(b);
        if(isRally&&(!s.livePath||s.liveNative)){
            auto eachPart=[&](auto wanted,Layer layer){
                for(const auto &b:s.batches)if(paintedCar(b)&&!b.blend&&!b.decalBias&&wanted(b))drawBatch(b,layer);
            };
            eachPart([](const Batch &b){return b.gear;},Layer::Gear);
            // Take the ground away where a car stands in it, and draw the car
            // once more. Dust and shadows then find its true depth.
            auto near=[&](const Batch &b){return bool(closeBy[(size_t)b.instance]);};
            eachPart(near,Layer::Sunk);
            [e setRenderPipelineState:s.clearDepthPipeline];[e setDepthStencilState:s.clearSunkState];
            [e setStencilReferenceValue:SunkSurface];[e setCullMode:MTLCullModeNone];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            eachPart([&](const Batch &b){return !b.gear && near(b);},Layer::Again);
            eachPart([&](const Batch &b){return b.gear && near(b);},Layer::Gear);
        }
        // Road overlays test against the opaque track, without occluding smoke.
        if(!s.livePath||s.liveNative)for(const Batch &b:s.batches)if(b.decalBias)drawBatch(b);
        std::vector<const Batch *> transparent;
        if(!s.livePath||s.liveNative)for(const Batch &b:s.batches)if(b.blend&&!b.decalBias&&(b.instance<0||carVisible[(size_t)b.instance]))transparent.push_back(&b);
        auto depth=[&](const Batch *b){float4 local={b->center.x,b->center.y,b->center.z,1};float3 world=(batchModel(*b)*local).xyz;float3 delta=world-eye;return simd_length_squared(delta);};
        std::sort(transparent.begin(),transparent.end(),[&](const Batch *a,const Batch *b){return depth(a)>depth(b);});
        for(const Batch *b:transparent){
            if(isRally&&b->overReflection)drawBatch(*b,Layer::OverReflection);
            drawBatch(*b);
        }
    };
    double divider=s.splitActive?(double)(target.height/2):0;
    if(s.splitActive){
        const double half=round(divider*sceneShare.y);
        renderView(false,{0,0,sceneWidth,half,0,1});
        renderView(true,{0,half,sceneWidth,sceneHeight-half,0,1});
        [e setViewport:(MTLViewport){0,0,(double)target.width,(double)target.height,0,1}];
        [e setScissorRect:(MTLScissorRect){0,0,target.width,target.height}];
    }else renderView(false,{0,0,sceneWidth,sceneHeight,0,1});
    s.mirrorActive=false;
    // A selected weather bank or replacement pack also applies to the rear
    // camera. Leave the original HUD crop intact without a valid rear pose.
    const bool changedWeather=(s.nightActive&&!s.originalNight)||(s.fogActive&&!s.originalFog);
    const bool hdMirror=s.scenery.materials>0 || s.hdCarTextures>0 || s.hdTerrainBatches>0;
    if(s.liveNative&&!s.splitActive&&!s.liveSceneOnly&&(changedWeather||hdMirror)&&latest.pose.rear.valid&&!samples.empty()){
        for(const auto &rect:latest.hud)if(isRearView(rect)){
            float scale=(float)target.height/s.framebufferTexture.height;
            double x=hudLeft(rect,scale,s.framebufferTexture.width,target.width),y=rect.y*scale;
            double w=rect.width*scale,h=rect.height*scale;
            if(x>=0&&y>=0&&x+w<=target.width&&y+h<=target.height){
                renderView(true,{x*sceneShare.x,y*sceneShare.y,w*sceneShare.x,h*sceneShare.y,0,1});
                s.mirrorActive=true;
                [e setViewport:(MTLViewport){0,0,(double)target.width,(double)target.height,0,1}];
                [e setScissorRect:(MTLScissorRect){0,0,target.width,target.height}];
            }
            break;
        }
    }
    if(s.hdAAActive){
        [e endEncoding];
        MTLRenderPassDescriptor *resolve=[MTLRenderPassDescriptor renderPassDescriptor];
        resolve.colorAttachments[0].texture=target;
        resolve.colorAttachments[0].loadAction=MTLLoadActionDontCare;
        resolve.colorAttachments[0].storeAction=MTLStoreActionStore;
        resolve.depthAttachment.texture=s.depthTexture;
        resolve.depthAttachment.loadAction=MTLLoadActionDontCare;
        resolve.depthAttachment.storeAction=MTLStoreActionDontCare;
        resolve.stencilAttachment.texture=s.depthTexture;
        resolve.stencilAttachment.loadAction=MTLLoadActionDontCare;
        resolve.stencilAttachment.storeAction=MTLStoreActionDontCare;
        e=[cb renderCommandEncoderWithDescriptor:resolve];
        [e setRenderPipelineState:s.hdResolve];[e setDepthStencilState:s.flatDepthState];
        [e setFragmentTexture:worldTarget atIndex:0];
        float night=(s.nightActive || s.originalNight) && !s.fogActive && !s.originalFog ? 1.f:0.f;
        // The last pixel of the scene is the last one that may be read. A scene
        // that has to grow gets back some of the crispness that this costs.
        const float4 resolveOptions[2]={{night,(float)divider,(float)(3/zoom),zoom<1?(float)std::min((1-zoom)*1.6,.45):0.f},
            {(float)((sceneWidth-.5)/target.width),(float)((sceneHeight-.5)/target.height),0,0}};
        [e setFragmentBytes:&resolveOptions length:sizeof(resolveOptions) atIndex:0];
        FramebufferUniforms quad{(float4){0,0,1,1},(float4){0,0,sceneShare.x,sceneShare.y}};
        [e setVertexBytes:&quad length:sizeof(quad) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
    }
    if(s.livePath&&s.framebufferTexture){
        if(s.hdAAActive || s.hdInterfaceActive)[e setFragmentSamplerState:s.sampler atIndex:0];
        [e setRenderPipelineState:(s.hdInterfaceActive && !s.liveNative)?s.hdMenu:s.framebufferPipeline];
        [e setDepthStencilState:s.flatDepthState];[e setCullMode:MTLCullModeNone];
        [e setFragmentTexture:s.framebufferTexture atIndex:0];
        float sourceW=s.framebufferTexture.width,sourceH=s.framebufferTexture.height,w=target.width,h=target.height;
        auto quad=[&](float x,float y,float width,float height,float4 uv){
            FramebufferUniforms f{(float4){2*(x+width*.5f)/w-1,1-2*(y+height*.5f)/h,width/w,height/h},uv};
            [e setVertexBytes:&f length:sizeof(f) atIndex:0];[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
        };
        auto rectangle=[&](float x,float y,float width,float height,float sx,float sy,float sw,float sh){quad(x,y,width,height,(float4){sx/sourceW,sy/sourceH,sw/sourceW,sh/sourceH});};
        if(s.liveNative&&!s.liveSceneOnly){float scale=h/sourceH;for(const auto &rect:latest.hud){
            if(s.mirrorActive&&isRearView(rect))continue;
            float x=hudLeft(rect,scale,sourceW,w);
            rectangle(x,rect.y*scale,rect.anchor=="stretch"?w:rect.width*scale,rect.height*scale,rect.x,rect.y,rect.width,rect.height);}
            [e setRenderPipelineState:s.overlayPipeline];
            if(!s.splitActive && s.positionStrip && latest.mode=="race" && latest.hudComplete){
                [e setFragmentTexture:s.stripShade atIndex:0];
                quad((w-sourceW*scale)*.5f+216*scale,(latest.screamer2?10:14)*scale,
                     209*scale,15*scale,(float4){0,0,1,1});
            }
            if(s.hdInterfaceActive){
                [e setRenderPipelineState:s.hdOverlay];
                [e setFragmentTexture:s.interior?:s.whiteTexture atIndex:1];
            }
            for(size_t n=0;n<latest.hudLayers.size();n++){const auto &layer=latest.hudLayers[n];const auto &rect=layer.rect;
                float x=hudLeft(rect,scale,sourceW,w);
                [e setFragmentTexture:s.hudTextures[n] atIndex:0];
                if(s.hdInterfaceActive){
                    bool instruments=s.interior && !s.splitActive && latest.mode=="race" && latest.hudComplete;
                    bool trim=instruments && rect.width>=400 && rect.height>=48 &&
                              (latest.cameraMode==2 || latest.cameraMode==5);
                    float4 layout={rect.x,rect.y,instruments && (NSInteger)n==s.dialLayer?1.f:0.f,trim?1.f:0.f};
                    [e setFragmentBytes:&layout length:sizeof(layout) atIndex:0];
                }
                if(extendDashboard(latest,rect,x)){
                    // Extend only the lower half into the two unused margins.
                    // The original center, instruments and HUD keep their scale.
                    [e setRenderPipelineState:s.dashboardPipeline];
                    quad(0,h*.5f,x,h*.5f,(float4){-1,.5f,1,.5f});
                    quad(w-x,h*.5f,x,h*.5f,(float4){1,.5f,1,.5f});
                    [e setRenderPipelineState:s.overlayPipeline];
                }
                quad(x,rect.y*scale,rect.anchor=="stretch"?w:rect.width*scale,rect.height*scale,(float4){0,0,1,1});
            }
            s.race.parts=0;
            if(!latest.raceHuds.empty() && s.race.pipeline && s.race.canvas.glyphs && (latest.raceHuds.size()==2)==s.splitActive){
                auto values=latest.raceHuds;
                if(!s.splitActive)for(const auto &rect:latest.hud)values[0].mirror|=isRearView(rect);
                // The clocks run with the picture, not in steps of the game.
                const double from=samples[sampleA].gameClock,to=samples[sampleB].gameClock;
                if(counted && from>=0 && to>=0 && latest.gameClock>=0){
                    const double behind=std::clamp(from+(to-from)*replayAlpha-latest.gameClock,-.12,.06);
                    for(auto &v:values)if(!v.finished)for(double *time:{&v.lapTime,&v.totalTime})if(*time>0)*time=std::max(*time+behind,0.);
                }
                s.race.draw(e,s.device,std::move(values),w,h);
            }
            if(stage || pausing)s.pages.draw(e,s.device,s.race.pipeline,nil,*latest.menu,stage,w,h);
        }
        else if(!s.liveNative && pages){
            s.pages.drawBackdrop(e,s.skySampler,s.whiteTexture,w,h);
            s.pages.draw(e,s.device,s.race.pipeline,s.framebufferTexture,*latest.menu,false,w,h);
        }
        else if(!s.liveNative){
            float scale=std::min(w/sourceW,h/sourceH),cw=sourceW*scale,ch=sourceH*scale;
            if(s.hdInterfaceActive)[e setFragmentTexture:s.interior?:s.whiteTexture atIndex:1];
            if(s.hdInterfaceActive && s.interior && (latest.status=="menu" || latest.status=="loading") && w>cw+1){
                // Extend the menu backing only. The actual content and cursor
                // keep their original centered transform.
                float margin=(w-cw)*.5f/cw;
                quad(0,(h-ch)*.5f,w,ch,(float4){-margin,0,1+2*margin,1});
            }else rectangle((w-cw)*.5f,(h-ch)*.5f,cw,ch,0,0,sourceW,sourceH);
        }
    }
    [e endEncoding];
    if(drawable&&target!=drawable.texture){
        MTLRenderPassDescriptor *output=[MTLRenderPassDescriptor renderPassDescriptor];
        output.colorAttachments[0].texture=drawable.texture;output.colorAttachments[0].loadAction=MTLLoadActionClear;
        output.colorAttachments[0].storeAction=MTLStoreActionStore;output.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,1);
        id<MTLRenderCommandEncoder> presentation=[cb renderCommandEncoderWithDescriptor:output];
        [presentation setRenderPipelineState:s.presentationPipeline];[presentation setFragmentTexture:target atIndex:0];
        [presentation setFragmentSamplerState:s.sampler atIndex:0];
        float renderAspect=(float)target.width/target.height,displayAspect=(float)drawable.texture.width/drawable.texture.height;
        FramebufferUniforms destination{(float4){0,0,std::min(1.f,renderAspect/displayAspect),std::min(1.f,displayAspect/renderAspect)},(float4){0,0,1,1}};
        [presentation setVertexBytes:&destination length:sizeof(destination) atIndex:0];
        [presentation drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[presentation endEncoding];
    }
    // One picture after another of the same race counts.
    const bool inRace=s.liveNative && counted && latest.mode=="race" && latest.status=="race" && !latest.menu;
    const bool raced=inRace && s.racing;s.racing=inRace;
    auto figures=std::make_shared<FrameMetrics::Hitches::Figures>();figures->gap=s.callbackGap;
    if (drawable) {
        __weak PreviewRenderer *weakSelf=self;
        const uint64_t generation=s.foregroundGeneration.load();const bool wasForeground=s.foreground.load();
        [drawable addPresentedHandler:^(id<MTLDrawable> d) {
            PreviewRenderer *strongSelf=weakSelf;if (!strongSelf) return;
            std::lock_guard<std::mutex> guard(strongSelf->state->metricsLock);
            if (d.presentedTime>0) strongSelf->state->presentedTimes.add(d.presentedTime);
            State &present=*strongSelf->state;
            if(wasForeground&&present.foreground.load()&&generation==present.foregroundGeneration.load()&&d.presentedTime>0){
                if(generation!=present.lastForegroundGeneration){present.lastForegroundGeneration=generation;present.lastForegroundPresent=0;}
                if(d.presentedTime>present.lastForegroundPresent){
                    const double interval=(d.presentedTime-present.lastForegroundPresent)*1000;
                    if(present.lastForegroundPresent>0){
                        present.foregroundIntervals.add(interval);
                        if(raced)present.hitches.add(interval,*figures,d.presentedTime);
                    }
                    present.lastForegroundPresent=d.presentedTime;present.foregroundPresented++;
                }
            }
        }];
        [cb presentDrawable:drawable];
    }
    if(counted){
        const bool page=pausing && latest.hudComplete;
        const bool own=s.liveNative && latest.mode=="race" && !s.liveSceneOnly && latest.hudComplete && latest.hudLayers.empty() &&
            (!latest.raceHuds.empty() || page) && std::all_of(latest.hud.begin(),latest.hud.end(),isRearView) && (latest.hud.empty() || s.mirrorActive);
        [self noteOriginalUnseen:own];
    }
    double encoded=(nowSeconds()-cpu)*1000;
    const bool adapting=adaptive && drawable;
    __weak PreviewRenderer *weakSelf=self;
    [cb addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        PreviewRenderer *strongSelf=weakSelf;
        if (strongSelf) {
            State &ss=*strongSelf->state;std::lock_guard<std::mutex> guard(ss.metricsLock);
            if (completed.status==MTLCommandBufferStatusCompleted && completed.GPUEndTime>=completed.GPUStartTime){
                const double took=(completed.GPUEndTime-completed.GPUStartTime)*1000;
                ss.gpuMs.add(took);figures->card=took;
                if(adapting)ss.sceneScale.took(took,zoom,completed.GPUEndTime);
            }
            figures->encode=encoded;
            if(completed.status==MTLCommandBufferStatusError){ss.gpuErrors++;ss.lastGpuError=completed.error.localizedDescription;if(ss.gpuErrors==1)fprintf(stderr,"Metal frame failed: %s\n",ss.lastGpuError.UTF8String);
                // After repeated faults macOS ignores everything this process asks of the card.
                if(++ss.gpuErrorsInARow==60){leaveDriverNote();dispatch_async(dispatch_get_main_queue(),^{
                    PreviewRenderer *r=weakSelf;if(r&&!r->state->startupError)r->state->startupError=
                        say(@"The graphics card stopped working. Please close this window and start the game again.",@"Die Grafikkarte antwortet nicht mehr. Bitte dieses Fenster schließen und das Spiel neu starten.");});}
            }else ss.gpuErrorsInARow=0;
            ss.encodeMs.add(encoded);dispatch_semaphore_signal(ss.inFlight);
        }
    }];
    s.feedGap={};
    s.lastRacePresentation=s.liveNative && latest.hasCamera && latest.hudComplete && !s.liveSceneOnly ? latest.raceSample : RaceCameraSample{};
    if(s.livePath){if(s.liveNative)s.nativeFrames++;else s.fallbackFrames++;}
    s.frames++;[cb commit];return cb;
}
- (void)drawInMTKView:(MTKView *)view {
    @autoreleasepool {
        double begin=nowSeconds();id<CAMetalDrawable> d=view.currentDrawable;
        state->presentAt=begin+1.0/std::max<NSInteger>(view.preferredFramesPerSecond,30);
        [self renderDrawable:d inView:view callbackAt:begin drawableWait:(nowSeconds()-begin)*1000];
    }
}
- (void)setForeground:(BOOL)active {
    if(state->foreground.exchange(active)!=bool(active))state->foregroundGeneration.fetch_add(1);
}
- (void)renderDrawable:(id<CAMetalDrawable>)d inView:(MTKView *)view callbackAt:(double)begin drawableWait:(double)wait {
    @autoreleasepool {
        {std::lock_guard<std::mutex> guard(state->metricsLock);
            state->callbackGap=state->drawTimes.count?(begin-state->drawTimes.last)*1000:0;
            state->drawTimes.add(begin);state->drawableWaitMs.add(wait);}
        CGSize expected=synchronizeGameDrawable(view);
        NSSize points=[view convertRect:view.bounds toView:nil].size;
        state->windowContentWidth=points.width;state->windowContentHeight=points.height;
        state->viewBoundsSize=view.bounds.size;state->viewFrameSize=view.frame.size;state->viewBackingSize=expected;state->viewDrawableSize=view.drawableSize;
        state->layerBoundsSize=view.layer.bounds.size;state->layerDrawableSize=((CAMetalLayer *)view.layer).drawableSize;
        state->windowLayoutSize=view.window.contentLayoutRect.size;state->fullScreen=(view.window.styleMask&NSWindowStyleMaskFullScreen)!=0;
        if (!d) return;
        state->drawableWidth=d.texture.width;state->drawableHeight=d.texture.height;
        if(d.texture.width!=(NSUInteger)expected.width||d.texture.height!=(NSUInteger)expected.height){state->staleDrawableDrops++;return;}
        id<MTLTexture> target=d.texture;
        if(state->render4K){
            NSUInteger width=state->widescreen?3840:2880;
            if(!state->render4KTexture||state->render4KTexture.width!=width){
                MTLTextureDescriptor *description=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:2160 mipmapped:NO];
                description.storageMode=MTLStorageModePrivate;description.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
                state->render4KTexture=[state->device newTextureWithDescriptor:description];
            }
            target=state->render4KTexture;
        }else if(state->livePath){
            NSUInteger ax=state->widescreen?16:4,ay=state->widescreen?9:3;
            NSUInteger units=std::max((NSUInteger)1,std::min(d.texture.width/ax,d.texture.height/ay));
            NSUInteger width=units*ax,height=units*ay;
            if(width!=d.texture.width||height!=d.texture.height){
                if(!state->widescreenTexture||state->widescreenTexture.width!=width||state->widescreenTexture.height!=height){
                    MTLTextureDescriptor *description=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];
                    description.storageMode=MTLStorageModePrivate;description.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
                    state->widescreenTexture=[state->device newTextureWithDescriptor:description];
                }
                target=state->widescreenTexture;
            }
        }
        if(![self encodeTo:target drawable:d])return;
        if(state->livePath){
            NSTextField *label=(NSTextField *)[view viewWithTag:701];NSString *message=nil;
            if(state->startupError.length)message=state->startupError;
            else if(!state->framebufferTexture&&!state->liveNative)message=[NSString stringWithFormat:say(@"Starting %@…",@"%@ startet …"),applicationTitle()];
            else if(state->liveAge>.75)message=[NSString stringWithFormat:say(@"Reconnecting to %@…",@"Neue Verbindung zu %@ …"),applicationTitle()];
            if(!message&&state->liveNative&&state->liveSceneOnly)message=@"Diagnostic view: original overlays hidden";
            // Unchanged labels would still be drawn anew with every picture.
            auto write=[](NSTextField *field,BOOL hidden,NSString *text){
                if(field.isHidden!=hidden)field.hidden=hidden;
                if(!hidden && ![field.stringValue isEqual:text])field.stringValue=text;
            };
            write(label,!message.length,message);
            NSTextField *partial=(NSTextField *)[view viewWithTag:702];
            BOOL partialActive=state->liveNative&&state->livePartialHud&&!state->liveSceneOnly;
            write(partial,!(partialActive||(!state->liveNative&&!state->originalView&&state->liveNotice.length)),
                  partialActive?say(@"Experimental Metal view · some overlays unavailable",@"Neue Ansicht im Versuch · einige Anzeigen fehlen"):state->liveNotice?:@"");
        }
        if (nowSeconds()-state->lastTitle>1) {
            state->lastTitle=nowSeconds();NSDictionary *m=[self metrics];
            NSString *title=state->livePath?applicationTitle():state->sceneName;
            if(state->livePath&&state->pagesActive)view.window.title=title;
            else if(state->livePath&&!state->liveNative)view.window.title=[NSString stringWithFormat:say(@"%@ — Original view",@"%@ — Originalansicht"),title];
            else view.window.title=[NSString stringWithFormat:@"%@ — Metal • %.1f FPS • %lux%lu%@",title,[m[@"recent_presented_fps"] doubleValue],(unsigned long)state->renderWidth,(unsigned long)state->renderHeight,
                                    spareGraphicsInUse?[@" • " stringByAppendingString:state->device.name]:@""];
            // A disk can take its time. The next picture does not wait for it.
            if(state->livePath&&state->reportPath)dispatch_async(state->files,^{@autoreleasepool{[self writeMetrics:m];}});
        }
    }
}
- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {(void)view;(void)size;}
- (NSDictionary *)metrics {
    State &s=*state;std::lock_guard<std::mutex> guard(s.metricsLock);
    auto intervals=s.presentedTimes.intervals();
    NSMutableDictionary *result=[@{@"scene":s.scenePath,@"device":s.device.name,@"drawable_width":@(s.renderWidth),@"drawable_height":@(s.renderHeight),@"submitted_frames":@(s.frames),@"native_world_frames":@(s.nativeFrames),@"original_fallback_frames":@(s.fallbackFrames),@"presented_frames":@(s.presentedTimes.session.count),@"presented_fps":@(s.presentedTimes.session.hz()),@"recent_presented_fps":@(s.presentedTimes.recentHz()),@"metrics_window_samples":@(FrameMetrics::window),@"present_interval_p50_ms":@(percentile(intervals,.5)),@"present_interval_p95_ms":@(percentile(intervals,.95)),@"gpu_mean_ms":@(s.gpuMs.mean()),@"gpu_p95_ms":@(percentile(s.gpuMs.values(),.95)),@"cpu_encode_p95_ms":@(percentile(s.encodeMs.values(),.95)),@"vertices":@(s.vertices),@"triangles":@(s.triangles),@"draw_batches":@(s.batches.size()),@"textures":@(s.textures.count),@"replay_camera_samples":@(s.replay.size()),@"cars":@(std::count_if(s.cars.begin(),s.cars.end(),[](const auto &c){return !c.effect;})),@"visible_cars":@(s.visibleCars),@"visible_effects":@(s.visibleEffects),@"car_triangles":@(s.carTriangles),@"replay_instance_samples":@(s.carPoseSamples),@"car_pose_source":s.replay.empty()?@"captured fixed poses":@"recorded id+model-guarded root poses; position lerp and quaternion slerp",@"car_limitations":@"frozen wheel/part poses; approximate reflection UV; batch-sorted transparency",@"physics_execution":@"none: viewer reads captured game geometry/camera poses",@"render_target_fps":@60} mutableCopy];
    result[@"conditions_preset"]=[NSString stringWithUTF8String:Conditions::key(s.conditionsTransition.target)];
    result[@"native_split_active"]=@(s.splitActive);
    result[@"hd_aa_active"]=@(s.hdAAActive);
    result[@"hd_interface_active"]=@(s.hdInterfaceActive);
    result[@"hd_road_anisotropy"]=@(s.roadSampler && s.hdTerrainBatches?8:0);
    result[@"hd_track_id"]=@(s.scenery.track);
    result[@"hd_effect_textures"]=@(s.scenery.effects);
    result[@"hd_scenery_textures"]=@(s.scenery.materials);
    result[@"hd_enlarged_textures"]=@(s.scenery.enlarged);
    result[@"hd_grains"]=@(s.grains.size());
    result[@"hd_ground_map"]=@(!s.grains.empty() && s.grains.front().above!=nil);
    result[@"hd_scene_load_ms"]=@(s.sceneLoadMs);
    result[@"hd_sky_active"]=@(s.hdSkyActive);
    result[@"hd_terrain_batches"]=@(s.hdTerrainBatches);
    result[@"reshaped_cars"]=@(s.reshapedCars);
    result[@"hd_car_textures"]=@(s.hdCarTextures);
    result[@"hd_tread_batches"]=@(s.hdTreads);
    result[@"hd_contact_wheels"]=@(s.contactWheels);
    result[@"hd_scene_reflections"]=@(s.reflectedScene);
    result[@"hd_window_batches"]=@(s.hdPanes);
    result[@"conditions_night_weight"]=@(s.conditionsWeights.x);result[@"conditions_fog_weight"]=@(s.conditionsWeights.y);
    result[@"conditions_applied"]=@(s.conditionsApplied);result[@"conditions_physics"]=@"visual only; original clocks and handling unchanged";
    result[@"original_night_available"]=@(s.nightAvailable);result[@"original_night_active"]=@(s.nightActive);result[@"original_track_is_night"]=@(s.originalNight);
    if(!s.nightReason.empty())result[@"original_night_notice"]=[NSString stringWithUTF8String:s.nightReason.c_str()];
    result[@"original_fog_available"]=@(s.fogAvailable);result[@"original_fog_active"]=@(s.fogActive);result[@"original_track_is_fog"]=@(s.originalFog);
    result[@"fog_lookup"]=@"original 64-entry Glide table indexed by camera W depth";
    if(!s.fogReason.empty())result[@"original_fog_notice"]=[NSString stringWithUTF8String:s.fogReason.c_str()];
    if(s.articulatedCars&&(s.livePath||!s.replayActors.empty())){
        result[@"car_pose_source"]=s.livePath?@"completed live actor ticks":@"captured actor ticks independent of camera resampling";
        result[@"car_limitations"]=@"Original car part poses and reflection state. Transparency sorted per batch.";
    }
    if(s.independentParts){result[@"dynamic_part_instances"]=@(s.cars.size());result[@"cars"]=NSNull.null;result[@"car_limitations"]=@"live independent actor-part transforms; authored A0 reflections and E0 glow/shadow masks; original palette effects use true-color alpha; texture frames use the original actor selector and clock";}
    result[@"window_content_width"]=@(s.windowContentWidth);result[@"window_content_height"]=@(s.windowContentHeight);
    result[@"view_frame_width"]=@(s.viewFrameSize.width);result[@"view_frame_height"]=@(s.viewFrameSize.height);
    result[@"view_bounds_width"]=@(s.viewBoundsSize.width);result[@"view_bounds_height"]=@(s.viewBoundsSize.height);
    result[@"view_backing_width"]=@(s.viewBackingSize.width);result[@"view_backing_height"]=@(s.viewBackingSize.height);
    result[@"view_drawable_width"]=@(s.viewDrawableSize.width);result[@"view_drawable_height"]=@(s.viewDrawableSize.height);
    result[@"layer_bounds_width"]=@(s.layerBoundsSize.width);result[@"layer_bounds_height"]=@(s.layerBoundsSize.height);
    result[@"layer_drawable_width"]=@(s.layerDrawableSize.width);result[@"layer_drawable_height"]=@(s.layerDrawableSize.height);
    result[@"window_layout_width"]=@(s.windowLayoutSize.width);result[@"window_layout_height"]=@(s.windowLayoutSize.height);
    result[@"fullscreen"]=@(s.fullScreen);result[@"stale_drawable_drops"]=@(s.staleDrawableDrops);
    if(s.drawableWidth&&s.drawableHeight&&s.windowContentHeight&&s.renderHeight)
        result[@"presented_scene_aspect_ratio"]=@(((double)s.renderWidth/s.renderHeight)*(s.windowContentWidth/s.windowContentHeight)/((double)s.drawableWidth/s.drawableHeight));
    result[@"s1_reflection_triangles"]=@(s.reflectionTriangles);result[@"s1_reflection_batches_drawn"]=@(s.reflectionDraws);
    result[@"weather_mirror_active"]=@(s.mirrorActive);
    result[@"race_instruments"]=@{@"wanted":@(s.race.wanted),@"ready":@(s.race.ready()),@"parts_drawn":@(s.race.parts),
        @"glyph_sheets":@(s.race.canvas.builds),@"scale":@(s.race.canvas.sheet.scale)};
    result[@"menu_pages"]=@{@"ready":@(s.pages.ready()),@"active":@(s.pagesActive),@"parts_drawn":@(s.pages.parts),@"paintings":@(s.pages.paintings),@"glyph_sheets":@(s.pages.canvas.builds)};
    result[@"sky_active"]=@(s.skyActive);result[@"hud_alpha_layers"]=@(s.hudTextures.count);result[@"backface_culling"]=@(s.cullBackFaces);result[@"game_aspect_ratio"]=s.renderHeight?@((double)s.renderWidth/s.renderHeight):@0;
    result[@"original_game_view_selected"]=@(s.originalView);result[@"partial_hud_opt_in"]=@(s.allowPartialHud);result[@"hud_coverage"]=s.liveNative&&s.livePartialHud?@"primary-instruments-only":@"complete-or-not-active";result[@"gpu_errors"]=@(s.gpuErrors);if(s.lastGpuError)result[@"last_gpu_error"]=s.lastGpuError;result[@"render_width"]=@(s.renderWidth);result[@"render_height"]=@(s.renderHeight);result[@"render_4k_selected"]=@(s.render4K);result[@"widescreen_selected"]=@(s.widescreen);result[@"extended_distance_selected"]=@(s.extendedDistance);result[@"active_far_plane"]=@(s.activeFarPlane);if(s.drawableWidth){result[@"drawable_width"]=@(s.drawableWidth);result[@"drawable_height"]=@(s.drawableHeight);}
    if(s.livePath){std::lock_guard<std::mutex> liveGuard(s.liveLock);result[@"live_states"]=@(s.liveStates);
        result[@"race_steps"]=@{@"count":@(s.raceSteps),@"late":@(s.lateSteps),@"longest_ms":@(s.longestStep*1000)};
        result[@"live_parse_errors"]=@(s.liveParseErrors);if(s.liveParseErrors)result[@"last_live_parse_error"]=[NSString stringWithUTF8String:s.liveParseProblem.c_str()]?:@"";result[@"live_state_age_ms"]=@(s.liveAge*1000);result[@"live_pose_age_ms"]=@(s.livePoseAge*1000);result[@"interpolation_delay_ms"]=@(s.liveDelay*1000);result[@"diagnostic_live_scene_only"]=@(s.liveSceneOnly);result[@"presentation_mode"]=s.liveNative?(s.liveSceneOnly?@"native-scene-only-diagnostic":@"native-world-with-original-HUD"):@"original-framebuffer-fallback";result[@"input_published_sequence"]=@(s.inputSeq);result[@"car_pose_source"]=@"live atomic game snapshots; id+model guards; delayed position/quaternion interpolation";result[@"physics_execution"]=@"external DOSBox game runtime; renderer never advances physics";}
    if(s.diagnosticCapture){result[@"diagnostic_capture_replay"]=@YES;result[@"physics_execution"]=@"none: immutable captured pose used for diagnostic comparison";}
    result[@"camera_hold_callbacks"]=@(s.cameraHolds);
    result[@"feed_hold_callbacks"]=@(s.feedHolds);
    if(s.holdingCamera)result[@"presentation_mode"]=s.feedGap.active?@"waiting-for-race-feed":
        (s.lastRacePresentation.game==RaceGame::Rally?@"waiting-for-rally-camera":@"waiting-for-s2-camera");
    result[@"scene_scale"]=@{@"now":@(s.shownScale),@"lowest":@(s.sceneScale.lowest()),@"changes":@(s.sceneScale.changes())};
    result[@"playback"]=@{@"behind_ms":@(s.liveDelay*1000),@"waiting_pictures":@(s.waitingPictures),@"stale_holds":@(s.staleHolds)};
    result[@"race_pictures"]=@{@"count":@(s.hitches.pictures),@"late":@(s.hitches.late()),@"longest_ms":@(s.hitches.longest),
        @"late_system":@(s.hitches.called),@"late_app":@(s.hitches.described),@"late_card":@(s.hitches.drawn),@"late_other":@(s.hitches.other)};
    result[@"frame_latency"]=@(s.frameLatency);
    result[@"socket"]=@(s.channel.connected);result[@"original_unseen"]=@(s.originalUnseen);
    result[@"draw_callbacks"]=@(s.drawTimes.count);
    result[@"draw_callback_hz"]=@(s.drawTimes.hz());
    result[@"drawable_wait_p95_ms"]=@(percentile(s.drawableWaitMs.values(),.95));
    result[@"foreground_presented_frames"]=@(s.foregroundPresented);
    result[@"foreground_presented_fps"]=@(s.foregroundIntervals.sum>0?1000/s.foregroundIntervals.mean():0);
    result[@"foreground_present_interval_p95_ms"]=@(percentile(s.foregroundIntervals.values(),.95));
    result[@"display_scheduler"]=s.displayScheduler;
    result[@"display_target_hz"]=@(s.displayTargetTimes.hz());
    return result;
}
- (void)writeReport {
    [self writeMetrics:[self metrics]];
}
- (void)writeMetrics:(NSDictionary *)m {
    NSData *d=[NSJSONSerialization dataWithJSONObject:m options:NSJSONWritingPrettyPrinted error:nil];
    if (state->reportPath) [d writeToFile:state->reportPath atomically:YES];
    fprintf(stdout,"%s\n",[[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] UTF8String]);
}
@end

API_AVAILABLE(macos(14.0))
@interface MetalDisplayDriver:NSObject<CAMetalDisplayLinkDelegate>
@property(nonatomic,strong)CAMetalDisplayLink *link;
@property(nonatomic,weak)MTKView *view;
@property(nonatomic,weak)PreviewRenderer *renderer;
- (instancetype)initWithView:(MTKView *)view renderer:(PreviewRenderer *)renderer;
- (void)stop;
@end
@implementation MetalDisplayDriver
- (instancetype)initWithView:(MTKView *)view renderer:(PreviewRenderer *)renderer {
    self=[super init];if(!self)return nil;
    if(![view.layer isKindOfClass:CAMetalLayer.class])return nil;
    self.view=view;self.renderer=renderer;CAMetalLayer *layer=(CAMetalLayer *)view.layer;
    layer.presentsWithTransaction=NO;layer.displaySyncEnabled=YES;layer.maximumDrawableCount=3;
    self.link=[[CAMetalDisplayLink alloc] initWithMetalLayer:layer];self.link.delegate=self;
    self.link.preferredFrameRateRange=CAFrameRateRangeMake(60,60,60);self.link.preferredFrameLatency=1;
    renderer->state->displayScheduler=@"CAMetalDisplayLink-60";
    [self.link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];self.link.paused=NO;
    return self;
}
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    @autoreleasepool{
        double begin=nowSeconds();PreviewRenderer *renderer=self.renderer;MTKView *view=self.view;if(!renderer||!view)return;
        {std::lock_guard<std::mutex> guard(renderer->state->metricsLock);auto &times=renderer->state->displayTargetTimes;
            if(update.targetPresentationTimestamp>0&&update.targetPresentationTimestamp>times.last)times.add(update.targetPresentationTimestamp);
            // Several pictures lately were not ready in time. From now on each
            // one is begun a refresh earlier: a little more delay, no hitches.
            if(link.preferredFrameLatency<2&&renderer->state->hitches.often())link.preferredFrameLatency=2;
            renderer->state->frameLatency=(int)link.preferredFrameLatency;}
        renderer->state->presentAt=update.targetPresentationTimestamp;
        // The display link supplies the drawable. Never ask MTKView/currentDrawable
        // or CAMetalLayer/nextDrawable from this path.
        [renderer renderDrawable:update.drawable inView:view callbackAt:begin drawableWait:0];
    }
}
- (void)stop {[self.link invalidate];self.link=nil;}
@end

static NSString *gameKey(NSEvent *event) {
    switch(event.keyCode){
        case 126:return @"up";case 125:return @"down";case 123:return @"left";case 124:return @"right";
        case 36:case 76:return @"enter";case 53:return @"escape";case 49:return @"space";case 48:return @"tab";case 51:return @"backspace";
        case 56:return @"lshift";case 60:return @"rshift";case 59:case 62:return @"ctrl";case 58:case 61:return @"alt";
        case 122:return @"f1";case 120:return @"f2";case 99:return @"f3";case 118:return @"f4";case 96:return @"f5";case 97:return @"f6";
        case 98:return @"f7";case 100:return @"f8";case 101:return @"f9";case 109:return @"f10";case 103:return @"f11";case 111:return @"f12";
    }
    NSString *text=event.charactersIgnoringModifiers.lowercaseString;
    if(text.length==1){unichar c=[text characterAtIndex:0];if((c>='a'&&c<='z')||(c>='0'&&c<='9'))return text;}
    return nil;
}
@interface PreviewView:MTKView
@end
@implementation PreviewView
- (BOOL)acceptsFirstResponder {return YES;}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];synchronizeGameDrawable(self);}
- (void)setBoundsSize:(NSSize)size {[super setBoundsSize:size];synchronizeGameDrawable(self);}
- (void)viewDidMoveToWindow {[super viewDidMoveToWindow];synchronizeGameDrawable(self);}
- (void)layout {
    [super layout];
    synchronizeGameDrawable(self);
}
- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    synchronizeGameDrawable(self);
}
- (void)keyDown:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;
    if(r->state->livePath){if(event.modifierFlags&NSEventModifierFlagCommand){[super keyDown:event];return;}r->state->inputFocused=true;if(!event.isARepeat)[r setGameKey:gameKey(event) code:event.keyCode down:YES];return;}
    if (!event.charactersIgnoringModifiers.length)return;
    State &s=*r->state;unichar key=[event.charactersIgnoringModifiers characterAtIndex:0];
    if(key==NSLeftArrowFunctionKey)s.yaw-=.12f;
    else if(key==NSRightArrowFunctionKey)s.yaw+=.12f;
    else if(key==NSUpArrowFunctionKey)s.pitch=std::min(s.pitch+.06f,1.48f);
    else if(key==NSDownArrowFunctionKey)s.pitch=std::max(s.pitch-.06f,.05f);
    else if(key==' ') {s.yaw+=(s.animate ? (float)(nowSeconds()-s.started)*.07f : 0);s.started=nowSeconds();s.animate=!s.animate;}
    else if(key=='r'||key=='R'){s.distance=s.radius*1.65f;s.pitch=.85f;s.yaw=.5f;s.started=nowSeconds();}
    else if(key=='c'||key=='C')s.followReplay=!s.followReplay;
    else [super keyDown:event];
}
- (void)keyUp:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;if(r->state->livePath){[r setGameKey:r->state->pressedCodes[@(event.keyCode)]?:gameKey(event) code:event.keyCode down:NO];return;}[super keyUp:event];
}
- (void)flagsChanged:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;if(r->state->livePath){NSString *key=gameKey(event);if(key){BOOL down=r->state->pressedCodes[@(event.keyCode)]==nil;[r setGameKey:key code:event.keyCode down:down];}return;}[super flagsChanged:event];
}
- (void)scrollWheel:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;State &s=*r->state;
    if(s.livePath)return;
    s.distance=std::clamp(s.distance*expf((float)event.scrollingDeltaY*.025f),s.radius*.02f,s.radius*8.f);
}
@end
// The new instruments are the default. This remembers the other choice.
static NSString *const originalInstrumentsKey=@"OriginalInstruments";
@interface PreviewApp:NSObject<NSApplicationDelegate,NSWindowDelegate,NSMenuItemValidation>
@property(nonatomic,strong)NSWindow *window;
@property(nonatomic,strong)PreviewRenderer *renderer;
@property(nonatomic,strong)id displayDriver;
- (void)installMenus;
- (void)changeConditions:(NSMenuItem *)item;
- (void)changeInstruments:(NSMenuItem *)item;
- (BOOL)validateMenuItem:(NSMenuItem *)item;
@end
@implementation PreviewApp
- (void)fitInitialGameWindow {
    // Screen metadata can be unavailable until orderFront. Fit the actual
    // constrained content, rather than keeping an independently clamped width.
    if(self.window.styleMask&NSWindowStyleMaskFullScreen)return;
    NSSize current=self.window.contentView.bounds.size;
    if(current.width<=0||current.height<=0)return;
    CGFloat aspect=self.renderer->state->widescreen?16.0/9.0:4.0/3.0;
    CGFloat width=std::min(current.width,current.height*aspect),height=width/aspect;
    if(fabs(current.width/current.height-aspect)>.002){
        self.window.contentMinSize=NSMakeSize(std::min((CGFloat)640,width),std::min((CGFloat)(640/aspect),height));
        [self.window setContentSize:NSMakeSize(width,height)];
    }
}
- (void)renderOriginalGame:(NSMenuItem *)item {
    self.renderer->state->originalView=true;self.renderer->state->liveNative=false;[self.renderer publishInput];
    for(NSMenuItem *sibling in item.menu.itemArray)sibling.state=sibling==item?NSControlStateValueOn:NSControlStateValueOff;
}
- (void)renderAtWindowResolution:(NSMenuItem *)item {
    self.renderer->state->render4K=false;self.renderer->state->originalView=false;
    for(NSMenuItem *sibling in item.menu.itemArray)sibling.state=sibling==item?NSControlStateValueOn:NSControlStateValueOff;
}
- (void)renderAt4K:(NSMenuItem *)item {
    self.renderer->state->render4K=true;self.renderer->state->originalView=false;
    for(NSMenuItem *sibling in item.menu.itemArray)sibling.state=sibling==item?NSControlStateValueOn:NSControlStateValueOff;
}
- (void)changeConditions:(NSMenuItem *)item {
    if(item.tag<0||item.tag>2)return;
    if(item.tag==1&&self.renderer->state->nightKnown&&!self.renderer->state->nightAvailable)return;
    if(item.tag==2&&self.renderer->state->fogKnown&&!self.renderer->state->fogAvailable)return;
    self.renderer->state->conditionsTransition.select(static_cast<Conditions::Preset>(item.tag),nowSeconds());
    for(NSMenuItem *sibling in item.menu.itemArray)sibling.state=sibling==item?NSControlStateValueOn:NSControlStateValueOff;
}
- (void)changeInstruments:(NSMenuItem *)item {
    self.renderer->state->race.wanted=item.tag==0;
    [NSUserDefaults.standardUserDefaults setBool:item.tag!=0 forKey:originalInstrumentsKey];
    [self.renderer publishInput];
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if(item.action==@selector(changeInstruments:))
        item.state=(item.tag==0)==self.renderer->state->race.wanted?NSControlStateValueOn:NSControlStateValueOff;
    if(item.action==@selector(changeConditions:)){
        const State &s=*self.renderer->state;
        item.state=static_cast<NSInteger>(s.conditionsTransition.target)==item.tag?NSControlStateValueOn:NSControlStateValueOff;
        if(item.tag==0)item.title=s.originalFog?say(@"Original (Fog)",@"Original (Nebel)"):s.originalNight?say(@"Original (Night)",@"Original (Nacht)"):say(@"Day",@"Tag");
        if(item.tag==1){
            item.toolTip=s.nightReason.empty()?say(@"Uses the original game's night artwork and lights",@"Mit den Nachtbildern und Lichtern des Originals"):[NSString stringWithUTF8String:s.nightReason.c_str()];
            return !s.livePath||(s.nightKnown&&s.nightAvailable);
        }
        if(item.tag==2){
            item.toolTip=s.fogReason.empty()?say(@"Uses the original game's Glide fog table and flat sky fill",@"Mit dem Nebel des Originals"):[NSString stringWithUTF8String:s.fogReason.c_str()];
            return !s.livePath||(s.fogKnown&&s.fogAvailable);
        }
    }
    return YES;
}
- (void)installMenus {
    NSMenu *menu=[NSMenu new],*appMenu=[NSMenu new];NSMenuItem *item=[NSMenuItem new];
    [appMenu addItemWithTitle:[NSString stringWithFormat:say(@"Quit %@",@"%@ beenden"),applicationTitle()] action:@selector(terminate:) keyEquivalent:@"q"];item.submenu=appMenu;[menu addItem:item];NSApp.mainMenu=menu;
    NSMenu *conditionsMenu=[[NSMenu alloc] initWithTitle:say(@"Conditions",@"Licht und Wetter")];
    NSMenuItem *conditionsRoot=[NSMenuItem new];conditionsRoot.title=conditionsMenu.title;conditionsRoot.submenu=conditionsMenu;[menu addItem:conditionsRoot];
    NSArray<NSString *> *conditionTitles=@[say(@"Day",@"Tag"),say(@"Night",@"Nacht"),say(@"Fog",@"Nebel")];
    for(NSInteger index=0;index<3;index++){
        NSMenuItem *condition=[conditionsMenu addItemWithTitle:conditionTitles[index] action:@selector(changeConditions:) keyEquivalent:[NSString stringWithFormat:@"%ld",(long)index+1]];
        condition.target=self;condition.tag=index;condition.keyEquivalentModifierMask=NSEventModifierFlagCommand;
        condition.state=static_cast<NSInteger>(self.renderer->state->conditionsTransition.target)==index?NSControlStateValueOn:NSControlStateValueOff;
    }
    if(raceHudFont()){
        self.renderer->state->race.wanted=![NSUserDefaults.standardUserDefaults boolForKey:originalInstrumentsKey];
        NSMenu *instruments=[[NSMenu alloc] initWithTitle:say(@"Instruments",@"Anzeigen")];
        NSMenuItem *root=[NSMenuItem new];root.title=instruments.title;root.submenu=instruments;[menu addItem:root];
        for(NSInteger index=0;index<2;index++){
            NSMenuItem *choice=[instruments addItemWithTitle:index?@"Original":@"Modern" action:@selector(changeInstruments:) keyEquivalent:index?@"5":@"4"];
            choice.target=self;choice.tag=index;choice.keyEquivalentModifierMask=NSEventModifierFlagCommand;
        }
    }
    if(!self.renderer->state->bundledGameUI){
        NSMenu *renderMenu=[[NSMenu alloc] initWithTitle:@"Rendering"];NSMenuItem *renderRoot=[NSMenuItem new];renderRoot.title=@"Rendering";renderRoot.submenu=renderMenu;[menu addItem:renderRoot];
        NSMenuItem *windowResolution=[renderMenu addItemWithTitle:@"Window Resolution" action:@selector(renderAtWindowResolution:) keyEquivalent:@""];windowResolution.target=self;
        NSMenuItem *resolution4K=[renderMenu addItemWithTitle:self.renderer->state->widescreen?@"4K (3840 × 2160)":@"2160p (2880 × 2160)" action:@selector(renderAt4K:) keyEquivalent:@""];resolution4K.target=self;
        windowResolution.state=self.renderer->state->render4K?NSControlStateValueOff:NSControlStateValueOn;
        resolution4K.state=self.renderer->state->render4K?NSControlStateValueOn:NSControlStateValueOff;
        NSMenuItem *original=[renderMenu addItemWithTitle:@"Original Game View" action:@selector(renderOriginalGame:) keyEquivalent:@""];original.target=self;
    }
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;[self installMenus];
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,1280,720) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
    self.window.title=applicationTitle();self.window.delegate=self;
    CGFloat aspect=self.renderer->state->widescreen?16.0/9.0:4.0/3.0;
    self.window.contentMinSize=NSMakeSize(640,640/aspect);self.window.contentAspectRatio=NSMakeSize(aspect,1);
    self.window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    NSScreen *initialScreen=self.window.screen?:NSScreen.screens.firstObject;
    NSRect available=initialScreen.visibleFrame;
    if(available.size.width>0&&available.size.height>0){
        NSRect content=[self.window contentRectForFrameRect:available];
        CGFloat width=std::min((CGFloat)1280,content.size.width*.9),height=width/aspect;
        if(height>content.size.height*.9){height=content.size.height*.9;width=height*aspect;}
        [self.window setContentSize:NSMakeSize(width,height)];
    }
    PreviewView *view=[[PreviewView alloc] initWithFrame:self.window.contentView.bounds device:self.renderer->state->device];
    view.autoResizeDrawable=NO;view.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;view.colorPixelFormat=MTLPixelFormatBGRA8Unorm;view.depthStencilPixelFormat=MTLPixelFormatInvalid;view.preferredFramesPerSecond=60;view.delegate=self.renderer;view.enableSetNeedsDisplay=NO;view.paused=YES;
    self.window.contentView=view;[self.window center];[self.window makeKeyAndOrderFront:nil];[self.window makeFirstResponder:view];if (@available(macOS 14.0,*)) [NSApp activate]; else [NSApp activateIgnoringOtherApps:YES];
    if(self.renderer->state->livePath){
        NSTextField *label=[NSTextField wrappingLabelWithString:[NSString stringWithFormat:say(@"Starting %@…",@"%@ startet …"),applicationTitle()]];label.tag=701;label.alignment=NSTextAlignmentCenter;label.font=[NSFont systemFontOfSize:18 weight:NSFontWeightMedium];label.textColor=NSColor.whiteColor;label.drawsBackground=YES;label.backgroundColor=[NSColor colorWithWhite:.1 alpha:.92];label.translatesAutoresizingMaskIntoConstraints=NO;[view addSubview:label];
        NSLayoutConstraint *desiredWidth=[label.widthAnchor constraintLessThanOrEqualToAnchor:view.widthAnchor multiplier:.85];desiredWidth.priority=NSLayoutPriorityDefaultHigh;
        [NSLayoutConstraint activateConstraints:@[[label.centerXAnchor constraintEqualToAnchor:view.centerXAnchor],[label.centerYAnchor constraintEqualToAnchor:view.centerYAnchor],[label.widthAnchor constraintLessThanOrEqualToConstant:560],desiredWidth,[label.heightAnchor constraintGreaterThanOrEqualToConstant:64]]];
        NSTextField *partial=[NSTextField labelWithString:@"Experimental Metal view · some overlays unavailable"];partial.tag=702;partial.hidden=YES;partial.font=[NSFont systemFontOfSize:12];partial.textColor=NSColor.whiteColor;partial.drawsBackground=YES;partial.backgroundColor=[NSColor colorWithWhite:.08 alpha:.85];partial.translatesAutoresizingMaskIntoConstraints=NO;[view addSubview:partial];
        [NSLayoutConstraint activateConstraints:@[[partial.leadingAnchor constraintEqualToAnchor:view.leadingAnchor constant:12],[partial.bottomAnchor constraintEqualToAnchor:view.bottomAnchor constant:-12]]];
    }
    [self fitInitialGameWindow];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{[self fitInitialGameWindow];});
    synchronizeGameDrawable(view);
    if(@available(macOS 14.0,*))self.displayDriver=[[MetalDisplayDriver alloc] initWithView:view renderer:self.renderer];
    if(!self.displayDriver)view.paused=NO;
    if (self.renderer->state->duration>0) [NSTimer scheduledTimerWithTimeInterval:self.renderer->state->duration repeats:NO block:^(NSTimer *timer){(void)timer;[NSApp terminate:nil];}];
}
- (void)synchronizeWindowDrawable {
    if([self.window.contentView isKindOfClass:MTKView.class])synchronizeGameDrawable((MTKView *)self.window.contentView);
}
- (void)windowDidResize:(NSNotification *)note {(void)note;[self synchronizeWindowDrawable];}
- (void)windowDidChangeScreen:(NSNotification *)note {(void)note;[self synchronizeWindowDrawable];}
- (void)windowDidEnterFullScreen:(NSNotification *)note {(void)note;[self synchronizeWindowDrawable];}
- (void)windowDidExitFullScreen:(NSNotification *)note {(void)note;[self synchronizeWindowDrawable];}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {(void)app;return YES;}
- (void)windowDidBecomeKey:(NSNotification *)note {(void)note;[self.renderer setForeground:YES];self.renderer->state->inputFocused=true;[self.renderer publishInput];}
- (void)windowDidResignKey:(NSNotification *)note {(void)note;[self.renderer setForeground:NO];[self.renderer releaseInput];}
- (void)windowWillClose:(NSNotification *)note {(void)note;[self.renderer setForeground:NO];[self.renderer releaseInput];}
- (void)applicationDidBecomeActive:(NSNotification *)note {(void)note;if(self.window.keyWindow)[self.renderer setForeground:YES];}
- (void)applicationDidResignActive:(NSNotification *)note {(void)note;[self.renderer setForeground:NO];[self.renderer releaseInput];}
- (void)applicationWillTerminate:(NSNotification *)note {(void)note;if(@available(macOS 14.0,*))[(MetalDisplayDriver *)self.displayDriver stop];[self.renderer setForeground:NO];[self.renderer stopSession];[self.renderer writeReport];}
@end

static void savePNG(id<MTLTexture> texture,NSString *path) {
    NSUInteger width=texture.width,height=texture.height,row=width*4;std::vector<uint8_t> bytes(row*height);
    if(texture.storageMode==MTLStorageModeManaged){
        // The rendered copy lives in video memory until it is synchronized.
        id<MTLCommandBuffer> copy=[[texture.device newCommandQueue] commandBuffer];
        id<MTLBlitCommandEncoder> blit=[copy blitCommandEncoder];
        [blit synchronizeResource:texture];[blit endEncoding];
        [copy commit];[copy waitUntilCompleted];
    }
    [texture getBytes:bytes.data() bytesPerRow:row fromRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0];
    for (NSUInteger i=0;i<bytes.size();i+=4)std::swap(bytes[i],bytes[i+2]);
    NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:(NSInteger)width pixelsHigh:(NSInteger)height bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:(NSInteger)row bitsPerPixel:32];
    memcpy(rep.bitmapData,bytes.data(),bytes.size());NSData *png=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    if (![png writeToFile:path atomically:YES])throw std::runtime_error("Cannot write rendered PNG");
}
static NSString *bundledSupportDirectory(NSString *resources) {
    NSString *support=NSProcessInfo.processInfo.environment[@"SCREAMER_SUPPORT_DIRECTORY"];
    if(support.length){
        if(!support.isAbsolutePath)throw std::runtime_error("Application support override must be absolute");
        return support;
    }
    // Product display names can change without moving existing saves or caches.
    NSString *name=applicationTitle(),*profile=[resources stringByAppendingPathComponent:@"SelectionConfig.json"];
    if([NSFileManager.defaultManager fileExistsAtPath:profile]){
        id stored=jsonFile(profile)[@"support_name"];
        if([stored isKindOfClass:NSString.class]&&[stored length]&&![stored containsString:@"/"]&&
           ![@[@".",@".."] containsObject:stored])name=stored;
    }
    if([name.pathComponents containsObject:@".."]||[name containsString:@"/"])throw std::runtime_error("Invalid application support directory name");
    return [[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support"] stringByAppendingPathComponent:name];
}
static NSDictionary *prepareBundledSession(NSString *resources) {
    NSString *support=bundledSupportDirectory(resources);
    NSString *session=[[support stringByAppendingPathComponent:@"Sessions"] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error=nil;
    if(![NSFileManager.defaultManager createDirectoryAtPath:session withIntermediateDirectories:YES attributes:nil error:&error])throw std::runtime_error("Cannot create the game session folder");
    NSString *log=[session stringByAppendingPathComponent:@"session.log"];
    if(![NSFileManager.defaultManager createFileAtPath:log contents:NSData.data attributes:nil])throw std::runtime_error("Cannot create the session log");
    NSFileHandle *handle=[NSFileHandle fileHandleForWritingAtPath:log];if(!handle)throw std::runtime_error("Cannot open the session log");
    NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:[resources stringByAppendingPathComponent:@"Python/bin/python3.14"]];
    task.qualityOfService=NSQualityOfServiceUserInitiated;
    task.arguments=@[[resources stringByAppendingPathComponent:@"Live/Session.py"],@"--resources",resources,@"--session-dir",session,
        @"--data-dir",[support stringByAppendingPathComponent:@"GameData"],@"--parent-pid",[NSString stringWithFormat:@"%d",getpid()]];
    if(hdTracksRequested)task.arguments=[task.arguments arrayByAddingObject:@"--hd-split"];
    NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
    [environment removeObjectForKey:@"PYTHONPATH"];[environment removeObjectForKey:@"__PYVENV_LAUNCHER__"];
    environment[@"PYTHONHOME"]=[resources stringByAppendingPathComponent:@"Python"];environment[@"PYTHONNOUSERSITE"]=@"1";
    environment[@"PYTHONDONTWRITEBYTECODE"]=@"1";environment[@"PYTHONUNBUFFERED"]=@"1";task.environment=environment;
    task.standardOutput=handle;task.standardError=handle;
    return @{@"task":task,@"log":handle,@"directory":session,@"state":[session stringByAppendingPathComponent:@"state.json"],@"input":[session stringByAppendingPathComponent:@"input.json"]};
}
int main(int argc,const char **argv) {
    @autoreleasepool {try {
        RaceHud::german=[NSLocale.preferredLanguages.firstObject hasPrefix:@"de"];
        if(argc==2 && std::string(argv[1])=="--check-math") {checkProjectionMath();fprintf(stdout,"Projection reference checks passed\n");return 0;}
        NSString *scene=nil,*shader=nil,*replay=nil,*cars=nil,*live=nil,*input=nil,*report=nil,*offscreen=nil;bool noCars=false,liveSceneOnly=false,allowPartialHud=false,widescreen=true,extendedDistance=true;Conditions::Preset requestedConditions=Conditions::Preset::Day;int render4K=-1;int width=3840,height=2160,frames=120;double duration=0,fixedTime=-1,sceneScale=0;
        for(int i=1;i<argc;i++){
            std::string a=argv[i];
            auto next=[&](){if(i+1>=argc)throw std::runtime_error("Missing command argument");return [NSString stringWithUTF8String:argv[++i]];};
            if(a=="--scene")scene=next();else if(a=="--shader")shader=next();else if(a=="--replay")replay=next();else if(a=="--cars")cars=next();else if(a=="--live")live=next();else if(a=="--input")input=next();else if(a=="--no-cars")noCars=true;else if(a=="--live-scene-only")liveSceneOnly=true;else if(a=="--render-4k")render4K=1;else if(a=="--window-resolution")render4K=0;else if(a=="--widescreen")widescreen=true;else if(a=="--original-aspect")widescreen=false;else if(a=="--extended-distance")extendedDistance=true;else if(a=="--standard-distance")extendedDistance=false;else if(a=="--allow-partial-hud")allowPartialHud=true;else if(a=="--report")report=next();else if(a=="--offscreen")offscreen=next();
            else if(a=="--hd-tracks")hdTracksRequested=true;
            else if(a=="--hd-cars")hdCarsRequested=true;
            else if(a=="--scene-scale")sceneScale=std::stod(next().UTF8String);
            else if(a=="--language")RaceHud::german=[next() isEqual:@"de"];
            else if(a=="--conditions"){if(!Conditions::fromString(next().UTF8String,requestedConditions))throw std::runtime_error("Conditions must be day, night or fog");}
            else if(a=="--width")width=std::stoi(next().UTF8String);else if(a=="--height")height=std::stoi(next().UTF8String);else if(a=="--frames")frames=std::stoi(next().UTF8String);else if(a=="--duration")duration=std::stod(next().UTF8String);else if(a=="--time")fixedTime=std::stod(next().UTF8String);else throw std::runtime_error("Unknown command argument");
        }
        NSString *resources=NSBundle.mainBundle.resourcePath;
        NSDictionary *session=nil;NSString *config=[resources stringByAppendingPathComponent:@"LiveConfig.json"];
        if(!live&&!offscreen&&[NSFileManager.defaultManager fileExistsAtPath:config]&&[jsonFile(config)[@"enabled"] boolValue]){
            session=prepareBundledSession(resources);live=session[@"state"];input=session[@"input"];
            driverNoteFile=[bundledSupportDirectory(resources) stringByAppendingPathComponent:@"graphics-driver.txt"];
            if(!report)report=[session[@"directory"] stringByAppendingPathComponent:@"performance.json"];
        }
        if(!scene)scene=[resources stringByAppendingPathComponent:@"Scene/scene.json"];
        if(!shader)shader=[resources stringByAppendingPathComponent:@"World.metal"];
        NSString *bundledReplay=[resources stringByAppendingPathComponent:@"Replay/replay.json"];
        if(!replay && [NSFileManager.defaultManager fileExistsAtPath:bundledReplay])replay=bundledReplay;
        NSString *bundledCars=[resources stringByAppendingPathComponent:@"Cars/scene.json"];
        if(!cars && !noCars && [NSFileManager.defaultManager fileExistsAtPath:bundledCars])cars=bundledCars;
        if(noCars)cars=nil;
        if(live){replay=nil;if(!input)input=[live.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"input.json"];}
        if(width<64||height<64||width>8192||height>8192||frames<1||frames>10000||!std::isfinite(duration)||duration<0||!std::isfinite(fixedTime)||fixedTime< -1)throw std::runtime_error("Invalid preview dimensions or duration");
        PreviewRenderer *renderer=[[PreviewRenderer alloc] initWithScene:scene shader:shader replay:replay cars:cars report:report];renderer->state->conditionsTransition.setImmediate(requestedConditions);renderer->state->widescreen=widescreen;renderer->state->extendedDistance=extendedDistance;renderer->state->render4K=render4K>=0?render4K:([NSFileManager.defaultManager fileExistsAtPath:config]&&[jsonFile(config)[@"render_4k"] boolValue]);renderer->state->allowPartialHud=allowPartialHud||([NSFileManager.defaultManager fileExistsAtPath:config]&&[jsonFile(config)[@"allow_partial_hud"] boolValue]);renderer->state->duration=duration;renderer->state->fixedTime=fixedTime;
        if(sceneScale>0)renderer->state->sceneScale.fix(sceneScale);
        if(live){renderer->state->liveSceneOnly=liveSceneOnly;[renderer startLive:live input:input];}
        if(session){
            // The bridge learns where the socket is.
            NSTask *bridge=session[@"task"];
            if(renderer->state->channel.path)bridge.arguments=[bridge.arguments arrayByAddingObjectsFromArray:@[@"--channel",renderer->state->channel.path]];
            // Exact timers while the game runs, instead of saving energy.
            static id playing=[NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated|NSActivityLatencyCritical reason:@"A race"];
            (void)playing;
            renderer->state->bundledGameUI=true;
            renderer->state->sessionTask=session[@"task"];renderer->state->sessionLog=session[@"log"];renderer->state->sessionDirectory=session[@"directory"];
            __weak PreviewRenderer *weakRenderer=renderer;
            renderer->state->sessionTask.terminationHandler=^(NSTask *task){dispatch_async(dispatch_get_main_queue(),^{PreviewRenderer *r=weakRenderer;if(!r)return;
                [r releaseInput];if(task.terminationReason==NSTaskTerminationReasonExit&&task.terminationStatus==0)[NSApp terminate:nil];
                else r->state->startupError=[NSString stringWithFormat:say(@"%@ stopped unexpectedly. Please close this window and try again.",@"%@ wurde unerwartet beendet. Bitte dieses Fenster schließen und noch einmal versuchen."),applicationTitle()];});};
            NSError *error=nil;if(![renderer->state->sessionTask launchAndReturnError:&error])renderer->state->startupError=[NSString stringWithFormat:say(@"Unable to start %@. The game runtime could not be launched.",@"%@ konnte nicht starten."),applicationTitle()];
        }
        if(offscreen){
            renderer->state->displayScheduler=@"offscreen-unpaced";
            MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)width height:(NSUInteger)height mipmapped:NO];d.storageMode=uploadStorage(renderer->state->device);d.usage=MTLTextureUsageRenderTarget;
            id<MTLTexture> target=[renderer->state->device newTextureWithDescriptor:d];
            if(live){
                double deadline=nowSeconds()+8;
                do{
                    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
                    id<MTLCommandBuffer> warm=[renderer encodeTo:target drawable:nil];[warm waitUntilCompleted];
                    if(warm.status==MTLCommandBufferStatusError)throw std::runtime_error(warm.error.localizedDescription.UTF8String);
                }while(!renderer->state->liveNative&&nowSeconds()<deadline);
                if(!renderer->state->liveNative)throw std::runtime_error("Live native scene was not ready for offscreen capture");
            }
            for(int f=0;f<frames;f++){id<MTLCommandBuffer> cb=[renderer encodeTo:target drawable:nil];[cb waitUntilCompleted];if(cb.status==MTLCommandBufferStatusError)throw std::runtime_error(cb.error.localizedDescription.UTF8String);}
            savePNG(target,offscreen);[renderer writeReport];return 0;
        }
        [NSApplication sharedApplication];NSApp.activationPolicy=NSApplicationActivationPolicyRegular;PreviewApp *app=[PreviewApp new];app.renderer=renderer;NSApp.delegate=app;[NSApp run];return 0;
    }catch(const std::exception &e){fprintf(stderr,"Metal preview: %s\n",e.what());return 1;}}
}
