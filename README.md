# KeyTurn

**Fix text typed with the wrong keyboard layout.** Leave the cursor after the word, press the shortcut, and keep typing in the corrected layout.

[Download builds](https://github.com/ammahmoudi/KeyTurn/actions/workflows/build.yml) · [Performance](#performance) · [Build from source](#build-from-source) · Created by [Amirhossein Mahmoudi](https://mamood.ir)

| You typed | You meant | Layouts |
| --- | --- | --- |
| `sghl` | سلام | US English → Persian |
| `ghbdtn` | привет | US English → Russian |

KeyTurn maps the same physical keys to your next installed layout. It doesn't translate, send text to a server, or record your typing history.

## Get started

1. Enable at least two keyboard layouts in your operating system.
2. Open [Native builds](https://github.com/ammahmoudi/KeyTurn/actions/workflows/build.yml), choose a successful **main** run, and download the artifact for your platform. GitHub requires sign-in and repository access. Extract the archive before launching.
3. Run **KeyTurn.exe** on Windows, **KeyTurn.app** on macOS, or **bin/keyturn** on Linux. On macOS and Linux, extract the inner ZIP or tarball first.
4. In an editor, leave the cursor after the mistyped word or select the exact text to fix. Press and release **Ctrl + Alt + K** (**Control + Option + K** on macOS). On Wayland, use the [clipboard workflow](#desktop-support) instead.

**Switch keyboard layout after correction** is on by default. Turn it off to change only the text. If you have more than two layouts, repeat the shortcut to cycle through them. Reselect the result if needed. Use your editor’s Undo to revert the text.

## Settings

| Windows · custom shortcut and Recent phrase | Linux X11 · default shortcut and Last word |
| :---: | :---: |
| ![Windows settings with Alt + Shift + A, US and two Persian layouts](screenshots/windows.png) | ![GTK settings with Ctrl + Alt + K and English and Russian layouts](screenshots/linux.png) |

| Action | What changes |
| --- | --- |
| **Last word** (default) | The word before the cursor. Trailing spaces stay in place. |
| **Recent phrase** | Up to eight words before the cursor. Stops at a sentence boundary, line break, tab, double space or recognized script change. |
| **Selection only** | Only text you explicitly select. |
| **Clipboard only** | Copy text, press the shortcut, then paste the converted plain text yourself. |

A selection takes priority in both cursor modes. “Recent” describes position, not time: KeyTurn examines up to 256 UTF-16 units before the cursor when you press the shortcut. Use Last word or a selection if a phrase might include earlier text you want to keep.

## Desktop support

| Desktop | Settings and startup | Requirements |
| --- | --- | --- |
| Windows 10/11 | Hover over the tray icon to see the active shortcut. Click to edit, then **Save** to apply or **Cancel** to discard. **Manage keyboards** opens Windows language settings. Right-click the tray icon to quit. Optional start at sign-in. | Standard Edit fields support direct replacement. Other apps need Ctrl+C and Ctrl+V. Cursor modes also need an accessible text range. |
| macOS 12+ | Open the keyboard menu-bar icon. Add KeyTurn to Login Items for startup. | Allow Accessibility for automatic replacement. Clipboard only doesn't need it. The packaged app is ad-hoc signed, not notarized. |
| Linux X11 | Close to hide, relaunch to reopen, or use `keyturn --background` at login. | Configure at least two XKB groups together. Automatic replacement uses XTest, Ctrl+Insert and Ctrl+V. Cursor modes require AT-SPI support in the desktop and editor. |
| Linux Wayland | Assign `keyturn --convert` to a custom desktop shortcut. | Clipboard only. Copy text, trigger the shortcut, focus KeyTurn if asked, then paste manually. Switch the keyboard yourself. If detection misses layouts, enter XKB IDs such as `us,ir`. |

### Privacy and compatibility

- Use **Selection only** if your editor doesn't expose the cursor. Use **Clipboard only** in terminals, remote sessions, elevated apps and editors that copy an entire line without a selection.
- Automatic copy/paste temporarily changes the system clipboard. Clipboard history, sync or other clipboard tools may retain that text. Restoration is best-effort; X11 restores plain text only. Avoid sensitive data and password fields.
- Replacement is plain text. Formatting, IME input, dead keys, Caps Lock and mixed layouts can't always be reconstructed. Unmapped characters pass through. Similar keyboard variants can produce the same text on a step.

## Performance

Measured on **KeyTurn v0.4.0, build 7**, Windows 11 Pro x64 (26100), AMD Ryzen 7 7435HS, MSVC 19.42 Release. These are observations from one machine, not limits or cross-platform estimates.

| Measurement | Result |
| --- | ---: |
| Standalone Windows executable | 304.5 KiB |
| Idle private memory | 2.26 MiB |
| Idle working set, including shared pages | 15.60 MiB |
| Process CPU time over 1.05 seconds idle | 0 ms recorded |
| Native text correction, median | 25.6 ms |
| Native text correction, 95th percentile | 31.2 ms |

**Idle:** launched with `--background`, settings hidden, before the first correction. Private bytes measure committed memory specific to the process; the working set includes resident shared libraries. A zero CPU delta means no increase was recorded during this short sample, not that the app never uses CPU.

**Correction:** one warm-up, then 20 runs of `sghl` → `سلام` in a Win32 Edit control. Each run started in US English with Recent phrase and layout switching enabled. Timing ran from releasing Alt + Shift + A to the editor’s `EN_CHANGE` notification. It excludes the subsequent layout switch. Browser, accessibility and clipboard paths can take longer.

<details>
<summary>Measure an idle Windows instance with PowerShell</summary>

With one copy of KeyTurn running in the tray:

```powershell
$p = Get-Process KeyTurn
$cpu = $p.TotalProcessorTime
$timer = [Diagnostics.Stopwatch]::StartNew()
Start-Sleep -Milliseconds 1000
$p.Refresh()
$timer.Stop()
[pscustomobject]@{
    SampleMs      = $timer.Elapsed.TotalMilliseconds
    CpuMs         = ($p.TotalProcessorTime - $cpu).TotalMilliseconds
    PrivateMiB    = $p.PrivateMemorySize64 / 1MB
    WorkingSetMiB = $p.WorkingSet64 / 1MB
    ExecutableKiB = (Get-Item $p.Path).Length / 1KB
}
```

</details>

## Build from source

Use CMake 3.20+ and a C++17 compiler. On Windows, install Visual Studio 2022 with **Desktop development with C++**. On macOS, install the Xcode command line tools. On Debian/Ubuntu:

```sh
sudo apt install build-essential cmake pkg-config libgtk-3-dev libx11-dev libxtst-dev libxkbcommon-dev xkb-data libatspi2.0-dev at-spi2-core
```

From the repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --prefix out --config Release
```

Launch `out/KeyTurn.exe`, `out/KeyTurn.app` or `out/bin/keyturn`. To install the Linux launcher, use `--prefix ~/.local` and put `~/.local/bin` on your PATH.

The settings window shows the application version and build number. GitHub Actions uses its workflow run number for all three artifacts. Local builds default to build 1; pass `-DKEYTURN_BUILD_NUMBER=6` at configure time to set a specific number. Include both numbers and your layout order when [reporting a problem](https://github.com/ammahmoudi/KeyTurn/issues).
