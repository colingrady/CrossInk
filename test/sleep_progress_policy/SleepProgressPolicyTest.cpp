#include <gtest/gtest.h>

#include <limits>

#include "SleepProgressPolicy.h"

using SleepProgressPolicy::mayUpload;
using SleepProgressPolicy::Remote;

TEST(SleepProgressPolicy, FirstPositionRequiresNoRemoteRecord) {
  EXPECT_TRUE(mayUpload(0.0f, Remote::Absent, 0.0f));
  EXPECT_TRUE(mayUpload(0.5f, Remote::Absent, 0.0f));
  EXPECT_FALSE(mayUpload(0.5f, Remote::Unavailable, 0.0f));
}

TEST(SleepProgressPolicy, DoesNotOverwriteEqualOrFurtherRemote) {
  EXPECT_FALSE(mayUpload(0.2f, Remote::Present, 0.8f));
  EXPECT_FALSE(mayUpload(0.5f, Remote::Present, 0.5f));
  EXPECT_FALSE(mayUpload(0.5005f, Remote::Present, 0.5f));
  EXPECT_TRUE(mayUpload(0.502f, Remote::Present, 0.5f));
  EXPECT_TRUE(mayUpload(1.0f, Remote::Present, 0.75f));
}

TEST(SleepProgressPolicy, RejectsInvalidPercentages) {
  for (float bad : {-0.01f, 1.01f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
    EXPECT_FALSE(mayUpload(bad, Remote::Absent, 0.0f));
    EXPECT_FALSE(mayUpload(bad, Remote::Present, 0.5f));
    EXPECT_FALSE(mayUpload(0.5f, Remote::Present, bad));
  }
}

TEST(SleepProgressPolicy, ChargingAllowsSlowProgressComparisonAndUpload) {
  const uint32_t start = UINT32_MAX - 1000;
  SleepProgressPolicy::Budget battery{start};
  SleepProgressPolicy::Budget charging{start, [](void*) { return false; }};
  EXPECT_FALSE(battery.shouldStop(start + 14999));
  EXPECT_TRUE(battery.shouldStop(start + 15000));
  // Wi-Fi join, server connector refresh and transport overhead.
  EXPECT_FALSE(charging.shouldStop(start + 15500));
  EXPECT_TRUE(mayUpload(0.4603f, Remote::Present, 0.39f));
  EXPECT_FALSE(mayUpload(0.4603f, Remote::Unavailable, 0.0f));
  EXPECT_FALSE(charging.shouldStop(start + 29999));
  EXPECT_TRUE(charging.shouldStop(start + 30000));
}

TEST(SleepProgressPolicy, ChargingWakeOrUnplugCancelsRemainingRequests) {
  bool stop = true;
  SleepProgressPolicy::Budget charging{100, [](void* ctx) { return *static_cast<bool*>(ctx); }, &stop};
  EXPECT_FALSE(charging.shouldStop(119));
  EXPECT_TRUE(charging.shouldStop(120));
  stop = false;
  EXPECT_TRUE(charging.shouldStop(140));
}
