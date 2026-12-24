// SPDX-License-Identifier: GPL-3.0-only

struct RallyScenery {
    id<MTLTexture> day=nil,night=nil;
    NSUInteger materials=0,effects=0,enlarged=0;
    int track=-1;
    bool pairedSky=false;
};

// The world ID belongs to the loaded bank. Never infer the course from
// material order or from the currently requested weather transition.
static int rallyTrack(NSDictionary *scene) {
    id sky=scene[@"sky"];
    if(!hdTracksRequested || ![scene[@"title"] isEqual:@"Screamer Rally: captured original track"] ||
       ![sky isKindOfClass:NSDictionary.class] ||
       ![sky[@"source"] isEqual:@"original-owned-Rally-DAT-BCK-low16"])return -1;
    id index=sky[@"track_id"];
    if(![index isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)index)==CFBooleanGetTypeID())return -1;
    double value=[index doubleValue];
    return value>=0 && value<=6 && value==std::floor(value)?int(value):-1;
}

static bool validRallyExtent(NSUInteger w,NSUInteger h) {
    return w>=4 && h>=4 && w<=256 && h<=256;
}

static NSUInteger rallyScale(ChinaRole role,NSUInteger w,NSUInteger h) {
    if(role==ChinaRole::Rubber)return 16;
    if(role==ChinaRole::Road || role==ChinaRole::Forest || role==ChinaRole::Surface)return 4;
    return std::max(w,h)>128?4:8;
}

static NSUInteger detailCost(NSUInteger w,NSUInteger h,NSUInteger scale) {
    // Include the full mip chain, even for narrow images.
    NSUInteger total=0;
    for(w*=scale,h*=scale;;w=std::max<NSUInteger>(1,w/2),h=std::max<NSUInteger>(1,h/2)){
        total+=4*w*h;
        if(w==1 && h==1)return total;
    }
}

// Course order is the original zero-based race index. Each outdoor
// painting contains its day bank above the corresponding night bank.
struct CourseArt {
    NSString *sky;
    NSString *materials;
    unsigned row;
};
static CourseArt courseArt(int track) {
    switch(track){
        case 0:return {@"downs.png",@"hinterland.png",0};
        case 1:return {@"taiga.png",@"hinterland.png",1};
        case 2:return {@"karst.png",@"outdoors.png",0};
        case 3:return {@"rockies.png",@"woodlands.png",0};
        case 4:return {@"tuscany.png",@"woodlands.png",1};
        case 5:return {@"mesas.png",@"badlands.png",0};
        case 6:return {@"floodlights.png",@"badlands.png",1};
        default:return {nil,nil,0};
    }
}

static ChinaRole rallyWorldRole(int track,NSString *digest,const Batch &b) {
    if(track<0 || track>6 || b.instance>=0 || b.blend || b.s1Reflection)return ChinaRole::None;
    // Only hand-mapped China images get new silhouettes and buildings.
    // Other tracks keep their own outlines, lettering, palette and seams.
    if(track==2)return chinaRole(digest);
    if(b.alphaTest>0)return ChinaRole::Cutout;
    return b.groundDetail?ChinaRole::Road:ChinaRole::Surface;
}

static ChinaRole rallyEffectRole(NSString *effect,BlendMode mode) {
    if([effect isEqual:@"smoke"] && mode==BlendMode::Alpha)return ChinaRole::Dust;
    if([effect isEqual:@"shadow"] && mode==BlendMode::Alpha)return ChinaRole::Shadow;
    if([effect isEqual:@"mark"] && mode==BlendMode::Opaque)return ChinaRole::Rubber;
    if(!effect && mode==BlendMode::Modulate2x)return ChinaRole::Beam;
    return ChinaRole::None;
}

// An optional private pack has the same pictures four times as large, under
// their digests. The kernel then starts from these. Trees, people and houses
// with an outline bring it as a second picture, because image files multiply
// colors by their opacity. Decoding takes a while, so it runs on all cores.
struct RallyEnlarged { id<MTLTexture> colors=nil,outline=nil; };
static std::map<NSUInteger,RallyEnlarged> rallyEnlarged(NSArray *metadata,const std::map<NSUInteger,ChinaRole> &requests,
          const std::set<NSUInteger> &cutouts,NSArray<id<MTLTexture>> *textures,id<MTLDevice> device) {
    std::map<NSUInteger,RallyEnlarged> found;
    NSString *root=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyWorldHD"];
    NSFileManager *files=NSFileManager.defaultManager;
    if(![files fileExistsAtPath:root])return found;
    NSCharacterSet *invalid=[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet];
    struct Job { NSUInteger index;bool outline;NSString *file; };
    std::vector<Job> jobs;
    for(const auto &[index,role]:requests){
        if(index>=metadata.count)continue;      // particles come from the cars
        NSString *digest=metadata[index][@"picture_sha256"];
        if(![digest isKindOfClass:NSString.class] || digest.length!=64 || [digest rangeOfCharacterFromSet:invalid].location!=NSNotFound)continue;
        NSString *name=[root stringByAppendingPathComponent:digest],*colors=[name stringByAppendingPathExtension:@"jpg"],
                 *outline=[name stringByAppendingPathExtension:@"mask.png"];
        const bool cutout=cutouts.count(index);
        if(![files fileExistsAtPath:colors] || (cutout && ![files fileExistsAtPath:outline]))continue;
        jobs.push_back({index,false,colors});
        if(cutout)jobs.push_back({index,true,outline});
    }
    std::vector<id<MTLTexture>> loaded(jobs.size());
    auto *results=loaded.data();const auto *work=jobs.data();
    dispatch_apply(jobs.size(),dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t n){@autoreleasepool{
        MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:device];
        results[n]=[loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:work[n].file]
            options:@{MTKTextureLoaderOptionSRGB:@NO,MTKTextureLoaderOptionGenerateMipmaps:@YES} error:nil];
    }});
    for(size_t n=0;n<jobs.size();n++){
        id<MTLTexture> original=textures[jobs[n].index],large=loaded[n];
        if(!large || large.width!=original.width*4 || large.height!=original.height*4)continue;
        auto &item=found[jobs[n].index];
        (jobs[n].outline?item.outline:item.colors)=large;
    }
    for(auto it=found.begin();it!=found.end();)
        it=it->second.colors && (it->second.outline || !cutouts.count(it->first))?std::next(it):found.erase(it);
    return found;
}

// Colors and outline of each cutout become one picture with all its mip levels.
static std::map<NSUInteger,id<MTLTexture>> rallyBases(const std::map<NSUInteger,RallyEnlarged> &enlarged,
          id<MTLCommandBuffer> command,id<MTLLibrary> library,id<MTLDevice> device) {
    std::map<NSUInteger,id<MTLTexture>> bases;
    std::vector<id<MTLTexture>> joined;
    id<MTLComputeCommandEncoder> encoder=nil;
    for(const auto &[index,large]:enlarged){
        if(!large.outline){bases[index]=large.colors;continue;}
        if(!encoder){
            id<MTLFunction> function=[library newFunctionWithName:@"rallyCutout"];
            id<MTLComputePipelineState> pipeline=function?[device newComputePipelineStateWithFunction:function error:nil]:nil;
            if(!pipeline || !(encoder=[command computeCommandEncoder]))break;
            [encoder setComputePipelineState:pipeline];
        }
        const NSUInteger w=large.colors.width,h=large.colors.height;
        auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:YES];
        d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
        d.storageMode=MTLStorageModePrivate;
        id<MTLTexture> both=[device newTextureWithDescriptor:d];
        if(!both)continue;
        [encoder setTexture:large.colors atIndex:0];[encoder setTexture:large.outline atIndex:1];[encoder setTexture:both atIndex:2];
        [encoder dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        bases[index]=both;joined.push_back(both);
    }
    [encoder endEncoding];
    if(!joined.empty()){
        auto blit=[command blitCommandEncoder];
        for(id<MTLTexture> picture:joined)[blit generateMipmapsForTexture:picture];
        [blit endEncoding];
    }
    return bases;
}

// The scene loader runs on its own queue. Only publish the replacement
// set once both the compute pass and mip generation have completed.
static RallyScenery prepareRallyScenery(NSDictionary *scene,const std::vector<Batch> &batches,
          NSMutableArray<id<MTLTexture>> *textures,id<MTLCommandQueue> queue,
          id<MTLLibrary> library,MTKTextureLoader *loader) {
    int track=rallyTrack(scene);
    if(track<0)return {};
    NSArray *metadata=scene[@"textures"];
    std::map<NSUInteger,ChinaRole> requests;
    std::set<NSUInteger> grained;       // the screen adds the finest detail to these
    std::set<NSUInteger> cutouts;       // drawn with an outline
    auto visit=[](const Batch &b,const auto &fn){
        fn(b.texture);
        for(NSInteger i:b.animationTextures)fn(i);
    };
    for(const auto &b:batches){
        if(b.instance>=0)continue;
        visit(b,[&](NSInteger index){
            if(index<0 || (NSUInteger)index>=metadata.count || (NSUInteger)index>=textures.count)return;
            id item=metadata[index];
            if(![item isKindOfClass:NSDictionary.class])return;
            auto tex=textures[index];
            if(!validRallyExtent(tex.width,tex.height) || std::max(tex.width,tex.height)<16)return;
            auto role=rallyWorldRole(track,item[@"picture_sha256"],b);
            if(role!=ChinaRole::None)requests.emplace(index,role);
            if(b.grain>=0)grained.insert(index);
            if(b.alphaTest>0)cutouts.insert(index);
        });
    }
    if(requests.empty())return {};
    RallyScenery result;
    const NSUInteger worldCount=requests.size();
    // Keep the original particle roster, visibility and animation clocks.
    for(const auto &b:batches){
        if(b.instance<0 || b.rallyEffect==ChinaRole::None)continue;
        visit(b,[&](NSInteger index){
            if(index<(NSInteger)metadata.count || index>=(NSInteger)textures.count)return;
            auto tex=textures[index];
            bool accepted=b.rallyEffect==ChinaRole::Rubber ? tex.width==8 && tex.height==8 :
                          b.rallyEffect==ChinaRole::Beam ? tex.width==64 && tex.height==140 :
                          tex.width==64 && tex.height==64;
            if(accepted)requests.emplace(index,b.rallyEffect);
        });
    }
    const auto spec=courseArt(track);
    result.day=rallyTile(spec.sky,loader,false);
    result.pairedSky=track!=2 && track!=6;
    if(result.pairedSky)result.night=result.day;
    else if(track==2)result.night=rallyTile(@"moonlight.png",loader);
    if(!result.day || (track!=6 && !result.night))return {};
    // Bind the current course's charts. Only China uses the building,
    // silhouette and spectator replacement paths.
    auto ground=rallyTile(spec.materials,loader,false);
    if(!ground)return {};
    NSMutableArray *art=[NSMutableArray array];
    for(NSString *name in @[@"courtyard.png",spec.materials,@"hillside.png",@"woodland.png",@"spectators.png"]){
        auto tex=track!=2 || [name isEqual:spec.materials]?ground:rallyTile(name,loader,false);
        if(!tex)return {};
        [art addObject:tex];
    }
    auto kernel=[library newFunctionWithName:@"rallyMaterial"];
    if(!kernel)return {};
    auto pipeline=[queue.device newComputePipelineStateWithFunction:kernel error:nil];
    auto command=[queue commandBuffer];
    if(!pipeline || !command)return {};
    const auto enlarged=rallyBases(rallyEnlarged(metadata,requests,cutouts,textures,queue.device),command,library,queue.device);
    result.enlarged=enlarged.size();
    auto encoder=[command computeCommandEncoder];
    if(!encoder)return {};
    [encoder setComputePipelineState:pipeline];
    for(NSUInteger n=0;n<art.count;++n)[encoder setTexture:art[n] atIndex:n+2];
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *pending=[NSMutableDictionary dictionary];
    NSUInteger bytes=0;
    for(const auto &[index,role]:requests){
        id<MTLTexture> base=textures[index];
        if(!validRallyExtent(base.width,base.height)){[encoder endEncoding];return {};}
        // Road detail is also projected at render time. Reserve the
        // highest resolution for close cutouts and architectural details.
        const auto large=enlarged.find(index);
        NSUInteger scale=rallyScale(role,base.width,base.height);
        // An enlarged picture has its details at this size already.
        if(large!=enlarged.end())scale=std::min<NSUInteger>(scale,4);
        if(bytes+detailCost(base.width,base.height,scale)>256*1024*1024)scale=2;
        NSUInteger w=base.width*scale,h=base.height*scale;
        if(bytes+detailCost(base.width,base.height,scale)>256*1024*1024){[encoder endEncoding];return {};}
        auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                    width:w height:h mipmapped:YES];
        d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
        d.storageMode=MTLStorageModePrivate;
        auto tex=[queue.device newTextureWithDescriptor:d];
        if(!tex){[encoder endEncoding];return {};}
        [encoder setTexture:large==enlarged.end()?base:large->second atIndex:0];[encoder setTexture:tex atIndex:1];
        const uint32_t chart[4]={static_cast<uint32_t>(track),spec.row,large==enlarged.end()?0u:2u,(uint32_t)grained.count(index)};
        [encoder setBytes:chart length:sizeof(chart) atIndex:1];
        uint32_t kind=static_cast<uint32_t>(role);
        [encoder setBytes:&kind length:sizeof(kind) atIndex:0];
        [encoder dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        pending[@(index)]=tex;
        bytes+=detailCost(base.width,base.height,scale);
    }
    [encoder endEncoding];
    if(!pending.count)return {};
    auto blit=[command blitCommandEncoder];
    if(!blit)return {};
    for(NSNumber *index in pending)[blit generateMipmapsForTexture:pending[index]];
    [blit endEncoding];
    [command commit];[command waitUntilCompleted];
    if(command.status!=MTLCommandBufferStatusCompleted)return {};
    for(NSNumber *index in pending)textures[index.unsignedIntegerValue]=pending[index];
    result.track=track;
    result.materials=worldCount;
    result.effects=pending.count-worldCount;
    return result;
}
