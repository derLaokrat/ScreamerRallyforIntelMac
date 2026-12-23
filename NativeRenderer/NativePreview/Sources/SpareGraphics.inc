// SPDX-License-Identifier: GPL-3.0-only

// Many Intel MacBook Pros have two graphics cards. When the driver of the one
// in use crashes or gives up, a note with its name remains, and the next start
// takes the integrated card. The note is void once another version is installed.
#include <csignal>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/ucontext.h>

static NSString *driverNoteFile=nil; // set before the first renderer; nil turns all of this off
static char driverNotePath[1024]={},driverNote[256]={};
static std::atomic<bool> spareGraphicsInUse{false};

static NSString *installedVersion() {
    NSDate *date=[NSFileManager.defaultManager attributesOfItemAtPath:NSBundle.mainBundle.executablePath?:@"" error:nil][NSFileModificationDate];
    return [NSString stringWithFormat:@"%.0f",date.timeIntervalSince1970];
}
// Also called from the signal handler: no allocations and no locks.
static void leaveDriverNote() {
    if(!driverNotePath[0])return;
    int file=open(driverNotePath,O_WRONLY|O_CREAT|O_TRUNC,0600);
    if(file<0)return;
    if(write(file,driverNote,strlen(driverNote))<0){}
    close(file);
}
static bool inGraphicsDriver(void *address) {
    Dl_info image={};
    if(!address||!dladdr(address,&image)||!image.dli_fname)return false;
    return strstr(image.dli_fname,"/Extensions/")&&strstr(image.dli_fname,"MTL")&&strstr(image.dli_fname,"Driver");
}
static void crashed(int,siginfo_t *,void *context) {
    // The failing instruction itself is not among the return addresses.
    const auto *machine=static_cast<ucontext_t *>(context)->uc_mcontext;
#if defined(__x86_64__)
    void *frames[33]={reinterpret_cast<void *>(machine->__ss.__rip)};
#else
    void *frames[33]={reinterpret_cast<void *>(__darwin_arm_thread_state64_get_pc(machine->__ss))};
#endif
    int count=1+backtrace(frames+1,32);
    for(int n=0;n<count;n++)if(inGraphicsDriver(frames[n])){leaveDriverNote();break;}
    // The default action is back in place: the failure repeats and macOS
    // writes its normal crash report.
}
static void watchDriver(NSString *card) {
    if(![driverNoteFile getFileSystemRepresentation:driverNotePath maxLength:sizeof(driverNotePath)]){driverNotePath[0]=0;return;}
    snprintf(driverNote,sizeof(driverNote),"%s\n%s\n",card.UTF8String,installedVersion().UTF8String);
    void *warm[2];backtrace(warm,2); // loads the unwinder outside the handler
    struct sigaction action={};action.sa_sigaction=crashed;action.sa_flags=SA_SIGINFO|SA_RESETHAND;
    for(int signal:{SIGSEGV,SIGBUS,SIGILL,SIGTRAP,SIGABRT,SIGFPE})sigaction(signal,&action,nullptr);
}
// The card whose driver failed under this version of the app, if any.
static NSString *failedGraphics() {
    NSString *text=driverNoteFile?[NSString stringWithContentsOfFile:driverNoteFile encoding:NSUTF8StringEncoding error:nil]:nil;
    NSArray<NSString *> *lines=[text componentsSeparatedByString:@"\n"];
    return lines.count>=2&&lines[0].length&&[lines[1] isEqual:installedVersion()]?lines[0]:nil;
}
static id<MTLDevice> chooseGraphics() {
    id<MTLDevice> chosen=nil;
    if(driverNoteFile){
        // Unlike asking for the default card, the list does not wake one up.
        NSArray<id<MTLDevice>> *cards=MTLCopyAllDevices();
        NSString *failed=failedGraphics();
        if(failed)for(id<MTLDevice> card in cards)
            if(card.lowPower&&!card.headless&&![card.name isEqual:failed]){chosen=card;spareGraphicsInUse=true;break;}
        if(!chosen)chosen=MTLCreateSystemDefaultDevice();
        if(chosen&&cards.count>1)watchDriver(chosen.name);
    }else chosen=MTLCreateSystemDefaultDevice();
    return chosen;
}
// One card for the whole run, also for scenes that load in the background.
static id<MTLDevice> graphicsCard() {
    static id<MTLDevice> card=chooseGraphics();
    return card;
}
