// Build & run:  g++ -std=c++20 -Wall -Wextra -O1 -Isrc tests/test_core.cpp -o test_core && ./test_core
#include <cstdio>
#include <cstdlib>
#include <set>

#include "core.hpp"

using namespace autodeco;

static int g_fail = 0;
#define CHECK(cond, msg)                                              \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("  FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); \
            ++g_fail;                                                 \
        } else {                                                      \
            std::printf("  ok:   %s\n", msg);                         \
        }                                                             \
    } while (0)

// ids used by the fake "source level":  500-599 = decoration, 1 = block, 8 = spike, 901 = move trigger
static bool fakeIsDeco(int id) { return id >= 500 && id < 600; }

static std::string makeSourceLevel() {
    std::string s = "kS38,1_40_2_125_3_255_11_255_12_255_13_255_4_-1_6_1000_7_1_15_1_18_0_8_1|,kA13,0,kA15,0,kA16,0;";
    // a good decoration cluster: 5 objects around (300..400, 200..260)
    s += "1,500,2,300,3,200,6,30,21,5,57,7.8;";     // group 57 must be stripped
    s += "1,501,2,330,3,215,4,1,22,9,64,1;";
    s += "1,502,2,360,3,230,32,1.5;";
    s += "1,503,2,390,3,245,43,1a2a3a1a1,41,1;";
    s += "1,504,2,400,3,260,24,3;";
    // a trigger-ish blob that must never be harvested (ids look like deco but carry trigger keys)
    s += "1,505,2,1000,3,200,51,3;1,506,2,1010,3,200,28,30,29,0;1,507,2,1020,3,200,10,0.5;";
    // real trigger id
    s += "1,901,2,1030,3,200,28,60,51,3;";
    // gameplay objects: must not become snippets
    s += "1,1,2,2000,3,105;1,8,2,2030,3,105;1,1,2,2060,3,105;";
    // a lone deco (too small for a snippet)
    s += "1,510,2,5000,3,300;";
    return s;
}

static std::vector<Obj> parseOut(std::string const& s) { return parseLevel(s); }

int main() {
    std::printf("[parse]\n");
    auto objs = parseLevel(makeSourceLevel());
    CHECK(objs.size() == 5 + 3 + 1 + 3 + 1, "header skipped, all objects parsed");
    CHECK(objs[0].id() == 500 && objs[0].x() == 300.f && objs[0].y() == 200.f, "id/x/y parsed");

    std::printf("[snippets]\n");
    auto snips = buildSnippets(objs, fakeIsDeco);
    CHECK(snips.size() == 1, "exactly one decoration cluster harvested (triggers/gameplay/lonely excluded)");
    if (snips.size() == 1) {
        auto const& s = snips[0];
        CHECK(s.objs.size() == 5, "cluster has 5 objects");
        bool noGroups = true, onlyVisual = true;
        for (auto const& o : s.objs)
            for (auto const& [k, v] : o.p) {
                if (k == 57) noGroups = false;
                if (!isVisualKey(k)) onlyVisual = false;
            }
        CHECK(noGroups, "group IDs stripped");
        CHECK(onlyVisual, "only whitelisted visual keys survive");
        float minY = 1e9f;
        for (auto const& o : s.objs) minY = std::min(minY, o.y());
        CHECK(std::abs(minY - 15.f) < 0.01f, "cluster bottom normalised (lowest object centre at y=15)");
        CHECK(std::abs(s.w - 130.f) < 0.01f && std::abs(s.h - 90.f) < 0.01f, "cluster footprint = bbox + 1 block");
    }

    std::printf("[trigger filtering]\n");
    CHECK(isTriggerId(901) && isTriggerId(1049) && isTriggerId(3010) && isTriggerId(3601), "known trigger IDs blocked");
    CHECK(!isTriggerId(1) && !isTriggerId(500) && !isTriggerId(1700), "normal IDs not blocked");

    // ---- a test level: ground at y=90, a platform of 10 blocks, spikes on the ground
    std::vector<Obstacle> obs;
    for (int i = 0; i < 10; ++i) {  // platform: x 600..900, top at y=180
        float x = 600 + i * 30;
        obs.push_back({{x - 15, 150, x + 15, 180}, true});
    }
    for (int i = 0; i < 4; ++i) {  // spikes on the ground at x=1200..1290
        float x = 1200 + i * 30;
        obs.push_back({{x - 15, 90, x + 15, 120}, false});
    }
    obs.push_back({{0, 90, 30, 120}, true});
    obs.push_back({{1500, 90, 1530, 120}, true});

    Params P;
    P.seed = 42;
    P.density = 1.0f;
    P.groundY = 90.f;
    P.clearance = 15.f;
    P.mode = 0;
    P.maxObjects = 5000;

    // widen the library a bit so there is variety
    std::vector<Snippet> lib;
    for (int i = 0; i < 4; ++i) {
        auto s = snips[0];
        s.w = 60.f + 30.f * i;
        lib.push_back(s);
    }

    std::printf("[decorate: surface mode]\n");
    auto r1 = decorate(lib, obs, P);
    auto placed = parseOut(r1.objects);
    CHECK(r1.snippets > 0 && placed.size() == r1.objectCount, "something was placed; counts consistent");

    bool nothingInsideSolids = true, nothingNearHazards = true, nothingUnderGround = true;
    for (auto const& o : placed) {
        float x = o.x(), y = o.y();
        if (y < 90.f) nothingUnderGround = false;
        for (auto const& b : obs) {
            if (b.solid && x > b.r.x0 + 1 && x < b.r.x1 - 1 && y > b.r.y0 + 1 && y < b.r.y1 - 1) nothingInsideSolids = false;
            if (!b.solid && x > b.r.x0 - 14.f && x < b.r.x1 + 14.f && y > b.r.y0 - 14.f && y < b.r.y1 + 14.f) nothingNearHazards = false;
        }
    }
    CHECK(nothingInsideSolids, "no decoration placed inside blocks");
    CHECK(nothingNearHazards, "clearance kept around hazards");
    CHECK(nothingUnderGround, "nothing below the ground line");

    bool onSurface = true;
    for (auto const& o : placed)
        if (!(o.y() >= 90.f && (o.y() < 180.f - 14.f || o.y() >= 180.f + 14.f))) onSurface = false;  // must be above ground or platform
    CHECK(onSurface, "surface mode puts everything on ground/platform tops");

    std::printf("[safety of emitted objects]\n");
    bool visualOnly = true, hd = true;
    for (auto const& o : placed) {
        for (auto const& [k, v] : o.p)
            if (!isVisualKey(k)) visualOnly = false;
        if (o.geti(103) != 1) hd = false;
        if (isTriggerId(o.id())) visualOnly = false;
    }
    CHECK(visualOnly, "output contains no trigger IDs and only visual keys");
    CHECK(hd, "high-detail flag set on every object (mini-laptop friendly)");

    std::printf("[determinism]\n");
    auto r2 = decorate(lib, obs, P);
    CHECK(r2.objects == r1.objects, "same seed -> identical output");
    Params Q = P;
    Q.seed = 43;
    CHECK(decorate(lib, obs, Q).objects != r1.objects, "different seed -> different output");

    std::printf("[limits]\n");
    Params L = P;
    L.maxObjects = 12;
    auto r3 = decorate(lib, obs, L);
    CHECK(r3.objectCount <= 12, "maxObjects cap respected");
    Params Z = P;
    Z.density = 0.f;
    CHECK(decorate(lib, obs, Z).objects.empty(), "density 0 places nothing");
    CHECK(decorate({}, obs, P).objects.empty(), "empty library places nothing");

    std::printf("[density]\n");
    Params D1 = P, D2 = P;
    D1.density = 0.2f;
    D2.density = 1.0f;
    CHECK(decorate(lib, obs, D1).objectCount < decorate(lib, obs, D2).objectCount, "higher density -> more decoration");

    std::printf("[scatter mode]\n");
    Params S = P;
    S.mode = 1;
    auto r4 = decorate(lib, obs, S);
    auto sc = parseOut(r4.objects);
    bool near = true, clear = true;
    for (auto const& o : sc) {
        bool close = false;
        for (auto const& b : obs)
            if (o.x() > b.r.x0 - 330 && o.x() < b.r.x1 + 330 && o.y() > b.r.y0 - 330 && o.y() < b.r.y1 + 330) close = true;
        if (!close) near = false;
        for (auto const& b : obs)
            if (b.solid && o.x() > b.r.x0 + 1 && o.x() < b.r.x1 - 1 && o.y() > b.r.y0 + 1 && o.y() < b.r.y1 - 1) clear = false;
    }
    CHECK(r4.snippets > 0, "scatter mode places clusters");
    CHECK(near && clear, "scatter clusters stay near gameplay and out of blocks");

    std::printf("[recolor / z-layer / mirror]\n");
    Params C = P;
    C.recolor = true;
    C.mainChannel = 1011;
    C.detailChannel = 1004;
    C.zLayer = -1;
    auto rc = parseOut(decorate(lib, obs, C).objects);
    bool recolored = !rc.empty(), zok = !rc.empty();
    for (auto const& o : rc) {
        if (o.geti(21) != 1011) recolored = false;
        if (o.p.count(22) && o.geti(22) != 1004) recolored = false;
        if (o.geti(24) != -1) zok = false;
    }
    CHECK(recolored, "recolor remaps main/detail channels");
    CHECK(zok, "z-layer override applied");

    Obj m;
    m.p[1] = "500";
    m.setf(2, 40.f);
    m.setf(3, 10.f);
    m.setf(6, 30.f);
    std::string out1;
    Params M;
    M.highDetail = false;
    emitObject(out1, m, 1000.f, 100.f, true, M);
    auto mo = parseLevel(out1)[0];
    CHECK(mo.x() == 960.f && mo.y() == 110.f, "mirror flips x around the anchor");
    CHECK(mo.geti(4) == 1 && mo.getf(6) == -30.f, "mirror toggles flipX and negates rotation");
    std::string out2;
    emitObject(out2, mo, 1000.f, 100.f, false, M);  // already flipped object, un-mirrored copy keeps flip
    CHECK(parseLevel(out2)[0].geti(4) == 1, "non-mirrored copy keeps flip flag");
    Obj fl = mo;
    std::string out3;
    emitObject(out3, fl, 0.f, 0.f, true, M);
    CHECK(parseLevel(out3)[0].geti(4, 0) == 0, "mirroring an already-flipped object un-flips it");

    std::printf("\n%s (%d failure%s)\n", g_fail ? "FAILED" : "ALL TESTS PASSED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
