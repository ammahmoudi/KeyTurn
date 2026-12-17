#import "mac_delegate.h"

int main() {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) KeyTurnDelegate *delegate = [KeyTurnDelegate new];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
