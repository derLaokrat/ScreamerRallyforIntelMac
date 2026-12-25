// SPDX-License-Identifier: GPL-3.0-only
// One moment of the game: a page, a race or both. It comes from the game itself
// (RallyGame.inc), or from the bridge to the original (live_bridge.py).
// Included after everything that reads a part of it.

struct LiveFrame {
    uint64_t seq=0;double sampleAt=0,publishedAt=0;
    std::string epoch;
    std::string library;                            // where the courses and cars are
    int track=-1;bool night=false;                  // where we are, or will be next
    std::optional<MenuHud::Values> menu;
    // ---- as long as there is a race
    std::string race;                               // one drive. Starting again makes another one
    CameraSample pose;
    // Two views where two share the screen, each with the car it looks out for.
    std::vector<RaceHud::Values> huds;std::array<std::string,2> leaders;
    Conditions::Light light=Conditions::Light::Day;
    std::set<std::string> hidden,rearHidden;
    int cameraMode=-1,rearMode=-1;
    bool split=false,mirror=false;                  // the second camera belongs to player two, or to the mirror
    int cuts=0;                                     // of the first camera. Nothing is blended across one
};

static ViewCamera cameraFromJSON(NSDictionary *camera) {
    if(![camera isKindOfClass:NSDictionary.class])throw std::runtime_error("A race without a camera");
    // The game looks along its third axis, and Metal against it.
    auto turned=rotationFromJSON(camera[@"rotation"]);
    for(auto &column:turned.columns)column=-column;
    if(simd_determinant(turned)<0)throw std::runtime_error("Invalid camera handedness");
    NSDictionary *projection=camera[@"projection"];
    if(![projection isKindOfClass:NSDictionary.class])throw std::runtime_error("Missing projection");
    NSArray *keys=@[@"width",@"height",@"fx",@"fy",@"cx",@"cy",@"near"];float p[7];
    for(int n=0;n<7;n++){
        id v=projection[keys[(NSUInteger)n]];
        if(![v isKindOfClass:NSNumber.class] || !std::isfinite([v floatValue]))throw std::runtime_error("Invalid projection");
        p[n]=[v floatValue];
    }
    if(p[0]<=0 || p[1]<=0 || p[2]<=0 || p[3]<=0 || p[6]<=0)throw std::runtime_error("Invalid projection scale");
    return ViewCamera{true,vector3(camera[@"position"]),turned,{p[0],p[1],p[2],p[3],p[4],p[5],p[6]}};
}

static Conditions::Light lightNamed(NSString *name) {
    if([name isEqual:@"night"])return Conditions::Light::Night;
    if([name isEqual:@"fog"])return Conditions::Light::Fog;
    if([name isEqual:@"day"])return Conditions::Light::Day;
    throw std::runtime_error("Day, night or fog");
}

static std::set<std::string> namesFromJSON(id names) {
    std::set<std::string> result;
    if(!names)return result;
    if(![names isKindOfClass:NSArray.class] || [names count]>32)throw std::runtime_error("Invalid list of hidden things");
    for(id name in names){
        if(![name isKindOfClass:NSString.class] || [name length]>32)throw std::runtime_error("Invalid name of a thing");
        result.insert([name UTF8String]);
    }
    return result;
}

static void raceFromJSON(NSDictionary *j,LiveFrame &frame) {
    if(![j[@"id"] isKindOfClass:NSString.class] || ![j[@"id"] length] || [j[@"id"] length]>64)throw std::runtime_error("A race without a name");
    frame.race=[j[@"id"] UTF8String];
    auto &pose=frame.pose;
    pose.main=cameraFromJSON(j[@"camera"]);
    frame.cameraMode=integerField(j[@"camera_mode"]?:@0,0,15);frame.hidden=namesFromJSON(j[@"hidden"]);
    if(id clock=j[@"clock"];[clock isKindOfClass:NSNumber.class] && std::isfinite([clock doubleValue]))pose.gameClock=[clock doubleValue];
    if(j[@"animation_clock"])pose.animationClock=(uint16_t)integerField(j[@"animation_clock"],0,65535);
    NSDictionary *mirror=j[@"mirror"],*second=j[@"second"];
    if(NSDictionary *other=[second isKindOfClass:NSDictionary.class]?second:[mirror isKindOfClass:NSDictionary.class]?mirror:nil){
        pose.rear=cameraFromJSON(other);frame.rearHidden=namesFromJSON(other[@"hidden"]);
        frame.rearMode=integerField(other[@"camera_mode"]?:@0,0,15);
        frame.split=other==second;frame.mirror=!frame.split;
    }
    frame.light=lightNamed(j[@"light"]);
    NSArray *huds=j[@"huds"]?:@[];
    if(![huds isKindOfClass:NSArray.class] || huds.count>2)throw std::runtime_error("Invalid instruments");
    for(id one in huds)if(auto values=raceHudFromJSON(one,frame.leaders[frame.huds.size()]))frame.huds.push_back(std::move(*values));
    NSArray *things=j[@"things"];
    if(![things isKindOfClass:NSArray.class] || things.count>512)throw std::runtime_error("Invalid list of things");
    for(NSDictionary *thing in things){
        if(![thing isKindOfClass:NSDictionary.class] || ![thing[@"id"] isKindOfClass:NSString.class] || [thing[@"id"] length]>32)throw std::runtime_error("A thing without a name");
        if(!pose.things.add([thing[@"id"] UTF8String],poseFromJSON(thing)))throw std::runtime_error("Two things with one name");
    }
}

static LiveFrame liveFrameFromJSON(NSDictionary *j) {
    if(![j[@"schema"] isEqual:@"screamer-rally/1"] || ![j[@"epoch"] isKindOfClass:NSString.class] || ![j[@"seq"] isKindOfClass:NSNumber.class])
        throw std::runtime_error("App and bridge do not belong together");
    LiveFrame frame;frame.epoch=[j[@"epoch"] UTF8String];frame.seq=[j[@"seq"] unsignedLongLongValue];
    if(frame.epoch.empty() || frame.epoch.size()>64)throw std::runtime_error("Invalid session");
    frame.sampleAt=[j[@"sample_monotonic_ns"] doubleValue]*1e-9;frame.publishedAt=[j[@"published_monotonic_ns"] doubleValue]*1e-9;
    if(!std::isfinite(frame.sampleAt) || frame.sampleAt<=0 || !std::isfinite(frame.publishedAt))throw std::runtime_error("Invalid clock");
    if([j[@"library"] isKindOfClass:NSString.class])frame.library=[j[@"library"] UTF8String];
    if([j[@"track"] isKindOfClass:NSNumber.class])frame.track=integerField(j[@"track"],0,6);
    frame.night=[j[@"night"] isEqual:@YES];
    frame.menu=menuFromJSON(j[@"menu"]);
    if([j[@"race"] isKindOfClass:NSDictionary.class])raceFromJSON(j[@"race"],frame);
    frame.pose.t=frame.sampleAt;
    return frame;
}
