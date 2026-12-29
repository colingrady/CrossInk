#include <Arduino.h>
#include <HalClock.h>
#include <TrustedTime.h>

#include <cassert>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <vector>

#include "activities/RenderLock.h"
#include "activities/reader/PluginReaderEvents.h"
#include "util/PluginEventClock.h"
#include "util/PluginEvents.h"

namespace {
bool renderBusy = false;
unsigned int lockAttempts = 0;
std::vector<pluginevents::Event> emitted;
std::map<std::string, std::string> sessionVars;
}  // namespace
// Model the real RenderLock contract: a blocking acquisition while the renderer
// owns it is an error in this test, rather than hanging the test indefinitely.
RenderLock::RenderLock(Mode mode) {
  ++lockAttempts;
  if (renderBusy && mode == Mode::Blocking) throw std::runtime_error("input waited for rendering");
  isLocked = !renderBusy;
  if (isLocked) renderBusy = true;
}
RenderLock::~RenderLock() {
  if (isLocked) renderBusy = false;
}
namespace pluginevents {
bool anySubscriber(Event) { return true; }
void emit(Event event, const Var* vars, size_t size) {
  emitted.push_back(event);
  if (event == Event::ReaderSession) {
    for (size_t i = 0; i < size; ++i) sessionVars[vars[i].key] = vars[i].value;
  }
}
}  // namespace pluginevents

int main() {
  const std::string book = "/Books/example.epub";
  {
    PluginReaderEvents events;
    events.pollWhenIdle(book);
    assert(emitted.empty());  // Don't announce an unread/unrendered book.
    events.rendered(100);
    renderBusy = true;
    events.pollWhenIdle(book);  // Input must continue while a prior page renders.
    assert(emitted.empty());
    renderBusy = false;
    events.pollWhenIdle(book);
    assert(emitted.size() == 1 && emitted[0] == pluginevents::Event::ReaderOpen);
    const auto attempts = lockAttempts;
    renderBusy = true;
    events.pollWhenIdle(book);  // Already announced: no repeated lock or event.
    assert(lockAttempts == attempts && emitted.size() == 1);
    renderBusy = false;
    RenderLock exitLock;
    events.exit(book, 10);
    assert(emitted.size() == 2 && emitted[1] == pluginevents::Event::ReaderExit);
  }
  emitted.clear();
  {
    PluginReaderEvents events;
    events.rendered(200);
    renderBusy = true;
    events.pollWhenIdle(book);
    renderBusy = false;
    // Leaving before a deferred poll still delivers open before exit.
    RenderLock exitLock;
    events.exit(book, 20);
    assert(emitted.size() == 2);
    assert(emitted[0] == pluginevents::Event::ReaderOpen);
    assert(emitted[1] == pluginevents::Event::ReaderExit);
  }
  emitted.clear();
  {
    PluginReaderEvents events;
    events.rendered(300);
    events.pollWhenIdle("");
    assert(emitted.empty());
    // Sleep preparation already owns the render lock and must not try-lock it
    // recursively or drop the first open event while flushing the session.
    RenderLock sleepLock;
    events.poll(book);
    assert(emitted.size() == 1 && emitted[0] == pluginevents::Event::ReaderOpen);
  }
  // A system/expiry clock 82 minutes ahead must not affect RTC-based events.
  emitted.clear();
  const int64_t correct = 1798501800;  // 2026-12-28T23:50:00Z
  assert(pluginevents::wallEpoch() == correct);
  trustedtime::testWall = correct + 4920;
  PluginReaderEvents events;
  pluginTestNow = 1000;
  events.rendered(1000);
  pluginTestNow = 13000;
  halClock.second = 12;
  events.noteTurn(true);
  events.rendered(1100);
  events.exit(book, 11);
  assert(sessionVars["start_time"] == std::to_string(correct));
  assert(sessionVars["end_time"] == std::to_string(correct + 12));
  assert(sessionVars["duration_seconds"] == "12");

  // RTC-less, correctly synchronized clocks remain usable; no source is zero.
  halClock.available = false;
  trustedtime::testWall = correct;
  assert(pluginevents::wallEpoch() == correct);
  trustedtime::testWall = 0;
  assert(pluginevents::wallEpoch() == 0);
  halClock.available = true;
  halClock.valid = false;
  assert(pluginevents::wallEpoch() == 0);
  std::puts("Reader plugin deferred polling: passed");
}
