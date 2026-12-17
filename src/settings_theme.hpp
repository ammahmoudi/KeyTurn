#pragma once

namespace keyturn::theme {
// sRGB colors, independent of Win32's BGR and the AppKit/GTK color formats.
inline constexpr unsigned canvas = 0xf3f6fb;
inline constexpr unsigned card = 0xffffff;
inline constexpr unsigned ink = 0x182233;
inline constexpr unsigned secondary = 0x4c5b6f;
inline constexpr unsigned accent = 0x1258ba;
inline constexpr unsigned edge = 0xd8e0ea;
inline constexpr unsigned field = 0xadbbce;

// Logical pixels (points on macOS). Win32 uses scaled dialog units.
inline constexpr int width = 548;
inline constexpr int margin = 24;
inline constexpr int cardGap = 12;
inline constexpr int inset = 20;
inline constexpr int fieldWidth = 250;
inline constexpr int keyWidth = 68;
} // namespace keyturn::theme
