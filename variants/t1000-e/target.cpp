#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include "t1000e_sensors.h"
#include "target.h"
#include <helpers/sensors/MicroNMEALocationProvider.h>

// ---- QMA6100P minimal driver ------------------------------------------------
#define QMA6100P_ADDR     0x12
#define QMA6100P_REG_ID   0x00
#define QMA6100P_REG_XOUT 0x01   // 6 bytes: XL, XH, YL, YH, ZL, ZH
#define QMA6100P_REG_RANGE 0x0F
#define QMA6100P_REG_BW   0x10
#define QMA6100P_REG_PM   0x11
#define QMA6100P_REG_RST  0x36

static void qma_write(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(QMA6100P_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

static uint8_t qma_read(uint8_t reg) {
  Wire.beginTransmission(QMA6100P_ADDR);
  Wire.write(reg);
  Wire.endTransmission(false);
  Wire.requestFrom((uint8_t)QMA6100P_ADDR, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0xFF;
}

static bool qma_read_xyz(int16_t &x, int16_t &y, int16_t &z) {
  Wire.beginTransmission(QMA6100P_ADDR);
  Wire.write(QMA6100P_REG_XOUT);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)QMA6100P_ADDR, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  // 14-bit signed: data in bits[15:2] of the 16-bit word
  x = (int16_t)((b[1] << 8) | b[0]) >> 2;
  y = (int16_t)((b[3] << 8) | b[2]) >> 2;
  z = (int16_t)((b[5] << 8) | b[4]) >> 2;
  return true;
}
// -----------------------------------------------------------------------------

T1000eBoard board;

RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, SPI);

WRAPPER_CLASS radio_driver(radio, board);

VolatileRTCClock rtc_clock;
MicroNMEALocationProvider nmea = MicroNMEALocationProvider(Serial1, &rtc_clock);
T1000SensorManager sensors = T1000SensorManager(nmea);

#ifdef DISPLAY_CLASS
  NullDisplayDriver display;
#endif

#ifndef LORA_CR
  #define LORA_CR      5
#endif

#ifdef RF_SWITCH_TABLE
static const uint32_t rfswitch_dios[Module::RFSWITCH_MAX_PINS] = {
  RADIOLIB_LR11X0_DIO5,
  RADIOLIB_LR11X0_DIO6,
  RADIOLIB_LR11X0_DIO7,
  RADIOLIB_LR11X0_DIO8, 
  RADIOLIB_NC
};

static const Module::RfSwitchMode_t rfswitch_table[] = {
  // mode                 DIO5  DIO6  DIO7  DIO8
  { LR11x0::MODE_STBY,   {LOW,  LOW,  LOW,  LOW  }},  
  { LR11x0::MODE_RX,     {HIGH, LOW,  LOW,  HIGH }},
  { LR11x0::MODE_TX,     {HIGH, HIGH, LOW,  HIGH }},
  { LR11x0::MODE_TX_HP,  {LOW,  HIGH, LOW,  HIGH }},
  { LR11x0::MODE_TX_HF,  {LOW,  LOW,  LOW,  LOW  }}, 
  { LR11x0::MODE_GNSS,   {LOW,  LOW,  HIGH, LOW  }},
  { LR11x0::MODE_WIFI,   {LOW,  LOW,  LOW,  LOW  }},  
  END_OF_MODE_TABLE,
};
#endif

bool radio_init() {
  //rtc_clock.begin(Wire);
  
#ifdef LR11X0_DIO3_TCXO_VOLTAGE
  float tcxo = LR11X0_DIO3_TCXO_VOLTAGE;
#else
  float tcxo = 1.6f;
#endif

  SPI.setPins(P_LORA_MISO, P_LORA_SCLK, P_LORA_MOSI);
  SPI.begin();
  int status = radio.begin(LORA_FREQ, LORA_BW, LORA_SF, LORA_CR, RADIOLIB_LR11X0_LORA_SYNC_WORD_PRIVATE, LORA_TX_POWER, 16, tcxo);
  if (status != RADIOLIB_ERR_NONE) {
    Serial.print("ERROR: radio init failed: ");
    Serial.println(status);
    return false;  // fail
  }
  
  radio.setCRC(2);
  radio.explicitHeader();

#ifdef RF_SWITCH_TABLE
  radio.setRfSwitchTable(rfswitch_dios, rfswitch_table);
#endif
#ifdef RX_BOOSTED_GAIN
  radio.setRxBoostedGainMode(RX_BOOSTED_GAIN);
#endif

  return true;  // success
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng);  // create new random identity
}

void T1000SensorManager::start_gps() {
  gps_active = true;
  //_nmea->begin();
  // this init sequence should be better 
  // comes from seeed examples and deals with all gps pins
  pinMode(GPS_EN, OUTPUT);
  digitalWrite(GPS_EN, HIGH);
  delay(10);
  pinMode(GPS_VRTC_EN, OUTPUT);
  digitalWrite(GPS_VRTC_EN, HIGH);
  delay(10);
       
  pinMode(GPS_RESET, OUTPUT);
  digitalWrite(GPS_RESET, HIGH);
  delay(10);
  digitalWrite(GPS_RESET, LOW);
       
  pinMode(GPS_SLEEP_INT, OUTPUT);
  digitalWrite(GPS_SLEEP_INT, HIGH);
  pinMode(GPS_RTC_INT, OUTPUT);
  digitalWrite(GPS_RTC_INT, LOW);
  pinMode(GPS_RESETB, INPUT_PULLUP);
}

void T1000SensorManager::sleep_gps() {
  gps_active = false;
  digitalWrite(GPS_VRTC_EN, HIGH);
  digitalWrite(GPS_EN, LOW);
  digitalWrite(GPS_RESET, HIGH);
  digitalWrite(GPS_SLEEP_INT, HIGH);
  digitalWrite(GPS_RTC_INT, LOW);
  pinMode(GPS_RESETB, OUTPUT);
  digitalWrite(GPS_RESETB, LOW);
  //_nmea->stop();
}

void T1000SensorManager::stop_gps() {
  gps_active = false;
  digitalWrite(GPS_VRTC_EN, LOW);
  digitalWrite(GPS_EN, LOW);
  digitalWrite(GPS_RESET, HIGH);
  digitalWrite(GPS_SLEEP_INT, HIGH);
  digitalWrite(GPS_RTC_INT, LOW);
  pinMode(GPS_RESETB, OUTPUT);
  digitalWrite(GPS_RESETB, LOW);
  //_nmea->stop();
}


bool T1000SensorManager::begin() {
  // init GPS
  Serial1.begin(115200);

#ifdef HAS_QMA6100P
  // Power on accelerometer rail
  pinMode(PIN_3V3_ACC_EN, OUTPUT);
  digitalWrite(PIN_3V3_ACC_EN, HIGH);
  delay(20);

  uint8_t id = qma_read(QMA6100P_REG_ID);
  if (id == 0x90 || id == 0x91) {
    // Soft reset
    qma_write(QMA6100P_REG_RST, 0xB6);
    delay(5);
    qma_write(QMA6100P_REG_RST, 0x00);
    delay(20);
    qma_write(QMA6100P_REG_RANGE, 0x01);  // ±2g — most sensitive for motion
    qma_write(QMA6100P_REG_BW,   0x09);  // ODR 100 Hz
    qma_write(QMA6100P_REG_PM,   0x80);  // normal active mode
    delay(10);
    accel_ok = true;
  }
#endif

  return true;
}

bool T1000SensorManager::querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) {
  if (requester_permissions & TELEM_PERM_LOCATION) {   // does requester have permission?
    telemetry.addGPS(TELEM_CHANNEL_SELF, node_lat, node_lon, node_altitude);
  }
  if (requester_permissions & TELEM_PERM_ENVIRONMENT) {
    // Firmware reports light as a 0-100 % scale, but expose it via Luminosity so app labels it "Luminosity".
    telemetry.addLuminosity(TELEM_CHANNEL_SELF, t1000e_get_light());
    telemetry.addTemperature(TELEM_CHANNEL_SELF, t1000e_get_temperature());
  }
  return true;
}

void T1000SensorManager::loop() {
  static long next_gps_update = 0;

  _nmea->loop();

  if (millis() > next_gps_update) {
    if (gps_active && _nmea->isValid()) {
      node_lat = ((double)_nmea->getLatitude())/1000000.;
      node_lon = ((double)_nmea->getLongitude())/1000000.;
      node_altitude = ((double)_nmea->getAltitude()) / 1000.0;
    }
    next_gps_update = millis() + 1000;
  }

#ifdef HAS_QMA6100P
  poll_accel();
#endif
}

#ifdef HAS_QMA6100P

// At +/-2g over 14 bits, 1g = 4096 counts.
#define ACCEL_THRESHOLD       410     // ~0.1g deviation from the resting magnitude
#define ACCEL_POLL_MILLIS     250
#define ACCEL_CONFIRM_SAMPLES 2       // consecutive hits needed, rejects single glitches
#define ACCEL_REF_DIVISOR     32      // reference tracks at 1/32 per sample (~8s settle)

// Motion is inferred from the *magnitude* of the acceleration vector rather than
// per-axis deltas against the immediately preceding sample. Comparing consecutive
// samples only fires on jerk, so it misses sustained movement and is fooled by
// re-orientation; magnitude against a slowly-adapting reference stays triggered
// while the device is genuinely being carried and ignores slow thermal drift.
//
// Note this cannot detect constant-velocity travel -- no accelerometer can. It
// keys off the vibration and jostling that accompany real movement.
void T1000SensorManager::poll_accel() {
  if (!accel_ok) return;
  if ((long)(millis() - _next_accel_poll) < 0) return;   // wrap-safe compare
  _next_accel_poll = millis() + ACCEL_POLL_MILLIS;

  int16_t x, y, z;
  if (!qma_read_xyz(x, y, z)) return;

  // work on the vector magnitude, on the same linear scale as ACCEL_THRESHOLD
  uint32_t mag = (uint32_t) sqrtf((float)x*x + (float)y*y + (float)z*z);

  if (!_accel_ref_valid) {   // first sample after power-up: seed, don't judge
    _accel_ref_mag = mag;
    _accel_ref_valid = true;
    return;
  }

  uint32_t deviation = (mag > _accel_ref_mag) ? (mag - _accel_ref_mag)
                                             : (_accel_ref_mag - mag);
  if (deviation > ACCEL_THRESHOLD) {
    if (_accel_active < ACCEL_CONFIRM_SAMPLES) _accel_active++;
    if (_accel_active >= ACCEL_CONFIRM_SAMPLES) motion_detected = true;
  } else {
    _accel_active = 0;
  }

  // Adapt the reference slowly, and only while at rest -- adapting during motion
  // would chase the moving value and quench the detector after a second or two.
  // Divide rather than shift: a right-shifted negative error never reaches 0 and
  // would walk the reference downwards forever.
  if (_accel_active == 0) {
    int32_t err = (int32_t)mag - (int32_t)_accel_ref_mag;
    _accel_ref_mag = (uint32_t)((int32_t)_accel_ref_mag + err / ACCEL_REF_DIVISOR);
  }
}

#endif

int T1000SensorManager::getNumSettings() const { return 2; }

const char* T1000SensorManager::getSettingName(int i) const {
  if (i == 0) return "gps";
  if (i == 1) return "gps_interval";
  return NULL;
}
const char* T1000SensorManager::getSettingValue(int i) const {
  static char interval_buf[12];
  if (i == 0) return gps_active ? "1" : "0";
  if (i == 1) { sprintf(interval_buf, "%u", gps_interval_secs); return interval_buf; }
  return NULL;
}
bool T1000SensorManager::setSettingValue(const char* name, const char* value) {
  if (strcmp(name, "gps") == 0) {
    if (strcmp(value, "0") == 0) {
      sleep_gps();
    } else {
      start_gps();
    }
    return true;
  }
  if (strcmp(name, "gps_interval") == 0) {
    // MyMesh applies this same clamp when mirroring the value into NodePrefs, which
    // is what actually drives the beacon timer -- keep them identical so the value
    // read back here is the interval really in force.
    uint32_t secs = (uint32_t)atoi(value);
    if (secs > 0) secs = constrain(secs, GPS_INTERVAL_MIN_SECS, GPS_INTERVAL_MAX_SECS);
    gps_interval_secs = secs;
    return true;
  }
  return false;
}
