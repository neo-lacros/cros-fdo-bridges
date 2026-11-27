#include "cros_fdo_power.h"

#include <cstdio>
#include <cstring>

namespace cros_fdo {

CroSPowerSupplyProperties CroSPowerSupplyProperties::FromProperties(
    const std::map<std::string, PropertyValue>& props) {
  CroSPowerSupplyProperties out;
  auto it = props.find("battery_level_percent");
  if (it != props.end()) out.battery_level_percent = it->second.double_value;
  it = props.find("on_ac");
  if (it != props.end()) out.on_ac = it->second.bool_value;
  it = props.find("has_battery");
  if (it != props.end()) out.has_battery = it->second.bool_value;
  return out;
}

namespace {

DBusMessage* CrosCall(DBusConnection* conn, const char* member,
                      const std::vector<MockArg>& args) {
  DBusMessage* msg =
      dbus_message_new_method_call("org.chromium.PowerManager", "/org/chromium/PowerManager",
                                    "org.chromium.PowerManager", member);
  AppendMockArgs(msg, args);
  DBusError error;
  dbus_error_init(&error);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &error);
  dbus_message_unref(msg);
  if (reply == nullptr) dbus_error_free(&error);
  return reply;
}

void CrosFireAndForget(DBusConnection* conn, const char* member) {
  DBusMessage* msg =
      dbus_message_new_method_call("org.chromium.PowerManager", "/org/chromium/PowerManager",
                                    "org.chromium.PowerManager", member);
  dbus_connection_send(conn, msg, nullptr);
  dbus_connection_flush(conn);
  dbus_message_unref(msg);
}

}  // namespace

RealCroSPowerConnection::RealCroSPowerConnection(DBusConnection* conn) : conn_(conn) {}

CroSPowerSupplyProperties RealCroSPowerConnection::GetPowerSupplyProperties() {
  DBusMessage* reply = CrosCall(conn_, "GetPowerSupplyProperties", {});
  CroSPowerSupplyProperties out;
  if (reply != nullptr) {
    DBusMessageIter it;
    if (dbus_message_iter_init(reply, &it) &&
        dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
      out = CroSPowerSupplyProperties::FromProperties(ReadPropertiesMap(&it));
    }
    dbus_message_unref(reply);
  }
  return out;
}

void RealCroSPowerConnection::RequestSuspend() { CrosFireAndForget(conn_, "RequestSuspend"); }

double RealCroSPowerConnection::GetBacklightBrightnessPercent() {
  DBusMessage* reply = CrosCall(conn_, "GetBacklightBrightnessPercent", {});
  double out = 0.0;
  if (reply != nullptr) {
    DBusMessageIter it;
    if (dbus_message_iter_init(reply, &it) &&
        dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_DOUBLE) {
      dbus_message_iter_get_basic(&it, &out);
    }
    dbus_message_unref(reply);
  }
  return out;
}

void RealCroSPowerConnection::SetBacklightBrightness(double brightness_percent) {
  DBusMessage* msg = dbus_message_new_method_call("org.chromium.PowerManager",
                                                  "/org/chromium/PowerManager",
                                                  "org.chromium.PowerManager",
                                                  "SetBacklightBrightness");
  DBusMessageIter it;
  dbus_message_iter_init_append(msg, &it);
  double v = brightness_percent;
  AppendBasic(&it, DBUS_TYPE_DOUBLE, &v);
  dbus_connection_send(conn_, msg, nullptr);
  dbus_connection_flush(conn_);
  dbus_message_unref(msg);
}

UPowerDaemonIface::UPowerDaemonIface(PowerBridge* bridge) : bridge_(bridge) {}

DBusMessage* UPowerDaemonIface::HandleMethod(const char* member, DBusMessage* request) {
  if (strcmp(member, "GetCriticalAction") == 0) {
    std::string action = bridge_->CriticalAction();
    DBusMessage* reply = dbus_message_new_method_return(request);
    DBusMessageIter it;
    dbus_message_iter_init_append(reply, &it);
    const char* p = action.c_str();
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &p);
    return reply;
  }
  if (strcmp(member, "EnumerateDevices") == 0) {
    DBusMessage* reply = dbus_message_new_method_return(request);
    DBusMessageIter it;
    dbus_message_iter_init_append(reply, &it);
    AppendObjectPathArray(&it, {"/org/freedesktop/UPower/devices/DisplayDevice"});
    return reply;
  }
  if (strcmp(member, "RequestSuspend") == 0) {
    bridge_->croS()->RequestSuspend();
    return dbus_message_new_method_return(request);
  }
  return nullptr;
}

std::map<std::string, PropertyValue> UPowerDaemonIface::GetProperties() {
  CroSPowerSupplyProperties p = bridge_->croS()->GetPowerSupplyProperties();
  std::map<std::string, PropertyValue> props;
  props["DaemonVersion"] = PropertyValue::FromString("1.0.0");
  props["OnBattery"] = PropertyValue::FromBool(!p.on_ac);
  return props;
}

UPowerDeviceIface::UPowerDeviceIface(PowerBridge* bridge) : bridge_(bridge) {}

DBusMessage* UPowerDeviceIface::HandleMethod(const char*, DBusMessage*) { return nullptr; }

std::map<std::string, PropertyValue> UPowerDeviceIface::GetProperties() {
  CroSPowerSupplyProperties p = bridge_->croS()->GetPowerSupplyProperties();
  std::map<std::string, PropertyValue> props;
  props["Type"] = PropertyValue::FromUint32(2);
  props["Battery"] = PropertyValue::FromBool(true);
  props["PowerSupply"] = PropertyValue::FromBool(false);
  props["IsPresent"] = PropertyValue::FromBool(p.has_battery);
  props["Percentage"] = PropertyValue::FromDouble(p.battery_level_percent);
  props["Capacity"] = PropertyValue::FromDouble(p.battery_level_percent);
  props["State"] = PropertyValue::FromUint32(bridge_->DisplayDeviceState());
  props["TimeToEmpty"] = PropertyValue::FromInt32(-1);
  props["TimeToFull"] = PropertyValue::FromInt32(-1);
  props["IconName"] = PropertyValue::FromString("battery-full");
  props["NativePath"] = PropertyValue::FromString("cros");
  props["HasIcon"] = PropertyValue::FromBool(false);
  props["HasHistory"] = PropertyValue::FromBool(false);
  props["Brightness"] =
      PropertyValue::FromUint32(static_cast<uint32_t>(bridge_->croS()->GetBacklightBrightnessPercent()));
  return props;
}

PowerBridge::PowerBridge(CroSPowerConnection* cros, FdoServer* fdo)
    : cros_(cros), fdo_(fdo), daemon_(this), display_device_(this) {}

void PowerBridge::Start() {
  fdo_->Export("/org/freedesktop/UPower", &daemon_);
  fdo_->Export("/org/freedesktop/UPower/devices/DisplayDevice", &display_device_);
}

uint32_t PowerBridge::DisplayDeviceState() const {
  CroSPowerSupplyProperties p = cros_->GetPowerSupplyProperties();
  if (!p.has_battery) return p.on_ac ? 10u : 0u;
  if (p.on_ac) return 1u;
  if (p.battery_level_percent >= 100.0) return 4u;
  if (p.battery_level_percent <= 5.0) return 3u;
  return 2u;
}

std::string PowerBridge::CriticalAction() const {
  CroSPowerSupplyProperties p = cros_->GetPowerSupplyProperties();
  return (p.has_battery && !p.on_ac) ? "Suspend" : "PowerOff";
}

int PowerBridge::SelfTest() {
  int checks = 0;
  int passed = 0;
  auto check = [&](bool cond, const std::string& what) {
    ++checks;
    if (cond) ++passed;
    printf("%s power: %s\n", cond ? "PASS" : "FAIL", what.c_str());
  };

  MockFdoServer fdo;
  MockCroSPowerConnection croS;
  croS.props.battery_level_percent = 42.0;
  croS.props.on_ac = false;
  croS.props.has_battery = true;
  croS.backlight_percent = 75.0;

  PowerBridge bridge(&croS, &fdo);
  bridge.Start();

  ManagedObjects mo = fdo.GetManagedObjects();
  check(mo.count("/org/freedesktop/UPower") == 1,
        "managed objects has /org/freedesktop/UPower");
  check(mo.count("/org/freedesktop/UPower/devices/DisplayDevice") == 1,
        "managed objects has /org/freedesktop/UPower/devices/DisplayDevice");

  {
    DBusMessage* reply =
        fdo.Invoke("/org/freedesktop/UPower", "org.freedesktop.UPower.Daemon", "GetCriticalAction", {});
    check(reply != nullptr, "GetCriticalAction returns a reply");
    if (reply != nullptr) {
      check(std::string(dbus_message_get_signature(reply)) == "s",
            "GetCriticalAction signature is s");
      check(ReadStringArg(reply) == "Suspend", "GetCriticalAction returns Suspend");
      dbus_message_unref(reply);
    }
  }
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/UPower", "org.freedesktop.UPower.Daemon",
                                    "EnumerateDevices", {});
    check(reply != nullptr, "EnumerateDevices returns a reply");
    if (reply != nullptr) {
      check(std::string(dbus_message_get_signature(reply)) == "ao",
            "EnumerateDevices signature is ao");
      check(ReadObjectPathArrayReply(reply) ==
                std::vector<std::string>{"/org/freedesktop/UPower/devices/DisplayDevice"},
            "EnumerateDevices returns the DisplayDevice");
      dbus_message_unref(reply);
    }
  }
  {
    auto props = fdo.GetProperties("/org/freedesktop/UPower/devices/DisplayDevice",
                                   "org.freedesktop.UPower.Device");
    check(props.count("Percentage") == 1 && props.at("Percentage").double_value == 42.0,
          "Percentage is 42.0");
    check(props.count("State") == 1 && props.at("State").uint_value == 2,
          "State is 2 (discharging)");
    check(props.count("IsPresent") == 1 && props.at("IsPresent").bool_value == true,
          "IsPresent is true");
    check(props.count("Brightness") == 1 && props.at("Brightness").uint_value == 75,
          "Brightness is 75");
  }
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/UPower", "org.freedesktop.UPower.Daemon",
                                    "RequestSuspend", {});
    check(reply != nullptr && dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
          "RequestSuspend returns METHOD_RETURN");
    if (reply != nullptr) dbus_message_unref(reply);
    check(croS.suspend_calls == 1, "CroS suspend_calls is 1");
  }
  {
    auto props = fdo.GetProperties("/org/freedesktop/UPower", "org.freedesktop.UPower.Daemon");
    check(props.count("DaemonVersion") == 1 &&
              props.at("DaemonVersion").str_value == "1.0.0",
          "DaemonVersion is 1.0.0");
    check(props.count("OnBattery") == 1 && props.at("OnBattery").bool_value == true,
          "OnBattery is true");
  }

  if (passed == checks) {
    printf("OK: power self-test passed (%d checks)\n", checks);
  } else {
    printf("FAIL: power self-test failed (%d/%d checks passed)\n", passed, checks);
  }
  return (passed == checks) ? 0 : 1;
}

int PowerBridge::Run(bool use_session) {
  DBusError error;
  dbus_error_init(&error);
  DBusConnection* conn = dbus_bus_get(use_session ? DBUS_BUS_SESSION : DBUS_BUS_SYSTEM, &error);
  if (conn == nullptr) {
    fprintf(stderr, "cros-fdo-bridge-power: cannot get %s bus: %s\n",
            use_session ? "session" : "system",
            error.message ? error.message : "unknown error");
    dbus_error_free(&error);
    return 1;
  }
  if (use_session) {
    dbus_uint32_t reply =
        dbus_bus_request_name(conn, "org.freedesktop.UPower", DBUS_NAME_FLAG_REPLACE_EXISTING, &error);
    if (!(reply == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ||
          reply == DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER) ||
        dbus_error_is_set(&error)) {
      fprintf(stderr, "cros-fdo-bridge-power: could not own org.freedesktop.UPower\n");
      dbus_error_free(&error);
      return 1;
    }
  }
  RealCroSPowerConnection croS(conn);
  RealFdoServer fdo(conn);
  PowerBridge bridge(&croS, &fdo);
  bridge.Start();
  while (dbus_connection_read_write_dispatch(conn, -1)) {
  }
  return 0;
}

}  // namespace cros_fdo
