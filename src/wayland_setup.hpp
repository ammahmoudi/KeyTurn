#pragma once

#include "linux_style.hpp"
#include <string>

namespace keyturn::ui {
enum SetupAction { RequestShortcut = 1, StopShortcut };

// A downloaded binary need not be on the desktop session's PATH. Use the same
// shell quoting as GLib's command-line parser, including embedded apostrophes.
inline std::string shortcutCommand() {
    gchar* path = g_file_read_link("/proc/self/exe", nullptr);
    if (!path) return "keyturn --fix";
    gchar* quoted = g_shell_quote(path);
    std::string command = std::string(quoted) + " --fix";
    g_free(quoted);
    g_free(path);
    return command;
}

inline GtkWidget* guideText(const char* text, const char* css = "kt-secondary") {
    auto* label = style(gtk_label_new(text), css);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 52);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    return label;
}

inline GtkWidget* shortcutGuide(GtkWindow* parent, bool configurable, bool kde, bool hasBus) {
    auto* dialog = gtk_dialog_new_with_buttons("Set up a Wayland shortcut", parent,
        GtkDialogFlags(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT), "_Close", GTK_RESPONSE_CLOSE, nullptr);
    style(dialog, "keyturn");
    gtk_window_set_resizable(GTK_WINDOW(dialog), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(dialog), theme::width, -1);
    auto* body = style(gtk_box_new(GTK_ORIENTATION_VERTICAL, 12), "kt-body");
    gtk_container_set_border_width(GTK_CONTAINER(body), 12);
    gtk_container_set_border_width(GTK_CONTAINER(dialog), 8);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), scrollable(body, 152));
    auto add = [body](GtkWidget* widget) { gtk_container_add(GTK_CONTAINER(body), widget); };
    if (hasBus) {
        add(guideText("Use your desktop’s shortcut picker", "kt-label"));
        add(guideText("Approve one shortcut for KeyTurn. If the desktop doesn’t offer a picker, use the manual steps below instead."));
        auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        add(buttons);
        auto* request = style(gtk_button_new_with_mnemonic(configurable ? "_Change shortcut…" : "_Enable shortcut…"), "kt-save");
        control(buttons, request);
        g_signal_connect_swapped(request, "clicked", G_CALLBACK(+[](GtkDialog* d) {
            gtk_dialog_response(d, RequestShortcut);
        }), dialog);
        if (configurable) {
            auto* stop = gtk_button_new_with_mnemonic("_Disconnect");
            control(buttons, stop);
            g_signal_connect_swapped(stop, "clicked", G_CALLBACK(+[](GtkDialog* d) {
                gtk_dialog_response(d, StopShortcut);
            }), dialog);
        }
        divider(body);
    }
    add(guideText("Set a shortcut manually", "kt-label"));
    add(guideText(kde ? "1. Open System Settings → Shortcuts. Add a command or script." :
        "1. On Ubuntu / GNOME, open Settings → Keyboard → View and Customize Shortcuts → Custom Shortcuts → +. On other desktops, add a custom command shortcut."));
    add(guideText("2. Name it KeyTurn. Paste this command in the Command field. Update it if you move the app."));
    auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    add(line);
    auto* entry = gtk_entry_new();
    const auto command = shortcutCommand();
    gtk_entry_set_text(GTK_ENTRY(entry), command.c_str());
    gtk_editable_set_editable(GTK_EDITABLE(entry), FALSE);
    gtk_widget_set_tooltip_text(entry, command.c_str());
    atk_object_set_name(gtk_widget_get_accessible(entry), "Desktop shortcut command");
    gtk_box_pack_start(GTK_BOX(line), entry, TRUE, TRUE, 0);
    auto* copy = gtk_button_new_with_mnemonic("Co_py command");
    control(line, copy, 132);
    g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer field) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), gtk_entry_get_text(GTK_ENTRY(field)), -1);
        gtk_button_set_label(button, "Copied");
    }), entry);
    add(guideText("3. Assign an unused shortcut, for example Ctrl + Alt + K. Save it in your desktop settings."));
    divider(body);
    add(guideText("Try it in an editor", "kt-label"));
    add(guideText("Save your mode in KeyTurn. Press the shortcut after a word or select text first. Automatic modes need an editor that allows accessibility edits. Keep KeyTurn running for the desktop picker shortcut."));
    add(guideText("Clipboard only: copy text, press the shortcut, then paste. If asked, focus KeyTurn and choose Convert clipboard. This replaces your clipboard."));
    gtk_widget_show_all(dialog);
    return dialog;
}
} // namespace keyturn::ui
