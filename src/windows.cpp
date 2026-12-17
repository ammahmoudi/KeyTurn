#include "windows_input.hpp"
#include "windows_style.hpp"
#include "build_info.h"

#include <shellapi.h>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
constexpr UINT trayEvent = WM_APP + 1;
constexpr UINT refreshFonts = WM_APP + 2;
const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
const UINT reopen = RegisterWindowMessageW(L"KeyTurn.ShowSettings.1");
constexpr auto settingsKey = L"Software\\KeyTurn";
constexpr auto startupKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT modifiers[] = { MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_SHIFT,
    MOD_ALT | MOD_SHIFT, MOD_CONTROL | MOD_ALT | MOD_SHIFT };
constexpr const wchar_t* labels[] = {L"Ctrl + Alt", L"Ctrl + Shift", L"Alt + Shift", L"Ctrl + Alt + Shift"};

using keyturn::Mode;
struct Action {
    Mode mode;
    const wchar_t* label;
    const wchar_t* description;
    const wchar_t* hint;
};
constexpr Action actions[] = {
    {Mode::Word, L"Last word", L"The word just before the cursor.",
        L"Fix the word before the cursor, or select the exact text to change."},
    {Mode::Phrase, L"Recent phrase", L"Choose how many words to fix.", nullptr},
    {Mode::Sentence, L"Current sentence", L"Since Enter or the last full stop.",
        L"Fix text since the last line break, period, ! or ? without a word count. A selection takes priority."},
    {Mode::Line, L"Current line", L"Since Enter, across sentences.",
        L"Fix this line up to the cursor, including multiple sentences. Stop at a tab or a change of script."},
    {Mode::Selection, L"Selection only", L"Only the text you highlight.",
        L"Select text first, then press the shortcut. Nothing changes without a selection."},
    {Mode::Clipboard, L"Clipboard only", L"Copy first, then paste the result.",
        L"Copy text, press the shortcut, then paste. This replaces the text on your clipboard."}
};

struct Settings {
    DWORD modifier = 0;
    DWORD key = 'K' - 'A';
    Mode mode = Mode::Word;
    DWORD switchLayout = 1;
    int phraseWords = keyturn::defaultPhraseWords;
    UINT vk() const { return key < 26 ? 'A' + key : VK_F1 + key - 26; }
};
Settings current;
int binding = 0;
NOTIFYICONDATAW tray{};
keyturn::SettingsStyle style;
bool startup, statusError, needsLayout;
HWND target, focus;
ULONGLONG deadline;

bool startEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, startupKey, L"KeyTurn", RRF_RT_REG_SZ,
                        nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool setStartup(bool enabled) {
    if (!enabled) return !startEnabled() || !RegDeleteKeyValueW(HKEY_CURRENT_USER, startupKey, L"KeyTurn");
    wchar_t path[MAX_PATH];
    const DWORD len = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!len || len == ARRAYSIZE(path)) return false;
    const std::wstring command = L"\"" + std::wstring(path) + L"\" --background";
    return !RegSetKeyValueW(HKEY_CURRENT_USER, startupKey, L"KeyTurn", REG_SZ, command.c_str(),
                            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
}

void updateTip() {
    wchar_t key[4]{};
    if (current.key < 26) key[0] = static_cast<wchar_t>(current.vk());
    else swprintf_s(key, L"F%d", current.key - 25);
    if (binding) swprintf_s(tray.szTip, L"KeyTurn — %s + %s", labels[current.modifier], key);
    else wcscpy_s(tray.szTip, L"KeyTurn — Choose a shortcut");
}

void addTray(HWND hwnd) {
    tray.cbSize = sizeof(tray);
    tray.hWnd = hwnd;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.uCallbackMessage = trayEvent;
    tray.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_KEYTURN));
    updateTip();
    Shell_NotifyIconW(NIM_ADD, &tray);
}

void notify(const wchar_t* message) {
    tray.uFlags = NIF_INFO;
    tray.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcscpy_s(tray.szInfoTitle, L"KeyTurn");
    wcscpy_s(tray.szInfo, message);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

Settings selection(HWND hwnd) {
    Settings choice;
    choice.modifier = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODIFIERS));
    choice.key = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_KEY));
    choice.mode = actions[ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODE))].mode;
    choice.phraseWords = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_WORD_LIMIT)) + 1;
    choice.switchLayout = IsDlgButtonChecked(hwnd, IDC_SWITCH_LAYOUT) == BST_CHECKED;
    return choice;
}

bool shortcutChanged(const Settings& choice) {
    return current.modifier != choice.modifier || current.key != choice.key;
}

void status(HWND hwnd, const wchar_t* text, bool error = false) {
    statusError = error;
    SetDlgItemTextW(hwnd, IDC_STATUS, text);
    if (error) NotifyWinEvent(EVENT_SYSTEM_ALERT, GetDlgItem(hwnd, IDC_STATUS), OBJID_CLIENT, CHILDID_SELF);
}

void feedback(HWND hwnd) {
    const auto choice = selection(hwnd);
    if (!binding && !shortcutChanged(choice))
        status(hwnd, L"Shortcut in use. Choose another.", true);
    else if (needsLayout)
        status(hwnd, L"Add a second keyboard in Windows.", true);
    else if (shortcutChanged(choice) || current.mode != choice.mode || current.switchLayout != choice.switchLayout ||
             current.phraseWords != choice.phraseWords ||
             startup != (IsDlgButtonChecked(hwnd, IDC_STARTUP) == BST_CHECKED))
        status(hwnd, L"Unsaved changes");
    else
        status(hwnd, L"Runs in the system tray.");
}

void refreshLayouts(HWND hwnd, bool opening) {
    SetDlgItemTextW(hwnd, IDC_LAYOUTS, keyturn::layoutNames().c_str());
    const bool missing = GetKeyboardLayoutList(0, nullptr) < 2;
    if (opening || needsLayout != missing) {
        needsLayout = missing;
        feedback(hwnd);
    }
}

void updateHint(HWND hwnd) {
    const auto& action = actions[ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODE))];
    const bool phrase = action.mode == Mode::Phrase;
    if (!phrase) SetDlgItemTextW(hwnd, IDC_HINT, action.hint);
    ShowWindow(GetDlgItem(hwnd, IDC_HINT), phrase ? SW_HIDE : SW_SHOWNA);
    ShowWindow(GetDlgItem(hwnd, IDC_LIMIT_LABEL), phrase ? SW_SHOWNA : SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, IDC_WORD_LIMIT), phrase ? SW_SHOWNA : SW_HIDE);
}

void showSettings(HWND hwnd) {
    if (IsWindowVisible(hwnd)) {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return;
    }
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_MODIFIERS), current.modifier);
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_KEY), current.key);
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_WORD_LIMIT), current.phraseWords - 1);
    for (int i = 0; i < static_cast<int>(ARRAYSIZE(actions)); ++i)
        if (actions[i].mode == current.mode) ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_MODE), i);
    CheckDlgButton(hwnd, IDC_SWITCH_LAYOUT, current.switchLayout ? BST_CHECKED : BST_UNCHECKED);
    startup = startEnabled();
    CheckDlgButton(hwnd, IDC_STARTUP, startup ? BST_CHECKED : BST_UNCHECKED);
    updateHint(hwnd);
    refreshLayouts(hwnd, true);
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

bool bind(HWND hwnd, const Settings& choice, int id) {
    return RegisterHotKey(hwnd, id, modifiers[choice.modifier] | MOD_NOREPEAT, choice.vk()) != FALSE;
}

void save(HWND hwnd) {
    const Settings choice = selection(hwnd);
    const bool changed = !binding || shortcutChanged(choice);
    const int next = binding == 1 ? 2 : 1;
    if (changed && !bind(hwnd, choice, next)) {
        status(hwnd, L"Shortcut in use. Choose another.", true);
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(GetDlgItem(hwnd, IDC_MODIFIERS)), TRUE);
        return;
    }
    if (!setStartup(IsDlgButtonChecked(hwnd, IDC_STARTUP) == BST_CHECKED) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"Settings", REG_BINARY, &choice, sizeof(choice))) {
        if (changed) UnregisterHotKey(hwnd, next);
        status(hwnd, L"Could not save your settings.", true);
        return;
    }
    if (changed) {
        if (binding) UnregisterHotKey(hwnd, binding);
        binding = next;
    }
    current = choice;
    if (changed) {
        updateTip();
        tray.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &tray);
    }
    ShowWindow(hwnd, SW_HIDE);
}

void initialize(HWND hwnd) {
    style.refresh(hwnd);
    style.fonts(hwnd);
    HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    for (int id : {IDC_WEBSITE, IDC_GITHUB}) {
        TOOLINFOW tool{sizeof(tool)};
        tool.hwnd = hwnd;
        tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.uId = reinterpret_cast<UINT_PTR>(GetDlgItem(hwnd, id));
        tool.lpszText = const_cast<LPWSTR>(id == IDC_WEBSITE ? L"" KEYTURN_AUTHOR L" · mamood.ir" : L"KeyTurn on GitHub");
        SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    for (auto label : labels) ComboBox_AddString(GetDlgItem(hwnd, IDC_MODIFIERS), label);
    SendDlgItemMessageW(hwnd, IDC_KEY, CB_SETMINVISIBLE, 8, 0);
    SendDlgItemMessageW(hwnd, IDC_WORD_LIMIT, CB_SETMINVISIBLE, 8, 0);
    for (int words = 1; words <= keyturn::maxPhraseWords; ++words) {
        wchar_t value[4];
        swprintf_s(value, L"%d", words);
        ComboBox_AddString(GetDlgItem(hwnd, IDC_WORD_LIMIT), value);
    }
    for (int i = 0; i < 37; ++i) {
        wchar_t label[4]{};
        if (i < 26) label[0] = static_cast<wchar_t>('A' + i);
        else swprintf_s(label, L"F%d", i - 25);
        ComboBox_AddString(GetDlgItem(hwnd, IDC_KEY), label);
    }
    const auto picker = GetDlgItem(hwnd, IDC_MODE);
    for (const auto& action : actions) {
        const int row = ComboBox_AddString(picker, action.label);
        ComboBox_SetItemData(picker, row, action.description);
    }
    DWORD size = sizeof(current);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"Settings", RRF_RT_REG_BINARY, nullptr, &current, &size) ||
        (size != sizeof(current) && size != offsetof(Settings, phraseWords) && size != offsetof(Settings, switchLayout)) ||
        current.modifier >= ARRAYSIZE(modifiers) || current.key >= 37 ||
        static_cast<unsigned>(current.mode) >= ARRAYSIZE(actions))
        current = Settings{};
    if (size == offsetof(Settings, switchLayout)) current.switchLayout = 1;
    if (size < sizeof(current) || current.phraseWords < 1 || current.phraseWords > keyturn::maxPhraseWords)
        current.phraseWords = keyturn::defaultPhraseWords;
    if (bind(hwnd, current, 1)) binding = 1;
    addTray(hwnd);
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(tray.hIcon));
}

void openLink(HWND hwnd, const wchar_t* url) {
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        status(hwnd, L"Could not open the link.", true);
}

INT_PTR CALLBACK dialog(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == reopen) { showSettings(hwnd); return TRUE; }
    if (msg == taskbarCreated) { addTray(hwnd); return TRUE; }
    switch (msg) {
    case WM_INITDIALOG:
        initialize(hwnd);
        if (!l || !binding) showSettings(hwnd);
        return TRUE;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(hwnd, &point);
        if (!style.inHeader(hwnd, point)) return FALSE;
        SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, HTCAPTION);
        return TRUE;
    }
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
        style.refresh(hwnd);
        return FALSE;
    case WM_DPICHANGED:
        // Let the dialog manager rescale the controls and base font first.
        PostMessageW(hwnd, refreshFonts, 0, 0);
        return FALSE;
    case refreshFonts:
        style.fonts(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(w) != WA_INACTIVE && IsWindowVisible(hwnd) && !IsIconic(hwnd))
            refreshLayouts(hwnd, false);
        return FALSE;
    case WM_DRAWITEM:
    case WM_ERASEBKGND:
    case WM_CTLCOLORSTATIC:
        return style.paint(hwnd, msg, w, l, statusError);
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(l);
        if (header->code == NM_CUSTOMDRAW) return style.paint(hwnd, msg, w, l, statusError);
        if (header->idFrom != IDC_MANAGE || (header->code != NM_CLICK && header->code != NM_RETURN))
            return FALSE;
        openLink(hwnd, L"ms-settings:regionlanguage");
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_MODIFIERS: case IDC_KEY: case IDC_MODE: case IDC_WORD_LIMIT:
            if (HIWORD(w) == CBN_SELCHANGE) {
                if (LOWORD(w) == IDC_MODE) updateHint(hwnd);
                feedback(hwnd);
            }
            break;
        case IDC_SWITCH_LAYOUT: case IDC_STARTUP:
            if (HIWORD(w) == BN_CLICKED) feedback(hwnd);
            break;
        case IDC_WEBSITE: openLink(hwnd, L"" KEYTURN_WEBSITE); break;
        case IDC_GITHUB: openLink(hwnd, L"" KEYTURN_REPOSITORY); break;
        case IDOK: save(hwnd); break;
        case IDCANCEL: ShowWindow(hwnd, SW_HIDE); break;
        case ID_SETTINGS: showSettings(hwnd); break;
        case ID_QUIT: DestroyWindow(hwnd); break;
        default: return FALSE;
        }
        return TRUE;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return TRUE;
    case trayEvent:
        if (l == WM_LBUTTONUP) showSettings(hwnd);
        if (l == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, ID_SETTINGS, L"Settings");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, ID_QUIT, L"Quit KeyTurn");
            POINT point;
            GetCursorPos(&point);
            SetForegroundWindow(hwnd);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            DestroyMenu(menu);
        }
        return TRUE;
    case WM_HOTKEY:
        if (static_cast<int>(w) == binding && !target) {
            target = GetForegroundWindow();
            focus = keyturn::focusedControl(target);
            deadline = GetTickCount64() + 2000;
            if (target) SetTimer(hwnd, 1, 15, nullptr);
        }
        return TRUE;
    case WM_TIMER:
        if (w != 1 || !target) return FALSE;
        if (GetTickCount64() < deadline && target == GetForegroundWindow()) {
            if ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_SHIFT) |
                 GetAsyncKeyState(current.vk())) & 0x8000) return TRUE;
            KillTimer(hwnd, 1);
            if (focus == keyturn::focusedControl(target)) {
                if (auto error = keyturn::correct(hwnd, target, focus, current.mode, current.phraseWords,
                                                  current.switchLayout != 0))
                    notify(error);
            }
        } else KillTimer(hwnd, 1);
        target = nullptr;
        return TRUE;
    case WM_DESTROY:
        if (binding) UnregisterHotKey(hwnd, binding);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool background = !wcscmp(args, L"--background");
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\KeyTurn.Settings.1");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!background) {
            if (HWND existing = FindWindowW(L"#32770", L"KeyTurn")) PostMessageW(existing, reopen, 0, 0);
        }
        return 0;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_LINK_CLASS};
    InitCommonControlsEx(&controls);
    HWND hwnd = CreateDialogParamW(instance, MAKEINTRESOURCEW(IDD_SETTINGS), nullptr, dialog, background);
    if (!hwnd) return 1;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    CloseHandle(mutex);
    return 0;
}
