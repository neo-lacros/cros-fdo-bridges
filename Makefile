CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
PKG_CONFIG ?= pkg-config
DBUS_CFLAGS := $(shell $(PKG_CONFIG) --cflags dbus-1)
DBUS_LIBS := $(shell $(PKG_CONFIG) --libs dbus-1)
COMMON_OBJS := cros_fdo_common.o cros_fdo_disks.o cros_fdo_power.o cros_fdo_shill.o

all: cros-fdo-bridge-disks cros-fdo-bridge-power cros-fdo-bridge-shill

cros-fdo-bridge-disks: cros-fdo-bridge-disks.cc $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) $(DBUS_CFLAGS) -o $@ $< $(COMMON_OBJS) $(DBUS_LIBS)

cros-fdo-bridge-power: cros-fdo-bridge-power.cc $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) $(DBUS_CFLAGS) -o $@ $< $(COMMON_OBJS) $(DBUS_LIBS)

cros-fdo-bridge-shill: cros-fdo-bridge-shill.cc $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) $(DBUS_CFLAGS) -o $@ $< $(COMMON_OBJS) $(DBUS_LIBS)

%.o: %.cc
	$(CXX) $(CXXFLAGS) $(DBUS_CFLAGS) -c -o $@ $<

check: all
	./cros-fdo-bridge-disks --self-test
	./cros-fdo-bridge-power --self-test
	./cros-fdo-bridge-shill --self-test

clean:
	rm -f cros_fdo_common.o cros_fdo_disks.o cros_fdo_power.o cros_fdo_shill.o cros-fdo-bridge-disks cros-fdo-bridge-power cros-fdo-bridge-shill

.PHONY: all check clean
