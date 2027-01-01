// SPDX-License-Identifier: GPL-3.0-only
// Finer pictures for a course and for what moves around the cars, made on the
// card once, while the course is loaded (rallyMaterial in World.metal).

// The charts that a course takes its materials from. Two courses share one.
struct CourseArt { NSString *materials;unsigned row; };
static CourseArt courseArt(int track) {
    static NSString *const charts[]={@"hinterland.png",@"hinterland.png",@"outdoors.png",@"woodlands.png",@"woodlands.png",@"badlands.png",@"badlands.png"};
    static const unsigned rows[]={0,1,0,0,1,0,1};
    return {charts[track],rows[track]};
}

struct PictureRequest {
    id<MTLTexture> base=nil;
    PictureRole role=PictureRole::None;
    bool grained=false;                         // the screen adds the finest detail to it
    id<MTLTexture> colors=nil,outline=nil;      // from the private pack: the same picture, larger
    // Nothing is enlarged more than four times. What is larger was painted anew and has all its details.
    bool painted()const{return colors && colors.width>4*base.width;}
};

// What to do with the picture of a surface. Some of the old ones in China have a
// role of their own; all others keep their outlines, letters and seams.
static PictureRole sceneryRole(id picture,const Batch &b) {
    if(const PictureRole own=pictureRole(picture);own!=PictureRole::None)return own;
    return b.alphaTest>0?PictureRole::Cutout:b.groundDetail?PictureRole::Road:PictureRole::Surface;
}

// The optional private pack has the pictures of the courses enlarged, under the
// digests of the originals. With the number of a course before it (4-digest) it
// is for that one alone. Image files multiply colors by their opacity, so
// trees, people and fences bring their outline as a second picture.
static void findEnlarged(std::vector<PictureRequest> &requests,const std::vector<id> &pictures,int track,id<MTLDevice> device) {
    NSString *folder=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyWorldHD"];
    PictureRequest *all=requests.data();const __strong id *about=pictures.data();
    MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:device];
    dispatch_apply(requests.size(),dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t n){@autoreleasepool{
        PictureRequest &request=all[n];
        NSString *digest=pictureDigest(about[n]);
        if(!digest || request.base.width<16 || request.base.height<16)return;
        NSString *name=[folder stringByAppendingPathComponent:[NSString stringWithFormat:@"%d-%@",track,digest]];
        if(![NSFileManager.defaultManager fileExistsAtPath:[name stringByAppendingPathExtension:@"jpg"]])name=[folder stringByAppendingPathComponent:digest];
        NSString *outline=[name stringByAppendingPathExtension:@"mask.png"];
        id<MTLTexture> colors=pictureFile([name stringByAppendingPathExtension:@"jpg"],loader);
        const float shape=(float)request.base.width/request.base.height;
        if(!colors || colors.width<request.base.width || fabsf((float)colors.width/colors.height/shape-1)>.03f)return;
        if([NSFileManager.defaultManager fileExistsAtPath:outline]){
            request.outline=pictureFile(outline,loader);
            if(request.outline.width!=colors.width || request.outline.height!=colors.height)return;
        }else if(request.role==PictureRole::Cutout)return;
        request.colors=colors;
    }});
}

static id<MTLTexture> levelledTexture(NSUInteger width,NSUInteger height,id<MTLDevice> device) {
    auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:width height:height mipmapped:YES];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;d.storageMode=MTLStorageModePrivate;
    id<MTLTexture> texture=[device newTextureWithDescriptor:d];
    if(!texture)throw std::runtime_error("No memory left for a picture");
    return texture;
}
static id<MTLComputePipelineState> computePipeline(NSString *name,id<MTLLibrary> library) {
    id<MTLFunction> function=[library newFunctionWithName:name];
    NSError *error=nil;
    id<MTLComputePipelineState> pipeline=function?[library.device newComputePipelineStateWithFunction:function error:&error]:nil;
    if(!pipeline)throw std::runtime_error([[NSString stringWithFormat:@"%@ does not compile: %@",name,error.localizedDescription] UTF8String]);
    return pipeline;
}
static NSUInteger finerBy(const PictureRequest &request) {
    if(request.role==PictureRole::Rubber)return 16;
    const NSUInteger longer=std::max(request.base.width,request.base.height);
    const bool close=request.role!=PictureRole::Road && request.role!=PictureRole::Forest && request.role!=PictureRole::Surface;
    return longer>128 || !close?4:8;
}

// Returns a picture for each request, in the same order. The card is done with
// all of them when this returns.
static std::vector<id<MTLTexture>> refinePictures(const std::vector<PictureRequest> &requests,int track,id<MTLCommandQueue> queue,
                                                  id<MTLLibrary> library,MTKTextureLoader *loader) {
    std::vector<id<MTLTexture>> results(requests.size());
    if(requests.empty())return results;
    const auto art=courseArt(track);
    // Only China takes whole buildings, silhouettes and spectators from its charts.
    std::array<id<MTLTexture>,5> charts;
    charts.fill(rallyArt(art.materials,loader));
    if(track==2){
        NSArray *own=@[@"courtyard.png",art.materials,@"hillside.png",@"woodland.png",@"spectators.png"];
        for(NSUInteger n=0;n<5;n++)charts[n]=rallyArt(own[n],loader);
    }
    for(id<MTLTexture> chart:charts)if(!chart)throw std::runtime_error("The charts of the app are missing");
    id<MTLCommandBuffer> command=[queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder=[command computeCommandEncoder];
    const MTLSize group=MTLSizeMake(8,8,1);
    // Colors and outline of each cut-out become one picture first.
    std::vector<id<MTLTexture>> bases(requests.size());
    id<MTLComputePipelineState> join=nil;
    for(size_t n=0;n<requests.size();n++){
        const auto &r=requests[n];
        bases[n]=r.colors?:r.base;
        if(!r.outline)continue;
        if(!join)[encoder setComputePipelineState:join=computePipeline(@"rallyCutout",library)];
        bases[n]=levelledTexture(r.colors.width,r.colors.height,queue.device);
        [encoder setTexture:r.colors atIndex:0];[encoder setTexture:r.outline atIndex:1];[encoder setTexture:bases[n] atIndex:2];
        [encoder dispatchThreads:MTLSizeMake(r.colors.width,r.colors.height,1) threadsPerThreadgroup:group];
    }
    [encoder endEncoding];
    if(join){
        id<MTLBlitCommandEncoder> blit=[command blitCommandEncoder];
        for(size_t n=0;n<requests.size();n++)if(requests[n].outline)[blit generateMipmapsForTexture:bases[n]];
        [blit endEncoding];
    }
    encoder=[command computeCommandEncoder];
    [encoder setComputePipelineState:computePipeline(@"rallyMaterial",library)];
    for(NSUInteger n=0;n<charts.size();n++)[encoder setTexture:charts[n] atIndex:n+2];
    constexpr NSUInteger budget=512*1024*1024;
    NSUInteger bytes=0;
    for(size_t n=0;n<requests.size();n++){
        const auto &r=requests[n];
        if(r.painted()){results[n]=bases[n];continue;}
        NSUInteger scale=finerBy(r);
        if(r.colors)scale=std::min<NSUInteger>(scale,4);        // it has its details at this size already
        const NSUInteger cost=r.base.width*r.base.height*scale*scale*16/3;
        if(bytes+cost>budget)scale=1;
        const NSUInteger w=r.base.width*scale,h=r.base.height*scale;
        bytes+=w*h*16/3;
        results[n]=levelledTexture(w,h,queue.device);
        [encoder setTexture:bases[n] atIndex:0];[encoder setTexture:results[n] atIndex:1];
        // How often the original was doubled, so that the kernel compares like with like.
        const uint32_t doubled=r.colors?(uint32_t)lroundf(log2f((float)r.colors.width/r.base.width)):0;
        const uint32_t chart[4]={(uint32_t)track,art.row,doubled,r.grained},role=(uint32_t)r.role;
        [encoder setBytes:&role length:sizeof(role) atIndex:0];[encoder setBytes:chart length:sizeof(chart) atIndex:1];
        [encoder dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:group];
    }
    [encoder endEncoding];
    id<MTLBlitCommandEncoder> blit=[command blitCommandEncoder];
    for(size_t n=0;n<requests.size();n++)if(!requests[n].painted())[blit generateMipmapsForTexture:results[n]];
    [blit endEncoding];
    [command commit];[command waitUntilCompleted];
    if(command.status!=MTLCommandBufferStatusCompleted)throw std::runtime_error("The pictures of a course could not be prepared");
    return results;
}
