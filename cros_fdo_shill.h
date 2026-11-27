// NetworkManager bridge: CroS FlimFlam connection (client) and the
// FreeDesktop-side org.freedesktop.NetworkManager.* export, plus ShillBridge.
#ifndef CROS_FDO_SHILL_H_
#define CROS_FDO_SHILL_H_

#include <dbus/dbus.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "cros_fdo_common.h"

namespace cros_fdo {

class ShillBridge;

// org.freedesktop.NetworkManager on /org/freedesktop/NetworkManager.
class NMInterfaceIface : public DBusInterfaceBase {
 public:
  explicit NMInterfaceIface(ShillBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.NetworkManager"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;

 private:
  ShillBridge* bridge_;
};

// org.freedesktop.NetworkManager.Device on /org/freedesktop/NetworkManager/Devices/<name>.
class NMNetworkDeviceIface : public DBusInterfaceBase {
 public:
  NMNetworkDeviceIface(const std::string& cros_device_path, ShillBridge* bridge);
  const char* InterfaceName() const override {
    return "org.freedesktop.NetworkManager.Device";
  }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;

 private:
  std::string cros_device_path_;
  ShillBridge* bridge_;
};

class CroSFlamFlamConnection {
 public:
  virtual ~CroSFlamFlamConnection() = default;
  virtual uint32_t ManagerConnectivity() = 0;
  virtual std::vector<std::string> ManagerGetDevices() = 0;
  virtual std::vector<std::string> ManagerGetServices() = 0;
  virtual std::string DeviceName(const std::string& cros_device_path) = 0;
  virtual std::string DeviceType(const std::string& cros_device_path) = 0;
  virtual std::string ServiceName(const std::string& cros_service_path) = 0;
  virtual bool ServiceIsConnected(const std::string& cros_service_path) = 0;
  virtual void ServiceConnect(const std::string& cros_service_path) = 0;
  virtual void ServiceDisconnect(const std::string& cros_service_path) = 0;
  virtual void ConnectServiceForDevice(const std::string& cros_device_path) = 0;
  virtual void OnCroSMessage(DBusMessage* msg) = 0;
};

class RealCroSFlamFlamConnection : public CroSFlamFlamConnection {
 public:
  explicit RealCroSFlamFlamConnection(DBusConnection* conn);
  uint32_t ManagerConnectivity() override;
  std::vector<std::string> ManagerGetDevices() override;
  std::vector<std::string> ManagerGetServices() override;
  std::string DeviceName(const std::string& cros_device_path) override;
  std::string DeviceType(const std::string& cros_device_path) override;
  std::string ServiceName(const std::string& cros_service_path) override;
  bool ServiceIsConnected(const std::string& cros_service_path) override;
  void ServiceConnect(const std::string& cros_service_path) override;
  void ServiceDisconnect(const std::string& cros_service_path) override;
  void ConnectServiceForDevice(const std::string& cros_device_path) override;
  void OnCroSMessage(DBusMessage* msg) override;

 private:
  DBusConnection* conn_;
};

class MockCroSFlamFlamConnection : public CroSFlamFlamConnection {
 public:
  uint32_t ManagerConnectivity() override { return manager_connectivity; }
  std::vector<std::string> ManagerGetDevices() override { return manager_devices; }
  std::vector<std::string> ManagerGetServices() override { return manager_services; }
  std::string DeviceName(const std::string& path) override;
  std::string DeviceType(const std::string& path) override;
  std::string ServiceName(const std::string& path) override;
  bool ServiceIsConnected(const std::string& path) override;
  void ServiceConnect(const std::string& path) override;
  void ServiceDisconnect(const std::string& path) override;
  void ConnectServiceForDevice(const std::string& cros_device_path) override;
  void OnCroSMessage(DBusMessage*) override {}

  uint32_t manager_connectivity = 0;
  std::vector<std::string> manager_devices;
  std::vector<std::string> manager_services;
  std::map<std::string, std::string> device_names;
  std::map<std::string, std::string> device_types;
  std::map<std::string, std::string> service_names;
  std::map<std::string, bool> service_connected;
  std::vector<std::string> connect_service_for_device_calls;
  std::vector<std::string> service_disconnect_calls;
};

// Bridges CroS FlimFlam state to FreeDesktop NetworkManager clients.
class ShillBridge {
 public:
  ShillBridge(CroSFlamFlamConnection* cros, FdoServer* fdo);
  void Start();
  std::string LookupCrosDevice(const std::string& nm_device_path) const;
  std::string ActivateConnection(const std::string& cros_device_path);
  void DeactivateConnection(const std::string& active_connection_path);
  std::string FindServiceForDevice(const std::string& cros_device_path) const;
  std::vector<std::string> NmDevicePaths() const;
  uint32_t NmState() const;
  uint32_t NmConnectivity() const;
  CroSFlamFlamConnection* croS() const { return cros_; }
  static int SelfTest();
  static int Run(bool use_session);

 private:
  CroSFlamFlamConnection* cros_;
  FdoServer* fdo_;
  NMInterfaceIface nm_iface_;
  std::vector<std::unique_ptr<NMNetworkDeviceIface>> nm_devices_;
  std::map<std::string, std::string> nm_path_to_cros_;
  uint32_t next_activation_id_ = 0;
  std::map<std::string, std::string> active_connections_;
};

}  // namespace cros_fdo

#endif  // CROS_FDO_SHILL_H_
