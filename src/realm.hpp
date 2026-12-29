#pragma once
#include "cell.hpp"
#include <array>
#include <iosfwd>
#include <string>
#include <vector>

namespace sy {
struct Project;
namespace realm {
enum Mode { adventure=1, settlement, tactics, custom };
enum Role { leader, companion, foe, relic, resident, exit_gate, obstacle, hall, home, orchard, mill, garden, market, spring };
enum Trigger { on_start, on_use, on_enter, on_build, on_turn, on_defeat, on_collect, on_clear };
enum Compare { always, equal, not_equal, less, at_least };
enum Effect { say, set_var, add_var, win, lose, remove_at, set_objective, add_budget };
inline constexpr int max_rules=256, variable_count=32;
// V0–15 belong to one level. V16–31 are committed to a campaign on a win.
inline constexpr int first_campaign_variable=16;
using CampaignMemory=std::array<int,variable_count-first_campaign_variable>;
const char* trigger_name(int event);
const char* compare_name(int op);
const char* effect_name(int action);
struct Rule {
    int event{on_use};
    Cell cell{-1,-1}; // Wildcard. Otherwise match the exact event cell.
    int kind{-1}, variable{}, compare{always}, value{}, action{say}, argument{};
    Cell target{}; // Absolute map position for remove_at.
    bool once{true};
    std::string text;
    bool operator==(const Rule&) const = default;
};
struct Kind {
    std::string name;
    int role{}, model{}, hp{100}, strength{10}, cost{40}, range{1};
    std::string line;
    bool operator==(const Kind&) const = default;
};
struct Piece {
    int kind{};
    Cell cell{};
    int hp{}, heading{}, spent{};
    bool operator==(const Piece&) const = default;
};
struct Scene {
    int mode{adventure}, target{3}, budget{320}, limit{40};
    std::vector<Kind> kinds;
    std::vector<Piece> pieces;
    std::vector<Rule> rules;
    std::string goal;
    bool operator==(const Scene&) const = default;
};
const char* name(int mode);
const char* role(int id);
bool validate(const Project&,const Scene&,std::string&);
void write(std::ostream&,const Scene&);
bool read(std::istream&,Scene&,std::string&);
// Optional presentation data for one order. Each piece's samples refer to the
// exact cells visited by the simulation. Party members share the leader's clock.
struct TravelStep { int step{}; Cell cell{}; };
using TravelTrace=std::vector<std::vector<TravelStep>>;
struct Session {
    const Project& map;
    Scene scene;
    std::string message;
    int active{}, turn{1}, score{}, population{}, food{}, beds{}, income{}, available{}, result{}, kills{};
    std::array<int,variable_count> variables{};
    std::string goal;
    explicit Session(const Project&,const CampaignMemory* memory=nullptr);
    void commit(CampaignMemory*) const;
    int at(Cell) const;
    const Kind& type(int i) const {return scene.kinds.at(scene.pieces.at(i).kind);}
    bool interact(Cell,int building=-1,TravelTrace* trace=nullptr);
    void end_turn(TravelTrace* trace=nullptr);
    void census();
    std::string objective() const;
    std::vector<Cell> path(Cell from,Cell to,bool near) const;
private:
    std::array<bool,max_rules> fired{};
    std::string event_message;
    void fire(int event,Cell cell={-1,-1},int kind=-1);
    bool interact_impl(Cell,int,TravelTrace*);
    void end_turn_impl(TravelTrace*);
};
bool trial(const Project&,std::istream&,std::ostream&,std::string&,CampaignMemory* memory=nullptr);
}
}
