#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace d2k {
namespace ai_league {

enum class BuildPrefer : uint8_t {
    Base = 0,
    Spice = 1,
    Front = 2,
};

struct BotUnitInfo {
    int id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    uint8_t behavior = 0;   // 1=Harvester, 2=Carryall, 3=Engineer, 4=Saboteur, 5=Worm, 6=MCV
    uint8_t state = 0;      // OrigState (2=Idle, 3..6=Attack, 7..10=Move, 0xb..0x10=Harvest, 0x1e=DeployMCV)
    bool is_infantry = false;
    int x = 0;
    int y = 0;
    int hp = 0;
    int max_hp = 0;
    int spice_carried = 0;
    int cost = 0;
    int weapon_id = -1;
    std::string name;

    bool is_idle() const { return state == 2; }
    bool is_attacking() const { return state >= 3 && state <= 6; }
    bool is_moving() const { return state >= 7 && state <= 10; }
    bool is_harvesting() const { return state >= 0x0b && state <= 0x10; }
    bool is_combat() const { return behavior != 1 && behavior != 2 && behavior != 5 && behavior != 6 && weapon_id >= 0; }
};

struct BotBldgInfo {
    int id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    uint8_t behavior = 0;   // 1=Outpost, 2=CY, 4=Refinery, 5=Silo, 7=LF, 8=HF, 11=Barracks, 14=Wall, 15=Concrete, 16=Turret
    uint8_t group = 0;
    int x = 0;
    int y = 0;
    int hp = 0;
    int max_hp = 0;
    int upgrade_level = 0;
    bool repairing = false;
    bool under_attack = false;
    std::string name;
};

struct BotAvailBldg {
    int type = -1;
    int cost = 0;
    int power_delta = 0;    // negative = produces power, positive = consumes power
    uint8_t behavior = 0;
    uint8_t group = 0;
    std::string name;
};

struct BotAvailUnit {
    int type = -1;
    int cost = 0;
    uint8_t behavior = 0;
    bool is_infantry = false;
    int max_hp = 0;
    int weapon_id = -1;
    std::string name;
};

struct BotUpgradeInfo {
    int type = -1;
    uint8_t group = 0;
    int level = 0;
    int cost = 0;
    std::string name;
};

struct BotUnitQueueItem {
    int type = -1;
    int progress_pct = 0;
    bool ready = false;
};

struct BotStarportOffer {
    int type = -1;
    int price = 0;
    int base_cost = 0;
    int stock = 0;
    int in_basket = 0;
    bool is_infantry = false;
    std::string name;
};

struct BotSpiceCluster {
    int x = 0;
    int y = 0;
    int tiles = 0;
    int richness = 0;
};

struct BotCoord {
    int x = 0;
    int y = 0;
};

enum class TeamCall : uint8_t { Help, Rally, Attack };

struct TeamSignal {
    TeamCall call;
    BotCoord tile;
    uint8_t sender = 0;
    uint32_t tick = 0;
};

struct TeamMember {
    uint8_t side;
    BotCoord spawn;
};

// Strictly fog-of-war-filtered battlefield observation for a single side.
struct BotObs {
    uint32_t tick = 0;
    uint8_t side = 0;
    uint8_t house = 0;      // 0=Atreides, 1=Harkonnen, 2=Ordos
    int map_w = 0;
    int map_h = 0;
    int base_x = 0;
    int base_y = 0;

    // Season 2 Human-APM budget (0 = unlimited; >0 = max accepted actions in rolling action_window_ticks)
    int action_budget_remaining = 999;
    int max_actions_per_window = 0;
    int action_window_ticks = 125;

    // Economy
    int cash = 0;
    int spice = 0;
    int total_credits = 0;
    int storage = 0;
    int power_gen = 0;
    int power_used = 0;
    bool low_power = false;
    int total_harvested = 0;

    // Production queues
    int bldg_queue_type = -1;
    int bldg_queue_pct = 0;
    bool bldg_queue_ready = false;
    bool bldg_queue_paused = false;
    int upgrading_group = -1;
    std::vector<BotUnitQueueItem> unit_queues;

    // Tech tree available right now
    std::vector<BotAvailBldg> avail_bldgs;
    std::vector<BotAvailUnit> avail_units;
    std::vector<BotUpgradeInfo> upgradeable_bldgs;

    // CHOAM Starport offers (populated when this side owns an active Starport)
    std::vector<BotStarportOffer> starport_offers;
    int starport_basket_total = 0;
    int starport_basket_cost = 0;
    bool starport_frigate_inbound = false;

    // Entities (enemies strictly filtered by explored_mask & non-stealth)
    std::vector<BotBldgInfo> own_bldgs;
    std::vector<BotUnitInfo> own_units;
    std::vector<BotBldgInfo> enemy_bldgs;
    std::vector<BotUnitInfo> enemy_units;

    // Map intelligence (strictly explored_mask filtered)
    std::vector<BotSpiceCluster> known_spice;
    std::vector<BotCoord> scout_targets;

    // Helper: query a valid legal placement coordinate for `bldg_type` (returns false if none).
    std::function<bool(int bldg_type, BuildPrefer prefer, int& out_x, int& out_y)> find_build_spot;

    // Season 3 only. Allies' entities are filtered by this side's exploration mask.
    std::vector<TeamMember> teammates;
    std::vector<BotUnitInfo> allied_units;
    std::vector<BotBldgInfo> allied_bldgs;
    std::vector<TeamSignal> team_signals;
    bool team_signals_enabled = false;

    int power_margin() const { return power_gen - power_used; }
};

enum class BotActionOp : uint8_t {
    Deploy = 0,
    StartBuilding,
    CancelBuilding,
    PlaceBuilding,
    PlaceBuildingAuto,
    UpgradeBuilding,
    TrainUnit,
    CancelUnit,
    Move,
    AttackUnit,
    AttackBuilding,
    Guard,
    Stop,
    Scatter,
    Retreat,
    HarvesterReturn,
    SellBuilding,
    RepairBuilding,
    SpecialWeapon,
    StarportPick,
    StarportPurchase,
    StarportCancel,
    RepairUnits,
};

struct BotAction {
    BotActionOp op = BotActionOp::Stop;
    int param = 0;              // type / building_id / target_id / behaviour
    int count = 1;              // train_unit count
    int x = -1;
    int y = -1;
    BuildPrefer prefer = BuildPrefer::Base;
    std::vector<int> unit_ids;
};

struct BotActionList {
    std::vector<BotAction> actions;

    // Signals have priority over unit orders and share the same action budget.
    std::vector<TeamSignal> signals;
    void signal(TeamCall call, int x, int y) { signals.push_back({call, {x, y}}); }

    void deploy(int unit_id) {
        BotAction a; a.op = BotActionOp::Deploy; a.unit_ids.push_back(unit_id); actions.push_back(std::move(a));
    }
    void start_building(int bldg_type) {
        BotAction a; a.op = BotActionOp::StartBuilding; a.param = bldg_type; actions.push_back(std::move(a));
    }
    void cancel_building(int bldg_type) {
        BotAction a; a.op = BotActionOp::CancelBuilding; a.param = bldg_type; actions.push_back(std::move(a));
    }
    void place_building(int bldg_type, int x, int y) {
        BotAction a; a.op = BotActionOp::PlaceBuilding; a.param = bldg_type; a.x = x; a.y = y; actions.push_back(std::move(a));
    }
    void place_building_auto(int bldg_type, BuildPrefer prefer = BuildPrefer::Base) {
        BotAction a; a.op = BotActionOp::PlaceBuildingAuto; a.param = bldg_type; a.prefer = prefer; actions.push_back(std::move(a));
    }
    void upgrade_building(int bldg_type) {
        BotAction a; a.op = BotActionOp::UpgradeBuilding; a.param = bldg_type; actions.push_back(std::move(a));
    }
    void train_unit(int unit_type, int count = 1) {
        BotAction a; a.op = BotActionOp::TrainUnit; a.param = unit_type; a.count = count; actions.push_back(std::move(a));
    }
    void cancel_unit(int unit_type) {
        BotAction a; a.op = BotActionOp::CancelUnit; a.param = unit_type; actions.push_back(std::move(a));
    }
    void move(std::vector<int> unit_ids, int x, int y) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::Move; a.unit_ids = std::move(unit_ids); a.x = x; a.y = y; actions.push_back(std::move(a));
    }
    void attack_unit(std::vector<int> unit_ids, int target_id) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::AttackUnit; a.unit_ids = std::move(unit_ids); a.param = target_id; actions.push_back(std::move(a));
    }
    void attack_building(std::vector<int> unit_ids, int target_id) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::AttackBuilding; a.unit_ids = std::move(unit_ids); a.param = target_id; actions.push_back(std::move(a));
    }
    void guard(std::vector<int> unit_ids) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::Guard; a.unit_ids = std::move(unit_ids); actions.push_back(std::move(a));
    }
    void stop(std::vector<int> unit_ids) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::Stop; a.unit_ids = std::move(unit_ids); actions.push_back(std::move(a));
    }
    void scatter(std::vector<int> unit_ids) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::Scatter; a.unit_ids = std::move(unit_ids); actions.push_back(std::move(a));
    }
    void retreat(std::vector<int> unit_ids, int x, int y) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::Retreat; a.unit_ids = std::move(unit_ids); a.x = x; a.y = y; actions.push_back(std::move(a));
    }
    void harvester_return(std::vector<int> unit_ids, int refinery_id) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::HarvesterReturn; a.unit_ids = std::move(unit_ids); a.param = refinery_id; actions.push_back(std::move(a));
    }
    void sell_building(int bldg_id) {
        BotAction a; a.op = BotActionOp::SellBuilding; a.param = bldg_id; actions.push_back(std::move(a));
    }
    void repair_building(int bldg_id) {
        BotAction a; a.op = BotActionOp::RepairBuilding; a.param = bldg_id; actions.push_back(std::move(a));
    }
    void special_weapon(int behaviour, int x, int y) {
        BotAction a; a.op = BotActionOp::SpecialWeapon; a.param = behaviour; a.x = x; a.y = y; actions.push_back(std::move(a));
    }
    void starport_pick(int unit_type, int count = 1) {
        BotAction a; a.op = BotActionOp::StarportPick; a.param = unit_type; a.count = count; actions.push_back(std::move(a));
    }
    void starport_purchase() {
        BotAction a; a.op = BotActionOp::StarportPurchase; actions.push_back(std::move(a));
    }
    void starport_cancel() {
        BotAction a; a.op = BotActionOp::StarportCancel; actions.push_back(std::move(a));
    }
    void repair_units(std::vector<int> unit_ids, int pad_id = -1) {
        if (unit_ids.empty()) return;
        BotAction a; a.op = BotActionOp::RepairUnits; a.unit_ids = std::move(unit_ids); a.param = pad_id; actions.push_back(std::move(a));
    }
};

// Base interface for every C++ League Bot.
class LeagueBot {
public:
    virtual ~LeagueBot() = default;
    virtual std::string name() const = 0;
    // Optional runtime gene/parameter tuning for zero-recompile `--evolve` optimization.
    virtual std::string default_params() const { return ""; }
    virtual void set_params(const std::string& params) { (void)params; }
    // Called once at match start (tick 0) so bots can reset per-match memory.
    virtual void on_match_start(uint8_t side, uint8_t house, int map_w, int map_h) {
        (void)side; (void)house; (void)map_w; (void)map_h;
    }
    // Called every decision_interval ticks with fog-of-war-filtered observation.
    virtual void decide(const BotObs& obs, BotActionList& out) = 0;
};

using BotFactoryFn = std::function<std::unique_ptr<LeagueBot>()>;

void register_bot(const std::string& id, BotFactoryFn factory);
std::unique_ptr<LeagueBot> create_bot(const std::string& id);
std::vector<std::string> list_registered_bots();

struct BotRegistrar {
    BotRegistrar(const std::string& id, BotFactoryFn fn) { register_bot(id, std::move(fn)); }
};

#define D2K_REGISTER_LEAGUE_BOT(id_str, ClassName) \
    static ::d2k::ai_league::BotRegistrar g_reg_##ClassName( \
        id_str, []() -> std::unique_ptr<::d2k::ai_league::LeagueBot> { return std::make_unique<ClassName>(); })

}  // namespace ai_league
}  // namespace d2k
