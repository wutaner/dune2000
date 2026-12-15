// orig_path.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) route finder.
//
// Scope: FindPath 0x45eaf0 and its whole callee closure (re/map_v2/callgraph.json):
//   0x45eaf0 FindPath            -> 0x45e960, 0x45fd40, 0x45fe20, 0x45d990(thunk 0x8d9e20), 0x45e0e0,
//                                   0x45e3b0, 0x45e1a0, 0x45e890, 0x42b590(log only)
//   0x45e3b0 / 0x45e1a0 walkers  -> 0x45deb0, 0x45de30, 0x45d990
//   0x45fcc0 route smoothing     -> 0x45f970, 0x45fa10, 0x45fb00(-> 0x45d990)
//   0x8d9e20 CanUnitUseSquare    -> 0x44da90, 0x49e140, 0x4a46b0, 0x4a4740, 0x4a5200, 0x4a5270,
//                                   0x4a5570, 0x8e71a0 (Gruntmods event hook), 0x42b590(log only)
//   0x8da5b0 cursor check: an inlined copy of 0x8d9e20 routeMode 0 (ported as a separate function).
//   0x4936a0 GetNextSquare: only the two blocks that consume FindPath output (12-step store, +0x76).
//
// Wired in by roadmap step 5c: the movement core (orig_move.cpp) calls FindPath / smoothing / CanUnitUseSquare
// through its own adapter (handle = index into mission.units). GameWorldPathMap below (handle = entity id)
// is used by the self-tests. orig_4936a0_fresh_route / orig_4936a0_detour_route remain as the 5a unit-tested
// excerpts; the full GetNextSquare is orig_move.cpp: orig_4936a0_get_next_square.
//
// Tables: the closure uses NO static .rdata/.data tables. 0x45de30 (GetNextSquareInDirection) and
// 0x45e0e0 (GetBestAngle) are compare chains (disasm 0x45de30-0x45dea4, 0x45e0e0-0x45e19f), 0x45deb0
// is arithmetic. Every table the code touches is runtime state, reached through OrigPathMap below:
//   0x517df4 CTile[] (stride 0xc, dword +0 = flags), 0x547df0 row offsets, 0x517de8/0x517dec map W/H,
//   0x77e250 unit templates (stride 0x100, = Templates.bin unit record), 0x798830 side relation 8x8,
//   0x6dc540 building templates (stride 0x10c; +0x54 = 0x6dc594 occupy mask), 0x7988a0 per-side objects.
// Only static datum read: byte 0x4eb008 (= 0x01 in .data, no writer in re/decompiled) which turns off
// the debug route checks / route drawing in 0x4936a0 (:270-314). The port assumes it is 1.
//
// Floating point: none. Every function in the closure is integer-only (checked in disassembly; no
// x87 instruction in 0x45d990..0x45fe6d or 0x8d9e20..0x8da5a4).
//
// Static buffers of the original (all in .bss):
//   0x6d1928 route A  (1000 x {int x,int y}), 0x6d3868..0x6d386f is an 8-byte gap before
//   0x6d3870 route B  (1000 x {x,y}),         0x6d57b0..0x6d57b7 gap before
//   0x6d57b8 line hits   (128 x {x,y}) count 0x6d5fc8
//   0x6d5bb8 line exits  (128 x {x,y}) count 0x6d5fcc
//   0x6d5fb8 startA, 0x6d5fbc countA, 0x6d5fc0 startB, 0x6d5fc4 countB
// The ray loop of 0x45eaf0 (disasm 0x45ec2e-0x45ec44) writes entry [count] BEFORE checking
// count >= 1000, so entry [1000] can be written once; it lands in the 8-byte gap. We give each route
// buffer 1001 slots for that reason.
#pragma once

#include <cstdint>
#include <vector>

namespace d2k {

struct GameWorld;
struct GameData;

namespace origpath {

struct OrigPt {
    int32_t x = 0;
    int32_t y = 0;
};
inline bool operator==(const OrigPt& a, const OrigPt& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const OrigPt& a, const OrigPt& b) { return !(a == b); }

// FindPath status byte (*param_7 of 0x45eaf0).
enum : uint8_t {
    kRouteReached = 1,   // target reached (0x45eaf0.c:155, :484)
    kRouteEnclosed = 3,  // both walkers boxed in (0x45eaf0.c:466)
    kRoutePartial = 4,   // initial value (:68) / gave up (route to closest point)
};

constexpr uint32_t kRouteCap = 1000;      // cmp 0x3e8 (disasm 0x45ec4c, 0x45e270, 0x45e509)
constexpr uint32_t kLineListCap = 128;    // 0x6d57b8..0x6d5bb7 / 0x6d5bb8..0x6d5fb7

struct OrigPathScratch {
    OrigPt bufA[kRouteCap + 1];     // 0x6d1928 (+1: gap slot, see header comment)
    OrigPt bufB[kRouteCap + 1];     // 0x6d3870
    OrigPt hits[kLineListCap];      // 0x6d57b8
    OrigPt exits[kLineListCap];     // 0x6d5bb8
    uint32_t startA = 0;            // 0x6d5fb8
    uint32_t countA = 0;            // 0x6d5fbc
    uint32_t startB = 0;            // 0x6d5fc0
    uint32_t countB = 0;            // 0x6d5fc4
    uint32_t hit_count = 0;         // 0x6d5fc8
    uint32_t exit_count = 0;        // 0x6d5fcc
    // ---- not original: diagnostics for the port ----
    uint32_t log_count = 0;         // number of 0x42b590 error-log calls hit
    bool guard_tripped = false;     // see kOuterGuard in orig_path.cpp (only on pathological input)
};

// ---------------------------------------------------------------------------------------------
// Adapter interface. Everything the original reads outside its own scratch buffers.
//
// `unit` is an opaque handle for the CUnit* the original passes around (param_3 of 0x8d9e20,
// param_5 of 0x45eaf0). `side` is the full uint passed as param_4 of 0x8d9e20 (the code uses
// side & 0xff for compares and as byte for the side getters).
//
// CTile flag bits READ by this closure (tile_flags):
//   0x00000007  owner side of what stands on the tile        (0x8d9e20.c:53 uVar6&7, 0x4a5270)
//   0x00000008  a vehicle stands/reserves here               (0x8d9e20.c:109; 0x4a5270 vehicle list)
//   0x00000010  building                                     (0x8d9e20.c:54,71,104,...)
//   0x000003e0  infantry sub-slots, 5 bits 0x20..0x200      (0x8d9e20.c:109,131; 0x44da90)
//   0x000003e8  "any unit": 0x8 | 0x3e0                      (disasm 0x8da266 test ebp,0x3e8)
//   0x000003f8  any occupant (vehicle|building|infantry)     (0x8d9e20.c:54,56)
//   0x00000400  destroyable wall/turret (routeMode 3)        (0x8d9e20.c:256)
//   0x00002000  vehicle-passable terrain (terrain class 0)   (0x8d9e20.c:92 >>0xd)
//   0x00004000  infantry-passable terrain (terrain class 0)  (0x8d9e20.c:117 >>0xe)
//   0x00010000  terrain class 15 bit / sand for worms        (0x8d9e20.c:50,102)
//   0x01000000  worm-blocking bit                            (0x8d9e20.c:50 &0x1010000)
//   0x10000000  friendly-vehicle ramp/bay                    (0x8d9e20.c:54 &0x100003f8)
//   0xe0000000  terrain type (>>0x1d) for classes 1..14      (0x8d9e20.c:95,98)
// Unit fields READ (CUnit offsets):
//   +0x10 state, +0x18 type (-> template), +0x4a/+0x4b blockFrom x/y, +0x0c target object index,
//   +0x26 target side (char), +0x5a repair-pad building index (short), +0x8c own object index
//   (only passed to the event hook). 0x4936a0 additionally reads/writes +0x48/+0x49 dest,
//   +0x4c/+0x4d blockTo, +0x5c..+0x73 steps, +0x74 count, +0x75 routeMode, +0x76, +0x78.
// Unit template bytes READ (0x77e250 + type*0x100; Templates.bin unit record offset in brackets):
//   +0x61 [+0x11] is infantry, +0x7d [+0x2d] behaviour (5 = sandworm), +0x85 [+0x35] crushes
//   infantry, +0xfd [+0xad] terrain class (signed char 0..15), +0x5c [+0x0c] primary weapon (0x4936a0).
// ---------------------------------------------------------------------------------------------
class OrigPathMap {
public:
    virtual ~OrigPathMap() = default;

    // 0x517de8 / 0x517dec
    virtual int map_width() const = 0;
    virtual int map_height() const = 0;
    // dword at 0x517df4 + (rowofs[y] + x) * 0xc; only called with 0 <= x < W, 0 <= y < H.
    virtual uint32_t tile_flags(int x, int y) const = 0;
    // byte DAT_00798830[a*8 + b]; the closure only tests it against 0.
    virtual uint8_t side_relation(uint8_t a, uint8_t b) const = 0;

    // Unit template bytes.
    virtual int8_t tmpl_terrain_class(int unit) const = 0;   // +0xfd
    virtual uint8_t tmpl_crushes(int unit) const = 0;        // +0x85
    virtual uint8_t tmpl_is_infantry(int unit) const = 0;    // +0x61
    virtual uint8_t tmpl_behavior(int unit) const = 0;       // +0x7d
    virtual int8_t tmpl_primary_weapon(int unit) const = 0;  // +0x5c (0x4936a0.c:254 only)

    // Unit fields.
    virtual int32_t unit_state(int unit) const = 0;          // +0x10
    virtual uint8_t unit_block_from_x(int unit) const = 0;   // +0x4a
    virtual uint8_t unit_block_from_y(int unit) const = 0;   // +0x4b
    virtual int16_t unit_target_index(int unit) const = 0;   // +0x0c
    virtual int8_t unit_target_side(int unit) const = 0;     // +0x26
    virtual int16_t unit_repair_pad_index(int unit) const = 0; // +0x5a
    virtual int16_t unit_object_index(int unit) const = 0;   // +0x8c

    // 0x4a4740(side, index) != NULL && 0x4a5570(bldg, x, y): building `index` of `side` exists and
    // its +0x54 occupy mask (template 0x6dc594) covers tile (x, y) inside its +0x16..+0x19 box.
    virtual bool building_covers(uint8_t side, int16_t index, uint8_t x, uint8_t y) const = 0;
    // 0x4a46b0(side, index) != NULL && 0x4a5200(unit, x, y): unit object exists (slot state 1) and
    // (x,y) == its blockFrom, or (its +0x08 & 0x10000000 and (x,y) == its blockTo), and its template
    // behaviour is not 2/8/9/10/5 and (+0x08 & 0x400140) == 0.
    virtual bool target_unit_on(uint8_t side, int16_t index, int8_t x, int8_t y) const = 0;
    // 0x4a5270(x<<5, y<<5, &side, &idx, 0) then 0x49e140: the unit 0x4a5270 picks for this tile
    // exists and is "moving" (+0x4f != 0 || +0x74 != 0 || state == 7).
    virtual bool tile_unit_is_moving(int x, int y) const = 0;
    // 0x8e71a0(0x11, 5, result, x, y, side, objIndex): Gruntmods rule hook. With no rule registered
    // for event 0x11 (DAT_009b60c0[0x11] == -1) it returns `result` unchanged.
    virtual uint32_t hook_can_use_square(uint32_t result, int x, int y, uint32_t side,
                                         int16_t obj_index) const {
        (void)x; (void)y; (void)side; (void)obj_index;
        return result;
    }
};

// ---------------------------------------------------------------------------------------------
// Ported functions. One C++ function per original function.
// ---------------------------------------------------------------------------------------------

// 0x8d9e20 CanUnitUseSquare(x, y, unit, side, routeMode)
bool orig_8d9e20_can_unit_use_square(const OrigPathMap& map, int x, int y, int unit, uint32_t side,
                                     int8_t route_mode, OrigPathScratch* log = nullptr);
// 0x45d990 thunk -> 0x8d9e20
inline bool orig_45d990_can_use(const OrigPathMap& map, int x, int y, int unit, uint32_t side,
                                int8_t route_mode, OrigPathScratch* log = nullptr) {
    return orig_8d9e20_can_unit_use_square(map, x, y, unit, side, route_mode, log);
}
// 0x44da90 first free infantry sub-slot bit (0x200 down to 0x20), 0 if all five are taken
uint32_t orig_44da90_free_infantry_slot(uint32_t tile_flags);
// 0x8da5b0 cursor check: any selected unit of `player_side` may use (x,y) with routeMode 0.
// Returns the argument 0x8da5b0 passes to 0x8dc0e0: 1 if some unit can, 3 otherwise.
int orig_8da5b0_cursor_square_usable(const OrigPathMap& map, const std::vector<int>& selected_units,
                                     uint8_t player_side, int x, int y);

// 0x45de30 GetNextSquareInDirection(x, y, facing)
OrigPt orig_45de30_next_square(int x, int y, int facing, OrigPathScratch* log = nullptr);
// 0x45deb0 rotate facing by +4 (flag != 0) or -4 (flag == 0), modulo 32
int orig_45deb0_turn(int facing, int flag);
// 0x45e0e0 GetBestAngle(x0, y0, x1, y1) -> 0,4,...,0x1c
uint8_t orig_45e0e0_best_angle(int x0, int y0, int x1, int y1, OrigPathScratch* log = nullptr);

// 0x45fd40 Bresenham setup
struct OrigLine {
    int32_t inc_axis = 0;   // p5: added to err when err < 0
    int32_t inc_diag = 0;   // p6: added to err when err >= 0
    int32_t diag_x = 0;     // p7: extra x step on diagonal moves
    int32_t diag_y = 0;     // p8
    int32_t axis_x = 0;     // p9: x step every move
    int32_t axis_y = 0;     // p10
    int32_t err = 0;        // p11
};
void orig_45fd40_line_setup(int x0, int y0, int x1, int y1, OrigLine& out);
// 0x45fe20 Bresenham step (updates err)
OrigPt orig_45fe20_line_step(int x, int y, OrigLine& line);

// 0x45e960 scan the straight line start->target; fill line hits/exits
void orig_45e960_scan_line(const OrigPathMap& map, OrigPathScratch& s, int x0, int y0, int x1, int y1,
                           int unit, uint32_t side, int8_t route_mode);
// 0x45e890 closest entry of buf[0..n) to (tx,ty) (Chebyshev); returns true if closer than (px,py)
bool orig_45e890_closest(const OrigPt* buf, uint32_t n, int px, int py, int tx, int ty,
                         uint32_t* best_dist, uint32_t* start_after_p, uint32_t* best_index);
// 0x45e1a0 single wall follower (right_hand = param_11 != 0 -> buffer B style)
uint32_t orig_45e1a0_follow_wall(const OrigPathMap& map, int cx, int cy, int wx, int wy, uint8_t dir,
                                 OrigPt* buf, uint32_t* count, uint32_t* start, int sx, int sy,
                                 char right_hand, int unit, uint32_t side, int8_t route_mode);
// 0x45e3b0 two wall followers in lockstep (A turns +4 first, B turns -4 first)
void orig_45e3b0_follow_both(const OrigPathMap& map, int cx, int cy, int wx, int wy, uint8_t dir,
                             OrigPt* bufA, uint32_t* countA, uint32_t* startA,
                             OrigPt* bufB, uint32_t* countB, uint32_t* startB,
                             int sx, int sy, int unit, uint32_t side, int8_t route_mode,
                             uint32_t* resA, uint32_t* resB);

// 0x45eaf0 FindPath(x0,y0, x1,y1, unit, side, &status, &remain, &length, routeMode)
// Returns a pointer into s.bufA / s.bufB (as the original returns 0x6d1928.. / 0x6d3870..).
OrigPt* orig_45eaf0_find_route(const OrigPathMap& map, OrigPathScratch& s, int x0, int y0, int x1, int y1,
                               int unit, uint32_t side, uint8_t* status, uint32_t* remain,
                               uint32_t* length, int8_t route_mode);

// 0x45f970 cut loops (first 12 starting entries)
OrigPt* orig_45f970_remove_loops(int cx, int cy, OrigPt* path, uint32_t* n);
// 0x45fa10 drop entries whose neighbours are adjacent (up to 12 checks)
OrigPt* orig_45fa10_drop_corners(int cx, int cy, OrigPt* path, uint32_t* n);
// 0x45fb00 straighten 2-step L-bends (routeMode 0 test), sets *changed
OrigPt* orig_45fb00_straighten(const OrigPathMap& map, int cx, int cy, int unit, uint32_t side,
                               OrigPt* path, uint32_t n, bool* changed);
// 0x45fcc0 smooth route (param_7 routeMode is passed to 0x45fb00, which ignores it and uses 0)
OrigPt* orig_45fcc0_smooth_route(const OrigPathMap& map, int cx, int cy, int unit, uint32_t side,
                                 OrigPt* path, uint32_t* n, int8_t route_mode);

// ---------------------------------------------------------------------------------------------
// 0x4936a0 GetNextSquare — only the route-store blocks.
// ---------------------------------------------------------------------------------------------
struct OrigUnitRoute {
    uint8_t dest_x = 0, dest_y = 0;   // +0x48 / +0x49
    uint8_t from_x = 0, from_y = 0;   // +0x4a / +0x4b blockFrom
    uint8_t to_x = 0, to_y = 0;       // +0x4c / +0x4d blockTo (output "next square")
    uint8_t step_x[12] = {};          // +0x5c..+0x67 (read as +0x5b + count: last slot = next)
    uint8_t step_y[12] = {};          // +0x68..+0x73
    uint8_t step_count = 0;           // +0x74
    uint8_t route_mode = 0;           // +0x75
    uint16_t len76 = 0;               // +0x76
    uint16_t wait78 = 0;              // +0x78
};
// 0x4936a0.c:228-296 + :324-325 — the "no stored route, wait == 0" block: FindPath with the unit's
// routeMode, smooth, keep at most 12 steps after the next square, store +0x76, escalate routeMode
// on failure. `unit_seq` is param_3 of 0x4936a0 (unit index within its side).
// Precondition (as in the original reaching :228): step_count == 0, wait78 == 0, blockFrom != dest,
// not the routeMode>=2 / state 7 / within-2 early-out of :59-68.
void orig_4936a0_fresh_route(const OrigPathMap& map, OrigPathScratch& s, OrigUnitRoute& r, int unit,
                             uint32_t side, uint32_t unit_seq);
// 0x4936a0.c:97-133 — detour when the stored next square is blocked and routeMode == 0:
// FindPath(routeMode 0), smooth, accept only if reached and length < +0x76 + 10. Accepted routes store
// path[0..n-1] (NOT path[1..n]: disasm 0x4938f6 reads the first entry). Returns true if :130
// "goto LAB_00493b5e" was taken (next square = blockFrom this tick); false = fell through to :134.
bool orig_4936a0_detour_route(const OrigPathMap& map, OrigPathScratch& s, OrigUnitRoute& r, int unit,
                              uint32_t side);

}  // namespace origpath

// ---------------------------------------------------------------------------------------------
// Implementation of the adapter over our GameWorld / MissionState::MapTile data.
// See orig_path.cpp for every place where our data cannot answer exactly.
// ---------------------------------------------------------------------------------------------
class GameWorldPathMap final : public origpath::OrigPathMap {
public:
    GameWorldPathMap(const GameWorld& world, const GameData& gd);

    int map_width() const override;
    int map_height() const override;
    uint32_t tile_flags(int x, int y) const override;
    uint8_t side_relation(uint8_t a, uint8_t b) const override;
    int8_t tmpl_terrain_class(int unit) const override;
    uint8_t tmpl_crushes(int unit) const override;
    uint8_t tmpl_is_infantry(int unit) const override;
    uint8_t tmpl_behavior(int unit) const override;
    int8_t tmpl_primary_weapon(int unit) const override;
    int32_t unit_state(int unit) const override;
    uint8_t unit_block_from_x(int unit) const override;
    uint8_t unit_block_from_y(int unit) const override;
    int16_t unit_target_index(int unit) const override;
    int8_t unit_target_side(int unit) const override;
    int16_t unit_repair_pad_index(int unit) const override;
    int16_t unit_object_index(int unit) const override;
    bool building_covers(uint8_t side, int16_t index, uint8_t x, uint8_t y) const override;
    bool target_unit_on(uint8_t side, int16_t index, int8_t x, int8_t y) const override;
    bool tile_unit_is_moving(int x, int y) const override;
    uint32_t hook_can_use_square(uint32_t result, int x, int y, uint32_t side, int16_t obj_index) const override;

private:
    const GameWorld& world_;
    const GameData& gd_;
};

}  // namespace d2k
