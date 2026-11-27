#include "cros_fdo_shill.h"

#include <cstdio>
#include <cstring>

namespace cros_fdo {

namespace {

PropertyValue CallPropertiesGet(DBusConnection* conn, const std::string& object_path,
                                const std::string& interface_name,
                                const std::string& property_name) {
  DBusMessage* msg = dbus_message_new_method_call("org.chromium.flamflam", object_path.c_str(),
                                                   "org.freedesktop.DBus.Properties", "Get");
  AppendMockArgs(msg, {MockArg{'s', interface_name}, MockArg{'s', property_name}});
  DBusError error;
  dbus_error_init(&error);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &error);
  dbus_message_unref(msg);
  PropertyValue out;
  if (reply != nullptr) {
    DBusMessageIter it;
    if (dbus_message_iter_init(reply, &it)) out = ReadPropertyValue(&it);
    dbus_message_unref(reply);
  } else {
    dbus_error_free(&error);
  }
  return out;
}

DBusMessage* CrosCall(DBusConnection* conn, const std::string& object_path,
                      const char* interface_name, const char* method_name) {
  DBusMessage* msg =
      dbus_message_new_method_call("org.chromium.flamflam", object_path.c_str(), interface_name,
                                    method_name);
  DBusError error;
  dbus_error_init(&error);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &error);
  dbus_message_unref(msg);
  if (reply == nullptr) dbus_error_free(&error);
  return reply;
}

void CrosFireAndForget(DBusConnection* conn, const std::string& object_path,
                       const char* interface_name, const char* method_name) {
  DBusMessage* msg =
      dbus_message_new_method_call("org.chromium.flamflam", object_path.c_str(), interface_name,
                                    method_name);
  dbus_connection_send(conn, msg, nullptr);
  dbus_connection_flush(conn);
  dbus_message_unref(msg);
}

}  // namespace

RealCroSFlamFlamConnection::RealCroSFlamFlamConnection(DBusConnection* conn) : conn_(conn) {}

uint32_t RealCroSFlamFlamConnection::ManagerConnectivity() {
  PropertyValue v =
      CallPropertiesGet(conn_, "/org/chromium/flamflam/manager", "org.chromium.flamflam.Manager",
                        "Connectivity");
  return v.sig == 'u' ? v.uint_value : 0;
}

std::vector<std::string> RealCroSFlamFlamConnection::ManagerGetDevices() {
  DBusMessage* reply = CrosCall(conn_, "/org/chromium/flamflam/manager",
                                 "org.chromium.flamflam.Manager", "GetDevices");
  std::vector<std::string> out;
  if (reply != nullptr) {
    out = ReadObjectPathArrayReply(reply);
    dbus_message_unref(reply);
  }
  return out;
}

std::vector<std::string> RealCroSFlamFlamConnection::ManagerGetServices() {
  DBusMessage* reply = CrosCall(conn_, "/org/chromium/flamflam/manager",
                                 "org.chromium.flamflam.Manager", "GetServices");
  std::vector<std::string> out;
  if (reply != nullptr) {
    out = ReadObjectPathArrayReply(reply);
    dbus_message_unref(reply);
  }
  return out;
}

std::string RealCroSFlamFlamConnection::DeviceName(const std::string& cros_device_path) {
  PropertyValue v = CallPropertiesGet(conn_, cros_device_path, "org.chromium.flamflam.Device",
                                      "Name");
  return v.sig == 's' ? v.str_value : "";
}

std::string RealCroSFlamFlamConnection::DeviceType(const std::string& cros_device_path) {
  PropertyValue v = CallPropertiesGet(conn_, cros_device_path, "org.chromium.flamflam.Device",
                                      "Type");
  return v.sig == 's' ? v.str_value : "";
}

std::string RealCroSFlamFlamConnection::ServiceName(const std::string& cros_service_path) {
  PropertyValue v = CallPropertiesGet(conn_, cros_service_path, "org.chromium.flamflam.Service",
                                      "Name");
  return v.sig == 's' ? v.str_value : "";
}

bool RealCroSFlamFlamConnection::ServiceIsConnected(const std::string& cros_service_path) {
  PropertyValue v = CallPropertiesGet(conn_, cros_service_path, "org.chromium.flamflam.Service",
                                      "Connected");
  return v.sig == 'b' && v.bool_value;
}

void RealCroSFlamFlamConnection::ServiceConnect(const std::string& cros_service_path) {
  CrosFireAndForget(conn_, cros_service_path, "org.chromium.flamflam.Service", "Connect");
}

void RealCroSFlamFlamConnection::ServiceDisconnect(const std::string& cros_service_path) {
  CrosFireAndForget(conn_, cros_service_path, "org.chromium.flamflam.Service", "Disconnect");
}

void RealCroSFlamFlamConnection::ConnectServiceForDevice(const std::string& cros_device_path) {
  std::string name = DeviceName(cros_device_path);
  if (name.empty()) return;
  for (const std::string& svc : ManagerGetServices()) {
    if (ServiceName(svc) == name) {
      ServiceConnect(svc);
      return;
    }
  }
}

void RealCroSFlamFlamConnection::OnCroSMessage(DBusMessage*) {}

std::string MockCroSFlamFlamConnection::DeviceName(const std::string& path) {
  auto it = device_names.find(path);
  return it == device_names.end() ? "" : it->second;
}

std::string MockCroSFlamFlamConnection::DeviceType(const std::string& path) {
  auto it = device_types.find(path);
  return it == device_types.end() ? "" : it->second;
}

std::string MockCroSFlamFlamConnection::ServiceName(const std::string& path) {
  auto it = service_names.find(path);
  return it == service_names.end() ? "" : it->second;
}

bool MockCroSFlamFlamConnection::ServiceIsConnected(const std::string& path) {
  auto it = service_connected.find(path);
  return it != service_connected.end() && it->second;
}

void MockCroSFlamFlamConnection::ServiceConnect(const std::string& path) {
  service_connected[path] = true;
}

void MockCroSFlamFlamConnection::ServiceDisconnect(const std::string& path) {
  service_connected[path] = false;
  service_disconnect_calls.push_back(path);
}

void MockCroSFlamFlamConnection::ConnectServiceForDevice(const std::string& cros_device_path) {
  connect_service_for_device_calls.push_back(cros_device_path);
}

NMInterfaceIface::NMInterfaceIface(ShillBridge* bridge) : bridge_(bridge) {}

DBusMessage* NMInterfaceIface::HandleMethod(const char* member, DBusMessage* request) {
  if (strcmp(member, "GetDevices") == 0) {
    DBusMessage* reply = dbus_message_new_method_return(request);
    DBusMessageIter it;
    dbus_message_iter_init_append(reply, &it);
    AppendObjectPathArray(&it, bridge_->NmDevicePaths());
    return reply;
  }
  if (strcmp(member, "ActivateConnection") == 0) {
    std::string device_path = ParseObjectPathArg(request, 1);
    std::string active_path = bridge_->ActivateConnection(bridge_->LookupCrosDevice(device_path));
    DBusMessage* reply = dbus_message_new_method_return(request);
    DBusMessageIter it;
    dbus_message_iter_init_append(reply, &it);
    const char* p = active_path.c_str();
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &p);
    return reply;
  }
  if (strcmp(member, "DeactivateConnection") == 0) {
    bridge_->DeactivateConnection(ParseObjectPathArg(request, 0));
    return dbus_message_new_method_return(request);
  }
  return nullptr;
}

std::map<std::string, PropertyValue> NMInterfaceIface::GetProperties() {
  std::map<std::string, PropertyValue> props;
  props["State"] = PropertyValue::FromUint32(bridge_->NmState());
  props["Connectivity"] = PropertyValue::FromUint32(bridge_->NmConnectivity());
  return props;
}

NMNetworkDeviceIface::NMNetworkDeviceIface(const std::string& cros_device_path,
                                           ShillBridge* bridge)
    : cros_device_path_(cros_device_path), bridge_(bridge) {}

DBusMessage* NMNetworkDeviceIface::HandleMethod(const char*, DBusMessage*) { return nullptr; }

std::map<std::string, PropertyValue> NMNetworkDeviceIface::GetProperties() {
  std::string type = bridge_->croS()->DeviceType(cros_device_path_);
  bool is_data = (type == "wifi" || type == "ethernet");
  std::map<std::string, PropertyValue> props;
  props["Interface"] = PropertyValue::FromString(bridge_->croS()->DeviceName(cros_device_path_));
  props["State"] = PropertyValue::FromUint32(is_data ? 100u : 30u);
  return props;
}

ShillBridge::ShillBridge(CroSFlamFlamConnection* cros, FdoServer* fdo)
    : cros_(cros), fdo_(fdo), nm_iface_(this) {}

void ShillBridge::Start() {
  fdo_->Export("/org/freedesktop/NetworkManager", &nm_iface_);
  for (const std::string& cros_path : cros_->ManagerGetDevices()) {
    std::string name = cros_->DeviceName(cros_path);
    if (name.empty()) continue;
    std::string nm_path = "/org/freedesktop/NetworkManager/Devices/" + name;
    auto dev = std::make_unique<NMNetworkDeviceIface>(cros_path, this);
    fdo_->Export(nm_path, dev.get());
    nm_path_to_cros_[nm_path] = cros_path;
    nm_devices_.push_back(std::move(dev));
  }
}

std::string ShillBridge::LookupCrosDevice(const std::string& nm_device_path) const {
  auto it = nm_path_to_cros_.find(nm_device_path);
  return it == nm_path_to_cros_.end() ? "" : it->second;
}

std::vector<std::string> ShillBridge::NmDevicePaths() const {
  std::vector<std::string> out;
  for (const auto& [path, cros_path] : nm_path_to_cros_) out.push_back(path);
  return out;
}

uint32_t ShillBridge::NmState() const {
  switch (cros_->ManagerConnectivity()) {
    case 1:
      return 60;
    case 2:
      return 100;
    default:
      return 30;
  }
}

uint32_t ShillBridge::NmConnectivity() const {
  switch (cros_->ManagerConnectivity()) {
    case 1:
      return 3;
    case 2:
      return 4;
    default:
      return 1;
  }
}

std::string ShillBridge::ActivateConnection(const std::string& cros_device_path) {
  uint32_t n = ++next_activation_id_;
  std::string active_path =
      "/org/freedesktop/NetworkManager/ActiveConnection/" + std::to_string(n);
  active_connections_[active_path] = cros_device_path;
  cros_->ConnectServiceForDevice(cros_device_path);
  return active_path;
}

void ShillBridge::DeactivateConnection(const std::string& active_connection_path) {
  auto it = active_connections_.find(active_connection_path);
  if (it == active_connections_.end()) return;
  std::string cros_device_path = it->second;
  active_connections_.erase(it);
  std::string service_path = FindServiceForDevice(cros_device_path);
  if (!service_path.empty()) cros_->ServiceDisconnect(service_path);
}

std::string ShillBridge::FindServiceForDevice(const std::string& cros_device_path) const {
  std::string name = cros_->DeviceName(cros_device_path);
  for (const std::string& svc : cros_->ManagerGetServices()) {
    if (!name.empty() && cros_->ServiceName(svc) == name) return svc;
  }
  for (const std::string& svc : cros_->ManagerGetServices()) {
    size_t slash = svc.rfind('/');
    if (slash != std::string::npos && svc.substr(slash + 1) == name) return svc;
  }
  return "";
}

int ShillBridge::SelfTest() {
  int checks = 0;
  int passed = 0;
  auto check = [&](bool cond, const std::string& what) {
    ++checks;
    if (cond) ++passed;
    printf("%s shill: %s\n", cond ? "PASS" : "FAIL", what.c_str());
  };

  MockFdoServer fdo;
  MockCroSFlamFlamConnection croS;
  croS.manager_connectivity = 2;
  croS.manager_devices = {"/org/chromium/flamflam/device/wlan0"};
  croS.manager_services = {"/org/chromium/flamflam/service/wpa_supplicant"};
  croS.device_names["/org/chromium/flamflam/device/wlan0"] = "wlan0";
  croS.device_types["/org/chromium/flamflam/device/wlan0"] = "wifi";
  croS.service_names["/org/chromium/flamflam/service/wpa_supplicant"] = "wlan0";
  croS.service_connected["/org/chromium/flamflam/service/wpa_supplicant"] = true;

  ShillBridge bridge(&croS, &fdo);
  bridge.Start();

  ManagedObjects mo = fdo.GetManagedObjects();
  check(mo.count("/org/freedesktop/NetworkManager") == 1,
        "managed objects has /org/freedesktop/NetworkManager");
  check(mo.count("/org/freedesktop/NetworkManager/Devices/wlan0") == 1,
        "managed objects has /org/freedesktop/NetworkManager/Devices/wlan0");
  if (mo.count("/org/freedesktop/NetworkManager")) {
    check(mo.at("/org/freedesktop/NetworkManager").count("org.freedesktop.NetworkManager") == 1,
          "NetworkManager has the NetworkManager interface");
  }
  if (mo.count("/org/freedesktop/NetworkManager/Devices/wlan0")) {
    check(mo.at("/org/freedesktop/NetworkManager/Devices/wlan0")
                  .count("org.freedesktop.NetworkManager.Device") == 1,
          "Devices/wlan0 has the Device interface");
  }

  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/NetworkManager",
                                    "org.freedesktop.NetworkManager", "GetDevices", {});
    check(reply != nullptr, "GetDevices returns a reply");
    if (reply != nullptr) {
      check(std::string(dbus_message_get_signature(reply)) == "ao",
            "GetDevices signature is ao");
      check(ReadObjectPathArrayReply(reply) ==
                std::vector<std::string>{"/org/freedesktop/NetworkManager/Devices/wlan0"},
            "GetDevices returns [/org/freedesktop/NetworkManager/Devices/wlan0]");
      dbus_message_unref(reply);
    }
  }
  {
    auto props =
        fdo.GetProperties("/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager");
    check(props.count("State") == 1 && props.at("State").uint_value == 100,
          "NetworkManager.State is 100");
    check(props.count("Connectivity") == 1 && props.at("Connectivity").uint_value == 4,
          "NetworkManager.Connectivity is 4");
  }
  {
    auto props = fdo.GetProperties("/org/freedesktop/NetworkManager/Devices/wlan0",
                                    "org.freedesktop.NetworkManager.Device");
    check(props.count("Interface") == 1 && props.at("Interface").str_value == "wlan0",
          "Device.Interface is wlan0");
    check(props.count("State") == 1 && props.at("State").uint_value == 100,
          "Device.State is 100");
  }

  std::string active_path;
  {
    DBusMessage* reply =
        fdo.Invoke("/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager",
                   "ActivateConnection",
                   {MockArg{'o', "/org/freedesktop/NetworkManager/Devices/wlan0"},
                    MockArg{'o', "/org/freedesktop/NetworkManager/Devices/wlan0"},
                    MockArg{'o', ""}});
    check(reply != nullptr, "ActivateConnection returns a reply");
    if (reply != nullptr) {
      check(dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
            "ActivateConnection type is METHOD_RETURN");
      check(std::string(dbus_message_get_signature(reply)) == "o",
            "ActivateConnection signature is o");
      active_path = ReadStringArg(reply);
      check(!active_path.empty() &&
                active_path.rfind("/org/freedesktop/NetworkManager/ActiveConnection/", 0) == 0,
            "ActivateConnection returns an ActiveConnection path");
      dbus_message_unref(reply);
    }
    check(croS.connect_service_for_device_calls ==
              std::vector<std::string>{"/org/chromium/flamflam/device/wlan0"},
          "CroS connect_service_for_device_calls is [/org/chromium/flamflam/device/wlan0]");
  }
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/NetworkManager",
                                    "org.freedesktop.NetworkManager", "DeactivateConnection",
                                    {MockArg{'o', active_path}});
    check(reply != nullptr && dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
          "DeactivateConnection type is METHOD_RETURN");
    if (reply != nullptr) dbus_message_unref(reply);
    check(croS.service_disconnect_calls ==
              std::vector<std::string>{"/org/chromium/flamflam/service/wpa_supplicant"},
          "CroS service_disconnect_calls is [/org/chromium/flamflam/service/wpa_supplicant]");
  }

  if (passed == checks) {
    printf("OK: shill self-test passed (%d checks)\n", checks);
  } else {
    printf("FAIL: shill self-test failed (%d/%d checks passed)\n", passed, checks);
  }
  return (passed == checks) ? 0 : 1;
}

int ShillBridge::Run(bool use_session) {
  DBusError error;
  dbus_error_init(&error);
  DBusConnection* conn = dbus_bus_get(use_session ? DBUS_BUS_SESSION : DBUS_BUS_SYSTEM, &error);
  if (conn == nullptr) {
    fprintf(stderr, "cros-fdo-bridge-shill: cannot get %s bus: %s\n",
            use_session ? "session" : "system",
            error.message ? error.message : "unknown error");
    dbus_error_free(&error);
    return 1;
  }
  if (use_session) {
    dbus_uint32_t reply = dbus_bus_request_name(conn, "org.freedesktop.NetworkManager",
                                                DBUS_NAME_FLAG_REPLACE_EXISTING, &error);
    if (!(reply == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ||
          reply == DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER) ||
        dbus_error_is_set(&error)) {
      fprintf(stderr, "cros-fdo-bridge-shill: could not own org.freedesktop.NetworkManager\n");
      dbus_error_free(&error);
      return 1;
    }
  }
  RealCroSFlamFlamConnection croS(conn);
  RealFdoServer fdo(conn);
  ShillBridge bridge(&croS, &fdo);
  bridge.Start();
  while (dbus_connection_read_write_dispatch(conn, -1)) {
  }
  return 0;
}

}  // namespace cros_fdo
