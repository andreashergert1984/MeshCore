#include "TrackerRouteGraph.h"
#include <string.h>
#include <math.h>

#define TRG_INF          0xFFFF
#define TRG_HOP_COST     100   // one hop outweighs any freshness difference
#define TRG_PATH_LEN(count, size)  (uint8_t)((((size) - 1) << 6) | (count))

void TrackerRouteGraph::clear() {
  memset(_nodes, 0, sizeof(_nodes));
  memset(_edges, 0, sizeof(_edges));
}

double TrackerRouteGraph::metres(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6) {
  // equirectangular: plenty for the few-km distances this compares
  double lat1 = lat1_e6 / 1e6, lat2 = lat2_e6 / 1e6;
  double dy = (lat2 - lat1) * 111320.0;
  double dx = ((lon2_e6 - lon1_e6) / 1e6) * 111320.0 * cos((lat1 + lat2) * 0.5 * M_PI / 180.0);
  return sqrt(dx * dx + dy * dy);
}

static bool hasPos(int32_t lat, int32_t lon) { return lat != 0 || lon != 0; }

int TrackerRouteGraph::findNode(const uint8_t* hash, uint8_t hash_size) const {
  for (int i = 0; i < TRG_MAX_NODES; i++) {
    if (_nodes[i].hash_size == hash_size && memcmp(_nodes[i].hash, hash, hash_size) == 0) return i;
  }
  return -1;
}

void TrackerRouteGraph::dropNode(int idx) {
  for (int i = 0; i < TRG_MAX_EDGES; i++) {
    if (_edges[i].last_seen && (_edges[i].a == idx || _edges[i].b == idx)) _edges[i].last_seen = 0;
  }
  memset(&_nodes[idx], 0, sizeof(Node));
}

int TrackerRouteGraph::touchNode(const uint8_t* hash, uint8_t hash_size, uint32_t now) {
  int idx = findNode(hash, hash_size);
  if (idx < 0) {
    // free slot, else evict the node mentioned least recently (its links go with it)
    uint32_t oldest = 0xFFFFFFFF;
    for (int i = 0; i < TRG_MAX_NODES; i++) {
      if (_nodes[i].hash_size == 0) { idx = i; break; }
      if (_nodes[i].last_seen < oldest) { oldest = _nodes[i].last_seen; idx = i; }
    }
    if (_nodes[idx].hash_size) dropNode(idx);
    memcpy(_nodes[idx].hash, hash, hash_size);
    _nodes[idx].hash_size = hash_size;
  }
  _nodes[idx].last_seen = now;
  return idx;
}

void TrackerRouteGraph::touchEdge(int a, int b, uint32_t now) {
  if (a == b) return;   // a hash collision along one path; not a link
  if (a > b) { int t = a; a = b; b = t; }
  int slot = -1;
  uint32_t oldest = 0xFFFFFFFF;
  for (int i = 0; i < TRG_MAX_EDGES; i++) {
    if (_edges[i].last_seen && _edges[i].a == a && _edges[i].b == b) { slot = i; break; }
    if (_edges[i].last_seen < oldest) { oldest = _edges[i].last_seen; slot = i; }
  }
  _edges[slot].a = (uint8_t) a;
  _edges[slot].b = (uint8_t) b;
  _edges[slot].last_seen = now;
}

void TrackerRouteGraph::addAdvert(const uint8_t* origin_key, bool origin_relay, int32_t origin_lat_e6, int32_t origin_lon_e6,
                                  uint8_t path_len, const uint8_t* path, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6) {
  uint8_t n = path_len & 63;
  uint8_t sz = (path_len >> 6) + 1;
  if (sz > TRG_MAX_HASH || n > 63) return;
  if (now == 0) return;   // no clock yet: ages would be meaningless

  // Only nodes that forward can be hops of a route. A client's advert still tells us
  // about the links between the repeaters that carried it.
  int prev = -1;
  if (origin_relay) {
    prev = touchNode(origin_key, sz, now);
    if (hasPos(origin_lat_e6, origin_lon_e6)) {
      _nodes[prev].lat_e6 = origin_lat_e6;
      _nodes[prev].lon_e6 = origin_lon_e6;
    }
  }
  for (uint8_t i = 0; i < n; i++) {
    int cur = touchNode(&path[i * sz], sz, now);
    if (prev >= 0) touchEdge(prev, cur, now);
    prev = cur;
  }
  // the last entry (or the originator itself, for a zero-hop advert) reached us directly
  if (prev >= 0) {
    _nodes[prev].nb_time = now;
    _nodes[prev].nb_lat_e6 = my_lat_e6;
    _nodes[prev].nb_lon_e6 = my_lon_e6;
  }
}

bool TrackerRouteGraph::isNeighbour(const Node& n, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6) const {
  if (n.nb_time == 0 || now < n.nb_time || now - n.nb_time > TRG_NEIGHBOUR_MAX_AGE_SECS) return false;
  if (hasPos(my_lat_e6, my_lon_e6) && hasPos(n.nb_lat_e6, n.nb_lon_e6)
      && metres(my_lat_e6, my_lon_e6, n.nb_lat_e6, n.nb_lon_e6) > TRG_NEIGHBOUR_MAX_MOVE_M) return false;
  return true;
}

void TrackerRouteGraph::shortestPaths(uint8_t hash_size, uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6,
                                      uint16_t* dist, int16_t* prev) const {
  bool done[TRG_MAX_NODES];
  for (int i = 0; i < TRG_MAX_NODES; i++) {
    dist[i] = TRG_INF;
    prev[i] = -1;
    done[i] = false;
    const Node& n = _nodes[i];
    if (n.hash_size == hash_size && isNeighbour(n, now, my_lat_e6, my_lon_e6)) {
      // fresher neighbours first: minutes since heard, capped below one hop
      uint32_t age_min = (now - n.nb_time) / 60;
      dist[i] = TRG_HOP_COST + (age_min > 99 ? 99 : age_min);
    }
  }
  for (;;) {
    int u = -1;
    for (int i = 0; i < TRG_MAX_NODES; i++) {
      if (!done[i] && dist[i] != TRG_INF && (u < 0 || dist[i] < dist[u])) u = i;
    }
    if (u < 0) break;
    done[u] = true;
    for (int e = 0; e < TRG_MAX_EDGES; e++) {
      const Edge& ed = _edges[e];
      if (ed.last_seen == 0 || now < ed.last_seen || now - ed.last_seen > TRG_EDGE_MAX_AGE_SECS) continue;
      int v;
      if (ed.a == u) v = ed.b; else if (ed.b == u) v = ed.a; else continue;
      if (_nodes[v].hash_size != hash_size || done[v]) continue;
      uint32_t age_h = (now - ed.last_seen) / 3600;
      uint32_t d = dist[u] + TRG_HOP_COST + (age_h > 48 ? 48 : age_h);
      if (d < dist[v]) { dist[v] = (uint16_t) d; prev[v] = (int16_t) u; }
    }
  }
}

uint8_t TrackerRouteGraph::writeRoute(int last, const int16_t* prev, uint8_t hash_size, const uint8_t* extra,
                                      uint8_t* out_path) const {
  int chain[TRG_MAX_HOPS];
  int n = 0;
  for (int v = last; v >= 0; v = prev[v]) {
    if (n == TRG_MAX_HOPS) return TRG_NO_ROUTE;
    chain[n++] = v;
  }
  int total = n + (extra ? 1 : 0);
  if (total > TRG_MAX_HOPS) return TRG_NO_ROUTE;
  // chain runs target..first neighbour; the packet path is first neighbour..target
  for (int i = 0; i < n; i++) memcpy(&out_path[i * hash_size], _nodes[chain[n - 1 - i]].hash, hash_size);
  if (extra) memcpy(&out_path[n * hash_size], extra, hash_size);
  return TRG_PATH_LEN(total, hash_size);
}

uint8_t TrackerRouteGraph::findRoute(const uint8_t* target, uint8_t target_size, uint32_t now,
                                     int32_t my_lat_e6, int32_t my_lon_e6, uint8_t* out_path) const {
  if (target_size == 0 || target_size > TRG_MAX_HASH) return TRG_NO_ROUTE;
  int t = findNode(target, target_size);
  if (t < 0) return TRG_NO_ROUTE;
  uint16_t dist[TRG_MAX_NODES];
  int16_t prev[TRG_MAX_NODES];
  shortestPaths(target_size, now, my_lat_e6, my_lon_e6, dist, prev);
  if (dist[t] == TRG_INF) return TRG_NO_ROUTE;
  return writeRoute(t, prev, target_size, NULL, out_path);
}

uint8_t TrackerRouteGraph::findGeoRoute(const uint8_t* target, uint8_t target_size, int32_t home_lat_e6, int32_t home_lon_e6,
                                        uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6, uint8_t* out_path) const {
  if (target_size == 0 || target_size > TRG_MAX_HASH) return TRG_NO_ROUTE;
  if (!hasPos(home_lat_e6, home_lon_e6) || !hasPos(my_lat_e6, my_lon_e6)) return TRG_NO_ROUTE;
  uint16_t dist[TRG_MAX_NODES];
  int16_t prev[TRG_MAX_NODES];
  shortestPaths(target_size, now, my_lat_e6, my_lon_e6, dist, prev);

  double mine = metres(my_lat_e6, my_lon_e6, home_lat_e6, home_lon_e6);
  int best = -1;
  double best_d = TRG_GEO_LINK_MAX_M;
  for (int i = 0; i < TRG_MAX_NODES; i++) {
    const Node& n = _nodes[i];
    if (dist[i] == TRG_INF || !hasPos(n.lat_e6, n.lon_e6)) continue;
    if (memcmp(n.hash, target, target_size) == 0) continue;   // reachable target is findRoute()'s job
    double d = metres(n.lat_e6, n.lon_e6, home_lat_e6, home_lon_e6);
    if (d < best_d && d < mine) { best_d = d; best = i; }
  }
  if (best < 0) return TRG_NO_ROUTE;
  return writeRoute(best, prev, target_size, target, out_path);
}

bool TrackerRouteGraph::nodePosition(const uint8_t* hash, uint8_t hash_size, int32_t& lat_e6, int32_t& lon_e6) const {
  int i = findNode(hash, hash_size);
  if (i < 0 || !hasPos(_nodes[i].lat_e6, _nodes[i].lon_e6)) return false;
  lat_e6 = _nodes[i].lat_e6;
  lon_e6 = _nodes[i].lon_e6;
  return true;
}

int TrackerRouteGraph::numNeighbours(uint32_t now, int32_t my_lat_e6, int32_t my_lon_e6) const {
  int n = 0;
  for (int i = 0; i < TRG_MAX_NODES; i++) {
    if (_nodes[i].hash_size && isNeighbour(_nodes[i], now, my_lat_e6, my_lon_e6)) n++;
  }
  return n;
}

int TrackerRouteGraph::numNodes() const {
  int n = 0;
  for (int i = 0; i < TRG_MAX_NODES; i++) if (_nodes[i].hash_size) n++;
  return n;
}

int TrackerRouteGraph::numEdges() const {
  int n = 0;
  for (int i = 0; i < TRG_MAX_EDGES; i++) if (_edges[i].last_seen) n++;
  return n;
}
