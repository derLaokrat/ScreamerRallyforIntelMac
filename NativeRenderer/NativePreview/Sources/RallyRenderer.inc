// SPDX-License-Identifier: GPL-3.0-only
// From the moments of the game to the pictures on the screen. There is one
// renderer for the whole run. It draws a page of the menus, a race, or both.

struct State {
    id<MTLDevice> device=nil;id<MTLCommandQueue> queue=nil;
    Pipelines pipes;
    id<MTLTexture> white=nil,view=nil,depth=nil,reflections=nil,haze=nil,letterbox=nil;
    Shelf shelf;Turntable table;Rooms rooms;
    RaceInstruments race;MenuPages pages;
    // ---- the game
    std::unique_ptr<rally::Game> game;uint64_t gameMoments=0;
    GameSound *sound=nil;NSString *library=nil;
    NSString *problem=nil;                                          // what keeps it from running at all
    std::deque<Moment> moments;                                     // the last few, to draw what lies between them
    NSMutableDictionary<NSNumber *,NSString *> *heldKeys=[NSMutableDictionary dictionary];     // by their codes
    std::vector<MenuHud::Target> reachable;int pointed=-1;            // what the mouse can reach on the page, and the item below it
    dispatch_queue_t files=nil;                                     // writes the report, so that nobody has to wait for a disk
    // ---- what is on the screen
    enum class Showing { Nothing,Page,Stage,Flight,Race } showing=Showing::Nothing;
    int shownRace=0,paintedRace=0,paintedPictures=0;                // the game lets a race begin once it is painted
    int shownCamera=-1;std::array<int,2> shownCuts={};double presentAt=0,flight=0,flightAt=0;int flightTrack=-1;
    int stageCar=-1;double stageSince=0;
    std::array<LookResult,2> looks;                                 // the main one, and the mirror or player two
    bool mirrorShown=false,splitShown=false;double shownScale=1;
    Conditions::Light shownLight=Conditions::Light::Day;            // in the last picture of a race
    // Whether the labelled cars can be seen: the card counts, four rooms for the pictures on their way, and the labels follow.
    id<MTLBuffer> sight=nil;NSUInteger sightRoom=0;std::array<bool,2> inSight={};std::array<float,2> labelled={};double labelledAt=0;
    std::array<float,2> shelter={1,1};double shelteredAt=0;     // how much of the rain reaches both eyes: none in a tunnel
    std::array<RallyArm::Arm,2> arms;                           // what the cameras behind the cars hang on
    SceneScale sceneScale;
    NSUInteger width=0,height=0;bool fullScreen=false;double fixedTime=-1;
    std::deque<std::string> script;std::string scriptKey;double scriptAt=0,steadyTime=-1;       // keys that a test presses, and a clock of its own
    // ---- figures
    std::mutex metricsLock;
    FrameMetrics::Samples gpuMs,encodeMs,drawableWaitMs,intervals;
    id<MTLCounterSampleBuffer> meter=nil;bool meterAsked=false;std::atomic<bool> metering{false};double meteredAt=0;    // how long the card takes for each part of a view
    std::array<FrameMetrics::Samples,lookParts> partShares;
    FrameMetrics::Clock callbacks,targets;FrameMetrics::Presentations presented;FrameMetrics::Hitches hitches;
    uint64_t frames=0,racePictures=0,gpuErrors=0,gpuErrorsInARow=0,staleDrawables=0;double callbackGap=0,lastPresent=0,lastReport=0;
    NSString *lastGpuError=nil,*reportPath=nil,*displayScheduler=@"MTKView-60";int frameLatency=0;
    bool racing=false;std::atomic<bool> foreground{false};std::atomic<uint64_t> foregroundGeneration{0};uint64_t presentGeneration=UINT64_MAX;
    dispatch_semaphore_t inFlight=dispatch_semaphore_create(3);

    bool scripted()const {return !script.empty() || !scriptKey.empty();}
    // Whether the last picture had everything that its moment asked for.
    bool complete=false,loading=false;      // everything is there; the page before a race shows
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
    camera.projection={640,480,focus,focus,320+(.63f-.5f)*480*16/9,(low?.535f:.585f)*480};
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
    camera.projection={640,480,270,324,320,232};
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
- (void)keep:(Moment)moment;
- (void)askGame:(double)shown;
- (void)pressNext;
@property(nonatomic,copy)void (^farewell)(void);            // somebody has had enough
- (void)letGo;
- (void)pointAt:(NSPoint)place;
- (void)clickAt:(NSPoint)place;
- (void)roll:(int)rows;
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down;
- (void)endGame;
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
    s.sight=[s.device newBufferWithLength:4*32 options:MTLResourceStorageModeShared];
    return self;
}

// ---- the game --------------------------------------------------------------
// The last few moments stay, to draw what lies between them.
- (void)keep:(Moment)moment {
    auto &all=state->moments;
    if(!all.empty()){
        // Never blend one camera into another, or a race into the next.
        const auto &last=all.back();
        if(moment.race!=last.race || moment.hidden!=last.hidden || moment.rearHidden!=last.rearHidden || moment.cuts!=last.cuts ||
           moment.cameraMode!=last.cameraMode || moment.rearMode!=last.rearMode || moment.split!=last.split)all.clear();
        else if(moment.pose.t<=last.pose.t){moment.pose.t=last.pose.t;all.pop_back();}      // the same step, with something else that is new
    }
    all.push_back(std::move(moment));
    while(all.size()>8)all.pop_front();
}
// The game goes on until the moment at which this picture will be seen. It is
// there on time, whatever the display does, and one step always lies ahead.
- (void)askGame:(double)shown {
    State &s=*state;
    if(!s.game)return;
    if(s.scripted() && shown-s.scriptAt>.2){s.scriptAt=shown;[self pressNext];}
    s.game->on_screen(s.paintedRace);
    s.game->advance(shown);
    for(const auto &picture:s.game->take_pictures()){s.gameMoments++;[self keep:momentOf(picture)];}
    [s.sound play:s.game->music() volume:s.game->music_volume()];
    if(s.game->take_farewell() && self.farewell)self.farewell();
}
// The keys of a test, one after another. Those with a plus stay down, a dot waits a moment
// and "?result" until that page is there. "@.5,.4" clicks at this place, and
// "autopilot" lets the computer drive. "night", "fog" and "rain" are the light of the races to come.
- (void)pressNext {
    State &s=*state;
    if(!s.scriptKey.empty()){s.game->key(s.scriptKey,false);s.scriptKey.clear();return;}
    std::string key=s.script.front();
    if(key[0]=='?' && (s.moments.empty() || !s.moments.back().menu || s.moments.back().menu->screen!=key.substr(1)))return;
    s.script.pop_front();
    if(key=="." || key[0]=='?')return;
    if(key=="autopilot"){s.game->autopilot(true);return;}
    if(key=="night" || key=="fog" || key=="rain"){s.game->wish(key=="fog"?rally::Light::Fog:key=="rain"?rally::Light::Rain:rally::Light::Night);return;}
    if(key[0]=='@'){double x=0,y=0;if(sscanf(key.c_str(),"@%lf,%lf",&x,&y)==2)[self clickAt:NSMakePoint(x,y)];return;}
    const bool stays=key.size()>1 && key[0]=='+';if(stays)key.erase(0,1);
    s.game->key(key,true);if(!stays)s.scriptKey=key;
}
// The window has lost the keyboard: nothing is held any more.
- (void)letGo {[state->heldKeys removeAllObjects];if(state->game)state->game->let_go();}
- (void)setGameKey:(NSString *)key code:(unsigned short)code down:(BOOL)down {
    State &s=*state;NSNumber *number=@(code);
    if(down){
        if(!key.length || s.heldKeys[number])return;
        s.heldKeys[number]=key;
    }else{
        key=s.heldKeys[number];if(!key)return;
        [s.heldKeys removeObjectForKey:number];
        // The other shift key is still down.
        if([s.heldKeys.allValues containsObject:key])return;
    }
    if(s.game)s.game->key(key.UTF8String,down);
}
// ---- the mouse. Places go from 0 to 1 over the picture, from the left and from the top.
- (std::optional<MenuHud::Target>)targetAt:(NSPoint)place {
    State &s=*state;
    const double x=place.x*(double)s.width,y=place.y*(double)s.height;
    for(const auto &t:s.reachable)if(x>=t.x && x<t.x+t.width && y>=t.y && y<t.y+t.height)return t;
    return std::nullopt;
}
- (void)pointAt:(NSPoint)place {
    State &s=*state;
    const auto target=[self targetAt:place];
    [target?NSCursor.pointingHandCursor:NSCursor.arrowCursor set];
    const int item=target?target->item:-1;
    if(item==s.pointed)return;
    s.pointed=item;
    if(item>=0 && s.game)s.game->point(item);
}
- (void)clickAt:(NSPoint)place {
    State &s=*state;s.pointed=-1;
    const auto target=[self targetAt:place];
    if(!target || !s.game)return;
    if(target->item>=0)s.game->click(target->item);
    else {s.game->key(target->key,true);s.game->key(target->key,false);}
}
// The wheel: only for the one list that is longer than the screen.
- (void)roll:(int)rows {
    State &s=*state;
    if(!s.game || s.moments.empty() || !s.moments.back().menu || s.moments.back().menu->screen!="scores")return;
    const char *key=rows>0?"up":"down";
    for(int n=std::min(abs(rows),5);n>0;n--){s.game->key(key,true);s.game->key(key,false);}
}
- (void)endGame {
    State &s=*state;[self letGo];
    if(s.files)dispatch_sync(s.files,^{});
    // A drive that is not over counts as far as it has come.
    [s.sound close];s.sound=nil;s.game=nullptr;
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
    s.view=nil;s.depth=nil;s.reflections=nil;s.haze=nil;
    s.view=texture(colorFormat,target.width,target.height,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead);
    s.depth=texture(depthFormat,target.width,target.height,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead);
    s.reflections=texture(MTLPixelFormatRGBA16Float,(target.width+1)/2,(target.height+1)/2,MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite);
    s.haze=texture(hazeFormat,(target.width+1)/2,(target.height+1)/2,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead);
}
// The painting behind a page. The last one stays until the next is ready.
- (void)requestPainting:(int)track like:(int)like light:(Conditions::Light)light {
    State &s=*state;
    const size_t sky=skyOf(light);
    NSString *name=[NSString stringWithFormat:@"%d/%zu",track,sky];
    if([s.pages.wanted isEqual:name])return;
    s.pages.wanted=name;
    id<MTLDevice> device=s.device;NSString *library=s.library;__weak PreviewRenderer *weakSelf=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
        MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:device];
        NSString *own=ownSky(library,track,sky);
        id<MTLTexture> art=own?pictureFile(own,loader):rallyArt(skyArt(like,sky).file,loader);
        dispatch_async(dispatch_get_main_queue(),^{
            PreviewRenderer *r=weakSelf;
            if(r && art && [r->state->pages.wanted isEqual:name])r->state->pages.show(art,MenuPages::painting(like,sky==0,art));
        });
    }});
}
- (id<MTLCommandBuffer>)encodeTo:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable {
    State &s=*state;
    dispatch_semaphore_wait(s.inFlight,DISPATCH_TIME_FOREVER);
    const double began=nowSeconds();
    [self prepareTextures:target];
    const float width=target.width,height=target.height;

    // ---- the newest moment of the game, and the last few steps of its race
    const double shown=s.steadyTime>=0?s.steadyTime:std::max(s.presentAt,began);
    [self askGame:shown];
    Moment moment;std::vector<CameraSample> samples;
    if(!s.moments.empty())moment=s.moments.back();
    if(moment.race)for(const auto &m:s.moments)samples.push_back(m.pose);

    // ---- what is there to draw it with
    const bool racing=moment.race>0;
    using Conditions::Light;
    Light light=racing?moment.light:moment.menu?(Light)moment.menu->light:Light::Day;
    if(s.library)s.shelf.root=s.library.fileSystemRepresentation;
    // By night the cars have pictures of their own. They are fetched while the pause offers another light.
    s.shelf.want(moment.track,light==Light::Night || (racing && moment.menu && moment.menu->screen=="pause" && moment.track!=stadium));
    const auto course=moment.track<0?nullptr:s.shelf.course(moment.track);
    auto carsReady=[&](Light by){
        return std::all_of(samples.back().things.begin(),samples.back().things.end(),[&](const auto &thing){return thing.second.car<0 || s.shelf.car(thing.second.car,by==Light::Night);});
    };
    // A race that is on the screen keeps its light until everything is there for the next one.
    if(racing && moment.race==s.shownRace && light!=s.shownLight && !carsReady(light))light=s.shownLight;
    const bool night=light==Light::Night,complete=racing && course && carsReady(light);
    using Showing=State::Showing;
    MenuHud::Values page;bool hasPage=false;
    if(moment.menu){page=*moment.menu;hasPage=true;}
    Showing showing=Showing::Page;
    if(complete){
        showing=Showing::Race;
        // A page of its race lies over it. One about loading has done its work.
        hasPage=hasPage && MenuHud::overRace(page.screen);
    }else{
        if(!hasPage){
            page=MenuHud::Values();page.screen="start";page.title="Screamer Rally";page.over=say(@"One moment …",@"Einen Moment …").UTF8String;
            page.track=moment.track<0?2:moment.track;page.light=(int)(moment.track<0?Light::Night:light);hasPage=true;
        }
        if(page.stage>=0 && s.shelf.car(page.stage,false))showing=Showing::Stage;
        else if(page.course && course && course->line.size()>2)showing=Showing::Flight;
    }
    s.showing=showing;
    s.loading=moment.menu && moment.menu->screen=="loading";
    s.complete=s.gameMoments && (racing?showing==Showing::Race && !s.loading:page.stage>=0?showing==Showing::Stage && course:page.course?showing==Showing::Flight:true) &&
               (showing==Showing::Race || s.pages.now.art);
    if(hasPage){
        s.pages.canvas.prepare(s.device,MenuHud::fonts(),RaceHud::unitsFor(width,height,false));
        if(showing!=Showing::Race)[self requestPainting:moment.track like:moment.like light:(Light)page.light];
    }
    if(racing)s.race.prepare(s.device,width,height,moment.split);
    if(showing==Showing::Race && (moment.race!=s.shownRace || moment.cameraMode!=s.shownCamera || moment.cuts!=s.shownCuts)){
        std::lock_guard<std::mutex> guard(s.metricsLock);
        s.sceneScale.cut();s.shownRace=moment.race;s.shownCamera=moment.cameraMode;s.shownCuts=moment.cuts;
    }

    id<MTLCommandBuffer> command=[s.queue commandBuffer];command.label=@"Rally";
    const float aspect=width/height;
    double zoom=1,divider=0;
    if(showing==Showing::Race){std::lock_guard<std::mutex> guard(s.metricsLock);zoom=s.sceneScale.scale();}
    s.shownScale=zoom;
    const double viewWidth=round(width*zoom),viewHeight=round(height*zoom);
    s.looks={};s.mirrorShown=s.splitShown=false;s.rooms.next();
    MenuBackdrop backdrop=s.pages.backdrop(aspect);

    // ---- the world
    size_t first=0,second=0;float share=1;
    std::vector<Actor> actors;
    if(showing==Showing::Race){
        const double span=sampleInterval(samples,shown,first,second,share);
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
        // How fast an eye moves, in units a second. A cut is no movement.
        auto speed=[&](const ViewCamera &from,const ViewCamera &to){
            const float3 way=to.eye-from.eye;
            return span>0 && from.valid && to.valid && simd_length(way)<3000.f?way/(float)span:(float3){0,0,0};
        };
        auto look=[&](const ViewCamera &camera,MTLViewport viewport,int mode,const std::set<std::string> &hidden,bool mirror){
            Look l;
            l.eye=eyeOf(camera,(float)(viewport.width/viewport.height),mirror);l.eye.beside=mode==1;
            l.viewport=viewport;l.course=l.around=course;l.light=light;l.clock=now.animationClock;
            l.grains=b.grains.get();l.moment=a.gameClock+(b.gameClock-a.gameClock)*share;l.rooms=&s.rooms;l.haze=s.haze;
            l.conditions=Conditions::makeUniforms(light,course->track==stadium,mode==1,moment.wet,l.moment,course->air,course->sun);
            const size_t second=!mirror && viewport.originY==0?0:1;
            l.speed=second?speed(a.rear,b.rear):speed(a.main,b.main);l.rain=s.shelter[second];
            l.actors=&actors;l.hidden=&hidden;l.first=!mirror && viewport.originY==0;l.reflections=mirror?nil:s.reflections;
            const std::string &label=moment.labels[mirror || viewport.originY==0?0:1];
            if(!mirror && !label.empty()){l.watched=&label;l.sight=s.sight;l.sightAt=32*s.sightRoom+(viewport.originY==0?0:16);}
            if(!mirror && viewport.originY==0)l.meter=[self meterFor:command];
            return drawLook(l,s.pipes,command,s.view,s.depth,s.white);
        };
        // It does not rain in a tunnel. At its mouth the drops come and go within a moment.
        for(size_t n=0;n<2;n++){
            const float step=(float)(std::clamp(shown-s.shelteredAt,0.,.1)/.2);
            s.shelter[n]=std::clamp(s.shelter[n]+(moment.covered[n]?-step:step),0.f,1.f);
        }
        s.shelteredAt=shown;
        s.shownLight=light;
        s.sightRoom=(s.sightRoom+1)%4;memset((char *)s.sight.contents+32*s.sightRoom,0,32);
        // Where the ground beside the road is higher than the camera behind a car, it gets out of the way.
        auto hung=[&](ViewCamera camera,size_t n,int mode){
            if(mode!=(int)rally::View::Behind && mode!=(int)rally::View::Near)return camera;
            const auto car=std::find_if(actors.begin(),actors.end(),[&](const Actor &actor){return actor.car>=0 && *actor.name==moment.followed[n];});
            if(car==actors.end())return camera;
            const float4 at=car->place.columns[3];
            const RallyGround::Corner place={at.x,at.y,at.z},eye={camera.eye.x,camera.eye.y,camera.eye.z};
            const auto hang=s.arms[n].follow(course->solid,place,eye,shown,moment.cuts[n]);const auto placed=RallyArm::place(hang,place,eye);
            const float c=std::cos(placed.down),d=std::sin(placed.down),round=std::cos(hang.turn),aside=std::sin(hang.turn);
            camera.eye={placed.eye.x,placed.eye.y,placed.eye.z};
            camera.rotation=simd_mul(simd_matrix_from_rows((float3){1,0,0},(float3){0,c,-d},(float3){0,d,c}),
                simd_mul(camera.rotation,simd_matrix_from_rows((float3){round,0,aside},(float3){0,1,0},(float3){-aside,0,round})));
            return camera;
        };
        const ViewCamera main=hung(between(a.main,b.main,moment.pose.main),0,moment.cameraMode),
                         rear=hung(between(a.rear,b.rear,moment.pose.rear),1,moment.split?moment.rearMode:-1);
        if(moment.split){
            divider=floor(height/2);
            const double half=round(divider*viewHeight/height);
            s.looks[0]=look(main,{0,0,viewWidth,half,0,1},moment.cameraMode,moment.hidden,false);
            s.looks[1]=look(rear,{0,half,viewWidth,viewHeight-half,0,1},moment.rearMode,moment.rearHidden,false);
            s.splitShown=true;
        }else{
            s.looks[0]=look(main,{0,0,viewWidth,viewHeight,0,1},moment.cameraMode,moment.hidden,false);
            if(moment.mirror){
                // Where it was in the original, whose picture had 480 rows.
                const double unit=viewHeight/480,left=viewWidth/2-159*unit;
                s.looks[1]=look(rear,{round(left),round(34*unit),round(320*unit),round(84*unit),0,1},moment.rearMode,moment.rearHidden,true);
                s.mirrorShown=true;
            }
        }
        // The label of the first car, or of the other player's, stands on its roof.
        for(size_t n=0;n<(moment.split?2u:1u);n++){
            auto &label=s.race.views[n];bool ahead=false;
            const double top=n?divider:0,tall=moment.split?(n?height-divider:divider):height;
            const Eye eye=eyeOf(n?rear:main,(float)(width/tall));
            for(const Actor &actor:actors)if(actor.car>=0 && !moment.labels[n].empty() && *actor.name==moment.labels[n]){
                const float3 at=actor.place.columns[3].xyz+(float3){0,300,0}-eye.place;
                const float4 clip=eye.projection*viewRotation(eye)*(float4){at.x,at.y,at.z,1};
                if(clip.w<=128)continue;
                label.leaderX=(clip.x/clip.w*.5f+.5f)*width;label.leaderY=(float)(top+(.5f-clip.y/clip.w*.5f)*tall);
                // Far away in fog or in the dark nobody sees it, whatever stands before it.
                const float farthest=light==Light::Fog?20000:night?45000:1e9f;
                ahead=fabsf(clip.x)<clip.w && fabsf(clip.y)<clip.w && clip.w<farthest;
            }
            // It fades in where the car comes into sight, and out where something hides it.
            const float step=(float)(std::clamp(shown-s.labelledAt,0.,.1)/.15);
            s.labelled[n]=std::clamp(s.labelled[n]+(ahead && s.inSight[n]?step:-step),0.f,1.f);
            label.leaderSeen=ahead?s.labelled[n]:0;
        }
        s.labelledAt=shown;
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
        l.eye=eyeOf(stageCamera(page.across || !page.choices.empty()),aspect);l.viewport={0,0,width,height,0,1};
        l.conditions=Conditions::makeUniforms(Light::Day);l.around=course;l.actors=&actors;
        l.backdrop=&backdrop;l.paintings={s.pages.now.art,s.pages.before.art};
        s.looks[0]=drawLook(l,s.pipes,command,s.view,s.depth,s.white);
    }
    // The page says where its window is, so it comes before the flight.
    MenuHud::Page painted;
    if(hasPage){
        if(showing==Showing::Flight){
            const double now=s.fixedTime>=0?s.fixedTime:nowSeconds(),step=std::max(simd_distance(course->line[0],course->line[1]),1.f);
            if(s.flightTrack!=moment.track){s.flightTrack=moment.track;s.flight=0;}
            else s.flight=std::fmod(s.flight+std::clamp(now-s.flightAt,0.,.1)*38*256/step,(double)course->line.size());
            s.flightAt=now;page.map=mapOf(*course);page.along=s.flight/(double)course->line.size();
        }
        painted=s.pages.paint(page,width,height);
    }
    s.reachable=std::move(painted.targets);
    const auto &window=painted.window;
    if(showing==Showing::Flight && window.shown){
        Look l;
        l.eye=eyeOf(flightCamera(*course,s.flight),window.width/window.height);l.viewport={0,0,window.width,window.height,0,1};
        l.course=course;l.rooms=&s.rooms;l.light=(Light)page.light;l.clock=(uint16_t)(uint64_t)(nowSeconds()*256);
        l.moment=s.flightAt;l.speed=-(float)(38*256)*(float3){l.eye.turn.columns[0].z,l.eye.turn.columns[1].z,l.eye.turn.columns[2].z};
        l.conditions=Conditions::makeUniforms(l.light,course->track==stadium,false,l.light==Light::Rain?1:0,l.moment,course->air,course->sun);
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
    if(showing==Showing::Race && !moment.huds.empty() && s.race.canvas.glyphs && (moment.huds.size()==2)==moment.split){
        auto values=moment.huds;
        if(s.mirrorShown)values[0].mirror=true;
        // The keys of a page stand where the name of the second player would be.
        if(hasPage)for(auto &v:values)v.name.clear();
        // The clocks run with the picture, not in steps of the game.
        const double from=samples[first].gameClock,to=samples[second].gameClock;
        if(from>=0 && to>=0 && moment.pose.gameClock>=0){
            const double off=std::clamp(from+(to-from)*share-moment.pose.gameClock,-.12,.06);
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
    if(showing==Showing::Race){
        const NSUInteger room=s.sightRoom;const int race=moment.race;__weak PreviewRenderer *weakSelf=self;
        [command addCompletedHandler:^(id<MTLCommandBuffer> done){
            PreviewRenderer *r=weakSelf;if(!r || done.status!=MTLCommandBufferStatusCompleted)return;
            uint64_t points[4];memcpy(points,(const char *)r->state->sight.contents+32*room,32);
            // A few points, or a mirror that looks around a corner, do not make a car that one can see.
            const bool one=points[1]>=60 && points[0]*6>=points[1],two=points[3]>=60 && points[2]*6>=points[3];
            dispatch_async(dispatch_get_main_queue(),^{PreviewRenderer *again=weakSelf;if(again && again->state->shownRace==race)again->state->inSight={one,two};});
        }];
    }
    [self finish:command drawable:drawable race:showing==Showing::Race?moment.race:0 counted:showing==Showing::Race && !hasPage && moment.pose.gameClock>0 began:began zoom:zoom];
    return command;
}
// Twice a second the card writes down when it is done with each part of a view, for whoever wants to know:
// defaults write local.screamer-rally.metal-player CardParts -bool YES
- (id<MTLCounterSampleBuffer>)meterFor:(id<MTLCommandBuffer>)command {
    State &s=*state;
    if(!s.meterAsked){
        s.meterAsked=true;
        if([NSUserDefaults.standardUserDefaults boolForKey:@"CardParts"] && [s.device supportsCounterSampling:MTLCounterSamplingPointAtDrawBoundary])for(id<MTLCounterSet> set in s.device.counterSets)
            if([set.name isEqualToString:MTLCommonCounterSetTimestamp]){
                MTLCounterSampleBufferDescriptor *d=[MTLCounterSampleBufferDescriptor new];
                d.counterSet=set;d.sampleCount=lookParts+1;d.storageMode=MTLStorageModeShared;
                s.meter=[s.device newCounterSampleBufferWithDescriptor:d error:nil];
            }
    }
    if(!s.meter || nowSeconds()-s.meteredAt<.5 || s.metering.exchange(true))return nil;
    s.meteredAt=nowSeconds();
    __weak PreviewRenderer *weakSelf=self;
    [command addCompletedHandler:^(id<MTLCommandBuffer> done){
        PreviewRenderer *r=weakSelf;if(!r)return;
        State &t=*r->state;NSData *data=done.status==MTLCommandBufferStatusCompleted?[t.meter resolveCounterRange:NSMakeRange(0,lookParts+1)]:nil;
        if(data.length>=(lookParts+1)*sizeof(MTLCounterResultTimestamp)){
            const auto *at=(const MTLCounterResultTimestamp *)data.bytes;
            bool good=at[lookParts].timestamp>at[0].timestamp;
            for(NSUInteger n=0;n<=lookParts;n++)good=good && at[n].timestamp!=MTLCounterErrorValue && (!n || at[n].timestamp>=at[n-1].timestamp);
            if(good){
                std::lock_guard<std::mutex> guard(t.metricsLock);
                for(NSUInteger n=0;n<lookParts;n++)t.partShares[n].add((double)(at[n+1].timestamp-at[n].timestamp)/(double)(at[lookParts].timestamp-at[0].timestamp));
            }
        }
        t.metering=false;
    }];
    return s.meter;
}
// Everything that happens once the card is done, or the picture is on the screen.
- (void)finish:(id<MTLCommandBuffer>)command drawable:(id<CAMetalDrawable>)drawable race:(int)race counted:(bool)counted began:(double)began zoom:(double)zoom {
    State &s=*state;
    __weak PreviewRenderer *weakSelf=self;
    // One picture after another of the same race counts.
    const bool raced=counted && s.racing;s.racing=counted;
    if(race)s.racePictures++;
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
                    if(again && !again->state->problem)again->state->problem=say(@"The graphics card stopped working. Please close this window and start the game again.",
                        @"Die Grafikkarte antwortet nicht mehr. Bitte dieses Fenster schließen und das Spiel neu starten.");
                });}
            }
        }
        // The game holds its breath until its race is on the screen and runs smoothly.
        if(good && race)dispatch_async(dispatch_get_main_queue(),^{
            PreviewRenderer *again=weakSelf;if(!again)return;
            State &u=*again->state;
            if(u.paintedRace==race)return;
            if(u.shownRace!=race){u.paintedPictures=0;return;}
            if(++u.paintedPictures>=3){u.paintedPictures=0;u.paintedRace=race;}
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
        if(label.isHidden!=!s.problem.length)label.hidden=!s.problem.length;
        if(s.problem.length && ![label.stringValue isEqual:s.problem])label.stringValue=s.problem;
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
        m[@"showing"]=showing[(NSUInteger)s.showing];m[@"race_painted"]=@(s.paintedRace && s.paintedRace==s.shownRace);
        m[@"pictures"]=@{@"drawn":@(s.frames),@"presented":@(s.presented.session.count),@"recent_fps":@(s.presented.recentHz()),
            @"mean_fps":@(s.intervals.sum>0?1000/s.intervals.mean():0),@"interval_p95_ms":@(percentile(s.intervals.values(),.95)),@"wrong_size":@(s.staleDrawables)};
        m[@"race_pictures"]=@{@"all":@(s.racePictures),@"count":@(s.hitches.pictures),@"late":@(s.hitches.late()),@"longest_ms":@(s.hitches.longest),
            @"late_system":@(s.hitches.called),@"late_app":@(s.hitches.described),@"late_card":@(s.hitches.drawn),@"late_other":@(s.hitches.other)};
        m[@"card_ms"]=@{@"mean":@(s.gpuMs.mean()),@"p95":@(percentile(s.gpuMs.values(),.95)),@"errors":@(s.gpuErrors),@"last_error":s.lastGpuError?:@""};
        if(s.partShares[0].count){                          // of a view, in hundredths
            static NSArray *parts=@[@"depth",@"plants",@"course",@"land",@"sky",@"cars"];
            NSMutableDictionary *shares=[NSMutableDictionary dictionary];
            for(NSUInteger n=0;n<lookParts;n++)shares[parts[n]]=@(lround(100*s.partShares[n].mean()));
            m[@"card_parts"]=shares;
        }
        m[@"app_ms"]=@{@"p95":@(percentile(s.encodeMs.values(),.95)),@"drawable_wait_p95":@(percentile(s.drawableWaitMs.values(),.95))};
        m[@"scene_scale"]=@{@"now":@(s.shownScale),@"lowest":@(s.sceneScale.lowest()),@"changes":@(s.sceneScale.changes())};
        m[@"display"]=@{@"scheduler":s.displayScheduler,@"target_hz":@(s.targets.hz()),@"callback_hz":@(s.callbacks.hz()),@"latency":@(s.frameLatency)};
    }
    const auto course=s.flightTrack<0 && !s.shownRace?nullptr:s.shelf.last();
    if(course)m[@"course"]=@{@"track":@(course->track),@"load_ms":@(course->took),@"triangles":@(course->triangles),@"surfaces":@(course->batches.size()),
        @"pictures":@(course->pictures.size()),@"enlarged":@(course->enlarged),@"grains":@(course->grains.size())};
    if(const RaceHudLetters *letters=raceHudLetters(700))m[@"letters"]=@(letters->weight);     // 0: those of the app
    m[@"problem"]=s.problem?:@"";
    m[@"library"]=@{@"cars_by_day":@(s.shelf.cars(false)),@"cars_by_night":@(s.shelf.cars(true)),@"enlarged_car_pictures":@(s.shelf.enlargedCars()),@"problem":@(s.shelf.problem().c_str())};
    m[@"view"]=@{@"cars":@(s.looks[0].cars),@"effects":@(s.looks[0].effects),@"grains":@(s.looks[0].grains),@"plants":@(s.looks[0].plants),@"draws":@(s.looks[0].draws+s.looks[1].draws),@"shadows":@(s.looks[0].shades),
        @"reflections":@(s.looks[0].reflected),@"mirror":@(s.mirrorShown),@"split":@(s.splitShown),@"instrument_parts":@(s.race.parts),@"page_parts":@(s.pages.parts)};
    if(!s.moments.empty()){
        const Moment &last=s.moments.back();
        m[@"game"]=@{@"moments":@(s.gameMoments),@"race":@(last.race),@"clock":@(last.pose.gameClock),@"page":@(last.menu?last.menu->screen.c_str():""),
            @"title":@(last.menu?last.menu->title.c_str():""),@"camera":@(last.cameraMode),@"cars":@(last.huds.empty()?0:last.huds[0].cars)};
    }
    return m;
}
- (void)writeMetrics:(NSDictionary *)m {
    NSData *d=[NSJSONSerialization dataWithJSONObject:m options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
    if(state->reportPath)[d writeToFile:state->reportPath atomically:YES];
}
@end
