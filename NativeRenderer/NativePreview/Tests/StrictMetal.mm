// SPDX-License-Identifier: GPL-3.0-only
// The production app, except that a nil argument to a Metal encoder aborts and
// names the call. Apple GPUs ignore a nil depth state, for example, while AMD's
// driver reads through it and crashes. STRICT_SHOTS names a folder that
// receives a picture of the running renderer every two seconds.
#ifndef PREVIEW_SOURCE_FILE
#error Define PREVIEW_SOURCE_FILE as the absolute production NativePreview.mm path.
#endif
#define main production_main
#include PREVIEW_SOURCE_FILE
#undef main
#include <execinfo.h>
#include <objc/runtime.h>

static void refuse(SEL call) {
    fprintf(stderr,"STRICT: nil passed to %s\n",sel_getName(call));
    void *frames[32];backtrace_symbols_fd(frames,backtrace(frames,32),2);
    abort();
}
// extra: how many integer arguments follow the object.
static void guard(id encoder,const char *name,int extra) {
    Class type=object_getClass(encoder);SEL call=sel_registerName(name);
    Method method=class_getInstanceMethod(type,call);
    if(!method)throw std::runtime_error(std::string("Encoder has no ")+name);
    IMP original=method_getImplementation(method);id block=nil;
    if(extra==0)block=^(id self,id value){
        if(!value)refuse(call);
        ((void (*)(id,SEL,id))original)(self,call,value);};
    if(extra==1)block=^(id self,id value,NSUInteger index){
        if(!value)refuse(call);
        ((void (*)(id,SEL,id,NSUInteger))original)(self,call,value,index);};
    if(extra==2)block=^(id self,id value,NSUInteger offset,NSUInteger index){
        if(!value)refuse(call);
        ((void (*)(id,SEL,id,NSUInteger,NSUInteger))original)(self,call,value,offset,index);};
    class_replaceMethod(type,call,imp_implementationWithBlock(block),method_getTypeEncoding(method));
}
static void guardEncoders() {
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    if(!device)throw std::runtime_error("No Metal device available");
    fprintf(stderr,"STRICT: guarding %s\n",device.name.UTF8String);
    id<MTLCommandBuffer> commands=[[device newCommandQueue] commandBuffer];
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:4 height:4 mipmapped:NO];
    d.usage=MTLTextureUsageRenderTarget;d.storageMode=MTLStorageModePrivate;
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=[device newTextureWithDescriptor:d];
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> render=[commands renderCommandEncoderWithDescriptor:pass];
    guard(render,"setRenderPipelineState:",0);
    guard(render,"setDepthStencilState:",0);
    guard(render,"setVertexBuffer:offset:atIndex:",2);
    guard(render,"setFragmentBuffer:offset:atIndex:",2);
    guard(render,"setFragmentTexture:atIndex:",1);
    guard(render,"setFragmentSamplerState:atIndex:",1);
    [render endEncoding];
    id<MTLComputeCommandEncoder> compute=[commands computeCommandEncoder];
    guard(compute,"setComputePipelineState:",0);
    guard(compute,"setTexture:atIndex:",1);
    [compute endEncoding];[commands commit];
}
static void takePictures(NSString *folder) {
    __block int number=0;
    [NSTimer scheduledTimerWithTimeInterval:2 repeats:YES block:^(NSTimer *){
        PreviewApp *app=(PreviewApp *)NSApp.delegate;if(![app isKindOfClass:PreviewApp.class])return;
        State &s=*app.renderer->state;
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1280 height:720 mipmapped:NO];
        d.usage=MTLTextureUsageRenderTarget;d.storageMode=uploadStorage(s.device);
        id<MTLTexture> target=[s.device newTextureWithDescriptor:d];
        id<MTLCommandBuffer> commands=[app.renderer encodeTo:target drawable:nil];
        if(!commands){fprintf(stderr,"STRICT: picture %d skipped while holding\n",number++);return;}
        [commands waitUntilCompleted];
        NSString *path=[folder stringByAppendingPathComponent:[NSString stringWithFormat:@"shot-%02d-%s.png",number++,s.liveNative?"native":"original"]];
        savePNG(target,path);
        fprintf(stderr,"STRICT: %s, native %d, HD terrain %lu, HD materials %lu, HD sky %d, HD interface %d, mirror %d, cars %llu, GPU errors %llu\n",
            path.lastPathComponent.UTF8String,s.liveNative,(unsigned long)s.hdTerrainBatches,(unsigned long)s.scenery.materials,
            s.hdSkyActive,s.hdInterfaceActive,s.mirrorActive,(unsigned long long)s.visibleCars,(unsigned long long)s.gpuErrors);
    }];
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        try{guardEncoders();}catch(const std::exception &e){fprintf(stderr,"STRICT: %s\n",e.what());return 1;}
        const char *folder=getenv("STRICT_SHOTS");
        if(folder)takePictures([NSString stringWithUTF8String:folder]);
    }
    return production_main(argc,argv);
}
