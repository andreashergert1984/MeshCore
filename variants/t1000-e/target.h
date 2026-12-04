#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/radiolib/RadioLibWrappers.h>
#include "T1000eBoard.h"
#include <helpers/radiolib/CustomLR1110Wrapper.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/LocationProvider.h>
#ifdef DISPLAY_CLASS
  #include "NullDisplayDriver.h"
  #include <UITask.h>
#endif

// bounds for the "gps_interval" setting; shared with MyMesh so the value stored in
// NodePrefs and the value reported back by the sensor manager cannot diverge
#define GPS_INTERVAL_MIN_SECS   60
#define GPS_INTERVAL_MAX_SECS   3600

class AirohaGpsDriver;

class T1000SensorManager: public SensorManager {
  uint32_t gps_interval_secs = 0;
  bool accel_ok = false;
  bool motion_detected = false;
  LocationProvider * _nmea;
  AirohaGpsDriver* _gps_driver;

  // accelerometer motion detector state
  unsigned long _next_accel_poll = 0;
  uint32_t _accel_ref_mag = 0;      // slow-moving reference magnitude
  uint8_t _accel_active = 0;        // consecutive samples above threshold
  bool _accel_ref_valid = false;

  void start_gps();
  void stop_gps();
  void poll_accel();
public:
  T1000SensorManager(LocationProvider &nmea, AirohaGpsDriver& gps_driver)
    : _nmea(&nmea), _gps_driver(&gps_driver) { }
  bool begin() override;
  bool querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) override;
  void loop() override;
  int getNumSettings() const override;
  const char* getSettingName(int i) const override;
  const char* getSettingValue(int i) const override;
  bool setSettingValue(const char* name, const char* value) override;
  LocationProvider* getLocationProvider() { return _nmea; }
  bool hasMotion() const override { return motion_detected; }
  void clearMotion() override { motion_detected = false; }
};

#ifdef DISPLAY_CLASS
  extern NullDisplayDriver display;
  extern UITask ui_task;
#endif

extern T1000eBoard board;
extern WRAPPER_CLASS radio_driver;
extern VolatileRTCClock rtc_clock;
extern T1000SensorManager sensors;

bool radio_init();
mesh::LocalIdentity radio_new_identity();
