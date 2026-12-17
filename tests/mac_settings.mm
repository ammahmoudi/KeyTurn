#import "mac_delegate.h"
#include "recent.hpp"

// Exercise the real AppKit controls without registering a system shortcut or writing preferences.
NSView *findControl(NSView *view, NSString *label) {
    if ([view isKindOfClass:NSControl.class] && [view.accessibilityLabel isEqualToString:label]) return view;
    for (NSView *child in view.subviews) {
        if (NSView *found = findControl(child, label)) return found;
    }
    return nil;
}

int main() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        KeyTurnDelegate *delegate = [KeyTurnDelegate new];
        NSWindow *window = [delegate buildSettings];
        [delegate loadLayouts];
        [delegate refreshSettings];
        [window makeKeyAndOrderFront:nil];
        [window displayIfNeeded];
        NSView *body = window.contentView;
        NSPopUpButton *action = (NSPopUpButton *)findControl(body, @"What to fix");
        NSPopUpButton *words = (NSPopUpButton *)findControl(body, @"Maximum words in a recent phrase");
        NSSwitch *toggle = (NSSwitch *)findControl(body, @"Switch layout after correction");
        if (!action || !words || !toggle || !words.window || words.visibleRect.size.width < 40) {
            NSLog(@"Missing controls in Recent phrase");
            return 1;
        }
        NSBitmapImageRep *image = [body bitmapImageRepForCachingDisplayInRect:body.bounds];
        [body cacheDisplayInRect:body.bounds toBitmapImageRep:image];
        if (![[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
            writeToFile:@"mac-settings.png" atomically:YES]) return 1;

        [words selectItemAtIndex:0];
        toggle.state = NSControlStateValueOff;
        [action selectItemWithTag:static_cast<NSInteger>(keyturn::Mode::Clipboard)];
        [action sendAction:action.action to:action.target];
        [window displayIfNeeded];
        if (words.window && !words.hiddenOrHasHiddenAncestor) {
            NSLog(@"Clipboard mode must hide the phrase limit");
            return 1;
        }
        [window performClose:nil];
        [window orderFront:nil];
        [window displayIfNeeded];
        if (action.selectedTag != static_cast<NSInteger>(keyturn::Mode::Phrase) ||
            !words.window || words.hiddenOrHasHiddenAncestor || words.indexOfSelectedItem != 7 ||
            toggle.state != NSControlStateValueOn) {
            NSLog(@"Closing settings must discard unsaved mode, limit and layout switch");
            return 1;
        }
        [window close];
    }
    return 0;
}
