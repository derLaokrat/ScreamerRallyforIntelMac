// SPDX-License-Identifier: GPL-3.0-only
// The switch to the integrated graphics card after a driver crash, with made-up
// cards and a made-up driver. check_spare_graphics.py builds and runs it.
#ifndef PREVIEW_SOURCE_FILE
#error Define PREVIEW_SOURCE_FILE as the absolute production NativePreview.mm path.
#endif
#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
@interface Card : NSObject
@property NSString *name;
@property(getter=isLowPower) BOOL lowPower;
@property(getter=isHeadless) BOOL headless;
@end
@implementation Card
@end
static NSArray *cards;
static NSArray<id<MTLDevice>> *testCards() {return cards;}
static id<MTLDevice> testDefaultCard() {return cards.firstObject;}
#define MTLCopyAllDevices testCards
#define MTLCreateSystemDefaultDevice testDefaultCard
#define main unusedPreviewMain
#include PREVIEW_SOURCE_FILE
#undef main

static Card *card(NSString *name,BOOL lowPower,BOOL headless=NO) {
    Card *result=[Card new];result.name=name;result.lowPower=lowPower;result.headless=headless;return result;
}
static void expect(NSString *note,NSString *name,bool spare,const char *what) {
    if(note)[note writeToFile:driverNoteFile atomically:YES encoding:NSUTF8StringEncoding error:nil];
    else [NSFileManager.defaultManager removeItemAtPath:driverNoteFile error:nil];
    spareGraphicsInUse=false;
    NSString *chosen=chooseGraphics().name;
    if(![chosen isEqual:name]||spareGraphicsInUse!=spare)throw std::runtime_error(std::string(what)+": "+chosen.UTF8String);
}
// Arguments: a mode, the note's path and, for "crash" and "abort", the driver.
int main(int argc,const char **argv) {
    @autoreleasepool{try{
        if(argc<3)return 64;
        std::string mode=argv[1];driverNoteFile=@(argv[2]);
        if(mode!="choose"){
            watchDriver(@"Radeon");
            if(mode=="own"){volatile int *nowhere=nullptr;*nowhere=1;}
            void *driver=argc>3?dlopen(argv[3],RTLD_NOW):nullptr;
            auto call=driver?(void (*)())dlsym(driver,mode=="abort"?"giveUp":"readThroughNil"):nullptr;
            if(call)call();
            return 65;
        }
        NSString *version=installedVersion();
        auto note=[&](NSString *name){return [NSString stringWithFormat:@"%@\n%@\n",name,version];};
        cards=@[card(@"Radeon",NO),card(@"Server",YES,YES),card(@"UHD",YES)];
        expect(nil,@"Radeon",false,"Without a note");
        expect(note(@"Radeon"),@"UHD",true,"After a crash");
        expect(@"Radeon\n1\n",@"Radeon",false,"After an update");
        expect(note(@"UHD"),@"Radeon",false,"After a crash of the integrated card");
        expect(@"",@"Radeon",false,"With an empty note");
        cards=@[card(@"Radeon",NO)];
        expect(note(@"Radeon"),@"Radeon",false,"With one card");
        puts("The integrated card takes over after a crash, until the next update");
        return 0;
    }catch(const std::exception &e){fprintf(stderr,"%s\n",e.what());return 1;}}
}
