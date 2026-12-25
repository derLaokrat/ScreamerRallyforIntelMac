// SPDX-License-Identifier: GPL-3.0-only
// From the moments of the game to the pictures on the screen. There is one
// renderer for the whole run. It draws a page of the menus, a race, or both.

struct State {
    id<MTLDevice> device=nil;id<MTLCommandQueue> queue=nil;
    Pipelines pipes;
    id<MTLTexture> white=nil,view=nil,depth=nil,reflections=nil,letterbox=nil;
    Shelf shelf;Turntable table;
    RaceInstruments race;MenuPages pages;
    // ---- the game
    std::unique_ptr<rally::Game> game;uint64_t gameFrames=0;        // none for the pictures of a test
    GameSound *sound=nil;NSString *library=nil;
    // ---- the original, for the modes that the game does not have yet
    bool original=false,leaving=false,entered=false;int wanted=-1;double pressedAt=0;       // the mode that its menu has to be led to
    NSString *livePath=nil,*inputPath=nil,*session=nil;             // state and input as files, and whose keys are down
    NSTask *sessionTask=nil;NSFileHandle *sessionLog=nil;NSString *startupError=nil;
    dispatch_source_t livePoller=nil,inputHeartbeat=nil;
    LiveChannel *channel=nil;                                       // to the bridge; the files are the second choice
    NSData *lastLiveData=nil;                                       // owned by the serial poller
    dispatch_queue_t files=nil;                                     // writes them, so that nobody has to wait for a disk
    std::mutex liveLock;                                            // for all until the next line
    std::deque<LiveFrame> liveFrames;
    Playback::Line timeLine;Playback::Clock playback;
    double placedAt=0,place=0,clockOffset=0;bool clockKnown=false;
    uint64_t liveStates=0,parseErrors=0,raceSteps=0,lateSteps=0;double steppedAt=0,longestStep=0;std::string parseProblem;
    // ---- keys
    NSMutableSet<NSString *> *pressedKeys=[NSMutableSet set];
    NSMutableDictionary<NSNumber *,NSString *> *pressedCodes=[NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *,NSNumber *> *pressCounts=[NSMutableDictionary dictionary];
    uint64_t inputSeq=0;double inputFiled=0;
    bool sessionStopping=false,inputFocused=false;
    // ---- what is on the screen
    enum class Showing { Nothing,Page,Stage,Flight,Race } showing=Showing::Nothing;
    std::string shownRace,paintedRace;int paintedPictures=0;        // the bridge lets a race begin once it is painted
    int shownCamera=-1,shownCuts=0;double presentAt=0,flight=0,flightAt=0;int flightTrack=-1;
    int stageCar=-1;double stageSince=0;
    std::array<LookResult,2> looks;                                 // the main one, and the mirror or player two
    bool mirrorShown=false,splitShown=false;double shownScale=1;
    std::optional<Conditions::Light> light;                         // another one than that of the race
    SceneScale sceneScale;
    NSUInteger width=0,height=0;bool fullScreen=false;double fixedTime=-1;
    std::deque<std::string> script;std::string scriptKey;double scriptAt=0,steadyTime=-1;       // keys that a test presses, and a clock of its own
    // ---- figures
    std::mutex metricsLock;
    FrameMetrics::Samples gpuMs,encodeMs,drawableWaitMs,intervals;
    FrameMetrics::Clock callbacks,targets;FrameMetrics::Presentations presented;FrameMetrics::Hitches hitches;
    uint64_t frames=0,racePictures=0,waitingPictures=0,gpuErrors=0,gpuErrorsInARow=0,staleDrawables=0;double callbackGap=0,lastPresent=0,lastReport=0;
    NSString *lastGpuError=nil,*reportPath=nil,*displayScheduler=@"MTKView-60";int frameLatency=0;
    bool racing=false;std::atomic<bool> foreground{false};std::atomic<uint64_t> foregroundGeneration{0};uint64_t presentGeneration=UINT64_MAX;
    dispatch_semaphore_t inFlight=dispatch_semaphore_create(3);

    // Whether the last picture had everything that its state asked for.
    bool complete=false;
    bool settled()const {return complete && showing!=Showing::Nothing;}
};

static double percentile(std::vector<double> v,double fraction) {
    if(v.empty())return 0;
    std::sort(v.begin(),v.end());
    return v[(size_t)std::floor((double)(v.size()-1)*fraction)];
}

// A camera of the app itself looks along a direction, with its own upright.
static simd::float3x3 lookingAlong(float3 forward) {
    const float3 f=simd_normalize(forward),right=simd_normalize(simd_cross(f,(float3){0,1,0})),up=simd_cross(right,f);
    return simd_transpose((simd::float3x3){right,up,-f});
}
// The car of a menu stands right of the middle, and higher where the page needs
// the bottom of the screen. The lens is longer than in a race, which makes the
// car look like a photograph.
static ViewCamera stageCamera(bool low) {
    constexpr float distance=2450,height=560,target=130,focus=1.36f*480;
    ViewCamera camera;camera.valid=true;camera.eye={0,height,distance};
    camera.rotation=lookingAlong((float3){0,target-height,-distance});
    camera.projection={640,480,focus,focus,320+(.63f-.5f)*480*16/9,(low?.535f:.585f)*480,128};
    return camera;
}
// Along the road at the speed of a helicopter, a little above the roofs of the cars.
static ViewCamera flightCamera(const Course &course,double at) {
    const auto &line=course.line;const size_t count=line.size();
    const float step=std::max(simd_distance(line[0],line[1]),1.f);
    // The mean over some twenty metres before and behind takes out every little bend.
    auto along=[&](double place){
        float3 sum={0,0,0};
        for(int n=-4;n<=4;n++){
            double p=std::fmod(place+n*1300/step,(double)count);if(p<0)p+=(double)count;
            const size_t i=(size_t)p;sum+=simd_mix(line[i],line[(i+1)%count],(float)(p-(double)i));
        }
        return sum/9;
    };
    const float3 eye=along(at)+(float3){0,560,0},target=along(at+3400/step)+(float3){0,240,0};
    ViewCamera camera;camera.valid=true;camera.eye=eye;camera.rotation=lookingAlong(target-eye);
    camera.projection={640,480,270,324,320,232,60};
    return camera;
}
static std::vector<std::array<float,2>> mapOf(const Course &course) {
    std::vector<std::array<float,2>> way;
    const auto &line=course.line;
    if(line.size()<3)return way;
    float3 low=line[0],high=line[0];
    for(auto p:line){low=simd_min(low,p);high=simd_max(high,p);}
    const float size=std::max({high.x-low.x,high.z-low.z,1.f});
    const size_t points=std::min<size_t>(line.size(),96);
    // Seen from above, with the left side of the game on the left.
    for(size_t n=0;n<points;n++){
        const auto &p=line[n*line.size()/points];
        way.push_back({.5f-(p.x-.5f*(low.x+high.x))/size,.5f+(p.z-.5f*(low.z+high.z))/size});
    }
    return way;
}

@interface PreviewRenderer : NSObject<MTKViewDelegate> {
    @public std::unique_ptr<State> state;
}
- (instancetype)initWithShader:(NSString *)shader report:(NSString *)report;
- (void)startLive:(NSString *)path input:(NSString *)input channel:(LiveChannel *)channel;
- (void)endLive;
- (void)takeState:(NSDictionary *)j;
- (void)keep:(LiveFrame)frame;
- (void)askGame:(double)shown;
- (void)leadOriginal:(LiveFrame &)frame;
@property(nonatomic,copy)void (^asked)(rally::Game::Request);       // what the game cannot do itself
- (void)publishInput;
- (void)letGo;
- (void)releaseInput;
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down;
- (void)stopSession;
- (void)setForeground:(BOOL)active;
- (id<MTLCommandBuffer>)encodeTo:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable;
- (void)renderDrawable:(id<CAMetalDrawable>)drawable inView:(MTKView *)view callbackAt:(double)begin drawableWait:(double)wait;
- (NSDictionary *)metrics;
- (void)writeMetrics:(NSDictionary *)metrics;
@end

@implementation PreviewRenderer
- (instancetype)initWithShader:(NSString *)shader report:(NSString *)report {
    self=[super init];if(!self)return nil;
    state=std::make_unique<State>();State &s=*state;
    s.reportPath=report;
    s.files=dispatch_queue_create("local.screamer.files",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    s.device=graphicsCard();
    if(!s.device)throw std::runtime_error("No Metal device available");
    s.queue=[s.device newCommandQueue];
    NSError *error=nil;NSString *source=[NSString stringWithContentsOfFile:shader encoding:NSUTF8StringEncoding error:&error];
    MTLCompileOptions *options=[MTLCompileOptions new];options.preserveInvariance=YES;
    id<MTLLibrary> library=source?[s.device newLibraryWithSource:source options:options error:&error]:nil;
    if(!library)throw std::runtime_error([[NSString stringWithFormat:@"The shaders do not compile: %@",error.localizedDescription] UTF8String]);
    s.pipes=makePipelines(library);
    s.shelf.queue=s.queue;s.shelf.shaders=library;
    s.table=turntable(s.device);
    const uint32_t white=0xffffffff;
    s.white=plainPicture([NSData dataWithBytes:&white length:4],1,1,false,s.device);
    return self;
}

// ---- messages --------------------------------------------------------------
static dispatch_queue_t messageQueue() {
    return dispatch_queue_create("local.screamer.messages",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INITIATED,0));
}
- (void)startLive:(NSString *)path input:(NSString *)input channel:(LiveChannel *)channel {
    State &s=*state;s.livePath=path;s.inputPath=input;s.channel=channel;s.lastLiveData=nil;s.sessionStopping=false;
    __weak PreviewRenderer *weakSelf=self;
    dispatch_queue_t queue=channel?channel.queue:messageQueue();
    s.livePoller=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,queue);
    dispatch_source_set_timer(s.livePoller,DISPATCH_TIME_NOW,10*NSEC_PER_MSEC,2*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(s.livePoller,^{@autoreleasepool{[weakSelf pollLive];}});
    dispatch_resume(s.livePoller);
    channel.received=^(NSData *message){
        id j=[NSJSONSerialization JSONObjectWithData:message options:0 error:nil];
        if([j isKindOfClass:NSDictionary.class])[weakSelf takeState:j];
    };
    s.inputHeartbeat=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    dispatch_source_set_timer(s.inputHeartbeat,DISPATCH_TIME_NOW,100*NSEC_PER_MSEC,10*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(s.inputHeartbeat,^{[weakSelf publishInput];});
    dispatch_resume(s.inputHeartbeat);
}
- (void)pollLive {
    // Everything comes through the socket once the bridge has found it.
    State &s=*state;if(s.channel.connected)return;
    NSData *data=[NSData dataWithContentsOfFile:s.livePath options:0 error:nil];
    if(!data.length || data.length>16*1024*1024 || [data isEqualToData:s.lastLiveData])return;
    s.lastLiveData=data;
    id j=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    if([j isKindOfClass:NSDictionary.class])[self takeState:j];
}
- (void)takeState:(NSDictionary *)j {
    State &s=*state;
    try{
        LiveFrame frame=liveFrameFromJSON(j);
        std::lock_guard<std::mutex> guard(s.liveLock);
        auto &all=s.liveFrames;
        if(!all.empty() && all.back().epoch==frame.epoch && all.back().seq>=frame.seq)return;
        if(all.empty() || all.back().epoch!=frame.epoch){all.clear();s.clockKnown=false;}
        if(!s.clockKnown){const double difference=nowSeconds()-frame.publishedAt;s.clockOffset=fabs(difference)<5?0:difference;s.clockKnown=true;}
        // The same step can come several times, with something else that is new.
        if(frame.sampleAt!=s.placedAt){
            const double arrived=nowSeconds(),since=arrived-s.steppedAt;
            s.place=s.timeLine.place(frame.race.empty()?-1:frame.pose.gameClock,frame.sampleAt);
            s.playback.step(s.place,arrived);
            s.placedAt=frame.sampleAt;s.steppedAt=arrived;
            if(!frame.race.empty() && frame.pose.gameClock>0 && !frame.menu && since<.5){
                s.raceSteps++;s.lateSteps+=since>.045;s.longestStep=std::max(s.longestStep,since);
            }
        }
        frame.pose.t=s.place;
        [self keep:std::move(frame)];
        s.liveStates++;
    }catch(const std::exception &error){
        std::lock_guard<std::mutex> guard(s.liveLock);
        if(s.parseProblem!=error.what())fprintf(stderr,"Not understood: %s\n",error.what());
        s.parseErrors++;s.parseProblem=error.what();
    }
}

// With the lock held. The last few moments stay, to draw what lies between them.
- (void)keep:(LiveFrame)frame {
    auto &all=state->liveFrames;
    if(!all.empty()){
        // Never blend one camera into another, or a race into the next.
        const auto &last=all.back();
        if(frame.epoch!=last.epoch || frame.race!=last.race || frame.hidden!=last.hidden || frame.rearHidden!=last.rearHidden || frame.cuts!=last.cuts ||
           frame.cameraMode!=last.cameraMode || frame.rearMode!=last.rearMode || frame.split!=last.split)all.clear();
        else if(frame.pose.t<=last.pose.t){frame.pose.t=last.pose.t;all.pop_back();}      // the same step, with something else that is new
        else learnWheelRates(last.pose,frame.pose);
    }
    all.push_back(std::move(frame));
    while(all.size()>8)all.pop_front();
}
// The game goes on until the moment at which this picture will be seen. It is
// there on time, whatever the display does, and one step always lies ahead.
- (void)askGame:(double)shown {
    State &s=*state;
    if(!s.game || s.original)return;
    if(!s.script.empty() && shown-s.scriptAt>.2){
        s.scriptAt=shown;
        if(!s.scriptKey.empty()){s.game->key(s.scriptKey,false);s.scriptKey.clear();}
        else {
            // One key after another. Those with a plus stay down, and a dot waits.
            std::string key=s.script.front();s.script.pop_front();
            const bool stays=key.size()>1 && key[0]=='+';if(stays)key.erase(0,1);
            if(key!="."){s.game->key(key,true);if(!stays)s.scriptKey=key;}
        }
    }
    if(const int race=raceNumber(s.paintedRace))s.game->on_screen(race);
    s.game->advance(shown);
    for(const auto &picture:s.game->take_pictures()){
        LiveFrame frame=frameOf(picture,s.library,++s.gameFrames);
        std::lock_guard<std::mutex> guard(s.liveLock);
        [self keep:std::move(frame)];
    }
    [s.sound play:s.game->music()];
    const auto request=s.game->take_request();
    if(request.what!=rally::Game::Request::None && self.asked)self.asked(request);
}
// The original has a main menu of its own. On the way in it is led through it to
// the mode that was chosen here, and as soon as it is back there, it is over.
- (void)leadOriginal:(LiveFrame &)frame {
    State &s=*state;const double now=nowSeconds();
    const std::string screen=frame.menu?frame.menu->screen:"";
    if(s.wanted<0){if(screen=="main")[self leaveOriginal];return;}
    if(!screen.empty() && screen!="main" && screen!="loading"){s.wanted=-1;return;}
    // It takes its time to open a page. A second enter would already choose something there.
    if(screen=="main" && !s.leaving && now-s.pressedAt>(s.entered?3:.35)){
        const int off=s.wanted-frame.menu->selected;
        s.pressedAt=now;s.entered=!off;
        NSString *key=off>0?@"right":off<0?@"left":@"enter";
        [self press:key code:0xffff down:YES];
        __weak PreviewRenderer *weakSelf=self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,80*NSEC_PER_MSEC),dispatch_get_main_queue(),^{[weakSelf press:key code:0xffff down:NO];});
    }
    static const char *names[]={"Arcade","Championship","Time attack","Two players"};
    MenuHud::Values page;page.screen="loading";page.title=rally::say(names[std::clamp(s.wanted,0,3)]);page.over=rally::say("Loading");
    if(frame.menu)page.track=frame.menu->track;
    page.night=true;frame.menu=page;
}
- (void)leaveOriginal {
    State &s=*state;
    if(!s.leaving){s.leaving=true;[s.sessionTask terminate];}
}

// ---- keys, and what the bridge has to know -----------------------------------
- (void)publishInput {
    State &s=*state;if(!s.inputPath || !s.session.length)return;
    NSDictionary *j=@{@"schema":@"screamer-rally-input/1",@"epoch":s.session,@"seq":@(++s.inputSeq),
        @"published_monotonic_ns":@((uint64_t)(nowSeconds()*1e9)),@"focused":@(s.inputFocused),
        @"painted":@(s.paintedRace.c_str()),@"language":RaceHud::german?@"de":@"en",
        @"pressed_keys":s.inputFocused?[s.pressedKeys.allObjects sortedArrayUsingSelector:@selector(compare:)]:@[],@"press_counts":[s.pressCounts copy]};
    NSData *data=[NSJSONSerialization dataWithJSONObject:j options:0 error:nil];
    if(!data)return;
    // A disk can take its time. Neither a key nor a picture waits for it.
    const bool sent=s.channel.connected;const double now=nowSeconds();
    if(sent)[s.channel send:data];
    if(sent && now-s.inputFiled<1 && !s.sessionStopping)return;
    s.inputFiled=now;
    NSString *path=s.inputPath;
    dispatch_async(s.files,^{[data writeToFile:path options:NSDataWritingAtomic error:nil];});
}
// Nothing is held any more.
- (void)letGo {
    State &s=*state;[s.pressedKeys removeAllObjects];[s.pressedCodes removeAllObjects];
    if(s.game && !s.original)s.game->let_go();else [self publishInput];
}
// The window has lost the keyboard.
- (void)releaseInput {state->inputFocused=false;[self letGo];}
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down {
    // On the way to a page of the original nobody else presses its keys. Escape leads back.
    if(down && state->original && state->wanted>=0){if([key isEqual:@"escape"])[self leaveOriginal];}
    else [self press:key code:code down:down];
}
- (void)press:(NSString *)key code:(unsigned short)code down:(BOOL)down {
    State &s=*state;if(!key.length)return;
    NSNumber *number=@(code);
    if(down){
        if(s.pressedCodes[number])return;
        s.pressedCodes[number]=key;[s.pressedKeys addObject:key];s.pressCounts[key]=@([s.pressCounts[key] unsignedLongLongValue]+1);
    }else{
        NSString *known=s.pressedCodes[number];if(!known)return;
        [s.pressedCodes removeObjectForKey:number];
        if(![s.pressedCodes.allValues containsObject:known])[s.pressedKeys removeObject:known];
        key=known;
    }
    if(s.game && !s.original)s.game->key(key.UTF8String,down);else [self publishInput];
}
- (void)stopSession {
    State &s=*state;s.sessionStopping=true;[self releaseInput];
    [s.sound run:NO];
    [self endLive];
    if(s.files)dispatch_sync(s.files,^{});
    // A drive that is not over counts as far as it has come.
    [s.sound close];s.sound=nil;s.game=nullptr;
}
// No more messages from the bridge.
- (void)endLive {
    State &s=*state;
    if(s.inputHeartbeat){dispatch_source_cancel(s.inputHeartbeat);s.inputHeartbeat=nil;}
    if(s.livePoller){dispatch_source_cancel(s.livePoller);s.livePoller=nil;}
    [s.channel close];s.channel=nil;
    if(s.sessionTask.running)[s.sessionTask terminate];
    if(s.sessionLog){[s.sessionLog closeFile];s.sessionLog=nil;}
    s.sessionTask=nil;s.inputPath=s.livePath=nil;s.paintedRace.clear();
}
- (void)setForeground:(BOOL)active {
    if(state->foreground.exchange(active)!=bool(active))state->foregroundGeneration.fetch_add(1);
}

// ---- one picture -----------------------------------------------------------
- (void)prepareTextures:(id<MTLTexture>)target {
    State &s=*state;
    if(s.view.width==target.width && s.view.height==target.height)return;
    auto texture=[&](MTLPixelFormat format,NSUInteger width,NSUInteger height,MTLTextureUsage usage){
        auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
        d.storageMode=MTLStorageModePrivate;d.usage=usage;
        id<MTLTexture> made=[s.device newTextureWithDescriptor:d];
        if(!made)throw std::runtime_error("No memory left for the picture");
        return made;
    };
    s.view=nil;s.depth=nil;s.reflections=nil;
    s.view=texture(colorFormat,target.width,target.height,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead);
    s.depth=texture(depthFormat,target.width,target.height,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead);
    s.reflections=texture(MTLPixelFormatRGBA16Float,(target.width+1)/2,(target.height+1)/2,MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite);
}
// The painting behind a page. The last one stays until the next is ready.
- (void)requestPainting:(int)track night:(bool)night {
    State &s=*state;
    NSString *name=[NSString stringWithFormat:@"%d/%d",track,night];
    if([s.pages.wanted isEqual:name])return;
    s.pages.wanted=name;
    id<MTLDevice> device=s.device;__weak PreviewRenderer *weakSelf=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
        id<MTLTexture> art=rallyArt(skyArt(track,night).file,[[MTKTextureLoader alloc] initWithDevice:device]);
        dispatch_async(dispatch_get_main_queue(),^{
            PreviewRenderer *r=weakSelf;
            if(r && art && [r->state->pages.wanted isEqual:name])r->state->pages.show(art,MenuPages::painting(track,night,art));
        });
    }});
}
- (id<MTLCommandBuffer>)encodeTo:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable {
    State &s=*state;
    dispatch_semaphore_wait(s.inFlight,DISPATCH_TIME_FOREVER);
    const double began=nowSeconds();
    [self prepareTextures:target];
    const float width=target.width,height=target.height;

    // ---- the newest state of the game, and the last few steps of its race
    const double shown=s.steadyTime>=0?s.steadyTime:std::max(s.presentAt,began);
    [self askGame:shown];
    const bool here=s.game && !s.original;
    LiveFrame frame;std::vector<CameraSample> samples;double playAt=0,age=0;bool waiting=false;
    {
        std::lock_guard<std::mutex> guard(s.liveLock);
        if(!s.liveFrames.empty()){
            frame=s.liveFrames.back();
            if(here)playAt=shown;
            else{
                age=std::max(0.,nowSeconds()-s.clockOffset-frame.publishedAt);
                playAt=s.playback.show(began,shown);
                waiting=s.playback.waits();
            }
            if(!frame.race.empty())for(const auto &f:s.liveFrames)samples.push_back(f.pose);
        }
    }
    if(s.original)[self leadOriginal:frame];
    NSString *session=@(frame.epoch.c_str());
    if(session.length && ![session isEqual:s.session]){[self letGo];s.session=session;[s.pressCounts removeAllObjects];[self publishInput];}
    if(age>.75 && s.pressedKeys.count)[self letGo];

    // ---- what is there to draw it with
    const bool racing=!frame.race.empty();
    using Conditions::Light;
    Light light=racing?s.light.value_or(frame.light):frame.night?Light::Night:Light::Day;
    if(light==Light::Night && frame.track==6)light=Light::Day;       // the hall has its lamps on
    const bool night=light==Light::Night;
    s.shelf.root=frame.library;s.shelf.want(frame.track,night);
    const auto course=frame.track<0?nullptr:s.shelf.course(frame.track);
    bool complete=racing && course;
    if(complete)for(const auto &[id,pose]:samples.back().things)complete=complete && (pose.car<0 || s.shelf.car(pose.car,night));
    using Showing=State::Showing;
    MenuHud::Values page;bool hasPage=false;
    if(frame.menu){page=*frame.menu;hasPage=true;}
    Showing showing=Showing::Page;
    if(complete){
        showing=Showing::Race;
        // A page of its race lies over it. One about loading has done its work.
        hasPage=hasPage && MenuHud::overRace(page.screen);
    }else{
        if(!hasPage){
            page=MenuHud::Values();page.screen="start";page.title="Screamer Rally";page.over=say(@"One moment …",@"Einen Moment …").UTF8String;
            page.track=frame.track<0?2:frame.track;page.night=frame.track<0 || frame.night;hasPage=true;
        }
        if(page.stage>=0 && s.shelf.car(page.stage,false))showing=Showing::Stage;
        else if(page.course && course && course->line.size()>2)showing=Showing::Flight;
    }
    s.showing=showing;
    s.complete=!frame.epoch.empty() && (racing?showing==Showing::Race:page.stage>=0?showing==Showing::Stage && course:page.course?showing==Showing::Flight:true) &&
               (showing==Showing::Race || s.pages.now.art);
    if(hasPage){
        s.pages.canvas.prepare(s.device,MenuHud::fonts(),RaceHud::unitsFor(width,height,false));
        if(showing!=Showing::Race)[self requestPainting:page.track night:page.night];
    }
    if(racing)s.race.prepare(s.device,width,height,frame.split);
    if(showing==Showing::Race && (frame.race!=s.shownRace || frame.cameraMode!=s.shownCamera || frame.cuts!=s.shownCuts)){
        std::lock_guard<std::mutex> guard(s.metricsLock);
        s.sceneScale.cut();s.shownRace=frame.race;s.shownCamera=frame.cameraMode;s.shownCuts=frame.cuts;
    }

    id<MTLCommandBuffer> command=[s.queue commandBuffer];command.label=@"Rally";
    const float aspect=width/height;
    double zoom=1,divider=0;
    if(showing==Showing::Race){std::lock_guard<std::mutex> guard(s.metricsLock);zoom=s.sceneScale.scale();}
    s.shownScale=zoom;
    const double viewWidth=round(width*zoom),viewHeight=round(height*zoom);
    s.looks={};s.mirrorShown=s.splitShown=false;
    MenuBackdrop backdrop=s.pages.backdrop(aspect);

    // ---- the world
    size_t first=0,second=0;float share=1;
    std::vector<Actor> actors;
    if(showing==Showing::Race){
        const double span=sampleInterval(samples,playAt,first,second,share,here?1:1+(float)Playback::Clock::reach);
        const auto &a=samples[first],&b=samples[second];
        if(span>.1 || simd_distance(a.main.eye,b.main.eye)>3000.f)share=1;
        const CameraSample &now=share<1?a:b;
        int cars=0;
        auto add=[&](const std::string &id,const Pose *from,const Pose *to){
            Actor actor;actor.name=&id;
            if(!resolve(actor,from,to,share))return;
            const Pose &pose=to?*to:*from;
            if(pose.car>=0){actor.model=s.shelf.car(pose.car,night).get();actor.car=cars++;}
            else if(const auto effect=course->effects.find(pose.effect);effect!=course->effects.end())actor.model=effect->second.get();
            if(actor.model)actors.push_back(actor);
        };
        for(const auto &[id,pose]:b.things)add(id,a.things.find(id),&pose);
        for(const auto &[id,pose]:a.things)if(!b.things.find(id))add(id,&pose,nullptr);
        auto between=[&](const ViewCamera &from,const ViewCamera &to,const ViewCamera &newest){
            if(!from.valid || !to.valid || simd_distance(from.eye,to.eye)>3000.f)return newest;
            ViewCamera camera=newest;
            camera.eye=simd_mix(from.eye,to.eye,share);
            camera.rotation=simd_matrix3x3(simd_slerp(simd_quaternion(from.rotation),simd_quaternion(to.rotation),share));
            return camera;
        };
        const float farthest=course->reach*12;
        auto look=[&](const ViewCamera &camera,MTLViewport viewport,int mode,const std::set<std::string> &hidden,bool mirror){
            Look l;
            l.eye=eyeOf(camera,(float)(viewport.width/viewport.height),farthest,mirror);l.eye.beside=mode==1;
            l.viewport=viewport;l.course=l.around=course;l.night=night;l.fog=light==Light::Fog;l.clock=now.animationClock;
            l.conditions=Conditions::makeUniforms(light,mode==1);
            l.actors=&actors;l.hidden=&hidden;l.first=!mirror && viewport.originY==0;l.reflections=mirror?nil:s.reflections;
            return drawLook(l,s.pipes,command,s.view,s.depth,s.white);
        };
        const ViewCamera main=between(a.main,b.main,frame.pose.main),rear=between(a.rear,b.rear,frame.pose.rear);
        if(frame.split){
            divider=floor(height/2);
            const double half=round(divider*viewHeight/height);
            s.looks[0]=look(main,{0,0,viewWidth,half,0,1},frame.cameraMode,frame.hidden,false);
            s.looks[1]=look(rear,{0,half,viewWidth,viewHeight-half,0,1},frame.rearMode,frame.rearHidden,false);
            s.splitShown=true;
        }else{
            s.looks[0]=look(main,{0,0,viewWidth,viewHeight,0,1},frame.cameraMode,frame.hidden,false);
            if(frame.mirror){
                // Where it was in the original, whose picture had 480 rows.
                const double unit=viewHeight/480,left=viewWidth/2-159*unit;
                s.looks[1]=look(rear,{round(left),round(34*unit),round(320*unit),round(84*unit),0,1},frame.rearMode,frame.rearHidden,true);
                s.mirrorShown=true;
            }
        }
        // The label of the first car, or of the other player's, stands on its roof.
        for(size_t n=0;n<(frame.split?2u:1u);n++){
            auto &label=s.race.views[n];label.leaderSeen=false;
            if(frame.leaders[n].empty())continue;
            const double top=n?divider:0,tall=frame.split?(n?height-divider:divider):height;
            const Eye eye=eyeOf(n?rear:main,(float)(width/tall),farthest);
            for(const Actor &actor:actors)if(actor.car>=0 && *actor.name==frame.leaders[n]){
                const float3 at=actor.place.columns[3].xyz+(float3){0,300,0}-eye.place;
                const float4 clip=eye.projection*viewRotation(eye)*(float4){at.x,at.y,at.z,1};
                if(clip.w<=128)continue;
                label.leaderX=(clip.x/clip.w*.5f+.5f)*width;label.leaderY=(float)(top+(.5f-clip.y/clip.w*.5f)*tall);
                label.leaderSeen=fabsf(clip.x)<clip.w && fabsf(clip.y)<clip.w;
            }
        }
    }else if(showing==Showing::Stage){
        const double now=nowSeconds();
        if(page.stage!=s.stageCar){s.stageCar=page.stage;s.stageSince=now;}
        const auto turn=simd_quaternion((float)(215*M_PI/180+.42*(now-s.stageSince)),(float3){0,1,0});
        auto add=[&](const std::shared_ptr<const Model> &model,simd::quatf rotation,bool car){
            Actor actor;actor.model=model.get();actor.place=simd_matrix4x4(rotation);
            if(car){
                actor.car=0;
                for(const auto &part:model->places)actor.parts[(size_t)part.slot]=actor.place*matrixAt(part.rotation,part.position);
            }
            actors.push_back(actor);
        };
        const auto car=s.shelf.car(page.stage,false);
        add(s.table.dial,simd_quaternion(0.f,(float3){0,1,0}),false);add(s.table.shadow,turn,false);add(car,turn,true);
        Look l;
        l.eye=eyeOf(stageCamera(page.across || !page.choices.empty()),aspect,12000);l.viewport={0,0,width,height,0,1};
        l.conditions=Conditions::makeUniforms(Light::Day);l.around=course;l.actors=&actors;
        l.backdrop=&backdrop;l.paintings={s.pages.now.art,s.pages.before.art};
        s.looks[0]=drawLook(l,s.pipes,command,s.view,s.depth,s.white);
    }
    // The page says where its window is, so it comes before the flight.
    MenuHud::Page painted;
    if(hasPage){
        if(showing==Showing::Flight){
            const double now=s.fixedTime>=0?s.fixedTime:nowSeconds(),step=std::max(simd_distance(course->line[0],course->line[1]),1.f);
            if(s.flightTrack!=frame.track){s.flightTrack=frame.track;s.flight=0;}
            else s.flight=std::fmod(s.flight+std::clamp(now-s.flightAt,0.,.1)*38*256/step,(double)course->line.size());
            s.flightAt=now;page.map=mapOf(*course);page.along=s.flight/(double)course->line.size();
        }
        painted=s.pages.paint(page,width,height);
    }
    const auto &window=painted.window;
    if(showing==Showing::Flight && window.shown){
        Look l;
        l.eye=eyeOf(flightCamera(*course,s.flight),window.width/window.height,course->reach*12);l.viewport={0,0,window.width,window.height,0,1};
        l.course=course;l.night=page.night && frame.track!=6;l.clock=(uint16_t)(uint64_t)(nowSeconds()*256);
        l.conditions=Conditions::makeUniforms(l.night?Light::Night:Light::Day);
        s.looks[0]=drawLook(l,s.pipes,command,s.view,s.depth,s.white);
    }

    // ---- the picture itself: the view with soft edges, then letters and instruments
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=target;pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e=[command renderCommandEncoderWithDescriptor:pass];
    [e setCullMode:MTLCullModeNone];
    auto quad=[&](float4 destination,float4 source){
        const QuadUniforms u={destination,source};
        [e setVertexBytes:&u length:sizeof(u) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
    };
    // The last pixel of the view is the last one that may be read. A view that
    // has to grow gets back some of the crispness that this costs.
    auto soft=[&](double w,double h,float dark){
        const float4 options[2]={{dark,(float)divider,(float)(3/zoom),zoom<1?(float)std::min((1-zoom)*1.6,.45):0.f},{(float)((w-.5)/width),(float)((h-.5)/height),0,0}};
        [e setFragmentTexture:s.view atIndex:0];[e setFragmentBytes:options length:sizeof(options) atIndex:0];
    };
    const float4 all={0,0,1,1};
    if(showing==Showing::Race || showing==Showing::Stage){
        [e setRenderPipelineState:s.pipes.resolve];
        soft(viewWidth,viewHeight,showing==Showing::Race && night?1:0);
        quad(all,(float4){0,0,(float)(viewWidth/width),(float)(viewHeight/height)});
    }else{
        [e setRenderPipelineState:s.pipes.page];[e setFragmentSamplerState:s.pipes.wrapped atIndex:0];
        [e setFragmentTexture:s.pages.now.art?:s.white atIndex:0];[e setFragmentTexture:s.pages.before.art?:s.white atIndex:1];
        [e setFragmentBytes:&backdrop length:sizeof(backdrop) atIndex:0];
        quad(all,all);
        if(showing==Showing::Flight && window.shown){
            struct { float4 rect,round; } shape={(float4){window.x,window.y,window.width,window.height},(float4){window.radius,0,0,0}};
            [e setRenderPipelineState:s.pipes.window];
            soft(window.width,window.height,0);[e setFragmentBytes:&shape length:sizeof(shape) atIndex:1];
            quad((float4){2*(window.x+window.width*.5f)/width-1,1-2*(window.y+window.height*.5f)/height,window.width/width,window.height/height},
                 (float4){0,0,window.width/width,window.height/height});
        }
    }
    s.race.parts=0;
    if(showing==Showing::Race && !frame.huds.empty() && s.race.canvas.glyphs && (frame.huds.size()==2)==frame.split){
        auto values=frame.huds;
        if(s.mirrorShown)values[0].mirror=true;
        // The keys of a page stand where the name of the second player would be.
        if(hasPage)for(auto &v:values)v.name.clear();
        // The clocks run with the picture, not in steps of the game.
        const double from=samples[first].gameClock,to=samples[second].gameClock;
        if(from>=0 && to>=0 && frame.pose.gameClock>=0){
            const double off=std::clamp(from+(to-from)*share-frame.pose.gameClock,-.12,.06);
            for(auto &v:values)if(!v.finished)for(double *time:{&v.lapTime,&v.totalTime})if(*time>0)*time=std::max(*time+off,0.);
        }
        s.race.draw(e,s.device,s.pipes.letters,std::move(values),width,height);
    }
    if(hasPage && s.pages.canvas.glyphs)s.pages.canvas.draw(e,s.device,s.pipes.letters,painted.quads,width,height);
    [e endEncoding];
    if(drawable && target!=drawable.texture){
        // A screen of another shape gets black bars.
        pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=drawable.texture;pass.colorAttachments[0].loadAction=MTLLoadActionClear;
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;pass.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,1);
        e=[command renderCommandEncoderWithDescriptor:pass];
        [e setRenderPipelineState:s.pipes.present];[e setFragmentTexture:target atIndex:0];
        const float screen=(float)drawable.texture.width/drawable.texture.height;
        quad((float4){0,0,std::min(1.f,aspect/screen),std::min(1.f,screen/aspect)},all);
        [e endEncoding];
    }
    [self finish:command drawable:drawable race:showing==Showing::Race?@(frame.race.c_str()):nil counted:showing==Showing::Race && !hasPage && frame.pose.gameClock>0
            waiting:waiting began:began zoom:zoom];
    return command;
}
// Everything that happens once the card is done, or the picture is on the screen.
- (void)finish:(id<MTLCommandBuffer>)command drawable:(id<CAMetalDrawable>)drawable race:(NSString *)race counted:(bool)counted waiting:(bool)waiting began:(double)began zoom:(double)zoom {
    State &s=*state;
    __weak PreviewRenderer *weakSelf=self;
    // One picture after another of the same race counts.
    const bool raced=counted && s.racing;s.racing=counted;
    if(race){s.racePictures++;if(waiting && counted)s.waitingPictures++;}
    auto figures=std::make_shared<FrameMetrics::Hitches::Figures>();figures->gap=s.callbackGap;
    if(drawable){
        const uint64_t generation=s.foregroundGeneration.load();const bool wasForeground=s.foreground.load();
        [drawable addPresentedHandler:^(id<MTLDrawable> d){
            PreviewRenderer *r=weakSelf;if(!r || !(d.presentedTime>0))return;
            State &t=*r->state;std::lock_guard<std::mutex> guard(t.metricsLock);
            t.presented.add(d.presentedTime);
            if(!wasForeground || !t.foreground.load() || generation!=t.foregroundGeneration.load())return;
            if(generation!=t.presentGeneration){t.presentGeneration=generation;t.lastPresent=0;}
            if(d.presentedTime<=t.lastPresent)return;
            const double interval=(d.presentedTime-t.lastPresent)*1000;
            if(t.lastPresent>0){t.intervals.add(interval);if(raced)t.hitches.add(interval,*figures,d.presentedTime);}
            t.lastPresent=d.presentedTime;
        }];
        [command presentDrawable:drawable];
    }
    const double encoded=(nowSeconds()-began)*1000;const bool measured=race && drawable;
    [command addCompletedHandler:^(id<MTLCommandBuffer> done){
        PreviewRenderer *r=weakSelf;if(!r)return;
        State &t=*r->state;
        const bool good=done.status==MTLCommandBufferStatusCompleted;
        {
            std::lock_guard<std::mutex> guard(t.metricsLock);
            if(good && done.GPUEndTime>=done.GPUStartTime){
                const double took=(done.GPUEndTime-done.GPUStartTime)*1000;
                t.gpuMs.add(took);figures->card=took;
                if(measured)t.sceneScale.took(took,zoom);
            }
            figures->encode=encoded;t.encodeMs.add(encoded);
            if(good)t.gpuErrorsInARow=0;
            else if(done.status==MTLCommandBufferStatusError){
                t.lastGpuError=done.error.localizedDescription;
                if(++t.gpuErrors==1)fprintf(stderr,"Metal frame failed: %s\n",t.lastGpuError.UTF8String);
                // After repeated faults macOS ignores everything this process asks of the card.
                if(++t.gpuErrorsInARow==60){leaveDriverNote();dispatch_async(dispatch_get_main_queue(),^{
                    PreviewRenderer *again=weakSelf;
                    if(again && !again->state->startupError)again->state->startupError=say(@"The graphics card stopped working. Please close this window and start the game again.",
                        @"Die Grafikkarte antwortet nicht mehr. Bitte dieses Fenster schließen und das Spiel neu starten.");
                });}
            }
        }
        // The game holds its breath until its race is on the screen and runs smoothly.
        if(good && race)dispatch_async(dispatch_get_main_queue(),^{
            PreviewRenderer *again=weakSelf;if(!again)return;
            State &u=*again->state;const std::string id=race.UTF8String;
            if(u.paintedRace==id)return;
            if(u.shownRace!=id){u.paintedPictures=0;return;}
            if(++u.paintedPictures>=3){u.paintedPictures=0;u.paintedRace=id;[again publishInput];}
        });
        dispatch_semaphore_signal(t.inFlight);
    }];
    s.frames++;
    [command commit];
}

// ---- the window asks for a picture -------------------------------------------
- (void)drawInMTKView:(MTKView *)view {
    @autoreleasepool {
        const double begin=nowSeconds();id<CAMetalDrawable> d=view.currentDrawable;
        state->presentAt=begin+1.0/std::max<NSInteger>(view.preferredFramesPerSecond,30);
        [self renderDrawable:d inView:view callbackAt:begin drawableWait:(nowSeconds()-begin)*1000];
    }
}
- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {(void)view;(void)size;}
- (void)renderDrawable:(id<CAMetalDrawable>)d inView:(MTKView *)view callbackAt:(double)begin drawableWait:(double)wait {
    State &s=*state;
    @autoreleasepool {
        {std::lock_guard<std::mutex> guard(s.metricsLock);
            s.callbackGap=s.callbacks.count?(begin-s.callbacks.last)*1000:0;
            s.callbacks.add(begin);s.drawableWaitMs.add(wait);}
        const CGSize expected=synchronizeGameDrawable(view);
        s.fullScreen=(view.window.styleMask&NSWindowStyleMaskFullScreen)!=0;
        if(!d)return;
        if(d.texture.width!=(NSUInteger)expected.width || d.texture.height!=(NSUInteger)expected.height){s.staleDrawables++;return;}
        // The pages and instruments are made for sixteen to nine.
        id<MTLTexture> target=d.texture;
        const NSUInteger units=std::max<NSUInteger>(1,std::min(d.texture.width/16,d.texture.height/9)),width=units*16,height=units*9;
        if(d.texture.width>width+16 || d.texture.height>height+9){
            if(s.letterbox.width!=width || s.letterbox.height!=height){
                auto about=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:colorFormat width:width height:height mipmapped:NO];
                about.storageMode=MTLStorageModePrivate;about.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
                s.letterbox=[s.device newTextureWithDescriptor:about];
            }
            target=s.letterbox;
        }
        s.width=target.width;s.height=target.height;
        [self encodeTo:target drawable:d];
        NSTextField *label=(NSTextField *)[view viewWithTag:701];
        if(label.isHidden!=!s.startupError.length)label.hidden=!s.startupError.length;
        if(s.startupError.length && ![label.stringValue isEqual:s.startupError])label.stringValue=s.startupError;
        // A disk can take its time. The next picture does not wait for it.
        if(s.files && s.reportPath && nowSeconds()-s.lastReport>1){
            s.lastReport=nowSeconds();NSDictionary *m=[self metrics];
            dispatch_async(s.files,^{@autoreleasepool{[self writeMetrics:m];}});
        }
    }
}

// ---- figures for a report ------------------------------------------------------
- (NSDictionary *)metrics {
    State &s=*state;
    static NSArray *showing=@[@"nothing",@"page",@"stage",@"flight",@"race"];
    NSMutableDictionary *m=[NSMutableDictionary dictionary];
    {
        std::lock_guard<std::mutex> guard(s.metricsLock);
        m[@"device"]=s.device.name;m[@"spare_graphics"]=@(spareGraphicsInUse.load());m[@"width"]=@(s.width);m[@"height"]=@(s.height);m[@"fullscreen"]=@(s.fullScreen);
        m[@"showing"]=showing[(NSUInteger)s.showing];m[@"race_painted"]=@(!s.paintedRace.empty() && s.paintedRace==s.shownRace);
        m[@"pictures"]=@{@"drawn":@(s.frames),@"presented":@(s.presented.session.count),@"recent_fps":@(s.presented.recentHz()),
            @"mean_fps":@(s.intervals.sum>0?1000/s.intervals.mean():0),@"interval_p95_ms":@(percentile(s.intervals.values(),.95)),@"wrong_size":@(s.staleDrawables)};
        m[@"race_pictures"]=@{@"all":@(s.racePictures),@"count":@(s.hitches.pictures),@"late":@(s.hitches.late()),@"longest_ms":@(s.hitches.longest),
            @"late_system":@(s.hitches.called),@"late_app":@(s.hitches.described),@"late_card":@(s.hitches.drawn),@"late_other":@(s.hitches.other),@"waiting":@(s.waitingPictures)};
        m[@"card_ms"]=@{@"mean":@(s.gpuMs.mean()),@"p95":@(percentile(s.gpuMs.values(),.95)),@"errors":@(s.gpuErrors),@"last_error":s.lastGpuError?:@""};
        m[@"app_ms"]=@{@"p95":@(percentile(s.encodeMs.values(),.95)),@"drawable_wait_p95":@(percentile(s.drawableWaitMs.values(),.95))};
        m[@"scene_scale"]=@{@"now":@(s.shownScale),@"lowest":@(s.sceneScale.lowest()),@"changes":@(s.sceneScale.changes())};
        m[@"display"]=@{@"scheduler":s.displayScheduler,@"target_hz":@(s.targets.hz()),@"callback_hz":@(s.callbacks.hz()),@"latency":@(s.frameLatency)};
    }
    const auto course=s.flightTrack<0 && s.shownRace.empty()?nullptr:s.shelf.last();
    if(course)m[@"course"]=@{@"track":@(course->track),@"load_ms":@(course->took),@"triangles":@(course->triangles),@"surfaces":@(course->batches.size()),
        @"pictures":@(course->pictures.size()),@"enlarged":@(course->enlarged),@"grains":@(course->grains.size())};
    m[@"library"]=@{@"cars_by_day":@(s.shelf.cars(false)),@"cars_by_night":@(s.shelf.cars(true)),@"enlarged_car_pictures":@(s.shelf.enlargedCars()),@"problem":@(s.shelf.problem().c_str())};
    m[@"view"]=@{@"cars":@(s.looks[0].cars),@"effects":@(s.looks[0].effects),@"draws":@(s.looks[0].draws+s.looks[1].draws),@"tires_on_the_ground":@(s.looks[0].wheels),
        @"reflections":@(s.looks[0].reflected),@"mirror":@(s.mirrorShown),@"split":@(s.splitShown),@"instrument_parts":@(s.race.parts),@"page_parts":@(s.pages.parts)};
    std::lock_guard<std::mutex> guard(s.liveLock);
    m[@"game"]=@{@"states":@(s.liveStates),@"not_understood":@(s.parseErrors),@"problem":@(s.parseProblem.c_str()),@"socket":@(s.channel.connected),
        @"steps":@(s.raceSteps),@"late_steps":@(s.lateSteps),@"longest_step_ms":@(s.longestStep*1000),@"behind_ms":@(s.playback.behind()*1000)};
    return m;
}
- (void)writeMetrics:(NSDictionary *)m {
    NSData *d=[NSJSONSerialization dataWithJSONObject:m options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
    if(state->reportPath)[d writeToFile:state->reportPath atomically:YES];
}
@end
