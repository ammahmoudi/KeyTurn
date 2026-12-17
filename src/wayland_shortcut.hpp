#pragma once

#include <gio/gio.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace keyturn {

// All calls and callbacks run on the application's GLib main thread.
class WaylandShortcut {
    static constexpr auto desktop = "org.freedesktop.portal.Desktop";
    static constexpr auto root = "/org/freedesktop/portal/desktop";
    static constexpr auto shortcuts = "org.freedesktop.portal.GlobalShortcuts";
    static constexpr auto requestInterface = "org.freedesktop.portal.Request";
    static constexpr auto sessionInterface = "org.freedesktop.portal.Session";
    static constexpr auto action = "keyturn-convert";
    static constexpr auto fallback = "No shortcut picker. Choose Set up shortcut → Copy command to add one manually.";

    struct Unref {
        void operator()(GVariant* value) const { g_variant_unref(value); }
    };
    using Variant = std::unique_ptr<GVariant, Unref>;

    // GIO completes cancelled calls too, possibly after disable() and a new enable().
    struct Call {
        WaylandShortcut* target;
        GCancellable* cancel = g_cancellable_new();
        ~Call() { g_object_unref(cancel); }
    };
    Call* pending = nullptr;

    static WaylandShortcut* finish(gpointer data) {
        std::unique_ptr<Call> call(static_cast<Call*>(data));
        if (g_cancellable_is_cancelled(call->cancel)) return nullptr;
        call->target->pending = nullptr;
        return call->target;
    }

    enum class Step { Create, Restore, Bind, List, Ready };
    Step step = Step::Create;
    GDBusConnection* bus = nullptr;
    GDBusProxy* portal = nullptr;
    gchar* owner = nullptr;
    std::function<void()> activated;
    std::function<void(const std::string&)> status;
    std::string session, request, binding;
    guint responseId = 0, closedId = 0, timeoutId = 0;
    bool hasSettings = false, bound = false;

    void close(const std::string& path, const char* interfaceName) {
        if (!path.empty())
            g_dbus_connection_call(bus, owner, path.c_str(), interfaceName, "Close", nullptr, nullptr,
                                   G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, nullptr, nullptr, nullptr);
    }

    void endRequest() {
        if (pending) g_cancellable_cancel(std::exchange(pending, nullptr)->cancel);
        if (timeoutId) g_source_remove(std::exchange(timeoutId, 0));
        if (responseId) g_dbus_connection_signal_unsubscribe(bus, std::exchange(responseId, 0));
        request.clear();
    }

    void fail(const char* message = fallback) {
        disable();
        status(message);
    }

    void settingsHint() {
        if (binding.empty()) status("Set the shortcut in desktop settings.");
        else status("Change " + binding + " in desktop settings.");
    }

    static std::string token() {
        auto* uuid = g_uuid_string_random();
        std::string value = std::string("keyturn_") + g_strdelimit(uuid, "-", '_');
        g_free(uuid);
        return value;
    }

    std::string pathFor(const char* kind, const std::string& handle) const {
        std::string sender = g_dbus_connection_get_unique_name(bus) + 1;
        std::replace(sender.begin(), sender.end(), '.', '_');
        return std::string(root) + kind + sender + '/' + handle;
    }

    void listen(std::string path) {
        if (responseId) g_dbus_connection_signal_unsubscribe(bus, responseId);
        request = std::move(path);
        responseId = g_dbus_connection_signal_subscribe(bus, owner, requestInterface, "Response",
            request.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* args, gpointer data) {
                static_cast<WaylandShortcut*>(data)->response(args);
            }, this, nullptr);
    }

    void call(const char* method, GVariant* args) {
        pending = new Call{this};
        g_dbus_proxy_call(portal, method, args, G_DBUS_CALL_FLAGS_NONE, -1, pending->cancel,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                Variant reply(g_dbus_proxy_call_finish(G_DBUS_PROXY(object), result, nullptr));
                auto* self = finish(data);
                if (!self) return;
                if (self->step == Step::Ready) { // ConfigureShortcuts has no request handle.
                    if (!reply) self->settingsHint();
                    return;
                }
                if (!reply || !g_variant_is_of_type(reply.get(), G_VARIANT_TYPE("(o)"))) return self->fail();
                const char* path;
                g_variant_get(reply.get(), "(&o)", &path);
                if (self->request != path) self->listen(path);
            }, pending);
    }

    void start(Step next) {
        step = next;
        auto handle = token();
        GVariantBuilder options;
        g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(handle.c_str()));

        // The Response signal can arrive before the asynchronous method reply.
        listen(pathFor("/request/", handle));
        timeoutId = g_timeout_add_seconds(step == Step::Bind ? 180 : 30, [](gpointer data) -> gboolean {
            auto* self = static_cast<WaylandShortcut*>(data);
            self->timeoutId = 0;
            self->fail();
            return G_SOURCE_REMOVE;
        }, this);
        if (step == Step::Create) {
            auto key = token();
            session = pathFor("/session/", key);
            g_variant_builder_add(&options, "{sv}", "session_handle_token", g_variant_new_string(key.c_str()));
            call("CreateSession", g_variant_new("(a{sv})", &options));
        } else if (step == Step::Bind) {
            GVariantBuilder entries, properties;
            g_variant_builder_init(&properties, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&properties, "{sv}", "description",
                                  g_variant_new_string("Fix text typed in the wrong keyboard layout"));
            g_variant_builder_add(&properties, "{sv}", "preferred_trigger", g_variant_new_string("CTRL+ALT+k"));
            g_variant_builder_init(&entries, G_VARIANT_TYPE("a(sa{sv})"));
            g_variant_builder_add(&entries, "(sa{sv})", action, &properties);
            call("BindShortcuts", g_variant_new("(oa(sa{sv})sa{sv})", session.c_str(), &entries, "", &options));
        } else {
            call("ListShortcuts", g_variant_new("(oa{sv})", session.c_str(), &options));
        }
    }

    void update(GVariant* entries) {
        bool found = false, described = false;
        binding.clear();
        if (entries) {
            GVariantIter iter;
            g_variant_iter_init(&iter, entries);
            const char* id;
            GVariant* properties;
            while (g_variant_iter_next(&iter, "(&s@a{sv})", &id, &properties)) {
                found = g_str_equal(id, action);
                if (found) {
                    const char* trigger;
                    described = g_variant_lookup(properties, "trigger_description", "&s", &trigger);
                    if (described) binding = trigger;
                }
                g_variant_unref(properties);
                if (found) break;
            }
        }
        if (step == Step::Restore && !found) return start(Step::Bind);
        if (step == Step::Bind && (!entries || (found && !described))) return start(Step::List);
        if (!entries) return fail();

        // A missing label is optional on a successful bind. Desktops also use
        // an empty label or a description-only change to signal unassignment.
        bound = found && (!binding.empty() || (!described && step != Step::Ready));
        step = Step::Ready;
        if (!bound) settingsHint();
        else if (binding.empty()) status("Desktop shortcut enabled.");
        else status(binding);
    }

    void response(GVariant* args) {
        endRequest();
        if (!g_variant_is_of_type(args, G_VARIANT_TYPE("(ua{sv})"))) return fail();
        guint code;
        g_variant_get_child(args, 0, "u", &code);
        if (code != 0) return fail(code == 1 ? "Shortcut request cancelled." : fallback);
        Variant results(g_variant_get_child_value(args, 1));
        if (step == Step::Create) {
            // The portal's session_handle is an object path encoded as a string.
            const char* path;
            if (!g_variant_lookup(results.get(), "session_handle", "&s", &path) || !g_variant_is_object_path(path))
                return fail();
            session = path;
            closedId = g_dbus_connection_signal_subscribe(bus, owner, sessionInterface, "Closed", path, nullptr,
                G_DBUS_SIGNAL_FLAGS_NONE,
                [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, gpointer data) {
                    auto* self = static_cast<WaylandShortcut*>(data);
                    self->session.clear();
                    self->fail();
                }, this, nullptr);
            // v1 desktops can restore actions on creation and reopen settings
            // on every bind. v2 can list past bindings before activating them.
            start(hasSettings ? Step::Bind : Step::Restore);
        } else {
            Variant entries(g_variant_lookup_value(results.get(), "shortcuts", G_VARIANT_TYPE("a(sa{sv})")));
            update(entries.get());
        }
    }

    static void signal(GDBusProxy*, const char*, const char* name, GVariant* args, gpointer data) {
        auto* self = static_cast<WaylandShortcut*>(data);
        if (self->step != Step::Ready) return;
        const char* path;
        if (g_str_equal(name, "Activated") && self->bound && g_variant_is_of_type(args, G_VARIANT_TYPE("(osta{sv})"))) {
            const char* id;
            g_variant_get_child(args, 0, "&o", &path);
            g_variant_get_child(args, 1, "&s", &id);
            if (self->session == path && g_str_equal(id, action)) self->activated();
        } else if (g_str_equal(name, "ShortcutsChanged") && g_variant_is_of_type(args, G_VARIANT_TYPE("(oa(sa{sv}))"))) {
            g_variant_get_child(args, 0, "&o", &path);
            if (self->session != path) return;
            Variant entries(g_variant_get_child_value(args, 1));
            self->update(entries.get());
        }
    }

    static void connected(GObject*, GAsyncResult* result, gpointer data) {
        auto* proxy = g_dbus_proxy_new_finish(result, nullptr);
        auto* self = finish(data);
        if (!self) {
            g_clear_object(&proxy);
            return;
        }
        self->portal = proxy;
        if (!proxy) return self->fail();
        self->owner = g_dbus_proxy_get_name_owner(proxy);
        if (!self->owner) return self->fail();
        Variant version(g_dbus_proxy_get_cached_property(proxy, "version"));
        self->hasSettings = version && g_variant_is_of_type(version.get(), G_VARIANT_TYPE_UINT32) &&
                            g_variant_get_uint32(version.get()) >= 2;
        g_signal_connect(proxy, "notify::g-name-owner", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            static_cast<WaylandShortcut*>(data)->fail();
        }), self);
        g_signal_connect(proxy, "g-signal", G_CALLBACK(signal), self);
        self->start(Step::Create);
    }

public:
    WaylandShortcut() = default;
    WaylandShortcut(const WaylandShortcut&) = delete;
    WaylandShortcut& operator=(const WaylandShortcut&) = delete;
    ~WaylandShortcut() {
        disable();
        g_clear_object(&bus);
    }

    void init(GDBusConnection* connection, std::function<void()> onActivated,
              std::function<void(const std::string&)> onStatus) {
        g_set_object(&bus, connection);
        activated = std::move(onActivated);
        status = std::move(onStatus);
    }

    void enable() {
        if (pending || bound) return;
        if (portal) {
            if (step == Step::Ready) configure();
            return;
        }
        if (!bus || !g_dbus_connection_get_unique_name(bus)) return fail();
        pending = new Call{this};
        g_dbus_proxy_new(bus, G_DBUS_PROXY_FLAGS_NONE, nullptr, desktop, root, shortcuts,
                         pending->cancel, connected, pending);
        status("Requesting shortcut…");
    }

    void disable() {
        bound = false;
        binding.clear();
        close(request, requestInterface);
        endRequest();
        if (closedId) g_dbus_connection_signal_unsubscribe(bus, std::exchange(closedId, 0));
        close(session, sessionInterface);
        session.clear();
        if (portal) g_signal_handlers_disconnect_by_data(portal, this);
        g_clear_object(&portal);
        g_clear_pointer(&owner, g_free);
    }

    bool active() const { return bound; }
    bool configurable() const { return portal && step == Step::Ready; }

    void configure() {
        if (pending || responseId) return;
        if (!configurable() || !hasSettings) return settingsHint();
        call("ConfigureShortcuts", g_variant_new("(osa{sv})", session.c_str(), "", nullptr));
    }
};

} // namespace keyturn
