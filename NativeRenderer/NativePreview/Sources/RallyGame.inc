// SPDX-License-Identifier: GPL-3.0-only
// The game itself (NativeRenderer/Rally) in this app: its pictures become moments
// for the renderer, its sounds and the music of the CD go to the loudspeakers.

// One moment of the game: a page, a race or both.
struct Moment {
    int track=-1,like=2;                            // where we are, or will be next, and which of our own courses that resembles
    std::optional<MenuHud::Values> menu;
    // ---- as long as there is a race
    int race=0;                                     // which drive. Starting again makes another one
    CameraSample pose;
    // Two views where two share the screen, each with the car it looks out for.
    std::vector<RaceHud::Values> huds;std::array<std::string,2> labels;
    Conditions::Light light=Conditions::Light::Day;float wet=0;                 // and its road
    std::array<bool,2> covered={};                  // both eyes: no rain falls there
    std::set<std::string> hidden,rearHidden;
    int cameraMode=-1,rearMode=-1;
    bool split=false,mirror=false;                  // the second camera belongs to player two, or to the mirror
    std::array<int,2> cuts={};                      // of both cameras. Nothing is blended across one
    std::array<std::string,2> followed;             // the cars that they follow
};

// ---- pictures --------------------------------------------------------------
static float3 vectorOf(rally::Vec3 v) {return {v.x,v.y,v.z};}
static simd::float3x3 matrixOf(const rally::Turned &turned) {
    simd::float3x3 matrix;
    for(int n=0;n<9;n++)matrix.columns[n%3][n/3]=turned[(size_t)n];
    return matrix;
}
static simd::quatf orientationOf(const rally::Turned &turned) {return simd_normalize(simd_quaternion(matrixOf(turned)));}

static Pose poseOf(const rally::Thing &thing) {
    Pose pose;
    pose.car=thing.car;pose.effect=thing.effect;
    pose.position=vectorOf(thing.place);pose.rotation=orientationOf(thing.turn);
    pose.reflectionScroll={thing.scroll_x,thing.scroll_z};pose.reflectionPhase=thing.in_tunnel?0x8000:0;
    pose.animation=thing.animation;
    for(const auto &part:thing.parts)pose.parts.push_back({part.slot,vectorOf(part.place),orientationOf(part.turn),part.wheel,part.spin});
    return pose;
}
static ViewCamera cameraOf(const rally::Eye &eye,const Projection &lens={}) {
    return {true,vectorOf(eye.place),simd_transpose(matrixOf(eye.turn)),lens};
}
static Conditions::Light lightOf(rally::Light light) {
    switch(light){
        case rally::Light::Night:return Conditions::Light::Night;
        case rally::Light::Fog:return Conditions::Light::Fog;
        case rally::Light::Rain:return Conditions::Light::Rain;
        case rally::Light::Day:case rally::Light::Count:break;
    }
    return Conditions::Light::Day;
}
static Moment momentOf(const rally::Picture &picture) {
    Moment moment;
    moment.track=picture.track;moment.like=picture.like;moment.menu=picture.page;
    moment.pose.t=picture.at;moment.race=picture.race;
    if(!picture.race)return moment;
    // From the inside nobody sees the own car, and in the mirror neither.
    const auto &sights=picture.scene.sights;
    auto hidden=[](const rally::Sight &sight,bool inside)->std::set<std::string>{return inside?std::set<std::string>{sight.car}:std::set<std::string>{};};
    const auto &own=sights.at(0);
    const bool split=sights.size()>1;
    const Projection half={640,240,256,307.2f,319,153.6f};
    moment.pose.main=cameraOf(own.eye,split?half:Projection{});
    moment.cameraMode=(int)own.view;moment.cuts[0]=own.cuts;moment.followed[0]=own.car;
    moment.hidden=hidden(own,own.view==rally::View::Inside);
    if(split){
        const auto &other=sights[1];
        moment.split=true;moment.pose.rear=cameraOf(other.eye,half);
        moment.rearMode=(int)other.view;moment.rearHidden=hidden(other,other.view==rally::View::Inside);
        moment.cuts[1]=other.cuts;moment.followed[1]=other.car;
    }else if(picture.scene.mirror){
        moment.mirror=true;moment.pose.rear=cameraOf(*picture.scene.mirror,{640,70,256,128,319,45});
        moment.rearMode=(int)rally::View::Mirror;moment.rearHidden=hidden(own,true);
    }
    moment.light=lightOf(picture.light);moment.wet=picture.wet;
    moment.covered={own.covered,split?sights[1].covered:own.covered};
    for(const auto &thing:picture.scene.things)moment.pose.things.add(thing.id,poseOf(thing));
    moment.pose.grains=std::make_shared<const std::vector<rally::Grain>>(picture.scene.grains);
    moment.pose.gameClock=picture.clock;moment.pose.animationClock=picture.moving;
    moment.huds=picture.huds;
    if(!moment.huds.empty())for(size_t n=0;n<std::min(picture.labels.size(),moment.labels.size());n++)moment.labels[n]=picture.labels[n];
    return moment;
}

// ---- courses and cars ------------------------------------------------------
// The library inside the app, or the one beside the names and times. It belongs
// to this version if the files for driving are there as well.
static bool wholeLibrary(NSString *folder) {
    NSMutableArray *files=[NSMutableArray arrayWithObjects:@"library.json",@"cars/cars.rally",nil];
    for(int track=0;track<7;track++)[files addObject:[NSString stringWithFormat:@"course-%d/course.rally",track]];
    for(NSString *file in files)if(![NSFileManager.defaultManager fileExistsAtPath:[folder stringByAppendingPathComponent:file]])return false;
    return true;
}
static NSString *ownLibrary(const Places &places) {return [places.support stringByAppendingPathComponent:@"GameData/Library"];}
static NSString *findLibrary(const Places &places) {
    for(NSString *folder in @[[places.content stringByAppendingPathComponent:@"library"],ownLibrary(places)])if(wholeLibrary(folder))return folder;
    return nil;
}
// Makes one from the player's own copy. It takes a minute or two, once.
static NSTask *libraryTask(const Places &places) {
    return pythonTask(places,@[[places.resources stringByAppendingPathComponent:@"Importer/library.py"],
        @"--game-root",[places.content stringByAppendingPathComponent:@"game/SR"],@"--output",ownLibrary(places)]);
}

static std::unique_ptr<rally::Game> makeGame(const Places &places,NSString *library) {
    auto at=[](NSString *folder,NSString *name){return std::string([folder stringByAppendingPathComponent:name].fileSystemRepresentation);};
    auto game=std::make_unique<rally::Game>(rally::Game::Files{library.fileSystemRepresentation,
        at(places.support,@"GameData/Game/SR/CONFIG/CHOICE.DAT"),at(places.support,@"GameData/Drives"),at(places.resources,@"Sounds")},44100);
    MenuHud::names.clear();
    for(const auto &guest:game->guests())MenuHud::names.push_back(guest.name);
    return game;
}

// ---- what there is to hear -------------------------------------------------
// The mixer of the game gives the sounds. The music is on the CD, as it always
// was: its tracks lie in the image as they are, 75 sectors for every second.
@interface GameSound:NSObject
- (instancetype)initWithMixer:(rally::Mixer *)mixer disc:(NSString *)cue;
- (void)play:(int)track volume:(float)volume;      // round and round. 0: no music. The loudest is 1
- (void)run:(BOOL)running;          // or be quiet, while nobody plays
- (void)close;                      // the mixer may go
@end
@implementation GameSound {
    AVAudioEngine *_engine;AVAudioPlayerNode *_player;AVAudioFormat *_format;
    dispatch_queue_t _queue;        // everything about the music happens here
    std::vector<std::array<off_t,2>> _tracks;   // where they begin and end in the image, by their numbers
    int _image;
    BOOL _running;
    int _track;std::array<off_t,2> _range;off_t _at;int _waiting;uint64_t _turn;
}
static constexpr off_t sectorBytes=2352;
static constexpr int chunkFrames=44100/2;
static constexpr float loudestMusic=.5f;        // beside the sounds
- (instancetype)initWithMixer:(rally::Mixer *)mixer disc:(NSString *)cue {
    self=[super init];if(!self)return nil;
    _image=-1;_queue=dispatch_queue_create("local.screamer.music",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INITIATED,0));
    [self readDisc:cue];
    _format=[[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100 channels:2];
    _engine=[AVAudioEngine new];_player=[AVAudioPlayerNode new];
    AVAudioSourceNode *sounds=[[AVAudioSourceNode alloc] initWithFormat:_format renderBlock:^OSStatus(BOOL *silent,const AudioTimeStamp *time,AVAudioFrameCount count,AudioBufferList *out){
        (void)silent;(void)time;
        if(out->mNumberBuffers<2)return noErr;
        mixer->render((float *)out->mBuffers[0].mData,(float *)out->mBuffers[1].mData,(int)count);
        return noErr;
    }];
    [_engine attachNode:sounds];[_engine attachNode:_player];
    [_engine connect:sounds to:_engine.mainMixerNode format:_format];[_engine connect:_player to:_engine.mainMixerNode format:_format];
    _player.volume=loudestMusic;
    // Other loudspeakers: the engine stops by itself and has to be started again.
    __weak GameSound *weakSelf=self;
    [NSNotificationCenter.defaultCenter addObserverForName:AVAudioEngineConfigurationChangeNotification object:_engine queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
        (void)note;GameSound *sound=weakSelf;if(sound && sound->_running){sound->_running=NO;[sound run:YES];}
    }];
    return self;
}
- (void)close {
    _running=NO;[_engine stop];
    dispatch_sync(_queue,^{self->_turn++;[self->_player stop];});
}
- (void)dealloc {if(_image>=0)close(_image);}
- (void)readDisc:(NSString *)cue {
    NSString *text=[NSString stringWithContentsOfFile:cue encoding:NSUTF8StringEncoding error:nil];
    if(!text)return;
    const std::string image=[cue.stringByDeletingPathExtension stringByAppendingPathExtension:@"img"].fileSystemRepresentation;
    _image=open(image.c_str(),O_RDONLY|O_CLOEXEC);
    struct stat facts;
    if(_image<0 || fstat(_image,&facts))return;
    for(NSString *line in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]){
        int number,minutes,seconds,sectors;
        const char *words=[line stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].UTF8String;
        if(sscanf(words,"INDEX %d %d:%d:%d",&number,&minutes,&seconds,&sectors)!=4 || number!=1)continue;
        const off_t start=((off_t)(minutes*60+seconds)*75+sectors)*sectorBytes;
        if(!_tracks.empty())_tracks.back()[1]=start;
        _tracks.push_back({start,facts.st_size});
    }
}
- (void)run:(BOOL)running {
    if(running==_running)return;
    _running=running;
    if(!running){[_engine pause];return;}
    NSError *error=nil;
    if(![_engine startAndReturnError:&error]){_running=NO;fprintf(stderr,"No sound: %s\n",error.localizedDescription.UTF8String);return;}
    if(_track)[self start];
}
- (void)play:(int)track volume:(float)volume {
    if(const float wanted=loudestMusic*volume;_player.volume!=wanted)_player.volume=wanted;
    if(track==_track)return;
    _track=track;
    const bool known=track>1 && (size_t)track<=_tracks.size();
    const std::array<off_t,2> range=known?_tracks[(size_t)track-1]:std::array<off_t,2>{0,0};
    dispatch_async(_queue,^{
        // What was waiting belongs to the last piece.
        self->_turn++;[self->_player stop];self->_waiting=0;self->_range=range;self->_at=range[0];
        if(range[1]>range[0])[self feed:self->_turn];
    });
    if(known && _running)dispatch_async(_queue,^{[self start];});
}
// A player whose engine stands still raises an exception.
- (void)start {
    @try{if(_engine.isRunning)[_player play];}
    @catch(NSException *problem){fprintf(stderr,"No music: %s\n",problem.reason.UTF8String);}
}
// Two seconds are always on their way.
- (void)feed:(uint64_t)turn {
    while(turn==_turn && _waiting<4){
        AVAudioPCMBuffer *buffer=[[AVAudioPCMBuffer alloc] initWithPCMFormat:_format frameCapacity:chunkFrames];
        std::array<int16_t,2*chunkFrames> samples;
        int have=0;
        while(have<chunkFrames){
            const size_t wanted=(size_t)std::min<off_t>((off_t)(chunkFrames-have)*4,_range[1]-_at);
            const ssize_t got=pread(_image,samples.data()+2*have,wanted,_at);
            if(got<4)return;
            have+=(int)(got/4);_at+=got/4*4;
            if(_at+4>_range[1])_at=_range[0];
        }
        float *left=buffer.floatChannelData[0],*right=buffer.floatChannelData[1];
        for(int n=0;n<chunkFrames;n++){left[n]=samples[(size_t)(2*n)]/32768.f;right[n]=samples[(size_t)(2*n+1)]/32768.f;}
        buffer.frameLength=chunkFrames;_waiting++;
        __weak GameSound *weakSelf=self;
        [_player scheduleBuffer:buffer completionHandler:^{
            GameSound *sound=weakSelf;if(!sound)return;
            dispatch_async(sound->_queue,^{if(turn==sound->_turn){sound->_waiting--;[sound feed:turn];}});
        }];
    }
}
@end
