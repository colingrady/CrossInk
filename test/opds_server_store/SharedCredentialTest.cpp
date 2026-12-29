#include <HalStorage.h>
#include <gtest/gtest.h>

#include "OpdsServerStore.h"
#include "SharedCredential.h"
#include "WifiCredentialStore.h"

using obfuscation::DecodeStatus;
using shared_credential::Field;

TEST(SharedCredentialTest, CompatiblePayloadAndKnownCrc) {
  JsonDocument doc;
  shared_credential::write(doc.to<JsonObject>(), Field::Password, "123456789");
  EXPECT_STREQ(doc["password_obf"], "!123456789");
  EXPECT_EQ(doc["password_len"].as<size_t>(), 9u);
  EXPECT_EQ(doc["password_crc32"].as<uint32_t>(), 0xCBF43926u);
  bool migrate = false;
  DecodeStatus status;
  EXPECT_EQ(shared_credential::read(doc, Field::Password, migrate, status), "123456789");
  EXPECT_EQ(status, DecodeStatus::VALIDATED);
  EXPECT_FALSE(migrate);
}

TEST(SharedCredentialTest, BothPreviousFormatsAndPlaintextMigrate) {
  for (const char* input :
       {R"({"password_obf":"~example"})", R"({"password_obf":"!example"})", R"({"password":"example"})"}) {
    JsonDocument doc;
    ASSERT_FALSE(deserializeJson(doc, input));
    bool migrate = false;
    DecodeStatus status;
    EXPECT_EQ(shared_credential::read(doc, Field::Password, migrate, status), "example");
    EXPECT_TRUE(migrate);
  }
}

TEST(SharedCredentialTest, InvalidSidecarsDoNotFallBackToPlaintext) {
  const char* inputs[] = {
      R"({"password_obf":"!example","password_len":6})",          R"({"password_obf":"!example","password_crc32":0})",
      R"({"password_obf":"!example","password_len":null})",       R"({"password_obf":"!example","password_crc32":"1"})",
      R"({"password_obf":"~example","password_len":7})",          R"({"password_len":7})",
      R"({"password_obf":"!example\u0000tail","password_len":7})"};
  for (const auto* input : inputs) {
    JsonDocument doc;
    ASSERT_FALSE(deserializeJson(doc, input));
    doc["password"] = "example";
    bool migrate = false;
    DecodeStatus status;
    EXPECT_TRUE(shared_credential::read(doc, Field::Password, migrate, status).empty());
    EXPECT_EQ(status, DecodeStatus::INVALID);
    EXPECT_FALSE(migrate);
  }
}

TEST(SharedCredentialTest, EmptyAndSizeLimits) {
  JsonDocument doc;
  shared_credential::write(doc.to<JsonObject>(), Field::Password, "");
  bool migrate = false;
  DecodeStatus status;
  EXPECT_TRUE(shared_credential::read(doc, Field::Password, migrate, status, 64).empty());
  EXPECT_EQ(status, DecodeStatus::EMPTY);
  EXPECT_FALSE(migrate);
  shared_credential::write(doc.as<JsonObject>(), Field::Password, std::string(64, 'a'));
  EXPECT_EQ(shared_credential::read(doc, Field::Password, migrate, status, 64).size(), 64u);
  EXPECT_TRUE(shared_credential::read(doc, Field::Password, migrate, status, 63).empty());
  EXPECT_EQ(status, DecodeStatus::TOO_LONG);
}

TEST(SharedCredentialTest, LengthOnlyAndCrcOnlyUpgrade) {
  for (const auto* key : {"password_len", "password_crc32"}) {
    JsonDocument doc;
    shared_credential::write(doc.to<JsonObject>(), Field::Password, "example");
    doc.remove(key);
    bool migrate = false;
    DecodeStatus status;
    EXPECT_EQ(shared_credential::read(doc, Field::Password, migrate, status), "example");
    EXPECT_TRUE(migrate);
  }
}

TEST(SharedCredentialTest, LiteralMarkerWithSidecarIsNotEnvelope) {
  JsonDocument doc;
  shared_credential::write(doc.to<JsonObject>(), Field::HeaderValue, "CPV1example");
  bool migrate = false;
  DecodeStatus status;
  EXPECT_EQ(shared_credential::read(doc, Field::HeaderValue, migrate, status), "CPV1example");
  EXPECT_FALSE(migrate);
  EXPECT_EQ(status, DecodeStatus::VALIDATED);
}

TEST(SharedCredentialTest, OpdsMigrationPersistsBothValuesAndLeavesWarmReadUnchanged) {
  Storage.reset();
  Storage.put(
      OpdsServerStore::getFilePath(),
      R"({"servers":[{"name":"Library","password_obf":"~example","headers":[{"name":"X-Test","value_obf":"~token"},{}]}]})");
  auto& store = OPDS_STORE;
  store.release();
  ASSERT_TRUE(store.loadFromFile());
  ASSERT_NE(store.getServer(0), nullptr);
  EXPECT_EQ(store.getServer(0)->password, "example");
  EXPECT_EQ(store.getServer(0)->customHeaders[0].value, "token");
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, Storage.readFile(OpdsServerStore::getFilePath()).c_str()));
  EXPECT_STREQ(doc["servers"][0]["password_obf"], "!example");
  EXPECT_STREQ(doc["servers"][0]["headers"][0]["value_obf"], "!token");
  const auto writes = Storage.writeAttempts;
  store.release();
  ASSERT_TRUE(store.loadFromFile());
  EXPECT_EQ(Storage.writeAttempts, writes);
}

TEST(SharedCredentialTest, OpdsCorruptSiblingDoesNotRewriteValidMigration) {
  Storage.reset();
  const char* original =
      R"({"servers":[{"name":"old","password_obf":"~example"},{"name":"bad","password_obf":"!bad","password_crc32":0}]})";
  Storage.put(OpdsServerStore::getFilePath(), original);
  auto& store = OPDS_STORE;
  store.release();
  ASSERT_TRUE(store.loadFromFile());
  ASSERT_NE(store.getServer(0), nullptr);
  EXPECT_EQ(store.getServer(0)->password, "example");
  EXPECT_EQ(Storage.readFile(OpdsServerStore::getFilePath()), original);
  EXPECT_TRUE(store.getServer(1)->password.empty());
}

TEST(SharedCredentialTest, WifiMigratesAndRejectsCorruptedCredentials) {
  auto& store = WIFI_STORE;
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, R"({"credentials":[{"ssid":"old","password_obf":"~example"},
      {"ssid":"bad","password_obf":"!wrong","password_len":5,"password_crc32":0},
      {"ssid":"wide","password_len":65,"password_obf":"!abc"}]})"));
  ASSERT_TRUE(store.fromJson(doc));
  JsonDocument saved;
  store.toJson(saved);
  ASSERT_EQ(saved["credentials"].size(), 1u);
  EXPECT_STREQ(saved["credentials"][0]["ssid"], "old");
  EXPECT_STREQ(saved["credentials"][0]["password_obf"], "!example");
  EXPECT_EQ(saved["credentials"][0]["password_len"].as<size_t>(), 7u);
}
