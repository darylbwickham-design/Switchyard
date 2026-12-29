#pragma once

#include "rts.hpp"

#include <optional>
#include <string_view>

namespace sy::rts {
// A solo checkpoint is an ordered list of accepted human inputs. The same
// simulation regenerates AI, pathfinding, status timers and in-flight orders.
// This deliberately excludes camera, selection and networking state.
class OrderLog {
    using Word = std::uint32_t;
    struct Entry { int tick; Order order; };
    static constexpr Word version = 1, max_orders = 100'000, max_tick = 1'728'000;
    static Word digest(std::string_view bytes) {
        Word value=2166136261u;
        for (unsigned char c : bytes) value=(value^c)*16777619u;
        return value;
    }
    Word origin_{};
    std::vector<Entry> entries_;
    bool complete_{true};
    friend class Restore;
public:
    static constexpr std::size_t max_bytes = 28 + 24*max_orders;
    OrderLog() = default;
    explicit OrderLog(const World& fresh) : origin_(fresh.checksum()), complete_(fresh.state().tick==0) {}
    Word origin() const { return origin_; }
    bool issue(World& game, const Order& order, std::string& reason) {
        if (!game.issue(human,order,reason)) return false;
        if (entries_.size()==max_orders) complete_=false;
        else entries_.push_back({game.state().tick,order});
        return true;
    }
    std::string checkpoint(const World& game, std::string& reason) const {
        reason.clear();
        if (!complete_ || Word(game.state().tick)>max_tick) {
            reason = "Quicksaves support up to 24 hours and 100,000 accepted orders.";
            return {};
        }
        std::string bytes="SYRQ";
        const auto put = [&](Word word) {
            for (int shift=0; shift<32; shift+=8) bytes.push_back(char((word>>shift)&255u));
        };
        put(version); put(origin_); put(game.state().tick); put(game.checksum()); put(Word(entries_.size()));
        for (const auto& entry : entries_) {
            const auto& o=entry.order;
            put(entry.tick); put(Word(o.command)); put(o.actor);
            put(o.cell.x); put(o.cell.y); put(o.target);
        }
        put(digest(bytes));
        return bytes;
    }
};

class Restore {
    using Word = std::uint32_t;
    std::unique_ptr<World> trial_;
    OrderLog log_;
    Word goal_{}, expected_{};
    std::size_t position_{};
    bool ready_{};
public:
    bool begin(const Project& project, const Definition& def, std::string_view bytes, std::string& why) {
        *this = {};
        why.clear();
        const auto invalid = [&] { why = "Quicksave is damaged or belongs to another version."; return false; };
        if (bytes.size()<28 || bytes.size()>OrderLog::max_bytes || !bytes.starts_with("SYRQ")) return invalid();
        std::size_t cursor = 4;
        const auto read = [&] {
            Word word = 0;
            for (int shift=0; shift<32; shift+=8) word|=Word(static_cast<unsigned char>(bytes[cursor++]))<<shift;
            return word;
        };
        if (read()!=OrderLog::version) return invalid();
        log_.origin_=read();
        goal_=read();
        expected_=read();
        const auto count=read();
        if (goal_>OrderLog::max_tick || count>OrderLog::max_orders || bytes.size()!=28+24*count) return invalid();
        Word previous=0;
        for (Word index=0; index<count; ++index) {
            const Word tick=read(), action=read(), actor=read(), x=read(), y=read(), target=read();
            if (tick<previous || tick>goal_ || action>Word(Command::cancel) || x>65535 || y>65535) return invalid();
            log_.entries_.push_back({int(tick),{Command(action),actor,{int(x),int(y)},target}});
            previous=tick;
        }
        if (read()!=OrderLog::digest(bytes.substr(0,bytes.size()-4))) return invalid();
        auto fresh=std::make_unique<World>(project,def);
        if (def.duel || fresh->checksum()!=log_.origin_) {
            why="Quicksave belongs to another map or ruleset.";
            return false;
        }
        trial_=std::move(fresh);
        return true;
    }
    int progress() const { return trial_ && goal_ ? int(100u*Word(trial_->state().tick)/goal_) : 0; }
    bool ready() const { return ready_; }
    // One simulation tick or one accepted order per call. The caller can
    // cancel or time-slice reconstruction without changing the current game.
    bool advance(std::string& why) {
        if (!trial_) { why="No quicksave loaded."; return false; }
        if (ready_) return true;
        const auto fail = [&] { trial_.reset(); return false; };
        const auto& f=trial_->state();
        if (position_<log_.entries_.size() && log_.entries_[position_].tick==f.tick) {
            if (!trial_->issue(human,log_.entries_[position_].order,why)) return fail();
            ++position_;
        } else if (Word(f.tick)<goal_) {
            if (f.result!=Result::playing) { why="Match ended before the saved tick."; return fail(); }
            trial_->step();
        } else {
            if (position_!=log_.entries_.size() || trial_->checksum()!=expected_) {
                why="Quicksave simulation differed. Current match retained.";
                return fail();
            }
            ready_=true;
        }
        return true;
    }
    bool commit(std::unique_ptr<World>& game, OrderLog& log) {
        if (!ready_) return false;
        game=std::move(trial_);
        log=std::move(log_);
        ready_=false;
        return true;
    }
};
} // namespace sy::rts
