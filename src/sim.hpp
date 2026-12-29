#pragma once

#include "model.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace sy {

namespace rules { struct State; }

// Platform-neutral attachment point. The adapter and any code modules stay
// outside the simulation library. A copied session forks its driver on write.
class CampaignRuleDriver {
public:
    virtual ~CampaignRuleDriver() = default;
    virtual std::shared_ptr<CampaignRuleDriver> clone() const = 0;
    virtual const rules::State& state() const noexcept = 0;
    virtual Outcome evaluate(const Snapshot& frame, std::uint8_t interval_feeds,
                             std::span<std::uint8_t> blocked, bool& changed) = 0;
};

// Euclidean cells. The crawler's range is for repairs.
int action_range(Actor actor) noexcept;
int action_range(const Project& project, Actor actor) noexcept;

enum class OrderType { feeds, move, attack, repair, stop, release_wave };
struct RecordedOrder {
    int tick{};
    OrderType type{};
    std::uint32_t actor{};
    std::uint32_t target{}; // entity ID, or a feed mask for a power order
    Cell destination{};
};

struct Replay {
    int end_tick{};
    std::uint32_t expected_checksum{};
    std::vector<RecordedOrder> inputs; // submission order, including same-tick actions
};

// A session owns a frozen copy of its project. Orders are accepted at the
// current tick boundary, even when paused. No wall clock or render state here.
class Session {
public:
    explicit Session(Project project);
    const Project& project() const noexcept { return project_; }
    const Snapshot& snapshot() const noexcept { return frame_; }
    bool has_campaign_rules() const noexcept { return bool(campaign_); }
    const rules::State* campaign_state() const noexcept { return campaign_ ? &campaign_->state() : nullptr; }
    const std::string& campaign_error() const noexcept { return campaign_error_; }
    bool campaign_blocked(Cell cell) const noexcept;
    std::span<const Cell> campaign_blocks() const noexcept { return campaign_blocks_; }
    void set_campaign_driver(std::shared_ptr<CampaignRuleDriver> driver);

    bool set_feeds(std::uint8_t feeds);
    bool move(std::uint32_t id, Cell destination);
    bool attack(std::uint32_t id, std::uint32_t target);
    bool repair(std::uint32_t id, std::uint32_t target);
    bool stop(std::uint32_t id);
    // One-shot activation of a declared dormant wave, due next tick.
    bool release_wave(std::uint32_t id);
    void step();
    bool save(const std::filesystem::path& file, std::string& error) const;
    bool load(const std::filesystem::path& file, std::string& error);
    std::uint32_t state_checksum() const;
    bool write_replay(const std::filesystem::path& file, std::string& error) const;
    bool replay(const std::filesystem::path& file, std::string& error);
    // A playback host can also read a tape and apply its inputs before each step.
    bool read_replay(const std::filesystem::path& file, Replay& out, std::string& error) const;
    bool apply(const RecordedOrder& input);

private:
    enum class Action { idle, move, attack, repair };
    struct Orders {
        Action action{};
        Cell goal{};
        std::uint32_t target{};
        std::optional<Cell> transit;
        int retry{};
        int cooldown{};
    };

    Project project_;
    Snapshot frame_;
    std::vector<Orders> orders_; // parallel to units, one slot for each stable ID
    std::vector<Event> pending_;
    std::vector<Wave> waves_; // sorted for playback, leaving the source order intact
    std::vector<Wave> activations_; // chronological releases of trigger-only entries
    std::size_t next_wave_{};
    std::uint32_t next_id_{1};
    std::size_t train_{};
    static constexpr int max_inputs = 16384;
    std::vector<RecordedOrder> inputs_;
    bool recording_full_{};
    std::shared_ptr<CampaignRuleDriver> campaign_;
    std::vector<std::uint8_t> campaign_cells_;
    std::vector<Cell> campaign_blocks_;
    std::string campaign_error_;

    // Search scratch is neither serialized nor visible to gameplay. A stamp
    // keeps successive routes independent without clearing the whole grid.
    struct SearchCell {
        std::uint32_t stamp{};
        int cost{};  // -1 marks a cell reserved by another unit this search
        Cell first{};
    };
    std::vector<SearchCell> search_;
    std::uint32_t search_stamp_{};
    // Inclusive extent of land along a row or column, ignoring temporary
    // closures. Empty intervals identify impassable water barriers.
    struct LandSpan { int low{max_map_size}, high{-1}; };
    std::vector<LandSpan> columns_, rows_;
    std::uint32_t project_checksum_{};

    void record(RecordedOrder order);
    std::size_t find(std::uint32_t id) const;
    void spawn(Placement p);
    void power();
    bool schedule_wave(std::uint32_t id, int at_tick);
    void rebuild_visual_blocks();
    void refresh_blocked_units();
    void resolve_visual_mission();
    static int squad_radius(std::size_t members) noexcept;
    const MissionRouteOrder* scripted_order(std::uint32_t actor) const;
    const MissionRoute* scripted_route(std::uint32_t id) const;
    void assign_route(MissionRouteCommand command);
    void cancel_route(std::uint32_t actor);
    bool at_waypoint(Cell from, Cell goal, Actor kind, int radius) const;
    std::optional<Cell> station_step(std::size_t index, Cell goal, int radius) const;
    void advance_routes();
    Outcome objective_result() const noexcept;
    void resolve_campaign(std::uint8_t interval_feeds);
    void reinforcements();
    void advance(std::size_t i);
    void combat(std::size_t i);
    bool blocked(Cell p, Actor kind) const;
    bool occupied(Cell p, std::size_t except) const;
    std::optional<Cell> route(std::size_t i, Cell goal, int range, bool waypoint = false);
    bool valid_unit_state(std::size_t i, Cell initial) const;
    static std::uint32_t project_checksum(const Project& project);
    std::string encode_frame() const;
    std::string encode_save() const;
    void decode_save(std::string_view bytes);
};

} // namespace sy
