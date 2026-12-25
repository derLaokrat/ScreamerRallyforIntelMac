// SPDX-License-Identifier: GPL-3.0-only
// Where everything is: the game's files, the player's own folder, and the
// process that runs the original (Live/bridge/live_bridge.py) for the modes that
// the game here does not have yet.

struct Places {
    NSString *resources=nil;    // inside the app
    NSString *support=nil;      // for names, times and notes, in the library folder of the user
    NSString *content=nil;      // the files of the game, inside the app or imported. nil until there are some
};
// The files that no race can do without.
static BOOL hasGame(NSString *folder) {
    for(NSString *file in @[@"game/SR/STRT3FX.EXE",@"game/SR/GLIDE2X.OVL",@"game/SR/GFX/GRAF2.DAT",@"game/cd/srally.cue",@"game/cd/srally.img"])
        if(![NSFileManager.defaultManager fileExistsAtPath:[folder stringByAppendingPathComponent:file]])return NO;
    return YES;
}
static Places findPlaces() {
    Places places;
    places.resources=NSBundle.mainBundle.resourcePath;
    NSString *chosen=NSProcessInfo.processInfo.environment[@"SCREAMER_SUPPORT_DIRECTORY"];
    if(chosen.length && !chosen.isAbsolutePath)throw std::runtime_error("The folder for names and times must be an absolute path");
    // Its name is older than the app's. Whoever has played before keeps names and times.
    places.support=chosen.length?chosen:[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/Screamer Rally Metal"];
    for(NSString *folder in @[places.resources,[places.support stringByAppendingPathComponent:@"Content"]])
        if(!places.content && hasGame(folder))places.content=folder;
    return places;
}

// The language of the app: that of the system, or the one that was chosen in its menu.
static NSString *preferences(const Places &places) {return [places.support stringByAppendingPathComponent:@"LaunchOptions.json"];}
static bool speaksGerman(const Places &places) {
    NSString *chosen=nil;
    if([NSFileManager.defaultManager fileExistsAtPath:preferences(places)])
        try{chosen=jsonFile(preferences(places))[@"language"];}catch(const std::exception &){}
    if(![@[@"de",@"en"] containsObject:chosen?:@""])chosen=NSLocale.preferredLanguages.firstObject;
    return [chosen hasPrefix:@"de"];
}
static void keepLanguage(const Places &places,bool german) {
    [NSFileManager.defaultManager createDirectoryAtPath:places.support withIntermediateDirectories:YES attributes:nil error:nil];
    [[NSJSONSerialization dataWithJSONObject:@{@"language":german?@"de":@"en"} options:0 error:nil] writeToFile:preferences(places) atomically:YES];
}

// The Python that the app brings along, for the bridge and for the importer.
static NSTask *pythonTask(const Places &places,NSArray<NSString *> *arguments) {
    NSTask *task=[NSTask new];
    task.executableURL=[NSURL fileURLWithPath:[places.resources stringByAppendingPathComponent:@"Python/bin/python3.14"]];
    task.arguments=arguments;task.qualityOfService=NSQualityOfServiceUserInitiated;
    NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
    [environment removeObjectsForKeys:@[@"PYTHONPATH",@"__PYVENV_LAUNCHER__"]];
    environment[@"PYTHONHOME"]=[places.resources stringByAppendingPathComponent:@"Python"];
    for(NSString *name in @[@"PYTHONNOUSERSITE",@"PYTHONDONTWRITEBYTECODE",@"PYTHONUNBUFFERED"])environment[name]=@"1";
    task.environment=environment;
    return task;
}

// ---- the original. Every run has a folder for its notes.
static NSString *notesFolder(const Places &places) {
    return [[places.support stringByAppendingPathComponent:@"Sessions"] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
}
struct Session { NSTask *task=nil;NSFileHandle *log=nil;NSString *folder=nil;NSString *problem=nil; };
static Session makeSession(const Places &places) {
    Session session;
    session.folder=notesFolder(places);
    NSString *notes=[session.folder stringByAppendingPathComponent:@"session.log"];
    NSError *error=nil;
    if(![NSFileManager.defaultManager createDirectoryAtPath:session.folder withIntermediateDirectories:YES attributes:nil error:&error] ||
       ![NSFileManager.defaultManager createFileAtPath:notes contents:NSData.data attributes:nil]){
        session.problem=error.localizedDescription?:notes;return session;
    }
    session.log=[NSFileHandle fileHandleForWritingAtPath:notes];
    session.task=pythonTask(places,@[[places.resources stringByAppendingPathComponent:@"Live/bridge/live_bridge.py"],
        @"--engine",[places.resources.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"MacOS/dosbox"],
        @"--content",places.content,@"--data-dir",[places.support stringByAppendingPathComponent:@"GameData"],
        @"--session-dir",session.folder,@"--parent-pid",[NSString stringWithFormat:@"%d",getpid()]]);
    session.task.standardOutput=session.log;session.task.standardError=session.log;
    return session;
}
