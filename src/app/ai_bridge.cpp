#include "app/ai_bridge.h"
#include "ai_league/builtin_ai.h"

#include "assets/templates.h"
#include "game/orig_ai.h"
#include "game/orig_orders.h"
#include "game/orig_production.h"
#include "game/world.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace d2k {
namespace ai_bridge {

namespace {

// ---------------------------------------------------------------------------
// Minimal zero-dependency JSON value + parser + serializer
// ---------------------------------------------------------------------------
struct JsonVal {
    enum class Type { Null, Bool, Int, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    int64_t i = 0;
    std::string s;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;

    const JsonVal* get(const std::string& k) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string str(const std::string& k, const std::string& def = "") const {
        const JsonVal* v = get(k);
        return (v && v->type == Type::String) ? v->s : def;
    }
    int64_t num(const std::string& k, int64_t def = 0) const {
        const JsonVal* v = get(k);
        return (v && v->type == Type::Int) ? v->i : def;
    }
    bool flag(const std::string& k, bool def = false) const {
        const JsonVal* v = get(k);
        return (v && v->type == Type::Bool) ? v->b : def;
    }
    bool has(const std::string& k) const { return get(k) != nullptr; }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}
    bool parse(JsonVal& out) {
        skip_ws();
        if (!parse_val(out, 0)) return false;
        skip_ws();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool parse_val(JsonVal& out, int depth) {
        if (depth > 16) return false;
        skip_ws();
        if (pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '{') return parse_obj(out, depth + 1);
        if (c == '[') return parse_arr(out, depth + 1);
        if (c == '"') {
            out.type = JsonVal::Type::String;
            return parse_str(out.s);
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out.type = JsonVal::Type::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out.type = JsonVal::Type::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out.type = JsonVal::Type::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_num(out);
        }
        return false;
    }

    bool parse_str(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                const char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) return false;
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            const char h = s_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
                            else return false;
                        }
                        if (cp < 0x80) out.push_back(static_cast<char>(cp));
                        else out.push_back('?');
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_num(JsonVal& out) {
        const size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        const std::string tok = s_.substr(start, pos_ - start);
        out.type = JsonVal::Type::Int;
        if (is_float) {
            out.i = static_cast<int64_t>(std::strtod(tok.c_str(), nullptr));
        } else {
            out.i = std::strtoll(tok.c_str(), nullptr, 10);
        }
        return true;
    }

    bool parse_arr(JsonVal& out, int depth) {
        ++pos_;  // '['
        out.type = JsonVal::Type::Array;
        out.arr.clear();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            JsonVal elem;
            if (!parse_val(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parse_obj(JsonVal& out, int depth) {
        ++pos_;  // '{'
        out.type = JsonVal::Type::Object;
        out.obj.clear();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            skip_ws();
            std::string key;
            if (!parse_str(key)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            JsonVal val;
            if (!parse_val(val, depth)) return false;
            out.obj[std::move(key)] = std::move(val);
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }
};

std::string json_escape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 2);
    out.push_back('"');
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string make_error(const std::string& code, const std::string& detail = "") {
    std::ostringstream os;
    os << "{\"ok\":false,\"error\":" << json_escape(code);
    if (!detail.empty()) os << ",\"detail\":" << json_escape(detail);
    os << "}";
    return os.str();
}

const char* unit_state_name(uint8_t st) {
    switch (st) {
        case OrigState::Idle: return "idle";
        case OrigState::AttackTarget:
        case OrigState::AttackUnit:
        case OrigState::AttackBuilding:
        case OrigState::AttackTile: return "attacking";
        case OrigState::Move:
        case OrigState::Nudge:
        case OrigState::MoveAside:
        case OrigState::ClearObstacle: return "moving";
        case OrigState::HarvestB:
        case OrigState::HarvestC:
        case OrigState::HarvestD:
        case OrigState::HarvestE:
        case OrigState::HarvestF:
        case OrigState::Harvest10: return "harvesting";
        case OrigState::Dying: return "dying";
        case OrigState::WaitCarryall:
        case OrigState::Carried: return "airlifted";
        case OrigState::CarryallOps:
        case OrigState::Ascend: return "flying";
        case OrigState::EnterBuilding: return "entering";
        case OrigState::RepairPad18:
        case OrigState::RepairPad19:
        case OrigState::RepairPad1A: return "repairing";
        case OrigState::DeployMCV: return "deploying";
        default: return "busy";
    }
}

const char* outcome_name(MissionOutcome o) {
    switch (o) {
        case MissionOutcome::Victory: return "victory";
        case MissionOutcome::Defeat: return "defeat";
        default: return "playing";
    }
}

std::string unit_display_name(const GameData& gd, int type) {
    if (type < 0 || type >= static_cast<int>(gd.units.size())) return "UnknownUnit";
    if (!gd.units[static_cast<size_t>(type)].name.empty()) return gd.units[static_cast<size_t>(type)].name;
    return gd.units[static_cast<size_t>(type)].template_name;
}

std::string bldg_display_name(const GameData& gd, int type) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return "UnknownBuilding";
    if (!gd.buildings[static_cast<size_t>(type)].name.empty()) return gd.buildings[static_cast<size_t>(type)].name;
    return gd.buildings[static_cast<size_t>(type)].template_name;
}

bool is_side_controlled(uint8_t side, const BridgeConfig& cfg) {
    return side < 8 && ((cfg.controlled_side_mask & static_cast<uint8_t>(1u << side)) != 0);
}

struct BuildSpot {
    int x = 0;
    int y = 0;
    int score = 0;
};

// Compute base center of a side from its live buildings (or MCV / units if no buildings yet).
bool side_base_center(const GameWorld& w, uint8_t side, int& out_x, int& out_y) {
    int64_t sx = 0, sy = 0;
    int cnt = 0;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        sx += b.tile_x;
        sy += b.tile_y;
        ++cnt;
    }
    if (cnt == 0) {
        for (const auto& u : w.mission.units) {
            if (!u.alive || (u.side & 7u) != side || u.st == OrigState::Dying) continue;
            sx += (u.x_fp >> 16) / 32;
            sy += (u.y_fp >> 16) / 32;
            ++cnt;
        }
    }
    if (cnt == 0) {
        out_x = w.mission.width / 2;
        out_y = w.mission.height / 2;
        return false;
    }
    out_x = static_cast<int>(sx / cnt);
    out_y = static_cast<int>(sy / cnt);
    return true;
}

bool is_tile_shrouded_strict(const GameWorld& w, uint8_t side, int tx, int ty) {
    if (!w.mission.in_bounds(tx, ty)) return true;
    const uint8_t bit = static_cast<uint8_t>(1u << (side & 7u));
    return (w.mission.at(tx, ty).explored_mask & bit) == 0;
}

// Find nearest revealed spice tile to (ref_x, ref_y) for `side`.
bool nearest_known_spice(const GameWorld& w, uint8_t side, int ref_x, int ref_y, int& out_x, int& out_y) {
    int best_d2 = 1 << 30;
    bool found = false;
    for (int y = 0; y < w.mission.height; ++y) {
        for (int x = 0; x < w.mission.width; ++x) {
            if (is_tile_shrouded_strict(w, side, x, y)) continue;
            if (w.mission.at(x, y).spice_level == 0) continue;
            const int dx = x - ref_x;
            const int dy = y - ref_y;
            const int d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                out_x = x;
                out_y = y;
                found = true;
            }
        }
    }
    return found;
}

std::vector<BuildSpot> find_valid_build_spots(const GameWorld& w,
                                              const GameData& gd,
                                              uint8_t side,
                                              int bldg_type,
                                              const std::string& prefer,
                                              int max_results = 8) {
    std::vector<BuildSpot> spots;
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return spots;

    int bx = w.mission.width / 2, by = w.mission.height / 2;
    side_base_center(w, side, bx, by);

    int target_x = bx, target_y = by;
    if (prefer == "spice") {
        nearest_known_spice(w, side, bx, by, target_x, target_y);
    } else if (prefer == "front") {
        target_x = w.mission.width / 2;
        target_y = w.mission.height / 2;
    }

    // Bounding box around own buildings (can_place_building requires adjacency within ~2-3 tiles)
    int min_x = w.mission.width, min_y = w.mission.height, max_x = -1, max_y = -1;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        min_x = std::min(min_x, b.tile_x - 6);
        min_y = std::min(min_y, b.tile_y - 6);
        max_x = std::max(max_x, b.tile_x + 8);
        max_y = std::max(max_y, b.tile_y + 8);
    }
    if (max_x < 0) return spots;
    min_x = std::max(0, min_x);
    min_y = std::max(0, min_y);
    max_x = std::min(w.mission.width - 1, max_x);
    max_y = std::min(w.mission.height - 1, max_y);

    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            if (!w.can_place_building(side, bldg_type, x, y, gd)) continue;
            const int dx = x - target_x;
            const int dy = y - target_y;
            const int d2 = dx * dx + dy * dy;
            // Small bonus if tile already has concrete
            int concrete_bonus = w.mission.at(x, y).has_concrete ? -8 : 0;
            spots.push_back(BuildSpot{x, y, d2 + concrete_bonus});
        }
    }
    std::sort(spots.begin(), spots.end(), [](const BuildSpot& a, const BuildSpot& b) {
        if (a.score != b.score) return a.score < b.score;
        if (a.y != b.y) return a.y < b.y;
        return a.x < b.x;
    });
    if (static_cast<int>(spots.size()) > max_results) spots.resize(static_cast<size_t>(max_results));
    return spots;
}

// ---------------------------------------------------------------------------
// Command handlers
// ---------------------------------------------------------------------------
std::string handle_ping(const GameWorld& w, const BridgeConfig& cfg) {
    std::ostringstream os;
    os << "{\"ok\":true,\"protocol\":\"d2k-ai-v1\",\"tick\":" << w.tick
       << ",\"map_w\":" << w.mission.width
       << ",\"map_h\":" << w.mission.height
       << ",\"outcome\":" << json_escape(outcome_name(w.outcome))
       << ",\"headless_stepping\":" << (cfg.headless_stepping ? "true" : "false")
       << ",\"controlled_sides\":[";
    bool first = true;
    for (int s = 0; s < 8; ++s) {
        if ((cfg.controlled_side_mask & static_cast<uint8_t>(1u << s)) != 0) {
            if (!first) os << ',';
            first = false;
            os << s;
        }
    }
    os << "]}";
    return os.str();
}

std::string handle_observe(const GameWorld& w, const GameData& gd, uint8_t side) {
    const auto& ec = w.economy[side];
    int base_x = w.mission.width / 2, base_y = w.mission.height / 2;
    side_base_center(w, side, base_x, base_y);

    std::ostringstream os;
    os << "{\"ok\":true,\"tick\":" << w.tick
       << ",\"side\":" << static_cast<int>(side)
       << ",\"house\":" << static_cast<int>(w.mission.side_house[side])
       << ",\"outcome\":" << json_escape(outcome_name(w.outcome))
       << ",\"side_alive\":" << (w.is_side_alive(side, gd) ? "true" : "false")
       << ",\"map_w\":" << w.mission.width
       << ",\"map_h\":" << w.mission.height
       << ",\"base_center\":[" << base_x << ',' << base_y << "]";

    // Economy
    const bool low_power = ec.power_consumed > ec.power_generated;
    os << ",\"economy\":{\"cash\":" << ec.cash
       << ",\"spice\":" << ec.spice
       << ",\"total_credits\":" << ec.total_credits()
       << ",\"storage\":" << ec.storage
       << ",\"power_generated\":" << ec.power_generated
       << ",\"power_consumed\":" << ec.power_consumed
       << ",\"low_power\":" << (low_power ? "true" : "false")
       << ",\"total_harvested\":" << ec.total_harvested << "}";

    // Building queue
    os << ",\"building_queue\":{";
    if (ec.bldg_queue.building_type >= 0) {
        const int bt = ec.bldg_queue.building_type;
        const int pct = std::min(100, (ec.bldg_queue.progress * 100) / static_cast<int>(origprod::kDone));
        os << "\"active\":true,\"type\":" << bt
           << ",\"name\":" << json_escape(bldg_display_name(gd, bt))
           << ",\"progress_pct\":" << pct
           << ",\"ready\":" << (ec.bldg_queue.done() ? "true" : "false")
           << ",\"paused\":" << (ec.bldg_queue.paused ? "true" : "false");
    } else {
        os << "\"active\":false";
    }
    os << "}";

    // Unit queues
    os << ",\"unit_queues\":[";
    bool first = true;
    for (const auto& q : ec.unit_queues) {
        if (q.building_type < 0) continue;
        if (!first) os << ',';
        first = false;
        const int ut = q.building_type;
        const int pct = std::min(100, (q.progress * 100) / static_cast<int>(origprod::kDone));
        os << "{\"type\":" << ut
           << ",\"name\":" << json_escape(unit_display_name(gd, ut))
           << ",\"progress_pct\":" << pct
           << ",\"ready\":" << (q.done() ? "true" : "false") << "}";
    }
    os << "]";

    // Available buildings (from side's own bldg_list)
    os << ",\"available_buildings\":[";
    first = true;
    for (int i = 0; i < ec.bldg_list_n && i < static_cast<int>(ec.bldg_list.size()); ++i) {
        const int bt = ec.bldg_list[static_cast<size_t>(i)];
        if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) continue;
        const auto& tmpl = gd.buildings[static_cast<size_t>(bt)];
        if (!first) os << ',';
        first = false;
        os << "{\"type\":" << bt
           << ",\"name\":" << json_escape(bldg_display_name(gd, bt))
           << ",\"cost\":" << tmpl.cost
           << ",\"power_delta\":" << tmpl.power_delta
           << ",\"behavior\":" << static_cast<int>(tmpl.behavior) << "}";
    }
    os << "]";

    // Available units (from side's own unit_list)
    os << ",\"available_units\":[";
    first = true;
    for (int i = 0; i < ec.unit_list_n && i < static_cast<int>(ec.unit_list.size()); ++i) {
        const int ut = ec.unit_list[static_cast<size_t>(i)];
        if (ut < 0 || ut >= static_cast<int>(gd.units.size())) continue;
        const auto& tmpl = gd.units[static_cast<size_t>(ut)];
        if (!first) os << ',';
        first = false;
        os << "{\"type\":" << ut
           << ",\"name\":" << json_escape(unit_display_name(gd, ut))
           << ",\"cost\":" << tmpl.cost
           << ",\"behavior\":" << static_cast<int>(tmpl.behavior)
           << ",\"is_infantry\":" << (tmpl.is_infantry ? "true" : "false") << "}";
    }
    os << "]";

    // Upgradeable building groups
    os << ",\"upgradeable_buildings\":[";
    first = true;
    std::array<bool, 24> seen_grp{};
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        if (b.type >= gd.buildings.size()) continue;
        const uint8_t grp = gd.buildings[b.type].building_group;
        if (grp >= 24 || seen_grp[grp]) continue;
        if (origprod::orig_4431d0_can_upgrade(w, gd, side, grp)) {
            seen_grp[grp] = true;
            if (!first) os << ',';
            first = false;
            const int lvl = ec.group_upgrade_level[grp];
            const int ucost = (lvl + 1 < 4) ? gd.buildings[b.type].costs[static_cast<size_t>(lvl + 1)]
                                            : gd.buildings[b.type].upgrade_cost;
            os << "{\"type\":" << static_cast<int>(b.type)
               << ",\"name\":" << json_escape(bldg_display_name(gd, b.type))
               << ",\"level\":" << lvl
               << ",\"cost\":" << ucost << "}";
        }
    }
    os << "]";

    // Own buildings
    os << ",\"own_buildings\":[";
    first = true;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        if (!first) os << ',';
        first = false;
        os << "{\"id\":" << b.id
           << ",\"type\":" << static_cast<int>(b.type)
           << ",\"name\":" << json_escape(bldg_display_name(gd, b.type))
           << ",\"x\":" << b.tile_x
           << ",\"y\":" << b.tile_y
           << ",\"hp\":" << b.hp
           << ",\"max_hp\":" << b.max_hp
           << ",\"repairing\":" << (b.repairing ? "true" : "false")
           << ",\"under_attack\":" << (b.age41 < 8 ? "true" : "false") << "}";
    }
    os << "]";

    // Own units
    os << ",\"own_units\":[";
    first = true;
    for (const auto& u : w.mission.units) {
        if (!u.alive || (u.side & 7u) != side || u.st == OrigState::Dying) continue;
        if (!first) os << ',';
        first = false;
        const int ux = (u.x_fp >> 16) / 32;
        const int uy = (u.y_fp >> 16) / 32;
        const uint8_t beh = (u.type < gd.units.size()) ? gd.units[u.type].behavior : 0;
        os << "{\"id\":" << u.id
           << ",\"type\":" << static_cast<int>(u.type)
           << ",\"name\":" << json_escape(unit_display_name(gd, u.type))
           << ",\"x\":" << ux
           << ",\"y\":" << uy
           << ",\"hp\":" << u.hp
           << ",\"max_hp\":" << u.max_hp
           << ",\"state\":" << json_escape(unit_state_name(u.st))
           << ",\"behavior\":" << static_cast<int>(beh);
        if (beh == 1) os << ",\"spice\":" << u.spice_carried;
        os << "}";
    }
    os << "]";

    // Visible enemy buildings (strictly fog-of-war filtered!)
    os << ",\"visible_enemy_buildings\":[";
    first = true;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || b.bst == 0x11) continue;
        if (!w.is_hostile_to(side, b.side)) continue;
        if (is_tile_shrouded_strict(w, side, b.tile_x, b.tile_y)) continue;
        if (!first) os << ',';
        first = false;
        os << "{\"id\":" << b.id
           << ",\"side\":" << static_cast<int>(b.side)
           << ",\"type\":" << static_cast<int>(b.type)
           << ",\"name\":" << json_escape(bldg_display_name(gd, b.type))
           << ",\"x\":" << b.tile_x
           << ",\"y\":" << b.tile_y
           << ",\"hp\":" << b.hp
           << ",\"max_hp\":" << b.max_hp << "}";
    }
    os << "]";

    // Visible enemy units (strictly fog-of-war + stealth filtered!)
    os << ",\"visible_enemy_units\":[";
    first = true;
    for (const auto& u : w.mission.units) {
        if (!u.alive || u.st == OrigState::Dying) continue;
        if (!w.is_hostile_to(side, u.side)) continue;
        if ((u.uflags & 0x4u) != 0) continue;  // cloaked stealth unit
        const int ux = (u.x_fp >> 16) / 32;
        const int uy = (u.y_fp >> 16) / 32;
        if (is_tile_shrouded_strict(w, side, ux, uy)) continue;
        if (!first) os << ',';
        first = false;
        os << "{\"id\":" << u.id
           << ",\"side\":" << static_cast<int>(u.side)
           << ",\"type\":" << static_cast<int>(u.type)
           << ",\"name\":" << json_escape(unit_display_name(gd, u.type))
           << ",\"x\":" << ux
           << ",\"y\":" << uy
           << ",\"hp\":" << u.hp
           << ",\"max_hp\":" << u.max_hp << "}";
    }
    os << "]";

    // Known spice clusters (8x8 blocks, strictly fog-of-war filtered)
    struct SpiceCluster {
        int x = 0, y = 0, tiles = 0, weight = 0, dist2 = 0;
    };
    std::vector<SpiceCluster> spice_clusters;
    for (int by = 0; by < w.mission.height; by += 8) {
        for (int bx = 0; bx < w.mission.width; bx += 8) {
            int sx = 0, sy = 0, cnt = 0, wt = 0;
            for (int y = by; y < std::min(by + 8, static_cast<int>(w.mission.height)); ++y) {
                for (int x = bx; x < std::min(bx + 8, static_cast<int>(w.mission.width)); ++x) {
                    if (is_tile_shrouded_strict(w, side, x, y)) continue;
                    const uint8_t sl = w.mission.at(x, y).spice_level;
                    if (sl > 0) {
                        sx += x;
                        sy += y;
                        ++cnt;
                        wt += sl;
                    }
                }
            }
            if (cnt > 0) {
                const int cx = sx / cnt;
                const int cy = sy / cnt;
                const int dx = cx - base_x;
                const int dy = cy - base_y;
                spice_clusters.push_back(SpiceCluster{cx, cy, cnt, wt, dx * dx + dy * dy});
            }
        }
    }
    std::sort(spice_clusters.begin(), spice_clusters.end(), [](const SpiceCluster& a, const SpiceCluster& b) {
        return a.dist2 < b.dist2;
    });
    if (spice_clusters.size() > 8) spice_clusters.resize(8);
    os << ",\"known_spice\":[";
    for (size_t i = 0; i < spice_clusters.size(); ++i) {
        if (i) os << ',';
        os << "{\"x\":" << spice_clusters[i].x
           << ",\"y\":" << spice_clusters[i].y
           << ",\"tiles\":" << spice_clusters[i].tiles
           << ",\"richness\":" << spice_clusters[i].weight << "}";
    }
    os << "]";

    // Unexplored scout targets (shrouded tiles, sampled across map sectors, sorted by distance from base)
    struct ScoutPt {
        int x = 0, y = 0, dist2 = 0;
    };
    std::vector<ScoutPt> frontiers;
    const int step = std::max(8, std::min(w.mission.width, w.mission.height) / 6);
    for (int y = step / 2; y < w.mission.height; y += step) {
        for (int x = step / 2; x < w.mission.width; x += step) {
            if (!is_tile_shrouded_strict(w, side, x, y)) continue;
            const int dx = x - base_x;
            const int dy = y - base_y;
            frontiers.push_back(ScoutPt{x, y, dx * dx + dy * dy});
        }
    }
    std::sort(frontiers.begin(), frontiers.end(), [](const ScoutPt& a, const ScoutPt& b) {
        return a.dist2 < b.dist2;
    });
    if (frontiers.size() > 6) frontiers.resize(6);
    os << ",\"scout_targets\":[";
    for (size_t i = 0; i < frontiers.size(); ++i) {
        if (i) os << ',';
        os << "[" << frontiers[i].x << ',' << frontiers[i].y << "]";
    }
    os << "]";

    // Stats summary
    os << ",\"stats\":{\"units_built\":" << w.side_units_built[side]
       << ",\"buildings_built\":" << w.side_buildings_built[side]
       << ",\"enemy_units_killed\":" << w.side_enemy_units_killed[side]
       << ",\"enemy_buildings_killed\":" << w.side_enemy_bldgs_killed[side]
       << ",\"casualties\":" << w.side_casualties[side] << "}}";
    return os.str();
}

std::string handle_find_build_spots(const GameWorld& w, const GameData& gd, uint8_t side, const JsonVal& req) {
    const int bldg_type = static_cast<int>(req.num("building_type", -1));
    const std::string prefer = req.str("prefer", "base");
    const int limit = std::clamp(static_cast<int>(req.num("limit", 8)), 1, 16);
    const auto spots = find_valid_build_spots(w, gd, side, bldg_type, prefer, limit);
    std::ostringstream os;
    os << "{\"ok\":true,\"building_type\":" << bldg_type << ",\"spots\":[";
    for (size_t i = 0; i < spots.size(); ++i) {
        if (i) os << ',';
        os << "[" << spots[i].x << ',' << spots[i].y << "]";
    }
    os << "]}";
    return os.str();
}

// Helper: populate SimOrder entity_ids from an array of unit IDs owned by `side`.
bool fill_owned_units(const GameWorld& w, uint8_t side, const JsonVal& act, SimOrder& ord) {
    const JsonVal* arr = act.get("unit_ids");
    ord.unit_count = 0;
    if (arr && arr->type == JsonVal::Type::Array) {
        for (const auto& v : arr->arr) {
            if (ord.unit_count >= 64) break;
            if (v.type != JsonVal::Type::Int) continue;
            const int uid = static_cast<int>(v.i);
            for (const auto& u : w.mission.units) {
                if (u.alive && (u.side & 7u) == side && u.id == uid && u.st != OrigState::Dying) {
                    ord.entity_ids[ord.unit_count++] = static_cast<uint16_t>(u.id);
                    break;
                }
            }
        }
    } else if (act.has("unit_id")) {
        const int uid = static_cast<int>(act.num("unit_id", 0));
        for (const auto& u : w.mission.units) {
            if (u.alive && (u.side & 7u) == side && u.id == uid && u.st != OrigState::Dying) {
                ord.entity_ids[ord.unit_count++] = static_cast<uint16_t>(u.id);
                break;
            }
        }
    }
    return ord.unit_count > 0;
}

uint8_t lookup_entity_side(const GameWorld& w, int target_id, bool is_bldg) {
    if (is_bldg) {
        for (const auto& b : w.mission.buildings) {
            if (b.id == target_id) return b.side & 7u;
        }
    } else {
        for (const auto& u : w.mission.units) {
            if (u.id == target_id) return u.side & 7u;
        }
    }
    return 0;
}

std::string handle_orders(GameWorld& w, const GameData& gd, uint8_t side, const JsonVal& req) {
    const JsonVal* actions = req.get("actions");
    if (!actions || actions->type != JsonVal::Type::Array) {
        return make_error("missing_actions", "Expected array field 'actions'");
    }
    int accepted = 0;
    int rejected = 0;
    for (const auto& act : actions->arr) {
        if (act.type != JsonVal::Type::Object) {
            ++rejected;
            continue;
        }
        const std::string op = act.str("op");
        if (op == "deploy") {
            SimOrder probe{};
            if (!fill_owned_units(w, side, act, probe)) {
                ++rejected;
                continue;
            }
            for (uint16_t i = 0; i < probe.unit_count; ++i) {
                w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::UnitDeploy), probe.entity_ids[i]));
                ++accepted;
            }
        } else if (op == "start_building") {
            const int bt = static_cast<int>(act.num("type", -1));
            if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) {
                ++rejected;
                continue;
            }
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildBldgPick), bt));
            ++accepted;
        } else if (op == "cancel_building") {
            const int bt = static_cast<int>(act.num("type", -1));
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildBldgCancel), bt));
            ++accepted;
        } else if (op == "place_building") {
            int bt = static_cast<int>(act.num("type", -1));
            if (bt < 0) bt = w.economy[side].bldg_queue.building_type;
            if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) {
                ++rejected;
                continue;
            }
            int x = static_cast<int>(act.num("x", -1));
            int y = static_cast<int>(act.num("y", -1));
            if (x < 0 || y < 0 || !w.can_place_building(side, bt, x, y, gd)) {
                const std::string prefer = act.str("prefer", gd.buildings[static_cast<size_t>(bt)].behavior == 4 ? "spice" : "base");
                const auto spots = find_valid_build_spots(w, gd, side, bt, prefer, 1);
                if (spots.empty()) {
                    ++rejected;
                    continue;
                }
                x = spots[0].x;
                y = spots[0].y;
            }
            w.submit_order(origorders::pack_459fd0_place(side, bt, x, y));
            ++accepted;
        } else if (op == "upgrade_building") {
            const int bt = static_cast<int>(act.num("type", -1));
            if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) {
                ++rejected;
                continue;
            }
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::UpgradePick), bt));
            ++accepted;
        } else if (op == "train_unit") {
            const int ut = static_cast<int>(act.num("type", -1));
            const int cnt = std::clamp(static_cast<int>(act.num("count", 1)), 1, 5);
            if (ut < 0 || ut >= static_cast<int>(gd.units.size())) {
                ++rejected;
                continue;
            }
            for (int c = 0; c < cnt; ++c) {
                w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildUnitPick), ut));
            }
            accepted += cnt;
        } else if (op == "cancel_unit") {
            const int ut = static_cast<int>(act.num("type", -1));
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildUnitCancel), ut));
            ++accepted;
        } else if (op == "move") {
            const int x = static_cast<int>(act.num("x", -1));
            const int y = static_cast<int>(act.num("y", -1));
            if (!w.mission.in_bounds(x, y)) {
                ++rejected;
                continue;
            }
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitMove;
            ord.target_x = static_cast<uint16_t>(x & 0xff);
            ord.target_y = static_cast<uint16_t>(y & 0xff);
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "attack_pos") {
            const int x = static_cast<int>(act.num("x", -1));
            const int y = static_cast<int>(act.num("y", -1));
            if (!w.mission.in_bounds(x, y)) {
                ++rejected;
                continue;
            }
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitAttackTile;
            ord.target_x = static_cast<uint16_t>(x & 0xff);
            ord.target_y = static_cast<uint16_t>(y & 0xff);
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "attack_unit") {
            const int tid = static_cast<int>(act.num("target_id", 0));
            if (tid <= 0) {
                ++rejected;
                continue;
            }
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitAttackUnit;
            ord.target_idx = static_cast<uint16_t>(tid);
            ord.target_side = lookup_entity_side(w, tid, false);
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "attack_building") {
            const int tid = static_cast<int>(act.num("target_id", 0));
            if (tid <= 0) {
                ++rejected;
                continue;
            }
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitAttackBuilding;
            ord.target_idx = static_cast<uint16_t>(tid);
            ord.target_side = lookup_entity_side(w, tid, true);
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "guard") {
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitGuard;
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "stop") {
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitStop;
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "scatter") {
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitScatter;
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "retreat") {
            const int x = static_cast<int>(act.num("x", -1));
            const int y = static_cast<int>(act.num("y", -1));
            if (!w.mission.in_bounds(x, y)) {
                ++rejected;
                continue;
            }
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitRetreat;
            ord.target_x = static_cast<uint16_t>(x & 0xff);
            ord.target_y = static_cast<uint16_t>(y & 0xff);
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "harvester_return") {
            const int rid = static_cast<int>(act.num("refinery_id", 0));
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::HarvesterReturn;
            ord.target_idx = static_cast<uint16_t>(rid);
            ord.target_side = side;
            if (!fill_owned_units(w, side, act, ord)) {
                ++rejected;
                continue;
            }
            w.submit_order(ord);
            ++accepted;
        } else if (op == "sell_building") {
            const int bid = static_cast<int>(act.num("building_id", 0));
            if (bid <= 0) {
                ++rejected;
                continue;
            }
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::SellBuilding), bid));
            ++accepted;
        } else if (op == "repair_building") {
            const int bid = static_cast<int>(act.num("building_id", 0));
            if (bid <= 0) {
                ++rejected;
                continue;
            }
            w.submit_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::ToggleBldgRepair), bid));
            ++accepted;
        } else if (op == "special_weapon") {
            const int beh = static_cast<int>(act.num("behaviour", 0));
            const int x = static_cast<int>(act.num("x", -1));
            const int y = static_cast<int>(act.num("y", -1));
            if (!w.mission.in_bounds(x, y)) {
                ++rejected;
                continue;
            }
            w.submit_order(origorders::pack_45a440_special(side, beh, x, y));
            ++accepted;
        } else {
            ++rejected;
        }
    }

    std::ostringstream os;
    os << "{\"ok\":true,\"accepted\":" << accepted << ",\"rejected\":" << rejected << ",\"tick\":" << w.tick << "}";
    return os.str();
}

// ---------------------------------------------------------------------------
// Socket helpers
// ---------------------------------------------------------------------------
void close_fd(intptr_t fd) {
    if (fd < 0) return;
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(fd));
#else
    ::close(static_cast<int>(fd));
#endif
}

bool set_nonblocking(intptr_t fd) {
#ifdef _WIN32
    u_long mode = 1;
    return ::ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &mode) == 0;
#else
    const int flags = ::fcntl(static_cast<int>(fd), F_GETFL, 0);
    if (flags < 0) return false;
    return ::fcntl(static_cast<int>(fd), F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

bool send_all(intptr_t fd, const std::string& data) {
    size_t sent = 0;
    int retries = 0;
    while (sent < data.size()) {
#ifdef _WIN32
        const int n = ::send(static_cast<SOCKET>(fd), data.data() + sent,
                             static_cast<int>(data.size() - sent), 0);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (::WSAGetLastError() == WSAEWOULDBLOCK && ++retries < 20) {
            ::Sleep(1);
            continue;
        }
        return false;
#else
        const ssize_t n = ::send(static_cast<int>(fd), data.data() + sent, data.size() - sent, 0);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && ++retries < 20) {
            usleep(1000);
            continue;
        }
        return false;
#endif
    }
    return true;
}

}  // namespace

uint8_t parse_side_mask(const std::string& csv) {
    uint8_t mask = 0;
    size_t pos = 0;
    while (pos < csv.size()) {
        size_t comma = csv.find(',', pos);
        const std::string tok = csv.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        if (!tok.empty()) {
            const int s = std::atoi(tok.c_str());
            if (s >= 0 && s < 8) mask |= static_cast<uint8_t>(1u << s);
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return mask;
}

void apply_external_ai_sides(GameWorld& world, uint8_t side_mask) {
    for (int s = 0; s < 8; ++s) {
        if ((side_mask & static_cast<uint8_t>(1u << s)) != 0) {
            world.cai[static_cast<size_t>(s)].set_u8(origai::off::kActive, 0);
            if (world.builtin_ai) {
                world.builtin_ai->disable_side(static_cast<uint8_t>(s));
            }
        }
    }
}

std::string handle_request(const std::string& json_line,
                           GameWorld& world,
                           const GameData& gd,
                           AudioEngine* audio,
                           const BridgeConfig& cfg) {
    JsonVal req;
    JsonParser parser(json_line);
    if (!parser.parse(req) || req.type != JsonVal::Type::Object) {
        return make_error("invalid_json", "Request must be a JSON object");
    }

    const std::string cmd = req.str("cmd");
    if (cmd == "ping") {
        return handle_ping(world, cfg);
    }
    if (cmd == "observe") {
        const int side = static_cast<int>(req.num("side", -1));
        if (side < 0 || side >= 8) return make_error("invalid_side");
        if (!is_side_controlled(static_cast<uint8_t>(side), cfg)) {
            return make_error("side_not_controlled", "Side is not assigned to external AI");
        }
        return handle_observe(world, gd, static_cast<uint8_t>(side));
    }
    if (cmd == "find_build_spots") {
        const int side = static_cast<int>(req.num("side", -1));
        if (side < 0 || side >= 8 || !is_side_controlled(static_cast<uint8_t>(side), cfg)) {
            return make_error("side_not_controlled");
        }
        return handle_find_build_spots(world, gd, static_cast<uint8_t>(side), req);
    }
    if (cmd == "orders") {
        const int side = static_cast<int>(req.num("side", -1));
        if (side < 0 || side >= 8 || !is_side_controlled(static_cast<uint8_t>(side), cfg)) {
            return make_error("side_not_controlled");
        }
        return handle_orders(world, gd, static_cast<uint8_t>(side), req);
    }
    if (cmd == "chat") {
        const int side = static_cast<int>(req.num("side", -1));
        if (side < 0 || side >= 8 || !is_side_controlled(static_cast<uint8_t>(side), cfg)) {
            return make_error("side_not_controlled");
        }
        const std::string text = req.str("text");
        if (!text.empty()) {
            const std::string trimmed = text.size() > 96 ? text.substr(0, 96) : text;
            world.add_hud_message("[AI Side " + std::to_string(side) + "] " + trimmed, 360);
        }
        return "{\"ok\":true}";
    }
    if (cmd == "step") {
        if (!cfg.headless_stepping) {
            return make_error("step_disabled", "Use --ai-headless to enable manual stepping");
        }
        const int ticks = std::clamp(static_cast<int>(req.num("ticks", 25)), 1, 600);
        int ran = 0;
        for (int i = 0; i < ticks; ++i) {
            if (world.outcome != MissionOutcome::Playing) break;
            world.step(gd, audio);
            ++ran;
        }
        std::ostringstream os;
        os << "{\"ok\":true,\"ran\":" << ran
           << ",\"tick\":" << world.tick
           << ",\"outcome\":" << json_escape(outcome_name(world.outcome))
           << ",\"alive_sides\":[";
        bool first = true;
        for (int s = 0; s < 8; ++s) {
            if (world.is_side_alive(static_cast<uint8_t>(s), gd)) {
                if (!first) os << ',';
                first = false;
                os << s;
            }
        }
        os << "]}";
        return os.str();
    }
    if (cmd == "dump_screen") {
        if (!cfg.dump_screen_fn) {
            return make_error("dump_unavailable");
        }
        const std::string path = req.str("path");
        if (path.empty()) return make_error("missing_path");
        const bool ok = cfg.dump_screen_fn(path);
        return ok ? "{\"ok\":true}" : make_error("dump_failed");
    }
    return make_error("unknown_cmd", cmd);
}

BridgeServer::~BridgeServer() {
    stop();
}

bool BridgeServer::start(uint16_t port) {
    stop();
#ifdef _WIN32
    WSADATA wsa{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    wsa_started_ = true;
    SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == INVALID_SOCKET) {
        stop();
        return false;
    }
    listen_fd_ = static_cast<intptr_t>(fd);
#else
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    listen_fd_ = fd;
#endif
    int yes = 1;
    ::setsockopt(static_cast<int>(listen_fd_), SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&yes), sizeof(yes));
    set_nonblocking(listen_fd_);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 127.0.0.1 only
    addr.sin_port = htons(port);
    if (::bind(static_cast<int>(listen_fd_), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        stop();
        return false;
    }
    if (::listen(static_cast<int>(listen_fd_), 8) != 0) {
        stop();
        return false;
    }

    socklen_t alen = sizeof(addr);
    if (::getsockname(static_cast<int>(listen_fd_), reinterpret_cast<sockaddr*>(&addr), &alen) == 0) {
        bound_port_ = ntohs(addr.sin_port);
    } else {
        bound_port_ = port;
    }
    return true;
}

void BridgeServer::stop() {
    for (auto& c : clients_) close_fd(c.fd);
    clients_.clear();
    if (listen_fd_ >= 0) {
        close_fd(listen_fd_);
        listen_fd_ = -1;
    }
    bound_port_ = 0;
#ifdef _WIN32
    if (wsa_started_) {
        ::WSACleanup();
        wsa_started_ = false;
    }
#endif
}

int BridgeServer::poll(GameWorld& world,
                       const GameData& gd,
                       AudioEngine* audio,
                       const BridgeConfig& cfg,
                       int wait_ms) {
    if (listen_fd_ < 0) return 0;

    fd_set rfds;
    FD_ZERO(&rfds);
    intptr_t max_fd = listen_fd_;
    FD_SET(static_cast<int>(listen_fd_), &rfds);
    for (const auto& c : clients_) {
        FD_SET(static_cast<int>(c.fd), &rfds);
        if (c.fd > max_fd) max_fd = c.fd;
    }
    timeval tv{};
    tv.tv_sec = wait_ms / 1000;
    tv.tv_usec = (wait_ms % 1000) * 1000;
    const int ready = ::select(static_cast<int>(max_fd + 1), &rfds, nullptr, nullptr, &tv);
    if (ready <= 0) return 0;

    // Accept new clients
    if (FD_ISSET(static_cast<int>(listen_fd_), &rfds)) {
        for (;;) {
            sockaddr_in ca{};
            socklen_t clen = sizeof(ca);
#ifdef _WIN32
            SOCKET cfd = ::accept(static_cast<SOCKET>(listen_fd_), reinterpret_cast<sockaddr*>(&ca), &clen);
            if (cfd == INVALID_SOCKET) break;
            const intptr_t nfd = static_cast<intptr_t>(cfd);
#else
            const int nfd = ::accept(static_cast<int>(listen_fd_), reinterpret_cast<sockaddr*>(&ca), &clen);
            if (nfd < 0) break;
#endif
            if (clients_.size() >= 16) {
                close_fd(nfd);
                continue;
            }
            set_nonblocking(nfd);
            clients_.push_back(ClientConn{nfd, {}});
        }
    }

    int handled = 0;
    char buf[4096];
    for (size_t i = 0; i < clients_.size();) {
        auto& c = clients_[i];
        bool drop = false;
        if (FD_ISSET(static_cast<int>(c.fd), &rfds)) {
            for (;;) {
#ifdef _WIN32
                const int n = ::recv(static_cast<SOCKET>(c.fd), buf, sizeof(buf), 0);
                if (n > 0) {
                    c.rx_buf.append(buf, static_cast<size_t>(n));
                    if (c.rx_buf.size() > 262144) {
                        drop = true;
                        break;
                    }
                } else if (n == 0) {
                    drop = true;
                    break;
                } else {
                    if (::WSAGetLastError() != WSAEWOULDBLOCK) drop = true;
                    break;
                }
#else
                const ssize_t n = ::recv(static_cast<int>(c.fd), buf, sizeof(buf), 0);
                if (n > 0) {
                    c.rx_buf.append(buf, static_cast<size_t>(n));
                    if (c.rx_buf.size() > 262144) {
                        drop = true;
                        break;
                    }
                } else if (n == 0) {
                    drop = true;
                    break;
                } else {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) drop = true;
                    break;
                }
#endif
            }
            size_t nl = std::string::npos;
            while (!drop && (nl = c.rx_buf.find('\n')) != std::string::npos) {
                std::string line = c.rx_buf.substr(0, nl);
                c.rx_buf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                std::string resp = handle_request(line, world, gd, audio, cfg);
                resp.push_back('\n');
                ++handled;
                if (!send_all(c.fd, resp)) {
                    drop = true;
                    break;
                }
            }
        }
        if (drop) {
            close_fd(c.fd);
            clients_.erase(clients_.begin() + static_cast<ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    return handled;
}

}  // namespace ai_bridge
}  // namespace d2k
