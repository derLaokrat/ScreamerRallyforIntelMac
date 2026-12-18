// SPDX-License-Identifier: GPL-3.0-only
// Exercise the production Metal path using a privately exported articulated car
// scene. Hold the camera, chassis, texture phase and every other part still.
#ifndef PREVIEW_SOURCE_FILE
#error Define PREVIEW_SOURCE_FILE
#endif
#define main includedProductionMain
#include PREVIEW_SOURCE_FILE
#undef main

int main(int argc,const char **argv){@autoreleasepool{try{
    if(argc!=3)throw std::runtime_error("Usage: CarMotionRegression fixture.json World.metal");
    NSString *path=@(argv[1]);
    auto frame=liveFrameFromJSON(jsonFile(path),path.stringByDeletingLastPathComponent);
    PreviewRenderer *renderer=[[PreviewRenderer alloc] initWithScene:@(frame.worldScene.c_str())
        shader:@(argv[2]) replay:nil cars:@(frame.carsScene.c_str()) report:nil];
    auto &s=*renderer->state;
    s.livePath=path;s.liveSceneOnly=true;s.framebufferTexture=s.whiteTexture;
    s.loadedAssetsEpoch=@(frame.assetsEpoch.c_str());
    // Leave the real car batches, indexed vertices, materials and culling intact.
    s.batches.erase(std::remove_if(s.batches.begin(),s.batches.end(),
        [](const Batch &b){return b.instance<0;}),s.batches.end());
    frame.framePath=nil;frame.frameSequence=0;frame.hudLayers.clear();
    frame.hasSky=false;frame.skyPath=nil;frame.hiddenInstanceIds.clear();
    frame.cullBackFaces=true;frame.projection={640,480,320,320,320,240,128};
    frame.pose.cars.clear();
    constexpr NSUInteger width=960,height=540;
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:width height:height mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;desc.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> target=[s.device newTextureWithDescriptor:desc];
    auto render=[&](){
        frame.sampleAt=frame.publishedAt=frame.pose.t=nowSeconds();frame.seq++;
        {std::lock_guard<std::mutex> lock(s.liveLock);s.liveFrames={frame};}
        auto command=[renderer encodeTo:target drawable:nil];
        [command waitUntilCompleted];
        if(command.status!=MTLCommandBufferStatusCompleted||!s.liveNative||s.visibleCars!=1)
            throw std::runtime_error("Expected one native car and a completed Metal command");
        std::vector<uint32_t> pixels(width*height);
        [target getBytes:pixels.data() bytesPerRow:width*4 fromRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0];
        return pixels;
    };
    int cars=0,wheels=0;
    for(const auto &car:s.cars){
        if(car.effect)continue;
        cars++;
        frame.pose.cars={{car.id,car.captured}};
        auto &root=frame.pose.cars.at(car.id);
        root.position=(float3){0,0,0};
        root.rotation=simd_quaternion(0.f,(float3){0,1,0});
        int count=0;
        for(auto &[slot,part]:root.parts)if(part.wheel){
            float side=part.position.x>0?1.f:-1.f;
            frame.pose.eye=(float3){side*1250,part.position.y,0};
            frame.pose.rotation=simd_matrix3x3(simd_quaternion(-side*float(M_PI_2),(float3){0,1,0}));
            auto before=render();
            auto saved=part.rotation;
            part.rotation=simd_mul(saved,simd_quaternion(.47f,(float3){1,0,0}));
            auto after=render();
            part.rotation=saved;
            // In this side view the axle projects horizontally onto the image.
            float cx=width*.5f+side*part.position.z*(height*320.f/480.f)/(1250-std::abs(part.position.x));
            size_t changed=0;
            for(size_t i=0;i<before.size();i++)if(before[i]!=after[i]){
                if(std::abs(float(i%width)-cx)>100||std::abs(float(i/width)-height*.5f)>100)
                    throw std::runtime_error("Wheel rotation changed pixels outside its axle region");
                changed++;
            }
            if(changed<20){
                fprintf(stderr,"%s slot %d changed %zu pixels\n",car.id.c_str(),slot,changed);
                throw std::runtime_error("Wheel surface failed to rotate");
            }
            count++;wheels++;
        }
        if(count!=4)throw std::runtime_error("Expected four independent wheel surfaces");
    }
    if(!cars||s.gpuErrors||s.inputSeq)throw std::runtime_error("Invalid car probe session");
    printf("%d wheels across %d cars changed only within their own axle region.\n",wheels,cars);
    return 0;
}catch(const std::exception &e){fprintf(stderr,"%s\n",e.what());return 1;}}}
