#include "windows_input.hpp"

#include "windows_caret.hpp"

namespace keyturn {
namespace {
using Microsoft::WRL::ComPtr;
constexpr auto unavailable = L"This editor doesn't expose a caret. Try Selection only or Clipboard only.";
constexpr auto moved = L"The cursor moved. Nothing was replaced.";
constexpr auto start = TextPatternRangeEndpoint_Start;
constexpr auto end = TextPatternRangeEndpoint_End;

// Keep one client alive: browsers may disable their accessibility tree when the
// last client disconnects. No event listeners or keyboard hooks are installed.
struct Automation {
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IUIAutomation> client;
    Automation() {
        if (SUCCEEDED(initialized) || initialized == RPC_E_CHANGED_MODE)
            CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&client));
    }
    ~Automation() {
        client.Reset();
        if (SUCCEEDED(initialized)) CoUninitialize();
    }
};

ComPtr<IUIAutomationTextRange> selection(IUIAutomationTextPattern* pattern) {
    ComPtr<IUIAutomationTextRangeArray> ranges;
    ComPtr<IUIAutomationTextRange> range;
    int count = 0;
    if (SUCCEEDED(pattern->GetSelection(&ranges)) && ranges &&
        SUCCEEDED(ranges->get_Length(&count)) && count == 1) ranges->GetElement(0, &range);
    return range;
}

std::u16string readRange(IUIAutomationTextRange* range) {
    BSTR data = nullptr;
    std::u16string text;
    if (SUCCEEDED(range->GetText(static_cast<int>(contextLimit) + 1, &data)) && data)
        text.assign(data, data + SysStringLen(data));
    SysFreeString(data);
    return text;
}
} // namespace

bool CaretRange::unchanged() const {
    if (!selected) return true;
    auto current = selection(pattern.Get());
    BOOL same = FALSE;
    return current && SUCCEEDED(current->Compare(selected.Get(), &same)) && same &&
           readRange(current.Get()) == expected;
}

CaretRange::~CaretRange() {
    // Don't leave the word highlighted if Copy failed or two layouts agree.
    if (selected && !pasteSent && unchanged() &&
        SUCCEEDED(selected->MoveEndpointByRange(start, selected.Get(), end))) selected->Select();
}

const wchar_t* CaretRange::select(HWND window, HWND focus, Mode mode, int phraseWords) {
    static Automation automation;
    auto* client = automation.client.Get();
    ComPtr<IUIAutomationElement> field;
    // A browser's first accessibility query can return the hosting window.
    // Wait only for that window to expose its focused text provider.
    const auto deadline = GetTickCount64() + 350;
    for (;;) {
        BOOL password = TRUE;
        if (!client) return L"Windows UI Automation is unavailable.";
        if (FAILED(client->GetFocusedElement(&field)) || !field ||
            FAILED(field->get_CurrentIsPassword(&password)) || password)
            return L"Cannot read the focused field. Protected fields are not supported.";
        if (SUCCEEDED(field->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) && pattern)
            break;
        CONTROLTYPEID type = 0;
        if (FAILED(field->get_CurrentControlType(&type)) || type == UIA_EditControlTypeId ||
            GetTickCount64() >= deadline) return unavailable;
        Sleep(25);
        if (GetForegroundWindow() != window || focusedControl(window) != focus) return moved;
    }
    auto caret = selection(pattern.Get());
    int distance = 0;
    if (!caret || FAILED(caret->CompareEndpoints(start, caret.Get(), end, &distance)))
        return L"Place a single cursor in an editable field first.";
    if (distance != 0) return nullptr; // Explicit selection: use the editor's normal Copy.

    ComPtr<IUIAutomationTextRange> range;
    int units = 0;
    if (FAILED(caret->Clone(&range)) || !range || FAILED(range->MoveEndpointByUnit(
            start, TextUnit_Character, -static_cast<int>(contextLimit), &units))) return unavailable;
    const auto prefix = readRange(range.Get());
    const auto offset = recentStart(prefix, mode, phraseWords);
    if (offset == std::u16string_view::npos) return L"No recent word here. Select text to correct it.";
    expected = prefix.substr(offset);

    // Count from the caret, not the beginning of the prefix: earlier emoji can
    // occupy multiple UTF-16 units but just one UI Automation character.
    if (FAILED(range->MoveEndpointByRange(start, caret.Get(), end)) ||
        FAILED(range->MoveEndpointByUnit(start, TextUnit_Character, -static_cast<int>(expected.size()), &units)) ||
        readRange(range.Get()) != expected) return L"Cannot isolate the word. Select the text manually.";
    ComPtr<IUIAutomationElement> now;
    BOOL same = FALSE;
    auto current = selection(pattern.Get());
    if (!current || FAILED(current->Compare(caret.Get(), &same)) || !same ||
        FAILED(client->GetFocusedElement(&now)) || !now ||
        FAILED(client->CompareElements(field.Get(), now.Get(), &same)) || !same ||
        window != GetForegroundWindow() || focusedControl(window) != focus) return moved;
    if (FAILED(range->Select())) return L"This editor does not allow automatic selection.";
    selected = range;
    return nullptr;
}
} // namespace keyturn
