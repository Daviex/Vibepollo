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

TEST(XrGaze, EncryptedFeedbackIsOptInAndReportsOnlyCompletedEncodes) {
  const auto t = xr_gaze::clock::now();
  xr_gaze::state_t legacy;
  legacy.encoded(xr_gaze::point_t {5, 6}, t);
  EXPECT_FALSE(legacy.take_feedback(t));

  xr_gaze::state_t session(true);
  ASSERT_TRUE(session.receive("\x07\x00\x01\x00\x34\x12\xcd\xab"sv, t));
  EXPECT_FALSE(session.take_feedback(t));
  session.encoded(session.current(t), t);
  // A later input must not move the marker before it has actually been encoded.
  ASSERT_TRUE(session.receive("\x08\x00\x01\x00\x11\x11\x22\x22"sv, t));
  const xr_gaze::feedback_packet_t expected {
    0x12, 0x55, 16, 0, 0, 0, 1, 0, 0x34, 0x12, 0xcd, 0xab, 1, 0, 0, 0, 1, 0, 0, 0
  };
  EXPECT_EQ(session.take_feedback(t), expected);
  EXPECT_FALSE(session.take_feedback(t + 1ms));
  session.encoded(session.current(t), t + 10ms);
  session.encoded(std::nullopt, t + 50ms);
  EXPECT_FALSE(session.take_feedback(t + 99ms));
  const xr_gaze::feedback_packet_t cleared {
    0x12, 0x55, 16, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0
  };
  EXPECT_EQ(session.take_feedback(t + 100ms), cleared);
  EXPECT_FALSE(session.take_feedback(t + 200ms));
  session.encoded(xr_gaze::point_t {99, 55}, t + 210ms);
  EXPECT_FALSE(session.take_feedback(t + 460ms));
}

TEST(XrGaze, FeedbackTotalsPreserveHighWordsAndStaySessionLocal) {
  xr_gaze::state_t a(true), b(true);
  const auto t = xr_gaze::clock::now();
  for (int i = 0; i < 65537; ++i) {
    a.encoded(xr_gaze::point_t {1, 2}, t);
  }
  EXPECT_FALSE(b.take_feedback(t));
  const auto msg = a.take_feedback(t);
  ASSERT_TRUE(msg);
  EXPECT_EQ((*msg)[12], 1);
  EXPECT_EQ((*msg)[14], 1);
  EXPECT_EQ((*msg)[16], 1);
  EXPECT_EQ((*msg)[18], 1);
}
