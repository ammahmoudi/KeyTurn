#pragma once

#include <gio/gio.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace keyturn {
// Wayland has no compositor-independent layout setter. Use the desktop's own
// layout IDs, never assume a custom KeyTurn list has the same order as KWin.
class WaylandLayouts {
    using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
    GDBusConnection* bus = nullptr;
    bool kde = false, gnome = false;
    std::vector<std::string> available;

    Variant call(const char* method, GVariant* args, const GVariantType* result) const {
        return Variant(g_dbus_connection_call_sync(bus,
            kde ? "org.kde.keyboard" : "org.gnome.Shell",
            kde ? "/Layouts" : "/me/madhead/Shyriiwook",
            kde ? "org.kde.KeyboardLayouts" : "me.madhead.Shyriiwook",
            method, args, result, G_DBUS_CALL_FLAGS_NO_AUTO_START, 200, nullptr, nullptr), g_variant_unref);
    }

public:
    void init(GDBusConnection* connection) {
        bus = connection;
        const auto* desktop = g_getenv("XDG_CURRENT_DESKTOP");
        kde = desktop && g_strrstr(desktop, "KDE");
        gnome = desktop && g_strrstr(desktop, "GNOME");
    }

    bool isGnome() const { return gnome; }
    bool isKde() const { return kde; }
    bool supported() const { return !available.empty(); }

    void refresh() {
        available.clear();
        if (!bus) return;
        if (kde) {
            auto reply = call("getLayoutsList", nullptr, G_VARIANT_TYPE("(a(sss))"));
            if (!reply) return;
            Variant list(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
            GVariantIter iter;
            g_variant_iter_init(&iter, list.get());
            const char *id, *alias, *name;
            while (g_variant_iter_next(&iter, "(&s&s&s)", &id, &alias, &name)) available.emplace_back(id);
        } else if (gnome) {
            // Optional Shyriiwook extension. Never rewrite GNOME settings or run Shell.Eval.
            Variant reply(g_dbus_connection_call_sync(bus, "org.gnome.Shell", "/me/madhead/Shyriiwook",
                "org.freedesktop.DBus.Properties", "Get", g_variant_new("(ss)", "me.madhead.Shyriiwook", "availableLayouts"),
                G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 200, nullptr, nullptr), g_variant_unref);
            if (!reply) return;
            GVariant* value;
            g_variant_get(reply.get(), "(v)", &value);
            Variant list(value, g_variant_unref);
            if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY)) return;
            GVariantIter iter;
            g_variant_iter_init(&iter, value);
            const char* id;
            while (g_variant_iter_next(&iter, "&s", &id)) available.emplace_back(id);
        }
    }

    bool activate(const std::string& id, const std::vector<std::string>& configured) {
        refresh();
        if (kde) {
            // KWin reports the same short ID for us and us+intl. Resolve the
            // variant in the desktop's list first, then check KWin still agrees.
            auto match = std::find(configured.begin(), configured.end(), id);
            if (match == configured.end() || configured.size() != available.size()) return false;
            const auto index = static_cast<guint>(match - configured.begin());
            if (available[index] != id.substr(0, id.find('+'))) return false;
            auto reply = call("setLayout", g_variant_new("(u)", index), G_VARIANT_TYPE("(b)"));
            gboolean ok = FALSE;
            if (reply) g_variant_get(reply.get(), "(b)", &ok);
            return ok;
        }
        if (!gnome || std::find(available.begin(), available.end(), id) == available.end()) return false;
        return !!call("activate", g_variant_new("(s)", id.c_str()), G_VARIANT_TYPE_UNIT);
    }
};
} // namespace keyturn
