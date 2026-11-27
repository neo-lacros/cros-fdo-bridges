#include "cros_fdo_common.h"

#include <cstdio>
#include <cstring>
#include <utility>

namespace cros_fdo {

namespace {

std::string VariantSignature(const PropertyValue& v) {
  if (v.sig != 'a') return std::string(1, v.sig);
  if (!v.byte_arrays.empty()) return "aay";
  if (!v.bytes.empty()) return "ay";
  if (!v.props.empty()) return "a{sv}";
  return "as";
}

static void AppendValueToIter(DBusMessageIter* iter, const PropertyValue& v);

static void AppendPropsArrayTo(DBusMessageIter* parent,
                               const std::map<std::string, PropertyValue>& props) {
  DBusMessageIter arr;
  dbus_message_iter_open_container(parent, DBUS_TYPE_ARRAY, "{sv}", &arr);
  for (const auto& [key, value] : props) {
    DBusMessageIter entry;
    dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    const char* k = key.c_str();
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &k);
    std::string sig = VariantSignature(value);
    DBusMessageIter var;
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, sig.c_str(), &var);
    AppendValueToIter(&var, value);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(&arr, &entry);
  }
  dbus_message_iter_close_container(parent, &arr);
}

static void AppendValueToIter(DBusMessageIter* iter, const PropertyValue& v) {
  switch (v.sig) {
    case 's': {
      const char* p = v.str_value.c_str();
      dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &p);
      break;
    }
    case 'o': {
      const char* p = v.str_value.c_str();
      dbus_message_iter_append_basic(iter, DBUS_TYPE_OBJECT_PATH, &p);
      break;
    }
    case 'u': {
      dbus_uint32_t x = v.uint_value;
      dbus_message_iter_append_basic(iter, DBUS_TYPE_UINT32, &x);
      break;
    }
    case 'i': {
      dbus_int32_t x = v.int_value;
      dbus_message_iter_append_basic(iter, DBUS_TYPE_INT32, &x);
      break;
    }
    case 't': {
      dbus_uint64_t x = v.uint64_value;
      dbus_message_iter_append_basic(iter, DBUS_TYPE_UINT64, &x);
      break;
    }
    case 'd': {
      double x = v.double_value;
      dbus_message_iter_append_basic(iter, DBUS_TYPE_DOUBLE, &x);
      break;
    }
    case 'b': {
      dbus_bool_t x = v.bool_value ? TRUE : FALSE;
      dbus_message_iter_append_basic(iter, DBUS_TYPE_BOOLEAN, &x);
      break;
    }
    case 'y': {
      unsigned char x = static_cast<unsigned char>(v.uint_value);
      dbus_message_iter_append_basic(iter, DBUS_TYPE_BYTE, &x);
      break;
    }
    case 'a': {
      std::string sig = VariantSignature(v);
      DBusMessageIter arr;
      dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, sig.c_str() + 1, &arr);
      if (sig == "ay") {
        for (uint8_t b : v.bytes) {
          unsigned char x = static_cast<unsigned char>(b);
          dbus_message_iter_append_basic(&arr, DBUS_TYPE_BYTE, &x);
        }
      } else if (sig == "aay") {
        for (const auto& bytes : v.byte_arrays) {
          DBusMessageIter inner;
          dbus_message_iter_open_container(&arr, DBUS_TYPE_ARRAY, "y", &inner);
          for (uint8_t b : bytes) {
            unsigned char x = static_cast<unsigned char>(b);
            dbus_message_iter_append_basic(&inner, DBUS_TYPE_BYTE, &x);
          }
          dbus_message_iter_close_container(&arr, &inner);
        }
      } else if (sig == "as") {
        for (const std::string& s : v.strings) {
          const char* p = s.c_str();
          dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &p);
        }
      } else if (sig == "a{sv}") {
        for (const auto& [key, val] : v.props) {
          DBusMessageIter entry;
          dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
          const char* k = key.c_str();
          dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &k);
          std::string vsig = VariantSignature(val);
          DBusMessageIter var;
          dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, vsig.c_str(), &var);
          AppendValueToIter(&var, val);
          dbus_message_iter_close_container(&entry, &var);
          dbus_message_iter_close_container(&arr, &entry);
        }
      }
      dbus_message_iter_close_container(iter, &arr);
      break;
    }
    default:
      break;
  }
}

// Reads elements starting at the iterator's current position.
static std::vector<uint8_t> ReadBytesAt(DBusMessageIter* it) {
  std::vector<uint8_t> out;
  while (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_INVALID) {
    unsigned char b = 0;
    dbus_message_iter_get_basic(it, &b);
    out.push_back(static_cast<uint8_t>(b));
    dbus_message_iter_next(it);
  }
  return out;
}

static std::vector<std::vector<uint8_t>> ReadByteArraysAt(DBusMessageIter* it) {
  std::vector<std::vector<uint8_t>> out;
  while (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_INVALID) {
    DBusMessageIter inner;
    dbus_message_iter_recurse(it, &inner);
    std::vector<uint8_t> bytes;
    while (dbus_message_iter_get_arg_type(&inner) != DBUS_TYPE_INVALID) {
      unsigned char b = 0;
      dbus_message_iter_get_basic(&inner, &b);
      bytes.push_back(static_cast<uint8_t>(b));
      dbus_message_iter_next(&inner);
    }
    out.push_back(std::move(bytes));
    dbus_message_iter_next(it);
  }
  return out;
}

static std::vector<std::string> ReadStringValuesAt(DBusMessageIter* it) {
  std::vector<std::string> out;
  while (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_INVALID) {
    int t = dbus_message_iter_get_arg_type(it);
    if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
      const char* s = nullptr;
      dbus_message_iter_get_basic(it, &s);
      out.push_back(s ? s : "");
    }
    dbus_message_iter_next(it);
  }
  return out;
}

static PropertyValue ReadValueFrom(DBusMessageIter* iter) {
  PropertyValue v;
  int type = dbus_message_iter_get_arg_type(iter);
  switch (type) {
    case DBUS_TYPE_STRING: {
      const char* s = nullptr;
      dbus_message_iter_get_basic(iter, &s);
      v.sig = 's';
      v.str_value = s ? s : "";
      break;
    }
    case DBUS_TYPE_OBJECT_PATH: {
      const char* s = nullptr;
      dbus_message_iter_get_basic(iter, &s);
      v.sig = 'o';
      v.str_value = s ? s : "";
      break;
    }
    case DBUS_TYPE_UINT32: {
      dbus_uint32_t x = 0;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 'u';
      v.uint_value = x;
      break;
    }
    case DBUS_TYPE_INT32: {
      dbus_int32_t x = 0;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 'i';
      v.int_value = x;
      break;
    }
    case DBUS_TYPE_UINT64: {
      dbus_uint64_t x = 0;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 't';
      v.uint64_value = x;
      break;
    }
    case DBUS_TYPE_DOUBLE: {
      double x = 0.0;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 'd';
      v.double_value = x;
      break;
    }
    case DBUS_TYPE_BOOLEAN: {
      dbus_bool_t x = FALSE;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 'b';
      v.bool_value = (x != FALSE);
      break;
    }
    case DBUS_TYPE_BYTE: {
      unsigned char x = 0;
      dbus_message_iter_get_basic(iter, &x);
      v.sig = 'y';
      v.uint_value = x;
      break;
    }
    case DBUS_TYPE_ARRAY: {
      DBusMessageIter arr;
      dbus_message_iter_recurse(iter, &arr);
      v.sig = 'a';
      switch (dbus_message_iter_get_arg_type(&arr)) {
        case DBUS_TYPE_DICT_ENTRY:
          v.props = ReadPropertiesMap(iter);
          break;
        case DBUS_TYPE_BYTE:
          v.bytes = ReadBytesAt(&arr);
          break;
        case DBUS_TYPE_ARRAY:
          v.byte_arrays = ReadByteArraysAt(&arr);
          break;
        default:
          v.strings = ReadStringValuesAt(&arr);
          break;
      }
      break;
    }
    default:
      break;
  }
  return v;
}

}  // namespace

PropertyValue PropertyValue::FromString(const std::string& value) {
  PropertyValue v;
  v.sig = 's';
  v.str_value = value;
  return v;
}

PropertyValue PropertyValue::FromObjectPath(const std::string& value) {
  PropertyValue v;
  v.sig = 'o';
  v.str_value = value;
  return v;
}

PropertyValue PropertyValue::FromUint32(uint32_t value) {
  PropertyValue v;
  v.sig = 'u';
  v.uint_value = value;
  return v;
}

PropertyValue PropertyValue::FromInt32(int32_t value) {
  PropertyValue v;
  v.sig = 'i';
  v.int_value = value;
  return v;
}

PropertyValue PropertyValue::FromUint64(uint64_t value) {
  PropertyValue v;
  v.sig = 't';
  v.uint64_value = value;
  return v;
}

PropertyValue PropertyValue::FromDouble(double value) {
  PropertyValue v;
  v.sig = 'd';
  v.double_value = value;
  return v;
}

PropertyValue PropertyValue::FromBool(bool value) {
  PropertyValue v;
  v.sig = 'b';
  v.bool_value = value;
  return v;
}

PropertyValue PropertyValue::FromBytes(const std::string& value) {
  PropertyValue v;
  v.sig = 'a';
  v.bytes.reserve(value.size());
  for (char c : value) v.bytes.push_back(static_cast<uint8_t>(c));
  return v;
}

PropertyValue PropertyValue::FromStrings(const std::vector<std::string>& values) {
  PropertyValue v;
  v.sig = 'a';
  v.strings = values;
  return v;
}

PropertyValue PropertyValue::FromByteArrays(const std::vector<std::string>& mount_points) {
  PropertyValue v;
  v.sig = 'a';
  for (const std::string& s : mount_points) {
    std::vector<uint8_t> bytes;
    for (char c : s) bytes.push_back(static_cast<uint8_t>(c));
    v.byte_arrays.push_back(std::move(bytes));
  }
  return v;
}

bool PropertyValue::Equals(const PropertyValue& other) const {
  if (sig != other.sig) return false;
  if (sig == 'a') {
    if (bytes != other.bytes) return false;
    if (strings != other.strings) return false;
    if (byte_arrays != other.byte_arrays) return false;
    if (props.size() != other.props.size()) return false;
    for (const auto& [k, v] : props) {
      auto it = other.props.find(k);
      if (it == other.props.end() || !v.Equals(it->second)) return false;
    }
    return true;
  }
  switch (sig) {
    case 's':
    case 'o':
      return str_value == other.str_value;
    case 'u':
      return uint_value == other.uint_value;
    case 'i':
      return int_value == other.int_value;
    case 't':
      return uint64_value == other.uint64_value;
    case 'd':
      return double_value == other.double_value;
    case 'b':
      return bool_value == other.bool_value;
    case 'y':
      return uint_value == other.uint_value;
    default:
      return true;
  }
}

void AppendBasic(DBusMessageIter* iter, int type, const void* value) {
  dbus_message_iter_append_basic(iter, type, value);
}

void AppendObjectPathArray(DBusMessageIter* parent, const std::vector<std::string>& paths) {
  DBusMessageIter arr;
  dbus_message_iter_open_container(parent, DBUS_TYPE_ARRAY, "o", &arr);
  for (const std::string& p : paths) {
    const char* v = p.c_str();
    dbus_message_iter_append_basic(&arr, DBUS_TYPE_OBJECT_PATH, &v);
  }
  dbus_message_iter_close_container(parent, &arr);
}

void AppendStringArray(DBusMessageIter* parent, const std::vector<std::string>& values) {
  DBusMessageIter arr;
  dbus_message_iter_open_container(parent, DBUS_TYPE_ARRAY, "s", &arr);
  for (const std::string& v : values) {
    const char* s = v.c_str();
    dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &s);
  }
  dbus_message_iter_close_container(parent, &arr);
}

void AppendByteArrays(DBusMessageIter* parent, const std::vector<std::string>& mount_points) {
  DBusMessageIter arr;
  dbus_message_iter_open_container(parent, DBUS_TYPE_ARRAY, "ay", &arr);
  for (const std::string& mp : mount_points) {
    DBusMessageIter inner;
    dbus_message_iter_open_container(&arr, DBUS_TYPE_ARRAY, "y", &inner);
    for (char c : mp) {
      unsigned char b = static_cast<unsigned char>(c);
      dbus_message_iter_append_basic(&inner, DBUS_TYPE_BYTE, &b);
    }
    dbus_message_iter_close_container(&arr, &inner);
  }
  dbus_message_iter_close_container(parent, &arr);
}

void AppendVariant(DBusMessageIter* parent, const PropertyValue& v) {
  std::string sig = VariantSignature(v);
  DBusMessageIter var;
  dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, sig.c_str(), &var);
  AppendValueToIter(&var, v);
  dbus_message_iter_close_container(parent, &var);
}

void AppendPropertiesArray(DBusMessageIter* parent,
                           const std::map<std::string, PropertyValue>& props) {
  AppendPropsArrayTo(parent, props);
}

void MarshalManagedObjects(DBusMessage* msg, const ManagedObjects& objects) {
  DBusMessageIter iter;
  dbus_message_iter_init_append(msg, &iter);
  DBusMessageIter outer;
  dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &outer);
  for (const auto& [path, ifaces] : objects) {
    DBusMessageIter entry;
    dbus_message_iter_open_container(&outer, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    const char* p = path.c_str();
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_OBJECT_PATH, &p);
    DBusMessageIter arr1;
    dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sa{sv}}", &arr1);
    for (const auto& [name, props] : ifaces) {
      DBusMessageIter entry2;
      dbus_message_iter_open_container(&arr1, DBUS_TYPE_DICT_ENTRY, nullptr, &entry2);
      const char* n = name.c_str();
      dbus_message_iter_append_basic(&entry2, DBUS_TYPE_STRING, &n);
      AppendPropsArrayTo(&entry2, props);
      dbus_message_iter_close_container(&arr1, &entry2);
    }
    dbus_message_iter_close_container(&entry, &arr1);
    dbus_message_iter_close_container(&outer, &entry);
  }
  dbus_message_iter_close_container(&iter, &outer);
}

PropertyValue ReadPropertyValue(DBusMessageIter* iter) {
  int type = dbus_message_iter_get_arg_type(iter);
  if (type == DBUS_TYPE_VARIANT) {
    DBusMessageIter var;
    dbus_message_iter_recurse(iter, &var);
    return ReadPropertyValue(&var);
  }
  return ReadValueFrom(iter);
}

std::map<std::string, PropertyValue> ReadPropertiesMap(DBusMessageIter* arr_iter) {
  std::map<std::string, PropertyValue> out;
  DBusMessageIter arr;
  dbus_message_iter_recurse(arr_iter, &arr);
  while (dbus_message_iter_get_arg_type(&arr) != DBUS_TYPE_INVALID) {
    DBusMessageIter entry = arr;
    if (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY) {
      dbus_message_iter_recurse(&arr, &entry);
    }
    const char* key = nullptr;
    int key_type = dbus_message_iter_get_arg_type(&entry);
    if (key_type == DBUS_TYPE_STRING || key_type == DBUS_TYPE_OBJECT_PATH) {
      dbus_message_iter_get_basic(&entry, &key);
    }
    if (key != nullptr) {
      DBusMessageIter val = entry;
      if (dbus_message_iter_next(&val) &&
          dbus_message_iter_get_arg_type(&val) != DBUS_TYPE_INVALID) {
        out[key] = ReadPropertyValue(&val);
      }
    }
    dbus_message_iter_next(&arr);
  }
  return out;
}

std::vector<std::string> ReadStringArrayReply(DBusMessage* msg) {
  DBusMessageIter it;
  if (!dbus_message_iter_init(msg, &it)) return {};
  if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return {};
  DBusMessageIter arr;
  dbus_message_iter_recurse(&it, &arr);
  return ReadStringValuesAt(&arr);
}

std::vector<std::string> ReadObjectPathArrayReply(DBusMessage* msg) {
  DBusMessageIter it;
  if (!dbus_message_iter_init(msg, &it)) return {};
  if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return {};
  DBusMessageIter arr;
  dbus_message_iter_recurse(&it, &arr);
  return ReadStringValuesAt(&arr);
}

ManagedObjects ReadManagedObjects(DBusMessage* reply) {
  ManagedObjects out;
  DBusMessageIter it;
  if (!dbus_message_iter_init(reply, &it) ||
      dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) {
    return out;
  }
  DBusMessageIter outer;
  dbus_message_iter_recurse(&it, &outer);
  while (dbus_message_iter_get_arg_type(&outer) != DBUS_TYPE_INVALID) {
    DBusMessageIter entry = outer;
    if (dbus_message_iter_get_arg_type(&outer) == DBUS_TYPE_DICT_ENTRY) {
      dbus_message_iter_recurse(&outer, &entry);
    }
    const char* path = nullptr;
    if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_OBJECT_PATH) {
      dbus_message_iter_get_basic(&entry, &path);
    }
    DBusMessageIter value = entry;
    if (!dbus_message_iter_next(&value) ||
        dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_INVALID) {
      if (!dbus_message_iter_next(&outer)) break;
      continue;
    }
    PropertyValue ifaces = ReadPropertyValue(&value);
    for (const auto& [iface_name, iface_value] : ifaces.props) {
      if (path != nullptr) out[path][iface_name] = iface_value.props;
    }
    if (!dbus_message_iter_next(&outer)) break;
  }
  return out;
}

std::string ReadStringArg(DBusMessage* msg) {
  DBusMessageIter it;
  if (!dbus_message_iter_init(msg, &it)) return "";
  const char* s = nullptr;
  int t = dbus_message_iter_get_arg_type(&it);
  if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
    dbus_message_iter_get_basic(&it, &s);
  }
  return s ? s : "";
}

std::string ParseObjectPathArg(DBusMessage* msg, int index) {
  DBusMessageIter it;
  if (!dbus_message_iter_init(msg, &it)) return "";
  for (int i = 0; i <= index; ++i) {
    int t = dbus_message_iter_get_arg_type(&it);
    if (t == DBUS_TYPE_INVALID) return "";
    if (i == index) {
      const char* v = nullptr;
      if (t == DBUS_TYPE_OBJECT_PATH || t == DBUS_TYPE_STRING) {
        dbus_message_iter_get_basic(&it, &v);
      }
      return v ? v : "";
    }
    dbus_message_iter_next(&it);
  }
  return "";
}

void AppendMockArgs(DBusMessage* msg, const std::vector<MockArg>& args) {
  DBusMessageIter it;
  dbus_message_iter_init_append(msg, &it);
  for (const MockArg& arg : args) {
    switch (arg.type) {
      case 'o':
      case 's': {
        // Empty object paths are not marshalable; skip them (the value is
        // typically an ignored optional parameter in mock invocations).
        if (arg.type == 'o' && arg.text.empty()) break;
        const char* v = arg.text.c_str();
        dbus_message_iter_append_basic(&it, arg.type == 'o' ? DBUS_TYPE_OBJECT_PATH : DBUS_TYPE_STRING,
                                       &v);
        break;
      }
      case 'u': {
        dbus_uint32_t v = static_cast<dbus_uint32_t>(std::stoul(arg.text));
        dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &v);
        break;
      }
      case 'i': {
        dbus_int32_t v = static_cast<dbus_int32_t>(std::stol(arg.text));
        dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &v);
        break;
      }
      case 't': {
        dbus_uint64_t v = static_cast<dbus_uint64_t>(std::stoull(arg.text));
        dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT64, &v);
        break;
      }
      case 'd': {
        double v = std::stod(arg.text);
        dbus_message_iter_append_basic(&it, DBUS_TYPE_DOUBLE, &v);
        break;
      }
      case 'b': {
        dbus_bool_t v = (!arg.text.empty() && arg.text != "0") ? TRUE : FALSE;
        dbus_message_iter_append_basic(&it, DBUS_TYPE_BOOLEAN, &v);
        break;
      }
      case 'y': {
        unsigned char v = static_cast<unsigned char>(std::stoul(arg.text));
        dbus_message_iter_append_basic(&it, DBUS_TYPE_BYTE, &v);
        break;
      }
      default:
        break;
    }
  }
}

RealFdoServer::RealFdoServer(DBusConnection* conn) : conn_(conn) {}

void RealFdoServer::Export(const std::string& object_path, DBusInterfaceBase* iface) {
  auto& v = exports_[object_path];
  if (v.empty()) {
    DBusObjectPathVTable vtable = {};
    vtable.message_function = StaticOnObjectMessage;
    dbus_connection_register_object_path(conn_, object_path.c_str(), &vtable, this);
  }
  v.push_back(iface);
}

ManagedObjects RealFdoServer::GetManagedObjects() {
  ManagedObjects out;
  for (const auto& [path, ifaces] : exports_) {
    for (DBusInterfaceBase* iface : ifaces) {
      std::map<std::string, PropertyValue> props = iface->GetProperties();
      if (!props.empty()) out[path][iface->InterfaceName()] = std::move(props);
    }
  }
  return out;
}

std::map<std::string, PropertyValue> RealFdoServer::GetProperties(const std::string& path,
                                                                   const std::string& iface_name) {
  for (DBusInterfaceBase* iface : exports_[path]) {
    if (iface->InterfaceName() == iface_name) return iface->GetProperties();
  }
  return {};
}

DBusHandlerResult RealFdoServer::OnObjectMessage(DBusConnection* conn, DBusMessage* msg) {
  const char* path = dbus_message_get_path(msg);
  const char* iface = dbus_message_get_interface(msg);
  const char* member = dbus_message_get_member(msg);
  if (iface != nullptr && strcmp(iface, "org.freedesktop.DBus.Properties") == 0) {
    const char* props_iface = nullptr;
    const char* prop_name = nullptr;
    DBusMessageIter it;
    if (dbus_message_iter_init(msg, &it)) {
      if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
        dbus_message_iter_get_basic(&it, &props_iface);
      }
      if (dbus_message_iter_next(&it) &&
          dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
        dbus_message_iter_get_basic(&it, &prop_name);
      }
    }
    if (member != nullptr && strcmp(member, "Get") == 0 && props_iface != nullptr &&
        prop_name != nullptr) {
      std::map<std::string, PropertyValue> props = GetProperties(path ? path : "", props_iface);
      auto prop_it = props.find(prop_name);
      DBusMessage* reply;
      if (prop_it == props.end()) {
        reply = dbus_message_new_error(msg, "org.freedesktop.DBus.Error.InvalidArgs",
                                        "Unknown property");
      } else {
        reply = dbus_message_new_method_return(msg);
        DBusMessageIter ri;
        dbus_message_iter_init_append(reply, &ri);
        AppendVariant(&ri, prop_it->second);
      }
      dbus_connection_send(conn, reply, nullptr);
      dbus_message_unref(reply);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member != nullptr && strcmp(member, "GetAll") == 0 && props_iface != nullptr) {
      std::map<std::string, PropertyValue> props = GetProperties(path ? path : "", props_iface);
      DBusMessage* reply = dbus_message_new_method_return(msg);
      DBusMessageIter ri;
      dbus_message_iter_init_append(reply, &ri);
      AppendPropertiesArray(&ri, props);
      dbus_connection_send(conn, reply, nullptr);
      dbus_message_unref(reply);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
  }
  if (member != nullptr) {
    for (DBusInterfaceBase* iface_ptr : exports_[path ? path : ""]) {
      DBusMessage* reply = iface_ptr->HandleMethod(member, msg);
      if (reply != nullptr) {
        dbus_connection_send(conn, reply, nullptr);
        dbus_message_unref(reply);
        return DBUS_HANDLER_RESULT_HANDLED;
      }
    }
  }
  DBusMessage* reply = dbus_message_new_error(msg, "org.freedesktop.DBus.Error.UnknownObject",
                                              "No handler for object path");
  dbus_connection_send(conn, reply, nullptr);
  dbus_message_unref(reply);
  return DBUS_HANDLER_RESULT_HANDLED;
}

DBusHandlerResult RealFdoServer::StaticOnObjectMessage(DBusConnection* conn, DBusMessage* msg,
                                                        void* user_data) {
  RealFdoServer* server = static_cast<RealFdoServer*>(user_data);
  return server->OnObjectMessage(conn, msg);
}

void MockFdoServer::Export(const std::string& object_path, DBusInterfaceBase* iface) {
  exports_[object_path].push_back(iface);
}

ManagedObjects MockFdoServer::GetManagedObjects() {
  ManagedObjects out;
  for (const auto& [path, ifaces] : exports_) {
    for (DBusInterfaceBase* iface : ifaces) {
      std::map<std::string, PropertyValue> props = iface->GetProperties();
      if (!props.empty()) out[path][iface->InterfaceName()] = std::move(props);
    }
  }
  return out;
}

std::map<std::string, PropertyValue> MockFdoServer::GetProperties(const std::string& path,
                                                                   const std::string& iface_name) {
  for (DBusInterfaceBase* iface : exports_[path]) {
    if (iface->InterfaceName() == iface_name) return iface->GetProperties();
  }
  return {};
}

DBusMessage* MockFdoServer::Invoke(const std::string& path, const std::string& iface_name,
                                   const std::string& member, const std::vector<MockArg>& args) {
  DBusInterfaceBase* target = nullptr;
  for (DBusInterfaceBase* iface : exports_[path]) {
    if (iface->InterfaceName() == iface_name) {
      target = iface;
      break;
    }
  }
  if (target == nullptr) return nullptr;
  DBusMessage* request =
      dbus_message_new_method_call(nullptr, path.c_str(), iface_name.c_str(), member.c_str());
  static dbus_uint32_t next_serial = 1;
  dbus_message_set_serial(request, next_serial++);
  AppendMockArgs(request, args);
  DBusMessage* reply = target->HandleMethod(member.c_str(), request);
  dbus_message_unref(request);
  return reply;
}

}  // namespace cros_fdo
