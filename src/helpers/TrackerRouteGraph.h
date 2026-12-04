#pragma once

#include <stdint.h>
#include <stddef.h>

// Link graph a roaming tracker builds from the adverts it overhears, used to pick a
// source route towards its home repeater.
//
// Every flood advert arrives with the path it travelled: originator, then each
// forwarder in turn, and the last forwarder is a node we heard ourselves. Each pair of
// consecutive entries is a radio link that demonstrably worked a moment ago, so the
// adverts together describe a map of real links -- not only towards the originator,
// but between any two repeaters on the way. A shortest path over that map from our
// current neighbours to the home repeater is a route that is far more likely to work
// than one guessed from geography alone.
//
// Geography is only used where the map has no answer: if the home repeater is not
// reachable over known links, the reachable repeater nearest home is taken and the
// home repeater appended, but only when that last link is short enough to be plausible.
//
// Nodes are identified by their path hash (1..3 bytes, as in packet paths), so with
// 1-byte hashes two repeaters can collide. A wrong route just fails to ACK and the
// sender moves on to the next candidate.
//
// Pure logic, no radio or clock access: the caller passes times and positions in.

#ifndef TRG_MAX_NODES
  #define TRG_MAX_NODES   128   // 48 was always full in Berlin (Nov 2026 field data)
#endif
#ifndef TRG_MAX_EDGES
  #define TRG_MAX_EDGES   256
#endif
static_assert(TRG_MAX_NODES <= 255, "edge node indexes are uint8_t");
#define TRG_MAX_HASH      3
#define TRG_MAX_HOPS      8
#define TRG_NO_ROUTE      0xFF

// repeater-to-repeater links are infrastructure and change slowly
#ifndef TRG_EDGE_MAX_AGE_SECS
  #define TRG_EDGE_MAX_AGE_SECS   (48UL * 60UL * 60UL)
#endif
// a node we heard directly only counts as a neighbour while it is recent and we
// have not moved far from where we heard it
#ifndef TRG_NEIGHBOUR_MAX_AGE_SECS
  #define TRG_NEIGHBOUR_MAX_AGE_SECS   (2UL * 60UL * 60UL)
#endif
#ifndef TRG_NEIGHBOUR_MAX_MOVE_M
  #define TRG_NEIGHBOUR_MAX_MOVE_M     1500.0
#endif
// longest guessed last link from a reachable repeater to the home repeater
#ifndef TRG_GEO_LINK_MAX_M
  #define TRG_GEO_LINK_MAX_M           5000.0
#endif

class TrackerRouteGraph {
public:
  struct Node {
    uint8_t  hash[TRG_MAX_HASH];
    uint8_t  hash_size;       // 0 = free slot
    int32_t  lat_e6, lon_e6;  // 0/0 = position unknown
    uint32_t last_seen;       // any mention, for eviction
    uint32_t nb_time;         // when heard directly by us, 0 = never
    int32_t  nb_lat_e6, nb_lon_e6;   // where we were at that moment
  };
  struct Edge {
    uint8_t  a, b;            // node indexes, a < b
    uint32_t last_seen;       // 0 = free slot
  };

  TrackerRouteGraph() { clear(); }
  void clear();

  // Feed one received advert.
  //   origin_key   the advertiser's public key (its first hash_size bytes are its path hash)
  //   origin_relay whether the advertiser forwards packets (repeater / room server)
  //   path_len     encoded packet path length (hop count in bits 0..5, hash size - 1 in 6..7)
  //   path         forwarders in traversal order, first after the originator first
  //   my_lat/lon   our position when we heard it, 0/0 if unknown
  void addAdvert(const uint8_t* origin_key, bool origin_relay, int32_t origin_lat_e6, int32_t origin_lon_e6,
                 uint8_t path_len, const uint8_t* path, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6);

  // Shortest known route from us to `target` (a path hash of target_size bytes), including
  // the target itself as the last hop. Writes the hashes to out_path and returns the encoded
  // path length, or TRG_NO_ROUTE.
  uint8_t findRoute(const uint8_t* target, uint8_t target_size, uint32_t now,
                    int32_t my_lat_e6, int32_t my_lon_e6, uint8_t* out_path) const;

  // Fallback when findRoute() has nothing: route to the reachable repeater nearest home,
  // then the target appended as a guessed final link. home_lat/lon is where the target
  // stands. Returns TRG_NO_ROUTE unless that guessed link is under TRG_GEO_LINK_MAX_M and
  // the chosen repeater is closer to home than we are.
  uint8_t findGeoRoute(const uint8_t* target, uint8_t target_size, int32_t home_lat_e6, int32_t home_lon_e6,
                       uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6, uint8_t* out_path) const;

  // position of a node, if any advert told us; false otherwise
  bool nodePosition(const uint8_t* hash, uint8_t hash_size, int32_t& lat_e6, int32_t& lon_e6) const;

  // repeaters that currently count as heard directly by us (any hash size)
  int numNeighbours(uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6) const;

  int numNodes() const;
  int numEdges() const;

  static double metres(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6);

private:
  Node _nodes[TRG_MAX_NODES];
  Edge _edges[TRG_MAX_EDGES];

  int findNode(const uint8_t* hash, uint8_t hash_size) const;
  int touchNode(const uint8_t* hash, uint8_t hash_size, uint32_t now);
  void touchEdge(int a, int b, uint32_t now);
  void dropNode(int idx);
  bool isNeighbour(const Node& n, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6) const;

  // Dijkstra from us over nodes of one hash size; dist/prev sized TRG_MAX_NODES
  void shortestPaths(uint8_t hash_size, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6,
                     uint16_t* dist, int16_t* prev) const;
  uint8_t writeRoute(int last, const int16_t* prev, uint8_t hash_size, const uint8_t* extra,
                     uint8_t* out_path) const;
};
