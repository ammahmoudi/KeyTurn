#pragma once

#include "recent.hpp"
#include <windows.h>
#include <string>

namespace keyturn {
std::wstring layoutNames();
HWND focusedControl(HWND window);
const wchar_t* correct(HWND owner, HWND window, HWND focus, Mode mode, bool switchLayout);
} // namespace keyturn
