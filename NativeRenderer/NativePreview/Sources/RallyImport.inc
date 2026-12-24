// SPDX-License-Identifier: GPL-3.0-only
// The first start of an app that comes without the game: it asks for the
// player's own copy (Importer/import_game.py), once.

@interface ImportView:NSView
@property(nonatomic,copy)void (^finished)(void);
- (instancetype)initWithFrame:(NSRect)frame places:(const Places &)places;
- (void)cancel;
- (void)import:(NSString *)source;
@end
@implementation ImportView {
    Places where;
    NSTextField *status;NSButton *choose;NSProgressIndicator *progress;NSTask *task;
}
- (NSTextField *)text:(NSString *)text size:(CGFloat)size weight:(NSFontWeight)weight alpha:(CGFloat)alpha {
    NSTextField *label=[NSTextField wrappingLabelWithString:text];
    label.font=[NSFont systemFontOfSize:size weight:weight];label.textColor=[NSColor colorWithWhite:1 alpha:alpha];
    [label.widthAnchor constraintEqualToConstant:520].active=YES;
    return label;
}
- (instancetype)initWithFrame:(NSRect)frame places:(const Places &)places {
    self=[super initWithFrame:frame];if(!self)return nil;
    where=places;
    self.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;self.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    status=[self text:say(@"It works with the folder that holds the image of your CD (.cue and .img), and with a game that is installed or unpacked.",
        @"Es geht mit dem Ordner, in dem das Abbild deiner CD liegt (.cue und .img), und mit einem installierten oder entpackten Spiel.") size:14 weight:NSFontWeightRegular alpha:.72];
    choose=[NSButton buttonWithTitle:say(@"Choose Files …",@"Dateien wählen …") target:self action:@selector(choose:)];
    choose.bezelStyle=NSBezelStyleRounded;choose.controlSize=NSControlSizeLarge;choose.keyEquivalent=@"\r";
    progress=[NSProgressIndicator new];progress.style=NSProgressIndicatorStyleBar;progress.indeterminate=YES;progress.displayedWhenStopped=NO;
    [progress.widthAnchor constraintEqualToConstant:520].active=YES;
    NSStackView *all=[NSStackView stackViewWithViews:@[[self text:applicationTitle() size:40 weight:NSFontWeightBold alpha:1],
        [self text:say(@"To play, you need your own copy of the game. Its files are not included in this app.",
            @"Zum Spielen brauchst du dein eigenes Exemplar. Die Dateien des Spiels sind in dieser App nicht enthalten.") size:18 weight:NSFontWeightRegular alpha:.9],
        status,progress,choose]];
    all.orientation=NSUserInterfaceLayoutOrientationVertical;all.alignment=NSLayoutAttributeLeading;all.spacing=18;all.translatesAutoresizingMaskIntoConstraints=NO;
    [self addSubview:all];
    [NSLayoutConstraint activateConstraints:@[[all.centerXAnchor constraintEqualToAnchor:self.centerXAnchor],[all.centerYAnchor constraintEqualToAnchor:self.centerYAnchor]]];
    return self;
}
- (void)drawRect:(NSRect)rect {(void)rect;[[NSColor colorWithSRGBRed:.05 green:.06 blue:.08 alpha:1] setFill];NSRectFill(self.bounds);}
- (void)choose:(id)sender {
    (void)sender;NSOpenPanel *panel=[NSOpenPanel openPanel];
    panel.canChooseFiles=YES;panel.canChooseDirectories=YES;panel.allowsMultipleSelection=NO;panel.prompt=say(@"Import",@"Übernehmen");
    panel.message=say(@"Choose the folder with the image of your CD (.cue and .img), or an installed copy of the game.",
        @"Wähle den Ordner mit dem Abbild deiner CD (.cue und .img) oder ein installiertes Spiel.");
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse response){if(response==NSModalResponseOK)[self import:panel.URL.path];}];
}
- (void)import:(NSString *)source {
    choose.enabled=NO;[progress startAnimation:nil];
    status.stringValue=say(@"The files are being copied and checked … Yours stay where they are.",@"Die Dateien werden kopiert und geprüft … Deine bleiben, wo sie sind.");
    task=pythonTask(where,@[[where.resources stringByAppendingPathComponent:@"Importer/import_game.py"],
        @"--destination",[where.support stringByAppendingPathComponent:@"Content"],@"--source",source,@"--language",RaceHud::german?@"de":@"en"]);
    task.standardOutput=[NSPipe pipe];task.standardError=NSFileHandle.fileHandleWithNullDevice;
    NSTask *work=task;NSError *error=nil;
    const BOOL started=[work launchAndReturnError:&error];
    NSString *problem=error.localizedDescription;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSData *answer=started?[((NSPipe *)work.standardOutput).fileHandleForReading readDataToEndOfFile]:nil;
        if(started)[work waitUntilExit];
        id result=answer.length?[NSJSONSerialization JSONObjectWithData:answer options:0 error:nil]:nil;
        dispatch_async(dispatch_get_main_queue(),^{
            if(self->task!=work)return;         // cancelled
            self->task=nil;[self->progress stopAnimation:nil];
            if([result isKindOfClass:NSDictionary.class] && [result[@"ok"] isEqual:@YES]){if(self.finished)self.finished();return;}
            self->choose.enabled=YES;
            NSString *message=[result isKindOfClass:NSDictionary.class]?result[@"message"]:problem;
            self->status.stringValue=message.length?message:say(@"These files could not be imported.",@"Diese Dateien ließen sich nicht übernehmen.");
        });
    });
}
- (void)cancel {NSTask *work=task;task=nil;if(work.running)[work terminate];}
@end
