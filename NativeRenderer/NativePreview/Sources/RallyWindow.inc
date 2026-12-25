// SPDX-License-Identifier: GPL-3.0-only
// The window, its keys and its menus, the clock of the display, and what happens
// from the start of the app to its end.

API_AVAILABLE(macos(14.0))
@interface MetalDisplayDriver:NSObject<CAMetalDisplayLinkDelegate>
@property(nonatomic,strong)CAMetalDisplayLink *link;
@property(nonatomic,weak)MTKView *view;
@property(nonatomic,weak)PreviewRenderer *renderer;
- (instancetype)initWithView:(MTKView *)view renderer:(PreviewRenderer *)renderer;
- (void)stop;
@end
@implementation MetalDisplayDriver
- (instancetype)initWithView:(MTKView *)view renderer:(PreviewRenderer *)renderer {
    self=[super init];if(!self)return nil;
    if(![view.layer isKindOfClass:CAMetalLayer.class])return nil;
    self.view=view;self.renderer=renderer;CAMetalLayer *layer=(CAMetalLayer *)view.layer;
    layer.presentsWithTransaction=NO;layer.displaySyncEnabled=YES;layer.maximumDrawableCount=3;
    self.link=[[CAMetalDisplayLink alloc] initWithMetalLayer:layer];self.link.delegate=self;
    self.link.preferredFrameRateRange=CAFrameRateRangeMake(60,60,60);self.link.preferredFrameLatency=1;
    renderer->state->displayScheduler=@"CAMetalDisplayLink-60";
    [self.link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];self.link.paused=NO;
    return self;
}
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    @autoreleasepool{
        const double begin=nowSeconds();PreviewRenderer *renderer=self.renderer;MTKView *view=self.view;if(!renderer || !view)return;
        State &s=*renderer->state;
        {
            std::lock_guard<std::mutex> guard(s.metricsLock);
            if(update.targetPresentationTimestamp>0 && update.targetPresentationTimestamp>s.targets.last)s.targets.add(update.targetPresentationTimestamp);
            // Several pictures lately were not ready in time. From now on each
            // one is begun a refresh earlier: a little more delay, no hitches.
            if(link.preferredFrameLatency<2 && s.hitches.often())link.preferredFrameLatency=2;
            s.frameLatency=(int)link.preferredFrameLatency;
        }
        s.presentAt=update.targetPresentationTimestamp;
        // The display link supplies the drawable. Asking the view or the layer
        // for one from here would wait for the next.
        [renderer renderDrawable:update.drawable inView:view callbackAt:begin drawableWait:0];
    }
}
- (void)stop {[self.link invalidate];self.link=nil;}
@end

static NSString *gameKey(NSEvent *event) {
    switch(event.keyCode){
        case 126:return @"up";case 125:return @"down";case 123:return @"left";case 124:return @"right";
        case 36:case 76:return @"enter";case 53:return @"escape";case 49:return @"space";case 48:return @"tab";case 51:return @"backspace";
        case 56:return @"lshift";case 60:return @"rshift";case 59:case 62:return @"ctrl";case 58:case 61:return @"alt";
        case 122:return @"f1";case 120:return @"f2";case 99:return @"f3";case 118:return @"f4";case 96:return @"f5";case 97:return @"f6";
        case 98:return @"f7";case 100:return @"f8";case 101:return @"f9";case 109:return @"f10";case 103:return @"f11";case 111:return @"f12";
    }
    NSString *text=event.charactersIgnoringModifiers.lowercaseString;
    if(text.length==1){unichar c=[text characterAtIndex:0];if((c>='a'&&c<='z')||(c>='0'&&c<='9'))return text;}
    return nil;
}
@interface PreviewView:MTKView
@end
@implementation PreviewView
- (BOOL)acceptsFirstResponder {return YES;}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];synchronizeGameDrawable(self);}
- (void)setBoundsSize:(NSSize)size {[super setBoundsSize:size];synchronizeGameDrawable(self);}
- (void)viewDidMoveToWindow {[super viewDidMoveToWindow];synchronizeGameDrawable(self);}
- (void)layout {[super layout];synchronizeGameDrawable(self);}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];synchronizeGameDrawable(self);}
- (void)keyDown:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;
    if(event.modifierFlags&NSEventModifierFlagCommand){[super keyDown:event];return;}
    r->state->inputFocused=true;
    if(!event.isARepeat)[r setGameKey:gameKey(event) code:event.keyCode down:YES];
}
- (void)keyUp:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;
    [r setGameKey:r->state->pressedCodes[@(event.keyCode)]?:gameKey(event) code:event.keyCode down:NO];
}
- (void)flagsChanged:(NSEvent *)event {
    PreviewRenderer *r=(PreviewRenderer *)self.delegate;NSString *key=gameKey(event);
    if(key)[r setGameKey:key code:event.keyCode down:r->state->pressedCodes[@(event.keyCode)]==nil];
}
@end

@interface PreviewApp:NSObject<NSApplicationDelegate,NSWindowDelegate,NSMenuItemValidation> {
    @public Places places;NSString *shader,*live,*input,*report,*import,*play;double duration;std::function<void(PreviewRenderer *)> prepare;
}
@property(nonatomic,strong)NSWindow *window;
@property(nonatomic,strong)PreviewRenderer *renderer;       // nil until there is a game to show
@property(nonatomic,strong)id displayDriver;
@property(nonatomic,strong)NSTask *preparing;               // the courses and cars, the first time
@end
@implementation PreviewApp
// The light of a race: as the game has it, or another one.
- (void)changeLight:(NSMenuItem *)item {
    State &s=*self.renderer->state;
    if(item.tag<0)s.light=std::nullopt;else s.light=(Conditions::Light)item.tag;
}
- (void)changeLanguage:(NSMenuItem *)item {
    RaceHud::german=item.tag==1;keepLanguage(places,RaceHud::german);
    [self installMenus];[self.renderer publishInput];
    if(self.renderer && self.renderer->state->game)self.renderer->state->game->refresh();
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if(item.action==@selector(changeLanguage:)){item.state=(item.tag==1)==RaceHud::german?NSControlStateValueOn:NSControlStateValueOff;return YES;}
    if(item.action!=@selector(changeLight:))return YES;
    if(!self.renderer)return NO;
    const State &s=*self.renderer->state;
    item.state=(s.light?(NSInteger)*s.light:-1)==item.tag?NSControlStateValueOn:NSControlStateValueOff;
    return YES;
}
- (void)installMenus {
    NSMenu *all=[NSMenu new];
    auto add=[&](NSString *title){
        NSMenuItem *root=[NSMenuItem new];root.title=title;root.submenu=[[NSMenu alloc] initWithTitle:title];[all addItem:root];
        return root.submenu;
    };
    [add(applicationTitle()) addItemWithTitle:[NSString stringWithFormat:say(@"Quit %@",@"%@ beenden"),applicationTitle()] action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenu *light=add(say(@"Conditions",@"Licht und Wetter"));
    NSArray *titles=@[say(@"As the Race Has It",@"Wie im Rennen"),say(@"Day",@"Tag"),say(@"Night",@"Nacht"),say(@"Fog",@"Nebel")];
    for(NSInteger n=0;n<4;n++){
        NSMenuItem *item=[light addItemWithTitle:titles[(NSUInteger)n] action:@selector(changeLight:) keyEquivalent:[NSString stringWithFormat:@"%ld",(long)n]];
        item.target=self;item.tag=n-1;item.keyEquivalentModifierMask=NSEventModifierFlagCommand;
    }
    NSMenu *language=add(say(@"Language",@"Sprache"));
    for(NSInteger n=0;n<2;n++){
        NSMenuItem *item=[language addItemWithTitle:n?@"Deutsch":@"English" action:@selector(changeLanguage:) keyEquivalent:@""];
        item.target=self;item.tag=n;
    }
    NSMenu *window=add(say(@"Window",@"Fenster"));
    NSMenuItem *full=[window addItemWithTitle:say(@"Enter Full Screen",@"Vollbild") action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    full.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagControl;
    NSApp.mainMenu=all;
}
- (void)fitWindow {
    // A screen can be unknown until the window is there. Fit what it has become.
    if(self.window.styleMask&NSWindowStyleMaskFullScreen)return;
    const NSSize now=self.window.contentView.bounds.size;
    if(now.width<=0 || now.height<=0 || fabs(now.width/now.height-16/9.)<=.002)return;
    const CGFloat width=std::min(now.width,now.height*16/9);
    self.window.contentMinSize=NSMakeSize(std::min<CGFloat>(640,width),std::min<CGFloat>(360,width*9/16));
    [self.window setContentSize:NSMakeSize(width,width*9/16)];
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;[self installMenus];
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,1280,720)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
    self.window.title=applicationTitle();self.window.delegate=self;self.window.releasedWhenClosed=NO;
    self.window.contentMinSize=NSMakeSize(640,360);self.window.contentAspectRatio=NSMakeSize(16,9);
    self.window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    self.window.backgroundColor=[NSColor colorWithSRGBRed:.05 green:.06 blue:.08 alpha:1];
    const NSRect room=(self.window.screen?:NSScreen.screens.firstObject).visibleFrame;
    if(room.size.width>0 && room.size.height>0){
        const NSSize content=[self.window contentRectForFrameRect:room].size;
        const CGFloat width=std::min({(CGFloat)1280,content.width*.9,content.height*.9*16/9});
        [self.window setContentSize:NSMakeSize(width,width*9/16)];
    }
    [self.window center];[self.window makeKeyAndOrderFront:nil];
    if(@available(macOS 14.0,*))[NSApp activate];else [NSApp activateIgnoringOtherApps:YES];
    if(duration>0)[NSTimer scheduledTimerWithTimeInterval:duration repeats:NO block:^(NSTimer *timer){(void)timer;[NSApp terminate:nil];}];
    if(live || play || places.content){
        // The window is up before the graphics card has read its programs.
        dispatch_async(dispatch_get_main_queue(),^{[self beginGame];});
        return;
    }
    ImportView *view=[[ImportView alloc] initWithFrame:self.window.contentView.bounds places:places];
    __weak PreviewApp *weakSelf=self;
    view.finished=^{
        PreviewApp *app=weakSelf;if(!app)return;
        app->places=findPlaces();[app beginGame];
    };
    self.window.contentView=view;
    if(import)[view import:import];
}
- (void)beginGame {
    try{
        if(!live){
            NSString *folder=notesFolder(places);
            [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
            driverNoteFile=[places.support stringByAppendingPathComponent:@"graphics-driver.txt"];
            if(!report)report=[folder stringByAppendingPathComponent:@"performance.json"];
            // Exact timers while the game runs, instead of saving energy.
            static id playing=[NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated|NSActivityLatencyCritical reason:@"A race"];
            (void)playing;
        }
        self.renderer=[[PreviewRenderer alloc] initWithShader:shader report:report];
        prepare(self.renderer);
        [self showView];
        if(live){[self.renderer startLive:live input:input channel:nil];return;}
        if(NSString *library=play?:findLibrary(places)){[self playFrom:library];return;}
        // The first page stays until the courses and cars are ready.
        NSTask *task=libraryTask(places);
        __weak PreviewApp *weakSelf=self;
        task.terminationHandler=^(NSTask *done){(void)done;dispatch_async(dispatch_get_main_queue(),^{
            PreviewApp *app=weakSelf;if(!app)return;
            NSString *library=findLibrary(app->places);
            if(library)[app playFrom:library];
            else app.renderer->state->startupError=say(@"The courses and cars could not be prepared. Please check that there is enough room on the disk, and start the game again.",
                @"Die Strecken und Autos ließen sich nicht vorbereiten. Bitte prüfen, ob auf der Festplatte genug Platz ist, und das Spiel noch einmal starten.");
        });};
        NSError *error=nil;
        if(![task launchAndReturnError:&error])self.renderer->state->startupError=error.localizedDescription;
        self.preparing=task;
    }catch(const std::exception &error){
        fprintf(stderr,"Screamer Rally: %s\n",error.what());
        NSAlert *alert=[NSAlert new];alert.messageText=[NSString stringWithFormat:say(@"%@ could not be started.",@"%@ konnte nicht starten."),applicationTitle()];
        alert.informativeText=@(error.what());[alert runModal];[NSApp terminate:nil];
    }
}
- (void)playFrom:(NSString *)library {
    State &s=*self.renderer->state;
    s.library=library;s.game=makeGame(places,library);
    s.sound=[[GameSound alloc] initWithMixer:&s.game->mixer() disc:[places.content stringByAppendingPathComponent:@"game/cd/srally.cue"]];
    __weak PreviewApp *weakSelf=self;
    self.renderer.asked=^(rally::Game::Request request){
        // Not while a picture is being made.
        dispatch_async(dispatch_get_main_queue(),^{
            if(request.what==rally::Game::Request::Quit)[NSApp terminate:nil];
            else [weakSelf beginOriginal:request.mode];
        });
    };
    if(self.window.keyWindow)[s.sound run:YES];
}
// ---- a mode that only the original has
- (void)beginOriginal:(int)mode {
    State &s=*self.renderer->state;
    if(s.original)return;
    Session session=makeSession(places);
    LiveChannel *channel=nil;
    if(session.task){
        channel=[[LiveChannel alloc] initOnQueue:messageQueue() received:nil];
        if(channel.path)session.task.arguments=[session.task.arguments arrayByAddingObjectsFromArray:@[@"--channel",channel.path]];
        __weak PreviewApp *weakSelf=self;
        session.task.terminationHandler=^(NSTask *task){dispatch_async(dispatch_get_main_queue(),^{[weakSelf originalEnded:task];});};
        NSError *error=nil;
        if(![session.task launchAndReturnError:&error])session.problem=error.localizedDescription;
    }
    if(session.problem){[self say:session.problem];return;}
    [s.sound run:NO];[self.renderer letGo];
    s.original=true;s.leaving=s.entered=false;s.wanted=mode;s.pressedAt=0;
    {std::lock_guard<std::mutex> guard(s.liveLock);s.liveFrames.clear();}
    s.sessionTask=session.task;s.sessionLog=session.log;
    [self.renderer startLive:[session.folder stringByAppendingPathComponent:@"state.json"] input:[session.folder stringByAppendingPathComponent:@"input.json"] channel:channel];
}
- (void)originalEnded:(NSTask *)task {
    if(!self.renderer)return;
    State &s=*self.renderer->state;
    if(!s.original || s.sessionTask!=task || s.sessionStopping)return;
    const bool good=s.leaving || (task.terminationReason==NSTaskTerminationReasonExit && task.terminationStatus==0);
    [self.renderer letGo];[self.renderer endLive];
    s.original=s.leaving=false;s.wanted=-1;s.game->come_back();
    if(self.window.keyWindow)[s.sound run:YES];
    if(!good)[self say:say(@"The race stopped unexpectedly. Please try again.",@"Das Rennen wurde unerwartet beendet. Bitte noch einmal versuchen.")];
}
- (void)say:(NSString *)text {
    NSAlert *alert=[NSAlert new];alert.messageText=applicationTitle();alert.informativeText=text;
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}
- (void)showView {
    State &s=*self.renderer->state;
    PreviewView *view=[[PreviewView alloc] initWithFrame:self.window.contentView.bounds device:s.device];
    view.autoResizeDrawable=NO;view.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    view.colorPixelFormat=colorFormat;view.depthStencilPixelFormat=MTLPixelFormatInvalid;view.framebufferOnly=YES;
    view.preferredFramesPerSecond=60;view.delegate=self.renderer;view.enableSetNeedsDisplay=NO;view.paused=YES;
    self.window.contentView=view;[self.window makeFirstResponder:view];
    // Only for what keeps the game from running at all.
    NSTextField *label=[NSTextField wrappingLabelWithString:@""];
    label.tag=701;label.hidden=YES;label.alignment=NSTextAlignmentCenter;label.font=[NSFont systemFontOfSize:18 weight:NSFontWeightMedium];
    label.textColor=NSColor.whiteColor;label.drawsBackground=YES;label.backgroundColor=[NSColor colorWithWhite:.1 alpha:.92];
    label.translatesAutoresizingMaskIntoConstraints=NO;[view addSubview:label];
    NSLayoutConstraint *wide=[label.widthAnchor constraintLessThanOrEqualToAnchor:view.widthAnchor multiplier:.85];wide.priority=NSLayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[[label.centerXAnchor constraintEqualToAnchor:view.centerXAnchor],[label.centerYAnchor constraintEqualToAnchor:view.centerYAnchor],
        [label.widthAnchor constraintLessThanOrEqualToConstant:560],wide,[label.heightAnchor constraintGreaterThanOrEqualToConstant:64]]];
    [self fitWindow];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{[self fitWindow];});
    synchronizeGameDrawable(view);
    if(@available(macOS 14.0,*))self.displayDriver=[[MetalDisplayDriver alloc] initWithView:view renderer:self.renderer];
    if(!self.displayDriver)view.paused=NO;
    if(self.window.keyWindow){[self.renderer setForeground:YES];s.inputFocused=true;}
}
- (void)synchronizeWindow {
    if([self.window.contentView isKindOfClass:MTKView.class])synchronizeGameDrawable((MTKView *)self.window.contentView);
}
- (void)windowDidResize:(NSNotification *)note {(void)note;[self synchronizeWindow];}
- (void)windowDidChangeScreen:(NSNotification *)note {(void)note;[self synchronizeWindow];}
- (void)windowDidEnterFullScreen:(NSNotification *)note {(void)note;[self synchronizeWindow];}
- (void)windowDidExitFullScreen:(NSNotification *)note {(void)note;[self synchronizeWindow];}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {(void)app;return YES;}
- (void)windowDidBecomeKey:(NSNotification *)note {
    (void)note;if(!self.renderer)return;
    [self.renderer setForeground:YES];self.renderer->state->inputFocused=true;[self.renderer publishInput];
    if(!self.renderer->state->original)[self.renderer->state->sound run:YES];
}
- (void)windowDidResignKey:(NSNotification *)note {
    (void)note;if(!self.renderer)return;
    [self.renderer setForeground:NO];[self.renderer releaseInput];[self.renderer->state->sound run:NO];
}
- (void)windowWillClose:(NSNotification *)note {(void)note;[self.renderer setForeground:NO];[self.renderer releaseInput];}
- (void)applicationDidBecomeActive:(NSNotification *)note {(void)note;if(self.window.keyWindow)[self.renderer setForeground:YES];}
- (void)applicationDidResignActive:(NSNotification *)note {(void)note;[self.renderer setForeground:NO];[self.renderer releaseInput];}
- (void)applicationWillTerminate:(NSNotification *)note {
    (void)note;
    if([self.window.contentView isKindOfClass:ImportView.class])[(ImportView *)self.window.contentView cancel];
    if(self.preparing.running)[self.preparing terminate];
    if(!self.renderer)return;
    if(@available(macOS 14.0,*))[(MetalDisplayDriver *)self.displayDriver stop];
    [self.renderer setForeground:NO];[self.renderer stopSession];[self.renderer writeMetrics:[self.renderer metrics]];
}
@end
