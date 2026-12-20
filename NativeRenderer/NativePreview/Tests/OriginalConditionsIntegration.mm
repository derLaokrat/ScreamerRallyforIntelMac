// SPDX-License-Identifier: GPL-3.0-only
// Exercise the actual asynchronous live asset switch using an immutable fixture.
// No game process, input API, game memory writes, or simulation is involved.
#ifndef PREVIEW_SOURCE_FILE
#error Define PREVIEW_SOURCE_FILE
#endif
#define main includedProductionMain
#include PREVIEW_SOURCE_FILE
#undef main

static void check(bool value,const char *message){if(!value)throw std::runtime_error(message);}
int main(int argc,const char **argv){@autoreleasepool{try{
    check(argc==4,"Usage: OriginalConditionsIntegration fixture.json World.metal output-directory");
    NSString *fixture=[NSString stringWithUTF8String:argv[1]],*shader=[NSString stringWithUTF8String:argv[2]],*output=[NSString stringWithUTF8String:argv[3]];
    check(![NSFileManager.defaultManager fileExistsAtPath:output],"Use a fresh output directory");
    [NSFileManager.defaultManager createDirectoryAtPath:output withIntermediateDirectories:YES attributes:nil error:nil];
    LiveFrame source=liveFrameFromJSON(jsonFile(fixture),fixture.stringByDeletingLastPathComponent);
    check((source.night.available||source.fog.available)&&source.hasCamera,"Fixture must contain original condition assets and an immutable camera pose");
    PreviewRenderer *renderer=[[PreviewRenderer alloc] initWithScene:[NSString stringWithUTF8String:source.worldScene.c_str()] shader:shader replay:nil cars:[NSString stringWithUTF8String:source.carsScene.c_str()] report:nil];
    State &s=*renderer->state;s.livePath=fixture;s.liveSceneOnly=true;s.diagnosticCapture=true;
    s.framebufferTexture=s.whiteTexture;source.framePath=nil;source.frameSequence=0;
    s.framebufferSeq=0;source.hudComplete=true;source.diagnosticCapture=true;
    // A synthetic rear camera and unmistakable guest crop exercise the real
    // viewport, depth reset and HUD pass even for mirror-off recordings.
    bool testMirror=source.fog.available&&source.skyKind!="s1";
    const uint32_t marker=0xffff00ff;
    if(testMirror){
        s.liveSceneOnly=false;
        source.cullBackFaces=true;
        source.hudLayers.clear();
        source.hud={{161,34,320,84,"center"}};
        auto guest=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:640 height:480 mipmapped:NO];
        guest.storageMode=MTLStorageModeShared;
        s.framebufferTexture=[s.device newTextureWithDescriptor:guest];
        std::vector<uint32_t> color(640*480,marker);
        [s.framebufferTexture replaceRegion:MTLRegionMake2D(0,0,640,480) mipmapLevel:0 withBytes:color.data() bytesPerRow:640*4];
        auto rear=source.pose.rotation;
        for(int col=0;col<3;col++){
            rear.columns[col].x*=-1;
            rear.columns[col].z*=-1;
        }
        source.pose.rear={true,source.pose.eye,rear,{640,70,256,128,319,45,128}};
    }
    auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1280 height:720 mipmapped:NO];
    descriptor.storageMode=MTLStorageModeShared;descriptor.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> target=[s.device newTextureWithDescriptor:descriptor];
    NSMutableArray *results=[NSMutableArray array];NSMutableArray<NSData *> *images=[NSMutableArray array];
    NSMutableArray<NSString *> *names=[NSMutableArray arrayWithObject:@"day"];
    if(source.night.available)[names addObject:@"night"];
    if(source.night.available&&source.fog.available)[names addObject:@"fog-from-night"];
    [names addObjectsFromArray:@[@"restored-day",@"fog",@"restored-after-fog"]];
    std::map<std::string,int> baseline;
    for(NSString *name in names){
        Conditions::Preset preset=[name isEqual:@"night"]?Conditions::Preset::Night:([name hasPrefix:@"fog"]?Conditions::Preset::Fog:Conditions::Preset::Day);
        s.conditionsTransition.setImmediate(preset);
        LiveFrame expected=frameWithOriginalNight(source,preset==Conditions::Preset::Night);
        expected=frameWithOriginalFog(expected,source.fog.available&&(preset==Conditions::Preset::Fog||(source.fog.originalFog&&preset==Conditions::Preset::Day)));
        bool ready=false;double deadline=nowSeconds()+30;
        do{
            source.sampleAt=source.publishedAt=nowSeconds();source.pose.t=source.sampleAt;source.seq++;
            {std::lock_guard<std::mutex> guard(s.liveLock);s.liveFrames={source};}
            [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
            id<MTLCommandBuffer> command=[renderer encodeTo:target drawable:nil];[command waitUntilCompleted];
            check(command.status==MTLCommandBufferStatusCompleted,"Metal command failed during original asset switching");
            ready=s.liveNative&&[s.loadedWorldScene isEqual:[NSString stringWithUTF8String:expected.worldScene.c_str()]]&&[s.loadedCarsScene isEqual:[NSString stringWithUTF8String:expected.carsScene.c_str()]];
            // China changed to a 960x720 guest image with two 160px bars
            // during loading. A settled image alone misses that regression.
            if(!ready && images.count){
                check(s.liveNative && s.liveAssetsReady,"Weather change fell back to the original framebuffer");
                NSMutableData *waiting=[NSMutableData dataWithLength:1280*720*4];
                [target getBytes:waiting.mutableBytes bytesPerRow:1280*4 fromRegion:MTLRegionMake2D(0,0,1280,720) mipmapLevel:0];
                check([waiting isEqual:images.lastObject],"Pending bank mixed the previous view with new weather");
            }
        }while(!ready&&nowSeconds()<deadline);
        check(ready,"Original day/night live asset switch failed to become ready");
        size_t active=0,roots=0;
        std::map<std::string,int> models;
        for(const auto &car:s.cars){
            models.emplace(car.id,car.captured.model);
            if(source.hiddenInstanceIds.count(car.id))continue;
            // Screamer omits inactive smoke slots in both views, plus the
            // player's exterior and shadows in the cockpit.
            if(s.independentParts&&!source.pose.cars.count(car.id))continue;
            if(!car.effect)roots++;
            else if(source.pose.cars.count(car.id))active++;
        }
        if(images.count==0)baseline=models;
        check(models==baseline,"Weather switch changed the captured model list");
        if(s.independentParts)for(const auto &[id,pose]:source.pose.cars)
            check(models.count(id)&&models.at(id)==int(pose.model),"Missing or changed active Screamer part");
        check(s.visibleCars==roots,"Original night assets lost a captured car/part model identity");
        check(s.visibleEffects==active,"Active effect instance mismatch");
        check(!s.inputPath&&!s.sessionTask&&s.inputSeq==0,"Visual asset selection touched game input or a game session");
        check(s.projection.width==source.projection.width&&s.projection.height==source.projection.height,"Asset switch changed original projection source");
        if([name hasPrefix:@"fog"]){
            check(s.fogActive==source.fog.available,"Original Fog availability did not control rendering");
            if(source.fog.available)check(!s.skyActive&&s.activeFarPlane==s.radius*12.f,"Original Fog retained its sky or changed the existing world distance policy");
            else check(s.conditionsTransition.target==Conditions::Preset::Day,"Unsupported Fog did not return to original rendering");
        }
        NSMutableData *pixels=[NSMutableData dataWithLength:1280*720*4];
        [target getBytes:pixels.mutableBytes bytesPerRow:1280*4 fromRegion:MTLRegionMake2D(0,0,1280,720) mipmapLevel:0];[images addObject:pixels];
        if(testMirror){
            bool swap=(preset==Conditions::Preset::Night&&!source.night.originalNight)||
                      (preset==Conditions::Preset::Fog&&!source.fog.originalFog);
            check(s.mirrorActive==swap,"Wrong weather mirror path");
            auto image=static_cast<const uint32_t *>(pixels.bytes);
            size_t marked=0;
            for(size_t y=52;y<176;y++)for(size_t x=403;x<880;x++)marked+=image[y*1280+x]==marker;
            check(swap?marked<10:marked==124*477,"The original crop obscured the weather mirror or was not restored");
            if(swap){
                s.liveSceneOnly=true;
                id<MTLCommandBuffer> reference=[renderer encodeTo:target drawable:nil];[reference waitUntilCompleted];
                check(reference.status==MTLCommandBufferStatusCompleted,"Reference render failed");
                std::vector<uint32_t> plain(1280*720);
                [target getBytes:plain.data() bytesPerRow:1280*4 fromRegion:MTLRegionMake2D(0,0,1280,720) mipmapLevel:0];
                size_t changed=0;
                for(size_t i=0;i<plain.size();i++)if(image[i]!=plain[i]){
                    check(i%1280>=401&&i%1280<=881&&i/1280>=51&&i/1280<177,"Mirror changed main viewport pixels");
                    changed++;
                }
                check(changed>100,"Mirror did not draw a different camera");
                s.liveSceneOnly=false;
                id<MTLCommandBuffer> restored=[renderer encodeTo:target drawable:nil];[restored waitUntilCompleted];
                check(restored.status==MTLCommandBufferStatusCompleted,"Mirror restore failed");
            }
        }
        savePNG(target,[output stringByAppendingPathComponent:[name stringByAppendingString:@".png"]]);
        NSUInteger glows=0,modulated=0;for(const Batch &batch:s.batches){glows+=batch.blend;modulated+=batch.blendMode==BlendMode::Modulate2x;}
        [results addObject:@{@"preset":name,@"weather_mirror":@(s.mirrorActive),@"world_scene":s.loadedWorldScene,@"cars_scene":s.loadedCarsScene,@"triangles":@(s.triangles),@"textures":@(s.textures.count),@"visible_instances":@(s.visibleCars),@"visible_effects":@(s.visibleEffects),@"glow_batches":@(glows),@"modulated_light_batches":@(modulated),@"sky_active":@(s.skyActive),@"original_fog_active":@(s.fogActive),@"far_plane":@(s.activeFarPlane)}];
    }
    check([images[0] isEqual:images[[names indexOfObject:@"restored-day"]]]&&[images[0] isEqual:images.lastObject],"Returning to Day did not restore the identical original rendered image");
    if(source.night.available)check(![images[0] isEqual:images[[names indexOfObject:@"night"]]],"Original Night assets did not change the rendered image");
    if(!source.fog.available)check([images[0] isEqual:images[[names indexOfObject:@"fog"]]],"Unsupported Fog fabricated a visual effect");
    if(testMirror && !source.screamer2){
        // The original Rally fixtures predate the bridge profile. Use the
        // recorded pose with the new identity and drive the real encoder.
        auto draw=[&](double sample,double age,bool pending=false){
            LiveFrame frame=source;
            frame.sampleAt=frame.pose.t=sample;frame.publishedAt=sample+age;
            frame.raceSample={frame.epoch,frame.assetsEpoch,sample,frame.cameraMode,RaceGame::Rally,
                              pending?RaceUpdate::DisplayPending:RaceUpdate::Complete};
            if(pending){frame.mode="framebuffer";frame.hasCamera=false;frame.hudComplete=false;}
            s.liveFrames={frame};
            s.liveClockOffset=nowSeconds()-frame.publishedAt;
            auto command=[renderer encodeTo:target drawable:nil];
            [command waitUntilCompleted];
            check(!command||command.status==MTLCommandBufferStatusCompleted,"Camera replay failed");
            return command!=nil;
        };
        check(draw(1,.015)&&s.liveNative,"No initial Rally presentation");
        const auto submitted=s.frames,holds=s.cameraHolds,fallback=s.fallbackFrames;
        check(!draw(1,.162)&&!draw(1,.177),"Old camera produced a new frame");
        for(double age:{.016491,.033163,.049272,.066515})
            check(!draw(1.1766,age,true),"Pending display replaced the race");
        check(s.frames==submitted&&s.fallbackFrames==fallback&&s.cameraHolds==holds+6,
              "Camera holds counted as frames");
        check(draw(1.24,.016)&&s.liveNative&&!s.holdingCamera,"Fresh camera failed to resume");
        check(draw(1.24,.251)&&!s.holdingCamera&&s.fallbackFrames==fallback+1,
              "Stalled camera held beyond the deadline");
        check(draw(1.55,.020)&&s.liveNative,"Failed to resume after fallback");
    }
    // Stall the publisher itself, as in the 5K Palm Town and China runs.
    // The same drawable must survive without a new submission or HUD upload.
    {
        s.liveSceneOnly=false;
        const bool first=source.skyKind=="s1";
        const auto game=first?RaceGame::Screamer:(source.screamer2?RaceGame::Screamer2:RaceGame::Rally);
        auto submit=[&](const LiveFrame &frame,double now){
            s.liveFrames={frame};s.liveClockOffset=nowSeconds()-now;
            auto command=[renderer encodeTo:target drawable:nil];
            [command waitUntilCompleted];
            check(!command||command.status==MTLCommandBufferStatusCompleted,"Stall replay GPU error");
            return command!=nil;
        };
        auto draw=[&](double now,double sample,double published,bool expired=false){
            LiveFrame frame=source;
            frame.sampleAt=frame.pose.t=sample;frame.publishedAt=published;
            frame.raceSample={frame.epoch,frame.assetsEpoch,sample,first?frame.screamerHudMode:frame.cameraMode,
                              game,expired?RaceUpdate::Expired:RaceUpdate::Complete};
            if(expired){
                frame.mode="framebuffer";frame.hasCamera=false;frame.hudComplete=false;
                frame.worldScene.clear();frame.carsScene.clear();frame.assetsEpoch.clear();
            }
            return submit(frame,now);
        };
        check(draw(1.03,1.,1.01)&&s.liveNative,"No complete frame before stall");
        auto frames=s.frames,fallback=s.fallbackFrames,held=s.feedHolds;
        check(!draw(1.16,1.,1.01)&&!draw(1.45,1.,1.01),"Late publication replaced widescreen");
        for(int i=5;i<=16;i++){
            double now=1.+i*.1;
            check(!draw(now,1.05,now-.02,true),"Expired camera replaced widescreen");
        }
        check(s.feedHolds==held+14&&s.frames==frames&&s.fallbackFrames==fallback&&
              !s.liveNative&&!s.liveAssetsReady,"Held camera counted as a fresh frame");
        if(source.screamer2){
            // Feed the real parser the first recovery update, before the S2
            // bridge has a matching display to publish with the new camera.
            NSMutableDictionary *pending=[jsonFile(fixture) mutableCopy];
            pending[@"mode"]=@"framebuffer";pending[@"status"]=@"race";
            pending[@"sample_monotonic_ns"]=@2640000000;
            pending[@"published_monotonic_ns"]=@2650000000;
            pending[@"display_wait_missed"]=@YES;pending[@"assets_ready"]=@NO;
            pending[@"assets"]=NSNull.null;[pending removeObjectForKey:@"hud"];
            auto waiting=liveFrameFromJSON(pending,fixture.stringByDeletingLastPathComponent);
            check(!submit(waiting,2.655)&&s.feedHolds==held+15&&
                  s.frames==frames&&s.fallbackFrames==fallback&&!s.liveNative&&!s.liveAssetsReady,
                  "S2 camera replaced widescreen before the dashboard recovered");
        }
        check(draw(2.67,2.64,2.66)&&s.liveNative&&!s.holdingCamera,"First fresh pose did not resume");
        check(!draw(2.82,2.64,2.66),"Second stall not detected");
        check(draw(3.2,2.64,2.66)&&s.fallbackFrames==fallback+1,"Dead publisher suppressed fallback");
        check(draw(3.26,3.24,3.25)&&s.liveNative,"Failed to recover after dead publisher");
        double t=3.24;
        for(NSString *key in @[@"escape",@"p"]){
            check(!draw(t+.17,t,t+.01),"Expected a hold before pause");
            [renderer setGameKey:key code:1 down:YES];
            [renderer setGameKey:key code:1 down:NO];
            check(draw(t+.19,t,t+.01)&&!s.liveNative&&!s.holdingCamera,"Menu or pause tap ignored");
            t+=.21;
            check(draw(t+.02,t,t+.01)&&s.liveNative,"Fresh race failed after tap");
        }
    }
    // Finish a now-obsolete worker after the user has returned to the
    // loaded scene. No later request should be required to repair the view.
    LiveFrame day=frameWithOriginalFog(frameWithOriginalNight(source,false),
                                       source.fog.available&&source.fog.originalFog);
    LiveFrame obsolete=frameWithOriginalNight(source,source.night.available);
    obsolete.assetsEpoch+="-obsolete";
    auto vertices=s.vertexBuffer;
    [renderer requestLiveAssets:obsolete];
    check(s.liveAssetLoading,"Missing asynchronous weather request");
    [renderer requestLiveAssets:day];
    double deadline=nowSeconds()+20;
    while(s.liveAssetLoading&&nowSeconds()<deadline)
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    check(!s.liveAssetLoading&&s.vertexBuffer==vertices&&s.retryAssetsAfter==0,
          "Superseded weather selection replaced or blocked the loaded bank");

    // A load may also finish just before a new selection. Do not install
    // the obsolete result, even for a single callback.
    [renderer requestLiveAssets:obsolete];
    deadline=nowSeconds()+20;
    while(s.liveAssetLoading&&nowSeconds()<deadline)
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    check(!s.liveAssetLoading&&s.retryAssetsAfter==0,"Weather worker did not finish");
    [renderer requestLiveAssets:day];
    check(!s.liveAssetLoading&&s.vertexBuffer==vertices,"Completed weather worker overrode a newer selection");

    // A failed PNG or raw read must retry even if the bridge is paused and
    // never advances the sequence. Keep displaying the last complete frame.
    LiveFrame pending=source;
    pending.frameWidth=1;pending.frameHeight=1;pending.frameStride=4;
    for(NSString *format in @[@"bgra8",@"png"]){
        pending.frameFormat=format;pending.frameSequence=++source.frameSequence;
        pending.framePath=[output stringByAppendingPathComponent:[@"delayed." stringByAppendingString:format]];
        auto oldTexture=s.framebufferTexture;
        [renderer updateFramebuffer:pending];
        check(s.framebufferSeq!=pending.frameSequence&&s.framebufferTexture==oldTexture,
              "Incomplete framebuffer consumed the sequence");
        NSData *payload=[format isEqual:@"png"]?
            [NSData dataWithContentsOfFile:[output stringByAppendingPathComponent:@"day.png"]]:
            [NSData dataWithBytes:&marker length:4];
        check([payload writeToFile:pending.framePath atomically:YES],"Cannot create delayed frame");
        [renderer updateFramebuffer:pending];
        check(s.framebufferSeq==pending.frameSequence&&s.framebufferTexture!=oldTexture,
              "Same-sequence framebuffer retry failed");
    }
    check(s.gpuErrors==0,"GPU errors were recorded");
    NSDictionary *report=@{@"passed":@YES,@"modes":results,@"day_restored_identically":@YES,@"game_execution":@NO,@"input_or_memory_writes":@NO,@"render_width":@1280,@"render_height":@720};
    NSData *json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    check([json writeToFile:[output stringByAppendingPathComponent:@"report.json"] atomically:YES],"Cannot write original condition integration report");
    puts("Original day/night/fog asset switching and all captured model identities passed; no game execution or input.");return 0;
}catch(const std::exception &error){fprintf(stderr,"Original conditions integration: %s\n",error.what());return 1;}}}
