#pragma once

#include "recent.hpp"
#include <windows.h>
#include <ole2.h>
#include <UIAutomationClient.h>
#include <wrl/client.h>
#include <string>

namespace keyturn {
class CaretRange {
    Microsoft::WRL::ComPtr<IUIAutomationTextPattern> pattern;
    Microsoft::WRL::ComPtr<IUIAutomationTextRange> selected;

public:
    std::u16string expected;
    bool pasteSent = false;

    const wchar_t* select(HWND window, HWND focus, Mode mode, int phraseWords);
    bool unchanged() const;
    ~CaretRange();
};
} // namespace keyturn
