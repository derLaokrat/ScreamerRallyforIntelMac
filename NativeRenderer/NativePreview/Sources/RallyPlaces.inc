// SPDX-License-Identifier: GPL-3.0-only
// Where everything is: what comes with the app, the player's own copy of the
// game, and the folder for names, times and settings.

struct Places {
    NSString *resources=nil;    // inside the app
    NSString *support=nil;      // for names, times and notes, in the library folder of the user
    NSString *content=nil;      // the files of the game, inside the app or imported. nil until there are some
};
// The courses and cars are made from two archives and those beside them, and the music is on the CD.
static BOOL hasGame(NSString *folder) {
    for(NSString *file in @[@"game/SR/DATA/GAME.DAT",@"game/SR/GFX/CARS102.DAT",@"game/cd/srally.cue",@"game/cd/srally.img"])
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

// The Python that the app brings along. It reads the player's copy of the game, once.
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
