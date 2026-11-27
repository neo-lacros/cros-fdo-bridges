// UPower bridge: CroS power connection (client) and the FreeDesktop-side
// org.freedesktop.UPower.* export, plus PowerBridge.
#ifndef CROS_FDO_POWER_H_
#define CROS_FDO_POWER_H_

#include <dbus/dbus.h>

#include <map>
#include <string>

#include "cros_fdo_common.h"

namespace cros_fdo {

struct CroSPowerSupplyProperties {
  double battery_level_percent = 0.0;
  bool on_ac = false;
  bool has_battery = false;
  static CroSPowerSupplyProperties FromProperties(
      const std::map<std::string, PropertyValue>& props);
};

class CroSPowerConnection {
 public:
  virtual ~CroSPowerConnection() = default;
  virtual CroSPowerSupplyProperties GetPowerSupplyProperties() = 0;
  virtual void RequestSuspend() = 0;
  virtual double GetBacklightBrightnessPercent() = 0;
  virtual void SetBacklightBrightness(double brightness_percent) = 0;
};

class RealCroSPowerConnection : public CroSPowerConnection {
 public:
  explicit RealCroSPowerConnection(DBusConnection* conn);
  CroSPowerSupplyProperties GetPowerSupplyProperties() override;
  void RequestSuspend() override;
  double GetBacklightBrightnessPercent() override;
  void SetBacklightBrightness(double brightness_percent) override;

 private:
  DBusConnection* conn_;
};

class MockCroSPowerConnection : public CroSPowerConnection {
 public:
  CroSPowerSupplyProperties GetPowerSupplyProperties() override { return props; }
  void RequestSuspend() override { ++suspend_calls; }
  double GetBacklightBrightnessPercent() override { return backlight_percent; }
  void SetBacklightBrightness(double brightness_percent) override {
    backlight_percent = brightness_percent;
  }

  CroSPowerSupplyProperties props;
  double backlight_percent = 0.0;
  int suspend_calls = 0;
};

class PowerBridge;

class UPowerDaemonIface : public DBusInterfaceBase {
 public:
  explicit UPowerDaemonIface(PowerBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.UPower.Daemon"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;

 private:
  PowerBridge* bridge_;
};

class UPowerDeviceIface : public DBusInterfaceBase {
 public:
  explicit UPowerDeviceIface(PowerBridge* bridge);
  const char* InterfaceName() const override { return "org.freedesktop.UPower.Device"; }
  DBusMessage* HandleMethod(const char* member, DBusMessage* request) override;
  std::map<std::string, PropertyValue> GetProperties() override;

 private:
  PowerBridge* bridge_;
};

class PowerBridge {
 public:
  PowerBridge(CroSPowerConnection* cros, FdoServer* fdo);
  void Start();
  uint32_t DisplayDeviceState() const;
  std::string CriticalAction() const;
  CroSPowerConnection* croS() const { return cros_; }
  static int SelfTest();
  static int Run(bool use_session);

 private:
  CroSPowerConnection* cros_;
  FdoServer* fdo_;
  UPowerDaemonIface daemon_;
  UPowerDeviceIface display_device_;
};

}  // namespace cros_fdo

#endif  // CROS_FDO_POWER_H_
