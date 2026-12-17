# KeyTurn

Fix text typed with the wrong keyboard layout, without retyping or translating it. For example, the keys that type `sghl` in US English type `سلام` in Persian.

1. Enable at least two keyboard layouts in your system settings. Launch KeyTurn.
2. Leave the cursor just after the mistyped word, or select exactly what you want to change. Press and release **Ctrl + Alt + K** (**Control + Option + K** on macOS).
3. KeyTurn remaps the physical keys to the next layout. To keep cycling, leave the cursor after the word or reselect the result. Use your editor’s Undo to revert an edit.

**Switch keyboard layout after correction** is on by default on Windows, macOS and Linux/X11. KeyTurn requests the corrected layout so you can keep typing in it. Turn it off to fix the text without changing your active keyboard. On Wayland, switch layouts manually.

## Choose an action

- **Last word** (default): `hello sghl|` becomes `hello سلام|`, where `|` marks the cursor. Trailing spaces stay in place.
- **Recent phrase**: fix up to eight words before the cursor. Stops at a line break, tab, double space, sentence boundary or a change between recognized scripts.
- **Selection only**: always select the exact text first.
- **Clipboard only**: copy text, press the shortcut, and paste manually. The converted plain text replaces the clipboard.

In both cursor modes, an explicit selection takes priority. “Recent” means nearby text, not typing history: KeyTurn looks back up to 256 UTF-16 units when you press the shortcut. It can't tell when words were typed, so use Last word or a selection if the phrase includes older text. The editor must expose a readable caret and allow range selection. If it doesn't, choose Selection only or Clipboard only.

## Desktop support

- **Windows 10/11**: Open the tray icon for settings. Close or save to keep running; right-click to quit. Start at sign-in is optional. Standard Edit fields use native selection replacement. Other editors, including browsers, need Ctrl+C and Ctrl+V. Use Clipboard only in terminals, elevated apps, remote sessions and editors that copy an entire line without a selection.
- **macOS 12+**: Open the keyboard menu-bar icon. Allow Accessibility for automatic replacement; the app must expose selected text through Accessibility. Clipboard only doesn't require Accessibility. Add the app to Login Items for automatic startup. The CI app is ad-hoc signed, not notarized.
- **Linux/X11**: Uses the live XKB groups, XTest, Ctrl+Insert and Ctrl+V. Cursor modes need AT-SPI accessibility enabled in the desktop and editor. Close the window to hide; launch again to reopen settings. Use `keyturn --background` as a startup application. If a desktop loads only one group at a time, configure multiple XKB groups together.
- **Linux/Wayland**: Clipboard only. Assign `keyturn --convert` to a custom shortcut in desktop settings. Copy, trigger the shortcut, focus KeyTurn if needed, then paste manually. Switch the input layout yourself. KeyTurn uses GNOME XKB input sources or the compositor keymap. If necessary, enter a layout list such as `us,ir` and select the source for ambiguous text.

This is a best-effort plain-text utility. Secure fields, games, custom controls, clipboard managers and some web apps can prevent replacement. Don't use it on passwords or sensitive data. Automatic copy/paste temporarily changes the system clipboard and may expose text to clipboard history or sync. KeyTurn tries to restore the previous clipboard; this isn't guaranteed, particularly for non-text formats. On X11 only plain text is restored. Formatting in the edited selection is not preserved.

KeyTurn processes text locally on demand, without recording keystrokes or contacting a server. It prefers the active layout when multiple layouts explain the same input. It cannot reliably reconstruct Caps Lock, dead-key sequences, composed characters, IME input, or mixed-layout text. Unmapped characters pass through. Similar keyboard variants can produce identical output on a step.

## Build

Use CMake 3.20+ with a C++17 compiler. Windows: Visual Studio 2022 Desktop development with C++. macOS: Xcode command line tools. Debian/Ubuntu: `sudo apt install build-essential cmake pkg-config libgtk-3-dev libx11-dev libxtst-dev libxkbcommon-dev xkb-data libatspi2.0-dev at-spi2-core`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --prefix out --config Release
```

Launch `out/KeyTurn.exe`, `out/KeyTurn.app` or `out/bin/keyturn`. To install the Linux launcher, install with `--prefix ~/.local` and put `~/.local/bin` on your PATH. GitHub Actions also packages builds for all three desktops under each workflow run’s **Artifacts**.
