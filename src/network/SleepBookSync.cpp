#include "SleepBookSync.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>

#include "BookmarkSync.h"
#include "ClippingsUpload.h"
#include "CrossPointSettings.h"
#include "ReadingSyncUpload.h"
#include "SleepProgressPolicy.h"
#include "sync/BookSyncFile.h"

namespace {
using SleepProgressPolicy::Budget;
constexpr size_t SESSIONS_PER_SLEEP = 4;

bool shouldStop(void* const context) { return static_cast<Budget*>(context)->shouldStop(millis()); }

void syncProgress(const KOReaderProgress& local, Budget& budget) {
  if (shouldStop(&budget)) return;
  KOReaderProgress remote{};
  const auto readStart = millis();
  const auto result = KOReaderSyncClient::getProgress(local.document, remote, shouldStop, &budget);
  using Remote = SleepProgressPolicy::Remote;
  const auto remoteState = result == KOReaderSyncClient::OK          ? Remote::Present
                           : result == KOReaderSyncClient::NOT_FOUND ? Remote::Absent
                                                                     : Remote::Unavailable;
  if (remoteState == Remote::Unavailable) {
    LOG_INF("SleepSync", "Position lookup failed (result=%d HTTP=%d elapsed=%u ms)", static_cast<int>(result),
            KOReaderSyncClient::lastHttpCode, static_cast<unsigned>(millis() - readStart));
    return;
  }
  if (shouldStop(&budget)) return;
  if (!SleepProgressPolicy::mayUpload(local.percentage, remoteState, remote.percentage)) {
    LOG_INF("SleepSync", "Position left unchanged (no advance)");
    return;
  }
  const auto uploaded = KOReaderSyncClient::updateProgress(local, shouldStop, &budget);
  LOG_INF("SleepSync", "Position result=%d", static_cast<int>(uploaded));
}
}  // namespace

void SleepBookSync::run(const std::string& path, const bool progressSafe, Connect ensureConnected,
                        Cancel cancelCharging, void* context) {
  if (!ensureConnected || !KOREADER_STORE.getSyncOnSleep() || !KOREADER_STORE.hasCredentials() ||
      !FsHelpers::hasEpubExtension(path)) {
    return;
  }
  Budget budget{millis(), cancelCharging, context};
  const bool bookmarks =
      KOREADER_STORE.getSyncBookmarks() && KOREADER_STORE.getServerType() != KOReaderServerType::KOSYNC;
  // Like manual Sync Book, try opted-in uploads on an unprobed custom server.
  // The credential getters already exclude servers known to lack extensions.
  const bool clippings = KOREADER_STORE.getSyncClippings();
  const bool stats = KOREADER_STORE.getSyncStats() && SETTINGS.shouldTrackReadingStats();
  KOReaderProgress local{};
  const bool havePosition = progressSafe && ReadingSyncUpload::prepareProgress(path, local, nullptr, true);
  if (!havePosition && !bookmarks && !clippings && !stats) return;
  const std::string document = havePosition ? local.document : BookSyncFile::documentId(path);
  if (document.empty() && !stats) return;
  if (shouldStop(&budget) || !ensureConnected(shouldStop, &budget) || shouldStop(&budget)) return;
  // Do not gate healthy progress on any optional stream or use stale local
  // progress if the last save failed. Each enabled stream can try independently.
  if (havePosition) {
    syncProgress(local, budget);
    local = {};
  }
  if (stats && !shouldStop(&budget)) {
    const auto result = ReadingSyncUpload::sleepReadingTime(shouldStop, &budget);
    LOG_INF("SleepSync", "Reading time result=%d HTTP=%d", static_cast<int>(result), StatsUploadClient::lastHttpCode);
  }
  // Drain a bounded batch before per-book transfers can spend the budget.
  if (stats && !shouldStop(&budget)) {
    const auto result = ReadingSyncUpload::sessions(SESSIONS_PER_SLEEP, shouldStop, &budget);
    LOG_INF("SleepSync", "Sessions result=%d HTTP=%d", static_cast<int>(result), StatsUploadClient::lastHttpCode);
  }
  if (document.empty()) return;

  using Client = StatsUploadClient;
  // One book counter request fits ahead of the potentially long clipping replay.
  if (stats && !shouldStop(&budget)) {
    const auto result =
        ReadingSyncUpload::stats(path, document, nullptr, shouldStop, &budget, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Book stats result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
  }
  bool pullClippings = false;
  if (clippings && !shouldStop(&budget)) {
    const auto result = ClippingsUpload::upload(path, document, shouldStop, &budget, nullptr, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Clippings upload result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
    pullClippings = Client::settled(result);
  }
  if (bookmarks && !shouldStop(&budget)) {
    const auto result = BookmarkSync::run(path, document, shouldStop, &budget);
    LOG_INF("SleepSync", "Bookmarks result=%d", static_cast<int>(result));
  }
  if (pullClippings && !shouldStop(&budget)) {
    const auto result =
        ClippingsUpload::download(path, document, shouldStop, &budget, nullptr, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Clippings download result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
  }
  if (shouldStop(&budget)) {
    LOG_INF("SleepSync", "%s; remaining sync deferred", budget.cancelled ? "Wake or unplug" : "Time budget used");
  }
}
