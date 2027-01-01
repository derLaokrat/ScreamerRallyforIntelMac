// SPDX-License-Identifier: GPL-3.0-only
// One look at the world: the course, its land and sky, and the cars on it. The
// same code draws a race, each half for two players, the mirror, the turntable
// of the menus and a flight over a course.

// ---- structures of World.metal
struct ViewUniforms { float4x4 toScreen,toEye;float4 eye;ConditionsUniforms conditions; };
struct ThingUniforms { float4x4 place;float4 look,extra; };
struct SkyUniforms { float4 painting,right,up,ahead; };
struct QuadUniforms { float4 destination,source; };
struct CarShade { float4 right,up,ahead,middle,wheels[4]; };
struct Shades { float4 count;CarShade cars[6]; };
struct PlantUniforms { float4 frame; };         // half as wide, up to here, from here; 1 for a model that is cut out, or for a crowd

static constexpr MTLPixelFormat colorFormat=MTLPixelFormatBGRA8Unorm,hazeFormat=MTLPixelFormatRGBA16Float,depthFormat=MTLPixelFormatDepth32Float_Stencil8;

// Rally never had a depth buffer. It painted the wheels of a car, then its body
// over them, and the paint of a window over its reflection. The models rely on
// that order: a steered wheel sticks out of its arch. The stencil keeps which part
// of a car is in front of a pixel, so that depth decides everything else.
enum : uint32_t {
    CourseSurface=0,
    CarSurface=0x40,            // the lower bits name the car, but only for its body
    ReflectiveSurface=0x10,
    SurfaceOwner=0x1f
};
static uint32_t carSurface(const Batch &b,int car) {return (b.reflects || b.overReflection?ReflectiveSurface:0u)|uint32_t(car+1);}

struct Pipelines {
    id<MTLRenderPipelineState> depthOnly,scenery,surface,edge,land,tree,back,stand,plant,farPlant,personShade,terrainDepth,terrain;   // of a course
    id<MTLRenderPipelineState> car,rim,tire,glass,sky,backdrop,sight;           // on it and behind it
    std::map<BlendMode,id<MTLRenderPipelineState>> mixed;                       // with what is there already
    id<MTLRenderPipelineState> clouds,haze,clods,rain,resolve,page,window,letters,present;       // over the finished view
    id<MTLComputePipelineState> capture;
    id<MTLDepthStencilState> solid,nearer,mixedDepth,behind,flat;
    id<MTLDepthStencilState> gear,decal,overReflection,besideReflection;
    id<MTLSamplerState> clamped,smooth,tiles,leaves,wrapped;
    id<MTLSamplerState> ground,fine;            // the matters of a land, and what is laid over a picture from close by
};

static void configureBlend(MTLRenderPipelineColorAttachmentDescriptor *color,BlendMode mode) {
    color.blendingEnabled=mode!=BlendMode::Opaque;
    color.sourceAlphaBlendFactor=MTLBlendFactorOne;color.destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
    switch(mode){
        case BlendMode::Modulate2x:color.sourceRGBBlendFactor=MTLBlendFactorDestinationColor;color.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        case BlendMode::SourceColor:color.sourceRGBBlendFactor=MTLBlendFactorOne;color.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        case BlendMode::Additive:color.sourceRGBBlendFactor=MTLBlendFactorOne;color.destinationRGBBlendFactor=MTLBlendFactorOne;break;
        case BlendMode::Multiply:color.sourceRGBBlendFactor=MTLBlendFactorZero;color.destinationRGBBlendFactor=MTLBlendFactorSourceColor;break;
        default:color.sourceRGBBlendFactor=MTLBlendFactorSourceAlpha;color.destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;break;
    }
}

static Pipelines makePipelines(id<MTLLibrary> library) {
    id<MTLDevice> device=library.device;
    Pipelines p;
    auto function=[&](NSString *name){
        id<MTLFunction> f=[library newFunctionWithName:name];
        if(!f)throw std::runtime_error([[NSString stringWithFormat:@"The shaders have no %@",name] UTF8String]);
        return f;
    };
    auto finish=[&](MTLRenderPipelineDescriptor *d){
        NSError *error=nil;
        id<MTLRenderPipelineState> state=[device newRenderPipelineStateWithDescriptor:d error:&error];
        if(!state)throw std::runtime_error([[NSString stringWithFormat:@"%@: %@",d.label,error.localizedDescription] UTF8String]);
        return state;
    };
    auto start=[&](NSString *vertexName,NSString *fragmentName,bool deep){
        MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
        d.label=fragmentName?:vertexName;
        d.vertexFunction=function(vertexName);if(fragmentName)d.fragmentFunction=function(fragmentName);
        d.colorAttachments[0].pixelFormat=colorFormat;
        if(deep)d.depthAttachmentPixelFormat=d.stencilAttachmentPixelFormat=depthFormat;
        return d;
    };
    // Beside each corner a car has its normal, and a course its layer.
    auto corners=[](bool car){
        MTLVertexDescriptor *v=[MTLVertexDescriptor vertexDescriptor];
        v.attributes[0].format=MTLVertexFormatFloat3;v.attributes[0].offset=0;v.attributes[0].bufferIndex=0;
        v.attributes[1].format=MTLVertexFormatFloat2;v.attributes[1].offset=12;v.attributes[1].bufferIndex=0;
        v.attributes[2].format=MTLVertexFormatFloat4;v.attributes[2].offset=20;v.attributes[2].bufferIndex=0;
        v.layouts[0].stride=sizeof(Vertex);
        v.attributes[3].format=car?MTLVertexFormatFloat3:MTLVertexFormatFloat;v.attributes[3].offset=0;v.attributes[3].bufferIndex=2;v.layouts[2].stride=car?12:4;
        return v;
    };
    // ---- a course
    for(auto [state,name]:{std::pair(&p.scenery,@"pictureFragment"),std::pair(&p.surface,@"rallySurfaceFragment"),std::pair(&p.edge,@"rallyEdgeFragment"),std::pair(&p.land,@"rallyLandFragment"),std::pair(&p.tree,@"rallyTreeFragment"),std::pair(&p.back,@"rallyBackFragment"),std::pair(&p.stand,@"rallyStandFragment")}){
        auto d=start(@"courseVertex",name,true);d.vertexDescriptor=corners(false);*state=finish(d);
    }
    {auto d=start(@"courseVertex",nil,true);d.vertexDescriptor=corners(false);d.colorAttachments[0].writeMask=MTLColorWriteMaskNone;p.depthOnly=finish(d);}
    {auto d=start(@"rallyTerrainVertex",nil,true);d.colorAttachments[0].writeMask=MTLColorWriteMaskNone;p.terrainDepth=finish(d);}
    p.terrain=finish(start(@"rallyTerrainVertex",@"rallyTerrainFragment",true));
    p.plant=finish(start(@"rallyPlantVertex",@"rallyPlantFragment",true));
    p.farPlant=finish(start(@"rallyFarPlantVertex",@"rallyFarPlantFragment",true));
    {
        auto d=start(@"rallyPersonShadeVertex",@"rallyPersonShadeFragment",true);auto *color=d.colorAttachments[0];
        color.blendingEnabled=YES;color.sourceRGBBlendFactor=color.sourceAlphaBlendFactor=MTLBlendFactorOne;
        color.destinationRGBBlendFactor=color.destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;p.personShade=finish(d);
    }
    // ---- cars
    {
        auto d=start(@"carVertex",@"pictureFragment",true);d.vertexDescriptor=corners(true);
        p.car=finish(d);
        for(BlendMode mode:{BlendMode::Alpha,BlendMode::Modulate2x,BlendMode::SourceColor,BlendMode::Additive,BlendMode::Multiply}){
            configureBlend(d.colorAttachments[0],mode);p.mixed[mode]=finish(d);
        }
        for(auto [state,above,below]:{std::tuple(&p.rim,@"rallyWheelVertex",@"rallyRimFragment"),std::tuple(&p.tire,@"rallyWheelVertex",@"rallyTireFragment"),std::tuple(&p.glass,@"rallyGlassVertex",@"rallyGlassFragment")}){
            d=start(above,below,true);d.vertexDescriptor=corners(true);*state=finish(d);
        }
    }
    {auto d=start(@"rallySightVertex",nil,true);d.colorAttachments[0].writeMask=MTLColorWriteMaskNone;p.sight=finish(d);}
    p.sky=finish(start(@"rallySkyVertex",@"rallySkyFragment",true));
    p.backdrop=finish(start(@"quadVertex",@"menuBackdropFragment",true));
    // ---- the finished view, and what lies above it
    p.resolve=finish(start(@"quadVertex",@"rallyResolve",false));
    p.page=finish(start(@"quadVertex",@"menuBackdropFragment",false));
    p.present=finish(start(@"quadVertex",@"plainFragment",false));
    for(auto [state,above,below]:{std::tuple(&p.clouds,@"rallyGrainVertex",@"rallyCloudFragment"),std::tuple(&p.haze,@"quadVertex",@"rallyHazeFragment"),
                                  std::tuple(&p.clods,@"rallyGrainVertex",@"rallyClodFragment"),std::tuple(&p.rain,@"rallyRainVertex",@"rallyRainFragment"),std::tuple(&p.window,@"quadVertex",@"menuWindowFragment"),std::tuple(&p.letters,@"raceHudVertex",@"raceHudFragment")}){
        auto d=start(above,below,false);if(state==&p.clouds)d.colorAttachments[0].pixelFormat=hazeFormat;
        d.colorAttachments[0].blendingEnabled=YES;
        d.colorAttachments[0].sourceRGBBlendFactor=d.colorAttachments[0].sourceAlphaBlendFactor=MTLBlendFactorOne;
        d.colorAttachments[0].destinationRGBBlendFactor=d.colorAttachments[0].destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
        *state=finish(d);
    }
    p.capture=computePipeline(@"rallyCaptureScenery",library);
    // ---- depth and stencil. What is closer has more depth (World.metal). AMD's driver crashes where a state is missing.
    auto depth=[&](MTLCompareFunction compare,bool write,MTLCompareFunction test=MTLCompareFunctionAlways,uint32_t read=0xff,uint32_t change=0){
        MTLDepthStencilDescriptor *d=[MTLDepthStencilDescriptor new];
        d.depthCompareFunction=compare;d.depthWriteEnabled=write;
        if(test!=MTLCompareFunctionAlways || change){
            MTLStencilDescriptor *stencil=[MTLStencilDescriptor new];
            stencil.stencilCompareFunction=test;stencil.readMask=read;stencil.writeMask=change;
            stencil.depthStencilPassOperation=change?MTLStencilOperationReplace:MTLStencilOperationKeep;
            d.frontFaceStencil=d.backFaceStencil=stencil;
        }
        return [device newDepthStencilStateWithDescriptor:d];
    };
    const auto near=MTLCompareFunctionGreaterEqual,any=MTLCompareFunctionAlways;
    p.solid=depth(near,true,any,0xff,0xff);p.nearer=depth(MTLCompareFunctionGreater,true,any,0xff,0xff);
    p.mixedDepth=depth(near,false);p.behind=depth(near,false);p.flat=depth(any,false);
    // Anywhere but on the body of the same car. The name of a body in the lower
    // bits stays, since a test and the value it writes are one number.
    p.gear=depth(near,true,MTLCompareFunctionNotEqual,CarSurface|0x0f,CarSurface|ReflectiveSurface);
    // Splinters fly behind the cars, however far they come to the front.
    p.decal=depth(near,false,MTLCompareFunctionEqual,CarSurface);
    p.overReflection=depth(near,false,MTLCompareFunctionEqual,SurfaceOwner);
    p.besideReflection=depth(near,false,MTLCompareFunctionNotEqual,SurfaceOwner);
    auto sampler=[&](MTLSamplerAddressMode edge,NSUInteger sides){
        MTLSamplerDescriptor *d=[MTLSamplerDescriptor new];
        d.minFilter=d.magFilter=MTLSamplerMinMagFilterLinear;d.mipFilter=MTLSamplerMipFilterLinear;
        d.sAddressMode=d.tAddressMode=edge;d.maxAnisotropy=sides;
        return [device newSamplerStateWithDescriptor:d];
    };
    p.clamped=sampler(MTLSamplerAddressModeClampToEdge,1);p.smooth=sampler(MTLSamplerAddressModeClampToEdge,8);
    p.wrapped=sampler(MTLSamplerAddressModeRepeat,1);p.tiles=sampler(MTLSamplerAddressModeRepeat,8);p.leaves=sampler(MTLSamplerAddressModeRepeat,2);
    // Only what one looks at needs many looks at it: a picture eight, the grain over it two.
    p.ground=sampler(MTLSamplerAddressModeRepeat,4);p.fine=sampler(MTLSamplerAddressModeRepeat,2);
    return p;
}

// ---- cameras ---------------------------------------------------------------
// The height of a picture stays as it was, and a wide screen shows more at its sides.
static float4x4 lens(const Projection &p,float aspect) {
    const float sx=2*p.fx/p.height/aspect,sy=2*p.fy/p.height,ox=(2*p.cx/p.width-1)*(p.width/p.height)/aspect,oy=1-2*p.cy/p.height;
    return (float4x4){(float4){sx,0,0,0},(float4){0,sy,0,0},(float4){-ox,-oy,0,-1},(float4){0,0,nearest,0}};
}
struct Eye {
    float3 place={0,0,0};simd::float3x3 turn=matrix_identity_float3x3;
    float4x4 projection=matrix_identity_float4x4;
    bool mirrored=false;        // the mirror swaps left and right, and so the sides of every triangle
    bool beside=false;          // one of the cameras beside the course, which can stand close behind something
};
static Eye eyeOf(const ViewCamera &camera,float aspect,bool mirror=false) {
    Eye eye{camera.eye,camera.rotation,lens(camera.projection,mirror?camera.projection.width/camera.projection.height:aspect),mirror,false};
    if(mirror)eye.projection.columns[0].x*=-1;
    return eye;
}
// The game counts to the left where Metal counts to the right.
static float4x4 viewRotation(const Eye &eye) {
    float4x4 m=matrix_identity_float4x4;
    for(int n=0;n<3;n++)m.columns[n]=(float4){-eye.turn.columns[n].x,eye.turn.columns[n].y,eye.turn.columns[n].z,0};
    return m;
}
static ViewUniforms viewUniforms(const Eye &eye,const ConditionsUniforms &conditions) {
    ViewUniforms u;
    u.toScreen=eye.projection*viewRotation(eye);u.eye=(float4){eye.place.x,eye.place.y,eye.place.z,0};u.conditions=conditions;
    // Reflections in the original start 128 units behind the eye.
    for(int n=0;n<3;n++)u.toEye.columns[n]=(float4){eye.turn.columns[n].x,eye.turn.columns[n].y,eye.turn.columns[n].z,0};
    const float4 back=u.toEye.columns[0]*eye.place.x+u.toEye.columns[1]*eye.place.y+u.toEye.columns[2]*eye.place.z;
    u.toEye.columns[3]=(float4){-back.x,-back.y,128-back.z,1};
    return u;
}
static SkyUniforms skyUniforms(const Sky &sky,const Eye &eye) {
    SkyUniforms u={};
    if(sky.painting){
        const float width=sky.painting.width,height=sky.painting.height;
        u.painting=(float4){sky.horizon,width/height*sky.turns/(2*(float)M_PI),1,sky.turns};
    }
    const float4x4 back=simd_transpose(viewRotation(eye));const auto &p=eye.projection;
    const float x=1/p.columns[0].x,y=1/p.columns[1].y;
    u.right=back*(float4){x,0,0,0};u.up=back*(float4){0,y,0,0};u.ahead=back*(float4){p.columns[2].x*x,p.columns[2].y*y,-1,0};
    return u;
}

// ---- what moves ------------------------------------------------------------
struct Actor {
    const Model *model=nullptr;
    const std::string *name=nullptr;
    int car=-1;                                         // counts the cars of a race
    float4x4 place=matrix_identity_float4x4;
    std::array<float4x4,13> parts;                      // of a car, by their slots
    std::array<bool,13> wheels={};
    std::array<float,13> spins={};                      // of the wheels: how far they turn while a picture is taken
    float2 scroll={0,0};uint32_t phase=0;int32_t animation=-1;

    const float4x4 &of(const Batch &b)const {return car<0?place:parts[(size_t)b.part];}
};
// How much of a step an eye sees at once: a thirtieth of a second. For two pictures
// of a sixtieth that is just enough that no spoke seems to turn the wrong way.
static constexpr float exposure=1/(30*(float)rally::kTick);
// between: 0 at the first of the two steps, 1 at the second.
static bool resolve(Actor &actor,const Pose *a,const Pose *b,float between) {
    // A splinter can live for a single step. It stays until the game takes it away.
    if(between<1 && !b)b=a;
    if(between>=1 && !a)a=b;
    if(!a || !b || a->car!=b->car || a->effect!=b->effect || a->parts.size()!=b->parts.size())return false;
    const float t=simd_distance(a->position,b->position)>4000.f?1.f:between;
    const Pose &now=t<1?*a:*b;
    actor.place=poseMatrix(*a,*b,t);
    actor.scroll=reflectionScroll(*a,*b,t);actor.phase=now.reflectionPhase;actor.animation=now.animation;
    for(size_t n=0;n<a->parts.size();n++){
        const auto slot=(size_t)a->parts[n].slot;
        actor.parts[slot]=actor.place*partMatrix(a->parts[n],b->parts[n],t);
        actor.wheels[slot]=a->parts[n].wheel;actor.spins[slot]=fabsf(b->parts[n].spin)*exposure;
    }
    return true;
}

// ---- drawing ---------------------------------------------------------------
// Everything about one look, and where it goes.
struct Look {
    Eye eye;
    MTLViewport viewport;
    ConditionsUniforms conditions;
    std::shared_ptr<const Course> course;               // none on the turntable
    Conditions::Light light=Conditions::Light::Day;uint16_t clock=0;      // of the game, for what moves by itself
    float3 speed={0,0,0};float rain=1;                  // of the eye, in units a second; how much of the rain reaches it
    const std::vector<Actor> *actors=nullptr;
    const std::set<std::string> *hidden=nullptr;
    const std::vector<rally::Grain> *grains=nullptr;double moment=0;    // what is in the air at this moment of the race,
    Rooms *rooms=nullptr;id<MTLTexture> haze=nil;       // and room for it, as for the plants in sight
    const std::string *watched=nullptr;id<MTLBuffer> sight=nil;NSUInteger sightAt=0;      // a car, and where the card writes how much of it the course hides
    const MenuBackdrop *backdrop=nullptr;std::array<id<MTLTexture>,2> paintings={};    // of a page, behind the turntable
    id<MTLTexture> reflections=nil;                     // for a copy of the course that the windows can show
    std::shared_ptr<const Course> around;               // whose surroundings the paint reflects
    bool first=true;                                    // the others leave the rest of the picture alone
    id<MTLCounterSampleBuffer> meter=nil;               // where the card writes how late it was after each part
};
// ---- rain: a box of drops that goes along with the eye. As in World.metal.
struct RainUniforms { float4 size,offset,streak,pixels; };
static RainUniforms rainUniforms(const Look &look) {
    constexpr double metre=426,box[3]={24*metre,13*metre,24*metre},fall[3]={1.4*metre,-9.5*metre,.7*metre};
    constexpr float moment=1/45.f,drop=.9f;             // how long an eye looks, and half as wide as a drop is
    const double place[3]={look.eye.place.x,look.eye.place.y,look.eye.place.z};
    RainUniforms u;
    u.size=(float4){(float)box[0],(float)box[1],(float)box[2],0};
    for(int n=0;n<3;n++){
        const double boxes=(fall[n]*look.moment-place[n])/box[n];
        u.offset[n]=(float)(boxes-std::floor(boxes));
        u.streak[n]=((float)fall[n]-look.speed[n])*moment;
    }
    u.streak.w=.60f*look.rain;
    u.pixels=(float4){(float)look.viewport.width/2,(float)look.viewport.height/2,drop*fabsf(look.eye.projection.columns[0].x),.0005f*(float)look.viewport.width};
    return u;
}

constexpr NSUInteger lookParts=6;                        // depth, plants, course, land, cut-outs and sky, cars
struct LookResult { uint32_t cars=0,effects=0,grains=0,plants=0,draws=0,shades=0;bool reflected=false; };

// Sets only what differs from the last draw. beside: a normal or a layer for each corner.
struct Brush {
    id<MTLRenderCommandEncoder> e=nil;
    __unsafe_unretained id pipeline=nil,depth=nil,sampler=nil,vertices=nil;
    int cull=-1,clamp=-1;uint32_t reference=~0u;

    void use(id<MTLRenderPipelineState> p){if(p!=pipeline){[e setRenderPipelineState:p];pipeline=p;}}
    void test(id<MTLDepthStencilState> d,uint32_t value){
        if(d!=depth){[e setDepthStencilState:d];depth=d;}
        if(value!=reference){[e setStencilReferenceValue:value];reference=value;}
    }
    void cullMode(MTLCullMode mode){if((int)mode!=cull){cull=(int)mode;[e setCullMode:mode];}}
    void sides(bool both){cullMode(both?MTLCullModeNone:MTLCullModeBack);}
    void nearest(bool flat){if((int)flat!=clamp){clamp=flat;[e setDepthClipMode:flat?MTLDepthClipModeClamp:MTLDepthClipModeClip];}}
    void sample(id<MTLSamplerState> s){if(s!=sampler){[e setFragmentSamplerState:s atIndex:0];sampler=s;}}
    void mesh(id<MTLBuffer> v,id<MTLBuffer> beside){
        if(v==vertices)return;
        [e setVertexBuffer:v offset:0 atIndex:0];if(beside)[e setVertexBuffer:beside offset:0 atIndex:2];
        vertices=v;
    }
};

static LookResult drawLook(const Look &look,const Pipelines &pipes,id<MTLCommandBuffer> command,id<MTLTexture> color,id<MTLTexture> depthTexture,id<MTLTexture> white) {
    LookResult result;
    const Eye &eye=look.eye;const Course *course=look.course.get();
    const ViewUniforms view=viewUniforms(eye,look.conditions);
    static const Sky none;
    const Sky &sky=course?course->skies[skyOf(look.light)]:none;
    const SkyUniforms heaven=skyUniforms(sky,eye);
    std::vector<const Actor *> actors;
    if(look.actors)for(const auto &actor:*look.actors){
        if(look.hidden && actor.name && look.hidden->count(*actor.name))continue;
        actors.push_back(&actor);
        if(actor.car<0)result.effects++;else result.cars++;
    }
    const bool capture=course && look.reflections && result.cars && look.light!=Conditions::Light::Fog,rain=course && look.light==Conditions::Light::Rain && look.rain>0;
    RallyDust::Air air;
    if(course && look.grains && look.rooms)
        air=RallyDust::seen(*look.grains,look.moment,{eye.place.x,eye.place.y,eye.place.z},{-eye.turn.columns[0].z,-eye.turn.columns[1].z,-eye.turn.columns[2].z});
    result.grains=(uint32_t)air.grains.size();

    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=color;pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.colorAttachments[0].loadAction=look.first?MTLLoadActionClear:MTLLoadActionLoad;pass.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,1);
    pass.depthAttachment.texture=pass.stencilAttachment.texture=depthTexture;
    pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionClear;pass.depthAttachment.clearDepth=0;pass.stencilAttachment.clearStencil=CourseSurface;
    pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=capture || rain || !air.grains.empty()?MTLStoreActionStore:MTLStoreActionDontCare;
    if(look.watched)pass.visibilityResultBuffer=look.sight;
    Brush brush;
    float4 region={0,0,0,0};                            // of the copy for the windows

    // The cars darken the ground that they stand on.
    Shades shades={};
    for(const Actor *actor:actors){
        if(actor->car<0 || result.shades==std::size(shades.cars))continue;
        const auto &place=actor->place;CarShade shade={place.columns[0],place.columns[1],place.columns[2],place.columns[3],{}};
        int count=0;
        for(size_t slot=0;slot<actor->wheels.size() && count<4;slot++)if(actor->wheels[slot])shade.wheels[count++]=actor->parts[slot].columns[3];
        if(count==4)shades.cars[result.shades++]=shade;
    }
    shades.count.x=result.shades;
    float columns[16];memcpy(columns,&view.toScreen,sizeof(columns));
    const RallySight sight(columns);
    auto mark=[&](NSUInteger part){if(look.meter)[brush.e sampleCountersInBuffer:look.meter atSampleIndex:part withBarrier:YES];};

    auto begin=[&](double scale=1){
        brush=Brush();brush.e=[command renderCommandEncoderWithDescriptor:pass];
        id<MTLRenderCommandEncoder> e=brush.e;
        const MTLViewport all={scale*look.viewport.originX,scale*look.viewport.originY,scale*look.viewport.width,scale*look.viewport.height,0,1};
        [e setViewport:all];
        const NSUInteger x=(NSUInteger)floor(all.originX),y=(NSUInteger)floor(all.originY);
        [e setScissorRect:(MTLScissorRect){x,y,(NSUInteger)ceil(all.originX+all.width)-x,(NSUInteger)ceil(all.originY+all.height)-y}];
        [e setFrontFacingWinding:eye.mirrored?MTLWindingCounterClockwise:MTLWindingClockwise];
        [e setVertexBytes:&view length:sizeof(view) atIndex:1];[e setFragmentBytes:&view length:sizeof(view) atIndex:1];
        [e setFragmentBytes:&shades length:sizeof(shades) atIndex:3];[e setFragmentBytes:&heaven length:sizeof(heaven) atIndex:6];
    };
    auto place=[&](const ThingUniforms &thing){
        [brush.e setVertexBytes:&thing length:sizeof(thing) atIndex:5];[brush.e setFragmentBytes:&thing length:sizeof(thing) atIndex:5];
    };
    auto some=[&](uint32_t first,uint32_t count,id<MTLBuffer> indices){
        [brush.e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:count indexType:MTLIndexTypeUInt32 indexBuffer:indices indexBufferOffset:(NSUInteger)first*4];
        result.draws++;
    };
    auto triangles=[&](const Batch &b,id<MTLBuffer> indices){some(b.first,b.count,indices);};
    // What of a surface is in sight, from where to where.
    std::vector<std::pair<uint32_t,uint32_t>> seen;
    auto lookFor=[&](const Batch &b){
        seen.clear();
        if(b.pieces.empty())seen.push_back({b.first,b.count});
        for(const auto &piece:b.pieces){
            const float3 from=piece.middle-eye.place;
            if(!sight.sees(from.x,from.y,from.z,piece.reach))continue;
            if(!seen.empty() && seen.back().first+seen.back().second==piece.first)seen.back().second+=piece.count;
            else seen.push_back({piece.first,piece.count});
        }
        return !seen.empty();
    };

    // ---- the course
    auto drawCourse=[&](const Batch &b,bool depthOnly){
        if(!lookFor(b))return;
        ThingUniforms thing={placementAt(b.placements,look.clock),(float4){0,b.alphaTest,0,0},(float4){0,0,0,0}};
        brush.mesh(course->vertices,course->layers);brush.sides(b.doubleSided);
        // Walls reach up to the eye. Cut off half a meter before it, as in the
        // original, a wide picture shows at its edge what is behind them.
        brush.nearest(!eye.beside && !b.alphaTest);
        brush.test(pipes.solid,CourseSurface);
        if(depthOnly){brush.use(pipes.depthOnly);place(thing);for(const auto &[first,count]:seen)some(first,count,course->indices);return;}
        const NSInteger number=b.frames.empty()?b.texture:frameAt(b.frames,b.animation,look.clock);
        thing.look.x=number>=0;
        [brush.e setFragmentTexture:b.stand?course->people:number<0?white:course->pictures[(size_t)number] atIndex:0];
        if(b.stand){
            brush.use(pipes.stand);thing.extra.x=(float)(look.clock/12);    // a flash lasts a moment
        }else if(b.grain>=0){
            const auto &grain=course->grains[(size_t)b.grain];
            brush.use(b.land?pipes.land:b.edge?pipes.edge:pipes.surface);
            [brush.e setFragmentTexture:grain.one atIndex:1];[brush.e setFragmentTexture:grain.two atIndex:2];
            [brush.e setFragmentTexture:b.land?sky.painting?:white:grain.above?:white atIndex:3];
            if(!b.land)[brush.e setFragmentTexture:sky.painting?:white atIndex:4];      // a wet road mirrors it
            [brush.e setFragmentSamplerState:pipes.fine atIndex:1];
            [brush.e setFragmentBytes:&grain.look length:sizeof(grain.look) atIndex:4];
        }else brush.use(b.across?pipes.tree:pipes.scenery);
        brush.sample(b.stand?pipes.smooth:b.tiled?pipes.tiles:b.alphaTest && !b.edge?pipes.clamped:pipes.smooth);
        place(thing);for(const auto &[first,count]:seen)some(first,count,course->indices);
    };
    // ---- land made of matters (RallyTerrain.inc)
    auto drawTerrain=[&](bool depthOnly){
        if(!course->terrain)return;
        const Terrain &land=*course->terrain;
        brush.use(depthOnly?pipes.terrainDepth:pipes.terrain);brush.sides(false);brush.nearest(!eye.beside);brush.test(pipes.solid,CourseSurface);
        [brush.e setVertexBuffer:land.corners offset:0 atIndex:0];brush.vertices=nil;
        if(!depthOnly){
            brush.sample(pipes.ground);[brush.e setFragmentSamplerState:pipes.fine atIndex:1];
            [brush.e setFragmentTexture:land.matters atIndex:0];[brush.e setFragmentTexture:land.noise atIndex:1];
            [brush.e setFragmentTexture:sky.painting?:white atIndex:2];
            [brush.e setFragmentBytes:&land.look length:sizeof(land.look) atIndex:4];
        }
        for(const auto &patch:land.patches){
            const float3 from=patch.middle-eye.place;
            if(!sight.sees(from.x,from.y,from.z,patch.reach))continue;
            [brush.e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:patch.count indexType:MTLIndexTypeUInt32 indexBuffer:land.indices indexBufferOffset:(NSUInteger)patch.first*4];
            result.draws++;
        }
    };
    // From twenty-five meters on, the inside of what stands there closes its open back,
    // a little behind the wall that may stand in the same place, with its own picture.
    auto drawBack=[&](const Batch &b){
        if(!lookFor(b))return;
        const NSInteger number=b.frames.empty()?b.texture:frameAt(b.frames,b.animation,look.clock);
        brush.mesh(course->vertices,course->layers);brush.cullMode(MTLCullModeFront);brush.nearest(false);
        brush.use(pipes.back);brush.test(pipes.nearer,CourseSurface);brush.sample(b.tiled?pipes.tiles:pipes.smooth);
        [brush.e setFragmentTexture:number<0?white:course->pictures[(size_t)number] atIndex:0];
        place({matrix_identity_float4x4,(float4){number>=0?1.f:0.f,0,0,0},(float4){10240,0,-4,0}});for(const auto &[first,count]:seen)some(first,count,course->indices);
    };

    // ---- plants with a shape of their own: many of each kind at once
    struct People { id<MTLBuffer> room;NSUInteger from,count; };
    std::vector<People> people;                         // those in view: the land takes their shade
    auto drawPlants=[&]{
        if(course->plants.empty() || !look.rooms)return;
        const float at[3]={eye.place.x,eye.place.y,eye.place.z};float toScreen[16];
        memcpy(toScreen,&view.toScreen,sizeof(toScreen));
        const auto seen=RallyPlants::seen(course->plants,course->plantKinds,at,toScreen);
        const auto [room,from]=look.rooms->keep(seen.places,color.device);
        if(!room)return;
        brush.sides(true);brush.nearest(false);brush.test(pipes.solid,CourseSurface);
        [brush.e setVertexBuffer:course->vertices offset:0 atIndex:0];
        for(const auto &group:seen.groups){
            const auto &kind=course->plantKinds[group.kind];
            [brush.e setVertexBuffer:room offset:from+group.first*sizeof(RallyPlants::Place) atIndex:2];
            PlantUniforms plant={(float4){kind.half,kind.top,kind.foot,0}};
            auto show=[&](int picture){
                [brush.e setVertexBytes:&plant length:sizeof(plant) atIndex:4];[brush.e setFragmentBytes:&plant length:sizeof(plant) atIndex:4];
                [brush.e setFragmentTexture:course->pictures[(size_t)picture] atIndex:0];result.draws++;
            };
            if(group.afar){
                plant.frame.w=kind.crowd;
                brush.use(pipes.farPlant);brush.sample(pipes.clamped);show(kind.afar);
                [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6 instanceCount:group.count];
                if(kind.crowd)people.push_back({room,(NSUInteger)(from+group.first*sizeof(RallyPlants::Place)),group.count});
            }else for(const auto &part:kind.parts){
                plant.frame.w=part.cut;
                brush.use(pipes.plant);brush.sample(pipes.leaves);show(part.picture);
                [brush.e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:part.count indexType:MTLIndexTypeUInt32 indexBuffer:course->indices
                             indexBufferOffset:(NSUInteger)part.first*4 instanceCount:group.count];
            }
        }
        result.plants=(uint32_t)seen.places.size();
        brush.vertices=nil;                             // the layers of the corners have to come back to their place
    };

    // ---- cars and effects
    enum class Layer {Usual,Gear,OverReflection};
    static const std::vector<id<MTLTexture>> nothing;
    const auto &surroundings=look.around?look.around->surroundings[look.light==Conditions::Light::Night]:nothing;
    auto reflection=[&](const Actor &actor)->size_t{return surroundings.empty()?0:((size_t)actor.phase*surroundings.size())>>16;};
    auto drawActor=[&](const Actor &actor,const Batch &b,Layer layer=Layer::Usual){
        if(b.combinedGlass)return;
        const Model &model=*actor.model;const bool car=actor.car>=0;
        ThingUniforms thing={actor.of(b),(float4){0,b.alphaTest,(float)b.blendMode,b.reflects?1.f:0.f},(float4){actor.scroll.x,actor.scroll.y,b.decalBias+b.layerBias,0}};
        if(layer==Layer::OverReflection){
            // The gap between the layers of a window grows with a flat line of sight.
            const float3 offset=actor.place.columns[3].xyz-eye.place;
            const float depth=(view.toScreen*(float4){offset.x,offset.y,offset.z,1}).w;
            thing.extra.z+=std::clamp(60.f*depth/std::max(-offset.y,60.f),60.f,500.f)+128;
        }
        if(b.wheel!=Wheel::None)thing.extra=(float4){actor.spins[(size_t)b.part],b.axle.x,b.axle.y,b.width};
        brush.mesh(model.vertices,model.normals);brush.sides(b.doubleSided);brush.nearest(false);
        id<MTLTexture> picture=nil;
        if(b.reflects)picture=surroundings.empty()?nil:surroundings[reflection(actor)];
        else{
            const NSInteger number=b.frames.empty()?b.texture:frameAt(b.frames,actor.animation,look.clock);
            if(number>=0)picture=model.pictures[(size_t)number];
        }
        thing.look.x=picture!=nil;
        [brush.e setFragmentTexture:picture?:white atIndex:0];
        if(b.glass>=0){
            const size_t frame=reflection(actor);
            brush.use(pipes.glass);
            [brush.e setFragmentTexture:surroundings.empty()?white:surroundings[frame] atIndex:1];
            // In tunnels and below floodlights the original has other pictures, without a sky.
            const bool outdoors=sky.painting && frame==0;
            [brush.e setFragmentTexture:outdoors?sky.painting:white atIndex:2];
            [brush.e setFragmentTexture:region.z>0?look.reflections:white atIndex:3];
            [brush.e setFragmentBytes:&region length:sizeof(region) atIndex:2];
            [brush.e setFragmentSamplerState:pipes.wrapped atIndex:1];
            SkyUniforms dark=heaven;if(!outdoors)dark.painting.z=0;
            [brush.e setFragmentBytes:&dark length:sizeof(dark) atIndex:6];
        }else brush.use(b.wheel==Wheel::Rim?pipes.rim:b.wheel==Wheel::Tire?pipes.tire:b.blend?pipes.mixed.at(b.blendMode):pipes.car);
        if(layer==Layer::Gear)brush.test(pipes.gear,CarSurface|uint32_t(actor.car+1));
        else if(b.overReflection)brush.test(layer==Layer::OverReflection?pipes.overReflection:pipes.besideReflection,carSurface(b,actor.car));
        else if(b.decalBias)brush.test(pipes.decal,0);
        else if(b.blend)brush.test(pipes.mixedDepth,0);
        else brush.test(pipes.solid,car?CarSurface|carSurface(b,actor.car):CourseSurface);
        brush.sample(b.reflects?pipes.wrapped:b.wheel==Wheel::Rim?pipes.smooth:pipes.clamped);
        place(thing);triangles(b,model.indices);
    };

    begin();
    if(look.backdrop){
        brush.use(pipes.backdrop);brush.test(pipes.flat,0);brush.sides(true);
        const QuadUniforms all={(float4){0,0,1,1},(float4){0,0,1,1}};
        [brush.e setVertexBytes:&all length:sizeof(all) atIndex:0];[brush.e setFragmentBytes:look.backdrop length:sizeof(MenuBackdrop) atIndex:0];
        [brush.e setFragmentTexture:look.paintings[0]?:white atIndex:0];[brush.e setFragmentTexture:look.paintings[1]?:white atIndex:1];
        brush.sample(pipes.wrapped);
        [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
        brush.vertices=nil;
    }
    if(course){
        // The depth of everything solid first, and the plants before it, from the closest
        // on. Then what one sees of the course gets its grain, each pixel once.
        mark(0);
        for(const auto &b:course->batches)if(!b.alphaTest)drawCourse(b,true);
        drawTerrain(true);mark(1);
        drawPlants();mark(2);
        for(const auto &b:course->batches)if(!b.alphaTest)drawCourse(b,false);
        mark(3);drawTerrain(false);mark(4);
        for(const auto &b:course->batches)if(b.open)drawBack(b);
        for(const auto &b:course->batches)if(b.alphaTest)drawCourse(b,false);
        for(const auto &group:people){                  // their shade lies on all of it
            brush.use(pipes.personShade);brush.test(pipes.mixedDepth,0);brush.sides(true);brush.nearest(false);
            [brush.e setVertexBuffer:group.room offset:group.from atIndex:2];brush.vertices=nil;
            [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6 instanceCount:group.count];result.draws++;
        }
        // What is left is the sky.
        brush.use(pipes.sky);brush.test(pipes.behind,0);brush.sides(true);brush.nearest(false);
        [brush.e setVertexBytes:&heaven length:sizeof(heaven) atIndex:0];[brush.e setFragmentBytes:&heaven length:sizeof(heaven) atIndex:0];
        [brush.e setFragmentTexture:sky.painting?:white atIndex:0];
        [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        brush.vertices=nil;mark(5);
    }
    if(look.watched)for(const Actor *actor:actors)if(actor->car>=0 && actor->name && *actor->name==*look.watched){
        // Its points in front of the course, and all of them.
        ThingUniforms box={actor->place,(float4){0,0,0,0},(float4){300,300,700,0}};
        brush.use(pipes.sight);brush.sides(true);brush.nearest(false);place(box);
        for(NSUInteger n=0;n<2;n++){
            brush.test(n?pipes.flat:pipes.behind,0);
            [brush.e setVisibilityResultMode:MTLVisibilityResultModeCounting offset:look.sightAt+8*n];
            [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:36];
        }
        [brush.e setVisibilityResultMode:MTLVisibilityResultModeDisabled offset:0];
    }
    if(capture){
        // The windows show the course that is on the screen already. So the pass
        // ends here for a moment, and a small copy with its depth is made.
        [brush.e endEncoding];
        id<MTLComputeCommandEncoder> copy=[command computeCommandEncoder];
        [copy setComputePipelineState:pipes.capture];
        [copy setTexture:color atIndex:0];[copy setTexture:depthTexture atIndex:1];[copy setTexture:look.reflections atIndex:2];
        const uint32_t row=(uint32_t)look.viewport.originY/2;
        [copy setBytes:&row length:sizeof(row) atIndex:1];
        const NSUInteger rows=((NSUInteger)(look.viewport.originY+look.viewport.height)+1)/2-row;
        [copy dispatchThreads:MTLSizeMake(((NSUInteger)(look.viewport.originX+look.viewport.width)+1)/2,rows,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        [copy endEncoding];
        region=(float4){(float)look.viewport.originX,(float)look.viewport.originY,(float)look.viewport.width,(float)look.viewport.height};
        result.reflected=true;
        pass.colorAttachments[0].loadAction=pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionLoad;
        pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=air.grains.empty() && !rain?MTLStoreActionDontCare:MTLStoreActionStore;pass.visibilityResultBuffer=nil;
        begin();
    }
    // All bodies, then the wheels. A body covers its own wheels, and depth decides the rest.
    for(bool gear:{false,true})for(const Actor *actor:actors)for(const auto &b:actor->model->batches)
        if(!b.blend && !b.decalBias && gear==(b.gear && actor->car>=0))drawActor(*actor,b,gear?Layer::Gear:Layer::Usual);
    // Splinters, and on the turntable the flat layers below the car.
    for(const Actor *actor:actors)for(const auto &b:actor->model->batches)if(b.decalBias)drawActor(*actor,b);
    struct Clear { const Actor *actor;const Batch *batch;float distance; };
    std::vector<Clear> clear;
    for(const Actor *actor:actors)for(const auto &b:actor->model->batches)if(b.blend && !b.decalBias){
        const float4 middle=actor->of(b)*(float4){b.center.x,b.center.y,b.center.z,1};
        clear.push_back({actor,&b,simd_length_squared(middle.xyz-eye.place)});
    }
    std::stable_sort(clear.begin(),clear.end(),[](const Clear &a,const Clear &b){return a.distance>b.distance;});
    for(const auto &item:clear){
        if(item.batch->overReflection)drawActor(*item.actor,*item.batch,Layer::OverReflection);
        drawActor(*item.actor,*item.batch);
    }
    if(course)mark(6);
    [brush.e endEncoding];
    // What is in the air comes last, because it asks for the depth of everything else.
    const auto [room,at]=air.grains.empty()?std::pair<id<MTLBuffer>,size_t>{nil,0}:look.rooms->keep(air.grains,color.device);
    if(!room && !rain)return result;
    auto fly=[&,room=room,at=at](id<MTLRenderPipelineState> pipeline,id<MTLTexture> pictures,size_t from,size_t to){
        [brush.e setRenderPipelineState:pipeline];
        [brush.e setVertexBuffer:room offset:at+from*sizeof(RallyDust::Grain) atIndex:0];
        [brush.e setFragmentTexture:depthTexture atIndex:0];[brush.e setFragmentTexture:pictures atIndex:1];[brush.e setFragmentSamplerState:pipes.clamped atIndex:0];
        [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6 instanceCount:to-from];
        result.draws++;
    };
    pass.depthAttachment=nil;pass.stencilAttachment=nil;pass.visibilityResultBuffer=nil;
    if(air.clouds){
        pass.colorAttachments[0].texture=look.haze;pass.colorAttachments[0].loadAction=MTLLoadActionClear;pass.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,0);
        begin(.5);
        fly(pipes.clouds,course->dust.clouds,0,air.clouds);
        [brush.e endEncoding];
    }
    pass.colorAttachments[0].texture=color;pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
    begin();
    if(air.clouds){
        const QuadUniforms all={(float4){0,0,1,1},(float4){0,0,1,1}};
        [brush.e setRenderPipelineState:pipes.haze];
        [brush.e setVertexBytes:&all length:sizeof(all) atIndex:0];[brush.e setFragmentTexture:look.haze atIndex:0];
        [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
        result.draws++;
    }
    if(air.grains.size()>air.clouds)fly(pipes.clods,course->dust.clods,air.clouds,air.grains.size());
    if(rain){
        const RainUniforms drops=rainUniforms(look);
        [brush.e setRenderPipelineState:pipes.rain];
        [brush.e setVertexBytes:&drops length:sizeof(drops) atIndex:0];[brush.e setFragmentTexture:depthTexture atIndex:0];
        [brush.e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6 instanceCount:eye.mirrored?1000:6500];
        result.draws++;
    }
    [brush.e endEncoding];
    return result;
}
