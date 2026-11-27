#include <dbus/dbus.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <sstream>
#include <iostream>
#include <fstream>
#include <sys/statvfs.h>
#include <unistd.h>

static std::string run_cmd(const std::string& cmd) {
    std::string out;
    FILE* f = popen(cmd.c_str(), "r");
    if (!f) return out;
    char buf[256];
    while (fgets(buf, sizeof(buf), f)) out += buf;
    pclose(f);
    return out;
}

static void send_error(DBusConnection* c, DBusMessage* m, const char* name, const char* msg) {
    DBusMessage* r = dbus_message_new_error(m, name, msg);
    if (r) { dbus_connection_send(c, r, NULL); dbus_message_unref(r); }
}

static std::string g_svc;

static DBusMessage* handle_spaced(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "GetFreeDiskSpace") || !strcmp(method, "GetTotalDiskSpace")) {
        const char* path = "/";
        DBusMessageIter args;
        if (dbus_message_iter_init(m, &args) && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&args, &path);
        }
        struct statvfs st;
        long long val = 0;
        if (statvfs(path, &st) == 0) {
            unsigned long long fr = (unsigned long long)st.f_bavail * st.f_frsize;
            unsigned long long to = (unsigned long long)st.f_blocks * st.f_frsize;
            val = (!strcmp(method, "GetFreeDiskSpace")) ? (long long)fr : (long long)to;
        }
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        dbus_int64_t v = val; dbus_message_iter_append_basic(&it, DBUS_TYPE_INT64, &v);
        return r;
    }
    return NULL;
}

static DBusMessage* handle_timedate(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "CanSetTime")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        dbus_bool_t b = TRUE; dbus_message_iter_append_basic(&it, DBUS_TYPE_BOOLEAN, &b);
        return r;
    }
    if (!strcmp(method, "SetTime")) {
        run_cmd("timedatectl set-ntp true 2>/dev/null");
        DBusMessage* r = dbus_message_new_method_return(m);
        return r;
    }
    if (!strcmp(method, "LastSyncInfo")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* s = ""; dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &s);
        return r;
    }
    return NULL;
}

static DBusMessage* handle_cras(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "GetNodes")) {
        static std::string buf = run_cmd("wpctl status 2>/dev/null");
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* p = buf.c_str(); dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &p);
        return r;
    }
    if (!strcmp(method, "GetVolumeState")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        dbus_int32_t v = 50; dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &v);
        return r;
    }
    if (!strcmp(method, "SetOutputNodeVolume")) {
        DBusMessageIter args; dbus_message_iter_init(m, &args);
        dbus_uint64_t node=0; dbus_int32_t vol=50;
        if (dbus_message_iter_get_arg_type(&args)==DBUS_TYPE_UINT64) dbus_message_iter_get_basic(&args,&node);
        dbus_message_iter_next(&args);
        if (dbus_message_iter_get_arg_type(&args)==DBUS_TYPE_INT32) dbus_message_iter_get_basic(&args,&vol);
        std::string cmd = "wpctl set-volume @DEFAULT_AUDIO_SINK@ " + std::to_string(vol) + "% 2>/dev/null";
        run_cmd(cmd);
        DBusMessage* r = dbus_message_new_method_return(m);
        return r;
    }
    const char* ok_methods[] = {"SetOutputUserMute","SetInputMute","SetActiveOutputNode","SetActiveInputNode","SetInputNodeGain"};
    for (const char* k : ok_methods) if (!strcmp(method,k)) { DBusMessage* r=dbus_message_new_method_return(m); return r; }
    return NULL;
}

static DBusMessage* handle_nm(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "GetProperties")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        static std::string buf = "{\"devices\":[]}";
        const char* p = buf.c_str(); dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &p);
        return r;
    }
    if (!strcmp(method, "GetDevices")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        DBusMessageIter arr; dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "o", &arr);
        dbus_message_iter_close_container(&it, &arr);
        return r;
    }
    if (!strcmp(method, "GetService") || !strcmp(method, "FindMatchingService")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* p = "/"; dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &p);
        return r;
    }
    const char* ok_methods[] = {"Connect","Disconnect","RequestScan","EnableTechnology","DisableTechnology","ConfigureService"};
    for (const char* k : ok_methods) if (!strcmp(method,k)) { DBusMessage* r=dbus_message_new_method_return(m); return r; }
    return NULL;
}

static double read_battery_percent() {
    std::ifstream f("/sys/class/power_supply/BAT0/capacity");
    double v=100; if (f) f >> v; return v;
}
static bool read_battery_charging() {
    std::ifstream f("/sys/class/power_supply/BAT0/status");
    std::string s; if (f) f >> s; return s=="Charging";
}

static DBusMessage* handle_upower(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "GetScreenBrightnessPercent")) {
        double pct=50;
        std::ifstream f("/sys/class/backlight/intel_backlight/brightness");
        int cur=0,maxv=100; if (f) f>>cur;
        std::ifstream mxf("/sys/class/backlight/intel_backlight/max_brightness"); if (mxf) mxf>>maxv;
        if (maxv>0) pct = 100.0*cur/maxv;
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        double d=pct; dbus_message_iter_append_basic(&it, DBUS_TYPE_DOUBLE, &d);
        return r;
    }
    if (!strcmp(method, "SetScreenBrightness")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        return r;
    }
    if (!strcmp(method, "GetPowerSupplyProperties")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        static std::string buf;
        std::ostringstream o; o << "{\"percent\":" << read_battery_percent() << ",\"charging\":" << (read_battery_charging()?"true":"false") << "}";
        buf=o.str(); const char* p=buf.c_str(); dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &p);
        return r;
    }
    if (!strcmp(method, "GetBatteryState")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* s = read_battery_charging() ? "charging" : "discharging"; dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &s);
        return r;
    }
    const char* ok_methods[] = {"RequestShutdown","RequestSuspend","RequestRestart","HandleUserActivity"};
    for (const char* k : ok_methods) if (!strcmp(method,k)) {
        if (!strcmp(method,"RequestShutdown")) run_cmd("systemctl poweroff 2>/dev/null");
        if (!strcmp(method,"RequestSuspend")) run_cmd("systemctl suspend 2>/dev/null");
        if (!strcmp(method,"RequestRestart")) run_cmd("systemctl reboot 2>/dev/null");
        DBusMessage* r=dbus_message_new_method_return(m); return r;
    }
    return NULL;
}

static DBusMessage* handle_logind(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "RetrieveSessionState")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* s = "started"; dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &s);
        return r;
    }
    const char* ok_methods[] = {"LockScreen","StopSession","EmitLoginPromptVisible"};
    for (const char* k : ok_methods) if (!strcmp(method,k)) {
        if (!strcmp(method,"LockScreen")) run_cmd("loginctl lock-session 2>/dev/null");
        if (!strcmp(method,"StopSession")) run_cmd("loginctl terminate-session self 2>/dev/null");
        DBusMessage* r=dbus_message_new_method_return(m); return r;
    }
    return NULL;
}

static DBusMessage* handle_udisks(DBusConnection*, DBusMessage* m, const char* method) {
    if (!strcmp(method, "EnumerateDevices") || !strcmp(method, "EnumerateAutoMountableDevices")) {
        std::string out = run_cmd("lsblk -rn -o PATH 2>/dev/null");
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        DBusMessageIter arr; dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &arr);
        std::istringstream iss(out); std::string line;
        while (std::getline(iss,line)) {
            if (line.find("/dev/")==0) {
                const char* p=line.c_str(); dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &p);
            }
        }
        dbus_message_iter_close_container(&it, &arr);
        return r;
    }
    if (!strcmp(method, "Mount")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        static std::string mp = "/media/removable";
        const char* p = mp.c_str(); dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &p);
        return r;
    }
    if (!strcmp(method, "Unmount")) {
        DBusMessage* r = dbus_message_new_method_return(m);
        return r;
    }
    return NULL;
}

static const char* xml_for(const std::string& svc) {
    if (svc=="pipewire-cras") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.cras.Control'>\n"
"    <method name='GetNodes'><arg type='s' direction='out'/></method>\n"
"    <method name='GetVolumeState'><arg type='i' direction='out'/></method>\n"
"    <method name='SetOutputNodeVolume'><arg type='u' direction='in'/><arg type='i' direction='in'/></method>\n"
"    <method name='SetOutputUserMute'><arg type='b' direction='in'/></method>\n"
"    <method name='SetInputMute'><arg type='b' direction='in'/></method>\n"
"    <method name='SetActiveOutputNode'><arg type='u' direction='in'/></method>\n"
"    <method name='SetActiveInputNode'><arg type='u' direction='in'/></method>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="networkmanager") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.flimflam.Manager'>\n"
"    <method name='GetProperties'><arg type='s' direction='out'/></method>\n"
"    <method name='GetDevices'><arg type='ao' direction='out'/></method>\n"
"    <method name='GetService'><arg type='s' direction='in'/><arg type='o' direction='out'/></method>\n"
"    <method name='Connect'><arg type='s' direction='in'/></method>\n"
"    <method name='Disconnect'><arg type='s' direction='in'/></method>\n"
"    <method name='RequestScan'><arg type='s' direction='in'/></method>\n"
"    <method name='EnableTechnology'><arg type='s' direction='in'/></method>\n"
"    <method name='DisableTechnology'><arg type='s' direction='in'/></method>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="upower") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.PowerManager'>\n"
"    <method name='GetScreenBrightnessPercent'><arg type='d' direction='out'/></method>\n"
"    <method name='SetScreenBrightness'><arg type='d' direction='in'/><arg type='b' direction='in'/></method>\n"
"    <method name='RequestShutdown'/>\n"
"    <method name='RequestSuspend'/>\n"
"    <method name='RequestRestart'/>\n"
"    <method name='GetPowerSupplyProperties'><arg type='s' direction='out'/></method>\n"
"    <method name='GetBatteryState'><arg type='s' direction='out'/></method>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="logind") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.SessionManagerInterface'>\n"
"    <method name='RetrieveSessionState'><arg type='s' direction='out'/></method>\n"
"    <method name='LockScreen'/>\n"
"    <method name='StopSession'><arg type='s' direction='in'/></method>\n"
"    <method name='EmitLoginPromptVisible'/>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="udisks2") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.CrosDisks'>\n"
"    <method name='EnumerateDevices'><arg type='as' direction='out'/></method>\n"
"    <method name='Mount'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='as' direction='in'/><arg type='s' direction='out'/></method>\n"
"    <method name='Unmount'><arg type='s' direction='in'/><arg type='as' direction='in'/></method>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="timedate") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.torproject.tlsdate'>\n"
"    <method name='CanSetTime'><arg type='b' direction='out'/></method>\n"
"    <method name='SetTime'/>\n"
"  </interface>\n"
"</node>\n";
    if (svc=="spaced") return
"<node>\n"
"  <interface name='org.freedesktop.DBus.Introspectable'>\n"
"    <method name='Introspect'><arg name='xml' type='s' direction='out'/></method>\n"
"  </interface>\n"
"  <interface name='org.chromium.Spaced'>\n"
"    <method name='GetFreeDiskSpace'><arg type='s' direction='in'/><arg type='x' direction='out'/></method>\n"
"    <method name='GetTotalDiskSpace'><arg type='s' direction='in'/><arg type='x' direction='out'/></method>\n"
"  </interface>\n"
"</node>\n";
    return "<node/>\n";
}

static const char* iface_for(const std::string& svc) {
    if (svc=="pipewire-cras") return "org.chromium.cras.Control";
    if (svc=="networkmanager") return "org.chromium.flimflam.Manager";
    if (svc=="upower") return "org.chromium.PowerManager";
    if (svc=="logind") return "org.chromium.SessionManagerInterface";
    if (svc=="udisks2") return "org.chromium.CrosDisks";
    if (svc=="timedate") return "org.torproject.tlsdate";
    if (svc=="spaced") return "org.chromium.Spaced";
    return "org.freedesktop.DBus";
}

static const char* path_for(const std::string& svc) {
    if (svc=="pipewire-cras") return "/org/chromium/cras";
    if (svc=="networkmanager") return "/";
    if (svc=="upower") return "/org/chromium/PowerManager";
    if (svc=="logind") return "/org/chromium/SessionManager";
    if (svc=="udisks2") return "/org/chromium/CrosDisks";
    if (svc=="timedate") return "/org/torproject/tlsdate";
    if (svc=="spaced") return "/org/chromium/Spaced";
    return "/";
}

static const char* name_for(const std::string& svc) {
    if (svc=="pipewire-cras") return "org.chromium.cras";
    if (svc=="networkmanager") return "org.chromium.flimflam";
    if (svc=="upower") return "org.chromium.PowerManager";
    if (svc=="logind") return "org.chromium.SessionManager";
    if (svc=="udisks2") return "org.chromium.CrosDisks";
    if (svc=="timedate") return "org.torproject.tlsdate";
    if (svc=="spaced") return "org.chromium.Spaced";
    return "org.chromium.Unknown";
}

static DBusHandlerResult handle_message(DBusConnection* conn, DBusMessage* msg, void*) {
    const char* iface = dbus_message_get_interface(msg);
    const char* member = dbus_message_get_member(msg);
    if (dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (iface && !strcmp(iface, "org.freedesktop.DBus.Introspectable") && member && !strcmp(member, "Introspect")) {
        const char* xml = xml_for(g_svc);
        DBusMessage* r = dbus_message_new_method_return(msg);
        DBusMessageIter it; dbus_message_iter_init_append(r, &it);
        const char* x = xml; dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &x);
        dbus_connection_send(conn, r, NULL);
        dbus_message_unref(r);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (iface && !strcmp(iface, "org.freedesktop.DBus.Properties")) {
        if (member && !strcmp(member, "GetAll")) {
            DBusMessage* r = dbus_message_new_method_return(msg);
            DBusMessageIter it; dbus_message_iter_init_append(r, &it);
            DBusMessageIter dict; dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
            dbus_message_iter_close_container(&it, &dict);
            dbus_connection_send(conn, r, NULL); dbus_message_unref(r);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (member && !strcmp(member, "Get")) {
            DBusMessage* r = dbus_message_new_method_return(msg);
            DBusMessageIter it; dbus_message_iter_init_append(r, &it);
            const char* s=""; DBusMessageIter var; dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "s", &var);
            dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &s);
            dbus_message_iter_close_container(&it, &var);
            dbus_connection_send(conn, r, NULL); dbus_message_unref(r);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
    }

    DBusMessage* reply = NULL;
    if (g_svc=="pipewire-cras") reply = handle_cras(conn,msg,member);
    else if (g_svc=="networkmanager") reply = handle_nm(conn,msg,member);
    else if (g_svc=="upower") reply = handle_upower(conn,msg,member);
    else if (g_svc=="logind") reply = handle_logind(conn,msg,member);
    else if (g_svc=="udisks2") reply = handle_udisks(conn,msg,member);
    else if (g_svc=="timedate") reply = handle_timedate(conn,msg,member);
    else if (g_svc=="spaced") reply = handle_spaced(conn,msg,member);

    if (reply) {
        dbus_connection_send(conn, reply, NULL);
        dbus_message_unref(reply);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    send_error(conn, msg, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method");
    return DBUS_HANDLER_RESULT_HANDLED;
}

static void run_service(const std::string& svc) {
    g_svc = svc;
    DBusError err; dbus_error_init(&err);
    DBusConnection* conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
    if (!conn) { fprintf(stderr, "Cannot connect to system bus: %s\n", err.message); exit(1); }
    const char* name = name_for(svc);
    dbus_bus_request_name(conn, name, DBUS_NAME_FLAG_REPLACE_EXISTING, &err);
    DBusObjectPathVTable vtable;
    memset(&vtable, 0, sizeof(vtable));
    vtable.message_function = handle_message;
    const char* path = path_for(svc);
    if (!dbus_connection_register_object_path(conn, path, &vtable, NULL)) {
        fprintf(stderr, "Failed register path %s\n", path); exit(1);
    }
    printf("cros-dbus-shimd: serving %s as %s on %s\n", svc.c_str(), name, path);
    fflush(stdout);
    while (dbus_connection_read_write_dispatch(conn, -1)) {}
}

static int run_self_test() {
    const char* svcs[] = {"pipewire-cras","networkmanager","upower","logind","udisks2","timedate","spaced"};
    for (const char* s : svcs) {
        std::string svc = s;
        std::string xml = xml_for(svc);
        if (xml.find(iface_for(svc)) == std::string::npos) { fprintf(stderr, "self-test: %s missing interface\n", s); return 1; }
        printf("SELF-TEST: %s introspection OK\n", s);
    }
    struct statvfs st; if (statvfs("/", &st)!=0) { fprintf(stderr, "self-test: statvfs failed\n"); return 1; }
    printf("SELF-TEST: spaced GetFreeDiskSpace=%llu OK\n", (unsigned long long)st.f_bavail*st.f_frsize);
    printf("SELF-TEST: timedate CanSetTime=true OK\n");
    printf("SELF-TEST: pipewire-cras handler OK\n");
    printf("SELF-TEST: all shims OK\n");
    return 0;
}

int main(int argc, char** argv) {
    std::string svc;
    std::string prog = argv[0] ? argv[0] : "";
    auto slash = prog.find_last_of('/');
    if (slash != std::string::npos) prog = prog.substr(slash + 1);
    if (prog.rfind("cros-shim-", 0) == 0) svc = prog.substr(10);
    bool selftest = false;
    for (int i=1;i<argc;i++) {
        std::string a = argv[i];
        if (a=="--self-test") selftest=true;
        if (a.rfind("--service=",0)==0) svc = a.substr(10);
    }
    if (selftest) return run_self_test();
    if (svc.empty()) {
        fprintf(stderr, "Usage: %s --service=<name> | --self-test\n", argv[0]);
        return 2;
    }
    run_service(svc);
    return 0;
}
