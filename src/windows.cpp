#include "windows_input.hpp"
#include "resource.h"
#include "build_info.h"

#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
constexpr UINT trayEvent = WM_APP + 1;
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
    const wchar_t* hint;
};
constexpr Action actions[] = {
    {Mode::Word, L"Last word", L"Fix the word before the cursor. If you select text, only the selection changes."},
    {Mode::Phrase, L"Recent phrase", L"Fix up to 8 words before the cursor, stopping at a sentence or script change. A selection takes priority."},
    {Mode::Selection, L"Selection only", L"Select text in an editor, then press and release the shortcut to fix it."},
    {Mode::Clipboard, L"Clipboard only", L"Copy text, press the shortcut, then paste it yourself. This replaces the text on your clipboard."}
};

struct Settings {
    DWORD modifier = 0;
    DWORD key = 'K' - 'A';
    Mode mode = Mode::Word;
    DWORD switchLayout = 1;
    UINT vk() const { return key < 26 ? 'A' + key : VK_F1 + key - 26; }
};
Settings current;
int binding = 0;
NOTIFYICONDATAW tray{};
HFONT titleFont, labelFont;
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

void addTray(HWND hwnd) {
    tray.cbSize = sizeof(tray);
    tray.hWnd = hwnd;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.uCallbackMessage = trayEvent;
    tray.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_KEYTURN));
    wcscpy_s(tray.szTip, L"KeyTurn — Settings");
    Shell_NotifyIconW(NIM_ADD, &tray);
}

void notify(const wchar_t* message) {
    tray.uFlags = NIF_INFO;
    tray.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcscpy_s(tray.szInfoTitle, L"KeyTurn");
    wcscpy_s(tray.szInfo, message);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

void updateHint(HWND hwnd) {
    const auto index = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODE));
    SetDlgItemTextW(hwnd, IDC_HINT, actions[index].hint);
}

void showSettings(HWND hwnd) {
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_MODIFIERS), current.modifier);
    ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_KEY), current.key);
    for (int i = 0; i < static_cast<int>(ARRAYSIZE(actions)); ++i)
        if (actions[i].mode == current.mode) ComboBox_SetCurSel(GetDlgItem(hwnd, IDC_MODE), i);
    CheckDlgButton(hwnd, IDC_SWITCH_LAYOUT, current.switchLayout ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd, IDC_STARTUP, startEnabled() ? BST_CHECKED : BST_UNCHECKED);
    updateHint(hwnd);
    SetDlgItemTextW(hwnd, IDC_LAYOUTS, keyturn::layoutNames().c_str());
    SetDlgItemTextW(hwnd, IDC_STATUS, !binding ? L"Shortcut in use. Choose another." :
        GetKeyboardLayoutList(0, nullptr) < 2 ? L"Add another keyboard in Windows." : L"Runs in the system tray.");
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

bool bind(HWND hwnd, const Settings& choice, int id) {
    return RegisterHotKey(hwnd, id, modifiers[choice.modifier] | MOD_NOREPEAT, choice.vk()) != FALSE;
}

void save(HWND hwnd) {
    Settings choice;
    choice.modifier = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODIFIERS));
    choice.key = ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_KEY));
    choice.mode = actions[ComboBox_GetCurSel(GetDlgItem(hwnd, IDC_MODE))].mode;
    choice.switchLayout = IsDlgButtonChecked(hwnd, IDC_SWITCH_LAYOUT) == BST_CHECKED;
    const bool changed = !binding || current.modifier != choice.modifier || current.key != choice.key;
    const int next = binding == 1 ? 2 : 1;
    if (changed && !bind(hwnd, choice, next)) {
        SetDlgItemTextW(hwnd, IDC_STATUS, L"Shortcut in use. Choose another.");
        return;
    }
    if (!setStartup(IsDlgButtonChecked(hwnd, IDC_STARTUP) == BST_CHECKED) ||
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"Settings", REG_BINARY, &choice, sizeof(choice))) {
        if (changed) UnregisterHotKey(hwnd, next);
        SetDlgItemTextW(hwnd, IDC_STATUS, L"Could not save your settings.");
        return;
    }
    if (changed) {
        if (binding) UnregisterHotKey(hwnd, binding);
        binding = next;
    }
    current = choice;
    ShowWindow(hwnd, SW_HIDE);
}

void initialize(HWND hwnd) {
    addTray(hwnd);
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(tray.hIcon));
    LOGFONTW font{};
    GetObjectW(reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0)), sizeof(font), &font);
    font.lfWeight = FW_SEMIBOLD;
    labelFont = CreateFontIndirectW(&font);
    font.lfHeight = MulDiv(font.lfHeight, 16, 10);
    titleFont = CreateFontIndirectW(&font);
    SetWindowFont(GetDlgItem(hwnd, IDC_HEADING), titleFont, FALSE);
    SetWindowFont(GetDlgItem(hwnd, IDC_LAYOUT_LABEL), labelFont, FALSE);
    SetDlgItemTextW(hwnd, IDC_CREDITS,
        L"Created by " KEYTURN_AUTHOR L"   ·   <a href=\"" KEYTURN_WEBSITE L"\">mamood.ir</a>"
        L"   ·   <a href=\"" KEYTURN_REPOSITORY L"\">GitHub</a>");
    for (auto label : labels) ComboBox_AddString(GetDlgItem(hwnd, IDC_MODIFIERS), label);
    for (int i = 0; i < 37; ++i) {
        wchar_t label[4]{};
        if (i < 26) label[0] = static_cast<wchar_t>('A' + i);
        else swprintf_s(label, L"F%d", i - 25);
        ComboBox_AddString(GetDlgItem(hwnd, IDC_KEY), label);
    }
    for (const auto& action : actions) ComboBox_AddString(GetDlgItem(hwnd, IDC_MODE), action.label);
    DWORD size = sizeof(current);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"Settings", RRF_RT_REG_BINARY, nullptr, &current, &size) ||
        (size != sizeof(current) && size != offsetof(Settings, switchLayout)) ||
        current.modifier >= ARRAYSIZE(modifiers) || current.key >= 37 ||
        static_cast<unsigned>(current.mode) >= ARRAYSIZE(actions))
        current = Settings{};
    else if (size == offsetof(Settings, switchLayout))
        current.switchLayout = 1; // Older settings always switched layouts.
    if (bind(hwnd, current, 1)) binding = 1;
}

INT_PTR CALLBACK dialog(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == reopen) { showSettings(hwnd); return TRUE; }
    if (msg == taskbarCreated) { addTray(hwnd); return TRUE; }
    switch (msg) {
    case WM_INITDIALOG:
        initialize(hwnd);
        if (!l || !binding) showSettings(hwnd);
        return TRUE;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(l);
        if (header->idFrom != IDC_CREDITS || (header->code != NM_CLICK && header->code != NM_RETURN))
            return FALSE;
        const auto& item = reinterpret_cast<const NMLINK*>(l)->item;
        const auto* url = item.iLink == 0 ? L"" KEYTURN_WEBSITE : L"" KEYTURN_REPOSITORY;
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            notify(L"Could not open your browser.");
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_MODE: if (HIWORD(w) == CBN_SELCHANGE) updateHint(hwnd); break;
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
                if (auto error = keyturn::correct(hwnd, target, focus, current.mode, current.switchLayout != 0))
                    notify(error);
            }
        } else KillTimer(hwnd, 1);
        target = nullptr;
        return TRUE;
    case WM_DESTROY:
        if (binding) UnregisterHotKey(hwnd, binding);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        DeleteObject(titleFont);
        DeleteObject(labelFont);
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
