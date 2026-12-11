#include "../tests_common.h"
#include "src/xr_microphone.h"

using namespace std::literals;

TEST(XrMicrophone, OptInMustBeMutualAndRestrictedToGameClients) {
  EXPECT_FALSE(xr_mic::enabled.load());
  EXPECT_TRUE(xr_mic::negotiated(true, "1", true, true, true));
  EXPECT_FALSE(xr_mic::negotiated(false, "1", true, true, true));
  EXPECT_FALSE(xr_mic::negotiated(true, "0", true, true, true));
  EXPECT_FALSE(xr_mic::negotiated(true, "1", false, true, true));
  EXPECT_FALSE(xr_mic::negotiated(true, "1", true, false, true));
  EXPECT_FALSE(xr_mic::negotiated(true, "1", true, true, false));
}

TEST(XrMicrophone, DeviceOrAppMayVetoButNeverGrantHostPermission) {
  EXPECT_TRUE(xr_mic::allows({}));
  EXPECT_TRUE(xr_mic::allows({{"xr_microphone", "true"}}));
  EXPECT_FALSE(xr_mic::allows({{"xr_microphone", "false"}}));
  EXPECT_FALSE(xr_mic::allows({{"xr_microphone", "invalid1"}}));
  EXPECT_FALSE(xr_mic::enabled.load());
}

TEST(XrMicrophone, BoundsChecksAndSequenceWrap) {
  xr_mic::queue_t queue;
  const auto t = xr_mic::clock::now();
  EXPECT_FALSE(queue.push("\xff\xff"sv, t));
  EXPECT_FALSE(queue.push(std::string(403, 'x'), t));
  EXPECT_TRUE(queue.push("\xff\xff\x01"sv, t));
  EXPECT_FALSE(queue.push("\xff\xff\x01"sv, t));
  EXPECT_TRUE(queue.push("\0\0\x02"sv, t));
  EXPECT_FALSE(queue.push("\xff\xff\x03"sv, t));
  EXPECT_EQ(queue.next()->opus[0], 1);
  EXPECT_EQ(queue.next()->opus[0], 2);
  queue.close();
  EXPECT_FALSE(queue.push("\1\0\x03"sv, t));
  EXPECT_FALSE(queue.next());
}

TEST(XrMicrophone, DropsOldAudioAndDiscardsPendingPacketsOnClose) {
  xr_mic::queue_t queue;
  for (char i = 1; i <= 6; ++i) {
    const char bytes[] = {i, 0, i};
    ASSERT_TRUE(queue.push({bytes, sizeof(bytes)}, xr_mic::clock::now()));
  }
  const auto p = queue.next();
  ASSERT_TRUE(p);
  EXPECT_EQ(p->size, 1);
  EXPECT_EQ(p->opus[0], 3);
  queue.close();
  EXPECT_FALSE(queue.next());
}
