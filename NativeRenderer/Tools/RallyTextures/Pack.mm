// SPDX-License-Identifier: GPL-3.0-only
#import <Foundation/Foundation.h>
#import <MetalKit/MetalKit.h>
#include <simd/simd.h>
struct Region { simd_float4 rect; uint32_t mode,flip,variant; };
static void check(bool ok, NSString *message) {
    if(!ok) {fprintf(stderr,"%s\n",message.UTF8String);exit(1);}
}
static NSDictionary *readJSON(NSString *file) {
    NSData *data=[NSData dataWithContentsOfFile:file];check(data!=nil,file);
    id value=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    check([value isKindOfClass:NSDictionary.class],file);return value;
}
int main(int argc,const char **argv){@autoreleasepool{
    check(argc==6,@"Usage: Pack <input table> <kit> <destination> <layout> <shader>");
    NSString *kit=@(argv[2]), *out=@(argv[3]);
    NSDictionary *table=readJSON(@(argv[1])),*layout=readJSON(@(argv[4]));
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    check(device!=nil,@"Metal is unavailable");
    auto queue=[device newCommandQueue];
    NSError *err=nil;
    auto source=[NSString stringWithContentsOfFile:@(argv[5]) encoding:NSUTF8StringEncoding error:&err];
    auto lib=[device newLibraryWithSource:source options:nil error:&err];
    check(lib!=nil,err.localizedDescription);
    auto pipeline=[device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"bake"] error:&err];
    check(pipeline!=nil,err.localizedDescription);
    auto loader=[[MTKTextureLoader alloc] initWithDevice:device];
    NSMutableDictionary<NSString*,id<MTLTexture>> *loaded=[NSMutableDictionary dictionary];
    auto load=[&](NSString *path, NSUInteger w,NSUInteger h)->id<MTLTexture>{
        if(loaded[path])return loaded[path];
        id<MTLTexture> tex;
        if([path.pathExtension isEqual:@"rgba"]){
            auto data=[NSData dataWithContentsOfFile:path];
            check(data.length==w*h*4,path);
            auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
            d.storageMode=MTLStorageModeShared;
            tex=[device newTextureWithDescriptor:d];
            [tex replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:data.bytes bytesPerRow:w*4];
        } else {
            tex=[loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:path] options:@{MTKTextureLoaderOptionSRGB:@NO,MTKTextureLoaderOptionGenerateMipmaps:@YES} error:&err];
        }
        check(tex!=nil,path);
        if(w)check(tex.width==w&&tex.height==h,path);
        loaded[path]=tex;return tex;
    };
    NSArray *modes=@[@"normal",@"lit",@"damage",@"hatch",@"wheel",@"spin",@"trim",@"underside",@"frontStrip",@"redStrip",@"environment",@"glass"];
    auto impact=load([kit stringByAppendingPathComponent:@"Art/impact.png"],0,0);
    for(NSString *key in layout)@autoreleasepool{
        NSDictionary *spec=layout[key];NSArray *rect=spec[@"rect"],*input=table[key];
        check(input!=nil,key);
        NSUInteger w=[input[1] unsignedIntegerValue],h=[input[2] unsignedIntegerValue];
        auto original=load(input[0],w,h), neutral=load(table[spec[@"reference"]][0],w,h);
        NSString *name=spec[@"art"];
        auto paint=name.length ? load([kit stringByAppendingPathComponent:[NSString stringWithFormat:@"Art/%@.png",name]],0,0):original;
        NSUInteger mode=[modes indexOfObject:[name isEqual:@"underside"]?name:spec[@"mode"]];
        check(mode!=NSNotFound,key);
        Region r={{[rect[0] floatValue],[rect[1] floatValue],[rect[2] floatValue],[rect[3] floatValue]},uint32_t(mode),[spec[@"flip"] unsignedIntValue],[spec[@"variant"] unsignedIntValue]};
        w*=8;h*=8;
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
        desc.storageMode=MTLStorageModeShared;desc.usage=MTLTextureUsageShaderWrite;
        auto texture=[device newTextureWithDescriptor:desc];check(texture!=nil,key);
        auto command=[queue commandBuffer];
        auto enc=[command computeCommandEncoder];
        [enc setComputePipelineState:pipeline];
        [enc setTexture:original atIndex:0];[enc setTexture:neutral atIndex:1];
        [enc setTexture:paint atIndex:2];[enc setTexture:texture atIndex:3];
        [enc setTexture:impact atIndex:4];
        [enc setBytes:&r length:sizeof(r) atIndex:0];
        [enc dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        [enc endEncoding];[command commit];[command waitUntilCompleted];
        check(command.status==MTLCommandBufferStatusCompleted,command.error.localizedDescription);
        auto data=[NSMutableData dataWithLength:w*h*4];
        [texture getBytes:data.mutableBytes bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        check([data writeToFile:[out stringByAppendingPathComponent:[key stringByAppendingPathExtension:@"rgba"]] atomically:YES],key);
    }
    printf("Compiled %lu car materials\n",(unsigned long)layout.count);
}}
