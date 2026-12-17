#include "windows_input.hpp"
#include "windows_caret.hpp"
#include "layout.hpp"

#include <algorithm>
#include <cwchar>
#include <memory>
#include <utility>

namespace keyturn {
namespace {
constexpr size_t maxUnits = 1024 * 1024;
constexpr auto noText = L"Select text in an editable field first, or use Clipboard only.";
constexpr auto clipboardBusy = L"The clipboard is busy or changed. Please try again.";

std::vector<HKL> keyboards() {
    std::vector<HKL> list(GetKeyboardLayoutList(0, nullptr));
    if (!list.empty()) list.resize(GetKeyboardLayoutList(static_cast<int>(list.size()), list.data()));
    return list;
}

std::wstring layoutName(HKL layout) {
    const auto id = HIWORD(layout);
    const auto language = LOWORD(layout);
    constexpr auto root = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts\\";
    wchar_t name[128]{}, klid[16]{};
    // Alternate layouts have a runtime Fxxx identifier, not the registry KLID.
    if ((id & 0xf000) == 0xf000) {
        HKEY layouts;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &layouts) == ERROR_SUCCESS) {
            for (DWORD i = 0; ; ++i) {
                DWORD length = ARRAYSIZE(klid);
                if (RegEnumKeyExW(layouts, i, klid, &length, nullptr, nullptr, nullptr, nullptr)) break;
                wchar_t variant[16]{};
                DWORD bytes = sizeof(variant);
                if (!RegGetValueW(layouts, klid, L"Layout Id", RRF_RT_REG_SZ, nullptr, variant, &bytes) &&
                    wcstoul(variant, nullptr, 16) == (id & 0xfffu)) break;
            }
            RegCloseKey(layouts);
        }
    } else swprintf_s(klid, L"%08X", static_cast<unsigned>(id));
    DWORD bytes = sizeof(name);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, (std::wstring(root) + klid).c_str(), L"Layout Text",
                     RRF_RT_REG_SZ, nullptr, name, &bytes))
        GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SLOCALIZEDDISPLAYNAME, name, ARRAYSIZE(name));
    return *name ? name : L"Unknown layout";
}

Layout readLayout(HKL handle) {
    Layout layout;
    for (UINT scan = 2; scan <= 0x56; ++scan) {
        if (scan > 0x0d && !(scan >= 0x10 && scan <= 0x1b) && !(scan >= 0x1e && scan <= 0x29) &&
            !(scan >= 0x2b && scan <= 0x35) && scan != 0x56) continue;
        const UINT vk = MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK_EX, handle);
        if (!vk) continue;
        for (int layer = 0; layer < 4; ++layer) {
            BYTE state[256]{};
            if (layer & 1) state[VK_SHIFT] = 0x80;
            if (layer & 2) state[VK_CONTROL] = state[VK_MENU] = 0x80;
            wchar_t output[8];
            // Bit 2 prevents probing a dead key from changing the user's keyboard state.
            const int count = ToUnicodeEx(vk, scan, state, output, ARRAYSIZE(output), 4, handle);
            if (count > 0 && output[0] > L' ' && output[0] != 0x7f)
                layout.keys[scan + 128 * layer].assign(output, output + count);
        }
    }
    return layout;
}

bool sameFocus(HWND window, HWND focus) {
    return window == GetForegroundWindow() && focus == focusedControl(window);
}

bool sendChord(WORD key) {
    INPUT events[4]{};
    for (int i = 0; i < 4; ++i) {
        events[i].type = INPUT_KEYBOARD;
        events[i].ki.wVk = (i == 0 || i == 3) ? VK_CONTROL : key;
        if (i >= 2) events[i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    return SendInput(4, events, sizeof(INPUT)) == 4;
}

// After restoring the clipboard our dialog owns it. The next editor's Copy
// can block on synchronous WM_DESTROYCLIPBOARD until we service sent messages.
// Leave queued input and hotkeys alone while a correction is in flight.
void waitForClipboard() {
    if (MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_SENDMESSAGE, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
}

struct Clipboard {
    bool open = false;
    explicit Clipboard(HWND owner) {
        const auto deadline = GetTickCount64() + 100;
        while (!(open = !!OpenClipboard(owner)) && GetTickCount64() < deadline) waitForClipboard();
    }
    ~Clipboard() { if (open) CloseClipboard(); }
};

using Memory = std::unique_ptr<void, decltype(&GlobalFree)>;
Memory duplicate(const void* bytes, size_t count) {
    Memory mem(GlobalAlloc(GMEM_MOVEABLE, count), GlobalFree);
    if (void* output = GlobalLock(mem.get())) {
        memcpy(output, bytes, count);
        GlobalUnlock(mem.get());
    } else mem.reset();
    return mem;
}

// Snapshot ordinary, memory-backed clipboard formats. Handles to GDI objects,
// owner-display data and private application objects are not byte buffers.
struct Snapshot {
    std::vector<std::pair<UINT, Memory>> items;
    bool capture() {
        size_t remaining = 16 * 1024 * 1024;
        for (UINT format = EnumClipboardFormats(0); format; format = EnumClipboardFormats(format)) {
            if (format != CF_UNICODETEXT && format != CF_HDROP && format != CF_DIB && format != CF_DIBV5 &&
                format != CF_LOCALE && format < 0xc000) continue;
            HANDLE data = GetClipboardData(format);
            const auto size = GlobalSize(data);
            if (!size) continue;
            if (size > remaining) return false;
            const void* src = GlobalLock(data);
            if (!src) continue;
            auto copy = duplicate(src, size);
            GlobalUnlock(data);
            if (!copy) return false;
            items.emplace_back(format, std::move(copy));
            remaining -= size;
        }
        return !items.empty() || !CountClipboardFormats();
    }
    void restore(HWND owner, DWORD expected) {
        Clipboard clip(owner);
        if (!clip.open || GetClipboardSequenceNumber() != expected || !EmptyClipboard()) return;
        for (auto& [format, data] : items)
            if (SetClipboardData(format, data.get())) data.release();
    }
};

std::u16string clipboardText() {
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (!data) return {};
    const size_t count = GlobalSize(data) / sizeof(wchar_t);
    const auto* start = static_cast<const wchar_t*>(GlobalLock(data));
    if (!start) return {};
    const size_t length = wcsnlen(start, (std::min)(count, maxUnits + 1));
    std::u16string text;
    if (length <= maxUnits && length < count) text.assign(start, start + length);
    GlobalUnlock(data);
    return text;
}

bool putText(const std::u16string& text) {
    auto data = duplicate(text.c_str(), (text.size() + 1) * sizeof(char16_t));
    if (!data || !EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, data.get())) return false;
    data.release();
    return true;
}

bool message(HWND handle, UINT msg, WPARAM w, LPARAM l, DWORD_PTR* result = nullptr) {
    return SendMessageTimeoutW(handle, msg, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, result) != 0;
}

// Standard Windows edit controls expose an exact selection and undoable replacement.
// Keep explicit selections selected for cycling. For a caret fix, resume typing.
const wchar_t* editSelection(HWND window, HWND focus, const std::vector<Layout>& maps,
                             size_t active, size_t& target, Mode mode, int phraseWords) {
    DWORD first = 0, last = 0;
    DWORD_PTR count = 0;
    if (GetWindowLongPtrW(focus, GWL_STYLE) & (ES_PASSWORD | ES_READONLY)) return noText;
    if (!message(focus, EM_GETSEL, reinterpret_cast<WPARAM>(&first), reinterpret_cast<LPARAM>(&last)) ||
        first > last || !last || (first == last && mode == Mode::Selection) ||
        !message(focus, WM_GETTEXTLENGTH, 0, 0, &count) || last > count || count > maxUnits)
        return noText;
    std::wstring buffer(count + 1, 0);
    if (!message(focus, WM_GETTEXT, buffer.size(), reinterpret_cast<LPARAM>(buffer.data()), &count) ||
        last > count) return noText;
    const bool caret = first == last;
    const auto from = caret ? last - std::min<size_t>(last, contextLimit) : first;
    const std::u16string context(buffer.data() + from, buffer.data() + last);
    const auto start = caret ? recentStart(context, mode, phraseWords) : 0;
    if (start == std::u16string_view::npos) return L"No recent word here. Select text to correct it.";
    const auto text = std::u16string_view(context).substr(start);
    const auto result = convert(text, maps, active);
    target = result.target;
    if (result.text == text) return nullptr;
    DWORD beginNow = 0, endNow = 0;
    if (!sameFocus(window, focus) || !message(focus, EM_GETSEL, reinterpret_cast<WPARAM>(&beginNow),
        reinterpret_cast<LPARAM>(&endNow)) || first != beginNow || last != endNow) return noText;
    if (caret && !message(focus, EM_SETSEL, from + start, last)) return noText;
    if (!message(focus, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(result.text.c_str()))) return noText;
    if (!caret) message(focus, EM_SETSEL, first, first + result.text.size());
    return nullptr;
}

const wchar_t* viaClipboard(HWND owner, HWND window, HWND focus, Mode mode, int phraseWords,
                            const std::vector<Layout>& maps, size_t active, size_t& target) {
    const bool clipboardOnly = mode == Mode::Clipboard;
    CaretRange recent;
    if (!clipboardOnly && mode != Mode::Selection) {
        if (auto error = recent.select(window, focus, mode, phraseWords)) return error;
    }
    Snapshot previous;
    DWORD sequence;
    if (!clipboardOnly) {
        {
            Clipboard clip(owner);
            if (!clip.open) return clipboardBusy;
            if (!previous.capture()) return L"Clipboard is large or unsupported. Use Clipboard only instead.";
            sequence = GetClipboardSequenceNumber();
        }
        if (!sameFocus(window, focus) || !sendChord('C')) return noText;
        const auto deadline = GetTickCount64() + 500;
        while (GetClipboardSequenceNumber() == sequence && GetTickCount64() < deadline) waitForClipboard();
        if (GetClipboardSequenceNumber() == sequence) return noText;
    }
    bool changed = false;
    const wchar_t* error = nullptr;
    {
        Clipboard clip(owner);
        if (!clip.open) return clipboardBusy;
        if (!clipboardOnly) {
            DWORD sender = 0, receiver = 0;
            GetWindowThreadProcessId(GetClipboardOwner(), &sender);
            GetWindowThreadProcessId(window, &receiver);
            if (!sender || sender != receiver) return clipboardBusy;
        }
        const auto text = clipboardText();
        if (text.empty()) error = clipboardOnly ? L"Copy some plain text first (up to 1 million characters)." : noText;
        else if (!recent.expected.empty() && text != recent.expected) error = L"Selection changed. Nothing was pasted.";
        else {
            const auto result = convert(text, maps, active);
            target = result.target;
            changed = result.text != text;
            if (changed && !putText(result.text)) error = clipboardBusy;
        }
        sequence = GetClipboardSequenceNumber();
    }
    if (!clipboardOnly) {
        if (!error && changed) {
            // Closing a text clipboard can synthesize more formats and advance
            // its sequence. Capture the published sequence, not the open one.
            sequence = GetClipboardSequenceNumber();
            if (GetClipboardOwner() != owner) return clipboardBusy;
            if (!recent.unchanged() || !sameFocus(window, focus) ||
                GetClipboardSequenceNumber() != sequence || !sendChord('V')) {
                error = L"Selection, focus or clipboard changed. Nothing was pasted.";
            } else {
                recent.pasteSent = true;
                Sleep(180); // Let asynchronous editors consume the paste before restoring formats.
            }
        }
        previous.restore(owner, sequence);
    }
    return error;
}
} // namespace

std::wstring layoutNames() {
    std::wstring list;
    for (auto handle : keyboards()) {
        if (!list.empty()) list += L"   →   ";
        list += layoutName(handle);
    }
    return list;
}

HWND focusedControl(HWND window) {
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!window || !GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &info)) return nullptr;
    return info.hwndFocus;
}

const wchar_t* correct(HWND owner, HWND window, HWND focus, Mode mode, int phraseWords, bool switchLayout) {
    const bool clipboardOnly = mode == Mode::Clipboard;
    if (!window || (!clipboardOnly && (!focus || window == owner))) return noText;
    const auto handles = keyboards();
    if (handles.size() < 2) return L"Add a second keyboard layout in Windows Settings.";
    const auto current = GetKeyboardLayout(GetWindowThreadProcessId(window, nullptr));
    const auto it = std::find(handles.begin(), handles.end(), current);
    if (it == handles.end()) return L"The active keyboard is unavailable.";
    const auto active = static_cast<size_t>(it - handles.begin());
    std::vector<Layout> maps;
    maps.reserve(handles.size());
    for (auto h : handles) maps.push_back(readLayout(h));

    wchar_t control[128]{}, frame[128]{};
    GetClassNameW(window, frame, ARRAYSIZE(frame));
    RealGetWindowClassW(focus, control, ARRAYSIZE(control));
    if (!clipboardOnly && (!wcscmp(frame, L"ConsoleWindowClass") ||
        !wcscmp(frame, L"CASCADIA_HOSTING_WINDOW_CLASS"))) return L"Use Clipboard only in a terminal.";
    size_t target = active;
    const auto error = !clipboardOnly && !_wcsicmp(control, L"Edit")
        ? editSelection(window, focus, maps, active, target, mode, phraseWords)
        : viaClipboard(owner, window, focus, mode, phraseWords, maps, active, target);
    if (!error && switchLayout && sameFocus(window, focus) &&
        !PostMessageW(window, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(handles[target])))
        return L"Could not switch the keyboard layout.";
    return error;
}
} // namespace keyturn
