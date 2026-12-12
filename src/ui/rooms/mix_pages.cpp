// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/mix_pages.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "audio/master_chain.h"
#include "audio/renderer.h"

namespace nr {

namespace {

constexpr float kFineStep = 0.005f;
constexpr float kSnap = 0.004f;   // within this of a centre (pan, a flat EQ band) the value lands on it

const char* const kLevel[8] = {"level 1", "level 2", "level 3", "level 4", "level 5", "level 6", "level 7", "level 8"};
const char* const kPan[8] = {"pan 1", "pan 2", "pan 3", "pan 4", "pan 5", "pan 6", "pan 7", "pan 8"};
const char* const kSendA[8] = {"send a 1", "send a 2", "send a 3", "send a 4",
                               "send a 5", "send a 6", "send a 7", "send a 8"};
const char* const kSendB[8] = {"send b 1", "send b 2", "send b 3", "send b 4",
                               "send b 5", "send b 6", "send b 7", "send b 8"};

std::string fmt(const char* f, double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, f, v);
    return buf;
}

std::string dbSigned(float db) {
    if (std::fabs(db) < 0.05f) return "0.0 db";
    return fmt("%+.1f db", db);
}

std::string hzText(float hz) {
    if (hz >= 9950.f) return fmt("%.0f khz", hz / 1000.f);
    if (hz >= 1000.f) return fmt("%.1f khz", hz / 1000.f);
    return fmt("%.0f hz", hz);
}

std::string msText(float ms) {
    if (ms >= 1000.f) return fmt("%.2f s", ms / 1000.f);
    if (ms >= 10.f) return fmt("%.0f ms", ms);
    return fmt("%.1f ms", ms);
}

std::string ratioText(float ratio) {
    if (ratio < 1.005f) return "off";
    if (ratio >= 9.95f) return fmt("%.0f:1", ratio);
    return fmt("%.1f:1", ratio);
}

bool isMix(const ParamInfo* p) { return p && p->id && std::strcmp(p->id, "mix") == 0; }

}  // namespace

// ---- pages ----

int MixPage::section() const {
    switch (kind) {
    case MixKind::Levels: return 0;
    case MixKind::Sends: return 1;
    case MixKind::Bus: return 2 + group;
    default: return 5;
    }
}

const ModuleState& busModule(const Master& m, int bus) {
    return bus == kBusMaster ? m.fx : m.sendFx[(size_t)(bus == kBusB ? 1 : 0)];
}

ModuleState& busModule(Master& m, int bus) {
    return bus == kBusMaster ? m.fx : m.sendFx[(size_t)(bus == kBusB ? 1 : 0)];
}

int busSlot(int bus) { return bus == kBusMaster ? 0 : (bus == kBusB ? 2 : 1); }

const char* busLabel(int bus) { return bus == kBusMaster ? "master fx" : (bus == kBusB ? "send b" : "send a"); }

int mixPages(const Studio& s, MixPage* out) {
    int n = 0;
    for (int k = 0; k < 2; ++k) {
        out[n] = MixPage();
        out[n].kind = MixKind::Levels;
        out[n++].group = k;
    }
    for (int k = 0; k < 2; ++k) {
        out[n] = MixPage();
        out[n].kind = MixKind::Sends;
        out[n++].group = k;
    }
    const Master& m = s.doc.project().master;
    for (int bus = 0; bus < 3; ++bus) {
        const ModuleState& ms = busModule(m, bus);
        const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
        if (info && info->kind != ModuleKind::Effect) info = nullptr;   // only an effect can play there
        const int pages = info ? clamp(info->pageCount, 1, kPagesPerModule) : 1;
        for (int p = 0; p < pages; ++p) {
            out[n] = MixPage();
            out[n].kind = MixKind::Bus;
            out[n].group = bus;
            out[n].modPage = p;
            out[n++].info = info;
        }
    }
    const MixKind last[3] = {MixKind::Eq, MixKind::Comp, MixKind::Out};
    for (MixKind k : last) {
        out[n] = MixPage();
        out[n++].kind = k;
    }
    return n;
}

void busChoices(const Studio& s, std::vector<const ModuleInfo*>& out) {
    out.clear();
    out.push_back(nullptr);
    for (int i = 0; i < s.registry.count(ModuleKind::Effect); ++i) out.push_back(s.registry.at(ModuleKind::Effect, i));
}

int busChoiceOf(const std::vector<const ModuleInfo*>& choices, const std::string& id) {
    for (size_t i = 0; i < choices.size(); ++i) {
        if (!choices[i] && id.empty()) return (int)i;
        if (choices[i] && id == choices[i]->id) return (int)i;
    }
    return -1;
}

std::string mixDbText(float gain) {
    if (!(gain > 0.00001f)) return "off";
    const double db = 20.0 * std::log10(double(gain));
    return fmt("%.1f db", std::fabs(db) < 0.05 ? 0.0 : db);
}

std::string mixPanText(float pan) {
    const int v = int(std::lround((pan - 0.5f) * 200.f));
    if (v == 0) return "0 c";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d %s", v < 0 ? -v : v, v < 0 ? "l" : "r");
    return buf;
}

// ---- the page model ----

MixPage MixPages::at(const Studio& s, int page) const {
    MixPage pages[kMaxMixPages];
    const int n = mixPages(s, pages);
    return pages[clamp(page, 0, n - 1)];
}

int MixPages::pageCount(const Studio& s) const {
    MixPage pages[kMaxMixPages];
    return mixPages(s, pages);
}

int MixPages::trackOf(const MixPage& p, int hue) {
    if (p.kind != MixKind::Levels && p.kind != MixKind::Sends) return -1;
    return p.group * 4 + (hue & 3);
}

std::string MixPages::pageName(const Studio& s, int page) const {
    const MixPage p = at(s, page);
    switch (p.kind) {
    case MixKind::Levels: return p.group == 0 ? "1-4" : "5-8";
    case MixKind::Sends: return p.group == 0 ? "sends 1-4" : "sends 5-8";
    case MixKind::Bus: {
        std::string name = busLabel(p.group);
        if (p.info && p.info->pageCount > 1) name += std::string(" ") + p.info->pages[p.modPage].name;
        return name;
    }
    case MixKind::Eq: return "eq";
    case MixKind::Comp: return "comp";
    case MixKind::Out: return "out";
    }
    return "";
}

const ParamInfo* MixPages::param(const MixPage& p, int row, int hue, int* index) const {
    if (p.kind != MixKind::Bus || !p.info) return nullptr;
    const PageInfo& pi = p.info->pages[p.modPage];
    const ParamInfo* info = row == 0 ? &pi.main[hue & 3] : &pi.alt[hue & 3];
    if (!info->id) return nullptr;
    if (index) *index = paramIndex(p.modPage, row, hue & 3);
    return info;
}

CellInfo MixPages::cell(const Studio& s, int page, int row, int hue) const {
    CellInfo c;
    const MixPage p = at(s, page);
    switch (p.kind) {
    case MixKind::Levels: {
        const int t = trackOf(p, hue);
        c.name = row == 0 ? kLevel[t] : kPan[t];
        c.bipolar = row == 1;
        break;
    }
    case MixKind::Sends: {
        const int t = trackOf(p, hue);
        c.name = row == 0 ? kSendA[t] : kSendB[t];
        break;
    }
    case MixKind::Bus: {
        const ParamInfo* pi = param(p, row, hue, nullptr);
        if (!pi) break;
        c.name = pi->name;
        c.steps = pi->curve == ParamCurve::Stepped ? pi->steps : 0;
        c.bipolar = pi->bipolar;
        break;
    }
    case MixKind::Eq: {
        static const char* const kNames[4] = {"low", "mid", "freq", "high"};
        if (row != 0) break;
        c.name = kNames[hue & 3];
        c.bipolar = hue != 2;
        break;
    }
    case MixKind::Comp: {
        static const char* const kNames[4] = {"threshold", "ratio", "attack", "release"};
        if (row == 0) c.name = kNames[hue & 3];
        else if (hue == 0) c.name = "make-up";
        break;
    }
    case MixKind::Out: {
        static const char* const kNames[3] = {"return a", "return b", "master"};
        if (row == 0 && hue < 3) c.name = kNames[hue];
        break;
    }
    }
    return c;
}

// Which Master value an EQ, compressor, or out cell moves; nullptr for an empty cell.
static float* masterField(Master& m, MixKind kind, int row, int hue) {
    switch (kind) {
    case MixKind::Eq: {
        // Blue low, green mid, white the bell's frequency, orange high.
        static const int kAt[4] = {0, 1, 3, 2};
        return row == 0 ? &m.eq[kAt[hue & 3]] : nullptr;
    }
    case MixKind::Comp:
        if (row == 0) return &m.comp[hue & 3];
        return hue == 0 ? &m.comp[4] : nullptr;
    case MixKind::Out:
        if (row != 0 || hue > 2) return nullptr;
        return hue == 2 ? &m.level : &m.sendReturn[hue];
    default: return nullptr;
    }
}

float MixPages::get(const Studio& s, const MixPage& p, int row, int hue) const {
    const Project& pr = s.doc.project();
    switch (p.kind) {
    case MixKind::Levels: {
        const Strip& st = pr.strips[(size_t)trackOf(p, hue)];
        return row == 0 ? st.level : st.pan;
    }
    case MixKind::Sends: return pr.strips[(size_t)trackOf(p, hue)].send[row & 1];
    case MixKind::Bus: {
        int index = 0;
        if (!param(p, row, hue, &index)) return 0.f;
        return busModule(pr.master, p.group).params[(size_t)index];
    }
    default: {
        // Only read: the field finder takes the master by reference to serve put() as well.
        const float* f = masterField(const_cast<Master&>(pr.master), p.kind, row, hue);
        return f ? *f : 0.f;
    }
    }
}

bool MixPages::put(Studio& s, const MixPage& p, int row, int hue, float v) {
    v = clamp(v, 0.f, 1.f);
    switch (p.kind) {
    case MixKind::Levels:
    case MixKind::Sends: {
        const int t = trackOf(p, hue);
        Strip st = s.doc.project().strips[(size_t)t];
        float& field = p.kind == MixKind::Sends ? st.send[row & 1] : (row == 0 ? st.level : st.pan);
        if (p.kind == MixKind::Levels && row == 1 && std::fabs(v - 0.5f) < kSnap) v = 0.5f;   // easy to find the centre
        if (field == v) return false;
        field = v;
        s.doc.setStrip(t, st);
        return true;
    }
    case MixKind::Bus: {
        int index = 0;
        if (!param(p, row, hue, &index)) return false;
        Master m = s.doc.project().master;
        float& field = busModule(m, p.group).params[(size_t)index];
        if (field == v) return false;
        field = v;
        s.doc.setMaster(m);
        return true;
    }
    default: {
        Master m = s.doc.project().master;
        float* f = masterField(m, p.kind, row, hue);
        if (!f) return false;
        // An EQ gain lands on 0 dB near the middle, so a band moved and brought back is flat
        // again and drops out of the chain.
        if (p.kind == MixKind::Eq && hue != 2 && std::fabs(v - 0.5f) < kSnap) v = 0.5f;
        if (*f == v) return false;
        *f = v;
        s.doc.setMaster(m);
        return true;
    }
    }
}

float MixPages::norm(const Studio& s, int page, int row, int hue) const { return get(s, at(s, page), row, hue); }

std::string MixPages::text(const Studio& s, int page, int row, int hue) const {
    const MixPage p = at(s, page);
    const float v = get(s, p, row, hue);
    switch (p.kind) {
    case MixKind::Levels: return row == 0 ? mixDbText(stripLevelToGain(v)) : mixPanText(v);
    case MixKind::Sends: return mixDbText(sendLevelToGain(v));
    case MixKind::Bus: {
        const ParamInfo* pi = param(p, row, hue, nullptr);
        if (!pi) return "";
        char buf[48];
        formatParam(*pi, v, buf, sizeof buf);
        return buf;
    }
    case MixKind::Eq: return hue == 2 ? hzText(eqMidHz(v)) : dbSigned(eqGainDb(v));
    case MixKind::Comp:
        if (row == 1) return dbSigned(compMakeupDb(v));
        switch (hue) {
        case 0: return fmt("%.1f db", compThresholdDb(v));
        case 1: return ratioText(compRatio(v));
        case 2: return msText(compAttackMs(v));
        default: return msText(compReleaseMs(v));
        }
    case MixKind::Out: return hue == 2 ? mixDbText(masterLevelToGain(v)) : mixDbText(sendReturnToGain(v));
    }
    return "";
}

bool MixPages::nudge(Studio& s, int page, int row, int hue, float delta) {
    const MixPage p = at(s, page);
    if (!cell(s, page, row, hue).name) return false;
    return put(s, p, row, hue, get(s, p, row, hue) + delta);
}

bool MixPages::step(Studio& s, int page, int row, int hue, int steps) {
    const MixPage p = at(s, page);
    if (!cell(s, page, row, hue).name) return false;
    const ParamInfo* pi = param(p, row, hue, nullptr);
    const float v = get(s, p, row, hue);
    if (!pi || pi->curve != ParamCurve::Stepped) return put(s, p, row, hue, v + kFineStep * float(steps));
    const int n = pi->steps;
    int pos = stepOf(v, n) + steps;
    if (pi->wrap) pos = ((pos % n) + n) % n;
    else pos = clamp(pos, 0, n - 1);
    return put(s, p, row, hue, n > 1 ? float(pos) / float(n - 1) : 0.f);
}

bool MixPages::reset(Studio& s, int page, int row, int hue) {
    const MixPage p = at(s, page);
    if (!cell(s, page, row, hue).name) return false;
    float def = 0.f;
    switch (p.kind) {
    case MixKind::Levels: def = row == 0 ? Strip().level : Strip().pan; break;
    case MixKind::Sends: def = 0.f; break;
    case MixKind::Bus: {
        const ParamInfo* pi = param(p, row, hue, nullptr);
        def = pi->def;
        if (p.group != kBusMaster && isMix(pi)) def = 1.f;   // a send's effect is fully wet
        break;
    }
    default: {
        Master m;   // the defaults
        def = *masterField(m, p.kind, row, hue);
        break;
    }
    }
    return put(s, p, row, hue, def);
}

}  // namespace nr
