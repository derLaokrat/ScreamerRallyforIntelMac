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
#include "PanelEdges.hpp"
// Both sides use the same line parameter in body space. Preserve the exact
// original UVs and alpha mask, including the rolling and damage sequences.
static void joinPanels(NSDictionary *edges,NSDictionary *jobs,NSDictionary *inputs,NSString *out) {
    NSMutableDictionary *original=[NSMutableDictionary dictionary], *corrected=[NSMutableDictionary dictionary];
    auto path=[&](NSString *key){return [out stringByAppendingPathComponent:[key stringByAppendingPathExtension:@"rgba"]];};
    auto read=[&](NSString *key,bool after){
        if(!original[key])original[key]=[NSData dataWithContentsOfFile:path(key)];
        NSData *data=after && corrected[key]?corrected[key]:original[key];
        NSArray *info=inputs[key];
        int w=[info[1] intValue]*8,h=[info[2] intValue]*8;
        check(data && data.length==size_t(w*h)*4,key);
        return panel::Map{(const uint8_t *)data.bytes,w,h};
    };
    auto segment=[](panel::Map map,NSArray *row,int k){
        return panel::Segment{map.texel([row[k] floatValue],[row[k+1] floatValue]),
                              map.texel([row[k+2] floatValue],[row[k+3] floatValue])};
    };
    panel::Stats before,after;
    for(NSString *key in edges)@autoreleasepool{
        NSString *ref=jobs[key][@"reference"];
        auto current=read(key,false),intact=read(ref,false);
        std::vector<panel::Correction> patch(current.w*current.h);
        for(NSArray *row in edges[key]){
            auto other=read(row[0],false);
            auto a=segment(current,row,1),b=segment(other,row,5);
            if([ref isEqual:key])panel::compare(current,a,other,b,before);
            panel::match(current,intact,a,other,b,patch);
        }
        NSMutableData *result=[original[key] mutableCopy];
        auto bytes=(uint8_t *)result.mutableBytes;
        for(size_t i=0;i<patch.size();i++)if(patch[i].weight>0)
            memcpy(bytes+4*i,patch[i].rgb,3);
        corrected[key]=result;
    }
    for(NSString *key in edges){
        check([corrected[key] writeToFile:path(key) atomically:YES],key);
        if(![jobs[key][@"reference"] isEqual:key])continue;
        auto current=read(key,true);
        for(NSArray *row in edges[key]){
            auto other=read(row[0],true);
            panel::compare(current,segment(current,row,1),other,segment(other,row,5),after);
        }
    }
    printf("Opaque intact edge samples %zu, mean absolute channel gap %.2f -> %.2f / 255\n",
           before.samples,before.mean(),after.mean());
}
int main(int argc,const char **argv){@autoreleasepool{
    check(argc==7,@"Usage: Pack <input table> <kit> <destination> <layout> <shader> <edges>");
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
    joinPanels(readJSON(@(argv[6])),layout,table,out);
    printf("Compiled %lu car materials\n",(unsigned long)layout.count);
}}
