#pragma once

#include <Arduino.h>
#include <Mesh.h>

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 14

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "23 Oct 2026"
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "v1.18.0-tracker"
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include "NodePrefs.h"

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/TrackerRouteGraph.h>
#include <helpers/TrackerPathHint.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

// largest per-hop hash width the path_len encoding can express: (path_len >> 6) + 1
#define MAX_PATH_HASH_SIZE   4

// Known final hop into the tracker's companion -- the fixed repeater at home, which
// is the one entry of every out_path that does not change as the tracker roams.
// Set it to the leading bytes of that repeater's public key, as hex; only the first
// (path_hash_mode + 1) bytes are used, so supplying 4 bytes covers every mode:
//   -D TRACKER_ANCHOR_HOP_HEX='"3fa2c104"'
// Optional -- when unset the anchor is learned from the first ACKed beacon instead.
// Setting it only closes the gap after a reboot, before anything has been learned.
//#define TRACKER_ANCHOR_HOP_HEX "3fa2c104"

// Public key prefix (first 6 bytes, hex) of the companion that receives the beacons,
// normally the Home Assistant node. Override per build:
//   -D TRACKER_COMPANION_KEY_HEX='"19a80995d232"'
#ifndef TRACKER_COMPANION_KEY_HEX
#define TRACKER_COMPANION_KEY_HEX "19a80995d232"
#endif
#define TRACKER_COMPANION_KEY_LEN 6

// Beacon body. Default is JSON. Define TRACKER_COMPACT_PAYLOAD for a CSV line that is
// less than half the size (and so half the airtime); the receiver must then parse
//   TRK1,<event>,<lat>,<lon>,<alt>,<batt_mv>,<time>,<slot>,<tries>,<queued>
//#define TRACKER_COMPACT_PAYLOAD

// Stationary beacons: with no motion for TRACKER_IDLE_AFTER_SECS and no displacement
// from the last confirmed position, the interval stretches to TRACKER_IDLE_INTERVAL_SECS
// (never shorter than gps_interval). Motion snaps it back at once.
#ifndef TRACKER_IDLE_AFTER_SECS
#define TRACKER_IDLE_AFTER_SECS     600
#endif
#ifndef TRACKER_IDLE_INTERVAL_SECS
#define TRACKER_IDLE_INTERVAL_SECS  1800
#endif

// Positions that could not be delivered are queued (newest wins) and replayed, with
// their original GPS time, once a beacon is ACKed again. 0 disables the queue.
#ifndef TRACKER_BACKLOG_SIZE
#define TRACKER_BACKLOG_SIZE        24
#endif

// Optional: force path_hash_mode at boot (0 = 1-byte hashes, 1 = 2, 2 = 3). Longer
// hashes make the anchor-hop match collision-proof, but every repeater on the route
// has to support them. Left unset, the user's own setting is kept.
//#define TRACKER_PATH_HASH_MODE 1

// Attempts per beacon: up to TRACKER_MAX_DIRECT direct route candidates, then floods.
#define TRACKER_MAX_DIRECT          3
#define TRACKER_MAX_ATTEMPTS        5

// Put the reverse of the chosen route into each direct beacon so the home companion
// can ACK along it instead of its stale stored path. Needs the companion to run this
// firmware with COMPANION_ACCEPT_RETURN_HINTS; a stock companion just ignores the field.
#ifndef TRACKER_RETURN_HINT
#define TRACKER_RETURN_HINT 1
#endif

// Receiving side of the hint: a companion takes a contact's return-path hint as its path
// back to that contact. Harmless for any other contact (only its own route changes).
#ifndef COMPANION_ACCEPT_RETURN_HINTS
#define COMPANION_ACCEPT_RETURN_HINTS 1
#endif

// Where the home companion stands, for the geographic fallback route. Optional: its
// own advert position or the home repeater's is used when known.
//   -D TRACKER_HOME_LAT_E6=52463436 -D TRACKER_HOME_LON_E6=13712564

// With no companion contact known yet (its advert was never heard), beacons fall back to
// a group message on channel 0. That is the public channel on a stock setup; set to 0 to
// hold beacons back until the companion is known.
#ifndef TRACKER_PUBLIC_FALLBACK
#define TRACKER_PUBLIC_FALLBACK 1
#endif

// Tracker debug beacon interval in minutes; 0 disables it. Off by default -- it
// transmits unconditionally (even with no GPS fix) and is only useful for bring-up.
#ifndef TRACKER_DEBUG_BEACON_MINS
#define TRACKER_DEBUG_BEACON_MINS 0
#endif

// bounds for the "gps_interval" setting (a variant's target.h may already define
// these, so that its SensorManager clamps identically to what we store in prefs)
#ifndef GPS_INTERVAL_MIN_SECS
#define GPS_INTERVAL_MIN_SECS 60
#endif
#ifndef GPS_INTERVAL_MAX_SECS
#define GPS_INTERVAL_MAX_SECS 3600
#endif

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

class MyMesh : public BaseChatMesh, public DataStoreHost {
public:
  class Listener {
    public:
      virtual void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) = 0;
      virtual void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) = 0;
      virtual void onQueueSizeChanged(int msgcount) = 0;
      virtual void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) { }
      virtual void onControlDataRecv(const mesh::Packet* pkt) { }
      virtual void onChannelDataRecv(mesh::Packet *pkt, const mesh::GroupChannel &channel, uint16_t data_type,
                                     const uint8_t *data, size_t data_len) { }
      virtual void onACKRecv(uint32_t ack_crc) { }
      virtual uint8_t onUnhandledRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                         uint8_t len, uint8_t *reply) { return 0; /* unknown request type */ }
      virtual bool onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) { return false; /* not handled */ }
      virtual void onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                               const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) { }
      virtual void onRawDataRecv(mesh::Packet *pkt) { }
      virtual ~Listener() { }
  };

  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store);

  void begin();
  void startInterface(BaseSerialInterface &serial);
  void setListener(Listener* listener) { _listener = listener; }

  const char *getNodeName();
  NodePrefs *getNodePrefs();
  uint32_t getBLEPin();
  void setBLEPin(uint32_t active_pin);

  void loop();
  void handleCmdFrame(size_t len);
  bool advert();
  // LED feedback for the tracker build: GPS on with a position, and time of last ACKed beacon
  bool trackerActive() const { return _prefs.gps_enabled && (sensors.node_lat != 0.0 || sensors.node_lon != 0.0); }
  unsigned long trackerLastAckMillis() const { return _tracker_last_ack; }
  // state for a tracker page on boards with a display
  struct TrackerStatus {
    bool companion_known;    // the companion is in the contact list, beacons can be sent
    bool sending;            // a beacon is in flight
    uint8_t attempt, max_attempts;
    uint8_t last_slot;       // route of the last ACKed beacon (TRACKER_SLOT_*), valid if last_tries > 0
    uint8_t last_tries;
    uint8_t queued;          // fixes waiting for coverage
    uint8_t graph_nodes, graph_edges;
    uint32_t next_secs;      // seconds until the next interval beacon, 0 = not armed
  };
  void getTrackerStatus(TrackerStatus& st);
  void enterCLIRescue();

  int  getRecentlyHeard(AdvertPath dest[], int max_num);

protected:
  float getAirtimeBudgetFactor() const override;
  int getInterferenceThreshold() const override;
  bool getCADEnabled() const override;
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis);
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  uint8_t getAutoAddMaxHops() const override;
  void onContactsFull() override;
  void onContactOverwrite(const uint8_t* pub_key) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onDirectTextRecv(ContactInfo& contact, mesh::Packet* pkt, const char *text) override;
  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text, char* reply) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
  void savePrefs() {
    _prefs.node_lat = sensors.node_lat;
    _prefs.node_lon = sensors.node_lon;
    _store->savePrefs(_prefs);
    _prefs.clearDirty();
  }

#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    sensors.setSettingValue("gps", _prefs.gps_enabled ? "1" : "0");
    if (_prefs.gps_interval > 0) {
      char interval_str[12];  // Max: 24 hours = 86400 seconds (5 digits + null)
      sprintf(interval_str, "%u", _prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval_str);
    }
  }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;

private:
  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  void writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
  bool handleCommand(const char* text, uint32_t sender_timestamp, char* reply);
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  // helpers, short-cuts
  void saveChannels() { _store->saveChannels(this); }
  void saveContacts();
  ContactInfo* findHomeCompanion();  // Find home assistant companion for tracker
  void buildTrackerJson(char* buf, size_t buf_len, const char* event, bool debug_info);
  void sendTrackerBeacon(const char* event, bool debug_info, bool backlog = false);
  bool trackerStationary() const;
  uint32_t trackerIntervalSecs() const;
  void serviceTrackerSend();
  bool checkTrackerAck(const uint8_t* data);
  void trackerGiveUp();
  void restoreBasePath(ContactInfo& companion);
  void queueBacklog(double lat, double lon, float alt, uint16_t batt, uint32_t time);
  void serviceTrackerBacklog();
  bool companionKeyOk() const { return _companion_key_ok; }
  void parseCompanionKey();
  double metresFromLastAck() const;
  void seedAnchorHop();
  void learnAnchorHop(const ContactInfo& companion);
  bool reverseAdvertPath(const uint8_t* key_prefix, uint8_t key_len, uint8_t* dest, uint8_t& dest_len);
  void buildAdvertCandidate();
  void dedupeAdvertCandidate();
  void buildTrackerCandidates(bool far);
  void addTrackerCandidate(const uint8_t* path, uint8_t len, uint8_t slot);
  uint8_t applyTrackerPathCandidate(ContactInfo& companion, uint8_t attempt);
  bool trackerHomePosition(int32_t& lat_e6, int32_t& lon_e6) const;
  void trackerRouteSummary(char* buf, size_t buf_len) const;

  DataStore* _store;
  NodePrefs _prefs;
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ
  BaseSerialInterface *_serial;
  Listener* _listener;

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
  bool _cli_rescue;
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)
  char cli_command[80];
  char reply_buf[166];
  uint8_t app_target_ver;
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;
  unsigned long _next_tracker_beacon;
  unsigned long _last_motion_beacon;
  unsigned long _debug_beacon_timer;

  // autonomous tracker beacon send: ACK-tracked retries with path repair,
  // modeled on the SensorMesh alert queue. JSON is rebuilt per attempt so
  // retries carry current coordinates, not the position at queue time.
  struct TrackerSend {
    char event[12];
    uint32_t timestamp;
    uint32_t expected_acks[TRACKER_MAX_ATTEMPTS];
    unsigned long send_expiry;
    uint8_t attempt;       // next attempt to send, 0xFF = idle
    uint8_t max_attempts;
    uint8_t num_direct;    // leading attempts that use a direct path candidate
    uint8_t slot_of[TRACKER_MAX_ATTEMPTS];   // which route each attempt used (TRACKER_SLOT_*)
    bool debug_info;
    bool is_backlog;       // replaying a queued fix rather than the live position
    uint8_t outage_reported;   // _outage_fails this send carries, cleared once ACKed
  };
  TrackerSend _tracker_send;
  double _last_beacon_lat, _last_beacon_lon;   // position of last ACKed beacon
  double _sent_beacon_lat, _sent_beacon_lon;   // position of the send now in flight
  unsigned long _next_distance_check;

  // companion the beacons go to (see TRACKER_COMPANION_KEY_HEX)
  uint8_t _companion_key[TRACKER_COMPANION_KEY_LEN];
  bool _companion_key_ok;

  // outcome of the last ACKed beacon, reported in the next one so the field data shows
  // which route actually works (TRACKER_SLOT_*)
  uint8_t _last_slot, _last_tries;
  unsigned long _tracker_last_ack = 0;   // millis() of the last ACKed beacon, 0 = none yet
  unsigned long _last_motion_ms;

  // fixes that could not be delivered, oldest first in a ring
  struct TrackerFix {
    int32_t lat_e6, lon_e6;
    int16_t alt;
    uint16_t batt_mv;
    uint32_t time;
  };
#if TRACKER_BACKLOG_SIZE > 0
  TrackerFix _backlog[TRACKER_BACKLOG_SIZE];
#else
  TrackerFix _backlog[1];
#endif
  uint8_t _backlog_head, _backlog_count;
  TrackerFix _backlog_fix;           // the entry currently being replayed
  unsigned long _backlog_next;       // earliest time to start the next replay
  bool _backlog_blocked;             // a replay failed: wait for a live ACK first

  // The final hop into the companion is a fixed repeater (roof antenna), so it is
  // the one element of every out_path that survives us moving. Cached so a lost
  // path can be retried as a known one-hop route instead of going straight to flood.
  uint8_t _anchor_hop[MAX_PATH_HASH_SIZE];
  uint8_t _anchor_hop_size;    // bytes per hash entry, 0 = not known yet
  // out_path as stored before we started substituting candidates into it
  uint8_t _base_path[MAX_PATH_SIZE];
  uint8_t _base_path_len;
  // route derived from a recently heard advert, reversed into our sending direction
  uint8_t _advert_path[MAX_PATH_SIZE];
  uint8_t _advert_path_len;

  // links overheard in adverts, for routing home from wherever we are
  TrackerRouteGraph _route_graph;
  // direct routes to try for the beacon in flight, in order; a flood follows them
  struct TrackerCandidate {
    uint8_t path[MAX_PATH_SIZE];
    uint8_t len;
    uint8_t slot;          // TRACKER_SLOT_*
  };
  TrackerCandidate _cand[TRACKER_MAX_DIRECT];
  uint8_t _num_cand;
  // reverse of the route the current attempt uses, sent along so the companion's ACK
  // takes it back (see helpers/TrackerPathHint.h); empty for floods
  char _return_hint[TRACKER_HINT_MAX_TEXT + 1];
  // what the live beacons that got no ACK at all had to work with; reported by the next
  // one that gets through, so field data tells missing coverage from bad routing
  uint8_t _outage_fails;       // beacons given up since the last report
  uint8_t _outage_max_nb;      // most fresh neighbours heard at a give-up
  uint8_t _outage_max_direct;  // most direct candidates available at a give-up

  TransportKey send_scope;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
  Frame offline_queue[OFFLINE_QUEUE_SIZE];

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    ContactInfo* contact;
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  #define ADVERT_PATH_TABLE_SIZE   16
  AdvertPath advert_paths[ADVERT_PATH_TABLE_SIZE]; // circular table
};

extern MyMesh the_mesh;
