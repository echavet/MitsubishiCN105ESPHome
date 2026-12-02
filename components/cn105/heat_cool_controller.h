#pragma once

#include "cn105_protocol.h"

namespace cn105_protocol {

/// Hardware AUTO inside the band lets the head follow its shared outdoor unit.
/// An explicit HEAT or COOL request outside the band drives it toward the nearest edge.
enum class HeatCoolDrive : uint8_t { NONE, AUTO, HEAT, COOL };

/// Drive for a HEAT_COOL band [low, high].
/// - Entering: explicit HEAT/COOL when the room is `margin` past an edge, AUTO otherwise.
/// - AUTO -> HEAT/COOL once the room is `margin` past an edge and hardware AUTO is not
///   already running toward the band.
/// - HEAT/COOL -> AUTO once the room is back inside the band and the explicit drive
///   has run for `min_dwell_ms`. An explicit mode keeps the outdoor unit in its
///   direction even while idle, blocking heads that want the other one.
/// @param room            Room temperature (NaN when unknown)
/// @param current         Drive in force, NONE when entering HEAT_COOL
/// @param auto_dir        Direction hardware AUTO reports (only read in AUTO)
/// @param last_switch_ms  millis() of the last drive change
/// @return the drive to run (never NONE)
inline HeatCoolDrive heat_cool_drive(
    float room, float low, float high, HeatCoolDrive current, AutoDirection auto_dir,
    uint32_t now_ms, uint32_t last_switch_ms, float margin, uint32_t min_dwell_ms
) {
    if (std::isnan(room)) {
        return current == HeatCoolDrive::NONE ? HeatCoolDrive::AUTO : current;
    }
    const bool too_cold = room <= low - margin;
    const bool too_warm = room >= high + margin;
    const bool dwelled = static_cast<uint32_t>(now_ms - last_switch_ms) >= min_dwell_ms;
    switch (current) {
    case HeatCoolDrive::NONE:
        if (too_cold) return HeatCoolDrive::HEAT;
        if (too_warm) return HeatCoolDrive::COOL;
        return HeatCoolDrive::AUTO;
    case HeatCoolDrive::AUTO:
        if (too_cold && auto_dir != AutoDirection::HEAT) return HeatCoolDrive::HEAT;
        if (too_warm && auto_dir != AutoDirection::COOL) return HeatCoolDrive::COOL;
        return HeatCoolDrive::AUTO;
    case HeatCoolDrive::HEAT:
        return (dwelled && room >= low) ? HeatCoolDrive::AUTO : HeatCoolDrive::HEAT;
    case HeatCoolDrive::COOL:
        return (dwelled && room <= high) ? HeatCoolDrive::AUTO : HeatCoolDrive::COOL;
    }
    return current;
}

/// Single setpoint for hardware AUTO inside a HEAT_COOL band: the band edge on the
/// side AUTO is running (low while heating, high while cooling), so following the
/// outdoor unit's direction idles anywhere in the band. Before AUTO has reported a
/// direction, the midpoint keeps any first move inside the band.
/// @param last_dir  Last direction AUTO reported (UNKNOWN until it reports one)
inline float heat_cool_auto_setpoint(float low, float high, AutoDirection last_dir) {
    if (last_dir == AutoDirection::HEAT) return low;
    if (last_dir == AutoDirection::COOL) return high;
    return (low + high) / 2.0f;
}

struct HeatCoolCommand {
    HeatCoolDrive drive;
    float setpoint;
};

inline const char *heat_cool_mode_name(HeatCoolDrive drive) {
    if (drive == HeatCoolDrive::HEAT) return "HEAT";
    if (drive == HeatCoolDrive::COOL) return "COOL";
    return "AUTO";
}

/// Who chose the mode and setpoint a settings reply carries: band control, or the remote
/// or another controller. (Not EXTERNAL: the ESP8266 Arduino core defines that as a macro.)
enum class HeatCoolReadback : uint8_t { OURS, FOREIGN };

// One instance per indoor head. The caller supplies the monotonic clock and the
// band in heat-pump degrees Celsius. Only returned commands go into wantedSettings,
// and they never carry power.
//
// The IR remote and other controllers stay in charge. A request passes three stages:
// decided (update() returned it), written (transmitted()) and confirmed (a settings
// reply shows it). A complete older state can arrive while a write is being applied.
// Wait for the requested pair without retransmitting: even the exact old pair can
// have been deliberately restored by IR. An unexplained pair releases immediately.
// An automatic command that is still not shown at the deadline, while the head keeps
// showing the state from before it, is given up without a release: band control
// keeps that state, does not repeat the command, and accepts it if it shows up late.
class HeatCoolController {
 public:
    HeatCoolDrive drive() const { return drive_; }

    void direction_report(AutoDirection direction, uint32_t now, uint32_t poll_ms) {
        expire_direction(now, poll_ms);
        direction_ = direction;
        if (direction != AutoDirection::UNKNOWN) last_edge_ = direction;
        last_report_ms_ = now;
        direction_live_ = true;
        awaiting_direction_ = false;
    }

    /// A settings reply from a running head.
    /// @param target  the setpoint in the reply, NaN when the reply carries none of its own
    /// @param coarse  only whole degrees in this reply from a known half-degree head
    HeatCoolReadback settings_report(const char *mode, float target, uint32_t now, uint32_t poll_ms,
                                     bool coarse = false, bool isee = false) {
        if (drive_ == HeatCoolDrive::NONE || mode == nullptr) return HeatCoolReadback::OURS;
        const bool valid = std::isfinite(target);
        // A mode SET encodes a plain mode. Only the pre-write report can include i-See.
        const auto shows = [&](const char *known_mode, float known_target, bool known_isee = false) {
            return known_mode != nullptr && isee == known_isee && std::strcmp(mode, known_mode) == 0 &&
                   (!valid || !std::isfinite(known_target) || target == (coarse ? std::trunc(known_target) : known_target));
        };
        if (awaiting_ && written_ && valid && !coarse && shows(heat_cool_mode_name(drive_), last_target_)) {
            confirm(heat_cool_mode_name(drive_), target);
            return HeatCoolReadback::OURS;
        }
        if (late_mode_ != nullptr && late_expired(now - late_ms_, poll_ms)) late_mode_ = nullptr;
        if (!awaiting_ && late_mode_ != nullptr && valid && !coarse && shows(late_mode_, late_target_)) {
            // A command given up at its deadline was applied after all.
            drive_ = drive_named(late_mode_);
            switched_ms_ = now;
            last_target_ = late_target_;
            confirm(late_mode_, target);
            return HeatCoolReadback::OURS;
        }
        // Learn an unknown baseline only before transmission. A later unknown value
        // might have been chosen with the remote.
        if (seen_mode_ == nullptr && !written_) {
            seen_mode_ = mode;
            seen_isee_ = isee;
        }
        if (shows(seen_mode_, seen_target_, seen_isee_)) {
            if (valid && !std::isfinite(seen_target_) && !written_) {
                seen_target_ = target;
                if (!awaiting_) last_target_ = target;
            }
        } else {
            const bool possible_late_reply = awaiting_ && written_ &&
                (seen_mode_ == nullptr || shows(prior_mode_, prior_target_) ||
                 ((!valid || coarse) && shows(heat_cool_mode_name(drive_), last_target_)));
            if (!possible_late_reply) return HeatCoolReadback::FOREIGN;
        }
        if (awaiting_ && written_ && readback_expired(now - sent_ms_, poll_ms)) {
            const bool unchanged = shows(seen_mode_, seen_target_, seen_isee_);
            if (!unchanged || !give_up(now)) return HeatCoolReadback::FOREIGN;
        }
        return HeatCoolReadback::OURS;
    }

    /// The deadline of a written automatic command passed without a settings reply that
    /// shows it. Keep the state confirmed before it and do not repeat it. A request from
    /// Home Assistant is not given up this way: it ends band control, so the user sees
    /// what the head does.
    /// @return false when there is nothing band control can keep
    bool give_up(uint32_t now) {
        if (!awaiting_ || !written_ || user_request_) return false;
        const HeatCoolDrive kept = drive_named(seen_mode_);
        if (kept == HeatCoolDrive::NONE || !std::isfinite(seen_target_)) return false;
        late_mode_ = heat_cool_mode_name(drive_);
        late_target_ = last_target_;
        late_ms_ = now;
        suppressed_ = HeatCoolCommand{drive_, last_target_};
        drive_ = kept;
        switched_ms_ = now;
        last_target_ = seen_target_;
        awaiting_ = written_ = false;
        prior_mode_ = nullptr;
        return true;
    }

    /// What a restart needs to resume: the mode and setpoint last confirmed, and an
    /// automatic command written after it that the head has not shown (not repeated
    /// after the restart, accepted if it shows up). Empty without band control, and
    /// while a request from Home Assistant is unconfirmed.
    struct Confirmed {
        const char *mode;
        float target;
        bool isee;
        const char *late_mode;  // accepted if it shows up
        float late_target;
        const char *held_mode;  // not decided again until the decision changes
        float held_target;
    };
    std::optional<Confirmed> confirmed() const {
        if (drive_ == HeatCoolDrive::NONE || seen_mode_ == nullptr || !std::isfinite(seen_target_)) return std::nullopt;
        if (!awaiting_) {
            const char *held = suppressed_ ? heat_cool_mode_name(suppressed_->drive) : nullptr;
            return Confirmed{seen_mode_, seen_target_, seen_isee_, late_mode_, late_target_,
                             held, suppressed_ ? suppressed_->setpoint : NAN};
        }
        if (written_ && !user_request_) {
            const char *pending = heat_cool_mode_name(drive_);
            return Confirmed{seen_mode_, seen_target_, seen_isee_, pending, last_target_, pending, last_target_};
        }
        return std::nullopt;
    }

    /// Start from a confirmed state kept across a reconnect or a restart. The next
    /// settings reply checks it like any other.
    void resume(const Confirmed &state, uint32_t now) {
        *this = {};
        adopt(state.mode, state.target, now);
        if (drive_ == HeatCoolDrive::NONE) return;
        seen_isee_ = state.isee;
        const HeatCoolDrive held = drive_named(state.held_mode);
        if (held != HeatCoolDrive::NONE && std::isfinite(state.held_target))
            suppressed_ = HeatCoolCommand{held, state.held_target};
        const HeatCoolDrive late = drive_named(state.late_mode);
        if (late == HeatCoolDrive::NONE || !std::isfinite(state.late_target)) return;
        late_mode_ = heat_cool_mode_name(late);
        late_target_ = state.late_target;
        late_ms_ = now;
    }

    /// An explicit switch-on may still see the OFF from before its write.
    bool off_report(uint32_t now, uint32_t poll_ms) const {
        return awaiting_ && written_ && readback_expired(now - sent_ms_, poll_ms);
    }

    /// The mode and setpoint the head last reported, before Home Assistant takes band
    /// control. An unchanged reply is ambiguous until the readback deadline.
    /// @param target        NaN when no setpoint is known
    /// @param command_age   time since a power, mode or setpoint command was last written
    ///                      to the head. A recent write may not show in the cache yet.
    void observed(const char *mode, float target, uint32_t command_age, uint32_t poll_ms, bool isee = false) {
        if (drive_ != HeatCoolDrive::NONE || !readback_expired(command_age, poll_ms)) return;
        seen_mode_ = mode;
        seen_target_ = target;
        seen_isee_ = isee;
    }

    /// Seed the drive from a confirmed state retained across a reconnect.
    /// @param target  NaN when the reply carries no setpoint of its own
    void adopt(const char *mode, float target, uint32_t now) {
        if (drive_ != HeatCoolDrive::NONE) return;
        drive_ = drive_named(mode);
        if (drive_ == HeatCoolDrive::NONE) return;
        switched_ms_ = now;
        last_target_ = target;
        seen_mode_ = heat_cool_mode_name(drive_);
        seen_target_ = target;
        // The settings reply precedes the 0x09 reply of the same poll. Deciding without
        // the direction would move an in-band AUTO setpoint to the midpoint, or leave a
        // working AUTO for an explicit mode, and take it back one poll later.
        awaiting_direction_ = true;
        last_report_ms_ = now;
    }

    /// Revalidate the last confirmed pair on reconnect. Keep an unsent HA request.
    /// A written automatic command that is still unconfirmed is not repeated: the new
    /// session starts from the state before it, and accepts the command if it shows up.
    void reconnected(uint32_t now) {
        if (awaiting_ && user_request_ && !written_) return;
        const auto state = confirmed();
        *this = {};
        if (state) resume(*state, now);
    }

    /// A written request from Home Assistant has not been confirmed or given up. It can
    /// start from OFF, DRY or FAN, so until then a reply can show a state band control
    /// does not run in, such as the power without the mode.
    bool in_flight() const { return awaiting_ && written_ && user_request_; }
    bool awaiting_readback() const { return awaiting_ && written_; }

    /// The packet that carries the last returned command has been written.
    /// @param target  the setpoint a reply shows for the bytes that were written. The
    ///                encoding can change between the decision and the write.
    void transmitted(uint32_t now, float target = NAN) {
        if (!awaiting_ || written_) return;
        written_ = true;
        sent_ms_ = now;
        if (std::isfinite(target)) last_target_ = target;
    }

    /// @param pending          a command is queued or being written
    /// @param user_command     Home Assistant selected HEAT_COOL or edited the band
    /// @param direction_reply  the latest telemetry included a direction reply
    /// @param quantize         the setpoint the head reports back for a requested one
    template <typename Quantize>
    std::optional<HeatCoolCommand> next_command(float room, float low, float high, bool pending, bool user_command,
                                                bool direction_reply, uint32_t now, uint32_t poll_ms, Quantize quantize) {
        expire_direction(now, poll_ms);
        if (!std::isfinite(low) || !std::isfinite(high) || low > high) return std::nullopt;
        if (!user_command) {
            if (pending || awaiting_direction_ || drive_ == HeatCoolDrive::NONE || !std::isfinite(room))
                return std::nullopt;
            if (awaiting_) return std::nullopt;
            // The room reply precedes the 0x09 reply. Leaving AUTO on the direction of
            // the previous poll could pick HEAT just as AUTO starts to heat.
            if (drive_ == HeatCoolDrive::AUTO && direction_live_ && !direction_reply) return std::nullopt;
        }
        const auto next = heat_cool_drive(room, low, high, drive_, direction_, now, switched_ms_,
                                          SWITCH_MARGIN, user_command ? 0 : MIN_DWELL_MS);
        const bool changed = next != drive_;
        float setpoint = heat_cool_auto_setpoint(low, high, last_edge_);
        if (next == HeatCoolDrive::HEAT) setpoint = low;
        if (next == HeatCoolDrive::COOL) setpoint = high;
        const float target = quantize(setpoint);
        if (suppressed_ && !user_command && suppressed_->drive == next && suppressed_->setpoint == target)
            return std::nullopt;  // given up at its deadline: wait for a different decision
        // Only a decision on a complete poll (room and direction) ends that wait. A room
        // reply alone can see an expired direction after a link drop.
        if (user_command || direction_reply) suppressed_.reset();
        if (!user_command && !changed && last_target_ == target) return std::nullopt;
        return HeatCoolCommand{next, setpoint};
    }

    void requested(HeatCoolDrive next, float target, bool user_command, uint32_t now) {
        // A written request this one overtakes can still show up in a reply.
        if (awaiting_ && written_) {
            prior_mode_ = heat_cool_mode_name(drive_);
            prior_target_ = last_target_;
        } else if (!awaiting_) {
            prior_mode_ = late_mode_;
            prior_target_ = late_target_;
        }
        late_mode_ = nullptr;
        suppressed_.reset();
        if (next != drive_) {
            drive_ = next;
            switched_ms_ = now;
        }
        last_target_ = target;
        awaiting_ = true;
        written_ = false;
        user_request_ = user_command;
    }

    template <typename Quantize>
    std::optional<HeatCoolCommand> update(float room, float low, float high, bool pending, bool user_command,
                                          bool direction_reply, uint32_t now, uint32_t poll_ms, Quantize quantize) {
        auto command = next_command(room, low, high, pending, user_command, direction_reply, now, poll_ms, quantize);
        if (command) requested(command->drive, quantize(command->setpoint), user_command, now);
        return command;
    }

    std::optional<HeatCoolCommand> update(float room, float low, float high, bool pending, bool user_command,
                                          bool direction_reply, uint32_t now, uint32_t poll_ms) {
        return update(room, low, high, pending, user_command, direction_reply, now, poll_ms,
                      [](float setpoint) { return setpoint; });
    }

    // Allow at least ten seconds and three poll intervals, without overflowing poll_ms * 3.
    static bool readback_expired(uint32_t age, uint32_t poll_ms) { return age >= READBACK_MS && age / 3 >= poll_ms; }
    // A given-up command is still accepted for two minutes and six poll intervals. Later,
    // the same mode and setpoint are a choice made with the remote.
    static bool late_expired(uint32_t age, uint32_t poll_ms) { return age >= LATE_ECHO_MS && age / 6 >= poll_ms; }

 private:
    static constexpr float SWITCH_MARGIN = 0.5f;
    static constexpr uint32_t MIN_DWELL_MS = 10 * 60 * 1000;
    static constexpr uint32_t READBACK_MS = 10 * 1000;
    static constexpr uint32_t LATE_ECHO_MS = 2 * 60 * 1000;
    static constexpr uint32_t DIRECTION_TIMEOUT_MS = 60 * 1000;
    static HeatCoolDrive drive_named(const char *mode) {
        if (mode == nullptr) return HeatCoolDrive::NONE;
        if (std::strcmp(mode, "HEAT") == 0) return HeatCoolDrive::HEAT;
        if (std::strcmp(mode, "COOL") == 0) return HeatCoolDrive::COOL;
        if (std::strcmp(mode, "AUTO") == 0) return HeatCoolDrive::AUTO;
        return HeatCoolDrive::NONE;
    }
    void confirm(const char *mode, float target) {
        seen_mode_ = mode;
        seen_isee_ = false;
        seen_target_ = target;
        awaiting_ = written_ = false;
        prior_mode_ = late_mode_ = nullptr;
        suppressed_.reset();
    }
    void expire_direction(uint32_t now, uint32_t poll_ms) {
        // Allow three slow poll cycles, with a one-minute floor on typical installations.
        const uint32_t age = now - last_report_ms_;
        if (age >= DIRECTION_TIMEOUT_MS && age / 3 >= poll_ms) {
            direction_ = last_edge_ = AutoDirection::UNKNOWN;
            direction_live_ = false;
            awaiting_direction_ = false;
        }
    }

    HeatCoolDrive drive_ = HeatCoolDrive::NONE;
    AutoDirection direction_ = AutoDirection::UNKNOWN;
    AutoDirection last_edge_ = AutoDirection::UNKNOWN;
    bool direction_live_ = false;      // the head answers 0x09
    bool awaiting_direction_ = false;  // adopted a running drive, no 0x09 reply since
    bool awaiting_ = false;            // the last request is not confirmed by a settings reply
    bool written_ = false;             // ... and it has been written at least once
    bool user_request_ = false;        // ... and Home Assistant asked for it
    uint32_t last_report_ms_ = 0;
    uint32_t switched_ms_ = 0;
    uint32_t sent_ms_ = 0;
    float last_target_ = NAN;           // setpoint of the last request, as the head reports it
    const char *seen_mode_ = nullptr;   // last mode and setpoint the head reported and we accepted
    bool seen_isee_ = false;
    float seen_target_ = NAN;
    const char *prior_mode_ = nullptr;  // written request that was replaced before a reply showed it
    float prior_target_ = NAN;
    const char *late_mode_ = nullptr;   // automatic command given up at its deadline, accepted if it shows up
    float late_target_ = NAN;
    uint32_t late_ms_ = 0;
    std::optional<HeatCoolCommand> suppressed_;  // ... and not decided again until the decision changes
};

}  // namespace cn105_protocol
