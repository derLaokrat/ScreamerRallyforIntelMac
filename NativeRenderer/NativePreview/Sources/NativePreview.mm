// SPDX-License-Identifier: GPL-3.0-only
// Screamer Rally in a window of the Mac: courses, cars, instruments and menus.
// The game itself is in NativeRenderer/Rally. For the modes that it does not have yet
// the original goes on in a process of its own (Live/bridge) and only says where
// everything is. None of its pictures are ever shown.
#import <AppKit/AppKit.h>
#import <AVFAudio/AVFAudio.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAMetalDisplayLink.h>
#include <simd/simd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using simd::float2;using simd::float3;using simd::float4;using simd::float4x4;
#include "Conditions.inc"
#include "FrameMetrics.hpp"
#include "SpareGraphics.inc"
#include "RaceHud.hpp"
#include "MenuHud.hpp"
#include "RallyShape.hpp"
#include "RallyGround.hpp"
#include "Playback.hpp"
#include "SceneScale.hpp"
#include "LiveChannel.inc"
#include "game.hpp"
#include "words.hpp"

static double nowSeconds() {return CACurrentMediaTime();}
static NSString *applicationTitle() {
    id title=NSBundle.mainBundle.infoDictionary[@"CFBundleDisplayName"];
    return [title isKindOfClass:NSString.class] && [title length]?title:@"Screamer Rally";
}
// The app speaks two languages.
static NSString *say(NSString *english,NSString *german) {return RaceHud::german?german:english;}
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

#include "RallyPose.inc"
#include "PictureRoles.inc"
#include "RallyMesh.inc"
#include "RallySurfaces.inc"
#include "RallyScenery.inc"
#include "RallyCars.inc"
#include "RallyCourse.inc"
#include "RaceHud.inc"
#include "MenuHud.inc"
#include "RallyFrame.inc"
#include "RallyView.inc"
#include "RallySession.inc"
#include "RallyGame.inc"
#include "RallyRenderer.inc"
#include "RallyImport.inc"
#include "RallyWindow.inc"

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
// One moment, or some, from a file with a state: for tests and pictures.
static int drawOffscreen(PreviewRenderer *renderer,NSString *path,NSUInteger width,NSUInteger height,int frames) {
    State &s=*renderer->state;
    s.displayScheduler=@"offscreen";s.width=width;s.height=height;
    auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:colorFormat width:width height:height mipmapped:NO];
    d.storageMode=uploadStorage(s.device);d.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    id<MTLTexture> target=[s.device newTextureWithDescriptor:d];
    auto draw=[&]{
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.004]];
        id<MTLCommandBuffer> command=[renderer encodeTo:target drawable:nil];[command waitUntilCompleted];
        if(command.status==MTLCommandBufferStatusError)throw std::runtime_error(command.error.localizedDescription.UTF8String);
    };
    if(s.game){
        // A game plays itself: sixty pictures for each second, however long they take.
        for(int n=0;n<frames;n++){s.steadyTime=n/60.;draw();}
        savePNG(target,path);[renderer writeMetrics:[renderer metrics]];
        return s.settled()?0:2;
    }
    // Until everything that the state asks for is loaded, or cannot be.
    double deadline=nowSeconds()+60;
    do{draw();if(!s.shelf.problem().empty())deadline=std::min(deadline,nowSeconds()+3);}while(!s.settled() && nowSeconds()<deadline);
    for(int n=0;n<frames;n++)draw();
    savePNG(target,path);[renderer writeMetrics:[renderer metrics]];
    return s.settled()?0:2;
}

int main(int argc,const char **argv) {
    @autoreleasepool {try {
        Places places=findPlaces();
        RaceHud::german=speaksGerman(places);
        NSString *shader=[places.resources stringByAppendingPathComponent:@"World.metal"],*live=nil,*input=nil,*report=nil,*offscreen=nil,*import=nil,*play=nil;std::deque<std::string> script;
        int width=3840,height=2160,frames=120;double duration=0,fixedTime=-1,sceneScale=0;std::optional<Conditions::Light> light;
        for(int i=1;i<argc;i++){
            const std::string a=argv[i];
            auto next=[&]{if(i+1>=argc)throw std::runtime_error("Missing value after "+a);return [NSString stringWithUTF8String:argv[++i]];};
            if(a=="--shader")shader=next();else if(a=="--live")live=next();else if(a=="--input")input=next();
            else if(a=="--report")report=next();else if(a=="--offscreen")offscreen=next();else if(a=="--import")import=next();
            else if(a=="--width")width=next().intValue;else if(a=="--height")height=next().intValue;else if(a=="--frames")frames=next().intValue;
            else if(a=="--duration")duration=next().doubleValue;else if(a=="--time")fixedTime=next().doubleValue;else if(a=="--scene-scale")sceneScale=next().doubleValue;
            // Another library, and keys that press themselves: "enter . . +up".
            else if(a=="--play")play=next();
            else if(a=="--keys"){for(NSString *key in [next() componentsSeparatedByString:@" "])if(key.length)script.push_back(key.UTF8String);}
            else if(a=="--language")RaceHud::german=[next() isEqual:@"de"];
            else if(a=="--light")light=lightNamed(next());
            else throw std::runtime_error("Unknown argument "+a);
        }
        if(width<64 || height<64 || width>8192 || height>8192 || frames<1 || frames>10000)throw std::runtime_error("Invalid size or number of pictures");
        if(live && !input)input=[live.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"input.json"];
        auto prepare=[=](PreviewRenderer *renderer){
            State &s=*renderer->state;s.light=light;s.fixedTime=fixedTime;s.script=script;
            if(sceneScale>0)s.sceneScale.fix(sceneScale);
        };
        if(offscreen){
            if(!live && !play)throw std::runtime_error("A picture needs a state, or a game");
            PreviewRenderer *renderer=[[PreviewRenderer alloc] initWithShader:shader report:report];
            prepare(renderer);
            if(play){renderer->state->library=play;renderer->state->game=makeGame(places,play);}
            else [renderer startLive:live input:input channel:nil];
            return drawOffscreen(renderer,offscreen,(NSUInteger)width,(NSUInteger)height,frames);
        }
        [NSApplication sharedApplication];NSApp.activationPolicy=NSApplicationActivationPolicyRegular;
        PreviewApp *app=[PreviewApp new];
        app->places=places;app->shader=shader;app->live=live;app->input=input;app->report=report;app->import=import;app->play=play;app->duration=duration;app->prepare=prepare;
        NSApp.delegate=app;[NSApp run];
        return 0;
    }catch(const std::exception &e){fprintf(stderr,"Screamer Rally: %s\n",e.what());return 1;}}
}
