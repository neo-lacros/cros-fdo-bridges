#include <string>

#include "cros_fdo_shill.h"

int main(int argc, char** argv) {
  bool self_test = false;
  bool use_session = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--self-test" || arg == "--selftest") {
      self_test = true;
    } else if (arg == "--session") {
      use_session = true;
    } else if (arg == "--system") {
      use_session = false;
    }
  }
  if (self_test) return cros_fdo::ShillBridge::SelfTest();
  return cros_fdo::ShillBridge::Run(use_session);
}
