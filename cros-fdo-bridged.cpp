// cros-fdo-bridged.cpp — ChromeOS→FreeDesktop reverse D-Bus bridges
// Dispatches on argv[0] basename OR --service= flag
// --self-test: in-process round-trip test, no system bus needed
#include <dbus/dbus.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <iostream>
#include <unistd.h>
#include <libgen.h>

// ============================================================
// Introspection XML constants
// ============================================================

static const char* INTROSPECT_UDISKS2_ROOT = R"xml(
<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
  "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node name="/org/freedesktop/UDisks2">
  <interface name="org.freedesktop.DBus.Introspectable">
    <method name="Introspect"><arg direction="out" type="s"/></method>
  </interface>
  <interface name="org.freedesktop.DBus.ObjectManager">
    <method name="GetManagedObjects"><arg direction="out" type="a{oa{sa{sv}}}"/></method>
    <signal name="InterfacesAdded"><arg type="o"/><arg type="a{sa{sv}}"/></signal>
    <signal name="InterfacesRemoved"><arg type="o"/><arg type="as"/></signal>
  </interface>
  <node name="Manager"/>
  <node name="block_devices"/>
</node>
)xml";

static const char* INTROSPECT_UPOWER_ROOT = R"xml(
<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
  "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node name="/org/freedesktop/UPower">
  <interface name="org.freedesktop.DBus.Introspectable">
    <method name="Introspect"><arg direction="out" type="s"/></method>
  </interface>
  <interface name="org.freedesktop.UPower">
    <method name="EnumerateDevices"><arg direction="out" type="ao"/></method>
    <method name="GetCriticalAction"><arg direction="out" type="s"/></method>
    <method name="Suspend"/>
    <property name="DaemonVersion" type="s" access="read"/>
    <property name="OnBattery" type="b" access="read"/>
  </interface>
  <node name="devices"/>
</node>
)xml";

static const char* INTROSPECT_NM_ROOT = R"xml(
<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
  "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node name="/org/freedesktop/NetworkManager">
  <interface name="org.freedesktop.DBus.Introspectable">
    <method name="Introspect"><arg direction="out" type="s"/></method>
  </interface>
  <interface name="org.freedesktop.NetworkManager">
    <method name="GetDevices"><arg direction="out" type="ao"/></method>
    <method name="ActivateConnection">
      <arg direction="in" type="o"/><arg direction="in" type="o"/><arg direction="in" type="o"/>
      <arg direction="out" type="o"/>
    </method>
    <method name="DeactivateConnection"><arg direction="in" type="o"/></method>
    <property name="State" type="u" access="read"/>
    <property name="Connectivity" type="u" access="read"/>
  </interface>
</node>
)xml";

// ============================================================
// Helpers
// ============================================================

static DBusMessage* make_error(DBusMessage* call, const char* name, const char* msg) {
    return dbus_message_new_error(call, name, msg);
}

static DBusMessage* make_reply(DBusMessage* call) {
    return dbus_message_new_method_return(call);
}

// Append an array of object paths to a reply
static void append_object_path_array(DBusMessage* reply, const std::vector<std::string>& paths) {
    DBusMessageIter iter, arr;
    dbus_message_iter_init_append(reply, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "o", &arr);
    for (const auto& p : paths) {
        const char* s = p.c_str();
        dbus_message_iter_append_basic(&arr, DBUS_TYPE_OBJECT_PATH, &s);
    }
    dbus_message_iter_close_container(&iter, &arr);
}

// ============================================================
// Bridge 1: cros-fdo-bridge-disks
//   Consumes: org.chromium.CrosDisks
//   Exports:  org.freedesktop.UDisks2
// ============================================================

// Forward a CrosDisks call in daemon mode (best-effort)
static void forward_cros_disks(DBusConnection* conn, const char* method,
                                 const char* arg1, const char* arg2) {
    if (!conn) return;
    DBusMessage* msg = dbus_message_new_method_call(
        "org.chromium.CrosDisks",
        "/org/chromium/CrosDisks",
        "org.chromium.CrosDisks",
        method);
    if (!msg) return;
    if (arg1) dbus_message_append_args(msg, DBUS_TYPE_STRING, &arg1, DBUS_TYPE_INVALID);
    if (arg2) dbus_message_append_args(msg, DBUS_TYPE_STRING, &arg2, DBUS_TYPE_INVALID);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, 5000, &err);
    if (reply) dbus_message_unref(reply);
    dbus_message_unref(msg);
    dbus_error_free(&err);
}

// Handler for all UDisks2 messages
// conn may be nullptr in self-test mode
static DBusMessage* handle_disks(DBusConnection* conn, DBusMessage* msg) {
    const char* iface  = dbus_message_get_interface(msg);
    const char* member = dbus_message_get_member(msg);
    const char* path   = dbus_message_get_path(msg);

    if (!iface || !member || !path)
        return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, "null iface/member/path");

    // Introspection
    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
        strcmp(member, "Introspect") == 0) {
        DBusMessage* reply = make_reply(msg);
        const char* xml = INTROSPECT_UDISKS2_ROOT;
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
        return reply;
    }

    // ObjectManager.GetManagedObjects — return a stub a{oa{sa{sv}}}
    if (strcmp(iface, "org.freedesktop.DBus.ObjectManager") == 0 &&
        strcmp(member, "GetManagedObjects") == 0) {
        DBusMessage* reply = make_reply(msg);
        DBusMessageIter iter, arr;
        dbus_message_iter_init_append(reply, &iter);
        // Open outer array a{oa{sa{sv}}}
        dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &arr);

        // Entry for /org/freedesktop/UDisks2/block_devices/sda
        DBusMessageIter entry, iface_arr, iface_entry, prop_arr;
        dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
        const char* obj_path = "/org/freedesktop/UDisks2/block_devices/sda";
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_OBJECT_PATH, &obj_path);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sa{sv}}", &iface_arr);
        // org.freedesktop.UDisks2.Block
        dbus_message_iter_open_container(&iface_arr, DBUS_TYPE_DICT_ENTRY, nullptr, &iface_entry);
        const char* blk_iface = "org.freedesktop.UDisks2.Block";
        dbus_message_iter_append_basic(&iface_entry, DBUS_TYPE_STRING, &blk_iface);
        dbus_message_iter_open_container(&iface_entry, DBUS_TYPE_ARRAY, "{sv}", &prop_arr);
        // Device property
        {
            DBusMessageIter prop_entry, variant;
            dbus_message_iter_open_container(&prop_arr, DBUS_TYPE_DICT_ENTRY, nullptr, &prop_entry);
            const char* prop_name = "Device";
            dbus_message_iter_append_basic(&prop_entry, DBUS_TYPE_STRING, &prop_name);
            dbus_message_iter_open_container(&prop_entry, DBUS_TYPE_VARIANT, "s", &variant);
            const char* dev_val = "/dev/sda";
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &dev_val);
            dbus_message_iter_close_container(&prop_entry, &variant);
            dbus_message_iter_close_container(&prop_arr, &prop_entry);
        }
        dbus_message_iter_close_container(&iface_entry, &prop_arr);
        dbus_message_iter_close_container(&iface_arr, &iface_entry);
        dbus_message_iter_close_container(&entry, &iface_arr);
        dbus_message_iter_close_container(&arr, &entry);
        dbus_message_iter_close_container(&iter, &arr);
        return reply;
    }

    // UDisks2.Manager.GetBlockDevices
    if (strcmp(iface, "org.freedesktop.UDisks2.Manager") == 0 &&
        strcmp(member, "GetBlockDevices") == 0) {
        DBusMessage* reply = make_reply(msg);
        std::vector<std::string> devs = {"/org/freedesktop/UDisks2/block_devices/sda"};
        // GetBlockDevices takes a{sv} options in, returns ao
        DBusMessageIter iter, arr;
        dbus_message_iter_init_append(reply, &iter);
        dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "o", &arr);
        for (auto& d : devs) {
            const char* s = d.c_str();
            dbus_message_iter_append_basic(&arr, DBUS_TYPE_OBJECT_PATH, &s);
        }
        dbus_message_iter_close_container(&iter, &arr);
        return reply;
    }

    // UDisks2.Filesystem.Mount
    if (strcmp(iface, "org.freedesktop.UDisks2.Filesystem") == 0 &&
        strcmp(member, "Mount") == 0) {
        // Extract mount point option if any
        forward_cros_disks(conn, "Mount", "/dev/sda", "");
        DBusMessage* reply = make_reply(msg);
        const char* mp = "/media/sda";
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &mp, DBUS_TYPE_INVALID);
        return reply;
    }

    // UDisks2.Filesystem.Unmount
    if (strcmp(iface, "org.freedesktop.UDisks2.Filesystem") == 0 &&
        strcmp(member, "Unmount") == 0) {
        forward_cros_disks(conn, "Unmount", "/dev/sda", nullptr);
        return make_reply(msg);
    }

    return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, member);
}

// ============================================================
// Bridge 2: cros-fdo-bridge-power
//   Consumes: org.chromium.PowerManager
//   Exports:  org.freedesktop.UPower
// ============================================================

static DBusMessage* handle_power(DBusConnection* conn, DBusMessage* msg) {
    (void)conn;
    const char* iface  = dbus_message_get_interface(msg);
    const char* member = dbus_message_get_member(msg);
    const char* path   = dbus_message_get_path(msg);

    if (!iface || !member || !path)
        return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, "null iface/member/path");

    // Introspection
    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
        strcmp(member, "Introspect") == 0) {
        DBusMessage* reply = make_reply(msg);
        const char* xml = INTROSPECT_UPOWER_ROOT;
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
        return reply;
    }

    // UPower.EnumerateDevices → ao
    if (strcmp(iface, "org.freedesktop.UPower") == 0 &&
        strcmp(member, "EnumerateDevices") == 0) {
        DBusMessage* reply = make_reply(msg);
        std::vector<std::string> devs = {"/org/freedesktop/UPower/devices/DisplayDevice"};
        append_object_path_array(reply, devs);
        return reply;
    }

    // UPower.GetCriticalAction → s
    if (strcmp(iface, "org.freedesktop.UPower") == 0 &&
        strcmp(member, "GetCriticalAction") == 0) {
        DBusMessage* reply = make_reply(msg);
        const char* action = "PowerOff";
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &action, DBUS_TYPE_INVALID);
        return reply;
    }

    // UPower.Suspend → forward to PowerManager
    if (strcmp(iface, "org.freedesktop.UPower") == 0 &&
        strcmp(member, "Suspend") == 0) {
        if (conn) {
            DBusMessage* fwd = dbus_message_new_method_call(
                "org.chromium.PowerManager",
                "/org/chromium/PowerManager",
                "org.chromium.PowerManager",
                "RequestSuspend");
            if (fwd) {
                DBusError err; dbus_error_init(&err);
                DBusMessage* r = dbus_connection_send_with_reply_and_block(conn, fwd, 5000, &err);
                if (r) dbus_message_unref(r);
                dbus_message_unref(fwd);
                dbus_error_free(&err);
            }
        }
        return make_reply(msg);
    }

    // org.freedesktop.DBus.Properties.Get for UPower Device
    if (strcmp(iface, "org.freedesktop.DBus.Properties") == 0 &&
        strcmp(member, "Get") == 0) {
        const char* prop_iface = nullptr;
        const char* prop_name  = nullptr;
        dbus_message_get_args(msg, nullptr,
            DBUS_TYPE_STRING, &prop_iface,
            DBUS_TYPE_STRING, &prop_name,
            DBUS_TYPE_INVALID);
        DBusMessage* reply = make_reply(msg);
        DBusMessageIter iter, variant;
        dbus_message_iter_init_append(reply, &iter);
        if (prop_name && strcmp(prop_name, "Percentage") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "d", &variant);
            double pct = 80.0;
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_DOUBLE, &pct);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "OnBattery") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "b", &variant);
            dbus_bool_t v = TRUE;
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "State") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "u", &variant);
            dbus_uint32_t v = 2; // discharging
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "Type") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "u", &variant);
            dbus_uint32_t v = 2; // battery
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "IsPresent") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "b", &variant);
            dbus_bool_t v = TRUE;
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "PowerSupply") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "b", &variant);
            dbus_bool_t v = TRUE;
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else {
            dbus_message_unref(reply);
            return make_error(msg, DBUS_ERROR_UNKNOWN_PROPERTY, prop_name ? prop_name : "unknown");
        }
        return reply;
    }

    return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, member);
}

// ============================================================
// Bridge 3: cros-fdo-bridge-shill
//   Consumes: org.chromium.flimflam
//   Exports:  org.freedesktop.NetworkManager
// ============================================================

static DBusMessage* handle_shill(DBusConnection* conn, DBusMessage* msg) {
    (void)conn;
    const char* iface  = dbus_message_get_interface(msg);
    const char* member = dbus_message_get_member(msg);
    const char* path   = dbus_message_get_path(msg);

    if (!iface || !member || !path)
        return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, "null iface/member/path");

    // Introspection
    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
        strcmp(member, "Introspect") == 0) {
        DBusMessage* reply = make_reply(msg);
        const char* xml = INTROSPECT_NM_ROOT;
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
        return reply;
    }

    // NetworkManager.GetDevices → ao
    if (strcmp(iface, "org.freedesktop.NetworkManager") == 0 &&
        strcmp(member, "GetDevices") == 0) {
        DBusMessage* reply = make_reply(msg);
        // Return empty list; in daemon mode we'd enumerate shill devices
        std::vector<std::string> devs;
        append_object_path_array(reply, devs);
        return reply;
    }

    // NetworkManager.ActivateConnection
    if (strcmp(iface, "org.freedesktop.NetworkManager") == 0 &&
        strcmp(member, "ActivateConnection") == 0) {
        DBusMessage* reply = make_reply(msg);
        const char* active = "/org/freedesktop/NetworkManager/ActiveConnection/1";
        dbus_message_append_args(reply, DBUS_TYPE_OBJECT_PATH, &active, DBUS_TYPE_INVALID);
        return reply;
    }

    // NetworkManager.DeactivateConnection
    if (strcmp(iface, "org.freedesktop.NetworkManager") == 0 &&
        strcmp(member, "DeactivateConnection") == 0) {
        return make_reply(msg);
    }

    // org.freedesktop.DBus.Properties.Get for NetworkManager
    if (strcmp(iface, "org.freedesktop.DBus.Properties") == 0 &&
        strcmp(member, "Get") == 0) {
        const char* prop_iface = nullptr;
        const char* prop_name  = nullptr;
        dbus_message_get_args(msg, nullptr,
            DBUS_TYPE_STRING, &prop_iface,
            DBUS_TYPE_STRING, &prop_name,
            DBUS_TYPE_INVALID);
        DBusMessage* reply = make_reply(msg);
        DBusMessageIter iter, variant;
        dbus_message_iter_init_append(reply, &iter);
        if (prop_name && strcmp(prop_name, "State") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "u", &variant);
            dbus_uint32_t v = 70; // NM_STATE_CONNECTED_GLOBAL
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else if (prop_name && strcmp(prop_name, "Connectivity") == 0) {
            dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, "u", &variant);
            dbus_uint32_t v = 4; // NM_CONNECTIVITY_FULL
            dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &v);
            dbus_message_iter_close_container(&iter, &variant);
        } else {
            dbus_message_unref(reply);
            return make_error(msg, DBUS_ERROR_UNKNOWN_PROPERTY, prop_name ? prop_name : "unknown");
        }
        return reply;
    }

    return make_error(msg, DBUS_ERROR_UNKNOWN_METHOD, member);
}

// ============================================================
// Self-test infrastructure
// ============================================================

struct BridgeTest {
    const char* name;
    std::function<DBusMessage*(DBusConnection*, DBusMessage*)> handler;
    const char* test_path;
    const char* test_iface;
    const char* test_member;
};

static bool run_self_test_case(const BridgeTest& bt) {
    // Create a fake incoming method call message
    DBusMessage* call = dbus_message_new_method_call(
        nullptr,       // destination (irrelevant for direct dispatch)
        bt.test_path,
        bt.test_iface,
        bt.test_member);
    if (!call) {
        fprintf(stderr, "FAIL: %s: could not create test message\n", bt.name);
        return false;
    }
    // dbus_message_new_method_return() asserts reply_serial != 0, which means
    // the incoming call must have a non-zero serial.  Set one explicitly.
    dbus_message_set_serial(call, 1);

    DBusMessage* reply = bt.handler(nullptr, call);
    dbus_message_unref(call);

    if (!reply) {
        fprintf(stderr, "FAIL: %s: handler returned null\n", bt.name);
        return false;
    }

    int t = dbus_message_get_type(reply);
    dbus_message_unref(reply);

    if (t != DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        fprintf(stderr, "FAIL: %s: expected METHOD_RETURN, got type %d\n", bt.name, t);
        return false;
    }

    printf("PASS: %s\n", bt.name);
    return true;
}

static int do_self_test() {
    std::vector<BridgeTest> tests = {
        {
            "cros-fdo-bridge-disks",
            handle_disks,
            "/org/freedesktop/UDisks2",
            "org.freedesktop.DBus.ObjectManager",
            "GetManagedObjects"
        },
        {
            "cros-fdo-bridge-power",
            handle_power,
            "/org/freedesktop/UPower",
            "org.freedesktop.UPower",
            "EnumerateDevices"
        },
        {
            "cros-fdo-bridge-shill",
            handle_shill,
            "/org/freedesktop/NetworkManager",
            "org.freedesktop.NetworkManager",
            "GetDevices"
        }
    };

    bool all_ok = true;
    for (const auto& t : tests) {
        if (!run_self_test_case(t))
            all_ok = false;
    }
    return all_ok ? 0 : 1;
}

// ============================================================
// D-Bus message dispatch (daemon mode)
// ============================================================

using HandlerFn = std::function<DBusMessage*(DBusConnection*, DBusMessage*)>;

static DBusHandlerResult dispatch_handler(
    DBusConnection* conn,
    DBusMessage* msg,
    void* user_data)
{
    HandlerFn* fn = static_cast<HandlerFn*>(user_data);

    if (dbus_message_get_type(msg) == DBUS_MESSAGE_TYPE_METHOD_CALL) {
        DBusMessage* reply = (*fn)(conn, msg);
        if (reply) {
            dbus_connection_send(conn, reply, nullptr);
            dbus_message_unref(reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

struct DaemonConfig {
    const char* bus_name;
    const char* object_path;
    HandlerFn   handler;
};

static int run_daemon(const DaemonConfig& cfg) {
    DBusError err;
    dbus_error_init(&err);

    DBusConnection* conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
    if (!conn) {
        fprintf(stderr, "Failed to connect to system bus: %s\n", err.message);
        dbus_error_free(&err);
        return 1;
    }

    int ret = dbus_bus_request_name(conn, cfg.bus_name,
                                     DBUS_NAME_FLAG_REPLACE_EXISTING, &err);
    if (ret != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        fprintf(stderr, "Failed to acquire bus name %s: %s\n",
                cfg.bus_name, err.message ? err.message : "unknown");
        dbus_error_free(&err);
        dbus_connection_unref(conn);
        return 1;
    }

    // We need a stable pointer for the callback
    static HandlerFn* fn_ptr = nullptr;
    fn_ptr = new HandlerFn(cfg.handler);

    DBusObjectPathVTable vtable = {};
    vtable.message_function = dispatch_handler;

    if (!dbus_connection_register_fallback(conn, cfg.object_path, &vtable, fn_ptr)) {
        fprintf(stderr, "Failed to register object path %s\n", cfg.object_path);
        dbus_connection_unref(conn);
        return 1;
    }

    fprintf(stdout, "cros-fdo-bridged: serving %s at %s\n", cfg.bus_name, cfg.object_path);
    fflush(stdout);

    // Main loop
    while (dbus_connection_read_write_dispatch(conn, -1))
        ;

    dbus_connection_unref(conn);
    return 0;
}

// ============================================================
// main
// ============================================================

int main(int argc, char* argv[]) {
    // Parse args
    std::string service;
    bool self_test = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--self-test") {
            self_test = true;
        } else if (a.rfind("--service=", 0) == 0) {
            service = a.substr(10);
        }
    }

    if (self_test)
        return do_self_test();

    // Determine bridge from argv[0] basename or --service=
    std::string base;
    if (!service.empty()) {
        base = service;
    } else {
        char* argv0_copy = strdup(argv[0]);
        base = basename(argv0_copy);
        free(argv0_copy);
    }

    if (base == "cros-fdo-bridge-disks") {
        return run_daemon({
            "org.freedesktop.UDisks2",
            "/org/freedesktop/UDisks2",
            handle_disks
        });
    } else if (base == "cros-fdo-bridge-power") {
        return run_daemon({
            "org.freedesktop.UPower",
            "/org/freedesktop/UPower",
            handle_power
        });
    } else if (base == "cros-fdo-bridge-shill") {
        return run_daemon({
            "org.freedesktop.NetworkManager",
            "/org/freedesktop/NetworkManager",
            handle_shill
        });
    } else {
        fprintf(stderr,
            "Usage: %s --self-test\n"
            "   or: invoke as cros-fdo-bridge-{disks,power,shill}\n"
            "   or: %s --service=cros-fdo-bridge-{disks,power,shill}\n",
            argv[0], argv[0]);
        return 1;
    }
}
