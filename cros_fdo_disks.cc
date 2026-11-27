#include "cros_fdo_disks.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cros_fdo {

CrosDisksDeviceProps CrosDisksDeviceProps::FromProperties(
    const std::map<std::string, PropertyValue>& props) {
  CrosDisksDeviceProps out;
  auto it = props.find("DevicePath");
  if (it != props.end()) out.DevicePath = it->second.str_value;
  it = props.find("DeviceType");
  if (it != props.end()) out.DeviceType = it->second.str_value;
  it = props.find("Filesystem");
  if (it != props.end()) out.Filesystem = it->second.str_value;
  it = props.find("DeviceCapacity");
  if (it != props.end()) out.DeviceCapacity = it->second.uint64_value;
  it = props.find("MountPoints");
  if (it != props.end()) out.MountPoints = it->second.strings;
  it = props.find("IsReadOnly");
  if (it != props.end()) out.IsReadOnly = it->second.bool_value;
  it = props.find("IsRemovable");
  if (it != props.end()) out.IsRemovable = it->second.bool_value;
  return out;
}

namespace {

DBusMessage* CrosCall(DBusConnection* conn, const char* member,
                      const std::vector<MockArg>& args) {
  DBusMessage* msg =
      dbus_message_new_method_call("org.chromium.CrosDisks", "/org/chromium/CrosDisks",
                                    "org.chromium.CrosDisks", member);
  AppendMockArgs(msg, args);
  DBusError error;
  dbus_error_init(&error);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &error);
  dbus_message_unref(msg);
  if (reply == nullptr) dbus_error_free(&error);
  return reply;
}

}  // namespace

RealCroSDisksConnection::RealCroSDisksConnection(DBusConnection* conn) : conn_(conn) {}

std::vector<std::string> RealCroSDisksConnection::EnumerateDevices() {
  DBusMessage* reply = CrosCall(conn_, "EnumerateDevices", {});
  if (reply == nullptr) return {};
  std::vector<std::string> out = ReadStringArrayReply(reply);
  dbus_message_unref(reply);
  return out;
}

CrosDisksDeviceProps RealCroSDisksConnection::GetDeviceProperties(
    const std::string& device_path) {
  std::vector<MockArg> args{MockArg{'s', device_path}};
  DBusMessage* reply = CrosCall(conn_, "GetDeviceProperties", args);
  if (reply == nullptr) return CrosDisksDeviceProps();
  CrosDisksDeviceProps out;
  DBusMessageIter it;
  if (dbus_message_iter_init(reply, &it) &&
      dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
    out = CrosDisksDeviceProps::FromProperties(ReadPropertiesMap(&it));
  }
  dbus_message_unref(reply);
  return out;
}

void RealCroSDisksConnection::Mount(const std::string& device_path, const std::string& mount_label,
                                    const std::string& mount_access_mode) {
  DBusMessage* msg = dbus_message_new_method_call("org.chromium.CrosDisks",
                                                  "/org/chromium/CrosDisks",
                                                  "org.chromium.CrosDisks", "Mount");
  AppendMockArgs(msg,
                 {MockArg{'s', device_path}, MockArg{'s', mount_label},
                  MockArg{'s', mount_access_mode}});
  dbus_connection_send(conn_, msg, nullptr);
  dbus_connection_flush(conn_);
  dbus_message_unref(msg);
}

void RealCroSDisksConnection::Unmount(const std::string& device_path) {
  DBusMessage* msg = dbus_message_new_method_call("org.chromium.CrosDisks",
                                                  "/org/chromium/CrosDisks",
                                                  "org.chromium.CrosDisks", "Unmount");
  AppendMockArgs(msg, {MockArg{'s', device_path}});
  dbus_connection_send(conn_, msg, nullptr);
  dbus_connection_flush(conn_);
  dbus_message_unref(msg);
}

void RealCroSDisksConnection::OnCroSMessage(DBusMessage*) {}

std::vector<std::string> MockCroSDisksConnection::EnumerateDevices() {
  std::vector<std::string> out;
  for (const auto& [path, props] : devices) out.push_back(path);
  return out;
}

CrosDisksDeviceProps MockCroSDisksConnection::GetDeviceProperties(
    const std::string& device_path) {
  auto it = devices.find(device_path);
  return it == devices.end() ? CrosDisksDeviceProps() : it->second;
}

void MockCroSDisksConnection::Mount(const std::string& device_path, const std::string&,
                                    const std::string&) {
  mount_calls.push_back(device_path);
}

void MockCroSDisksConnection::Unmount(const std::string& device_path) {
  unmount_calls.push_back(device_path);
}

void MockCroSDisksConnection::SetDevice(const std::string& device_path,
                                         const CrosDisksDeviceProps& props) {
  devices[device_path] = props;
}

CrosDisksDeviceProps& MockCroSDisksConnection::MutableDevice(const std::string& device_path) {
  return devices[device_path];
}

DBusMessage* MockCroSDisksConnection::BuildSignal(const std::string& member,
                                                  const std::vector<MockArg>& args) const {
  DBusMessage* sig =
      dbus_message_new_signal("/org/chromium/CrosDisks", "org.chromium.CrosDisks", member.c_str());
  AppendMockArgs(sig, args);
  return sig;
}

std::string SanitizeBlockName(const std::string& device_path) {
  size_t slash = device_path.find_last_of('/');
  std::string base = slash == std::string::npos ? device_path : device_path.substr(slash + 1);
  if (base.empty()) base = device_path;
  std::string out;
  for (char c : base) {
    unsigned char u = static_cast<unsigned char>(c);
    if (std::isalnum(u) || c == '-' || c == '_' || c == '.') {
      out.push_back(c);
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "_" : out;
}

std::string BlockDevicePathFor(const std::string& device_path) {
  return "/org/freedesktop/UDisks2/block_devices/" + SanitizeBlockName(device_path);
}

UDisks2FilesystemIface::UDisks2FilesystemIface(UDisks2BlockIface* block, DisksBridge* bridge)
    : block_(block), bridge_(bridge) {}

DBusMessage* UDisks2FilesystemIface::HandleMethod(const char* member, DBusMessage* request) {
  if (strcmp(member, "Mount") == 0) return bridge_->Mount(block_->FdoPath(), request);
  if (strcmp(member, "Unmount") == 0) return bridge_->Unmount(block_->FdoPath(), request);
  return nullptr;
}

std::map<std::string, PropertyValue> UDisks2FilesystemIface::GetProperties() {
  std::map<std::string, PropertyValue> props;
  if (!block_->Props().Filesystem.empty()) {
    props["MountPoints"] = PropertyValue::FromByteArrays(block_->Props().MountPoints);
  }
  return props;
}

UDisks2BlockIface::UDisks2BlockIface(const std::string& device_path,
                                     const CrosDisksDeviceProps& props, DisksBridge* bridge)
    : device_path_(device_path), props_(props), bridge_(bridge), filesystem_(this, bridge) {}

DBusMessage* UDisks2BlockIface::HandleMethod(const char*, DBusMessage*) { return nullptr; }

std::map<std::string, PropertyValue> UDisks2BlockIface::GetProperties() {
  std::map<std::string, PropertyValue> props;
  props["Device"] = PropertyValue::FromBytes(props_.DevicePath);
  props["Drive"] = PropertyValue::FromObjectPath("/");
  props["Size"] = PropertyValue::FromUint64(props_.DeviceCapacity);
  props["ReadOnly"] = PropertyValue::FromBool(props_.IsReadOnly);
  props["Table"] = PropertyValue::FromObjectPath("/");
  props["HintTable"] = PropertyValue::FromString("");
  props["CryptoBackingDevice"] = PropertyValue::FromObjectPath("/");
  return props;
}

UDisks2ManagerIface::UDisks2ManagerIface(DisksBridge* bridge) : bridge_(bridge) {}

DBusMessage* UDisks2ManagerIface::HandleMethod(const char* member, DBusMessage* request) {
  if (strcmp(member, "GetBlockDevices") != 0) return nullptr;
  DBusMessage* reply = dbus_message_new_method_return(request);
  DBusMessageIter it;
  dbus_message_iter_init_append(reply, &it);
  AppendObjectPathArray(&it, bridge_->GetBlockDevicePaths());
  return reply;
}

DisksBridge::DisksBridge(CroSDisksConnection* cros, FdoServer* fdo)
    : cros_(cros), fdo_(fdo), manager_iface_(this) {}

void DisksBridge::Start() {
  fdo_->Export("/org/freedesktop/UDisks2/Manager", &manager_iface_);
  for (const std::string& device_path : cros_->EnumerateDevices()) AddBlock(device_path);
}

void DisksBridge::AddBlock(const std::string& device_path) {
  std::string fdo_path = BlockDevicePathFor(device_path);
  if (blocks_.find(fdo_path) != blocks_.end()) return;
  CrosDisksDeviceProps props = cros_->GetDeviceProperties(device_path);
  auto block = std::make_unique<UDisks2BlockIface>(device_path, props, this);
  block->SetFdoPath(fdo_path);
  fdo_->Export(fdo_path, block.get());
  fdo_->Export(fdo_path, block->Filesystem());
  blocks_.emplace(fdo_path, std::move(block));
}

UDisks2BlockIface* DisksBridge::FindBlockByDevicePath(const std::string& device_path) const {
  for (const auto& [path, block] : blocks_) {
    if (block->Props().DevicePath == device_path) return block.get();
  }
  return nullptr;
}

std::vector<std::string> DisksBridge::GetBlockDevicePaths() const {
  std::vector<std::string> out;
  for (const auto& [path, block] : blocks_) out.push_back(path);
  return out;
}

void DisksBridge::OnCroSMessage(DBusMessage* msg) {
  const char* member = dbus_message_get_member(msg);
  if (member == nullptr) return;
  if (strcmp(member, "MountCompleted") == 0) {
    DBusMessageIter it;
    if (!dbus_message_iter_init(msg, &it)) return;
    const char* device_path = nullptr;
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&it, &device_path);
    }
    if (device_path != nullptr) {
      UDisks2BlockIface* block = FindBlockByDevicePath(device_path);
      if (block != nullptr) block->SetProps(cros_->GetDeviceProperties(device_path));
    }
    return;
  }
  if (strcmp(member, "DeviceAdded") == 0) {
    DBusMessageIter it;
    if (!dbus_message_iter_init(msg, &it)) return;
    const char* device_path = nullptr;
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&it, &device_path);
    }
    if (device_path != nullptr) AddBlock(device_path);
  }
}

DBusMessage* DisksBridge::Mount(const std::string& fdo_block_path, DBusMessage* request) {
  auto it = blocks_.find(fdo_block_path);
  if (it == blocks_.end()) return nullptr;
  UDisks2BlockIface* block = it->second.get();
  std::string label;
  std::string mode;
  DBusMessageIter req_iter;
  if (dbus_message_iter_init(request, &req_iter) &&
      dbus_message_iter_get_arg_type(&req_iter) == DBUS_TYPE_ARRAY) {
    std::map<std::string, PropertyValue> opts = ReadPropertiesMap(&req_iter);
    auto label_it = opts.find("mount_label");
    if (label_it != opts.end()) label = label_it->second.str_value;
    auto mode_it = opts.find("mount_access_mode");
    if (mode_it != opts.end()) mode = mode_it->second.str_value;
  }
  cros_->Mount(block->Props().DevicePath, label, mode);
  DBusMessage* reply = dbus_message_new_method_return(request);
  DBusMessageIter reply_iter;
  dbus_message_iter_init_append(reply, &reply_iter);
  const char* path = fdo_block_path.c_str();
  dbus_message_iter_append_basic(&reply_iter, DBUS_TYPE_OBJECT_PATH, &path);
  return reply;
}

DBusMessage* DisksBridge::Unmount(const std::string& fdo_block_path, DBusMessage* request) {
  auto it = blocks_.find(fdo_block_path);
  if (it == blocks_.end()) return nullptr;
  cros_->Unmount(it->second->Props().DevicePath);
  return dbus_message_new_method_return(request);
}

DBusHandlerResult DisksBridge::StaticOnCroSObjectMessage(DBusConnection*, DBusMessage* msg,
                                                          void* user_data) {
  DisksBridge* bridge = static_cast<DisksBridge*>(user_data);
  bridge->OnCroSMessage(msg);
  return DBUS_HANDLER_RESULT_HANDLED;
}

int DisksBridge::Run(bool use_session) {
  DBusError error;
  dbus_error_init(&error);
  DBusConnection* conn = dbus_bus_get(use_session ? DBUS_BUS_SESSION : DBUS_BUS_SYSTEM, &error);
  if (conn == nullptr) {
    fprintf(stderr, "cros-fdo-bridge-disks: cannot get %s bus: %s\n",
            use_session ? "session" : "system",
            error.message ? error.message : "unknown error");
    dbus_error_free(&error);
    return 1;
  }
  if (use_session) {
    dbus_uint32_t reply = dbus_bus_request_name(conn, "org.freedesktop.UDisks2",
                                                DBUS_NAME_FLAG_REPLACE_EXISTING, &error);
    if (!(reply == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ||
          reply == DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER) ||
        dbus_error_is_set(&error)) {
      fprintf(stderr,
              "cros-fdo-bridge-disks: could not own org.freedesktop.UDisks2\n");
      dbus_error_free(&error);
      return 1;
    }
  }
  RealCroSDisksConnection croS(conn);
  RealFdoServer fdo(conn);
  DisksBridge bridge(&croS, &fdo);
  bridge.Start();
  DBusObjectPathVTable vtable = {};
  vtable.message_function = StaticOnCroSObjectMessage;
  if (!dbus_connection_register_object_path(conn, "/org/chromium/CrosDisks", &vtable, &bridge)) {
    fprintf(stderr, "cros-fdo-bridge-disks: failed to register /org/chromium/CrosDisks\n");
    return 1;
  }
  while (dbus_connection_read_write_dispatch(conn, -1)) {
  }
  return 0;
}

int DisksBridge::SelfTest() {
  int checks = 0;
  int passed = 0;
  auto check = [&](bool cond, const std::string& what) {
    ++checks;
    if (cond) ++passed;
    printf("%s disks: %s\n", cond ? "PASS" : "FAIL", what.c_str());
  };

  MockFdoServer fdo;
  MockCroSDisksConnection croS;

  CrosDisksDeviceProps vda1;
  vda1.DevicePath = "/dev/vda1";
  vda1.DeviceType = "fixed";
  vda1.Filesystem = "ext4";
  vda1.DeviceCapacity = 1073741824ULL;
  vda1.MountPoints = {"/mnt/a"};
  vda1.IsReadOnly = false;
  vda1.IsRemovable = false;
  croS.SetDevice("/dev/vda1", vda1);

  CrosDisksDeviceProps vdb1;
  vdb1.DevicePath = "/dev/vdb1";
  vdb1.DeviceType = "removable";
  vdb1.Filesystem = "";
  vdb1.DeviceCapacity = 2147483648ULL;
  vdb1.MountPoints = {};
  vdb1.IsReadOnly = false;
  vdb1.IsRemovable = true;
  croS.SetDevice("/dev/vdb1", vdb1);

  DisksBridge bridge(&croS, &fdo);
  bridge.Start();

  // 1. Managed objects exported after Start().
  ManagedObjects mo = fdo.GetManagedObjects();
  check(mo.count("/org/freedesktop/UDisks2/block_devices/vda1") == 1,
        "managed objects has /org/freedesktop/UDisks2/block_devices/vda1");
  check(mo.count("/org/freedesktop/UDisks2/block_devices/vdb1") == 1,
        "managed objects has /org/freedesktop/UDisks2/block_devices/vdb1");
  if (mo.count("/org/freedesktop/UDisks2/block_devices/vda1")) {
    const auto& ifaces = mo.at("/org/freedesktop/UDisks2/block_devices/vda1");
    check(ifaces.count("org.freedesktop.UDisks2.Block") == 1, "vda1 has Block interface");
    check(ifaces.count("org.freedesktop.UDisks2.Filesystem") == 1,
          "vda1 has Filesystem interface");
  }
  if (mo.count("/org/freedesktop/UDisks2/block_devices/vdb1")) {
    const auto& ifaces = mo.at("/org/freedesktop/UDisks2/block_devices/vdb1");
    check(ifaces.count("org.freedesktop.UDisks2.Block") == 1, "vdb1 has Block interface");
    check(ifaces.size() == 1, "vdb1 has only Block interface");
  }

  // 2. Manager.GetBlockDevices().
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/UDisks2/Manager",
                                    "org.freedesktop.UDisks2.Manager", "GetBlockDevices", {});
    check(reply != nullptr, "GetBlockDevices returns a reply");
    if (reply != nullptr) {
      check(dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
            "GetBlockDevices type is METHOD_RETURN");
      check(std::string(dbus_message_get_signature(reply)) == "ao",
            "GetBlockDevices signature is ao");
      check(ReadObjectPathArrayReply(reply) ==
                std::vector<std::string>{"/org/freedesktop/UDisks2/block_devices/vda1",
                                         "/org/freedesktop/UDisks2/block_devices/vdb1"},
            "GetBlockDevices returns vda1 and vdb1");
      dbus_message_unref(reply);
    }
  }

  // 3. Block interface properties.
  {
    auto props = fdo.GetProperties("/org/freedesktop/UDisks2/block_devices/vda1",
                                   "org.freedesktop.UDisks2.Block");
    check(props.count("Device") == 1 &&
              props.at("Device").bytes == PropertyValue::FromBytes("/dev/vda1").bytes,
          "vda1 Block.Device is /dev/vda1");
    check(props.count("Size") == 1 && props.at("Size").uint64_value == 1073741824ULL,
          "vda1 Block.Size is 1073741824");
  }

  // 4. Filesystem interface properties.
  {
    auto props = fdo.GetProperties("/org/freedesktop/UDisks2/block_devices/vda1",
                                   "org.freedesktop.UDisks2.Filesystem");
    check(props.count("MountPoints") == 1 &&
              props.at("MountPoints").byte_arrays == PropertyValue::FromByteArrays({"/mnt/a"}).byte_arrays,
          "vda1 Filesystem.MountPoints is [/mnt/a]");
  }

  // 5. Filesystem.Mount round trip.
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/UDisks2/block_devices/vdb1",
                                    "org.freedesktop.UDisks2.Filesystem", "Mount", {});
    check(reply != nullptr, "Filesystem.Mount returns a reply");
    if (reply != nullptr) {
      check(dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
            "Mount type is METHOD_RETURN");
      check(std::string(dbus_message_get_signature(reply)) == "o", "Mount signature is o");
      check(ReadStringArg(reply) == "/org/freedesktop/UDisks2/block_devices/vdb1",
            "Mount returns the vdb1 block device path");
      dbus_message_unref(reply);
    }
    check(croS.mount_calls == std::vector<std::string>{"/dev/vdb1"},
          "CroS mount_calls is [/dev/vdb1]");
  }

  // 6. Filesystem.Unmount round trip.
  {
    DBusMessage* reply = fdo.Invoke("/org/freedesktop/UDisks2/block_devices/vdb1",
                                    "org.freedesktop.UDisks2.Filesystem", "Unmount", {});
    check(reply != nullptr && dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN,
          "Filesystem.Unmount type is METHOD_RETURN");
    if (reply != nullptr) dbus_message_unref(reply);
    check(croS.unmount_calls == std::vector<std::string>{"/dev/vdb1"},
          "CroS unmount_calls is [/dev/vdb1]");
  }

  // 7. MountCompleted updates the block.
  {
    croS.MutableDevice("/dev/vdb1").Filesystem = "vfat";
    croS.MutableDevice("/dev/vdb1").MountPoints = {"/mnt/c"};
    DBusMessage* sig = croS.BuildSignal(
        "MountCompleted", {MockArg{'s', "/dev/vdb1"}, MockArg{'i', "0"}, MockArg{'s', ""},
                           MockArg{'s', ""}});
    bridge.OnCroSMessage(sig);
    dbus_message_unref(sig);
    ManagedObjects mo2 = fdo.GetManagedObjects();
    if (mo2.count("/org/freedesktop/UDisks2/block_devices/vdb1")) {
      const auto& ifaces = mo2.at("/org/freedesktop/UDisks2/block_devices/vdb1");
      check(ifaces.count("org.freedesktop.UDisks2.Filesystem") == 1,
            "vdb1 exports Filesystem after MountCompleted");
      auto fs_it = ifaces.find("org.freedesktop.UDisks2.Filesystem");
      if (fs_it != ifaces.end()) {
        auto mp = fs_it->second.find("MountPoints");
        check(mp != fs_it->second.end() &&
                  mp->second.byte_arrays == PropertyValue::FromByteArrays({"/mnt/c"}).byte_arrays,
              "vdb1 MountPoints is [/mnt/c] after MountCompleted");
      }
    }
  }

  // 8. DeviceAdded exports new blocks.
  {
    CrosDisksDeviceProps vdc1;
    vdc1.DevicePath = "/dev/vdc1";
    vdc1.DeviceType = "fixed";
    vdc1.DeviceCapacity = 536870912ULL;
    croS.SetDevice("/dev/vdc1", vdc1);
    DBusMessage* sig = croS.BuildSignal("DeviceAdded", {MockArg{'s', "/dev/vdc1"}});
    bridge.OnCroSMessage(sig);
    dbus_message_unref(sig);
    ManagedObjects mo3 = fdo.GetManagedObjects();
    check(mo3.count("/org/freedesktop/UDisks2/block_devices/vdc1") == 1,
          "DeviceAdded exports /org/freedesktop/UDisks2/block_devices/vdc1");
  }

  if (passed == checks) {
    printf("OK: disks self-test passed (%d checks)\n", checks);
  } else {
    printf("FAIL: disks self-test failed (%d/%d checks passed)\n", passed, checks);
  }
  return (passed == checks) ? 0 : 1;
}

}  // namespace cros_fdo
