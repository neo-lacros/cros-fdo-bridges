// Shared D-Bus plumbing for the cros-fdo-bridges project.
//
// CommonPropertyValue, marshaling/reading helpers, and the
// FdoServer/RealFdoServer/MockFdoServer abstraction used by the
// FreeDesktop-side bridges.
#ifndef CROS_FDO_COMMON_H_
#define CROS_FDO_COMMON_H_

#include <dbus/dbus.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cros_fdo {

// A marshaled D-Bus property value.
//
// For array values the `sig` is the array type character ('a') and the
// payload lives in the matching vector: `bytes` ("ay"), `strings` ("as"/"ao"),
// `byte_arrays` ("aay"), or `props` ("a{sv}").
struct PropertyValue {
  char sig = 0;  // 's','o','u','i','t','d','b','y','a', ...
  std::string str_value;                     // 's', 'o'
  uint32_t uint_value = 0;                    // 'u', 'y'
  int32_t int_value = 0;                      // 'i'
  uint64_t uint64_value = 0;                  // 't'
  double double_value = 0.0;                  // 'd'
  bool bool_value = false;                    // 'b'
  std::vector<uint8_t> bytes;                 // "ay"
  std::vector<std::string> strings;           // "as" or "ao"
  std::vector<std::vector<uint8_t>> byte_arrays;  // "aay"
  std::map<std::string, PropertyValue> props;     // "a{sv}"

  static PropertyValue FromString(const std::string& value);
  static PropertyValue FromObjectPath(const std::string& value);
  static PropertyValue FromUint32(uint32_t value);
  static PropertyValue FromInt32(int32_t value);
  static PropertyValue FromUint64(uint64_t value);
  static PropertyValue FromDouble(double value);
  static PropertyValue FromBool(bool value);
  static PropertyValue FromBytes(const std::string& value);
  static PropertyValue FromStrings(const std::vector<std::string>& values);
  static PropertyValue FromByteArrays(const std::vector<std::string>& mount_points);
  bool Equals(const PropertyValue& other) const;
};

// object_path -> interface name -> property name -> value
using ManagedObjects =
    std::map<std::string, std::map<std::string, std::map<std::string, PropertyValue>>>;

void AppendBasic(DBusMessageIter* iter, int type, const void* value);
void AppendObjectPathArray(DBusMessageIter* parent, const std::vector<std::string>& paths);
void AppendStringArray(DBusMessageIter* parent, const std::vector<std::string>& values);
void AppendPropertiesArray(DBusMessageIter* parent,
                           const std::map<std::string, PropertyValue>& props);
void AppendByteArrays(DBusMessageIter* parent,
                      const std::vector<std::string>& mount_points);
void AppendVariant(DBusMessageIter* parent, const PropertyValue& v);
void MarshalManagedObjects(DBusMessage* msg, const ManagedObjects& objects);

PropertyValue ReadPropertyValue(DBusMessageIter* iter);
std::map<std::string, PropertyValue> ReadPropertiesMap(DBusMessageIter* arr_iter);
std::vector<std::string> ReadStringArrayReply(DBusMessage* msg);
std::vector<std::string> ReadObjectPathArrayReply(DBusMessage* msg);
ManagedObjects ReadManagedObjects(DBusMessage* reply);

// Helpers for reading single-argument replies.
std::string ReadStringArg(DBusMessage* msg);
// Parses arg[index] (an object path or string) of a method call message.
std::string ParseObjectPathArg(DBusMessage* msg, int index);

// One marshaled value of an outgoing mock message.
struct MockArg {
  char type;         // 'o' or 's': text = value; 'u','i','t','d','b','y': text = decimal
  std::string text;
};
void AppendMockArgs(DBusMessage* msg, const std::vector<MockArg>& args);

// Interface implemented by every exported FreeDesktop-side interface.
class DBusInterfaceBase {
 public:
  virtual ~DBusInterfaceBase() = default;
  virtual const char* InterfaceName() const = 0;
  virtual DBusMessage* HandleMethod(const char* member, DBusMessage* request) = 0;
  virtual std::map<std::string, PropertyValue> GetProperties() = 0;
};

class FdoServer {
 public:
  virtual ~FdoServer() = default;
  virtual void Export(const std::string& object_path, DBusInterfaceBase* iface) = 0;
  virtual ManagedObjects GetManagedObjects() = 0;
  virtual std::map<std::string, PropertyValue> GetProperties(const std::string& path,
                                                             const std::string& iface_name) = 0;
};

// Server that dispatches to interfaces registered with Export().
class RealFdoServer : public FdoServer {
 public:
  explicit RealFdoServer(DBusConnection* conn);
  void Export(const std::string& object_path, DBusInterfaceBase* iface) override;
  ManagedObjects GetManagedObjects() override;
  std::map<std::string, PropertyValue> GetProperties(const std::string& path,
                                                      const std::string& iface_name) override;
  DBusHandlerResult OnObjectMessage(DBusConnection* conn, DBusMessage* msg);

 private:
  static DBusHandlerResult StaticOnObjectMessage(DBusConnection* conn, DBusMessage* msg,
                                                  void* user_data);
  DBusConnection* conn_;
  std::map<std::string, std::vector<DBusInterfaceBase*>> exports_;
};

// Server that keeps exported interfaces in memory; used by the self-tests.
class MockFdoServer : public FdoServer {
 public:
  void Export(const std::string& object_path, DBusInterfaceBase* iface) override;
  ManagedObjects GetManagedObjects() override;
  std::map<std::string, PropertyValue> GetProperties(const std::string& path,
                                                      const std::string& iface_name) override;
  DBusMessage* Invoke(const std::string& path, const std::string& iface_name,
                      const std::string& member, const std::vector<MockArg>& args);
  const std::map<std::string, std::vector<DBusInterfaceBase*>>& exports() const {
    return exports_;
  }

 private:
  std::map<std::string, std::vector<DBusInterfaceBase*>> exports_;
};

}  // namespace cros_fdo

#endif  // CROS_FDO_COMMON_H_
