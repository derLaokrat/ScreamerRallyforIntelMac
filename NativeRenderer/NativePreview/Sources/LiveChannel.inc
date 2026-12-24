// SPDX-License-Identifier: GPL-3.0-only
// The short way between the app and its bridge: a socket instead of files, so
// that nobody has to look whether something is new. Each message is a JSON
// object after its length in four bytes. bridge/channel.py is the other end.
// Without a connection both sides go on with their files.
#include <arpa/inet.h>
#include <atomic>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

@interface LiveChannel : NSObject
@property(readonly) NSString *path;         // nil without a socket
@property(readonly) BOOL connected;
@property(readonly) dispatch_queue_t queue;
// Messages arrive on the queue, one at a time. Those before there is anybody to take them are lost.
@property(copy) void (^received)(NSData *message);
- (instancetype)initOnQueue:(dispatch_queue_t)queue received:(void (^)(NSData *message))received;
- (void)send:(NSData *)message;             // from any thread, at once
- (void)close;
@end
@implementation LiveChannel {
    dispatch_source_t _accepting,_reading;
    std::atomic<int> _link;
    std::vector<uint8_t> _waiting;
}
- (BOOL)connected {return _link.load()>=0;}
- (instancetype)initOnQueue:(dispatch_queue_t)queue received:(void (^)(NSData *message))received {
    self=[super init];if(!self)return nil;
    _queue=queue;self.received=received;_link=-1;
    // The name of a socket has to be short. The usual folder for temporary files may be too long.
    NSString *name=[NSString stringWithFormat:@"rally-%d-%08x.sock",getpid(),arc4random()];
    struct sockaddr_un address={};address.sun_family=AF_UNIX;
    for(NSString *folder in @[NSTemporaryDirectory()?:@"/tmp",@"/tmp"]){
        NSString *path=[folder stringByAppendingPathComponent:name];
        if(strlen(path.fileSystemRepresentation)>=sizeof(address.sun_path))continue;
        strcpy(address.sun_path,path.fileSystemRepresentation);
        const int listener=socket(AF_UNIX,SOCK_STREAM,0);
        if(listener<0)break;
        fcntl(listener,F_SETFD,FD_CLOEXEC);fcntl(listener,F_SETFL,O_NONBLOCK);
        if(bind(listener,(struct sockaddr *)&address,sizeof(address)) || chmod(address.sun_path,0600) || listen(listener,1)){close(listener);continue;}
        _path=path;
        __weak LiveChannel *weakSelf=self;
        _accepting=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,(uintptr_t)listener,0,queue);
        dispatch_source_set_event_handler(_accepting,^{[weakSelf acceptFrom:listener];});
        dispatch_source_set_cancel_handler(_accepting,^{close(listener);});
        dispatch_resume(_accepting);
        break;
    }
    return self;
}
- (void)acceptFrom:(int)listener {
    const int link=accept(listener,nullptr,nullptr);
    if(link<0)return;
    [self drop];
    const int on=1,room=1<<20;
    fcntl(link,F_SETFD,FD_CLOEXEC);fcntl(link,F_SETFL,O_NONBLOCK);
    setsockopt(link,SOL_SOCKET,SO_NOSIGPIPE,&on,sizeof(on));setsockopt(link,SOL_SOCKET,SO_RCVBUF,&room,sizeof(room));
    _waiting.clear();
    __weak LiveChannel *weakSelf=self;
    _reading=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,(uintptr_t)link,0,_queue);
    dispatch_source_set_event_handler(_reading,^{@autoreleasepool{[weakSelf readFrom:link];}});
    dispatch_source_set_cancel_handler(_reading,^{close(link);});
    _link=link;
    dispatch_resume(_reading);
}
- (void)readFrom:(int)link {
    if(_link.load()!=link)return;
    for(;;){
        const size_t before=_waiting.size();
        _waiting.resize(before+(1<<16));
        const ssize_t got=recv(link,_waiting.data()+before,1<<16,0);
        _waiting.resize(before+(size_t)std::max<ssize_t>(got,0));
        if(got<0 && errno==EINTR)continue;
        if(got<0 && (errno==EAGAIN || errno==EWOULDBLOCK))break;
        if(got<=0){[self drop];return;}
    }
    size_t at=0;
    while(_waiting.size()-at>=4){
        uint32_t size;memcpy(&size,_waiting.data()+at,4);size=ntohl(size);
        if(size>4u<<20){[self drop];return;}
        if(_waiting.size()-at<4+(size_t)size)break;
        NSData *message=[NSData dataWithBytes:_waiting.data()+at+4 length:size];
        at+=4+(size_t)size;
        if(void (^take)(NSData *)=self.received)take(message);
        if(_link.load()!=link)return;
    }
    _waiting.erase(_waiting.begin(),_waiting.begin()+(ptrdiff_t)at);
}
- (void)drop {
    _link=-1;
    if(_reading){dispatch_source_cancel(_reading);_reading=nil;}
}
- (void)send:(NSData *)message {
    dispatch_async(_queue,^{
        const int link=self->_link.load();
        if(link<0)return;
        NSMutableData *whole=[NSMutableData dataWithCapacity:message.length+4];
        const uint32_t size=htonl((uint32_t)message.length);
        [whole appendBytes:&size length:4];[whole appendData:message];
        const uint8_t *bytes=(const uint8_t *)whole.bytes;size_t left=whole.length;
        while(left){
            const ssize_t sent=::send(link,bytes,left,0);
            if(sent>0){bytes+=sent;left-=(size_t)sent;continue;}
            if(sent<0 && errno==EINTR)continue;
            struct pollfd room={link,POLLOUT,0};
            if(sent<0 && (errno==EAGAIN || errno==EWOULDBLOCK) && poll(&room,1,100)>0)continue;
            // Half a message would spoil all that follow.
            [self drop];return;
        }
    });
}
- (void)close {
    if(_accepting){dispatch_source_cancel(_accepting);_accepting=nil;}
    dispatch_async(_queue,^{[self drop];});
    if(_path)unlink(_path.fileSystemRepresentation);
}
- (void)dealloc {
    if(_accepting)dispatch_source_cancel(_accepting);
    if(_reading)dispatch_source_cancel(_reading);
    if(_path)unlink(_path.fileSystemRepresentation);
}
@end
