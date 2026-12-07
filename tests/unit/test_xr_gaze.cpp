#include "../tests_common.h"
#include "src/xr_gaze.h"

using namespace std::literals;

TEST(XrGaze, PairedDeviceOverrideOnlyGatesEligibility) {
  const std::unordered_map<std::string, std::string> blocked {{"xr_gaze_roi", "false"}};
  const std::unordered_map<std::string, std::string> enabled {{"xr_gaze_roi", "true"}};
  EXPECT_TRUE(xr_gaze::device_allows({}));
  EXPECT_FALSE(xr_gaze::device_allows(blocked));
  EXPECT_TRUE(xr_gaze::device_allows(enabled));
  EXPECT_FALSE(xr_gaze::device_allows({{"xr_gaze_roi", "0"}}));
  EXPECT_FALSE(xr_gaze::device_allows({{"xr_gaze_roi", "unknown"}}));
  EXPECT_FALSE(xr_gaze::negotiated(xr_gaze::device_allows(blocked), "1", true, false, 1));
  EXPECT_FALSE(xr_gaze::negotiated(xr_gaze::device_allows(enabled), "0", true, false, 1));
  EXPECT_TRUE(xr_gaze::negotiated(xr_gaze::device_allows(enabled), "1", true, false, 1));
}

TEST(XrGaze, RequiresAnExplicitEncryptedOfferAndCompatibleFormat) {
  EXPECT_TRUE(xr_gaze::negotiated(true, "1", true, false, 0));
  EXPECT_TRUE(xr_gaze::negotiated(true, "1", true, false, 1));
  EXPECT_FALSE(xr_gaze::negotiated(false, "1", true, false, 0));
  EXPECT_FALSE(xr_gaze::negotiated(true, "0", true, false, 0));
  EXPECT_FALSE(xr_gaze::negotiated(true, "1", false, false, 0));
  EXPECT_FALSE(xr_gaze::negotiated(true, "1", true, true, 0));
  EXPECT_FALSE(xr_gaze::negotiated(true, "1", true, false, 2));
  EXPECT_FALSE(xr_gaze::negotiated(true, "1", true, false, 3));
}

TEST(XrGaze, SequenceWrapBoundsAndSessionIsolation) {
  xr_gaze::state_t a, b;
  const auto t = xr_gaze::clock::now();
  const auto first = "\xff\xff\x01\x00\x34\x12\xff\xff"sv;
  EXPECT_FALSE(a.receive(first.substr(1), t));
  EXPECT_FALSE(a.receive("\0\0\2\0\0\0\0\0"sv, t));
  ASSERT_TRUE(a.receive(first, t));
  EXPECT_FALSE(a.receive(first, t));
  EXPECT_FALSE(b.current(t));
  auto p = a.current(t + 249ms);
  ASSERT_TRUE(p);
  EXPECT_EQ(p->x, 0x1234);
  EXPECT_EQ(p->y, 65535);
  EXPECT_FALSE(a.current(t + 250ms));
  ASSERT_TRUE(a.receive("\0\0\1\0\0\0\0\0"sv, t + 300ms));
  EXPECT_FALSE(a.receive(first, t + 310ms));
  EXPECT_TRUE(a.current(t + 310ms));
  ASSERT_TRUE(a.receive("\1\0\0\0\0\0\0\0"sv, t + 320ms));
  EXPECT_FALSE(a.current(t + 320ms));
}

TEST(XrGaze, RasterAndNeutralFallback) {
  std::vector<std::int8_t> map;
  EXPECT_TRUE(xr_gaze::fill_map(map, 2560, 1440, 1, xr_gaze::point_t {32768, 32768}));
  ASSERT_EQ(map.size(), 80 * 45);
  EXPECT_EQ(map[22 * 80 + 40], -5);
  EXPECT_EQ(map.front(), 0);
  EXPECT_EQ(map.back(), 0);
  EXPECT_TRUE(xr_gaze::fill_map(map, 1920, 1080, 0, xr_gaze::point_t {65535, 65535}));
  ASSERT_EQ(map.size(), 120 * 68);
  EXPECT_EQ(map.front(), 0);
  EXPECT_EQ(map.back(), -5);
  EXPECT_FALSE(xr_gaze::fill_map(map, 1920, 1080, 0, std::nullopt));
  EXPECT_TRUE(std::all_of(map.begin(), map.end(), [](auto qp) { return qp == 0; }));
}
