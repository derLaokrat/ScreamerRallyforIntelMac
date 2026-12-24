// SPDX-License-Identifier: GPL-3.0-only
// Render private, immutable frame fixtures through the live Metal path. Each
// fixture resides in a new test output directory with absolute asset paths.
#define main includedProductionMain
#include "../Sources/NativePreview.mm"
#undef main

// Use the same mask as the comparison set. Copied instrumentation should
// never lower the error of a scene rendered with the wrong camera or model.
static NSDictionary *sceneError(const LiveFrame &frame, NSData *pixels) {
    constexpr size_t w = 640, h = 480;
    NSData *reference = [NSData dataWithContentsOfFile:frame.framePath];
    if (frame.frameWidth != w || frame.frameHeight != h ||
        reference.length != w*h*4 || pixels.length != reference.length)
        throw std::runtime_error("Unexpected comparison dimensions");
    std::vector<bool> skip(w*h, false);
    auto mask = [&](const HudRect &r, const uint8_t *layer, size_t stride) {
        for (int y = 0; y < int(r.height); ++y)
            for (int x = 0; x < int(r.width); ++x)
                if (!layer || layer[y*stride + 4*x + 3])
                    skip.at((int(r.y)+y)*w + int(r.x)+x) = true;
    };
    for (const auto &r : frame.hud) mask(r, nullptr, 0);
    for (const auto &layer : frame.hudLayers) {
        NSData *data = [NSData dataWithContentsOfFile:layer.path];
        if (data.length != layer.stride * NSUInteger(layer.rect.height))
            throw std::runtime_error("Incomplete comparison mask");
        mask(layer.rect, static_cast<const uint8_t *>(data.bytes), layer.stride);
    }
    auto a = static_cast<const uint8_t *>(reference.bytes);
    auto b = static_cast<const uint8_t *>(pixels.bytes);
    size_t count = 0, difference = 0;
    for (size_t i = 0; i < w*h; ++i) {
        if (skip[i]) continue;
        ++count;
        for (int c = 0; c < 3; ++c)
            difference += std::abs(a[4*i+c] - b[4*i+c]);
    }
    if (!count) throw std::runtime_error("Empty comparison");
    return @{@"pixels": @(count), @"mae": @(difference / (3.0 * count))};
}

static void renderCapture(PreviewRenderer *renderer, NSString *path, LiveFrame frame, bool wide) {
    State &s = *renderer->state;
    s.livePath = path;
    s.widescreen = s.extendedDistance = wide;
    NSUInteger width = wide ? 1280 : 640, height = wide ? 720 : 480;
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:width height:height mipmapped:NO];
    desc.storageMode = uploadStorage(s.device);  // Intel Macs have no shared textures
    desc.usage = MTLTextureUsageRenderTarget;
    id<MTLTexture> target = [s.device newTextureWithDescriptor:desc];
    s.race.canvas.glyphs = nil;  // no letters for another size
    double deadline = nowSeconds() + 10;
    do {
        frame.sampleAt = frame.publishedAt = frame.pose.t = nowSeconds();
        s.race.last = 0;  // no needle on its way from the picture before
        for (auto &view : s.race.views) view.laurel = view.arrival = 1;  // and wreaths that have grown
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
    if (frame.skyKind == "s1" && frame.screamerHudMode == 1 &&
        (!s.skyActive || std::abs(s.projection.cy - frame.skyCenterY * 1.2f) > .01f))
        throw std::runtime_error("Cockpit sky and native projection are misaligned");
    NSString *out = [path.stringByDeletingLastPathComponent
        stringByAppendingPathComponent:wide ? @"wide" : @"render"];
    if (target.storageMode == MTLStorageModeManaged) {
        auto copy = [[s.device newCommandQueue] commandBuffer];
        auto blit = [copy blitCommandEncoder];
        [blit synchronizeResource:target];
        [blit endEncoding];
        [copy commit];
        [copy waitUntilCompleted];
    }
    NSMutableData *pixels = [NSMutableData dataWithLength:width * height * 4];
    [target getBytes:pixels.mutableBytes bytesPerRow:width * 4
        fromRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0];
    if (![pixels writeToFile:[out stringByAppendingPathExtension:@"bgra"] atomically:YES])
        throw std::runtime_error("Could not write capture");
    if (!wide) {
        NSData *metrics = [NSJSONSerialization dataWithJSONObject:sceneError(frame, pixels)
            options:0 error:nil];
        if (![metrics writeToFile:[out stringByAppendingPathExtension:@"json"] atomically:YES])
            throw std::runtime_error("Could not write scene metrics");
    }
    savePNG(target, [out stringByAppendingPathExtension:@"png"]);
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        try {
            if (argc < 3) throw std::runtime_error("Expected World.metal and prepared fixtures");
            PreviewRenderer *renderer = nil;
            double scale = 0;
            for (int i = 2; i < argc; i++) @autoreleasepool {
                const std::string option = argv[i];
                if (option == "--hd-tracks" || option == "--hd-cars") {
                    (option == "--hd-tracks" ? hdTracksRequested : hdCarsRequested) = true;
                    continue;
                }
                if (option == "--german") {
                    RaceHud::german = true;
                    continue;
                }
                if (option == "--scene-scale") {
                    scale = std::stod(argv[++i]);
                    continue;
                }
                NSString *path = @(argv[i]);
                NSDictionary *input = jsonFile(path);
                auto frame = liveFrameFromJSON(input, path.stringByDeletingLastPathComponent);
                if (!frame.hasCamera || !frame.hudComplete || !frame.framePath)
                    throw std::runtime_error("Incomplete race fixture");
                if (!renderer)
                    renderer = [[PreviewRenderer alloc] initWithScene:@(frame.worldScene.c_str())
                        shader:@(argv[1]) replay:nil cars:@(frame.carsScene.c_str()) report:nil];
                if (scale > 0) renderer->state->sceneScale.fix(scale);
                renderCapture(renderer, path, frame, false);
                if ([input[@"test_wide"] boolValue]) renderCapture(renderer, path, frame, true);
                if (input[@"test_unseen"] && [input[@"test_unseen"] boolValue] != renderer->state->originalUnseen)
                    throw std::runtime_error("Wrong about whether the original picture is on the screen");
            }
            return 0;
        } catch (const std::exception &e) {
            fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
}
