// SPDX-License-Identifier: GPL-3.0-only
// The app's end of the socket. check_channel.py plays the bridge.
#define main includedProductionMain
#include "../Sources/NativePreview.mm"
#undef main

int main() {
    @autoreleasepool {
        auto queue = dispatch_queue_create("local.screamer.channel-test", DISPATCH_QUEUE_SERIAL);
        auto stopped = dispatch_semaphore_create(0);
        __block LiveChannel *channel = nil;
        __block int count = 0;
        channel = [[LiveChannel alloc] initOnQueue:queue received:^(NSData *message) {
            NSDictionary *j = [NSJSONSerialization JSONObjectWithData:message options:0 error:nil];
            NSDictionary *answer = @{@"number": @(++count), @"bytes": @(message.length), @"seq": j[@"seq"] ?: @-1};
            [channel send:[NSJSONSerialization dataWithJSONObject:answer options:0 error:nil]];
            if ([j[@"stop"] boolValue]) dispatch_semaphore_signal(stopped);
        }];
        if (!channel.path || channel.connected) return 1;
        printf("%s\n", channel.path.fileSystemRepresentation);
        fflush(stdout);
        if (dispatch_semaphore_wait(stopped, dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC))) return 2;
        if (!channel.connected) return 3;
        NSString *path = channel.path;
        [channel close];
        dispatch_sync(queue, ^{});
        return channel.connected || [NSFileManager.defaultManager fileExistsAtPath:path] ? 4 : 0;
    }
}
