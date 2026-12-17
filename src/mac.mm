#import "mac_delegate.h"
#import <Carbon/Carbon.h>
#import <ApplicationServices/ApplicationServices.h>

#include "layout.hpp"
#include "recent.hpp"
#include "build_info.h"
#include "github_mark.h"
#include "settings_theme.hpp"

#include <algorithm>
#include <iterator>

namespace {
constexpr UInt32 signature = 0x4b54726e; // KTrn
constexpr UInt32 modifiers[] = {controlKey | optionKey, controlKey | shiftKey, cmdKey | optionKey,
                                cmdKey | shiftKey, controlKey | cmdKey, controlKey | optionKey | shiftKey};
constexpr UInt32 letters[] = {
    kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G,
    kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N,
    kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U,
    kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z
};

NSString *sourceProperty(id source, CFStringRef key) {
    return (__bridge NSString *)TISGetInputSourceProperty((__bridge TISInputSourceRef)source, key);
}

const UCKeyboardLayout *keyboardData(id source) {
    auto data = static_cast<CFDataRef>(TISGetInputSourceProperty((__bridge TISInputSourceRef)source,
                                                                 kTISPropertyUnicodeKeyLayoutData));
    return data ? reinterpret_cast<const UCKeyboardLayout *>(CFDataGetBytePtr(data)) : nullptr;
}

struct Commands {
    CGKeyCode copy = kVK_ANSI_C;
    CGKeyCode paste = kVK_ANSI_V;
};

void mapKeyboard(const UCKeyboardLayout *data, UInt32 keyboardType, keyturn::Layout& layout, Commands& commands) {
    constexpr UInt32 layers[] = {0, shiftKey, optionKey, shiftKey | optionKey, cmdKey};
    for (UInt16 key = 0; key <= kVK_JIS_Underscore; ++key) {
        if (key == kVK_Return || key == kVK_Tab || key == kVK_Space ||
            (key > kVK_ANSI_Grave && key < kVK_JIS_Yen)) continue;
        for (size_t layer = 0; layer < std::size(layers); ++layer) {
            UInt32 dead = 0;
            UniChar text[16];
            UniCharCount length = 0;
            if (UCKeyTranslate(data, key, kUCKeyActionDown, layers[layer] >> 8, keyboardType,
                               0, &dead, std::size(text), &length, text) != noErr || dead || !length) continue;
            if (layers[layer] == cmdKey) {
                // Command shortcuts need not be at the US positions (e.g. Dvorak).
                if (length == 1 && text[0] == 'c') commands.copy = key;
                if (length == 1 && text[0] == 'v') commands.paste = key;
                continue;
            }
            bool printable = true;
            for (UniCharCount i = 0; i < length; ++i) {
                if ([NSCharacterSet.controlCharacterSet characterIsMember:text[i]] ||
                    [NSCharacterSet.whitespaceAndNewlineCharacterSet characterIsMember:text[i]]) {
                    printable = false;
                    break;
                }
            }
            if (printable) layout.keys[layer * 128 + key].assign(text, text + length);
        }
    }
}

bool modifiersDown() {
    return CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState) &
           (kCGEventFlagMaskControl | kCGEventFlagMaskAlternate | kCGEventFlagMaskCommand | kCGEventFlagMaskShift);
}

bool sendCommand(pid_t pid, CGKeyCode key) {
    CGEventRef down = CGEventCreateKeyboardEvent(nullptr, key, true);
    CGEventRef up = CGEventCreateKeyboardEvent(nullptr, key, false);
    const bool ready = down && up;
    if (ready) {
        CGEventSetFlags(down, kCGEventFlagMaskCommand);
        CGEventSetFlags(up, kCGEventFlagMaskCommand);
        CGEventPostToPid(pid, down);
        CGEventPostToPid(pid, up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
    return ready;
}

id attribute(AXUIElementRef element, CFStringRef name) {
    CFTypeRef value = nullptr;
    if (AXUIElementCopyAttributeValue(element, name, &value) != kAXErrorSuccess) return nil;
    return CFBridgingRelease(value);
}

id focusedField(pid_t pid) {
    if (pid <= 0 || NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != pid) return nil;
    AXUIElementRef app = AXUIElementCreateApplication(pid);
    AXUIElementSetMessagingTimeout(app, 0.3f);
    id field = attribute(app, kAXFocusedUIElementAttribute);
    CFRelease(app);
    if (!field) return nil;
    AXUIElementRef element = (__bridge AXUIElementRef)field;
    AXUIElementSetMessagingTimeout(element, 0.3f);

    // Check before reading even the selected text. Ordinary fields may have no subrole.
    CFTypeRef subrole = nullptr;
    AXError error = AXUIElementCopyAttributeValue(element, kAXSubroleAttribute, &subrole);
    if (error == kAXErrorAttributeUnsupported || error == kAXErrorNoValue) return field;
    if (error != kAXErrorSuccess) return nil;
    const bool secure = CFEqual(subrole, kAXSecureTextFieldSubrole);
    CFRelease(subrole);
    return secure ? nil : field;
}

NSString *selectedText(id field) {
    if (!field) return nil;
    id text = attribute((__bridge AXUIElementRef)field, kAXSelectedTextAttribute);
    return [text isKindOfClass:NSString.class] ? text : nil;
}

bool selectedRange(id field, CFRange& range) {
    id value = attribute((__bridge AXUIElementRef)field, kAXSelectedTextRangeAttribute);
    return value && CFGetTypeID((__bridge CFTypeRef)value) == AXValueGetTypeID() &&
           AXValueGetValue((__bridge AXValueRef)value, kAXValueTypeCFRange, &range);
}

bool setSelectedRange(id field, CFRange range) {
    AXValueRef value = AXValueCreate(kAXValueTypeCFRange, &range);
    if (!value) return false;
    AXError error = AXUIElementSetAttributeValue((__bridge AXUIElementRef)field, kAXSelectedTextRangeAttribute, value);
    CFRelease(value);
    return error == kAXErrorSuccess;
}

NSString *textForRange(id field, CFRange range) {
    AXValueRef parameter = AXValueCreate(kAXValueTypeCFRange, &range);
    if (!parameter) return nil;
    CFTypeRef value = nullptr;
    AXError error = AXUIElementCopyParameterizedAttributeValue((__bridge AXUIElementRef)field,
        kAXStringForRangeParameterizedAttribute, parameter, &value);
    CFRelease(parameter);
    if (error != kAXErrorSuccess) return nil;
    NSString *text = CFBridgingRelease(value);
    return [text isKindOfClass:NSString.class] && text.length == static_cast<NSUInteger>(range.length) ? text : nil;
}

NSString *recentText(id field, CFIndex caret, keyturn::Mode mode, int phraseWords) {
    if (caret <= 0 || caret == NSNotFound) return nil;
    const CFIndex length = std::min<CFIndex>(caret, keyturn::contextLimit);
    NSString *context = textForRange(field, CFRangeMake(caret - length, length));
    if (!context) return nil;
    char16_t buffer[keyturn::contextLimit];
    [context getCharacters:reinterpret_cast<unichar *>(buffer) range:NSMakeRange(0, context.length)];
    const auto start = keyturn::recentStart({buffer, context.length}, mode, phraseWords);
    return start == std::u16string_view::npos ? nil : [context substringFromIndex:start];
}

// Pasteboard items from another owner expire on Copy. Materialize all representations first.
NSArray<NSPasteboardItem *> *snapshot(NSPasteboard *board) {
    NSArray<NSPasteboardItem *> *items = board.pasteboardItems;
    if (!items) return nil;
    NSMutableArray *saved = [NSMutableArray arrayWithCapacity:items.count];
    for (NSPasteboardItem *item in items) {
        NSPasteboardItem *clone = [NSPasteboardItem new];
        for (NSPasteboardType type in item.types) {
            NSData *data = [item dataForType:type];
            if (!data || ![clone setData:data forType:type]) return nil;
        }
        [saved addObject:clone];
    }
    return saved;
}

void after(int milliseconds, dispatch_block_t action) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, milliseconds * NSEC_PER_MSEC), dispatch_get_main_queue(), action);
}

void addMode(NSPopUpButton *picker, keyturn::Mode mode, NSString *name, NSString *detail) {
    [picker addItemWithTitle:name];
    NSMenuItem *item = picker.lastItem;
    item.tag = static_cast<NSInteger>(mode);
    item.representedObject = name;
    NSMutableAttributedString *title = [[NSMutableAttributedString alloc] initWithString:name
        attributes:@{NSFontAttributeName: [NSFont menuFontOfSize:0]}];
    [title appendAttributedString:[[NSAttributedString alloc] initWithString:[@"\n" stringByAppendingString:detail]
        attributes:@{NSFontAttributeName: [NSFont systemFontOfSize:12]}]];
    item.attributedTitle = title;
    item.accessibilityHelp = detail;
}

namespace theme = keyturn::theme;
constexpr CGFloat cardWidth = theme::width - 2 * theme::margin;
constexpr CGFloat rowWidth = cardWidth - 2 * theme::inset;
constexpr CGFloat indent = 32;

NSColor *color(unsigned rgb, NSColor *systemColor) {
    NSColor *light = [NSColor colorWithSRGBRed:(rgb >> 16) / 255.0 green:((rgb >> 8) & 255) / 255.0
                                        blue:(rgb & 255) / 255.0 alpha:1];
    return [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *appearance) {
        return [appearance.name isEqualToString:NSAppearanceNameAqua] ? light : systemColor;
    }];
}

NSTextField *paragraph(CGFloat width = rowWidth - indent) {
    NSTextField *label = [NSTextField wrappingLabelWithString:@""];
    label.preferredMaxLayoutWidth = width;
    [label.widthAnchor constraintEqualToConstant:width].active = YES;
    label.textColor = color(theme::secondary, NSColor.secondaryLabelColor);
    return label;
}

NSStackView *row(NSArray<NSView *> *views) {
    NSStackView *stack = [NSStackView stackViewWithViews:views];
    stack.orientation = NSUserInterfaceLayoutOrientationHorizontal;
    stack.alignment = NSLayoutAttributeCenterY;
    stack.spacing = 8;
    return stack;
}
} // namespace

@interface SettingsCard : NSStackView
@end

@implementation SettingsCard
- (void)drawRect:(NSRect)dirty {
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 0.5, 0.5)
                                                       xRadius:9 yRadius:9];
    static NSColor *fill = color(theme::card, NSColor.controlBackgroundColor);
    static NSColor *edge = color(theme::edge, NSColor.separatorColor);
    [fill setFill];
    [path fill];
    [edge setStroke];
    [path stroke];
    [super drawRect:dirty];
}
@end

namespace {
NSStackView *column(NSStackView *stack, NSArray<NSView *> *views, CGFloat gap) {
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = gap;
    stack.detachesHiddenViews = YES;
    for (NSView *view in views) [stack addArrangedSubview:view];
    return stack;
}

NSStackView *card(NSArray<NSView *> *views) {
    NSStackView *stack = column([SettingsCard new], views, 14);
    stack.edgeInsets = NSEdgeInsetsMake(16, theme::inset, 16, theme::inset);
    return stack;
}

NSBox *divider() {
    NSBox *line = [NSBox new];
    line.boxType = NSBoxSeparator;
    [line.widthAnchor constraintEqualToConstant:rowWidth].active = YES;
    return line;
}

NSStackView *line(NSArray<NSView *> *views, CGFloat width = rowWidth) {
    NSStackView *stack = row(views);
    [stack.widthAnchor constraintEqualToConstant:width].active = YES;
    return stack;
}

NSStackView *setting(NSString *symbol, NSString *title, NSView *control) {
    NSImageView *icon = [NSImageView imageViewWithImage:
        [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil]];
    icon.contentTintColor = color(theme::accent, NSColor.controlAccentColor);
    [icon.widthAnchor constraintEqualToConstant:20].active = YES;
    NSTextField *label = [NSTextField labelWithString:title];
    label.font = [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
    label.textColor = color(theme::ink, NSColor.labelColor);
    NSStackView *stack = line(@[icon, label, [NSView new], control]);
    [stack setCustomSpacing:12 afterView:icon];
    [stack.heightAnchor constraintGreaterThanOrEqualToConstant:28].active = YES;
    return stack;
}

NSStackView *detail(NSView *view) {
    NSStackView *stack = row(@[view]);
    stack.edgeInsets = NSEdgeInsetsMake(0, indent, 0, 0);
    return stack;
}
} // namespace


static OSStatus handleHotKey(EventHandlerCallRef, EventRef event, void *context) {
    EventHotKeyID keyID{};
    if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof keyID,
                          nullptr, &keyID) != noErr || keyID.signature != signature) return eventNotHandledErr;
    [(__bridge KeyTurnDelegate *)context hotKeyPressed:GetEventKind(event) == kEventHotKeyPressed];
    return noErr;
}

@implementation KeyTurnDelegate {
    NSStatusItem *_item;
    NSMenuItem *_menuStatus;
    NSString *_message;
    NSWindow *_window;
    NSPopUpButton *_modifierPicker, *_letterPicker, *_actionPicker, *_wordPicker;
    NSStackView *_wordLimit, *_hint;
    NSButton *_permission;
    NSSwitch *_switchLayout;
    NSTextField *_switchState;
    keyturn::Mode _mode;
    int _words;
    NSTextField *_instructions, *_layoutNames, *_status;
    EventHotKeyRef _hotKey;
    EventHandlerRef _handler;
    NSInteger _modifier, _letter;
    NSArray *_sources;
    std::vector<keyturn::Layout> _layouts;
    std::vector<Commands> _commands;
    UInt32 _keyboardType;
    BOOL _reloadPending, _held, _busy;

    // Only one conversion can own the clipboard at a time.
    BOOL _manual;
    size_t _active;
    pid_t _pid;
    id _field;
    NSString *_selection;
    CFRange _range;
    BOOL _hasRange, _autoSelected;
    NSArray<NSPasteboardItem *> *_saved;
    NSInteger _beforeCopy, _ownedChange;
    NSTimeInterval _deadline;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    _item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    _item.button.image = [NSImage imageWithSystemSymbolName:@"keyboard" accessibilityDescription:@"KeyTurn"];
    _item.button.toolTip = @"KeyTurn";
    NSMenu *menu = [NSMenu new];
    _menuStatus = [menu addItemWithTitle:@"KeyTurn" action:nullptr keyEquivalent:@""];
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItemWithTitle:@"KeyTurn Settings…" action:@selector(showSettings:) keyEquivalent:@","].target = self;
    [menu addItemWithTitle:@"Quit KeyTurn" action:@selector(terminate:) keyEquivalent:@"q"].target = NSApp;
    _item.menu = menu;

    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([defaults objectForKey:@"clipboardOnly"]) {
        if (![defaults objectForKey:@"mode"] && [defaults boolForKey:@"clipboardOnly"])
            [defaults setInteger:static_cast<NSInteger>(keyturn::Mode::Clipboard) forKey:@"mode"];
        [defaults removeObjectForKey:@"clipboardOnly"];
    }
    [defaults registerDefaults:@{@"letter": @10, @"mode": @(static_cast<NSInteger>(keyturn::Mode::Word)),
                                 @"phraseWords": @(keyturn::defaultPhraseWords), @"switchLayout": @YES}];
    _modifier = [defaults integerForKey:@"modifier"];
    _letter = [defaults integerForKey:@"letter"];
    if (static_cast<size_t>(_modifier) >= std::size(modifiers)) _modifier = 0;
    if (static_cast<size_t>(_letter) >= std::size(letters)) _letter = 10;
    [self buildSettings];
    [self loadLayouts];
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(layoutsChanged:)
        name:(__bridge NSString *)kTISNotifyEnabledKeyboardInputSourcesChanged object:nil];
    const EventTypeSpec events[] = {{kEventClassKeyboard, kEventHotKeyPressed},
                                    {kEventClassKeyboard, kEventHotKeyReleased}};
    InstallApplicationEventHandler(handleHotKey, std::size(events), events, (__bridge void *)self, &_handler);
    [self registerShortcut];
    [self refreshSettings];
    if (![defaults boolForKey:@"shownSettings"] && ![NSProcessInfo.processInfo.arguments containsObject:@"--background"])
        [self showSettings:nil];
}

- (NSWindow *)buildSettings {
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, theme::width, 480)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:YES];
    _window.title = @"KeyTurn";
    _window.delegate = self;
    _window.backgroundColor = color(theme::canvas, NSColor.windowBackgroundColor);
    _window.titlebarAppearsTransparent = YES;
    _window.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
    _window.releasedWhenClosed = NO;
    _modifierPicker = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    [_modifierPicker addItemsWithTitles:@[@"Control + Option", @"Control + Shift", @"Command + Option",
                                           @"Command + Shift", @"Control + Command", @"Control + Option + Shift"]];
    [_modifierPicker selectItemAtIndex:_modifier];
    _modifierPicker.accessibilityLabel = @"Shortcut modifiers";
    _letterPicker = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    for (char c = 'A'; c <= 'Z'; ++c) [_letterPicker addItemWithTitle:[NSString stringWithFormat:@"%c", c]];
    [_letterPicker selectItemAtIndex:_letter];
    _letterPicker.accessibilityLabel = @"Shortcut key, US keyboard position";
    _modifierPicker.toolTip = _letterPicker.toolTip = @"Press and release the shortcut. Letters follow US keyboard positions.";
    [_letterPicker.widthAnchor constraintEqualToConstant:theme::keyWidth].active = YES;
    NSStackView *shortcut = line(@[_modifierPicker, [NSTextField labelWithString:@"+"], _letterPicker], theme::fieldWidth);
    _actionPicker = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    addMode(_actionPicker, keyturn::Mode::Word, @"Last word", @"Fix the word before the cursor.");
    addMode(_actionPicker, keyturn::Mode::Phrase, @"Recent phrase", @"Fix recent words up to your word limit.");
    addMode(_actionPicker, keyturn::Mode::Sentence, @"Current sentence", @"Fix text back to the last sentence break.");
    addMode(_actionPicker, keyturn::Mode::Line, @"Current line", @"Fix this line, even across sentences.");
    addMode(_actionPicker, keyturn::Mode::Selection, @"Selection only", @"Replace only the text you select.");
    addMode(_actionPicker, keyturn::Mode::Clipboard, @"Clipboard only", @"Correct copied text for you to paste.");
    if (![_actionPicker selectItemWithTag:[NSUserDefaults.standardUserDefaults integerForKey:@"mode"]])
        [_actionPicker selectItemAtIndex:0];
    // Keep the two-line titles in the menu and show just the name when closed.
    NSPopUpButtonCell *cell = (NSPopUpButtonCell *)_actionPicker.cell;
    cell.usesItemFromMenu = NO;
    cell.menuItem = [[NSMenuItem alloc] initWithTitle:_actionPicker.selectedItem.representedObject
                                              action:nullptr keyEquivalent:@""];
    _mode = static_cast<keyturn::Mode>(_actionPicker.selectedItem.tag);
    [_actionPicker.widthAnchor constraintEqualToConstant:theme::fieldWidth].active = YES;
    _actionPicker.accessibilityLabel = @"What to fix";
    _wordPicker = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    for (int words = 1; words <= keyturn::maxPhraseWords; ++words)
        [_wordPicker addItemWithTitle:[NSString stringWithFormat:@"%d", words]];
    const NSInteger words = [NSUserDefaults.standardUserDefaults integerForKey:@"phraseWords"];
    [_wordPicker selectItemAtIndex:std::clamp<NSInteger>(words, 1, keyturn::maxPhraseWords) - 1];
    _wordPicker.accessibilityLabel = @"Maximum words in a recent phrase";
    _words = static_cast<int>(_wordPicker.indexOfSelectedItem + 1);
    [_wordPicker.widthAnchor constraintEqualToConstant:theme::keyWidth].active = YES;
    _wordLimit = detail(line(@[[NSTextField labelWithString:@"Maximum words"], [NSView new], _wordPicker],
                             rowWidth - indent));
    _instructions = paragraph();
    _hint = detail(_instructions);
    _permission = [NSButton buttonWithTitle:@"Allow Accessibility…" target:self action:@selector(requestAccess:)];
    NSButton *keyboard = [NSButton buttonWithTitle:@"Manage keyboards" target:self action:@selector(openKeyboard:)];
    keyboard.bordered = NO;
    keyboard.contentTintColor = color(theme::accent, NSColor.linkColor);
    _layoutNames = paragraph();
    _switchLayout = [NSSwitch new];
    _switchLayout.accessibilityLabel = @"Switch layout after correction";
    _switchLayout.state = [NSUserDefaults.standardUserDefaults boolForKey:@"switchLayout"]
        ? NSControlStateValueOn : NSControlStateValueOff;
    _switchState = [NSTextField labelWithString:@""];
    _switchState.textColor = color(theme::secondary, NSColor.secondaryLabelColor);
    for (NSControl *control in @[_modifierPicker, _letterPicker, _actionPicker, _wordPicker, _switchLayout]) {
        control.target = self;
        control.action = @selector(editSettings:);
    }
    NSImage *person = [NSImage imageWithSystemSymbolName:@"person.crop.circle"
                               accessibilityDescription:@"Creator website"];
    NSButton *website = [NSButton buttonWithImage:person target:self action:@selector(openWebsite:)];
    website.bordered = NO;
    website.toolTip = website.accessibilityLabel = @KEYTURN_AUTHOR " · mamood.ir";
    NSTextField *release = [NSTextField labelWithString:@KEYTURN_RELEASE];
    release.font = [NSFont systemFontOfSize:12];
    release.textColor = NSColor.secondaryLabelColor;
    NSImage *mark = [[NSImage alloc] initWithData:[NSData dataWithBytes:githubMark length:sizeof(githubMark)]];
    mark.size = NSMakeSize(18, 18);
    [mark setTemplate:YES];
    NSButton *repo = [NSButton buttonWithImage:mark target:self action:@selector(openRepository:)];
    repo.bordered = NO;
    repo.toolTip = repo.accessibilityLabel = @"KeyTurn on GitHub";
    for (NSButton *link in @[website, repo]) {
        [link.widthAnchor constraintEqualToConstant:32].active = YES;
        [link.heightAnchor constraintEqualToConstant:32].active = YES;
    }
    NSTextField *title = [NSTextField labelWithString:@"Settings"];
    title.font = [NSFont systemFontOfSize:22 weight:NSFontWeightSemibold];
    title.textColor = color(theme::ink, NSColor.labelColor);
    NSStackView *header = line(@[title, [NSView new], release, website, repo], cardWidth);
    NSStackView *correction = card(@[setting(@"keyboard", @"Shortcut", shortcut), divider(),
        setting(@"pencil", @"What to fix", _actionPicker), _wordLimit, _hint, _permission]);
    NSStackView *keyboards = card(@[setting(@"globe", @"Keyboard order", keyboard), detail(_layoutNames), divider(),
        setting(@"arrow.left.arrow.right", @"Switch layout after correction", row(@[_switchState, _switchLayout]))]);
    _status = paragraph(cardWidth - 224);
    NSButton *cancel = [NSButton buttonWithTitle:@"Cancel" target:_window action:@selector(performClose:)];
    NSButton *save = [NSButton buttonWithTitle:@"Save" target:self action:@selector(saveSettings:)];
    for (NSButton *button in @[cancel, save]) {
        button.controlSize = NSControlSizeLarge;
        [button.widthAnchor constraintEqualToConstant:104].active = YES;
    }
    cancel.keyEquivalent = @"\033";
    save.keyEquivalent = @"\r";
    _window.defaultButtonCell = (NSButtonCell *)save.cell;
    NSStackView *footer = line(@[_status, cancel, save], cardWidth);
    NSStackView *stack = column([NSStackView new], @[header, correction, keyboards, footer], theme::cardGap);
    stack.edgeInsets = NSEdgeInsetsMake(12, theme::margin, 20, theme::margin);
    _window.contentView = stack;
    _window.initialFirstResponder = _modifierPicker;
    return _window;
}

- (void)showSettings:(id)sender {
    [NSUserDefaults.standardUserDefaults setBool:YES forKey:@"shownSettings"];
    [self refreshSettings];
    if (!_window.visible) [_window center];
    [NSApp activateIgnoringOtherApps:YES];
    [_window makeKeyAndOrderFront:nil];
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
    [self showSettings:nil];
    return YES;
}

- (void)applicationDidBecomeActive:(NSNotification *)notification {
    [self refreshSettings];
}

- (void)requestAccess:(id)sender {
    NSDictionary *prompt = @{(__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES};
    if (!AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)prompt)) {
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
            @"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"]];
    }
    [self refreshSettings];
}

- (void)openWebsite:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@KEYTURN_WEBSITE]];
}

- (void)openRepository:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@KEYTURN_REPOSITORY]];
}

- (void)openKeyboard:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.keyboard"]];
}

- (void)editSettings:(id)sender {
    NSPopUpButtonCell *cell = (NSPopUpButtonCell *)_actionPicker.cell;
    cell.menuItem.title = _actionPicker.selectedItem.representedObject;
    _actionPicker.needsDisplay = YES;
    [self setStatus:nil];
}

- (void)windowWillClose:(NSNotification *)notification {
    [_modifierPicker selectItemAtIndex:_modifier];
    [_letterPicker selectItemAtIndex:_letter];
    [_actionPicker selectItemWithTag:static_cast<NSInteger>(_mode)];
    [_wordPicker selectItemAtIndex:_words - 1];
    _switchLayout.state = [NSUserDefaults.standardUserDefaults boolForKey:@"switchLayout"]
        ? NSControlStateValueOn : NSControlStateValueOff;
    [self editSettings:nil];
}

- (void)saveSettings:(id)sender {
    if (![self registerShortcut]) return;
    _mode = static_cast<keyturn::Mode>(_actionPicker.selectedItem.tag);
    _words = static_cast<int>(_wordPicker.indexOfSelectedItem + 1);
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    [defaults setInteger:static_cast<NSInteger>(_mode) forKey:@"mode"];
    [defaults setInteger:_words forKey:@"phraseWords"];
    [defaults setBool:_switchLayout.state == NSControlStateValueOn forKey:@"switchLayout"];
    [_window performClose:nil];
}

- (BOOL)registerShortcut {
    const NSInteger modifier = _modifierPicker.indexOfSelectedItem;
    const NSInteger letter = _letterPicker.indexOfSelectedItem;
    if (_hotKey && modifier == _modifier && letter == _letter) return YES;
    EventHotKeyRef replacement = nullptr;
    if (!_handler || RegisterEventHotKey(letters[letter], modifiers[modifier], {signature, 1},
        GetApplicationEventTarget(), kEventHotKeyExclusive, &replacement) != noErr) {
        [_modifierPicker selectItemAtIndex:_modifier];
        [_letterPicker selectItemAtIndex:_letter];
        [self setStatus:_hotKey ? @"Shortcut unavailable. Your previous shortcut is still active." : nil];
        return NO;
    }
    if (_hotKey) UnregisterEventHotKey(_hotKey);
    _hotKey = replacement;
    _held = NO;
    _modifier = modifier;
    _letter = letter;
    [NSUserDefaults.standardUserDefaults setInteger:modifier forKey:@"modifier"];
    [NSUserDefaults.standardUserDefaults setInteger:letter forKey:@"letter"];
    return YES;
}

- (void)setStatus:(NSString *)message {
    _message = message;
    [self refreshSettings];
}

- (void)refreshSettings {
    const auto mode = static_cast<keyturn::Mode>(_actionPicker.selectedItem.tag);
    _wordLimit.hidden = mode != keyturn::Mode::Phrase;
    _hint.hidden = !_wordLimit.hidden;
    _switchState.stringValue = _switchLayout.state == NSControlStateValueOn ? @"On" : @"Off";
    const BOOL trusted = AXIsProcessTrusted();
    _permission.hidden = mode == keyturn::Mode::Clipboard || trusted;
    NSString *shortcut = [NSString stringWithFormat:@"%@ + %@", [_modifierPicker itemTitleAtIndex:_modifier],
                                                     [_letterPicker itemTitleAtIndex:_letter]];
    switch (mode) {
        case keyturn::Mode::Word:
            _instructions.stringValue = @"Fix the last word before the cursor. If you select text, KeyTurn fixes that instead.";
            break;
        case keyturn::Mode::Phrase:
            break;
        case keyturn::Mode::Sentence:
            _instructions.stringValue = @"Fix text back to a sentence ending, line break, tab or change of script. Selected text takes priority.";
            break;
        case keyturn::Mode::Line:
            _instructions.stringValue = @"Fix this line up to the cursor. Stop at a line break, tab or change of script.";
            break;
        case keyturn::Mode::Selection:
            _instructions.stringValue = @"Select text in an editable field first. KeyTurn replaces it as plain text.";
            break;
        case keyturn::Mode::Clipboard:
            _instructions.stringValue = @"Copy text, press the shortcut, then paste the corrected plain text. No Accessibility access needed.";
            break;
    }
    NSString *message = _message;
    if (!_hotKey) message = @"Shortcut unavailable. Choose a different combination.";
    else if (_layouts.size() < 2) message = @"Add at least two keyboard layouts in Keyboard Settings. Input methods are not supported.";
    NSString *access = @"Allow Accessibility for automatic replacement or choose Clipboard only.";
    _menuStatus.title = message ? message : ((!trusted && _mode != keyturn::Mode::Clipboard)
        ? access : [@"Ready: " stringByAppendingString:shortcut]);
    _status.stringValue = message ? message : (_permission.hidden ? @"Runs in the menu bar." : access);
    [_window setContentSize:_window.contentView.fittingSize];
}

- (void)layoutsChanged:(NSNotification *)notification {
    if (_busy) _reloadPending = YES;
    else {
        [self loadLayouts];
        [self setStatus:nil];
    }
}

- (void)loadLayouts {
    NSDictionary *filter = @{(__bridge NSString *)kTISPropertyInputSourceType: (__bridge NSString *)kTISTypeKeyboardLayout,
                             (__bridge NSString *)kTISPropertyInputSourceIsSelectCapable: @YES};
    NSArray *enabled = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)filter, false));
    NSMutableArray *sources = [NSMutableArray array];
    NSMutableArray *names = [NSMutableArray array];
    _layouts.clear();
    _commands.clear();
    _layouts.reserve(enabled.count);
    _commands.reserve(enabled.count);
    _keyboardType = LMGetKbdType();
    for (id source in enabled) {
        auto data = keyboardData(source);
        if (!data) continue;
        [sources addObject:source];
        [names addObject:sourceProperty(source, kTISPropertyLocalizedName)];
        mapKeyboard(data, _keyboardType, _layouts.emplace_back(), _commands.emplace_back());
    }
    _sources = sources;
    _layoutNames.stringValue = names.count ? [names componentsJoinedByString:@" → "] : @"No supported layouts";
    _reloadPending = NO;
}

- (size_t)activeLayout {
    id current = CFBridgingRelease(TISCopyCurrentKeyboardInputSource());
    if (current) {
        NSString *identifier = sourceProperty(current, kTISPropertyInputSourceID);
        for (size_t i = 0; i < _sources.count; ++i)
            if ([identifier isEqualToString:sourceProperty(_sources[i], kTISPropertyInputSourceID)]) return i;
    }
    return NSNotFound;
}

- (BOOL)sameField {
    id field = focusedField(_pid);
    return field && CFEqual((__bridge CFTypeRef)_field, (__bridge CFTypeRef)field);
}

- (BOOL)sameSelection {
    CFRange range;
    return [self sameField] &&
           (!_hasRange || (selectedRange(_field, range) && range.location == _range.location &&
                           range.length == _range.length)) &&
           [_selection isEqualToString:selectedText(_field)] &&
           NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier == _pid;
}

- (BOOL)selectRecent {
    // The shortcut may have been held or the clipboard snapshot may have taken time.
    const CFIndex length = static_cast<CFIndex>(_selection.length);
    const CFRange target = CFRangeMake(_range.location - length, length);
    CFRange caret;
    if (![self sameField] || ![_selection isEqualToString:textForRange(_field, target)] ||
        !selectedRange(_field, caret) || caret.length != 0 || caret.location != _range.location ||
        NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != _pid ||
        !setSelectedRange(_field, target)) return NO;
    _range = target;
    _autoSelected = YES;
    return YES;
}

- (void)restoreCaret {
    // Normal Paste collapses the selection. Only undo a selection we still own.
    if (_autoSelected && [self sameSelection])
        setSelectedRange(_field, CFRangeMake(_range.location + _range.length, 0));
    _autoSelected = NO;
}

- (BOOL)restoreClipboard {
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    if (!_saved || board.changeCount != _ownedChange) return YES;
    [board clearContents];
    return !_saved.count || [board writeObjects:_saved];
}

- (void)finish:(NSString *)message {
    [self restoreCaret];
    if (![self restoreClipboard]) message = @"Could not restore the previous clipboard.";
    _saved = nil;
    _field = nil;
    _selection = nil;
    _busy = NO;
    if (_reloadPending) [self loadLayouts];
    [self setStatus:message];
}

- (void)hotKeyPressed:(BOOL)pressed {
    if (_held == pressed) return;
    _held = pressed;
    if (!pressed || _busy) return;
    if (LMGetKbdType() != _keyboardType) [self loadLayouts];
    _manual = _mode == keyturn::Mode::Clipboard;
    if (_layouts.size() < 2 || (!_manual && !AXIsProcessTrusted())) {
        [self setStatus:nil];
        NSBeep();
        return;
    }
    _active = [self activeLayout];
    if (_active == NSNotFound) {
        [self setStatus:@"Switch to a standard keyboard layout first."];
        return;
    }
    _busy = YES;
    _ownedChange = -1;
    _pid = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
    if (!_manual) {
        _field = focusedField(_pid);
        _selection = selectedText(_field);
        _hasRange = _field && selectedRange(_field, _range);
        if (!_selection.length && _hasRange && _range.length == 0 && _mode != keyturn::Mode::Selection) {
            _selection = recentText(_field, _range.location, _mode, _words);
            if (!_selection.length) {
                [self finish:@"No accessible text before the cursor. Select text first or use Clipboard only."];
                return;
            }
        } else if (!_selection.length || (_hasRange && _range.length <= 0)) {
            [self finish:@"No accessible selection. Select text first or use Clipboard only."];
            return;
        }
    }
    _deadline = NSProcessInfo.processInfo.systemUptime + 2.0;
    [self awaitRelease];
}

- (void)awaitRelease {
    if (NSProcessInfo.processInfo.systemUptime >= _deadline) {
        _held = NO;
        [self finish:@"Release the shortcut keys sooner and try again."];
        return;
    }
    if (_held || modifiersDown()) {
        after(12, ^{ [self awaitRelease]; });
        return;
    }
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    _beforeCopy = board.changeCount;
    if (_manual) {
        [self convertText:[board stringForType:NSPasteboardTypeString] change:_beforeCopy];
        return;
    }
    _saved = snapshot(board);
    if (!_saved) {
        [self finish:@"Cannot save this clipboard. Try Clipboard only."];
        return;
    }
    if (_hasRange && _range.length == 0 && ![self selectRecent]) {
        [self finish:@"Could not select the text before the cursor. Select it yourself and try again."];
        return;
    }
    if (![self sameSelection] || _active != [self activeLayout] || _reloadPending || modifiersDown() ||
        _beforeCopy != board.changeCount || !sendCommand(_pid, _commands[_active].copy)) {
        [self finish:@"Copy cancelled. Keep the same text selected and try again."];
        return;
    }
    _deadline = NSProcessInfo.processInfo.systemUptime + 0.8;
    after(15, ^{ [self awaitCopy]; });
}

- (void)awaitCopy {
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    NSInteger change = board.changeCount;
    if (change != _beforeCopy) {
        NSString *text = [board stringForType:NSPasteboardTypeString];
        if (text) {
            if (![_selection isEqualToString:text] || board.changeCount != change) {
                [self finish:@"Clipboard did not match the selection. Nothing was pasted."];
                return;
            }
            _ownedChange = change;
            [self convertText:text change:change];
            return;
        }
    }
    if (NSProcessInfo.processInfo.systemUptime >= _deadline) {
        [self finish:@"No fresh text from Copy. Try Clipboard only."];
        return;
    }
    after(15, ^{ [self awaitCopy]; });
}

- (void)convertText:(NSString *)text change:(NSInteger)change {
    if (!text.length) {
        [self finish:@"Copy some text first."];
        return;
    }
    std::u16string input(text.length, 0);
    [text getCharacters:reinterpret_cast<unichar *>(input.data()) range:NSMakeRange(0, text.length)];
    const auto result = keyturn::convert(input, _layouts, _active);
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    if (_reloadPending || [self activeLayout] != _active || (!_manual && ![self sameSelection]) ||
        modifiersDown() || board.changeCount != change) {
        [self finish:@"Selection, keyboard or clipboard changed. Nothing was pasted."];
        return;
    }
    BOOL changed = input != result.text;
    if (changed) {
        NSString *replacement = [[NSString alloc] initWithCharacters:reinterpret_cast<const unichar *>(result.text.data())
                                                            length:result.text.size()];
        _ownedChange = [board declareTypes:@[NSPasteboardTypeString] owner:nil];
        if (![board setString:replacement forType:NSPasteboardTypeString] || board.changeCount != _ownedChange) {
            if (_manual && board.changeCount == _ownedChange) [board setString:text forType:NSPasteboardTypeString];
            [self finish:@"Could not update the clipboard."];
            return;
        }
        if (!_manual && (![self sameSelection] || [self activeLayout] != _active || _reloadPending ||
                         modifiersDown() || board.changeCount != _ownedChange ||
                         !sendCommand(_pid, _commands[_active].paste))) {
            [self finish:@"Paste cancelled. Keep the same text selected and try again."];
            return;
        }
        if (_autoSelected) {
            _selection = replacement;
            _range.length = static_cast<CFIndex>(replacement.length);
        }
    }
    const size_t target = result.target;
    if (_manual || !changed) {
        [self switchTo:target changed:changed];
    } else {
        // Let the target handle Command-V with the original keyboard layout first.
        after(90, ^{ [self switchTo:target changed:YES]; });
    }
}

- (void)switchTo:(size_t)target changed:(BOOL)changed {
    id source = _sources[target];
    NSString *message;
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"switchLayout"] &&
        (_reloadPending || _pid != NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier ||
         [self activeLayout] != _active || TISSelectInputSource((__bridge TISInputSourceRef)source) != noErr)) {
        message = @"Could not switch the keyboard layout.";
    } else {
        NSString *action = !changed ? @"Text unchanged" : (_manual ? @"Ready to paste" : @"Paste sent");
        message = [NSString stringWithFormat:@"%@ · %@", action, sourceProperty(source, kTISPropertyLocalizedName)];
    }
    if (_manual || !changed) [self finish:message];
    else after(260, ^{ [self finish:message]; });
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    [self restoreCaret];
    [self restoreClipboard];
    if (_hotKey) UnregisterEventHotKey(_hotKey);
    if (_handler) RemoveEventHandler(_handler);
    [NSDistributedNotificationCenter.defaultCenter removeObserver:self];
}
@end
