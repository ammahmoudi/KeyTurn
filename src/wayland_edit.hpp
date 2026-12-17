#pragma once

#include "layout.hpp"
#include "recent.hpp"

#include <atspi/atspi.h>
#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace keyturn {

struct WaylandEdit {
    bool success;
    std::size_t target;
    std::string message;
};

namespace wayland_edit {

struct Unref {
    void operator()(gpointer object) const { g_object_unref(object); }
};
template<class T> using Object = std::unique_ptr<T, Unref>;
template<class T> using Buffer = std::unique_ptr<T, decltype(&g_free)>;

struct States {
    Object<AtspiStateSet> states;

    explicit States(AtspiAccessible* node) : states(atspi_accessible_get_state_set(node)) {}
    bool has(AtspiStateType state) const {
        return states && atspi_state_set_contains(states.get(), state);
    }
    bool visible() const {
        return !has(ATSPI_STATE_DEFUNCT) && !has(ATSPI_STATE_STALE) && !has(ATSPI_STATE_ICONIFIED) &&
               (has(ATSPI_STATE_SHOWING) || has(ATSPI_STATE_VISIBLE));
    }
};

inline constexpr const char* noEditor = "No accessible editor in the active window. Try Clipboard only.";

struct Focus {
    Object<AtspiAccessible> window, editor;
    const char* message = noEditor;
    gint64 until = g_get_monotonic_time() + 500 * G_TIME_SPAN_MILLISECOND;
    int remaining = 2048;

    bool safeRole(AtspiAccessible* node) {
        g_autoptr(GError) error = nullptr;
        auto role = atspi_accessible_get_role(node, &error);
        if (error || role == ATSPI_ROLE_INVALID) return false;
        if (role == ATSPI_ROLE_PASSWORD_TEXT || role == ATSPI_ROLE_TERMINAL) {
            message = "KeyTurn cannot edit password fields or terminals.";
            return false;
        }
        return true;
    }

    // Wayland has no foreground PID. Inspect only top-level state outside the
    // active window, and finish the search to rule out two competing targets.
    bool scan(AtspiAccessible* node, int depth = 0) {
        if (depth >= 64 || g_get_monotonic_time() >= until) return false;
        if (depth == 1 && atspi_accessible_get_process_id(node, nullptr) == guint(getpid())) return true;
        const bool hadEditor = bool(editor);
        if (depth >= 2) {
            States states(node);
            if (depth == 2) {
                if (!states.has(ATSPI_STATE_ACTIVE)) return true;
                if (window || !states.visible()) return false;
                window.reset(ATSPI_ACCESSIBLE(g_object_ref(node)));
            } else if (states.has(ATSPI_STATE_FOCUSED)) {
                if (editor || !states.visible()) return false;
                editor.reset(ATSPI_ACCESSIBLE(g_object_ref(node)));
            }
            if (!states.visible() || states.has(ATSPI_STATE_MANAGES_DESCENDANTS))
                return hadEditor || !editor || safeRole(node);
        }
        int count = atspi_accessible_get_child_count(node, nullptr);
        if (count < 0 || count > remaining) return false;
        remaining -= count;
        for (int i = 0; i < count; ++i) {
            if (g_get_monotonic_time() >= until) return false;
            Object<AtspiAccessible> child(atspi_accessible_get_child_at_index(node, i, nullptr));
            if (!child || !scan(child.get(), depth + 1)) return false;
        }
        // Check the editor's ancestors too, without querying every control's role.
        return depth < 2 || hadEditor || !editor || safeRole(node);
    }

    bool current() {
        atspi_accessible_clear_cache(window.get());
        States top(window.get());
        if (!top.visible() || !top.has(ATSPI_STATE_ACTIVE)) return false;
        States field(editor.get());
        return field.visible() && field.has(ATSPI_STATE_FOCUSED) && field.has(ATSPI_STATE_EDITABLE) &&
               (field.has(ATSPI_STATE_SENSITIVE) || field.has(ATSPI_STATE_ENABLED)) && safeRole(editor.get());
    }

    bool find() {
        Object<AtspiAccessible> desktop(atspi_get_desktop(0));
        if (!desktop || !scan(desktop.get()) || !editor || g_get_monotonic_time() >= until) return false;
        auto pid = atspi_accessible_get_process_id(editor.get(), nullptr);
        return pid && pid != G_MAXUINT && pid != guint(getpid()) && current();
    }
};

struct Cursor {
    int count, caret, first, last;

    bool read(AtspiText* text) {
        g_autoptr(GError) error = nullptr;
        count = atspi_text_get_character_count(text, &error);
        if (error || count < 0) return false;
        caret = atspi_text_get_caret_offset(text, &error);
        if (error || caret < 0 || caret > count) return false;
        // GetNSelections also returns zero on an IPC error.
        int selections = atspi_text_get_n_selections(text, &error);
        if (error || selections < 0 || selections > 1) return false;
        first = last = caret;
        if (!selections) return true;
        Buffer<AtspiRange> range(atspi_text_get_selection(text, 0, &error), g_free);
        if (error || !range) return false;
        first = std::min(range->start_offset, range->end_offset);
        last = std::max(range->start_offset, range->end_offset);
        return first >= 0 && first < last && last <= count && (caret == first || caret == last);
    }

    bool at(int offset) const { return first == offset && last == offset; }
};

inline bool matches(AtspiText* text, int start, int end, std::string_view left, std::string_view right = {}) {
    Buffer<gchar> bytes(atspi_text_get_text(text, start, end, nullptr), g_free);
    if (!bytes) return false;
    std::string_view actual(bytes.get());
    return actual.size() == left.size() + right.size() && actual.substr(0, left.size()) == left &&
           actual.substr(left.size()) == right;
}

} // namespace wayland_edit

inline WaylandEdit editWayland(Mode mode, int words, const std::vector<Layout>& layouts, std::size_t preferred) {
    using namespace wayland_edit;
    if (layouts.size() < 2 || preferred >= layouts.size())
        return {false, 0, "Keyboard layouts changed. Try again."};
    Focus focus;
    if (!focus.find()) return {false, 0, focus.message};
    Object<AtspiText> field(atspi_accessible_get_text_iface(focus.editor.get()));
    Object<AtspiEditableText> edit(atspi_accessible_get_editable_text_iface(focus.editor.get()));
    if (!field || !edit) return {false, 0, noEditor};
    Cursor initial;
    if (!initial.read(field.get())) return {false, 0, "Could not read a single caret or selection. Try Clipboard only."};
    const bool selected = initial.first != initial.last;
    if (!selected && mode == Mode::Selection) return {false, 0, "Select the text to fix first."};
    const int last = initial.last;
    const int start = selected ? initial.first : std::max(0, last - int(contextLimit));
    constexpr const char* nothing = "No word before the caret. Select the text to fix.";
    if (start == last) return {false, 0, nothing};
    if (last - start > 65536) return {false, 0, "Selection too large. Try Clipboard only."};

    Buffer<gchar> input(atspi_text_get_text(field.get(), start, last, nullptr), g_free);
    glong units = 0;
    Buffer<gunichar2> utf16(input ? g_utf8_to_utf16(input.get(), -1, nullptr, &units, nullptr) : nullptr, g_free);
    if (!utf16 || g_utf8_strlen(input.get(), -1) != last - start) return {false, 0, noEditor};
    std::u16string_view original(reinterpret_cast<const char16_t*>(utf16.get()), units);
    if (!selected) {
        auto offset = recentStart(original, mode, words);
        if (offset == original.npos) return {false, 0, nothing};
        original.remove_prefix(offset);
    }
    if (original.find(u'\ufffc') != original.npos)
        return {false, 0, "Select plain text without embedded objects."};
    auto converted = convert(original, layouts, preferred);
    if (converted.text == original) return {true, converted.target, "Text unchanged"};

    // AT-SPI positions count characters, recentStart uses UTF-16 units, and
    // InsertText takes the byte length (not character count) on the GTK bridge.
    int first = last - std::count_if(original.begin(), original.end(),
                                    [](char16_t ch) { return ch < 0xdc00 || ch > 0xdfff; });
    glong bytes = 0;
    Buffer<gchar> output(g_utf16_to_utf8(reinterpret_cast<const gunichar2*>(converted.text.data()),
                                        converted.text.size(), nullptr, &bytes, nullptr), g_free);
    if (!output || bytes <= 0 || bytes > G_MAXINT - initial.count)
        return {false, 0, "Could not convert the text."};
    const int length = g_utf8_strlen(output.get(), bytes);
    const std::string_view source(input.get()), replacement(output.get(), bytes);
    const std::string_view prefix = source.substr(0, g_utf8_offset_to_pointer(input.get(), first - start) - input.get());
    auto unchanged = [&](bool withSelection) {
        Cursor now;
        return focus.current() && now.read(field.get()) && now.count == initial.count &&
               (withSelection ? now.first == first && now.last == last && now.caret == initial.caret : now.at(last)) &&
               matches(field.get(), start, last, source);
    };
    constexpr const char* changed = "Focus, text or selection changed. Nothing replaced.";
    if (!unchanged(selected)) return {false, 0, changed};
    // Never ask an editor to insert while it could implicitly replace a selection.
    if (selected && (!atspi_text_set_caret_offset(field.get(), last, nullptr) || !unchanged(false)))
        return {false, 0, "Could not place the caret safely. Nothing replaced."};

    // Insert after the original. Some toolkits report success for a no-op or
    // truncate at a field limit. Only a verified insertion may be removed.
    auto stagedLength = [&]() -> int {
        Cursor now;
        if (!focus.current() || !now.read(field.get())) return -1;
        int added = now.count - initial.count;
        if (added < 0 || added > length || (!now.at(last) && !now.at(last + added))) return -1;
        auto piece = replacement.substr(0, g_utf8_offset_to_pointer(output.get(), added) - output.get());
        return matches(field.get(), start, last + added, source, piece) ? added : -1;
    };
    constexpr const char* uncertain = "Could not verify the edit. Check the text before trying again.";
    bool inserted = atspi_editable_text_insert_text(edit.get(), last, output.get(), bytes, nullptr);
    int added = stagedLength();
    if (added < 0 || (!inserted && added)) return {false, 0, uncertain};
    if (added == length) {
        atspi_editable_text_delete_text(edit.get(), first, last, nullptr);
        int end = first + length;
        Cursor now;
        if (focus.current() && now.read(field.get()) && now.count == initial.count - (last - first) + length &&
            matches(field.get(), start, end, prefix, replacement)) {
            if (!now.at(end) && (!now.at(first) || !atspi_text_set_caret_offset(field.get(), end, nullptr)))
                return {true, converted.target, "Text fixed. Check the caret."};
            return {true, converted.target, "Text fixed"};
        }
        if (stagedLength() != added) return {false, 0, uncertain};
    }
    // Delete only our own confirmed suffix, never a guessed range after an
    // ambiguous reply, a focus change, or a concurrent edit.
    if (added) atspi_editable_text_delete_text(edit.get(), last, last + added, nullptr);
    if (!unchanged(false)) return {false, 0, uncertain};
    if (selected) atspi_text_add_selection(field.get(), first, last, nullptr);
    return {false, 0, "Editor refused the replacement. Try Clipboard only."};
}

} // namespace keyturn
