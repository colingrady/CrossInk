#include "KOReaderCredentialStore.h"

#include <Logging.h>
#include <MD5Builder.h>
#include <ObfuscationUtils.h>
#include <SharedCredential.h>
#include <base64.h>

namespace {
// Default sync server URL. crosspoint-sync speaks the full KOSync protocol, so
// pointing at any other kosync server (e.g. https://sync.koreader.rocks:443)
// still works via the custom server URL setting.
constexpr char DEFAULT_SERVER_URL[] = "https://sync.crosspointreader.com";

// Default before config version 2. Configs saved without a version stamp and an
// empty serverUrl were implicitly syncing here — they get pinned on upgrade.
constexpr char LEGACY_DEFAULT_SERVER_URL[] = "https://sync.koreader.rocks:443";

// Bumped when a change to defaults would alter behavior for existing configs.
constexpr uint8_t CONFIG_VERSION = 3;
}  // namespace

void KOReaderCredentialStore::toJson(JsonDocument& doc) const {
  doc["cfgVersion"] = CONFIG_VERSION;
  // Serialize fields directly: public getters lazy-load and saveToFile() already
  // holds the store mutex. Calling a getter here could recursively load while locked.
  doc["username"] = username;
  shared_credential::write(doc.as<JsonObject>(), shared_credential::Field::Password, password);
  doc["serverUrl"] = serverUrl;
  doc["serverType"] = static_cast<uint8_t>(serverType);
  auto headers = doc["headers"].to<JsonArray>();
  for (const auto& header : customHeaders) {
    auto entry = headers.add<JsonObject>();
    entry["name"] = header.name;
    shared_credential::write(entry, shared_credential::Field::HeaderValue, header.value);
  }
  doc["matchMethod"] = static_cast<uint8_t>(matchMethod);
  doc["sendMetadata"] = sendMetadata;
  doc["syncStats"] = syncStats;
  doc["syncClippings"] = syncClippings;
  doc["syncBookmarks"] = syncBookmarks;
  doc["syncOnSleep"] = syncOnSleep;
  if ((serverSupport != SyncServerSupport::UNKNOWN || clippingsSupport != SyncServerSupport::UNKNOWN) &&
      !serverSupportUrl.empty()) {
    doc["serverSupport"] = static_cast<uint8_t>(serverSupport);
    doc["serverSupportUrl"] = serverSupportUrl;
    doc["clippingsSupport"] = static_cast<uint8_t>(clippingsSupport);
  }
  doc["syncBehavior"] = static_cast<uint8_t>(syncBehavior);
}

bool KOReaderCredentialStore::fromJson(JsonVariantConst doc) {
  std::string user = doc["username"] | "";

  bool needsResave = false;
  bool migrationSafe = true;
  obfuscation::DecodeStatus status = obfuscation::DecodeStatus::INVALID;
  std::string pass = shared_credential::read(doc, shared_credential::Field::Password, needsResave, status);
  if (status == obfuscation::DecodeStatus::INVALID || status == obfuscation::DecodeStatus::TOO_LONG) {
    LOG_ERR("KRS", "Ignoring unreadable KOReader password");
    migrationSafe = false;
  }

  setCredentials(user, pass);
  setServerUrl(doc["serverUrl"] | "");

  // The default server changed in config v2 (sync.koreader.rocks -> crosspoint-sync).
  // A pre-v2 config with credentials and no explicit URL was actively syncing
  // against the old default — pin that URL so the upgrade doesn't switch servers
  // out from under the user. Fresh setups get the new default.
  const uint8_t cfgVersion = doc["cfgVersion"] | (uint8_t)1;
  if (cfgVersion < 2) {
    if (getServerUrl().empty() && hasCredentials()) {
      LOG_DBG("KRS", "Pre-v2 config used the old default server; pinning %s", LEGACY_DEFAULT_SERVER_URL);
      setServerUrl(LEGACY_DEFAULT_SERVER_URL);
    }
    needsResave = true;  // stamp cfgVersion so this migration runs once
  }

  const auto type = doc["serverType"];
  if (cfgVersion < 3 || type.isNull()) {
    serverType = usesCrossPointSyncServer() ? KOReaderServerType::CROSSPOINT : KOReaderServerType::KOSYNC;
    needsResave = true;
  } else if (type.is<unsigned>() && type.as<unsigned>() <= 2) {
    serverType = static_cast<KOReaderServerType>(type.as<unsigned>());
  } else {
    serverType = KOReaderServerType::KOSYNC;
    needsResave = true;
  }
  customHeaders = {};
  size_t headerIndex = 0;
  for (JsonObjectConst entry : doc["headers"].as<JsonArrayConst>()) {
    if (headerIndex == customHeaders.size()) break;
    const auto name = entry["name"].as<JsonString>();
    if (name.size() > 160) {
      migrationSafe = false;
      ++headerIndex;
      continue;
    }
    obfuscation::DecodeStatus headerStatus = obfuscation::DecodeStatus::INVALID;
    const auto value = shared_credential::read(entry, shared_credential::Field::HeaderValue, needsResave, headerStatus,
                                               160 - name.size());
    if (headerStatus == obfuscation::DecodeStatus::INVALID || headerStatus == obfuscation::DecodeStatus::TOO_LONG ||
        !setCustomHeader(headerIndex, entry["name"] | "", value)) {
      migrationSafe = false;
    }
    ++headerIndex;
  }

  uint8_t method = doc["matchMethod"] | (uint8_t)0;
  if (method <= static_cast<uint8_t>(DocumentMatchMethod::BINARY)) {
    setMatchMethod(static_cast<DocumentMatchMethod>(method));
  } else {
    LOG_DBG("KRS", "Invalid matchMethod %u in JSON, resetting to FILENAME", method);
    setMatchMethod(DocumentMatchMethod::FILENAME);
  }
  setSendMetadata(doc["sendMetadata"] | usesCrossPointSyncServer());
  setSyncStats(doc["syncStats"] | false);
  setSyncClippings(doc["syncClippings"] | false);
  setSyncBookmarks(doc["syncBookmarks"] | false);
  setSyncOnSleep(doc["syncOnSleep"] | false);
  const uint8_t support = doc["serverSupport"] | (uint8_t)0;
  serverSupportUrl = doc["serverSupportUrl"] | "";
  serverSupport = support <= static_cast<uint8_t>(SyncServerSupport::UNSUPPORTED)
                      ? static_cast<SyncServerSupport>(support)
                      : SyncServerSupport::UNKNOWN;

  // Older configs used one capability for two APIs; it cannot establish clipping support.
  const uint8_t clips = doc["clippingsSupport"] | (uint8_t)0;
  clippingsSupport = clips <= static_cast<uint8_t>(SyncServerSupport::UNSUPPORTED)
                         ? static_cast<SyncServerSupport>(clips)
                         : SyncServerSupport::UNKNOWN;

  const JsonVariantConst behaviorValue = doc["syncBehavior"];
  const bool missingBehavior = behaviorValue.isNull();
  uint8_t behavior = behaviorValue | static_cast<uint8_t>(KOReaderSyncBehavior::ASK_EVERY_TIME);
  if (behavior <= static_cast<uint8_t>(KOReaderSyncBehavior::SMART)) {
    setSyncBehavior(static_cast<KOReaderSyncBehavior>(behavior));
    needsResave = needsResave || missingBehavior;
  } else {
    LOG_DBG("KRS", "Invalid syncBehavior %u in JSON, resetting to ASK_EVERY_TIME", behavior);
    setSyncBehavior(KOReaderSyncBehavior::ASK_EVERY_TIME);
    needsResave = true;
  }

  if (needsResave && migrationSafe) {
    LOG_DBG("KRS", "Resaving KOReader credentials to update format");
    requestResave();
  }

  return true;
}

void KOReaderCredentialStore::setCredentials(const std::string& user, const std::string& pass) {
  ensureLoaded();
  if (username != user) syncOnSleep = syncBookmarks = false;
  username = user;
  password = pass;
}

std::string KOReaderCredentialStore::getMd5Password() const {
  ensureLoaded();
  if (password.empty()) {
    return "";
  }

  // Calculate MD5 hash of password using ESP32's MD5Builder
  MD5Builder md5;
  md5.begin();
  md5.add(password.c_str());
  md5.calculate();

  return md5.toString().c_str();
}

std::string KOReaderCredentialStore::getBasicAuthorization() const {
  ensureLoaded();
  const std::string credentials = username + ":" + password;
  const auto encoded = base64::encode(credentials.c_str());
  return std::string("Basic ") + encoded.c_str();
}

bool KOReaderCredentialStore::hasCredentials() const {
  ensureLoaded();
  return !username.empty() && !password.empty();
}

void KOReaderCredentialStore::setServerUrl(const std::string& url) {
  ensureLoaded();
  if (serverUrl != url) syncOnSleep = syncBookmarks = false;
  serverUrl = url;
}

std::string KOReaderCredentialStore::getBaseUrl() const {
  ensureLoaded();
  std::string url;
  if (serverUrl.empty()) {
    url = DEFAULT_SERVER_URL;
  } else if (serverUrl.find("://") == std::string::npos) {
    // Normalize URL: add http:// if no protocol specified (local servers typically don't have SSL)
    url = "http://" + serverUrl;
  } else {
    url = serverUrl;
  }

  // Strip trailing slashes to avoid double-slash in API paths
  while (!url.empty() && url.back() == '/') {
    url.pop_back();
  }

  return url;
}

bool KOReaderCredentialStore::usesCrossPointSyncServer() const { return getBaseUrl() == DEFAULT_SERVER_URL; }

SyncServerSupport KOReaderCredentialStore::getServerSupport() const {
  ensureLoaded();
  const std::string base = getBaseUrl();
  if (base == DEFAULT_SERVER_URL) return SyncServerSupport::SUPPORTED;
  // A changed URL (from the device or the web portal) invalidates what was learned.
  return base == serverSupportUrl ? serverSupport : SyncServerSupport::UNKNOWN;
}

SyncServerSupport KOReaderCredentialStore::getClippingsSupport() const {
  ensureLoaded();
  const auto base = getBaseUrl();
  if (base == DEFAULT_SERVER_URL) return SyncServerSupport::SUPPORTED;
  return base == serverSupportUrl ? clippingsSupport : SyncServerSupport::UNKNOWN;
}

void KOReaderCredentialStore::setServerSupport(const SyncServerSupport support) { setExtensionSupport(support, false); }

void KOReaderCredentialStore::setClippingsSupport(const SyncServerSupport support) {
  setExtensionSupport(support, true);
}

void KOReaderCredentialStore::setExtensionSupport(const SyncServerSupport support, const bool clippings) {
  ensureLoaded();
  std::string base = getBaseUrl();
  if (base == DEFAULT_SERVER_URL) return;  // Always supported; nothing to learn or persist.
  if (base != serverSupportUrl) {
    serverSupport = clippingsSupport = SyncServerSupport::UNKNOWN;
    serverSupportUrl = std::move(base);
  }
  auto& current = clippings ? clippingsSupport : serverSupport;
  if (support == current) return;
  current = support;
  LOG_INF("KRS", "%s sync capability: %s", clippings ? "Clippings" : "Stats",
          support == SyncServerSupport::SUPPORTED     ? "supported"
          : support == SyncServerSupport::UNSUPPORTED ? "unsupported"
                                                      : "unknown");
  if (!saveToFile()) LOG_ERR("KRS", "Cannot save sync server support");
}

bool KOReaderCredentialStore::getSyncStats() const {
  ensureLoaded();
  return syncStats && getServerSupport() != SyncServerSupport::UNSUPPORTED;
}

bool KOReaderCredentialStore::getSyncClippings() const {
  ensureLoaded();
  return syncClippings && getClippingsSupport() != SyncServerSupport::UNSUPPORTED;
}

void KOReaderCredentialStore::setSyncStats(const bool enabled) {
  ensureLoaded();
  syncStats = enabled;
}

void KOReaderCredentialStore::setSyncClippings(const bool enabled) {
  ensureLoaded();
  syncClippings = enabled;
}

void KOReaderCredentialStore::setSyncBookmarks(const bool enabled) {
  ensureLoaded();
  syncBookmarks = enabled;
}

void KOReaderCredentialStore::setSyncOnSleep(const bool enabled) {
  ensureLoaded();
  syncOnSleep = enabled;
}

void KOReaderCredentialStore::setMatchMethod(DocumentMatchMethod method) {
  ensureLoaded();
  matchMethod = method;
}

void KOReaderCredentialStore::setSendMetadata(bool enabled) {
  ensureLoaded();
  sendMetadata = enabled;
}

void KOReaderCredentialStore::setSyncBehavior(KOReaderSyncBehavior behavior) {
  ensureLoaded();
  if (static_cast<uint8_t>(behavior) > static_cast<uint8_t>(KOReaderSyncBehavior::SMART)) {
    behavior = KOReaderSyncBehavior::ASK_EVERY_TIME;
  }
  syncBehavior = behavior;
}

void KOReaderCredentialStore::setServerType(KOReaderServerType type) {
  ensureLoaded();
  serverType = static_cast<unsigned>(type) <= 2 ? type : KOReaderServerType::KOSYNC;
}

bool KOReaderCredentialStore::setCustomHeader(size_t index, const std::string& name, const std::string& value) {
  ensureLoaded();
  if (index >= customHeaders.size() || !isValidHttpHeader(name, value)) {
    LOG_ERR("KRS", "Invalid custom HTTP header");
    return false;
  }
  customHeaders[index] = {name, name.empty() ? std::string{} : value};
  return true;
}
