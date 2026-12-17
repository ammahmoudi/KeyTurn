#include "layout.hpp"
#include "recent.hpp"
#include "build_info.h"
#include "github_mark.h"

#include <atspi/atspi.h>
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <xkbcommon/xkbcommon.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using keyturn::Layout;
using keyturn::Mode;
using Strings = std::vector<std::string>;
using Text = std::unique_ptr<gchar, decltype(&g_free)>;
using Utf16 = std::unique_ptr<gunichar2, decltype(&g_free)>;

struct Unref {
    void operator()(gpointer object) const { g_object_unref(object); }
};
template<class T> using Object = std::unique_ptr<T, Unref>;

// Linux evdev keycodes + XKB's offset. Exclude navigation, keypad and space.
bool typingKey(unsigned code) {
    return (code >= 10 && code <= 21) || (code >= 24 && code <= 35) ||
           (code >= 38 && code <= 49) || (code >= 51 && code <= 61) ||
           code == 94 || code == 97 || code == 132;
}

void addSymbol(Layout& layout, unsigned code, int level, guint sym) {
    gunichar ch = xkb_keysym_to_utf32(sym);
    if (!g_unichar_isprint(ch) || g_unichar_isspace(ch)) return;
    auto& key = layout.keys[code - 8 + level * 128];
    if (ch > 0xffff) {
        ch -= 0x10000;
        key += static_cast<char16_t>(0xd800 + (ch >> 10));
        ch = 0xdc00 + (ch & 0x3ff);
    }
    key += static_cast<char16_t>(ch);
}

struct Keyboard {
    std::vector<Layout> layouts;
    Strings names;

    void readLive(GdkKeymap* map, Display* x) {
        // Only look up levels the key actually has. GDK's X11 lookup indexes
        // the flattened XKB symbol array without checking group/level bounds.
        std::array<int, 128> groups{};
        for (unsigned code = 10; code <= 132; ++code) {
            if (!typingKey(code)) continue;
            GdkKeymapKey* entries = nullptr;
            int count = 0;
            gdk_keymap_get_entries_for_keycode(map, code, &entries, nullptr, &count);
            for (int i = 0; i < count; ++i) {
                auto& key = entries[i];
                if (key.level >= 4) continue;
                groups[code - 8] = std::max(groups[code - 8], key.group + 1);
                if (std::size_t(key.group) >= layouts.size()) layouts.resize(key.group + 1);
                addSymbol(layouts[key.group], code, key.level, gdk_keymap_lookup_key(map, &key));
            }
            g_free(entries);
        }
        XkbDescPtr desc = x ? XkbGetKeyboard(x, XkbAllComponentsMask, XkbUseCoreKbd) : nullptr;
        for (std::size_t group = 0; group < layouts.size(); ++group) {
            // A key defined in only one group is shared by the other groups.
            for (std::size_t key = 0; group && key < groups.size(); ++key) {
                if (groups[key] != 1) continue;
                for (int level = 0; level < 4; ++level) {
                    auto pos = key + level * 128;
                    layouts[group].keys[pos] = layouts[0].keys[pos];
                }
            }
            std::string name = "Layout " + std::to_string(group + 1);
            if (desc && desc->names && group < XkbNumKbdGroups && desc->names->groups[group]) {
                char* label = XGetAtomName(x, desc->names->groups[group]);
                if (label && g_utf8_validate(label, -1, nullptr)) name = label;
                XFree(label);
            } else {
                std::u16string sample;
                for (unsigned code = 24; code <= 29; ++code) sample += layouts[group].keys[code - 8];
                Text bytes(g_utf16_to_utf8(reinterpret_cast<const gunichar2*>(sample.c_str()), -1, nullptr, nullptr, nullptr), g_free);
                if (bytes && *bytes) name += " (" + std::string(bytes.get()) + ")";
            }
            names.push_back(name);
        }
        if (desc) XkbFreeKeyboard(desc, XkbAllComponentsMask, True);
    }

    // Wayland compositors may publish just the current group, not all input sources.
    bool compile(const Strings& sources) {
        std::unique_ptr<xkb_context, decltype(&xkb_context_unref)> context(
            xkb_context_new(XKB_CONTEXT_NO_FLAGS), xkb_context_unref);
        if (!context) return false;
        xkb_context_set_log_level(context.get(), XKB_LOG_LEVEL_CRITICAL);
        for (const auto& source : sources) {
            auto split = source.find('+');
            auto layout = source.substr(0, split);
            if (layout.empty()) return false;
            xkb_rule_names rules{};
            rules.layout = layout.c_str();
            rules.variant = split == std::string::npos ? "" : source.c_str() + split + 1;
            auto* map = xkb_keymap_new_from_names(context.get(), &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
            if (!map) return false;
            auto& out = layouts.emplace_back();
            for (unsigned code = 10; code <= 132; ++code) {
                if (!typingKey(code)) continue;
                for (int level = 0; level < 4; ++level) {
                    const xkb_keysym_t* syms;
                    if (xkb_keymap_key_get_syms_by_level(map, code, 0, level, &syms) == 1)
                        addSymbol(out, code, level, syms[0]);
                }
            }
            auto* name = xkb_keymap_layout_get_name(map, 0);
            names.emplace_back(name ? name : source.c_str());
            xkb_keymap_unref(map);
        }
        return layouts.size() >= 2;
    }
};

Strings desktopSources() {
    Strings sources;
    const auto* desktop = g_getenv("XDG_CURRENT_DESKTOP");
    if (desktop && g_strrstr(desktop, "KDE")) {
        GKeyFile* settings = g_key_file_new();
        Text path(g_build_filename(g_get_user_config_dir(), "kxkbrc", nullptr), g_free);
        if (g_key_file_load_from_file(settings, path.get(), G_KEY_FILE_NONE, nullptr)) {
            g_key_file_set_list_separator(settings, ',');
            gsize count = 0, variants = 0;
            auto** ids = g_key_file_get_string_list(settings, "Layout", "LayoutList", &count, nullptr);
            auto** names = g_key_file_get_string_list(settings, "Layout", "VariantList", &variants, nullptr);
            for (gsize i = 0; i < count; ++i) {
                sources.emplace_back(ids[i]);
                if (i < variants && *names[i]) sources.back() += std::string("+") + names[i];
            }
            g_strfreev(names);
            g_strfreev(ids);
        }
        g_key_file_unref(settings);
        return sources;
    }
    auto* schemas = g_settings_schema_source_get_default();
    auto* schema = schemas ? g_settings_schema_source_lookup(schemas, "org.gnome.desktop.input-sources", TRUE) : nullptr;
    if (schema) {
        if (g_settings_schema_has_key(schema, "sources")) {
            auto* settings = g_settings_new_full(schema, nullptr, nullptr);
            auto* value = g_settings_get_value(settings, "sources");
            GVariantIter iter;
            g_variant_iter_init(&iter, value);
            const char *type, *id;
            while (g_variant_iter_next(&iter, "(&s&s)", &type, &id))
                if (g_str_equal(type, "xkb")) sources.emplace_back(id);
            g_variant_unref(value);
            g_object_unref(settings);
        }
        g_settings_schema_unref(schema);
    }
    return sources;
}

constexpr unsigned modifiers[] = {ControlMask | Mod1Mask, ControlMask | ShiftMask, Mod4Mask | ShiftMask};
constexpr const char* modifierNames[] = {"Ctrl + Alt", "Ctrl + Shift", "Super + Shift"};

struct Action {
    Mode mode;
    const char* title;
    const char* description;
    const char* hint;
};

constexpr Action actions[] = {
    {Mode::Word, "Last word", "Fix the word before the caret.",
     "Fix the last word before the caret. Selected text takes priority."},
    {Mode::Phrase, "Recent phrase", "Choose how many recent words to fix.",
     "Fix up to your word limit before the caret. Selected text takes priority."},
    {Mode::Sentence, "Current sentence", "Fix text since the last sentence or line break.",
     "Stop at sentence punctuation, a new line, a tab or a change of script. Selected text takes priority."},
    {Mode::Line, "Current line", "Fix this line, even across sentences.",
     "Fix this line up to the caret. Stop at a line break, tab or change of script. Selected text takes priority."},
    {Mode::Selection, "Selection only", "Fix only the text you select.",
     "Select the text to fix, then press and release the shortcut."},
    {Mode::Clipboard, "Clipboard only", "Convert copied text for you to paste.",
     "Copy text, press the shortcut, then paste the converted text."},
};

GtkWidget* actionPicker(int mode) {
    // The popup and closed cell share a renderer and row paths. Give the
    // closed cell just the titles, and keep plain names in column 0 for ATK.
    Object<GtkListStore> menu(gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING));
    Object<GtkListStore> titles(gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING));
    int index = 0;
    for (std::size_t i = 0; i < std::size(actions); ++i) {
        const auto& item = actions[i];
        Text markup(g_markup_printf_escaped("<b>%s</b>\n<small>%s</small>", item.title, item.description), g_free);
        gtk_list_store_insert_with_values(menu.get(), nullptr, -1, 0, item.title, 1, markup.get(), -1);
        gtk_list_store_insert_with_values(titles.get(), nullptr, -1, 1, item.title, -1);
        if (int(item.mode) == mode) index = int(i);
    }
    auto* picker = gtk_combo_box_new_with_model(GTK_TREE_MODEL(menu.get()));
    auto* cell = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(picker), cell, TRUE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(picker), cell, "markup", 1);
    gtk_cell_view_set_model(GTK_CELL_VIEW(gtk_bin_get_child(GTK_BIN(picker))), GTK_TREE_MODEL(titles.get()));
    gtk_combo_box_set_popup_fixed_width(GTK_COMBO_BOX(picker), FALSE);
    gtk_combo_box_set_active(GTK_COMBO_BOX(picker), index);
    return picker;
}

constexpr const char* noCaret = "No accessible caret. Select text first or use Clipboard only.";

// An X11 client may direct focus to an inner window rather than its toplevel.
guint windowPid(GdkDisplay* display, Window window) {
    auto* x = GDK_DISPLAY_XDISPLAY(display);
    Atom property = gdk_x11_get_xatom_by_name_for_display(display, "_NET_WM_PID");
    guint pid = 0;
    gdk_x11_display_error_trap_push(display);
    while (window && window != DefaultRootWindow(x)) {
        Atom type;
        int format;
        unsigned long count, remaining;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(x, window, property, 0, 1, False, XA_CARDINAL, &type,
                               &format, &count, &remaining, &data) != Success) break;
        if (type == XA_CARDINAL && format == 32 && count == 1)
            pid = *reinterpret_cast<unsigned long*>(data);
        XFree(data);
        if (pid) break;
        Window root, parent, *children;
        unsigned n;
        if (!XQueryTree(x, window, &root, &parent, &children, &n)) break;
        XFree(children);
        window = parent;
    }
    return gdk_x11_display_error_trap_pop(display) ? 0 : pid;
}

bool focusedEditor(AtspiAccessible* object) {
    Object<AtspiStateSet> states(atspi_accessible_get_state_set(object));
    return states && atspi_state_set_contains(states.get(), ATSPI_STATE_FOCUSED) &&
           atspi_state_set_contains(states.get(), ATSPI_STATE_EDITABLE);
}

// Search only the foreground process, on demand. Bound the work even for
// applications exposing very large or cyclic accessibility trees.
Object<AtspiAccessible> findEditor(AtspiAccessible* root, gint64 until, int depth = 0) {
    if (depth >= 64 || g_get_monotonic_time() >= until) return {};
    int count = atspi_accessible_get_child_count(root, nullptr);
    for (int i = 0; i < count && g_get_monotonic_time() < until; ++i) {
        Object<AtspiAccessible> child(atspi_accessible_get_child_at_index(root, i, nullptr));
        if (!child) continue;
        if (focusedEditor(child.get())) return child;
        if (auto match = findEditor(child.get(), until, depth + 1)) return match;
    }
    return {};
}

struct Accessibility {
    int status = -1;

    ~Accessibility() {
        if (status == 0) atspi_exit();
    }

    Object<AtspiAccessible> editorFor(guint pid) {
        if (!pid) return {};
        if (status < 0) {
            status = atspi_init();
            if (status == 0) atspi_set_timeout(300, 300);
        }
        if (status != 0 && status != 1) return {};
        Object<AtspiAccessible> desktop(atspi_get_desktop(0));
        if (!desktop) return {};
        auto until = g_get_monotonic_time() + 350 * G_TIME_SPAN_MILLISECOND;
        int count = atspi_accessible_get_child_count(desktop.get(), nullptr);
        for (int i = 0; i < count && g_get_monotonic_time() < until; ++i) {
            Object<AtspiAccessible> app(atspi_accessible_get_child_at_index(desktop.get(), i, nullptr));
            if (app && atspi_accessible_get_process_id(app.get(), nullptr) == pid)
                return findEditor(app.get(), until);
        }
        return {};
    }
};

int selectionCount(AtspiText* text) {
    // GetNSelections can also return zero on a bus error.
    GError* error = nullptr;
    int count = atspi_text_get_n_selections(text, &error);
    if (!error) return count;
    g_error_free(error);
    return -1;
}

struct RecentRange {
    Object<AtspiText> field;
    Utf16 context{nullptr, g_free};
    std::u16string_view suffix;
    int first = 0, last = 0;

    bool matches() const {
        auto* object = ATSPI_ACCESSIBLE(field.get());
        atspi_accessible_clear_cache(object);
        if (!focusedEditor(object) || selectionCount(field.get()) != 1) return false;
        GError* error = nullptr;
        std::unique_ptr<AtspiRange, decltype(&g_free)> range(atspi_text_get_selection(field.get(), 0, &error), g_free);
        bool match = !error && range && range->start_offset == first && range->end_offset == last;
        g_clear_error(&error);
        return match;
    }

    void cancel() {
        if (field && matches()) atspi_text_set_caret_offset(field.get(), last, nullptr);
        *this = {};
    }
};

GtkWidget* label(const char* text) {
    auto* widget = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_line_wrap(GTK_LABEL(widget), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(widget), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(widget), 48);
    return widget;
}

class App {
    GdkDisplay* display = nullptr;
    Display* x = nullptr;
    GdkKeymap* map = nullptr;
    GtkClipboard* clipboard = nullptr;
    GtkWidget *window = nullptr, *layouts = nullptr, *status = nullptr, *instructions = nullptr;
    GtkWidget *modifier = nullptr, *letter = nullptr, *action = nullptr, *overrideList = nullptr;
    GtkWidget *phraseRow = nullptr, *phraseWords = nullptr;
    GtkWidget *source = nullptr, *options = nullptr, *switchLayout = nullptr;
    GKeyFile* config = g_key_file_new();
    std::string configPath = std::string(g_get_user_config_dir()) + "/keyturn/settings.ini";
    Keyboard keyboard;
    KeyCode hotkey = 0;
    unsigned mask = 0, locks = 0;
    bool canSimulate = false;
    Atom clipboardAtom = None;

    enum class Phase { Idle, Release, Focus, Save, Copy, Read, Restore };
    Phase phase = Phase::Idle;
    guint timer = 0;
    gint64 deadline = 0;
    Window focus = None, owner = None;
    guint32 copyTime = 0;
    std::string saved;
    Text paste{nullptr, g_free};
    bool served = false;
    bool hadText = false, emptyBeforeCopy = false, selection = false, hideAfter = false;
    bool updatingSource = false;
    unsigned generation = 0;
    Accessibility accessibility;
    RecentRange recent;

    const Action& currentAction() const {
        return actions[gtk_combo_box_get_active(GTK_COMBO_BOX(action))];
    }

    void message(const std::string& text) {
        gtk_label_set_text(GTK_LABEL(status), text.c_str());
    }

    void finish(const std::string& text) {
        if (timer) g_source_remove(timer);
        timer = 0;
        recent.cancel();
        phase = Phase::Idle;
        saved.clear();
        gtk_widget_set_sensitive(options, TRUE);
        message(text);
    }

    Window focused() const {
        Window current;
        int revert;
        XGetInputFocus(x, &current, &revert);
        return current;
    }

    bool released() const {
        XkbStateRec state{};
        if (XkbGetState(x, XkbUseCoreKbd, &state) != Success || state.base_mods || state.latched_mods)
            return false;
        // A passive grab remains active until its trigger key comes up.
        char keys[32];
        XQueryKeymap(x, keys);
        return !(keys[hotkey / 8] & (1 << (hotkey % 8)));
    }

    bool safeToType() const {
        return focus != None && focus != PointerRoot && focused() == focus && released();
    }

    const char* prepareSelection() {
        auto mode = currentAction().mode;
        if (mode == Mode::Selection) return nullptr;

        guint pid = windowPid(display, focus);
        auto object = accessibility.editorFor(pid);
        if (!object) {
            // Without AT-SPI, keep the normal copy path for X11 selections,
            // not an editor's "copy whole line" when no text is selected.
            Window primary = XGetSelectionOwner(x, XA_PRIMARY);
            if (!primary) return noCaret;
            guint ownerPid = windowPid(display, primary);
            return pid && ownerPid && ownerPid != pid ? noCaret : nullptr;
        }
        atspi_accessible_clear_cache(object.get());
        if (!focusedEditor(object.get())) return "Focus changed. Nothing copied.";
        auto role = atspi_accessible_get_role(object.get(), nullptr);
        if (role == ATSPI_ROLE_PASSWORD_TEXT) return "KeyTurn cannot edit password fields.";
        if (role == ATSPI_ROLE_INVALID || role == ATSPI_ROLE_TERMINAL) return noCaret;
        Object<AtspiText> field(atspi_accessible_get_text_iface(object.get()));
        if (!field) return noCaret;
        int selections = selectionCount(field.get());
        if (selections > 0) return nullptr;
        if (selections < 0) return noCaret;

        int caret = atspi_text_get_caret_offset(field.get(), nullptr);
        if (caret < 0) return noCaret;
        constexpr const char* nothing = "No word before the caret. Select the text to fix.";
        if (!caret) return nothing;
        int count = std::min(caret, int(keyturn::contextLimit));
        Text prefix(atspi_text_get_text(field.get(), caret - count, caret, nullptr), g_free);
        if (!prefix || g_utf8_strlen(prefix.get(), -1) != count) return noCaret;

        // AT-SPI counts Unicode characters, while recentStart uses UTF-16 units.
        glong size = 0;
        recent.context.reset(g_utf8_to_utf16(prefix.get(), -1, nullptr, &size, nullptr));
        if (!recent.context) return noCaret;
        std::u16string_view before(reinterpret_cast<const char16_t*>(recent.context.get()), size);
        if (before.size() > keyturn::contextLimit) before.remove_prefix(before.size() - keyturn::contextLimit);
        auto start = keyturn::recentStart(before, mode, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(phraseWords)));
        if (start == before.npos) return nothing;
        recent.suffix = before.substr(start);
        int length = std::count_if(recent.suffix.begin(), recent.suffix.end(),
                                   [](char16_t c) { return c < 0xdc00 || c > 0xdfff; });
        recent.first = caret - length;
        recent.last = caret;
        if (!safeToType() || !focusedEditor(object.get()) ||
            atspi_text_get_caret_offset(field.get(), nullptr) != caret || selectionCount(field.get()) != 0)
            return "Focus or selection changed. Nothing copied.";
        if (!atspi_text_add_selection(field.get(), recent.first, caret, nullptr)) return noCaret;
        recent.field = std::move(field);
        if (!recent.matches()) return "Could not select the text. Select it first or use Clipboard only.";
        return nullptr;
    }

    bool sendControl(KeySym sym) {
        KeyCode ctrl = XKeysymToKeycode(x, XK_Control_L);
        KeyCode key = XKeysymToKeycode(x, sym);
        if (!key && sym == XK_v) key = 55; // Physical V on a non-Latin-only keymap.
        if (!ctrl || !key || !safeToType()) return false;
        bool ok = XTestFakeKeyEvent(x, ctrl, True, 0);
        if (ok) {
            ok = XTestFakeKeyEvent(x, key, True, 0);
            if (ok) ok = XTestFakeKeyEvent(x, key, False, 0);
            if (!XTestFakeKeyEvent(x, ctrl, False, 0)) ok = false;
        }
        XFlush(x);
        return ok;
    }

    void restore() {
        if (XGetSelectionOwner(x, clipboardAtom) != owner) return;
        if (hadText) gtk_clipboard_set_text(clipboard, saved.c_str(), -1);
        else if (emptyBeforeCopy) gtk_clipboard_clear(clipboard);
    }

    // Serve only plain text. Don't put the old clipboard back under a slow
    // application's pending paste before anyone has requested the new text.
    bool offerPaste(Text output) {
        auto* targets = gtk_target_list_new(nullptr, 0);
        gtk_target_list_add_text_targets(targets, 0);
        int count;
        auto* entries = gtk_target_table_new_from_list(targets, &count);
        bool ok = gtk_clipboard_set_with_data(clipboard, entries, count,
            [](GtkClipboard*, GtkSelectionData* data, guint, gpointer user) {
                auto& app = *static_cast<App*>(user);
                if (gtk_selection_data_set_text(data, app.paste.get(), -1)) app.served = true;
            },
            [](GtkClipboard*, gpointer user) { static_cast<App*>(user)->paste.reset(); }, this);
        gtk_target_table_free(entries, count);
        gtk_target_list_unref(targets);
        if (ok) {
            served = false;
            paste = std::move(output);
            owner = XGetSelectionOwner(x, clipboardAtom);
        }
        auto* current = ok && owner ? gdk_x11_window_lookup_for_display(display, owner) : nullptr;
        return current && gdk_window_get_window_type(current) != GDK_WINDOW_FOREIGN;
    }

    void schedule(Phase next, guint milliseconds) {
        if (timer) g_source_remove(timer);
        phase = next;
        timer = g_timeout_add(milliseconds, [](gpointer data) -> gboolean {
            auto& app = *static_cast<App*>(data);
            app.timer = 0;
            app.tick();
            return G_SOURCE_REMOVE;
        }, this);
    }

    void tick() {
        if (phase == Phase::Restore) {
            if (paste && !served) {
                if (g_get_monotonic_time() < deadline) schedule(Phase::Restore, 125);
                else finish("Paste not confirmed. Converted text left on the clipboard.");
                return;
            }
            if (paste) restore();
            finish(gtk_label_get_text(GTK_LABEL(status)));
        } else if (phase == Phase::Focus || phase == Phase::Release) {
            bool ready = phase == Phase::Focus ? gtk_window_is_active(GTK_WINDOW(window)) : released();
            if (ready && selection && !safeToType()) finish("Focus changed. Nothing copied.");
            else if (ready) readClipboard(selection ? Phase::Save : Phase::Read);
            else if (g_get_monotonic_time() < deadline) schedule(phase, 25);
            else finish(x ? "Release the shortcut and try again." : "Focus KeyTurn, then choose Convert clipboard.");
        } else if (phase == Phase::Copy) {
            finish(!recent.field && currentAction().mode != Mode::Selection ? noCaret :
                   "No fresh copy. Select text in an app that supports Ctrl+Insert, or use Clipboard only.");
        } else {
            finish("Clipboard request timed out. Try again.");
        }
    }

    void readClipboard(Phase next) {
        if (x) {
            owner = XGetSelectionOwner(x, clipboardAtom);
            if (next == Phase::Save) emptyBeforeCopy = owner == None;
        }
        schedule(next, 2000);
        struct Request { App* app; unsigned id; };
        gtk_clipboard_request_text(clipboard, [](GtkClipboard*, const gchar* text, gpointer data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            auto& app = *request->app;
            if (app.generation == request->id && (app.phase == Phase::Read || app.phase == Phase::Save))
                app.received(text);
        }, new Request{this, ++generation});
    }

    void received(const char* text) {
        if (x && XGetSelectionOwner(x, clipboardAtom) != owner)
            return finish("Clipboard changed. Try again.");
        if (phase == Phase::Save) {
            hadText = text != nullptr;
            if (hadText) saved = text;
            if (!safeToType()) return finish("Focus or modifiers changed. Nothing copied.");
            if (const char* error = prepareSelection()) return finish(error);
            if (XGetSelectionOwner(x, clipboardAtom) != owner) return finish("Clipboard changed. Try again.");
            copyTime = gdk_x11_get_server_time(gtk_widget_get_window(window));
            schedule(Phase::Copy, 1200);
            // Ctrl+Insert avoids sending an interrupt to a terminal.
            if (!sendControl(XK_Insert)) finish("Focus or modifiers changed. Nothing pasted.");
            return;
        }
        if (!text || !*text) {
            if (selection) restore();
            return finish("No plain text found. Copy some text and try again.");
        }
        if (!x && !gtk_window_is_active(GTK_WINDOW(window))) return finish("Focus KeyTurn and try again.");
        XkbStateRec state{};
        if (x && XkbGetState(x, XkbUseCoreKbd, &state) != Success)
            return finish("Could not read the active keyboard layout.");
        std::size_t active = x ? state.group : gtk_combo_box_get_active(GTK_COMBO_BOX(source));
        if (active >= keyboard.layouts.size()) return finish("Keyboard layouts changed. Try again.");
        glong size = 0;
        Utf16 input(g_utf8_to_utf16(text, -1, nullptr, &size, nullptr), g_free);
        if (!input) return finish("The clipboard text is not valid UTF-8.");
        std::u16string_view original(reinterpret_cast<const char16_t*>(input.get()), size);
        if (recent.field && (original != recent.suffix || !recent.matches())) {
            restore();
            return finish("Text or selection changed. Nothing pasted.");
        }
        auto result = keyturn::convert(original, keyboard.layouts, active);
        bool changed = result.text != original;
        if (selection && !safeToType()) {
            restore();
            return finish("Focus or modifiers changed. Nothing pasted.");
        }
        if (x && XGetSelectionOwner(x, clipboardAtom) != owner) return finish("Clipboard changed. Try again.");
        if (changed) {
            Text output(g_utf16_to_utf8(reinterpret_cast<const gunichar2*>(result.text.data()),
                                        result.text.size(), nullptr, nullptr, nullptr), g_free);
            if (!output) return finish("Could not convert the clipboard text.");
            if (selection) {
                if (!offerPaste(std::move(output)))
                    return finish("Paste cancelled. Could not take clipboard ownership.");
                if (!sendControl(XK_v)) {
                    restore();
                    return finish("Focus or modifiers changed. Nothing pasted.");
                }
                // The editor collapses the replacement on paste. Never move
                // the caret again once the user can resume typing.
                recent = {};
            } else gtk_clipboard_set_text(clipboard, output.get(), -1);
        }
        std::string report = keyboard.names[result.source] + " → " + keyboard.names[result.target];
        if (!changed) report += " · Text unchanged";
        else report += selection ? " · Paste sent" : " · Ready to paste";
        if (x && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(switchLayout)) &&
            (!XkbLockGroup(x, XkbUseCoreKbd, result.target) ||
             XkbGetState(x, XkbUseCoreKbd, &state) != Success || state.group != result.target))
            report += " · Layout switch failed";
        if (selection && changed) {
            message(report);
            deadline = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
            schedule(Phase::Restore, 450);
        } else {
            if (selection) restore();
            finish(report);
            if (hideAfter) gtk_widget_hide(window);
        }
    }

    void ownerChanged(GdkEventOwnerChange* event) {
        if (phase == Phase::Copy && event->reason == GDK_OWNER_CHANGE_NEW_OWNER && event->owner &&
            static_cast<gint32>(event->time - copyTime) >= 0 &&
            XGetSelectionOwner(x, clipboardAtom) == GDK_WINDOW_XID(event->owner)) {
            readClipboard(Phase::Read);
        } else if (phase == Phase::Read || phase == Phase::Save) {
            finish("Clipboard changed. Try again.");
        }
    }

    void start(bool fromGrab) {
        if (phase != Phase::Idle) return;
        if (keyboard.layouts.size() < 2) {
            present();
            return;
        }
        selection = fromGrab && currentAction().mode != Mode::Clipboard;
        hideAfter = !x && !gtk_widget_get_visible(window);
        gtk_widget_set_sensitive(options, FALSE);
        deadline = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
        if (!x) {
            // Only a focused Wayland client receives the compositor's current clipboard offer.
            present();
            schedule(Phase::Focus, 80);
        } else if (fromGrab) {
            focus = focused();
            schedule(Phase::Release, 25);
        } else readClipboard(Phase::Read);
    }

    void bind() {
        Window root = DefaultRootWindow(x);
        if (hotkey) XUngrabKey(x, hotkey, AnyModifier, root);
        int key = gtk_combo_box_get_active(GTK_COMBO_BOX(letter));
        hotkey = XKeysymToKeycode(x, XK_a + key);
        if (!hotkey) {
            constexpr KeyCode physical[] = {38,56,54,40,26,41,42,43,31,44,45,46,58,57,32,33,24,27,39,28,30,55,25,53,29,52};
            hotkey = physical[key];
        }
        mask = modifiers[gtk_combo_box_get_active(GTK_COMBO_BOX(modifier))];
        locks = LockMask | XkbKeysymToModifiers(x, XK_Num_Lock) | XkbKeysymToModifiers(x, XK_Scroll_Lock);
        gdk_x11_display_error_trap_push(display);
        for (unsigned extra = locks;; extra = (extra - 1) & locks) {
            XGrabKey(x, hotkey, mask | extra, root, False, GrabModeAsync, GrabModeAsync);
            if (!extra) break;
        }
        if (gdk_x11_display_error_trap_pop(display)) {
            XUngrabKey(x, hotkey, AnyModifier, root);
            hotkey = 0;
            message("Shortcut unavailable. Choose a different combination.");
        }
    }

    static GdkFilterReturn filter(GdkXEvent* raw, GdkEvent*, gpointer data) {
        auto& app = *static_cast<App*>(data);
        auto& event = *static_cast<XEvent*>(raw);
        if (event.type != KeyPress || event.xkey.window != DefaultRootWindow(app.x) ||
            event.xkey.keycode != app.hotkey || (event.xkey.state & 0xffu & ~app.locks) != app.mask)
            return GDK_FILTER_CONTINUE;
        app.start(true);
        return GDK_FILTER_REMOVE;
    }

    bool save(bool applyLayouts = true) {
        if (x) {
            g_key_file_set_integer(config, "X11", "key", gtk_combo_box_get_active(GTK_COMBO_BOX(letter)) + 'A');
            g_key_file_set_integer(config, "X11", "modifiers", gtk_combo_box_get_active(GTK_COMBO_BOX(modifier)));
            g_key_file_set_boolean(config, "X11", "switchLayout", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(switchLayout)));
            if (canSimulate) {
                g_key_file_set_integer(config, "X11", "mode", int(currentAction().mode));
                g_key_file_set_integer(config, "X11", "phraseWords", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(phraseWords)));
                g_key_file_remove_key(config, "X11", "clipboard", nullptr);
            }
        } else {
            if (applyLayouts)
                g_key_file_set_string(config, "Wayland", "layouts", gtk_entry_get_text(GTK_ENTRY(overrideList)));
            g_key_file_set_integer(config, "Wayland", "source", gtk_combo_box_get_active(GTK_COMBO_BOX(source)));
        }
        Text dir(g_path_get_dirname(configPath.c_str()), g_free);
        return g_mkdir_with_parents(dir.get(), 0700) == 0 &&
               g_key_file_save_to_file(config, configPath.c_str(), nullptr);
    }

    void refresh() {
        if (phase == Phase::Restore && paste && served) restore();
        finish("Ready");
        keyboard = {};
        if (x) {
            keyboard.readLive(map, x);
            bind();
            const auto& choice = currentAction();
            gtk_widget_set_visible(phraseRow, choice.mode == Mode::Phrase);
            std::string hint = choice.hint;
            if (choice.mode != Mode::Clipboard)
                hint += " Uses Ctrl+Insert and Ctrl+V. Only plain clipboard text can be restored.";
            gtk_label_set_text(GTK_LABEL(instructions), hint.c_str());
        } else {
            Text custom(g_key_file_get_string(config, "Wayland", "layouts", nullptr), g_free);
            if (custom && *g_strstrip(custom.get())) {
                Strings ids;
                gchar** parts = g_strsplit(custom.get(), ",", -1);
                for (int i = 0; parts[i]; ++i) ids.emplace_back(g_strstrip(parts[i]));
                g_strfreev(parts);
                if (!keyboard.compile(ids)) keyboard = {};
            } else {
                auto ids = desktopSources();
                if (ids.size() < 2 || !keyboard.compile(ids)) {
                    keyboard = {};
                    keyboard.readLive(map, nullptr);
                }
            }
            updatingSource = true;
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(source));
            for (const auto& name : keyboard.names) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(source), name.c_str());
            int index = g_key_file_get_integer(config, "Wayland", "source", nullptr);
            if (!keyboard.names.empty()) gtk_combo_box_set_active(GTK_COMBO_BOX(source), std::clamp(index, 0, int(keyboard.names.size()) - 1));
            updatingSource = false;
        }
        std::string cycle;
        for (const auto& name : keyboard.names) {
            if (!cycle.empty()) cycle += " → ";
            cycle += name;
        }
        gtk_label_set_text(GTK_LABEL(layouts), cycle.empty() ? "No layouts found" : cycle.c_str());
        if (keyboard.layouts.size() < 2)
            message(x ? "Add at least two XKB layouts in your keyboard settings." : "Enter two or more valid XKB layouts and choose Apply.");
    }

    static void changed(GtkWidget*, gpointer data) {
        auto& app = *static_cast<App*>(data);
        bool written = app.save();
        app.refresh();
        if (!written) app.message("Could not save your settings.");
    }

    void buildOptions() {
        if (x) {
            auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            modifier = gtk_combo_box_text_new();
            for (auto* name : modifierNames) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(modifier), name);
            int mods = g_key_file_get_integer(config, "X11", "modifiers", nullptr);
            gtk_combo_box_set_active(GTK_COMBO_BOX(modifier), std::clamp(mods, 0, 2));
            letter = gtk_combo_box_text_new();
            for (char c = 'A'; c <= 'Z'; ++c) {
                char name[] = {c, 0};
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(letter), name);
            }
            int key = g_key_file_get_integer(config, "X11", "key", nullptr);
            gtk_combo_box_set_active(GTK_COMBO_BOX(letter), key >= 'A' && key <= 'Z' ? key - 'A' : 'K' - 'A');
            auto* title = gtk_label_new_with_mnemonic("_Shortcut");
            gtk_label_set_xalign(GTK_LABEL(title), 0);
            gtk_label_set_mnemonic_widget(GTK_LABEL(title), modifier);
            atk_object_set_name(gtk_widget_get_accessible(letter), "Shortcut letter");
            gtk_box_pack_start(GTK_BOX(row), title, TRUE, TRUE, 0);
            gtk_container_add(GTK_CONTAINER(row), modifier);
            gtk_container_add(GTK_CONTAINER(row), letter);
            gtk_container_add(GTK_CONTAINER(options), row);
            int mode = int(Mode::Word);
            if (!canSimulate) mode = int(Mode::Clipboard);
            else if (g_key_file_has_key(config, "X11", "mode", nullptr))
                mode = g_key_file_get_integer(config, "X11", "mode", nullptr);
            else if (g_key_file_get_boolean(config, "X11", "clipboard", nullptr))
                mode = int(Mode::Clipboard);
            auto* actionRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            action = actionPicker(mode);
            gtk_widget_set_sensitive(action, canSimulate);
            auto* actionTitle = gtk_label_new_with_mnemonic("_Action");
            gtk_label_set_xalign(GTK_LABEL(actionTitle), 0);
            gtk_label_set_mnemonic_widget(GTK_LABEL(actionTitle), action);
            gtk_box_pack_start(GTK_BOX(actionRow), actionTitle, TRUE, TRUE, 0);
            gtk_container_add(GTK_CONTAINER(actionRow), action);
            gtk_container_add(GTK_CONTAINER(options), actionRow);

            phraseRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            phraseWords = gtk_spin_button_new_with_range(1, keyturn::maxPhraseWords, 1);
            int words = g_key_file_get_integer(config, "X11", "phraseWords", nullptr);
            if (words < 1 || words > keyturn::maxPhraseWords) words = keyturn::defaultPhraseWords;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(phraseWords), words);
            auto* wordTitle = gtk_label_new_with_mnemonic("_Word limit");
            gtk_label_set_xalign(GTK_LABEL(wordTitle), 0);
            gtk_label_set_mnemonic_widget(GTK_LABEL(wordTitle), phraseWords);
            gtk_box_pack_start(GTK_BOX(phraseRow), wordTitle, TRUE, TRUE, 0);
            gtk_container_add(GTK_CONTAINER(phraseRow), phraseWords);
            gtk_container_add(GTK_CONTAINER(options), phraseRow);
            g_signal_connect(phraseWords, "value-changed", G_CALLBACK(+[](GtkSpinButton*, gpointer data) {
                auto& app = *static_cast<App*>(data);
                if (!app.save()) app.message("Could not save your settings.");
            }), this);

            switchLayout = gtk_check_button_new_with_mnemonic("Switch _keyboard layout after correction");
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(switchLayout),
                !g_key_file_has_key(config, "X11", "switchLayout", nullptr) ||
                g_key_file_get_boolean(config, "X11", "switchLayout", nullptr));
            gtk_container_add(GTK_CONTAINER(options), switchLayout);
            g_signal_connect(switchLayout, "toggled", G_CALLBACK(changed), this);
            if (!canSimulate) gtk_container_add(GTK_CONTAINER(options), label("Automatic replacement needs XTEST and XFixes."));
            g_signal_connect(modifier, "changed", G_CALLBACK(changed), this);
            g_signal_connect(letter, "changed", G_CALLBACK(changed), this);
            g_signal_connect(action, "changed", G_CALLBACK(changed), this);
        } else {
            auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            overrideList = gtk_entry_new();
            Text ids(g_key_file_get_string(config, "Wayland", "layouts", nullptr), g_free);
            gtk_entry_set_text(GTK_ENTRY(overrideList), ids ? ids.get() : "");
            gtk_entry_set_placeholder_text(GTK_ENTRY(overrideList), "Desktop layouts");
            atk_object_set_name(gtk_widget_get_accessible(overrideList), "XKB layout override");
            gtk_entry_set_max_length(GTK_ENTRY(overrideList), 128);
            gtk_box_pack_start(GTK_BOX(row), overrideList, TRUE, TRUE, 0);
            auto* apply = gtk_button_new_with_mnemonic("_Apply");
            gtk_container_add(GTK_CONTAINER(row), apply);
            gtk_container_add(GTK_CONTAINER(options), label("Override desktop layouts with XKB IDs, e.g. us,ru,de+nodeadkeys. Leave empty for automatic detection."));
            gtk_container_add(GTK_CONTAINER(options), row);
            source = gtk_combo_box_text_new();
            auto* title = gtk_label_new_with_mnemonic("_Prefer if ambiguous");
            gtk_label_set_mnemonic_widget(GTK_LABEL(title), source);
            auto* preference = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_container_add(GTK_CONTAINER(preference), title);
            gtk_box_pack_start(GTK_BOX(preference), source, TRUE, TRUE, 0);
            gtk_container_add(GTK_CONTAINER(options), preference);
            g_signal_connect(overrideList, "activate", G_CALLBACK(changed), this);
            g_signal_connect(apply, "clicked", G_CALLBACK(changed), this);
            gtk_label_set_text(GTK_LABEL(instructions), "Wayland · Clipboard only. Copy text and run keyturn --convert from a desktop shortcut. Focus KeyTurn if asked, then paste manually. Switch your input layout yourself.");
        }
    }

public:
    ~App() { g_key_file_unref(config); }

    void startup(GtkApplication* application) {
        display = gdk_display_get_default();
        map = gdk_keymap_get_for_display(display);
        clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        if (GDK_IS_X11_DISPLAY(display)) {
            x = GDK_DISPLAY_XDISPLAY(display);
            int event, error, major, minor;
            canSimulate = XTestQueryExtension(x, &event, &error, &major, &minor) &&
                          gdk_display_supports_selection_notification(display);
            clipboardAtom = gdk_x11_atom_to_xatom_for_display(display, GDK_SELECTION_CLIPBOARD);
            gdk_window_add_filter(nullptr, filter, this);
            g_signal_connect(clipboard, "owner-change", G_CALLBACK(+[](GtkClipboard*, GdkEventOwnerChange* event, gpointer data) {
                static_cast<App*>(data)->ownerChanged(event);
            }), this);
        }
        g_key_file_load_from_file(config, configPath.c_str(), G_KEY_FILE_NONE, nullptr);
        window = gtk_application_window_new(application);
        gtk_widget_add_events(window, GDK_PROPERTY_CHANGE_MASK);
        gtk_window_set_title(GTK_WINDOW(window), "KeyTurn");
        gtk_window_set_icon_name(GTK_WINDOW(window), "input-keyboard");
        gtk_window_set_default_size(GTK_WINDOW(window), 430, -1);
        auto* body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
        gtk_container_set_border_width(GTK_CONTAINER(body), 22);
        gtk_container_add(GTK_CONTAINER(window), body);
        auto* heading = label(nullptr);
        gtk_label_set_markup(GTK_LABEL(heading), "<big><b>Keyboard layouts</b></big>");
        auto* header = gtk_header_bar_new();
        gtk_header_bar_set_title(GTK_HEADER_BAR(header), "KeyTurn");
        gtk_header_bar_set_subtitle(GTK_HEADER_BAR(header), KEYTURN_RELEASE);
        gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
        gtk_window_set_titlebar(GTK_WINDOW(window), header);
        auto* website = gtk_link_button_new_with_label(KEYTURN_WEBSITE, "");
        gtk_button_set_image(GTK_BUTTON(website), gtk_image_new_from_icon_name("avatar-default-symbolic", GTK_ICON_SIZE_BUTTON));
        gtk_button_set_always_show_image(GTK_BUTTON(website), TRUE);
        gtk_widget_set_tooltip_text(website, KEYTURN_AUTHOR " · mamood.ir");
        atk_object_set_name(gtk_widget_get_accessible(website), "Creator website: " KEYTURN_AUTHOR);
        auto* repo = gtk_link_button_new_with_label(KEYTURN_REPOSITORY, "");
        Object<GInputStream> stream(g_memory_input_stream_new_from_data(githubMark, sizeof(githubMark), nullptr));
        Object<GdkPixbuf> mark(gdk_pixbuf_new_from_stream_at_scale(stream.get(), 20, 20, TRUE, nullptr, nullptr));
        gtk_button_set_image(GTK_BUTTON(repo), gtk_image_new_from_pixbuf(mark.get()));
        gtk_button_set_always_show_image(GTK_BUTTON(repo), TRUE);
        gtk_widget_set_tooltip_text(repo, "KeyTurn on GitHub");
        atk_object_set_name(gtk_widget_get_accessible(repo), "KeyTurn on GitHub");
        gtk_header_bar_pack_end(GTK_HEADER_BAR(header), repo);
        gtk_header_bar_pack_end(GTK_HEADER_BAR(header), website);
        gtk_widget_show_all(header);
        gtk_container_add(GTK_CONTAINER(body), heading);
        layouts = label(nullptr);
        gtk_container_add(GTK_CONTAINER(body), layouts);
        gtk_container_add(GTK_CONTAINER(body), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
        instructions = label(nullptr);
        buildOptions();
        gtk_container_add(GTK_CONTAINER(body), options);
        gtk_container_add(GTK_CONTAINER(body), instructions);
        status = label(nullptr);
        atk_object_set_role(gtk_widget_get_accessible(status), ATK_ROLE_STATUSBAR);
        gtk_container_add(GTK_CONTAINER(body), status);
        gtk_container_add(GTK_CONTAINER(body), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        gtk_container_add(GTK_CONTAINER(body), label("Closing keeps KeyTurn running. Launch it again to reopen settings."));
        auto* actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        auto* quit = gtk_button_new_with_mnemonic("_Quit");
        auto* run = gtk_button_new_with_mnemonic("Con_vert clipboard");
        auto* hide = gtk_button_new_with_mnemonic("_Hide");
        gtk_style_context_add_class(gtk_widget_get_style_context(hide), GTK_STYLE_CLASS_SUGGESTED_ACTION);
        gtk_box_pack_start(GTK_BOX(actions), quit, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(actions), hide, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(actions), run, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(body), actions);
        g_signal_connect_swapped(quit, "clicked", G_CALLBACK(g_application_quit), application);
        g_signal_connect_swapped(hide, "clicked", G_CALLBACK(gtk_widget_hide), window);
        g_signal_connect(window, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), nullptr);
        g_signal_connect(run, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) { static_cast<App*>(data)->start(false); }), this);
        gtk_widget_show_all(body);
        gtk_widget_realize(window);
        refresh();
        if (source) g_signal_connect(source, "changed", G_CALLBACK(+[](GtkComboBox* box, gpointer data) {
            auto& app = *static_cast<App*>(data);
            if (!app.updatingSource && gtk_combo_box_get_active(box) >= 0 && !app.save(false))
                app.message("Could not save your settings.");
        }), this);
        g_signal_connect(map, "keys-changed", G_CALLBACK(+[](GdkKeymap*, gpointer data) {
            static_cast<App*>(data)->refresh();
        }), this);
    }

    void present() { gtk_window_present(GTK_WINDOW(window)); }

    int command(GApplicationCommandLine* command) {
        auto* flags = g_application_command_line_get_options_dict(command);
        if (g_variant_dict_contains(flags, "convert")) start(false);
        else if (!g_variant_dict_contains(flags, "background")) present();
        return 0;
    }
};
} // namespace

int main(int argc, char** argv) {
    g_set_application_name("KeyTurn");
    App app;
    auto* application = gtk_application_new("io.github.keyturn.KeyTurn", G_APPLICATION_HANDLES_COMMAND_LINE);
    g_application_add_main_option(G_APPLICATION(application), "background", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
                                  "Start without showing settings", nullptr);
    g_application_add_main_option(G_APPLICATION(application), "convert", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
                                  "Convert clipboard text", nullptr);
    g_signal_connect(application, "startup", G_CALLBACK(+[](GtkApplication* instance, gpointer data) {
        static_cast<App*>(data)->startup(instance);
    }), &app);
    g_signal_connect(application, "activate", G_CALLBACK(+[](GtkApplication*, gpointer data) {
        static_cast<App*>(data)->present();
    }), &app);
    g_signal_connect(application, "command-line", G_CALLBACK(+[](GApplication*, GApplicationCommandLine* command, gpointer data) {
        return static_cast<App*>(data)->command(command);
    }), &app);
    int result = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return result;
}
