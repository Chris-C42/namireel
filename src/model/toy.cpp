// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/toy.h"

#include <algorithm>

#include "model/toy_json.h"

namespace nr {

namespace {

// A quarter of a sine wave, 64 steps, times 32767.
constexpr int32_t kQuarterSine[65] = {
    0,     804,   1608,  2410,  3212,  4011,  4808,  5602,  6393,  7179,  7962,  8739,  9512,
    10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
    19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
    26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
    31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767};

// splitmix64's finaliser, as stepRoll uses it: neighbouring numbers come out unrelated.
uint32_t mix32(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return uint32_t(x >> 16);
}

uint32_t dice(uint32_t roll, uint32_t a, uint32_t b) {
    return mix32((uint64_t(roll) + 1u) * 0x9E3779B97F4A7C15ull + (uint64_t(a) + 1u) * 0xD1B54A32D192ED03ull +
                 (uint64_t(b) + 1u) * 0xA24BAED4963EE407ull);
}

int32_t isqrt(int64_t v) {
    if (v <= 0) return 0;
    int64_t bit = int64_t(1) << 60, r = 0;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return int32_t(r);
}

uint8_t velocityOf(int v) { return uint8_t(clamp(v, 1, 127)); }

int32_t choice(const int32_t* table, int n, int index) { return table[clamp(index, 0, n - 1)]; }

bool hitBefore(const ToyHit& a, const ToyHit& b) { return a.tick != b.tick ? a.tick < b.tick : a.thing < b.thing; }

// ---- the numbers ----

using Infos = std::array<ToyValueInfo, kToyValues>;

void put(Infos& t, int index, const char* key, int lo, int hi, int def) {
    ToyValueInfo& i = t[size_t(index)];
    i.key = key;
    i.lo = lo;
    i.hi = hi;
    i.def = def;
}

void putAll(Infos& t, int first, const char* key, int lo, int hi, const int* defs, int n) {
    for (int i = 0; i < n; ++i) put(t, first + i, (std::string(key) + char('1' + i)).c_str(), lo, hi, defs[i]);
}

Infos makeInfos(ToyKind kind) {
    Infos t;
    // Kick, snare, closed hat, clave; then small things for the bells and the stones.
    static const int kVoices[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    static const int kRingVoices[4] = {0, 2, 3, 4};
    static const int kRingPads[4] = {0, 1, 2, 13};
    static const int kBuoyPads[8] = {12, 7, 10, 13, 6, 14, 5, 11};
    static const int kPoolPads[8] = {12, 7, 6, 13, 11, 10, 5, 14};
    const int things = kind == ToyKind::Ring ? kToyRings : kToyThings;
    putAll(t, kToyVoice, "voice", 0, 15, kind == ToyKind::Ring ? kRingVoices : kVoices, things);
    putAll(t, kToyPad, "pad", 0, 15,
           kind == ToyKind::Ring ? kRingPads : (kind == ToyKind::Buoys ? kBuoyPads : kPoolPads), things);
    if (kind == ToyKind::Ring) {
        static const int kSteps[4] = {16, 16, 16, 12};
        static const int kHits[4] = {4, 2, 7, 5};
        static const int kTurn[4] = {0, 4, 2, 0};
        static const int kLevel[4] = {106, 98, 76, 84};
        put(t, kToyGate, "gate", 0, kToyGateChoices - 1, 2);
        put(t, kToyStray, "scatter", 0, 100, 15);
        put(t, kRingStep, "step", 0, kToyStepChoices - 1, 3);
        putAll(t, kRingSteps, "steps", 1, 32, kSteps, 4);
        putAll(t, kRingHits, "hits", 0, 32, kHits, 4);
        putAll(t, kRingTurn, "turn", 0, 31, kTurn, 4);
        putAll(t, kRingLevel, "level", 1, 127, kLevel, 4);
    } else if (kind == ToyKind::Buoys) {
        put(t, kToyGate, "gate", 0, kToyGateChoices - 1, 4);
        put(t, kToyStray, "stray", 0, 100, 50);
        put(t, kBuoyCount, "buoys", 1, kToyThings, 5);
        put(t, kBuoySwell, "swell", 0, 100, 60);
        put(t, kBuoyPeriod, "swing", 0, kBuoyPeriodChoices - 1, 2);
        put(t, kBuoySpread, "spread", 0, 8, 2);
    } else {
        put(t, kToyGate, "gate", 0, kToyGateChoices - 1, 3);
        put(t, kPoolPebbles, "pebbles", 1, kMaxPebbles, 3);
        put(t, kPoolWalls, "walls", 3, kToyThings, 6);
        put(t, kPoolGravity, "gravity", 0, 100, 35);
        put(t, kPoolSpin, "spin", -100, 100, 25);
        put(t, kPoolBounce, "bounce", 0, 100, 75);
        put(t, kPoolSnap, "snap", 0, kPoolSnapChoices - 1, 3);
    }
    return t;
}

const Infos& infosOf(ToyKind kind) {
    static const Infos tables[kToyKinds] = {makeInfos(ToyKind::Ring), makeInfos(ToyKind::Buoys), makeInfos(ToyKind::Pool)};
    return tables[clamp(int(kind), 0, kToyKinds - 1)];
}

// ---- the ring ----

void ringPass(const Toy& t, int32_t ticks, uint32_t roll, std::vector<ToyHit>& out) {
    const int32_t step = choice(kToySteps, kToyStepChoices, t.v[kRingStep]);
    const uint32_t scatter = uint32_t(clamp<int>(t.v[kToyStray], 0, 100));
    for (int32_t i = 0; int64_t(i) * step < ticks; ++i) {
        for (int r = 0; r < kToyRings; ++r) {
            const int steps = t.v[size_t(kRingSteps + r)], hits = t.v[size_t(kRingHits + r)];
            if (steps < 1 || hits < 1) continue;
            const int level = t.v[size_t(kRingLevel + r)];
            const bool own = ringHit(t, r, int(i % steps));
            ToyHit h;
            h.tick = i * step;
            h.thing = uint8_t(r);
            // The ring's first hit is an accent; the rest are a shade softer.
            const bool first = (i % steps) == t.v[size_t(kRingTurn + r)] % steps;
            int v = first ? level : level * 86 / 100;
            if (scatter > 0) {
                const uint32_t d = dice(roll, uint32_t(r), uint32_t(i));
                const uint32_t chance = (d >> 4) % 1000u;
                if (own) {
                    if (chance < scatter * 3u) continue;   // dropped: at most three in ten
                    v += (int((d >> 16) % 61u) - 30) * int(scatter) / 100;
                } else {
                    if (chance >= scatter * 2u) continue;  // a ghost: at most two in ten
                    v = level * int(35u + (d >> 16) % 25u) / 100;
                    h.ghost = true;
                }
            } else if (!own) {
                continue;
            }
            h.velocity = velocityOf(v);
            out.push_back(h);
        }
    }
}

// ---- the buoys ----

constexpr int32_t kSwellTicks = 8 * kPPQ;   // two bars of four from crest to crest

void buoyPass(const Toy& t, int32_t ticks, uint32_t roll, std::vector<ToyHit>& out) {
    const int swell = t.v[kBuoySwell], stray = t.v[kToyStray];
    for (int b = 0; b < toyThings(t); ++b) {
        const int32_t period = buoyPeriod(t, b);
        int32_t n = 0;
        for (int32_t at = buoyPhase(t, roll, b); at < ticks; at += period, ++n) {
            ToyHit h;
            h.tick = at;
            h.thing = uint8_t(b);
            // The crest lifts a bell to nearly twice what the trough does.
            int v = 26 + swell * (68 + 30 * buoySwell(at, b) / 32767) / 100;
            v += (int(dice(roll, 64u + uint32_t(b), uint32_t(n)) % 25u) - 12) * stray / 100;
            h.velocity = velocityOf(v);
            out.push_back(h);
        }
    }
    std::sort(out.begin(), out.end(), hitBefore);
}

// ---- the pool ----

// Lengths are in 2^20ths of the pool's radius and speeds in those a step.
constexpr int64_t kR = int64_t(1) << 20;
constexpr int64_t kFastest = kR / 10;       // no pebble goes further than this in a step
constexpr int64_t kRingSpeed = 2600;        // a touch softer than this makes no sound
constexpr int kSameWallSteps = 16;          // a wall, or a pebble, waits this long between two notes: a sixteenth
constexpr int kStillSteps = 128;            // two beats without a note: a wave washes in

struct Pebble {
    int64_t x = 0, y = 0, vx = 0, vy = 0;
    int lastRing = 0;    // the step it last rang on, or was thrown on
    int touched = -kSameWallSteps;
    int waves = 0;
};

int64_t q15(int64_t a, int64_t b) { return a * b / 32767; }

void hurl(Pebble& p, uint32_t phase, int64_t speed) {
    speed = std::min(speed, kFastest);
    p.vx = q15(speed, cos15(phase));
    p.vy = q15(speed, sin15(phase));
}

int spinOf(const Toy& t) { return t.v[kPoolSpin] * 3; }   // 65536ths of a turn a step

void runPool(const Toy& t, int32_t ticks, uint32_t roll, std::vector<ToyHit>* hits, PebbleTrace* trace) {
    const int pebbles = clamp<int>(t.v[kPoolPebbles], 1, kMaxPebbles), walls = toyThings(t);
    const int64_t g = t.v[kPoolGravity] * 20;
    const int64_t keep = 640 + t.v[kPoolBounce] * 384 / 100;           // of 1024: what a bounce gives back
    const int64_t wallSpeed = int64_t(spinOf(t)) * 6434 / 64;          // the wall's own, along itself
    const int64_t fall = isqrt(g * kR);                                // what gravity makes of half the pool
    const int32_t snap = choice(kPoolSnaps, kPoolSnapChoices, t.v[kPoolSnap]);

    Pebble ps[kMaxPebbles];
    for (int i = 0; i < pebbles; ++i) {
        const uint32_t a = dice(roll, 128u, uint32_t(i)), b = dice(roll, 129u, uint32_t(i));
        const int64_t out = kR * int64_t(15 + (a >> 16) % 45u) / 100;
        ps[i].x = q15(out, cos15(a & 0xFFFFu));
        ps[i].y = q15(out, sin15(a & 0xFFFFu));
        hurl(ps[i], b & 0xFFFFu, 21000 + int64_t((b >> 16) % 12000u) + fall / 2);
    }
    int lastOnWall[kToyThings];
    for (int& w : lastOnWall) w = -kSameWallSteps;

    if (trace) {
        trace->pebbles = pebbles;
        trace->xy.clear();
        trace->waves.clear();
        trace->xy.reserve(size_t(ticks / kPoolStep + 1) * size_t(pebbles) * 2u);
    }
    for (int n = 0; int64_t(n) * kPoolStep < ticks; ++n) {
        const uint32_t turn = uint32_t(n * spinOf(t)) & 0xFFFFu;
        for (int i = 0; i < pebbles; ++i) {
            Pebble& p = ps[i];
            if (n - p.lastRing >= kStillSteps) {
                // A wave: up and away, within a sixth of a turn either side of straight up.
                const uint32_t d = dice(roll, 130u + uint32_t(i), uint32_t(p.waves++));
                hurl(p, 49152u + (d & 0xFFFFu) % 21846u - 10923u, 24000 + int64_t((d >> 16) % 14000u) + fall * 3 / 2);
                p.lastRing = n;
                if (trace) {
                    PebbleTrace::Wave w;
                    w.tick = n * kPoolStep;
                    w.pebble = uint8_t(i);
                    trace->waves.push_back(w);
                }
            }
            p.vy += g;
            p.x += p.vx;
            p.y += p.vy;
            const int64_t r2 = p.x * p.x + p.y * p.y;
            if (r2 > kR * kR) {
                const int64_t r = isqrt(r2);
                const int64_t nx = p.x * 32767 / r, ny = p.y * 32767 / r;
                const int64_t into = q15(p.vx, nx) + q15(p.vy, ny);
                if (into > 0) {
                    int64_t along = q15(p.vy, nx) - q15(p.vx, ny);
                    along += (wallSpeed - along) / 5;   // the wall takes the pebble with it a little
                    int64_t back = -into * keep / 1024;
                    // The walls are rough: a pebble that only grazes one is turned well away from it,
                    // or it would skim round the pool and ring every wall it passed.
                    const int64_t least = (along < 0 ? -along : along) * 3 / 5;
                    if (-back < least) {
                        back = -least;
                        along = along * 4 / 5;
                    }
                    p.vx = clamp(q15(back, nx) - q15(along, ny), -kFastest, kFastest);
                    p.vy = clamp(q15(back, ny) + q15(along, nx), -kFastest, kFastest);
                }
                p.x = q15(kR, nx);
                p.y = q15(kR, ny);
                if (into > kRingSpeed && n - p.touched >= kSameWallSteps) {
                    // The wall whose middle is nearest where it struck.
                    int wall = 0;
                    int64_t best = -(int64_t(1) << 62);
                    for (int k = 0; k < walls; ++k) {
                        const uint32_t mid = turn + uint32_t(k * 65536 / walls);
                        const int64_t dot = nx * cos15(mid) + ny * sin15(mid);
                        if (dot > best) {
                            best = dot;
                            wall = k;
                        }
                    }
                    p.touched = n;
                    if (n - lastOnWall[wall] >= kSameWallSteps) {
                        lastOnWall[wall] = n;
                        p.lastRing = n;
                        int32_t at = n * kPoolStep;
                        if (snap > 0) at = (at + snap / 2) / snap * snap;
                        if (hits && at < ticks) {
                            ToyHit h;
                            h.tick = at;
                            h.thing = uint8_t(wall);
                            h.velocity = velocityOf(int(34 + into * 60 / 32768));
                            hits->push_back(h);
                        }
                    }
                }
            }
            if (trace) {
                trace->xy.push_back(int16_t(p.x * kPoolRadius / kR));
                trace->xy.push_back(int16_t(p.y * kPoolRadius / kR));
            }
        }
    }
    if (!hits) return;
    std::stable_sort(hits->begin(), hits->end(), hitBefore);
    // Two hits of one wall that the grid brought together are one, the harder.
    size_t kept = 0;
    for (const ToyHit& h : *hits) {
        if (kept > 0 && (*hits)[kept - 1].tick == h.tick && (*hits)[kept - 1].thing == h.thing) {
            (*hits)[kept - 1].velocity = std::max((*hits)[kept - 1].velocity, h.velocity);
            continue;
        }
        (*hits)[kept++] = h;
    }
    hits->resize(kept);
}

}  // namespace

const char* toyKindName(ToyKind kind) {
    static const char* const kNames[kToyKinds] = {"ring", "bell buoys", "rock pool"};
    return kNames[clamp(int(kind), 0, kToyKinds - 1)];
}

const char* toyKindId(ToyKind kind) {
    static const char* const kIds[kToyKinds] = {"ring", "buoys", "pool"};
    return kIds[clamp(int(kind), 0, kToyKinds - 1)];
}

bool equal(const Toy& a, const Toy& b) {
    return a.kind == b.kind && a.seed == b.seed && a.vary == b.vary && a.base == b.base && a.offset == b.offset && a.v == b.v;
}

bool sameToy(const ToyPtr& a, const ToyPtr& b) { return a == b || (a && b && equal(*a, *b)); }

const ToyValueInfo& toyValueInfo(ToyKind kind, int index) {
    return infosOf(kind)[size_t(clamp(index, 0, int(kToyValues) - 1))];
}

Toy newToy(ToyKind kind, uint32_t seed, uint8_t base) {
    Toy t;
    t.kind = kind;
    t.seed = seed;
    t.base = std::min<uint8_t>(base, 127);
    for (int i = 0; i < kToyValues; ++i) t.v[size_t(i)] = int16_t(toyValueInfo(kind, i).def);
    return t;
}

Toy tidyToy(const Toy& toy) {
    Toy t = toy;
    if (int(t.kind) >= kToyKinds) t.kind = ToyKind::Ring;
    t.base = std::min<uint8_t>(t.base, 127);
    t.offset = std::max<int32_t>(t.offset, 0);
    for (int i = 0; i < kToyValues; ++i) {
        const ToyValueInfo& info = toyValueInfo(t.kind, i);
        t.v[size_t(i)] = info.used() ? int16_t(clamp<int>(t.v[size_t(i)], info.lo, info.hi)) : int16_t(0);
    }
    return t;
}

Toy withToyValue(const Toy& toy, int index, int value) {
    Toy t = toy;
    if (index < 0 || index >= kToyValues) return t;
    const ToyValueInfo& info = toyValueInfo(t.kind, index);
    if (info.used()) t.v[size_t(index)] = int16_t(clamp(value, info.lo, info.hi));
    return t;
}

Toy rerolled(const Toy& toy) {
    Toy t = toy;
    t.seed = mix32((uint64_t(toy.seed) + 1u) * 0x9E3779B97F4A7C15ull);
    if (t.seed == toy.seed) ++t.seed;
    return t;
}

bool rollMatters(const Toy& toy) { return toy.kind == ToyKind::Pool || toy.v[kToyStray] > 0; }

int toyThings(const Toy& toy) {
    switch (toy.kind) {
    case ToyKind::Buoys: return clamp<int>(toy.v[kBuoyCount], 1, kToyThings);
    case ToyKind::Pool: return clamp<int>(toy.v[kPoolWalls], 3, kToyThings);
    default: return kToyRings;
    }
}

uint32_t passRoll(const Toy& toy, int64_t tapeTick) {
    const uint64_t place = toy.vary ? uint64_t(tapeTick) * 0x9E3779B97F4A7C15ull : 0u;
    return mix32(place + (uint64_t(toy.seed) + 1u) * 0xD1B54A32D192ED03ull);
}

void toyPass(const Toy& toy, int32_t ticks, uint32_t roll, std::vector<ToyHit>& out) {
    out.clear();
    ticks = std::min(ticks, kMaxToyPass);
    if (ticks <= 0) return;
    switch (toy.kind) {
    case ToyKind::Buoys: buoyPass(toy, ticks, roll, out); break;
    case ToyKind::Pool: runPool(toy, ticks, roll, &out, nullptr); break;
    default: ringPass(toy, ticks, roll, out); break;
    }
}

bool ringHit(const Toy& toy, int ring, int step) {
    if (ring < 0 || ring >= kToyRings) return false;
    const int steps = toy.v[size_t(kRingSteps + ring)];
    if (steps < 1) return false;
    const int hits = std::min<int>(toy.v[size_t(kRingHits + ring)], steps);
    const int at = (((step - toy.v[size_t(kRingTurn + ring)]) % steps) + steps) % steps;
    return at * hits % steps < hits;
}

int32_t buoyPeriod(const Toy& toy, int buoy) {
    return choice(kBuoyPeriods, kBuoyPeriodChoices, toy.v[kBuoyPeriod]) / 4 * (4 + buoy * toy.v[kBuoySpread]);
}

int32_t buoyPhase(const Toy& toy, uint32_t roll, int buoy) {
    // Quarters of the first buoy's swing, so whatever the roll they ring on one grid.
    const int32_t quarter = choice(kBuoyPeriods, kBuoyPeriodChoices, toy.v[kBuoyPeriod]) / 4;
    const int32_t quarters = buoyPeriod(toy, buoy) / quarter;
    const int32_t most = quarters * clamp<int>(toy.v[kToyStray], 0, 100) / 100;
    return most > 0 ? quarter * int32_t(dice(roll, 63u, uint32_t(buoy)) % uint32_t(most + 1)) % (quarters * quarter) : 0;
}

int32_t buoySwell(int32_t tick, int buoy) {
    const int64_t phase = int64_t(tick % kSwellTicks) * 65536 / kSwellTicks;
    return sin15(uint32_t(phase - buoy * 5000));
}

void pebbleTrace(const Toy& toy, int32_t ticks, uint32_t roll, PebbleTrace& out) {
    runPool(toy, clamp(ticks, 0, kMaxToyPass), roll, nullptr, &out);
}

uint16_t poolTurn(const Toy& toy, int32_t tick) { return uint16_t(uint32_t(tick / kPoolStep * spinOf(toy)) & 0xFFFFu); }

int32_t sin15(uint32_t phase) {
    phase &= 0xFFFFu;
    const uint32_t half = phase & 0x7FFFu;
    const uint32_t q = half <= 0x4000u ? half : 0x8000u - half;   // 0..16384, up the first quarter
    const uint32_t i = q >> 8, f = q & 0xFFu;
    const int32_t v = i >= 64 ? kQuarterSine[64] : kQuarterSine[i] + (kQuarterSine[i + 1] - kQuarterSine[i]) * int32_t(f) / 256;
    return (phase & 0x8000u) ? -v : v;
}

// ---- in a file ----

nlohmann::ordered_json toyToJson(const Toy& t) {
    using ojson = nlohmann::ordered_json;
    ojson j = ojson::object();
    j["kind"] = toyKindId(t.kind);
    j["seed"] = t.seed;
    j["vary"] = t.vary;
    j["base"] = int(t.base);
    if (t.offset != 0) j["offset"] = t.offset;
    ojson values = ojson::object();
    for (int i = 0; i < kToyValues; ++i) {
        const ToyValueInfo& info = toyValueInfo(t.kind, i);
        if (info.used()) values[info.key] = int(t.v[size_t(i)]);
    }
    j["values"] = std::move(values);
    return j;
}

namespace {

int64_t wholeOr(const nlohmann::json& j, const char* key, int64_t otherwise, int64_t lo, int64_t hi) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return otherwise;
    if (it->is_number_integer()) {
        if (it->is_number_unsigned() && it->get<uint64_t>() > uint64_t(hi)) return hi;
        return clamp(it->get<int64_t>(), lo, hi);
    }
    const double d = it->get<double>();
    return d == d ? int64_t(clamp(d, double(lo), double(hi))) : otherwise;
}

}  // namespace

bool toyFromJson(const nlohmann::json& j, Toy* out) {
    if (!j.is_object()) return false;
    const auto kind = j.find("kind");
    if (kind == j.end() || !kind->is_string()) return false;
    const std::string id = kind->get<std::string>();
    int k = 0;
    while (k < kToyKinds && id != toyKindId(ToyKind(k))) ++k;
    if (k == kToyKinds) return false;
    Toy t = newToy(ToyKind(k), uint32_t(wholeOr(j, "seed", 1, 0, UINT32_MAX)), uint8_t(wholeOr(j, "base", 60, 0, 127)));
    const auto vary = j.find("vary");
    t.vary = vary != j.end() && vary->is_boolean() && vary->get<bool>();
    t.offset = int32_t(wholeOr(j, "offset", 0, 0, kMaxToyPass));
    const auto values = j.find("values");
    if (values != j.end() && values->is_object()) {
        for (int i = 0; i < kToyValues; ++i) {
            const ToyValueInfo& info = toyValueInfo(t.kind, i);
            if (info.used()) t.v[size_t(i)] = int16_t(wholeOr(*values, info.key.c_str(), info.def, info.lo, info.hi));
        }
    }
    *out = tidyToy(t);
    return true;
}

}  // namespace nr
