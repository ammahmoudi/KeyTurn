#import <Cocoa/Cocoa.h>

@interface KeyTurnDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
- (NSWindow *)buildSettings;
- (void)loadLayouts;
- (void)refreshSettings;
- (void)hotKeyPressed:(BOOL)pressed;
@end
