#pragma once
// ============================================================================
//  Auto Decorator - placement engine
//
//  Deliberately free of any Geometry Dash / Geode types so it can be compiled
//  and unit-tested on any machine (see tests/test_core.cpp).
//  The Geode glue lives in main.cpp.
// ============================================================================
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace autodeco {

inline constexpr int kNoZOverride = std::numeric_limits<int>::min();

// ---------------------------------------------------------------- geometry --
struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

inline Rect expand(Rect r, float d) {
    return {r.x0 - d, r.y0 - d, r.x1 + d, r.y1 + d};
}

// Touching edges do NOT count as overlapping.
inline bool overlaps(Rect const& a, Rect const& b) {
    return a.x0 < b.x1 && a.x1 > b.x0 && a.y0 < b.y1 && a.y1 > b.y0;
}

// Spatial hash for fast "does this rect hit anything" queries.
class Grid {
public:
    explicit Grid(float cell = 60.f) : m_cell(cell) {}

    void add(Rect const& r) {
        int id = static_cast<int>(m_rects.size());
        m_rects.push_back(r);
        forCells(r, [&](int cx, int cy) { m_cells[key(cx, cy)].push_back(id); });
    }

    bool hits(Rect const& q) const {
        bool hit = false;
        forCells(q, [&](int cx, int cy) {
            if (hit) return;
            auto it = m_cells.find(key(cx, cy));
            if (it == m_cells.end()) return;
            for (int id : it->second) {
                if (overlaps(m_rects[id], q)) {
                    hit = true;
                    return;
                }
            }
        });
        return hit;
    }

private:
    static int64_t key(int cx, int cy) {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(cy));
    }

    template <class F>
    void forCells(Rect const& r, F&& f) const {
        int x0 = static_cast<int>(std::floor(r.x0 / m_cell));
        int x1 = static_cast<int>(std::floor(r.x1 / m_cell));
        int y0 = static_cast<int>(std::floor(r.y0 / m_cell));
        int y1 = static_cast<int>(std::floor(r.y1 / m_cell));
        for (int cx = x0; cx <= x1; ++cx)
            for (int cy = y0; cy <= y1; ++cy) f(cx, cy);
    }

    float m_cell;
    std::vector<Rect> m_rects;
    std::unordered_map<int64_t, std::vector<int>> m_cells;
};

// --------------------------------------------------------- level objects ----
// One object of a GD level string: "1,917,2,45,3,105,6,30;"  (key,value pairs)
struct Obj {
    std::map<int, std::string> p;

    int geti(int key, int def = 0) const {
        auto it = p.find(key);
        if (it == p.end()) return def;
        int v = def;
        auto const& s = it->second;
        auto r = std::from_chars(s.data(), s.data() + s.size(), v);
        return r.ec == std::errc() ? v : def;
    }
    float getf(int key, float def = 0.f) const {
        auto it = p.find(key);
        if (it == p.end()) return def;
        float v = def;
        auto const& s = it->second;
        auto r = std::from_chars(s.data(), s.data() + s.size(), v);
        return r.ec == std::errc() ? v : def;
    }
    void setf(int key, float v) {
        v = std::round(v * 1000.f) / 1000.f;
        char buf[48];
        auto r = std::to_chars(buf, buf + sizeof(buf), v);
        p[key] = std::string(buf, r.ptr);
    }
    void seti(int key, int v) { p[key] = std::to_string(v); }

    int id() const { return geti(1); }
    float x() const { return getf(2); }
    float y() const { return getf(3); }
};

inline std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    size_t pos = 0;
    while (true) {
        size_t e = s.find(sep, pos);
        if (e == std::string_view::npos) {
            out.push_back(s.substr(pos));
            break;
        }
        out.push_back(s.substr(pos, e - pos));
        pos = e + 1;
    }
    return out;
}

// Parses a decompressed level string. The header segment ("kS38,...,kA13,0")
// is skipped automatically because its keys are not numeric.
inline std::vector<Obj> parseLevel(std::string_view level) {
    std::vector<Obj> out;
    for (auto seg : split(level, ';')) {
        if (seg.empty()) continue;
        auto t = split(seg, ',');
        if (t.size() < 2 || t.size() % 2 != 0) continue;
        Obj o;
        bool ok = true;
        for (size_t i = 0; i < t.size(); i += 2) {
            int key = 0;
            auto r = std::from_chars(t[i].data(), t[i].data() + t[i].size(), key);
            if (r.ec != std::errc() || r.ptr != t[i].data() + t[i].size()) {
                ok = false;
                break;
            }
            o.p[key] = std::string(t[i + 1]);
        }
        if (ok && o.p.count(1)) out.push_back(std::move(o));
    }
    return out;
}

// ---------------------------------------------------- safety / filtering -----
// Known trigger / logic object IDs. Being on this list only ever REMOVES an
// object from the decoration library, so false positives are harmless.
inline bool isTriggerId(int id) {
    static constexpr int ids[] = {
        22,   23,   24,   25,   26,   27,   28,   29,   30,   31,   32,   33,   34,   55,   56,
        57,   58,   59,   104,  105,  221,  717,  718,  743,  744,  899,  900,  901,  915,  1006,
        1007, 1049, 1268, 1346, 1347, 1520, 1585, 1595, 1611, 1612, 1613, 1615, 1616, 1811, 1812,
        1814, 1815, 1817, 1818, 1819, 1912, 1913, 1914, 1915, 1916, 1917, 1918, 1932, 2015, 2016,
        2062, 2066, 2067, 2068};
    if (id >= 2899 && id <= 3099) return true;  // 2.2 triggers
    if (id >= 3600 && id <= 3700) return true;  // 2.2 triggers (end/sfx/event/...)
    return std::find(std::begin(ids), std::end(ids), id) != std::end(ids);
}

// Properties that only trigger-like objects carry (target group, duration, ...).
inline bool hasTriggerKeys(Obj const& o) {
    static constexpr int keys[] = {10, 11, 23, 28, 29, 30, 45, 46, 47, 48, 51, 52, 56, 62, 63, 71, 72};
    for (int k : keys)
        if (o.p.count(k)) return true;
    return false;
}

// Only purely visual properties survive. Groups (57), target IDs (51), etc.
// are dropped so harvested decoration can never hook into the target level's
// triggers or change gameplay.
inline bool isVisualKey(int k) {
    static constexpr int keep[] = {1,  2,  3,  4,  5,  6,  21, 22, 24, 25, 32, 41,
                                   42, 43, 44, 64, 65, 66, 67, 103, 128, 129, 131, 132};
    return std::find(std::begin(keep), std::end(keep), k) != std::end(keep);
}

// ------------------------------------------------------------- snippets -----
// A small cluster of decoration objects, stored relative to its anchor:
// x is centred on the cluster, y = 0 is the bottom edge of the cluster.
struct Snippet {
    std::vector<Obj> objs;
    float w = 0, h = 0;
    bool mirrorable = true;
};

struct SnippetOpts {
    float link = 45.f;      // objects closer than this (1.5 blocks) belong to one cluster
    float maxSpan = 300.f;  // clusters larger than this are split on a fixed grid
    float cell = 120.f;     // grid size used when splitting oversized clusters
    size_t minObjs = 3;     // ignore lonely objects
    size_t maxObjs = 60;    // ignore giant dense clumps
};

namespace detail {

inline Snippet makeSnippet(std::vector<Obj const*> const& list) {
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    for (auto const* o : list) {
        minx = std::min(minx, o->x());
        maxx = std::max(maxx, o->x());
        miny = std::min(miny, o->y());
        maxy = std::max(maxy, o->y());
    }
    float ox = (minx + maxx) / 2.f, oy = miny - 15.f;

    Snippet s;
    s.w = (maxx - minx) + 30.f;
    s.h = (maxy - miny) + 30.f;
    for (auto const* o : list) {
        Obj c;
        for (auto const& [k, v] : o->p)
            if (isVisualKey(k)) c.p[k] = v;
        if (c.p.count(131) || c.p.count(132)) s.mirrorable = false;  // skewed objects
        c.setf(2, o->x() - ox);
        c.setf(3, o->y() - oy);
        s.objs.push_back(std::move(c));
    }
    return s;
}

inline int dsuFind(std::vector<int>& p, int i) {
    while (p[i] != i) {
        p[i] = p[p[i]];
        i = p[i];
    }
    return i;
}

}  // namespace detail

// Groups nearby decoration objects into reusable clusters. Objects chain
// together when they are within `link` units of each other, so natural clusters
// (a bush, a chain of lanterns, a pillar) stay in one piece. Oversized
// clusters are split on a fixed grid.
inline std::vector<Snippet> buildSnippets(
    std::vector<Obj> const& src, std::function<bool(int)> const& isDecoId, SnippetOpts const& opt = {}
) {
    std::vector<Obj const*> items;
    for (auto const& o : src) {
        int id = o.id();
        if (id <= 0 || isTriggerId(id) || hasTriggerKeys(o) || !isDecoId(id)) continue;
        items.push_back(&o);
    }

    // union-find over a spatial hash (std::map => deterministic everywhere)
    std::vector<int> parent(items.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    // order of the hash is irrelevant: union-find roots are always the lowest index
    std::unordered_map<int64_t, std::vector<int>> hash;
    auto hkey = [](int cx, int cy) { return (static_cast<int64_t>(cx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(cy)); };
    auto cellOf = [&](float v) { return static_cast<int>(std::floor(v / opt.link)); };
    for (size_t i = 0; i < items.size(); ++i) hash[hkey(cellOf(items[i]->x()), cellOf(items[i]->y()))].push_back(static_cast<int>(i));

    for (size_t i = 0; i < items.size(); ++i) {
        int cx = cellOf(items[i]->x()), cy = cellOf(items[i]->y());
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                auto it = hash.find(hkey(cx + dx, cy + dy));
                if (it == hash.end()) continue;
                for (int j : it->second) {
                    if (j <= static_cast<int>(i)) continue;
                    if (std::abs(items[i]->x() - items[j]->x()) <= opt.link &&
                        std::abs(items[i]->y() - items[j]->y()) <= opt.link) {
                        int a = detail::dsuFind(parent, static_cast<int>(i)), b = detail::dsuFind(parent, j);
                        if (a != b) parent[std::max(a, b)] = std::min(a, b);
                    }
                }
            }
    }

    std::map<int, std::vector<Obj const*>> groups;
    for (size_t i = 0; i < items.size(); ++i) groups[detail::dsuFind(parent, static_cast<int>(i))].push_back(items[i]);

    std::vector<Snippet> out;
    for (auto const& [_, list] : groups) {
        if (list.size() < opt.minObjs) continue;

        float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
        for (auto const* o : list) {
            minx = std::min(minx, o->x());
            maxx = std::max(maxx, o->x());
            miny = std::min(miny, o->y());
            maxy = std::max(maxy, o->y());
        }
        bool fits = list.size() <= opt.maxObjs && (maxx - minx) <= opt.maxSpan && (maxy - miny) <= opt.maxSpan;
        if (fits) {
            out.push_back(detail::makeSnippet(list));
            continue;
        }
        // oversized: split on a fixed grid
        std::map<std::pair<int, int>, std::vector<Obj const*>> pieces;
        for (auto const* o : list)
            pieces[{static_cast<int>(std::floor(o->x() / opt.cell)), static_cast<int>(std::floor(o->y() / opt.cell))}].push_back(o);
        for (auto const& [__, piece] : pieces)
            if (piece.size() >= opt.minObjs && piece.size() <= opt.maxObjs) out.push_back(detail::makeSnippet(piece));
    }
    return out;
}

// ------------------------------------------------------------ decorating ----
struct Obstacle {
    Rect r;
    bool solid = false;  // true: collidable block (decoration may sit on it)
                         // false: hazard/portal/pad/orb/slope (kept clear)
};

struct Params {
    uint32_t seed = 1;
    float density = 0.5f;      // 0..1
    float clearance = 15.f;    // free space kept around non-solid gameplay objects
    float spacing = 15.f;      // minimum gap between placed clusters
    size_t maxObjects = 2000;  // hard cap on inserted objects
    int mode = 2;              // 0 = surface, 1 = scatter, 2 = both
    float groundY = std::numeric_limits<float>::quiet_NaN();  // NaN = ignore ground
    bool requireSupport = true;  // surface clusters must rest on something
    float scatterRange = 240.f;  // scatter clusters must be this close to gameplay
    bool mirror = true;
    bool recolor = false;
    int mainChannel = 1004, detailChannel = 1004;
    int zLayer = kNoZOverride;
    bool highDetail = true;
};

struct Result {
    std::string objects;  // ready for LevelEditorLayer::createObjectsFromString
    size_t snippets = 0;
    size_t objectCount = 0;
};

// Applies position / mirror / recolor / z-layer to one library object and
// appends it to `out` in level-string form.
inline void emitObject(std::string& out, Obj o, float ax, float ay, bool mirror, Params const& P) {
    float rx = o.getf(2), ry = o.getf(3);
    if (mirror) {
        rx = -rx;
        auto it = o.p.find(4);
        if (it != o.p.end() && it->second == "1") o.p.erase(4);
        else o.p[4] = "1";
        if (o.p.count(6)) o.setf(6, -o.getf(6));  // mirrored rotation
    }
    o.setf(2, ax + rx);
    o.setf(3, ay + ry);
    if (P.recolor) {
        o.seti(21, P.mainChannel);
        if (o.p.count(22)) o.seti(22, P.detailChannel);
    }
    if (P.zLayer != kNoZOverride) o.seti(24, P.zLayer);
    if (P.highDetail) o.seti(103, 1);

    bool first = true;
    for (auto const& [k, v] : o.p) {
        if (!first) out += ',';
        first = false;
        out += std::to_string(k);
        out += ',';
        out += v;
    }
    out += ';';
}

inline Result decorate(std::vector<Snippet> const& snips, std::vector<Obstacle> const& obs, Params const& P) {
    Result res;
    bool hasGround = !std::isnan(P.groundY);
    if (snips.empty() || obs.empty() || P.density <= 0.f) return res;

    std::mt19937 rng(P.seed);
    auto rnd = [&]() { return static_cast<float>(rng() >> 8) * (1.0f / 16777216.0f); };  // [0,1)
    auto rndIdx = [&](size_t n) { return std::min(n - 1, static_cast<size_t>(rnd() * static_cast<float>(n))); };

    // ---- spatial indices
    Grid rawSolids, blockers, nearAll, placed;
    float xMin = 1e30f, xMax = -1e30f, yMin = 1e30f, yMax = -1e30f;
    for (auto const& o : obs) {
        xMin = std::min(xMin, o.r.x0);
        xMax = std::max(xMax, o.r.x1);
        yMin = std::min(yMin, o.r.y0);
        yMax = std::max(yMax, o.r.y1);
        nearAll.add(o.r);
        if (o.solid) {
            rawSolids.add(o.r);
            blockers.add(expand(o.r, -1.f));  // sitting exactly on top is allowed
        } else {
            blockers.add(expand(o.r, P.clearance));
        }
    }

    auto blocked = [&](Rect const& fp) { return blockers.hits(fp) || (hasGround && fp.y0 < P.groundY - 0.5f); };
    auto supportedAt = [&](float px, float py) {
        if (hasGround && py <= P.groundY + 1.f) return true;
        return rawSolids.hits({px - 0.5f, py - 1.5f, px + 0.5f, py - 0.5f});
    };

    // ---- anchors
    struct Anchor {
        float x, y;
        bool scatter;
    };
    std::vector<Anchor> anchors;
    bool wantSurface = P.mode == 0 || P.mode == 2;
    bool wantScatter = P.mode == 1 || P.mode == 2;

    if (wantSurface) {
        for (auto const& o : obs) {
            if (!o.solid) continue;
            float cx = (o.r.x0 + o.r.x1) / 2.f;
            Rect above{cx - 14.f, o.r.y1 + 1.f, cx + 14.f, o.r.y1 + 29.f};
            if (!rawSolids.hits(above)) anchors.push_back({cx, o.r.y1, false});
        }
        if (hasGround)
            for (float x = xMin; x <= xMax; x += 30.f) anchors.push_back({x, P.groundY, false});
    }
    if (wantScatter && xMax > xMin) {
        float y0 = hasGround ? P.groundY : yMin - 30.f;
        float y1 = yMax + 180.f;
        size_t n = static_cast<size_t>(P.density * (xMax - xMin) / 30.f * 0.5f);
        for (size_t i = 0; i < n; ++i)
            anchors.push_back({xMin + rnd() * (xMax - xMin), y0 + rnd() * std::max(1.f, y1 - y0), true});
    }

    // deterministic Fisher-Yates
    for (size_t i = anchors.size(); i > 1; --i) std::swap(anchors[i - 1], anchors[rndIdx(i)]);

    // ---- placement
    float gap = P.spacing + (1.f - P.density) * 300.f;
    float roll = std::max(0.05f, P.density);

    for (auto const& a : anchors) {
        if (res.objectCount >= P.maxObjects) break;
        if (!a.scatter && rnd() >= roll) continue;

        for (int attempt = 0; attempt < 8; ++attempt) {
            auto const& sn = snips[rndIdx(snips.size())];
            if (res.objectCount + sn.objs.size() > P.maxObjects) continue;

            Rect fp{a.x - sn.w / 2.f, a.y, a.x + sn.w / 2.f, a.y + sn.h};
            if (blocked(fp)) continue;
            if (placed.hits(expand(fp, gap))) continue;
            if (a.scatter) {
                if (!nearAll.hits(expand(fp, P.scatterRange))) continue;
            } else if (P.requireSupport) {
                if (!supportedAt(fp.x0 + 8.f, a.y) || !supportedAt(fp.x1 - 8.f, a.y)) continue;
            }

            placed.add(fp);
            bool mirror = P.mirror && sn.mirrorable && rnd() < 0.5f;
            for (auto const& o : sn.objs) emitObject(res.objects, o, a.x, a.y, mirror, P);
            res.objectCount += sn.objs.size();
            res.snippets += 1;
            break;
        }
    }
    return res;
}

}  // namespace autodeco
