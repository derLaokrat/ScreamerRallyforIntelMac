// SPDX-License-Identifier: GPL-3.0-only
// The game itself (NativeRenderer/Rally) in this app: its pictures become frames
// of the renderer, its sounds and the music of the CD go to the loudspeakers.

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
    pose.animation=thing.animation;pose.billboard=thing.billboard;
    for(const auto &part:thing.parts)pose.parts.push_back({part.slot,vectorOf(part.place),orientationOf(part.turn),part.wheel,0,part.wheel?part.spin:NAN});
    return pose;
}
static ViewCamera cameraOf(const rally::Eye &eye,const Projection &lens={}) {
    return {true,vectorOf(eye.place),simd_transpose(matrixOf(eye.turn)),lens};
}
static const std::string raceName="game ";
static int raceNumber(const std::string &name) {return name.rfind(raceName,0)?0:atoi(name.c_str()+raceName.size());}
static LiveFrame frameOf(const rally::Picture &picture,NSString *library,uint64_t number) {
    LiveFrame frame;
    frame.epoch="game";frame.seq=number;frame.sampleAt=frame.publishedAt=picture.at;
    frame.library=library.fileSystemRepresentation;
    frame.track=picture.track;frame.night=picture.night;frame.menu=picture.page;
    frame.pose.t=picture.at;
    if(!picture.race)return frame;
    frame.race=raceName+std::to_string(picture.race);frame.cuts=picture.cuts;
    frame.pose.main=cameraOf(picture.scene.eye);
    frame.cameraMode=(int)picture.view;
    // From the inside nobody sees the own car, and in the mirror neither.
    const std::set<std::string> own={rally::kOwnCar,rally::kOwnShadow};
    if(picture.scene.inside)frame.hidden=own;
    if(picture.scene.mirror){
        frame.pose.rear=cameraOf(*picture.scene.mirror,{640,70,256,128,319,45,128});
        frame.rearHidden=own;frame.rearMode=(int)rally::View::Mirror;frame.mirror=true;
    }
    for(const auto &thing:picture.scene.things)frame.pose.things.add(thing.id,poseOf(thing));
    frame.pose.gameClock=picture.clock;frame.pose.animationClock=picture.moving;
    if(picture.hud){frame.huds.push_back(*picture.hud);frame.leaders[0]=picture.leader;}
    return frame;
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
    return pythonTask(places,@[[places.resources stringByAppendingPathComponent:@"Live/Conditions/library.py"],
        @"--game-root",[places.content stringByAppendingPathComponent:@"game/SR"],@"--output",ownLibrary(places)]);
}

static std::unique_ptr<rally::Game> makeGame(const Places &places,NSString *library) {
    auto at=[](NSString *folder,NSString *name){return std::string([folder stringByAppendingPathComponent:name].fileSystemRepresentation);};
    return std::make_unique<rally::Game>(rally::Game::Files{library.fileSystemRepresentation,
        at(places.support,@"GameData/Game/SR/CONFIG/CHOICE.DAT"),at(places.support,@"GameData/Drives"),at(places.resources,@"Sounds")},44100);
}

// ---- what there is to hear -------------------------------------------------
// The mixer of the game gives the sounds. The music is on the CD, as it always
// was: its tracks lie in the image as they are, 75 sectors for every second.
@interface GameSound:NSObject
- (instancetype)initWithMixer:(rally::Mixer *)mixer disc:(NSString *)cue;
- (void)play:(int)track;            // round and round. 0: no music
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
    _player.volume=.5f;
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
- (void)play:(int)track {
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
