// SPDX-License-Identifier: GPL-3.0-only
// The system's side of the race instruments: values from the bridge, letters
// from CoreText, and both in Metal. RaceHud.hpp decides what goes where.
#import <CoreText/CoreText.h>

// Bridge values are finite numbers or null. Anything else means that the app
// and the bridge do not belong together; then the original instruments stay.
static std::optional<RaceHud::Values> raceHudFromJSON(id value,std::string &leader) {
    if(![value isKindOfClass:NSDictionary.class])return {};
    NSDictionary *j=value;
    auto number=[](NSDictionary *from,NSString *key,double low,double high,double none)->double{
        id v=from[key];
        if(!v || v==NSNull.null)return none;
        if(![v isKindOfClass:NSNumber.class] || !std::isfinite([v doubleValue]) || [v doubleValue]<low || [v doubleValue]>high)
            throw std::runtime_error("Invalid race instrument value");
        return [v doubleValue];
    };
    RaceHud::Values v;
    v.lap=(int)number(j,@"lap",1,99,1);v.laps=(int)number(j,@"laps",1,99,1);
    v.cars=(int)number(j,@"cars",1,8,1);v.place=(int)number(j,@"place",1,8,0);
    v.gear=(int)number(j,@"gear",-1,9,0);
    v.lapTime=number(j,@"lap_time",0,1e6,0);v.totalTime=number(j,@"total_time",0,1e6,0);
    v.bestLap=number(j,@"best_lap",0,1e6,0);v.bestTotal=number(j,@"best_total",0,1e6,0);
    v.speed=number(j,@"speed_kmh",0,1e5,0);v.engine=number(j,@"engine",0,1,0);
    auto list=[&](NSString *key)->NSArray *{
        id items=j[key];
        if(!items || items==NSNull.null)return @[];
        if(![items isKindOfClass:NSArray.class] || [items count]>8)throw std::runtime_error("Invalid race instrument list");
        for(id item in items)if(![item isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid race instrument list");
        return items;
    };
    for(NSDictionary *car in list(@"course"))v.course.push_back({number(car,@"share",0,1,0),(bool)[car[@"own"] boolValue],(int)number(car,@"player",0,2,0)});
    for(NSDictionary *part in list(@"sectors"))v.sectors.push_back({number(part,@"time",0,1e6,0),number(part,@"best",0,1e6,0)});
    if([j[@"leader"] isKindOfClass:NSString.class] && [j[@"leader"] length]<=128)leader=[j[@"leader"] UTF8String];
    if([j[@"camera"] isKindOfClass:NSString.class] && [j[@"camera"] length]<=16)v.camera=[j[@"camera"] UTF8String];
    v.instruments=![j[@"instruments"] isEqual:@NO];
    v.player=(int)number(j,@"player",1,2,0);v.finished=(int)number(j,@"finished",1,8,0);
    if([j[@"name"] isKindOfClass:NSString.class] && [j[@"name"] length]<=16)v.name=[j[@"name"] UTF8String];
    NSDictionary *messages=j[@"messages"];
    if([messages isKindOfClass:NSDictionary.class]){
        v.countdown=(int)number(messages,@"countdown",0,3,-1);
        v.turn=(int)number(messages,@"turn",0,4,RaceHud::NoTurn);
        v.gapShown=[messages[@"gap"] isKindOfClass:NSNumber.class];
        v.gap=number(messages,@"gap",-1e6,1e6,0);
        v.newBestLap=[messages[@"new_best_lap"] isEqual:@YES];
        v.wrongWay=[messages[@"wrong_way"] isEqual:@YES];
    }
    return v;
}

// Manrope comes with the app. Without it the original instruments stay.
static id raceHudFont() {
    static id font=[]()->id{
        NSString *path=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Fonts/Manrope.ttf"];
        NSData *data=[NSData dataWithContentsOfFile:path options:0 error:nil];
        if(!data.length || data.length>1024*1024)return nil;
        return CFBridgingRelease(CTFontManagerCreateFontDescriptorFromData((__bridge CFDataRef)data));
    }();
    return font;
}

static RaceHud::Stamp raceHudStamp(id family,const RaceHud::Face &f,const std::string &token,float scale) {
    const uint32_t weightAxis=0x77676874;     // 'wght'
    NSDictionary *attributes=@{
        (__bridge id)kCTFontVariationAttribute:@{@(weightAxis):@(f.weight)},
        (__bridge id)kCTFontFeatureSettingsAttribute:@[@{(__bridge id)kCTFontOpenTypeFeatureTag:f.even?@"tnum":@"pnum",
                                                         (__bridge id)kCTFontOpenTypeFeatureValue:@1}]};
    id wanted=CFBridgingRelease(CTFontDescriptorCreateCopyWithAttributes((__bridge CTFontDescriptorRef)family,(__bridge CFDictionaryRef)attributes));
    id font=CFBridgingRelease(CTFontCreateWithFontDescriptor((__bridge CTFontDescriptorRef)wanted,f.size*scale,nullptr));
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
        id family=raceHudFont();
        if(!family)return {};
        Letters set{RaceHud::buildSheet(fonts,scale,[&](const RaceHud::Face &face,const std::string &token,float at){return raceHudStamp(family,face,token,at);})};
        if(set.sheet.height<=0 || set.sheet.height>16384)return {};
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
    bool wanted=true;                       // the choice in the menu
    id<MTLRenderPipelineState> pipeline=nil;
    RaceHudCanvas canvas;
    // One for the whole screen, or one for each half of it.
    struct View {
        double speed=0,engine=0;
        double laurel=0,arrival=0;          // how far the wreaths have grown: beside the place, and at the finish
        bool leaderSeen=false;float leaderX=0,leaderY=0;    // the car to look out for, in pixels
    };
    std::array<View,2> views;
    double last=0;
    uint64_t parts=0;

    bool ready()const{return wanted && pipeline && canvas.glyphs;}
    void prepare(id<MTLDevice> device,float width,float height,bool halves) {
        if(wanted && pipeline)canvas.prepare(device,RaceHud::fonts(),RaceHud::unitsFor(width,height,halves));
    }

    void draw(id<MTLRenderCommandEncoder> e,id<MTLDevice> device,std::vector<RaceHud::Values> values,float width,float height) {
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
