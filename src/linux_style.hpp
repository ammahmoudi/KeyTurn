#pragma once

#include "settings_theme.hpp"
#include <gtk/gtk.h>

namespace keyturn::ui {
inline GtkWidget* style(GtkWidget* widget, const char* name) {
    gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

inline void installStyle(GtkWidget* window) {
    // Leave accessibility themes in charge of all contrast and control colors.
    gchar* name = nullptr;
    g_object_get(gtk_widget_get_settings(window), "gtk-theme-name", &name, nullptr);
    const bool highContrast = name && g_str_has_prefix(name, "HighContrast");
    g_free(name);
    if (highContrast) return;
    auto* provider = gtk_css_provider_new();
    auto* css = g_strdup_printf(R"css(
        @define-color kt_canvas #%06x;
        @define-color kt_card #%06x;
        @define-color kt_text #%06x;
        @define-color kt_muted #%06x;
        @define-color kt_blue #%06x;
        @define-color kt_line #%06x;
        @define-color kt_field #%06x;
        .keyturn, .keyturn headerbar {
            background: @kt_canvas; color: @kt_text; box-shadow: none; border: 0; text-shadow: none;
        }
        .keyturn headerbar { min-height: 32px; padding: 0 6px; }
        .keyturn headerbar button { color: @kt_text; background: transparent; box-shadow: none; border-color: transparent; }
        .keyturn headerbar button:hover, .keyturn headerbar button:checked { background: @kt_line; }
        .keyturn .kt-title { font-size: 1.7em; font-weight: 600; }
        .keyturn .kt-label { font-weight: 600; }
        .keyturn .kt-secondary { color: @kt_muted; }
        .keyturn .kt-icon { color: @kt_blue; }
        .keyturn .kt-card { background: @kt_card; border: 1px solid @kt_line; border-radius: 9px; }
        .keyturn .kt-card separator.horizontal { background: @kt_line; min-height: 1px; }
        .keyturn .kt-body button, .keyturn .kt-body entry, .keyturn .kt-body spinbutton {
            background: @kt_card; color: @kt_text; border: 1px solid @kt_field;
            border-radius: 6px; box-shadow: none; text-shadow: none; min-height: 30px; padding: 0 10px;
        }
        .keyturn .kt-body button:hover { background: @kt_canvas; }
        .keyturn .kt-body button:focus, .keyturn .kt-body entry:focus, .keyturn .kt-body spinbutton:focus {
            border-color: @kt_blue; box-shadow: inset 0 0 0 1px @kt_blue;
        }
        .keyturn .kt-body button:disabled { color: @kt_muted; background: @kt_canvas; }
        .keyturn .kt-body button.kt-flat { background: transparent; border-color: transparent; padding: 0; }
        .keyturn .kt-body button.kt-flat:hover { background: @kt_line; }
        .keyturn .kt-body button.kt-link { color: @kt_blue; padding: 0 8px; }
        .keyturn .kt-body button.kt-save, .keyturn switch:checked {
            background: @kt_blue; color: white; border-color: @kt_blue;
        }
        .keyturn .kt-body button.kt-save { font-weight: 600; }
        .keyturn .kt-body button.kt-save:hover { background: shade(@kt_blue, 1.12); }
        .keyturn .kt-body button.kt-save:focus { box-shadow: inset 0 0 0 2px @kt_card; }
        .keyturn .kt-body spinbutton button, .keyturn .kt-body spinbutton entry {
            min-width: 22px; border: 0; padding: 0 5px;
        }
        .keyturn switch {
            min-height: 20px; min-width: 40px; border-radius: 12px; background: @kt_canvas;
            border: 1px solid @kt_muted; box-shadow: none;
        }
        .keyturn switch slider {
            min-width: 16px; min-height: 16px; margin: 2px; border-radius: 10px;
            border: 0; background: @kt_muted; box-shadow: none;
        }
        .keyturn switch:checked slider { background: @kt_card; }
    )css", theme::canvas, theme::card, theme::ink, theme::secondary, theme::accent, theme::edge, theme::field);
    gtk_css_provider_load_from_data(provider, css, -1, nullptr);
    g_free(css);
    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(window), GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    style(window, "keyturn");
}

// Keep dialog actions within reach on short screens and with large system fonts.
inline GtkWidget* scrollable(GtkWidget* content, int reserved) {
    auto* display = gtk_widget_get_display(content);
    auto* monitor = gdk_display_get_primary_monitor(display);
    if (!monitor) monitor = gdk_display_get_monitor(display, 0);
    GdkRectangle area;
    gdk_monitor_get_workarea(monitor, &area);
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    auto* view = GTK_SCROLLED_WINDOW(scroll);
    gtk_scrolled_window_set_policy(view, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(view, TRUE);
    gtk_scrolled_window_set_max_content_height(view, MAX(180, area.height - reserved));
    gtk_container_add(GTK_CONTAINER(scroll), content);
    return scroll;
}

inline GtkWidget* card(GtkWidget* parent) {
    auto* surface = style(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), "kt-card");
    gtk_container_add(GTK_CONTAINER(parent), surface);
    auto* contents = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start(contents, theme::inset);
    gtk_widget_set_margin_end(contents, theme::inset);
    gtk_container_add(GTK_CONTAINER(surface), contents);
    return contents;
}

inline void divider(GtkWidget* group) {
    gtk_container_add(GTK_CONTAINER(group), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
}

inline GtkWidget* row(GtkWidget* group, const char* icon, const char* title, GtkWidget* field = nullptr) {
    auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_size_request(line, -1, icon ? 60 : 46);
    if (icon) {
        auto* image = style(gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON), "kt-icon");
        gtk_image_set_pixel_size(GTK_IMAGE(image), 19);
        gtk_widget_set_size_request(image, 20, -1);
        gtk_container_add(GTK_CONTAINER(line), image);
    } else gtk_widget_set_margin_start(line, 32);
    auto* caption = gtk_label_new_with_mnemonic(title);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    if (field) gtk_label_set_mnemonic_widget(GTK_LABEL(caption), field);
    if (icon) style(caption, "kt-label");
    gtk_box_pack_start(GTK_BOX(line), caption, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(group), line);
    return line;
}

inline void control(GtkWidget* line, GtkWidget* field, int width = -1) {
    if (width > 0) gtk_widget_set_size_request(field, width, -1);
    gtk_widget_set_valign(field, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(line), field);
}

inline void detail(GtkWidget* group, GtkWidget* text) {
    gtk_widget_set_margin_start(text, 32);
    gtk_widget_set_margin_bottom(text, 16);
    gtk_container_add(GTK_CONTAINER(group), style(text, "kt-secondary"));
}
} // namespace keyturn::ui
