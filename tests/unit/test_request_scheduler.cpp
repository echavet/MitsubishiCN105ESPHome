/// test_request_scheduler.cpp — Tests for esphome::RequestScheduler (production code).
/// Deps: request_scheduler.cpp compiled with CN105_UNIT_TEST, scheduler_test_support.h
///
/// The scheduler keeps at most one request outstanding. A reply only advances the cycle
/// while its request is awaiting; duplicates and replies to a request that was given up
/// on (soft timeout) are ignored, so the cycle can never fork into two outstanding requests.
///
/// After a reply the scheduler waits for the line to go idle before the next write: it arms
/// a named timer and sends from that timer. The harnesses below therefore keep timers with a
/// due time and only run them when a test advances the fake clock. Running them on arming
/// would hide the gap: the suite would still pass with the delay set to 0 ms.
#include <gtest/gtest.h>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "request_scheduler.h"
#include "bus_gate.h"

namespace esphome {
class CN105Climate {};
}

namespace {
uint32_t fakeClockMs = 1000;
}

uint32_t scheduler_test_clock_ms() {
    return fakeClockMs;
}

namespace {

using esphome::CN105Climate;
using esphome::InfoRequest;
using esphome::RequestScheduler;

constexpr uint8_t kSettingsCode = 0x02;
constexpr uint8_t kStandbyCode = 0x09;
constexpr uint8_t kStatusCode = 0x06;
constexpr uint32_t kStandbySoftTimeoutMs = 500;

// The requirement, stated here on purpose instead of reading RequestScheduler::RESPONSE_GAP_MS:
// a change to the production constant or timer name must fail these tests, not follow along.
constexpr uint32_t kResponseGapMs = 10;
constexpr const char* kNextAfterResponseTimer = "info_next_after_response";

std::string softTimeoutName(uint8_t code) {
    char name[32];
    std::snprintf(name, sizeof(name), "info_timeout_0x%02X", code);
    return name;
}

// ESPHome-style named timeouts on the fake clock. Nothing runs when a timer is armed;
// advance() moves the clock and fires what is due, in due order.
struct FakeTimers {
    struct Timer {
        std::string name;
        uint32_t delayMs;
        uint32_t dueMs;
        std::function<void()> callback;
    };
    std::vector<Timer> timers;

    // Like set_timeout: a timer with the same name is replaced.
    void set(const std::string& name, uint32_t delayMs, std::function<void()> callback) {
        cancel(name);
        timers.push_back({name, delayMs, fakeClockMs + delayMs, std::move(callback)});
    }

    void cancel(const std::string& name) {
        for (size_t i = 0; i < timers.size(); ++i) {
            if (timers[i].name == name) {
                timers.erase(timers.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

    const Timer* find(const std::string& name) const {
        for (const auto& timer : timers) {
            if (timer.name == name) return &timer;
        }
        return nullptr;
    }

    // Run one named timer now, without moving the clock (a soft timeout that "expired").
    bool fire(const std::string& name) {
        for (size_t i = 0; i < timers.size(); ++i) {
            if (timers[i].name == name) {
                std::function<void()> callback = std::move(timers[i].callback);
                timers.erase(timers.begin() + static_cast<std::ptrdiff_t>(i));
                callback();
                return true;
            }
        }
        return false;
    }

    // Moves the fake clock and fires every timer that falls due, earliest first.
    // Loops because a fired callback can arm another timer that is also due.
    void advance(uint32_t ms) {
        const uint32_t target = fakeClockMs + ms;
        for (;;) {
            int best = -1;
            for (size_t i = 0; i < timers.size(); ++i) {
                if (timers[i].dueMs <= target &&
                    (best < 0 || timers[i].dueMs < timers[static_cast<size_t>(best)].dueMs)) {
                    best = static_cast<int>(i);
                }
            }
            if (best < 0) break;
            Timer due = std::move(timers[static_cast<size_t>(best)]);
            timers.erase(timers.begin() + best);
            if (due.dueMs > fakeClockMs) fakeClockMs = due.dueMs;
            due.callback();
        }
        fakeClockMs = target;
    }
};

class SchedulerHarness {
public:
    SchedulerHarness()
        : scheduler(
            [this](uint8_t code) { this->sentCodes.push_back(code); return true; },
            [this](const std::string& name, uint32_t delayMs, std::function<void()> callback) {
                this->timers.set(name, delayMs, std::move(callback));
            },
            [this]() { ++this->terminateCount; },
            [this]() -> CN105Climate* { return &this->climate; },
            [this]() { ++this->abandonCount; }
        ) {
        fakeClockMs = 1000;

        InfoRequest settings("settings", "Settings", kSettingsCode, 3, 0);
        settings.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kSettingsCode); };
        this->scheduler.register_request(settings);

        InfoRequest standby("standby", "Standby", kStandbyCode, 3, kStandbySoftTimeoutMs);
        standby.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kStandbyCode); };
        this->scheduler.register_request(standby);

        InfoRequest status("status", "Status", kStatusCode, 3, 0);
        status.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kStatusCode); };
        this->scheduler.register_request(status);
    }

    void startCycle() {
        this->scheduler.send_next_after(0x00);
    }

    void advance(uint32_t ms) { this->timers.advance(ms); }

    // A reply, followed by the idle gap the scheduler waits before the next write.
    bool respond(uint8_t code) {
        const bool handled = this->scheduler.process_response(code);
        this->advance(kResponseGapMs);
        return handled;
    }

    bool fireTimeoutFor(uint8_t code) {
        return this->timers.fire(softTimeoutName(code));
    }

    CN105Climate climate;
    std::vector<uint8_t> sentCodes;
    std::vector<uint8_t> respondedCodes;
    FakeTimers timers;
    int terminateCount = 0;
    int abandonCount = 0;
    RequestScheduler scheduler;
};

}  // namespace

// ════════════════════════════════════════════════════════════════
// Normal cycle
// ════════════════════════════════════════════════════════════════

TEST(RequestScheduler, CycleSendsOneRequestPerReply) {
    SchedulerHarness harness;
    harness.startCycle();
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));

    EXPECT_TRUE(harness.respond(kSettingsCode));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));

    EXPECT_TRUE(harness.respond(kStandbyCode));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode, kStatusCode}));
    EXPECT_EQ(harness.terminateCount, 0);

    EXPECT_TRUE(harness.respond(kStatusCode));
    EXPECT_EQ(harness.terminateCount, 1);
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode, kStatusCode}));
}

TEST(RequestScheduler, UnmanagedCodeIsNotHandled) {
    SchedulerHarness harness;
    harness.startCycle();
    EXPECT_FALSE(harness.respond(0x77));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
}

// ════════════════════════════════════════════════════════════════
// Idle gap between a reply and the next write (#780)
// ════════════════════════════════════════════════════════════════

TEST(RequestScheduler, NextRequestWaitsForTheResponseGap) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.scheduler.process_response(kSettingsCode));

    const auto* timer = harness.timers.find(kNextAfterResponseTimer);
    ASSERT_NE(timer, nullptr) << "the next request must be deferred through a timer";
    EXPECT_EQ(timer->delayMs, kResponseGapMs);
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));

    harness.advance(kResponseGapMs - 1);
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode})) << "sent before the gap elapsed";

    harness.advance(1);
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));
    EXPECT_EQ(harness.timers.find(kNextAfterResponseTimer), nullptr);
}

TEST(RequestScheduler, EndOfCycleWaitsForTheResponseGap) {
    // send_next_after() also ends the cycle, and ending it can write the remote temperature
    // packet, so that write needs the same idle time.
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    ASSERT_TRUE(harness.respond(kStandbyCode));
    ASSERT_EQ(harness.sentCodes.back(), kStatusCode);

    ASSERT_TRUE(harness.scheduler.process_response(kStatusCode));
    EXPECT_EQ(harness.terminateCount, 0);

    harness.advance(kResponseGapMs - 1);
    EXPECT_EQ(harness.terminateCount, 0) << "cycle ended before the gap elapsed";

    harness.advance(1);
    EXPECT_EQ(harness.terminateCount, 1);
}

TEST(RequestScheduler, WithoutATimeoutCallbackTheNextRequestIsSentAtOnce) {
    std::vector<uint8_t> sentCodes;
    RequestScheduler scheduler([&sentCodes](uint8_t code) { sentCodes.push_back(code); return true; });
    InfoRequest settings("settings", "Settings", kSettingsCode, 3, 0);
    scheduler.register_request(settings);
    InfoRequest status("status", "Status", kStatusCode, 3, 0);
    scheduler.register_request(status);

    scheduler.send_next_after(0x00);
    ASSERT_TRUE(scheduler.process_response(kSettingsCode));

    EXPECT_EQ(sentCodes, (std::vector<uint8_t>{kSettingsCode, kStatusCode}));
}

// ════════════════════════════════════════════════════════════════
// Duplicate and unsolicited replies
// ════════════════════════════════════════════════════════════════

TEST(RequestScheduler, DuplicateReplyDoesNotSendAnotherRequest) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    ASSERT_EQ(harness.sentCodes.size(), 2u);

    EXPECT_TRUE(harness.respond(kSettingsCode));

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode}));
}

TEST(RequestScheduler, DuplicateReplyDuringTheGapDoesNotArmASecondSend) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.scheduler.process_response(kSettingsCode));   // gap timer armed
    ASSERT_NE(harness.timers.find(kNextAfterResponseTimer), nullptr);

    EXPECT_TRUE(harness.scheduler.process_response(kSettingsCode));   // duplicate, still inside the gap
    EXPECT_EQ(harness.timers.timers.size(), 1u);

    harness.advance(kResponseGapMs);

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode}));
}

TEST(RequestScheduler, ReplyBeforeAnyRequestIsIgnored) {
    SchedulerHarness harness;
    EXPECT_TRUE(harness.respond(kSettingsCode));
    EXPECT_TRUE(harness.sentCodes.empty());
    EXPECT_TRUE(harness.respondedCodes.empty());
    EXPECT_EQ(harness.terminateCount, 0);
}

TEST(RequestScheduler, ReplyForARequestThatIsNotTheCurrentOneIsIgnored) {
    SchedulerHarness harness;
    harness.startCycle();

    EXPECT_TRUE(harness.respond(kStatusCode));

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_TRUE(harness.respondedCodes.empty());
}

// ════════════════════════════════════════════════════════════════
// Soft timeout
// ════════════════════════════════════════════════════════════════

TEST(RequestScheduler, SoftTimeoutAbandonsThenAdvancesOnce) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    ASSERT_EQ(harness.sentCodes.back(), kStandbyCode);
    const auto* timer = harness.timers.find(softTimeoutName(kStandbyCode));
    ASSERT_NE(timer, nullptr);
    EXPECT_EQ(timer->delayMs, kStandbySoftTimeoutMs);

    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));

    EXPECT_EQ(harness.abandonCount, 1);
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode, kStatusCode}));
}

TEST(RequestScheduler, ReplyAfterSoftTimeoutIsIgnored) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));
    const std::vector<uint8_t> sentBeforeReply = harness.sentCodes;

    EXPECT_TRUE(harness.respond(kStandbyCode));

    EXPECT_EQ(harness.sentCodes, sentBeforeReply);
    EXPECT_EQ(harness.terminateCount, 0);
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode}));
}

TEST(RequestScheduler, TimerLeftOverFromAnAnsweredRequestDoesNothing) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    ASSERT_TRUE(harness.respond(kStandbyCode));
    const std::vector<uint8_t> sentBeforeTimer = harness.sentCodes;

    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));

    EXPECT_EQ(harness.abandonCount, 0);
    EXPECT_EQ(harness.sentCodes, sentBeforeTimer);
}

TEST(RequestScheduler, RepeatedSoftTimeoutsDisableTheRequest) {
    SchedulerHarness harness;
    for (int attempt = 0; attempt < 3; ++attempt) {
        harness.startCycle();
        ASSERT_TRUE(harness.respond(kSettingsCode));
        ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));
        ASSERT_TRUE(harness.respond(kStatusCode));
    }
    EXPECT_EQ(harness.abandonCount, 3);

    harness.sentCodes.clear();
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStatusCode}));
}

TEST(RequestScheduler, SoftTimeoutWithoutAbandonCallbackStillAdvances) {
    std::vector<uint8_t> sentCodes;
    std::vector<std::function<void()>> timeoutCallbacks;
    RequestScheduler scheduler(
        [&sentCodes](uint8_t code) { sentCodes.push_back(code); return true; },
        [&timeoutCallbacks](const std::string&, uint32_t, std::function<void()> callback) {
            timeoutCallbacks.push_back(std::move(callback));
        });
    InfoRequest standby("standby", "Standby", kStandbyCode, 3, kStandbySoftTimeoutMs);
    scheduler.register_request(standby);
    InfoRequest status("status", "Status", kStatusCode, 3, 0);
    scheduler.register_request(status);

    scheduler.send_next_after(0x00);
    ASSERT_EQ(timeoutCallbacks.size(), 1u);
    timeoutCallbacks[0]();

    EXPECT_EQ(sentCodes, (std::vector<uint8_t>{kStandbyCode, kStatusCode}));
}

TEST(RequestScheduler, ResetPendingMakesStaleSoftTimeoutHarmless) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));                      // standby now awaiting, timer armed
    ASSERT_NE(harness.timers.find(softTimeoutName(kStandbyCode)), nullptr);
    const std::vector<uint8_t> sentBefore = harness.sentCodes;

    harness.scheduler.reset_pending();                                // link dropped
    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));                // stale timer from the dead session

    EXPECT_EQ(harness.abandonCount, 0);                               // did not release anyone's claim
    EXPECT_EQ(harness.sentCodes, sentBefore);                         // did not continue the dead cycle
}

TEST(RequestScheduler, ResetPendingDuringTheGapDoesNotContinueTheDeadCycle) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.scheduler.process_response(kSettingsCode));   // gap timer armed, not yet fired
    ASSERT_NE(harness.timers.find(kNextAfterResponseTimer), nullptr);

    harness.scheduler.reset_pending();                                // link dropped inside the gap
    harness.advance(kResponseGapMs);                                  // the dead session's timer comes due

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_EQ(harness.terminateCount, 0);
}

TEST(RequestScheduler, StaleGapTimerDoesNotForkTheNewSession) {
    SchedulerHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.scheduler.process_response(kSettingsCode));   // gap timer armed for the old session

    harness.scheduler.reset_pending();                                // link dropped inside the gap
    harness.startCycle();                                             // new session: settings awaiting again
    ASSERT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kSettingsCode}));

    harness.advance(kResponseGapMs);                                  // the old session's timer comes due

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kSettingsCode}))
        << "stale gap timer sent a second request while the new session awaits a reply";

    EXPECT_TRUE(harness.respond(kSettingsCode));                      // the new session still advances normally
    EXPECT_EQ(harness.sentCodes.back(), kStandbyCode);
}

TEST(RequestScheduler, ResetPendingIgnoresRepliesFromTheDeadSession) {
    SchedulerHarness harness;
    harness.startCycle();
    harness.scheduler.reset_pending();

    EXPECT_TRUE(harness.respond(kSettingsCode));                      // managed, but not awaiting
    EXPECT_TRUE(harness.respondedCodes.empty());
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
}

TEST(RequestScheduler, ResetPendingKeepsFailureCountsAndDisabledState) {
    SchedulerHarness harness;
    for (int attempt = 0; attempt < 3; ++attempt) {
        harness.startCycle();
        ASSERT_TRUE(harness.respond(kSettingsCode));
        ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));
        ASSERT_TRUE(harness.respond(kStatusCode));
    }                                                                 // standby is now disabled

    harness.scheduler.reset_pending();
    harness.sentCodes.clear();
    harness.startCycle();
    ASSERT_TRUE(harness.respond(kSettingsCode));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStatusCode}));  // still skipped
}

TEST(RequestScheduler, CycleWorksNormallyAfterReset) {
    SchedulerHarness harness;
    harness.startCycle();
    harness.scheduler.reset_pending();
    harness.sentCodes.clear();

    harness.startCycle();
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_TRUE(harness.respond(kSettingsCode));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));
}

TEST(RequestScheduler, FailedSendDoesNotMarkAwaitingOrArmTimeout) {
    bool sendOk = false, responded = false;
    std::vector<std::string> timeouts;
    RequestScheduler scheduler(
        [&sendOk](uint8_t) { return sendOk; },
        [&timeouts](const std::string& n, uint32_t, std::function<void()>) { timeouts.push_back(n); });
    InfoRequest standby("standby", "Standby", kStandbyCode, 3, kStandbySoftTimeoutMs);
    standby.onResponse = [&responded](CN105Climate&) { responded = true; };
    scheduler.register_request(standby);

    scheduler.send_next_after(0x00);                       // send fails

    EXPECT_TRUE(timeouts.empty());                         // no timer for a request that never went out
    EXPECT_TRUE(scheduler.process_response(kStandbyCode)); // managed...
    EXPECT_FALSE(responded);                               // ...but not awaiting, so ignored
    EXPECT_TRUE(timeouts.empty());                         // and no gap timer armed either
}

TEST(RequestScheduler, FailedSendDoesNotConsumeTheIntervalSlot) {
    bool sendOk = false;
    std::vector<uint8_t> sent;
    RequestScheduler scheduler([&](uint8_t c) { if (sendOk) sent.push_back(c); return sendOk; });
    InfoRequest funcs("functions1", "Functions", 0x20, 3, 0, /*interval_ms=*/60000);
    scheduler.register_request(funcs);

    scheduler.send_next_after(0x00);                       // fails
    sendOk = true;
    scheduler.send_next_after(0x00);                       // must retry, not skip for the interval

    EXPECT_EQ(sent, (std::vector<uint8_t>{0x20}));
}

// ════════════════════════════════════════════════════════════════
// Scheduler + BusGate wired the way CN105Climate wires them
// ════════════════════════════════════════════════════════════════
//
// The send callback claims the gate with the request's code (buildAndSendInfoPacket()),
// the abandon callback releases an INFO_REQUEST claim (cn105.cpp constructor), and
// deliver() runs a reply through the gate first, then the scheduler
// (getDataFromResponsePacket()). These tests cover how the two interact, which neither
// the BusGate tests nor the scheduler-only tests can.

namespace {

using esphome::cn105::BusExpectedResponse;
using esphome::cn105::BusGate;
using esphome::cn105::BusRequestKind;
using esphome::cn105::BusResponse;

class GatedHarness {
public:
    GatedHarness()
        : scheduler(
            [this](uint8_t code) {  // mirrors buildAndSendInfoPacket()
                if (!this->gate.begin(BusRequestKind::INFO_REQUEST, BusExpectedResponse::DATA,
                                      fakeClockMs, BusGate::kReplyTimeoutMs, code)) {
                    return false;
                }
                this->sentCodes.push_back(code);
                return true;
            },
            [this](const std::string& name, uint32_t delayMs, std::function<void()> callback) {
                this->timers.set(name, delayMs, std::move(callback));
            },
            [this]() { ++this->terminateCount; },
            [this]() -> CN105Climate* { return &this->climate; },
            [this]() {  // mirrors the abandon callback in cn105.cpp
                ++this->abandonCount;
                if (this->gate.outstanding_kind() == BusRequestKind::INFO_REQUEST) {
                    this->gate.release();
                }
            }) {
        fakeClockMs = 1000;

        InfoRequest settings("settings", "Settings", kSettingsCode, 3, 0);
        settings.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kSettingsCode); };
        this->scheduler.register_request(settings);

        InfoRequest standby("standby", "Standby", kStandbyCode, 3, kStandbySoftTimeoutMs);
        standby.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kStandbyCode); };
        this->scheduler.register_request(standby);

        InfoRequest status("status", "Status", kStatusCode, 3, 0);
        status.onResponse = [this](CN105Climate&) { this->respondedCodes.push_back(kStatusCode); };
        this->scheduler.register_request(status);
    }

    void startCycle() { this->scheduler.send_next_after(0x00); }

    // Mirrors getDataFromResponsePacket(): the gate decides first, the scheduler second.
    // Returns false when the gate rejects the reply as stray. An accepted reply is followed
    // by the idle gap, so the next request (if any) is out when this returns.
    bool deliver(uint8_t code) {
        if (!this->gate.complete(BusResponse::DATA, fakeClockMs, code).has_value()) {
            return false;
        }
        const bool handled = this->scheduler.process_response(code);
        this->timers.advance(kResponseGapMs);
        return handled;
    }

    // Mirrors disconnectUART(): drop the claim and forget every in-flight request.
    void disconnect() {
        this->gate.release();
        this->scheduler.reset_pending();
    }

    bool fireTimeoutFor(uint8_t code) {
        return this->timers.fire(softTimeoutName(code));
    }

    CN105Climate climate;
    BusGate gate;
    std::vector<uint8_t> sentCodes;
    std::vector<uint8_t> respondedCodes;
    FakeTimers timers;
    int terminateCount = 0;
    int abandonCount = 0;
    RequestScheduler scheduler;
};

}  // namespace

// The bug this guards against: request A (standby) soft-times out, request B (status) claims
// the gate, then A's late reply arrives. Matching by type alone would let A's reply complete
// B's claim; B's real reply would then be dropped as "nobody is waiting" and the cycle would
// stall until the cycle timeout.
TEST(RequestSchedulerWithGate, LateReplyAfterSoftTimeoutDoesNotStealTheNextClaim) {
    GatedHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.deliver(kSettingsCode));                  // standby (0x09) now outstanding
    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));            // abandoned; status (0x06) claims the gate
    ASSERT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode, kStatusCode}));
    EXPECT_EQ(harness.abandonCount, 1);

    EXPECT_FALSE(harness.deliver(kStandbyCode));                  // A's late reply: rejected by the gate

    EXPECT_FALSE(harness.gate.is_idle(fakeClockMs));              // B's claim is intact
    EXPECT_EQ(harness.gate.outstanding_kind(), BusRequestKind::INFO_REQUEST);
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_EQ(harness.terminateCount, 0);

    EXPECT_TRUE(harness.deliver(kStatusCode));                    // B's real reply still completes the cycle
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode, kStatusCode}));
    EXPECT_EQ(harness.terminateCount, 1);
    EXPECT_TRUE(harness.gate.is_idle(fakeClockMs));
}

// A duplicate of an already-consumed reply must not complete the claim of the request
// that was sent after it.
TEST(RequestSchedulerWithGate, DuplicateReplyDoesNotCompleteTheNextClaim) {
    GatedHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.deliver(kSettingsCode));                  // standby (0x09) now outstanding

    EXPECT_FALSE(harness.deliver(kSettingsCode));                 // duplicate 0x02

    EXPECT_FALSE(harness.gate.is_idle(fakeClockMs));
    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode}));
    EXPECT_EQ(harness.respondedCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_TRUE(harness.deliver(kStandbyCode));                   // the real reply still works
    EXPECT_EQ(harness.sentCodes.back(), kStatusCode);
}

// Past the reply timeout the claim counts as lost: a late reply is ignored and the cycle
// does not advance (the firmware's cycle timeout takes over from there).
TEST(RequestSchedulerWithGate, ReplyAfterTheGateTimeoutIsIgnored) {
    GatedHarness harness;
    harness.startCycle();                                         // claim for 0x02
    fakeClockMs += BusGate::kReplyTimeoutMs;

    EXPECT_FALSE(harness.deliver(kSettingsCode));

    EXPECT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode}));
    EXPECT_TRUE(harness.respondedCodes.empty());
    EXPECT_EQ(harness.terminateCount, 0);
}

// Link drops mid-cycle, a new session starts, and leftovers of the dead session arrive:
// a stale soft-timeout timer and a late reply. Neither may disturb the new session's claim.
TEST(RequestSchedulerWithGate, DeadSessionLeftoversDoNotDisturbTheNewSession) {
    GatedHarness harness;
    harness.startCycle();
    ASSERT_TRUE(harness.deliver(kSettingsCode));                  // standby (0x09) outstanding, timer armed
    ASSERT_EQ(harness.timers.timers.size(), 1u);                  // only standby's soft timeout is left

    harness.disconnect();                                         // link dropped
    harness.startCycle();                                         // new session: 0x02 claims the gate
    ASSERT_EQ(harness.sentCodes, (std::vector<uint8_t>{kSettingsCode, kStandbyCode, kSettingsCode}));

    ASSERT_TRUE(harness.fireTimeoutFor(kStandbyCode));            // stale timer from the dead session
    EXPECT_EQ(harness.abandonCount, 0);                           // did not release the new claim
    EXPECT_EQ(harness.sentCodes.size(), 3u);                      // did not continue the dead cycle
    EXPECT_FALSE(harness.gate.is_idle(fakeClockMs));

    EXPECT_FALSE(harness.deliver(kStandbyCode));                  // late reply from the dead session
    EXPECT_FALSE(harness.gate.is_idle(fakeClockMs));              // new claim (0x02) intact

    EXPECT_TRUE(harness.deliver(kSettingsCode));                  // the new session proceeds normally
    EXPECT_EQ(harness.sentCodes.back(), kStandbyCode);
}
