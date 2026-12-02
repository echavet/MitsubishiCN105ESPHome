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
// reply shows it). A reply with a mode or setpoint that neither the request nor the
// state from before it explains is FOREIGN, and the caller then stops band control.
// So is a head that still does not show a request after READBACK_RETRIES repeats:
// band control never guesses that a setpoint it did not ask for is the head's limit.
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
    HeatCoolReadback settings_report(const char *mode, float target, uint32_t now, uint32_t poll_ms) {
        if (drive_ == HeatCoolDrive::NONE || mode == nullptr) return HeatCoolReadback::OURS;
        const bool valid = std::isfinite(target);
        const auto same = [&](const char *known) { return known != nullptr && std::strcmp(mode, known) == 0; };
        // A reply without a setpoint cannot contradict one, and neither can a setpoint
        // that was never read.
        const auto shows = [&](const char *known_mode, float known_target) {
            return same(known_mode) && (!valid || !std::isfinite(known_target) || target == known_target);
        };
        if (!awaiting_) {
            if (seen_mode_ == nullptr) return HeatCoolReadback::OURS;
            if (!shows(seen_mode_, seen_target_)) return HeatCoolReadback::FOREIGN;
            if (valid && !std::isfinite(seen_target_)) {
                // The first setpoint the head shows in this mode. After a request it has
                // to be the requested one.
                if (std::isfinite(last_target_) && target != last_target_) return HeatCoolReadback::FOREIGN;
                seen_target_ = last_target_ = target;
            }
            return HeatCoolReadback::OURS;
        }
        if (!written_) {
            // Nothing has left yet, so the reply shows what the request is about to replace.
            if (user_request_) {
                // Home Assistant asked for that. The reply is the state from before the request.
                if (!same(seen_mode_)) seen_target_ = NAN;
                seen_mode_ = mode;
                if (valid) seen_target_ = target;
                return HeatCoolReadback::OURS;
            }
            // Band control on its own must not replace a state it has not seen.
            if (seen_mode_ != nullptr && !shows(seen_mode_, seen_target_)) return HeatCoolReadback::FOREIGN;
            if (valid && !std::isfinite(seen_target_)) seen_target_ = target;
            return HeatCoolReadback::OURS;
        }
        const bool requested_mode = same(heat_cool_mode_name(drive_));
        if (requested_mode && valid && target == last_target_) return settle(target);
        if (seen_mode_ == nullptr) {
            // Requested without a known state: the first reply that differs is the
            // state from before the request.
            seen_mode_ = mode;
            seen_target_ = target;
        } else if (valid && !std::isfinite(seen_target_) && (requested_mode || same(seen_mode_))) {
            seen_target_ = target;
        }
        // A reply can predate the request or show it applied in part, the mode or the
        // setpoint first. Every value in such a reply is one the head had or was sent.
        // Anything else was chosen by someone else.
        const bool known_mode = requested_mode || same(seen_mode_) || same(prior_mode_);
        const bool known_target = !valid || target == last_target_ || target == seen_target_ ||
                                  (prior_mode_ != nullptr && target == prior_target_);
        if (!known_mode || !known_target) {
            resend_ = false;
            return HeatCoolReadback::FOREIGN;
        }
        if (queued_ || resend_ || !elapsed(now - sent_ms_, poll_ms)) return HeatCoolReadback::OURS;
        if (retries_ > 0) {
            --retries_;
            resend_ = true;
            return HeatCoolReadback::OURS;
        }
        // The head has the mode and shows no setpoint to compare: carry on without one.
        if (requested_mode && !valid) return settle(NAN);
        // It keeps its own mode or setpoint. Follow the head instead of asking forever.
        return HeatCoolReadback::FOREIGN;
    }

    /// A settings reply that shows the head off.
    /// @return true when a written request has had its time: the head was not switched
    ///         on, or was switched off again, and band control has nothing left to wait for
    bool off_report(uint32_t now, uint32_t poll_ms) const {
        return awaiting_ && written_ && !queued_ && elapsed(now - sent_ms_, poll_ms);
    }

    /// The mode and setpoint the head last reported, before Home Assistant takes band
    /// control. A reply that shows them again after the request is not a remote's choice.
    /// @param target        NaN when no setpoint is known
    /// @param command_age   time since a power, mode or setpoint command was last written
    ///                      to the head. A recent one may not show in that report yet, so
    ///                      the state from before the request is then learned from the
    ///                      first reply instead.
    void observed(const char *mode, float target, uint32_t command_age, uint32_t poll_ms) {
        if (drive_ != HeatCoolDrive::NONE || !elapsed(command_age, poll_ms)) return;
        seen_mode_ = mode;
        seen_target_ = target;
    }

    /// Takes over the drive a head already runs, after a reboot or a reconnect.
    /// @param target  NaN when the reply carries no setpoint of its own
    void adopt(const char *mode, float target, uint32_t now) {
        if (drive_ != HeatCoolDrive::NONE || mode == nullptr) return;
        if (std::strcmp(mode, "HEAT") == 0) drive_ = HeatCoolDrive::HEAT;
        else if (std::strcmp(mode, "COOL") == 0) drive_ = HeatCoolDrive::COOL;
        else if (std::strcmp(mode, "AUTO") == 0) drive_ = HeatCoolDrive::AUTO;
        else return;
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

    /// The connection to the head was set up again. A request from Home Assistant that
    /// has not been written still stands. Everything else is read from the head again:
    /// the caller drops a queued repeat, so nothing would be left to end that request.
    void reconnected() {
        if (!(awaiting_ && user_request_ && !written_)) *this = {};
    }

    /// The head turned out to report half degrees. A setpoint learned in whole degrees
    /// is a coarser reading of the same one, not a different one.
    void precision_changed() {
        seen_target_ = prior_target_ = NAN;
        if (!awaiting_) last_target_ = NAN;
    }

    /// The last returned command is still waiting to be written.
    bool queued() const { return queued_; }

    /// A written request from Home Assistant has not been confirmed or given up. It can
    /// start from OFF, DRY or FAN, so until then a reply can show a state band control
    /// does not run in, such as the power without the mode.
    bool in_flight() const { return awaiting_ && written_ && user_request_; }

    /// The packet that carries the last returned command has been written.
    /// @param target  the setpoint a reply shows for the bytes that were written. The
    ///                encoding can change between the decision and the write.
    void transmitted(uint32_t now, float target = NAN) {
        if (!queued_) return;
        queued_ = false;
        written_ = true;
        sent_ms_ = now;
        if (std::isfinite(target)) last_target_ = target;
    }

    /// @param pending          a command is queued or being written
    /// @param user_command     Home Assistant selected HEAT_COOL or edited the band
    /// @param direction_reply  called for the 0x09 reply of a poll
    /// @param quantize         the setpoint the head reports back for a requested one
    template <typename Quantize>
    std::optional<HeatCoolCommand> update(float room, float low, float high, bool pending, bool user_command,
                                          bool direction_reply, uint32_t now, uint32_t poll_ms, Quantize quantize) {
        expire_direction(now, poll_ms);
        if (!std::isfinite(low) || !std::isfinite(high) || low > high) return std::nullopt;
        if (!user_command) {
            if (pending || awaiting_direction_ || drive_ == HeatCoolDrive::NONE || !std::isfinite(room))
                return std::nullopt;
            if (resend_) {
                resend_ = false;
                queued_ = true;
                return HeatCoolCommand{drive_, last_target_};
            }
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
        if (!user_command && !changed && last_target_ == target) return std::nullopt;
        // A written request this one overtakes can still show up in a reply.
        if (awaiting_ && written_) {
            prior_mode_ = heat_cool_mode_name(drive_);
            prior_target_ = last_target_;
        } else if (!awaiting_) {
            prior_mode_ = nullptr;
        }
        if (changed) {
            drive_ = next;
            switched_ms_ = now;
        }
        last_target_ = target;
        awaiting_ = queued_ = true;
        written_ = resend_ = false;
        user_request_ = user_command;
        retries_ = READBACK_RETRIES;
        return HeatCoolCommand{next, setpoint};
    }

    std::optional<HeatCoolCommand> update(float room, float low, float high, bool pending, bool user_command,
                                          bool direction_reply, uint32_t now, uint32_t poll_ms) {
        return update(room, low, high, pending, user_command, direction_reply, now, poll_ms,
                      [](float setpoint) { return setpoint; });
    }

 private:
    static constexpr float SWITCH_MARGIN = 0.5f;
    static constexpr uint32_t MIN_DWELL_MS = 10 * 60 * 1000;
    static constexpr uint32_t READBACK_MS = 10 * 1000;
    static constexpr uint8_t READBACK_RETRIES = 2;
    static constexpr uint32_t DIRECTION_TIMEOUT_MS = 60 * 1000;
    // Time for a reply to show a written request: three poll intervals, ten seconds
    // on a typical installation. Earlier replies can predate the request.
    static bool elapsed(uint32_t age, uint32_t poll_ms) { return age >= READBACK_MS && age / 3 >= poll_ms; }
    HeatCoolReadback settle(float target) {
        seen_mode_ = heat_cool_mode_name(drive_);
        seen_target_ = target;
        prior_mode_ = nullptr;
        awaiting_ = queued_ = written_ = resend_ = false;
        return HeatCoolReadback::OURS;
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
    bool queued_ = false;              // ... and its packet has not been written
    bool written_ = false;             // ... and it has been written at least once
    bool user_request_ = false;        // ... and Home Assistant asked for it
    bool resend_ = false;              // the next automatic update repeats the last request
    uint8_t retries_ = 0;
    uint32_t last_report_ms_ = 0;
    uint32_t switched_ms_ = 0;
    uint32_t sent_ms_ = 0;
    float last_target_ = NAN;           // setpoint of the last request, as the head reports it
    const char *seen_mode_ = nullptr;   // last mode and setpoint the head reported and we accepted
    float seen_target_ = NAN;
    const char *prior_mode_ = nullptr;  // written request that was replaced before a reply showed it
    float prior_target_ = NAN;
};

}  // namespace cn105_protocol
