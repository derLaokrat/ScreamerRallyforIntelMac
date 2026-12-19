// SPDX-License-Identifier: GPL-3.0-only
// Render private, immutable frame fixtures through the live Metal path. Each
// fixture resides in a new test output directory with absolute asset paths.
#define main includedProductionMain
#include "../Sources/NativePreview.mm"
#undef main

static void renderCapture(PreviewRenderer *renderer, NSString *path, LiveFrame frame, bool wide) {
    State &s = *renderer->state;
    s.livePath = path;
    s.widescreen = s.extendedDistance = wide;
    NSUInteger width = wide ? 1280 : 640, height = wide ? 720 : 480;
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:width height:height mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageRenderTarget;
    id<MTLTexture> target = [s.device newTextureWithDescriptor:desc];
    double deadline = nowSeconds() + 10;
    do {
        frame.sampleAt = frame.publishedAt = frame.pose.t = nowSeconds();
        frame.seq++;
        {
            std::lock_guard<std::mutex> guard(s.liveLock);
            s.liveFrames = {frame};
        }
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.005]];
        auto command = [renderer encodeTo:target drawable:nil];
        [command waitUntilCompleted];
        if (command.status != MTLCommandBufferStatusCompleted)
            throw std::runtime_error("Metal capture failed");
    } while (!s.liveNative && nowSeconds() < deadline);

    if (!s.liveNative || s.inputSeq || s.sessionTask || s.gpuErrors ||
        ![s.loadedWorldScene isEqual:@(frame.worldScene.c_str())] ||
        ![s.loadedCarsScene isEqual:@(frame.carsScene.c_str())])
        throw std::runtime_error("Expected the captured native scene without guest fallback");
    NSString *out = [path.stringByDeletingLastPathComponent
        stringByAppendingPathComponent:wide ? @"wide" : @"render"];
    NSMutableData *pixels = [NSMutableData dataWithLength:width * height * 4];
    [target getBytes:pixels.mutableBytes bytesPerRow:width * 4
        fromRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0];
    if (![pixels writeToFile:[out stringByAppendingPathExtension:@"bgra"] atomically:YES])
        throw std::runtime_error("Could not write capture");
    savePNG(target, [out stringByAppendingPathExtension:@"png"]);
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        try {
            if (argc < 3) throw std::runtime_error("Expected World.metal and prepared fixtures");
            PreviewRenderer *renderer = nil;
            for (int i = 2; i < argc; i++) @autoreleasepool {
                NSString *path = @(argv[i]);
                NSDictionary *input = jsonFile(path);
                auto frame = liveFrameFromJSON(input, path.stringByDeletingLastPathComponent);
                if (!frame.hasCamera || !frame.hudComplete || !frame.framePath)
                    throw std::runtime_error("Incomplete race fixture");
                if (!renderer)
                    renderer = [[PreviewRenderer alloc] initWithScene:@(frame.worldScene.c_str())
                        shader:@(argv[1]) replay:nil cars:@(frame.carsScene.c_str()) report:nil];
                renderCapture(renderer, path, frame, false);
                if ([input[@"test_wide"] boolValue]) renderCapture(renderer, path, frame, true);
            }
            return 0;
        } catch (const std::exception &e) {
            fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
}
