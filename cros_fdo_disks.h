// UDisks2 bridges: CroS disks connection (client) and the FreeDesktop-side
// org.freedesktop.UDisks2.* export, plus DisksBridge.
#ifndef CROS_FDO_DISKS_H_
#define CROS_FDO_DISKS_H_

#include <dbus/dbus.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "cros_fdo_common.h"

namespace cros_fdo {

// CroS device properties (org.chromium.CrosDisks GetDeviceProperties).
struct CrosDisksDeviceProps {
  std::string DevicePath;
  std::string DeviceType;
  std::string Filesystem;  // "" when the device has no filesystem
  uint64_t DeviceCapacity = 0;
  std::vector<std::string> MountPoints;
  bool IsReadOnly = false;
  bool IsRemovable = false;
  static CrosDisksDeviceProps FromProperties(const std::map<std::string, PropertyValue>& props);
};

class CroSDisksConnection {
 public:
  virtual ~CroSDisksConnection() = default;
  virtual std::vector<std::string> EnumerateDevices() = 0;
  virtual CrosDisksDeviceProps GetDeviceProperties(const std::string& device_path) = 0;
  virtual void Mount(const std::string& device_path, const std::string& mount_label,
                     const std::string& mount_access_mode) = 0;
  virtual void Unmount(const std::string& device_path) = 0;
  virtual void OnCroSMessage(DBusMessage* msg) = 0;
};

class RealCroSDisksConnection : public CroSDisksConnection {
 public:
  explicit RealCroSDisksConnection(DBusConnection* conn);
  std::vector<std::string> EnumerateDevices() override;
  CrosDisksDeviceProps GetDeviceProperties(const std::string& device_path) override;
  void Mount(const std::string& device_path, const std::string& mount_label,
             const std::string& mount_access_mode) override;
  void Unmount(const std::string& device_path) override;
  void OnCroSMessage(DBusMessage* msg) override;

 private:
  DBusConnection* conn_;
};

class MockCroSDisksConnection : public CroSDisksConnection {
 public:
  std::vector<std::string> EnumerateDevices() override;
  CrosDisksDeviceProps GetDeviceProperties(const std::string& device_path) override;
  void Mount(const std::string& device_path, const std::string& mount_label,
             const std::string& mount_access_mode) override;
  void Unmount(const std::string& device_path) override;
  void OnCroSMessage(DBusMessage*) override {}
  void SetDevice(const std::string& device_path, const CrosDisksDeviceProps& props);
  CrosDisksDeviceProps& MutableDevice(const std::string& device_path);
  DBusMessage* BuildSignal(const std::string& member, const std::vector<MockArg>& args) const;

  std::map<std::string, CrosDisksDeviceProps> devices;
  std::vector<std::string> mount_calls;
  std::vector<std::string> unmount_calls;
};

class UDisks2BlockIface;
class DisksBridge;
class UDisks2ManagerIface;

// org.freedesktop.UDisks2.Filesystem on a block device.
class UDisks2FilesystemIface : public DBusInterfaceBase {
 public:
  UDisks2FilesystemIface(UDisks2BlockIface* block, DisksBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.UDisks2.Filesystem"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;

 private:
  UDisks2BlockIface* block_;
  DisksBridge* bridge_;
};

// org.freedesktop.UDisks2.Block on a device.
class UDisks2BlockIface : public DBusInterfaceBase {
 public:
  UDisks2BlockIface(const std::string& device_path, const CrosDisksDeviceProps& props,
                    DisksBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.UDisks2.Block"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;
  const CrosDisksDeviceProps& Props() const { return props_; }
  void SetProps(const CrosDisksDeviceProps& props) { props_ = props; }
  const std::string& FdoPath() const { return fdo_path_; }
  void SetFdoPath(std::string p) { fdo_path_ = std::move(p); }
  UDisks2FilesystemIface* Filesystem() { return &filesystem_; }

 private:
  std::string device_path_;
  CrosDisksDeviceProps props_;
  DisksBridge* bridge_;
  UDisks2FilesystemIface filesystem_;
  std::string fdo_path_;
};

// org.freedesktop.UDisks2.Manager on /org/freedesktop/UDisks2/Manager.
class UDisks2ManagerIface : public DBusInterfaceBase {
 public:
  explicit UDisks2ManagerIface(DisksBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.UDisks2.Manager"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override { return {}; }

 private:
  DisksBridge* bridge_;
};

// Bridges CroS disks to FreeDesktop UDisks2 clients.
class DisksBridge {
 public:
  DisksBridge(CroSDisksConnection* cros, FdoServer* fdo);
  void Start();
  void OnCroSMessage(DBusMessage* msg);
  DBusMessage* Mount(const std::string& fdo_block_path, DBusMessage* request);
  DBusMessage* Unmount(const std::string& fdo_block_path, DBusMessage* request);
  std::vector<std::string> GetBlockDevicePaths() const;
  CroSDisksConnection* croS() const { return cros_; }
  FdoServer* fdo() const { return fdo_; }
  static int SelfTest();
  static int Run(bool use_session);

 private:
  void AddBlock(const std::string& device_path);
  UDisks2BlockIface* FindBlockByDevicePath(const std::string& device_path) const;
  static DBusHandlerResult StaticOnCroSObjectMessage(DBusConnection* conn, DBusMessage* msg,
                                                      void* user_data);

  CroSDisksConnection* cros_;
  FdoServer* fdo_;
  UDisks2ManagerIface manager_iface_;
  std::map<std::string, std::unique_ptr<UDisks2BlockIface>> blocks_;
};

std::string SanitizeBlockName(const std::string& device_path);
std::string BlockDevicePathFor(const std::string& device_path);

}  // namespace cros_fdo

#endif  // CROS_FDO_DISKS_H_
