// SPDX-License-Identifier: GPL-3.0-only
// The system's side of the race instruments: letters from CoreText, and
// everything in Metal. RaceHud.hpp decides what goes where.
#import <CoreText/CoreText.h>

static id fontFile(NSString *path) {
    NSData *data=[NSData dataWithContentsOfFile:path options:0 error:nil];
    if(!data.length || data.length>1024*1024)return nil;
    return CFBridgingRelease(CTFontManagerCreateFontDescriptorFromData((__bridge CFDataRef)data));
}

// Manrope comes with the app and has every weight in one file. A private pack
// may bring other letters, with a file for each weight that is named after it,
// like RallyLetters/700.otf. Then the nearest one is taken, or the heavier of two.
struct RaceHudLetters { int weight=0;id family=nil;CGFloat size=1; };       // how much larger they have to be than Manrope
static const RaceHudLetters *raceHudLetters(int weight) {
    static const std::vector<RaceHudLetters> all=[]{
        std::vector<RaceHudLetters> found;
        NSString *files=NSBundle.mainBundle.resourcePath,*own=[files stringByAppendingPathComponent:@"RallyLetters"];
        for(NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:own error:nil])if(id family=fontFile([own stringByAppendingPathComponent:name])){
            // The pages are laid out for Manrope, whose small letters are .54 high.
            id font=CFBridgingRelease(CTFontCreateWithFontDescriptor((__bridge CTFontDescriptorRef)family,100,nullptr));
            const CGFloat small=CTFontGetXHeight((__bridge CTFontRef)font);
            found.push_back({name.intValue,family,small>0?std::clamp<CGFloat>(54/small,.8,1.25):1});
        }
        if(found.empty())if(id family=fontFile([files stringByAppendingPathComponent:@"Fonts/Manrope.ttf"]))found.push_back({0,family,1});
        return found;
    }();
    const auto best=std::min_element(all.begin(),all.end(),[=](const RaceHudLetters &a,const RaceHudLetters &b){
        return std::pair(abs(a.weight-weight),-a.weight)<std::pair(abs(b.weight-weight),-b.weight);});
    return best==all.end()?nullptr:&*best;
}

static id raceHudFont(const RaceHud::Face &f,CGFloat size) {
    const RaceHudLetters *letters=raceHudLetters(f.weight);
    const uint32_t weightAxis=0x77676874;     // 'wght'
    NSDictionary *attributes=@{
        (__bridge id)kCTFontVariationAttribute:@{@(weightAxis):@(f.weight)},
        (__bridge id)kCTFontFeatureSettingsAttribute:@[@{(__bridge id)kCTFontOpenTypeFeatureTag:f.even?@"tnum":@"pnum",
                                                         (__bridge id)kCTFontOpenTypeFeatureValue:@1}]};
    id wanted=CFBridgingRelease(CTFontDescriptorCreateCopyWithAttributes((__bridge CTFontDescriptorRef)letters->family,(__bridge CFDictionaryRef)attributes));
    return CFBridgingRelease(CTFontCreateWithFontDescriptor((__bridge CTFontDescriptorRef)wanted,size*letters->size,nullptr));
}

// The font says how two letters stand beside each other when it sets both of them.
static float raceHudKerning(const RaceHud::Face &f,const std::string &before,const std::string &after) {
    id font=raceHudFont(f,1000);
    const auto width=[&](const std::string &part){
        NSAttributedString *text=[[NSAttributedString alloc] initWithString:@(part.c_str())
            attributes:@{(__bridge id)kCTFontAttributeName:font,(__bridge id)kCTLigatureAttributeName:@0}];
        id line=CFBridgingRelease(CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text));
        return CTLineGetTypographicBounds((__bridge CTLineRef)line,nullptr,nullptr,nullptr);
    };
    return (float)((width(before+after)-width(before)-width(after))/1000);
}

static RaceHud::Stamp raceHudStamp(const RaceHud::Face &f,const std::string &token,float scale) {
    id font=raceHudFont(f,f.size*scale);
    NSAttributedString *text=[[NSAttributedString alloc] initWithString:@(token.c_str())
        attributes:@{(__bridge id)kCTFontAttributeName:font,(__bridge id)kCTForegroundColorFromContextAttributeName:@YES}];
    id line=CFBridgingRelease(CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text));
    CTLineRef ct=(__bridge CTLineRef)line;
    RaceHud::Stamp stamp;
    stamp.advance=(float)CTLineGetTypographicBounds(ct,nullptr,nullptr,nullptr);
    const CGRect ink=CTLineGetBoundsWithOptions(ct,kCTLineBoundsUseGlyphPathBounds);
    if(CGRectIsEmpty(ink) || ink.size.width>4096 || ink.size.height>4096)return stamp;
    const int x0=(int)floor(CGRectGetMinX(ink))-1,x1=(int)ceil(CGRectGetMaxX(ink))+1;
    const int y0=(int)floor(CGRectGetMinY(ink))-1,y1=(int)ceil(CGRectGetMaxY(ink))+1;
    stamp.left=x0;stamp.top=-y1;stamp.width=x1-x0;stamp.height=y1-y0;
    stamp.coverage.assign((size_t)stamp.width*stamp.height,0);
    CGContextRef context=CGBitmapContextCreate(stamp.coverage.data(),stamp.width,stamp.height,8,stamp.width,nullptr,(CGBitmapInfo)kCGImageAlphaOnly);
    if(!context)return RaceHud::Stamp{};
    CGContextSetAllowsFontSmoothing(context,false);
    CGContextSetTextPosition(context,-x0,-y0);
    CTLineDraw(ct,context);
    CGContextRelease(context);
    return stamp;
}

// One set of letters in a texture, and shapes on their way to the screen.
struct RaceHudCanvas {
    RaceHud::Sheet sheet;
    id<MTLTexture> glyphs=nil;
    std::array<id<MTLBuffer>,4> buffers={};  // one more than frames in flight
    unsigned turn=0;
    uint64_t builds=0;
    float asked=0;double since=0;

    struct Letters { RaceHud::Sheet sheet;id<MTLTexture> glyphs=nil; };
    static Letters letters(id<MTLDevice> device,const RaceHud::Fonts &fonts,float scale) {
        if(!raceHudLetters(0))return {};
        Letters set{RaceHud::buildSheet(fonts,scale,raceHudStamp)};
        if(set.sheet.height<=0 || set.sheet.height>16384)return {};
        set.sheet.kerning=raceHudKerning;
        auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG8Unorm width:set.sheet.width height:set.sheet.height mipmapped:NO];
        d.usage=MTLTextureUsageShaderRead;d.storageMode=uploadStorage(device);
        set.glyphs=[device newTextureWithDescriptor:d];
        [set.glyphs replaceRegion:MTLRegionMake2D(0,0,set.sheet.width,set.sheet.height) mipmapLevel:0 withBytes:set.sheet.pixels.data() bytesPerRow:set.sheet.width*2];
        set.sheet.pixels=std::vector<uint8_t>();    // the texture has them now
        return set;
    }
    void install(Letters &&set) {
        if(set.glyphs){sheet=std::move(set.sheet);glyphs=set.glyphs;builds++;}
    }

    // Letters are drawn for the exact size of the picture, once. While a window
    // changes its size the old ones stretch, until it has settled for a moment.
    // The first ones are worth waiting for. All others are drawn on the side.
    struct Tray { std::mutex lock;bool full=false;Letters set; };
    std::shared_ptr<Tray> tray;
    void prepare(id<MTLDevice> device,const RaceHud::Fonts &fonts,float scale) {
        if(auto waiting=tray){
            std::lock_guard<std::mutex> guard(waiting->lock);
            if(!waiting->full)return;
            install(std::move(waiting->set));tray=nullptr;
        }
        if(scale<=0 || (glyphs && scale==sheet.scale))return;
        const double now=nowSeconds();
        if(scale!=asked){asked=scale;since=now;}
        if(!glyphs){install(letters(device,fonts,scale));return;}
        if(now-since<.25)return;
        // Again in a moment, should this one fail.
        since=now;
        auto next=tray=std::make_shared<Tray>();
        const RaceHud::Fonts *faces=&fonts;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
            auto set=letters(device,*faces,scale);
            std::lock_guard<std::mutex> guard(next->lock);
            next->set=std::move(set);next->full=true;
        }});
    }

    void draw(id<MTLRenderCommandEncoder> e,id<MTLDevice> device,id<MTLRenderPipelineState> pipeline,
              const std::vector<RaceHud::Quad> &quads,float width,float height) {
        if(quads.empty())return;
        const size_t bytes=quads.size()*sizeof(RaceHud::Quad);
        id<MTLBuffer> __strong &buffer=buffers[turn++%buffers.size()];
        if(buffer.length<bytes)buffer=[device newBufferWithLength:std::max<size_t>(bytes*2,64*1024) options:MTLResourceStorageModeShared];
        if(!buffer)return;
        memcpy(buffer.contents,quads.data(),bytes);
        const float2 size={width,height};
        [e setRenderPipelineState:pipeline];
        [e setVertexBuffer:buffer offset:0 atIndex:0];[e setVertexBytes:&size length:sizeof(size) atIndex:1];
        [e setFragmentTexture:glyphs atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6 instanceCount:quads.size()];
    }
};

struct RaceInstruments {
    RaceHudCanvas canvas;
    // One for the whole screen, or one for each half of it.
    struct View {
        double speed=0,engine=0;
        double laurel=0,arrival=0;          // how far the wreaths have grown: beside the place, and at the finish
        float leaderSeen=0,leaderX=0,leaderY=0;             // the car to look out for: how well it can be seen, and where, in pixels
    };
    std::array<View,2> views;
    double last=0;
    uint64_t parts=0;

    void prepare(id<MTLDevice> device,float width,float height,bool halves) {
        canvas.prepare(device,RaceHud::fonts(),RaceHud::unitsFor(width,height,halves));
    }

    void draw(id<MTLRenderCommandEncoder> e,id<MTLDevice> device,id<MTLRenderPipelineState> pipeline,std::vector<RaceHud::Values> values,float width,float height) {
        // The original's speedometer follows within a twentieth of a second,
        // too. The state arrives every 30 ms, the screen asks more often.
        const double now=nowSeconds(),gone=now-last,step=gone>.5?1:1-exp(-gone/.05);last=now;
        const bool halves=values.size()>1;
        // One pixel row more for the second half of an odd height, like its picture.
        const float first=halves?floorf(height*.5f):height;
        std::vector<RaceHud::Quad> quads;
        for(size_t n=0;n<std::min(values.size(),views.size());n++){
            auto &v=values[n];auto &view=views[n];
            view.speed+=(v.speed-view.speed)*step;view.engine+=(v.engine-view.engine)*step;
            // A wreath takes a moment to grow, and is lost sooner than won.
            const bool won=v.place==1 && v.cars>1;
            view.laurel=std::clamp(gone>.5?(won && view.laurel>0?1.:0.):view.laurel+gone*(won?1.25:-4),0.,1.);
            view.arrival=v.finished==1?std::min(view.arrival+std::min(gone,.05)*.9,1.):0;
            v.speed=view.speed;v.engine=view.engine;v.laurel=v.finished?view.arrival:view.laurel;
            v.leaderSeen=view.leaderSeen;v.leaderX=view.leaderX;v.leaderY=view.leaderY;
            const auto more=RaceHud::paint(v,canvas.sheet,width,n?height-first:first,n?first:0,RaceHud::unitsFor(width,height,halves));
            quads.insert(quads.end(),more.begin(),more.end());
        }
        parts=quads.size();
        canvas.draw(e,device,pipeline,quads,width,height);
    }
};
