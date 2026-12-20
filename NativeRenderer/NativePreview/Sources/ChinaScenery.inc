// SPDX-License-Identifier: GPL-3.0-only
#include "ChinaMaterials.inc"

struct ChinaScenery {
    id<MTLTexture> day=nil,night=nil;
    NSUInteger materials=0,effects=0;
};

static bool isRallyChina(NSDictionary *scene) {
    id sky=scene[@"sky"];
    return hdTracksRequested && [scene[@"title"] isEqual:@"Screamer Rally: captured original track"] &&
        [sky isKindOfClass:NSDictionary.class] && [sky[@"track_id"] isEqual:@2] &&
        [sky[@"source"] isEqual:@"original-owned-Rally-DAT-BCK-low16"];
}

// Only process recognized world surfaces and named particle textures.
// Do not touch HUD, car paint or unused texture records. Publish atomically
// after the compute and mip generation passes complete on the load queue.
static ChinaScenery prepareChina(NSDictionary *scene,const std::vector<Batch> &batches,
          NSMutableArray<id<MTLTexture>> *textures,id<MTLCommandQueue> queue,
          id<MTLLibrary> library,MTKTextureLoader *loader) {
    if(!isRallyChina(scene))return {};
    NSArray *metadata=scene[@"textures"];
    std::map<NSUInteger,ChinaRole> requests;
    for(const auto &b:batches){
        if(b.instance>=0 || b.texture<0 || (NSUInteger)b.texture>=metadata.count ||
           !b.placements.empty() || !b.animationTextures.empty() || b.blend)continue;
        id item=metadata[b.texture];
        if(![item isKindOfClass:NSDictionary.class])continue;
        auto role=chinaRole(item[@"sha256"]);
        if(role!=ChinaRole::None)requests.emplace(b.texture,role);
    }
    if(requests.empty())return {};
    ChinaScenery result;
    const NSUInteger worldCount=requests.size();
    // The same particle can be referenced by many instances and animation
    // slots. Keep the existing tables and replace only their image data.
    for(const auto &b:batches){
        if(b.instance<0)continue;
        auto particle=[&](NSInteger index){
            if(index<(NSInteger)metadata.count || index>=(NSInteger)textures.count)return;
            if(textures[index].width==64 && textures[index].height==64)
                requests.emplace(index,ChinaRole::Dust);
        };
        if(b.rallyDust){
            particle(b.texture);
            for(auto i:b.animationTextures)particle(i);
        }
    }
    result.day=rallyTile(@"karst.png",loader);
    result.night=rallyTile(@"moonlight.png",loader);
    if(!result.day || !result.night)return {};
    NSMutableArray *art=[NSMutableArray array];
    for(NSString *name in @[@"courtyard.png",@"outdoors.png",@"hillside.png",@"woodland.png",@"spectators.png"]){
        auto tex=rallyTile(name,loader,false);
        if(!tex)return {};
        [art addObject:tex];
    }
    auto kernel=[library newFunctionWithName:@"chinaMaterial"];
    if(!kernel)return {};
    auto pipeline=[queue.device newComputePipelineStateWithFunction:kernel error:nil];
    auto command=[queue commandBuffer];
    if(!pipeline || !command)return {};
    auto encoder=[command computeCommandEncoder];
    if(!encoder)return {};
    [encoder setComputePipelineState:pipeline];
    for(NSUInteger n=0;n<art.count;++n)[encoder setTexture:art[n] atIndex:n+2];
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *pending=[NSMutableDictionary dictionary];
    NSUInteger bytes=0;
    for(const auto &[index,role]:requests){
        id<MTLTexture> base=textures[index];
        if(base.width>256 || base.height>256){[encoder endEncoding];return {};}
        // Road detail is also projected at render time. Reserve the
        // highest resolution for close cutouts and architectural details.
        NSUInteger scale=role==ChinaRole::Road || role==ChinaRole::Forest ? 4 : 8;
        NSUInteger w=base.width*scale,h=base.height*scale;
        if(bytes+w*h*4>256*1024*1024){[encoder endEncoding];return {};}
        auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                    width:w height:h mipmapped:YES];
        d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
        d.storageMode=MTLStorageModePrivate;
        auto tex=[queue.device newTextureWithDescriptor:d];
        if(!tex){[encoder endEncoding];return {};}
        [encoder setTexture:base atIndex:0];[encoder setTexture:tex atIndex:1];
        uint32_t kind=static_cast<uint32_t>(role);
        [encoder setBytes:&kind length:sizeof(kind) atIndex:0];
        [encoder dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        pending[@(index)]=tex;
        bytes+=w*h*4;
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
    result.materials=worldCount;
    result.effects=pending.count-worldCount;
    return result;
}
