#include <gtest/gtest.h>
#include <string>
#include "helpers/TrackerRouteGraph.h"
#include "helpers/TrackerPathHint.h"

// a 32-byte key whose first byte is the 1-byte path hash
static const uint8_t* key(uint8_t h) {
  static uint8_t k[256][32];
  k[h][0] = h;
  return k[h];
}

static const uint32_t T0 = 1800000000;
// home roughly at Schoeneiche, tracker ~10 km west
static const int32_t HOME_LAT = 52463436, HOME_LON = 13712564;
static const int32_t ME_LAT = 52500000, ME_LON = 13580000;

static std::string hops(const uint8_t* path, uint8_t len) {
  std::string s;
  char b[4];
  for (int i = 0; i < (len & 63); i++) { snprintf(b, sizeof(b), "%02x", path[i]); s += b; }
  return s;
}

// advert from `origin` that came to us via forwarders `fwd` (traversal order)
static void advert(TrackerRouteGraph& g, uint8_t origin, std::initializer_list<uint8_t> fwd, uint32_t now,
                   bool relay = true, int32_t lat = 0, int32_t lon = 0) {
  uint8_t path[64];
  int n = 0;
  for (uint8_t f : fwd) path[n++] = f;
  g.addAdvert(key(origin), relay, lat, lon, (uint8_t)n, path, now, ME_LAT, ME_LON);
}

TEST(TrackerRouteGraph, RouteFromAdvertOfTheTargetIsItsReversedPath) {
  TrackerRouteGraph g;
  advert(g, 0xc7, {0x10, 0x20, 0x30}, T0);   // home repeater c7 -> 10 -> 20 -> 30 -> us
  uint8_t out[64];
  uint8_t t = 0xc7;
  uint8_t len = g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out);
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(hops(out, len), "302010c7");
}

TEST(TrackerRouteGraph, CombinesLinksFromDifferentAdverts) {
  TrackerRouteGraph g;
  // neither advert alone connects us to c7
  advert(g, 0xaa, {0x30}, T0);               // aa -> 30 -> us: 30 is our neighbour
  advert(g, 0xbb, {0x20, 0xc7}, T0 - 3 * 3600);  // hours ago: bb - 20 - c7 (c7 no longer a neighbour)
  advert(g, 0x20, {0x30}, T0);               // 20 -> 30 -> us
  uint8_t out[64], t = 0xc7;
  uint8_t len = g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out);
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(hops(out, len), "3020c7");
}

TEST(TrackerRouteGraph, PrefersFewerHops) {
  TrackerRouteGraph g;
  advert(g, 0xc7, {0x10, 0x20, 0x30, 0x40}, T0);
  advert(g, 0xc7, {0x50}, T0 - 10);        // another copy: c7 -> 50 -> us
  advert(g, 0x99, {0x50}, T0);            // keeps 50 a fresh neighbour
  uint8_t out[64], t = 0xc7;
  uint8_t len = g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out);
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(hops(out, len), "50c7");
}

TEST(TrackerRouteGraph, NeighbourExpiresWhenWeMoveAway) {
  TrackerRouteGraph g;
  advert(g, 0xc7, {0x30}, T0);
  uint8_t out[64], t = 0xc7;
  EXPECT_NE(g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
  // 3 km further north: 30 is no longer evidence of a neighbour
  EXPECT_EQ(g.findRoute(&t, 1, T0 + 60, ME_LAT + 27000, ME_LON, out), TRG_NO_ROUTE);
  // and too old even in place
  EXPECT_EQ(g.findRoute(&t, 1, T0 + TRG_NEIGHBOUR_MAX_AGE_SECS + 1, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
}

TEST(TrackerRouteGraph, ClientsAreNotHops) {
  TrackerRouteGraph g;
  // a companion (no relay) heard directly must not become a first hop
  advert(g, 0x55, {}, T0, false);
  advert(g, 0xc7, {0x55}, T0);   // nonsense, but would make 55 a hop if clients counted
  uint8_t out[64], t = 0xc7;
  uint8_t len = g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out);
  // 55 appears as forwarder here, so it is a node; the client advert must not have added it
  // as originator-neighbour on its own. Route exists only via the forwarded advert.
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(hops(out, len), "55c7");

  TrackerRouteGraph g2;
  advert(g2, 0x55, {}, T0, false);
  EXPECT_EQ(g2.numNodes(), 0);
}

TEST(TrackerRouteGraph, SelfLoopFromHashCollisionIsIgnored) {
  TrackerRouteGraph g;
  advert(g, 0x30, {0x30}, T0);
  EXPECT_EQ(g.numEdges(), 0);
}

TEST(TrackerRouteGraph, GeoFallbackUsesReachableRepeaterNearHome) {
  TrackerRouteGraph g;
  // 40 sits 2 km from home but we never saw it link to c7
  advert(g, 0x40, {0x30}, T0, true, HOME_LAT + 18000, HOME_LON);
  uint8_t out[64], t = 0xc7;
  EXPECT_EQ(g.findRoute(&t, 1, T0 + 60, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
  uint8_t len = g.findGeoRoute(&t, 1, HOME_LAT, HOME_LON, T0 + 60, ME_LAT, ME_LON, out);
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(hops(out, len), "3040c7");
}

TEST(TrackerRouteGraph, GeoFallbackRefusesLongGuessedLink) {
  TrackerRouteGraph g;
  advert(g, 0x40, {0x30}, T0, true, HOME_LAT + 90000, HOME_LON);   // ~10 km from home
  uint8_t out[64], t = 0xc7;
  EXPECT_EQ(g.findGeoRoute(&t, 1, HOME_LAT, HOME_LON, T0 + 60, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
}

TEST(TrackerRouteGraph, HashSizesDoNotMix) {
  TrackerRouteGraph g;
  uint8_t path2[4] = {0x30, 0x31, 0x20, 0x21};
  g.addAdvert(key(0xc7), true, 0, 0, (1 << 6) | 2, path2, T0, ME_LAT, ME_LON);
  uint8_t out[64];
  uint8_t t1 = 0xc7;
  EXPECT_EQ(g.findRoute(&t1, 1, T0 + 60, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
  uint8_t t2[2] = {0xc7, 0x00};
  uint8_t len = g.findRoute(t2, 2, T0 + 60, ME_LAT, ME_LON, out);
  ASSERT_NE(len, TRG_NO_ROUTE);
  EXPECT_EQ(len, (1 << 6) | 3);
  EXPECT_EQ(hops(out, 6), "20213031c700");
}

TEST(TrackerRouteGraph, EvictionKeepsTableBounded) {
  TrackerRouteGraph g;
  for (int i = 0; i < 200; i++) advert(g, (uint8_t)i, {(uint8_t)(i + 1)}, T0 + i);
  EXPECT_LE(g.numNodes(), TRG_MAX_NODES);
  EXPECT_LE(g.numEdges(), TRG_MAX_EDGES);
  // the newest link survives
  uint8_t out[64], t = 199;
  EXPECT_NE(g.findRoute(&t, 1, T0 + 200, ME_LAT, ME_LON, out), TRG_NO_ROUTE);
}

TEST(TrackerRouteGraph, CountsOnlyFreshNearbyNeighbours) {
  TrackerRouteGraph g;
  advert(g, 0xc7, {0x10, 0x30}, T0);   // 30 heard directly
  advert(g, 0x40, {}, T0);             // 40 heard directly (zero hop)
  EXPECT_EQ(g.numNeighbours(T0 + 60, ME_LAT, ME_LON), 2);
  EXPECT_EQ(g.numNeighbours(T0 + 60, ME_LAT + 27000, ME_LON), 0);   // moved 3 km
  EXPECT_EQ(g.numNeighbours(T0 + TRG_NEIGHBOUR_MAX_AGE_SECS + 1, ME_LAT, ME_LON), 0);
}

TEST(TrackerPathHint, EncodeReversesAndParseRoundTrips) {
  uint8_t path[3] = {0x30, 0x20, 0xc7};   // as sent by the tracker
  char s[TRACKER_HINT_MAX_TEXT + 1];
  ASSERT_TRUE(trackerHintEncode(path, 3, s, sizeof(s)));
  EXPECT_STREQ(s, "1:c72030");             // base -> tracker order
  uint8_t back[64];
  uint8_t len = trackerHintParse(s, s + strlen(s), back, sizeof(back));
  EXPECT_EQ(len, 3);
  EXPECT_EQ(hops(back, len), "c72030");
}

TEST(TrackerPathHint, FindsHintInBothBeaconFormats) {
  uint8_t out[64];
  EXPECT_EQ(trackerHintFind("TRK1,interval,52.1,13.7,40,4000,1800000000,2,1,0,1:c7a3", out, 64), 2);
  EXPECT_EQ(hops(out, 2), "c7a3");
  EXPECT_EQ(trackerHintFind("{\"type\":\"tracker\",\"lat\":1,\"rp\":\"2:c7b1a3f2\"}", out, 64), (1 << 6) | 2);
  EXPECT_EQ(hops(out, 4), "c7b1a3f2");
}

TEST(TrackerPathHint, RejectsTextWithoutHintOrMalformed) {
  uint8_t out[64];
  EXPECT_EQ(trackerHintFind("TRK1,interval,52.1,13.7,40,4000,1800000000,2,1,0", out, 64), 0xFF);
  EXPECT_EQ(trackerHintFind("hallo rp:\"1:c7\"", out, 64), 0xFF);
  EXPECT_EQ(trackerHintFind("TRK1,a,b,c,d,e,f,g,h,i,1:c7a", out, 64), 0xFF);      // odd hex
  EXPECT_EQ(trackerHintFind("TRK1,a,b,c,d,e,f,g,h,i,4:c7c7c7c7", out, 64), 0xFF); // width 4
  EXPECT_EQ(trackerHintFind("TRK1,a,b,c,d,e,f,g,h,i,1:zz", out, 64), 0xFF);
  EXPECT_EQ(trackerHintFind("{\"type\":\"tracker\",\"lat\":1}", out, 64), 0xFF);
  // longer than the caller's buffer
  EXPECT_EQ(trackerHintFind("TRK1,a,b,c,d,e,f,g,h,i,1:c7a3f2", out, 2), 0xFF);
}
int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
