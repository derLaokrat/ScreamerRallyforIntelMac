// SPDX-License-Identifier: GPL-3.0-only
// Bounded read-only probe for a private, running race. No window or game
// input. Completion intervals measure offscreen throughput, not display FPS.
#ifndef PREVIEW_SOURCE_FILE
#error Define PREVIEW_SOURCE_FILE
#endif
#define main includedProductionMain
#include PREVIEW_SOURCE_FILE
#undef main

int main(int argc,const char **argv){@autoreleasepool{try{
    if(argc!=4)throw std::runtime_error("Usage: LivePacing state.json World.metal report.json");
    NSString *path=@(argv[1]);
    LiveFrame frame=liveFrameFromJSON(jsonFile(path),path.stringByDeletingLastPathComponent);
    if(frame.worldScene.empty()||frame.carsScene.empty())throw std::runtime_error("Wait for the racing scene");
    PreviewRenderer *renderer=[[PreviewRenderer alloc] initWithScene:@(frame.worldScene.c_str())
        shader:@(argv[2]) replay:nil cars:@(frame.carsScene.c_str()) report:nil];
    State &s=*renderer->state;
    s.loadedAssetsEpoch=@(frame.assetsEpoch.c_str());
    s.displayScheduler=@"paced-offscreen";
    [renderer startLive:path input:nil];
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:2560 height:1440 mipmapped:NO];
    desc.usage=MTLTextureUsageRenderTarget;
    desc.storageMode=MTLStorageModePrivate;
    id<MTLTexture> target=[s.device newTextureWithDescriptor:desc];
    if(!target)throw std::runtime_error("Allocation failed");
    double lastReport=0;
    auto submit=[&](){
        auto command=[renderer encodeTo:target drawable:nil];
        if(!command && s.holdingCamera)return false;
        [command waitUntilCompleted];
        if(command.status!=MTLCommandBufferStatusCompleted)throw std::runtime_error("Metal command failed");
        // An isolated S1 controller needs real readiness to lease HUD capture.
        // Report those facts separately. This probe never writes an input file.
        if(nowSeconds()-lastReport>.05){
            NSDictionary *ready=@{@"native_assets_ready":@(s.liveAssetsReady),
                                  @"native_renderer_ready":@(s.liveNative),
                                  @"native_assets_epoch":s.loadedAssetsEpoch?:@""};
            NSData *data=[NSJSONSerialization dataWithJSONObject:ready options:0 error:nil];
            [data writeToFile:[@(argv[3]) stringByAppendingString:@".ready"] atomically:YES];
            lastReport=nowSeconds();
        }
        return true;
    };
    double deadline=nowSeconds()+8;
    while(!s.liveNative&&nowSeconds()<deadline){@autoreleasepool{
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.015]];
        submit();
    }}
    if(!s.liveNative)throw std::runtime_error("Native scene unavailable");
    constexpr int ticks=30*60;
    int native=0,held=0,fallback=0;
    std::vector<double> intervals;
    double start=nowSeconds(),last=start;
    for(int i=0;i<ticks;i++){@autoreleasepool{
        double remaining=start+(i+1)/60.-nowSeconds();
        if(remaining>0)[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:remaining]];
        else [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:NSDate.date];
        if(!submit()){held++;continue;}
        double completed=nowSeconds();
        if(s.liveNative)native++;else fallback++;
        intervals.push_back((completed-last)*1000);last=completed;
        if(last-start>40)break;
    }}
    double duration=nowSeconds()-start;
    NSMutableDictionary *report=[[renderer metrics] mutableCopy];
    report[@"native_completions"]=@(native);
    report[@"held_ticks"]=@(held);
    report[@"fallback_ticks"]=@(fallback);
    report[@"measurement_seconds"]=@(duration);
    report[@"native_completions_hz"]=@(native/duration);
    report[@"completion_p95_ms"]=@(percentile(intervals,.95));
    NSData *json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    if(![json writeToFile:@(argv[3]) atomically:YES])throw std::runtime_error("Cannot write metrics");
    printf("%d native frames, %d holds, %d fallbacks over %.3f seconds at %.2f Hz offscreen\n",native,held,fallback,duration,native/duration);
    return native==ticks&&s.gpuErrors==0?0:1;
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
