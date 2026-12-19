// ============================================================================
//  Auto Decorator  -  Geode mod for Geometry Dash 2.2091 (Geode 6)
//
//  Adds two buttons to the editor pause menu:
//    * "Auto Decorate"  - harvests decoration clusters from your other levels
//                         and places them in the level you are editing.
//    * "Undo Deco"      - removes what the last run added (this editor session).
//
//  All placement logic lives in core.hpp (unit-tested, no GD dependency).
//  This file is only glue, and every call into Geometry Dash that is likely
//  to need a tweak if a Geode/GD signature differs is marked  [API].
// ============================================================================
#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>

#include <algorithm>
#include <cctype>
#include <random>
#include <unordered_map>

#include "core.hpp"

using namespace geode::prelude;

namespace {

    constexpr size_t kMaxLibrarySnippets = 4000;  // keeps memory/time sane on small laptops

    std::string lower(std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    std::vector<std::string> parseList(std::string const& csv) {
        std::vector<std::string> out;
        std::string cur;
        auto flush = [&] {
            size_t a = cur.find_first_not_of(" \t");
            size_t b = cur.find_last_not_of(" \t");
            if (a != std::string::npos) out.push_back(cur.substr(a, b - a + 1));
            cur.clear();
        };
        for (char c : csv) {
            if (c == ',') flush();
            else cur += c;
        }
        flush();
        return out;
    }

    // ---- reading levels -----------------------------------------------------

    // [API] GJGameLevel::m_levelString, ZipUtils::decompressString(str, isEncrypted, key)
    std::string readLevelString(GJGameLevel* level) {
        std::string raw = level->m_levelString;
        if (raw.empty()) return {};
        if (raw.rfind("H4sI", 0) == 0) {  // gzip + base64 => compressed
            std::string out = ZipUtils::decompressString(raw, false, 11);
            return out;
        }
        return raw;
    }

    bool matchesFilter(GJGameLevel* lvl, std::vector<std::string> const& wanted) {
        if (wanted.empty()) return true;
        std::string name = lower(lvl->m_levelName);
        std::string id = std::to_string(lvl->m_levelID.value());
        for (auto const& w : wanted)
            if (lower(w) == name || (id != "0" && w == id)) return true;
        return false;
    }

    void addLevels(CCArray* arr, GJGameLevel* current, std::vector<GJGameLevel*>& out) {
        if (!arr) return;
        for (auto lvl : CCArrayExt<GJGameLevel*>(arr)) {
            if (!lvl || lvl == current) continue;
            if (std::find(out.begin(), out.end(), lvl) != out.end()) continue;
            out.push_back(lvl);
        }
    }

    // [API] LocalLevelManager::sharedState()->m_localLevels   (levels you created)
    // [API] GameLevelManager::sharedState()->getSavedLevels(favorite, folder)   (saved/downloaded levels)
    std::vector<GJGameLevel*> collectSources(GJGameLevel* current) {
        std::vector<GJGameLevel*> out;
        addLevels(LocalLevelManager::sharedState()->m_localLevels, current, out);
        addLevels(GameLevelManager::sharedState()->getSavedLevels(false, 0), current, out);
        return out;
    }

    // Decides whether an object ID is pure decoration by asking the game itself.
    // [API] GameObject::createWithKey(int), GameObject::m_objectType, GameObjectType::Decoration
    struct DecoClassifier {
        std::unordered_map<int, bool> cache;
        bool operator()(int id) {
            auto it = cache.find(id);
            if (it != cache.end()) return it->second;
            bool deco = false;
            if (auto* obj = GameObject::createWithKey(id)) {
                deco = obj->m_objectType == GameObjectType::Decoration && !typeinfo_cast<EffectGameObject*>(obj);
            }
            cache[id] = deco;
            return deco;
        }
    };

    // ---- reading the level being edited -------------------------------------

    // Everything that is not plain decoration becomes an obstacle.
    // [API] GJBaseGameLayer::m_objects, GameObject::m_objectType, CCNode::boundingBox()
    std::vector<autodeco::Obstacle> gatherObstacles(LevelEditorLayer* lel) {
        std::vector<autodeco::Obstacle> out;
        if (!lel || !lel->m_objects) return out;
        for (auto obj : CCArrayExt<GameObject*>(lel->m_objects)) {
            if (!obj) continue;
            auto type = obj->m_objectType;
            if (type == GameObjectType::Decoration) continue;
            CCRect bb = obj->boundingBox();
            if (bb.size.width <= 0.f || bb.size.height <= 0.f) continue;
            autodeco::Obstacle ob;
            ob.r = {bb.getMinX(), bb.getMinY(), bb.getMaxX(), bb.getMaxY()};
            ob.solid = (type == GameObjectType::Solid);
            out.push_back(ob);
        }
        return out;
    }

    // ---- settings ------------------------------------------------------------

    autodeco::Params readParams() {
        auto* m = Mod::get();
        autodeco::Params P;

        auto mode = m->getSettingValue<std::string>("mode");
        P.mode = mode == "Surface" ? 0 : mode == "Scatter" ? 1 : 2;
        P.density = static_cast<float>(m->getSettingValue<double>("density"));
        P.clearance = static_cast<float>(m->getSettingValue<int64_t>("clearance"));
        P.maxObjects = static_cast<size_t>(m->getSettingValue<int64_t>("max-objects"));
        P.mirror = m->getSettingValue<bool>("mirror");
        P.recolor = m->getSettingValue<bool>("recolor");
        P.mainChannel = static_cast<int>(m->getSettingValue<int64_t>("main-channel"));
        P.detailChannel = static_cast<int>(m->getSettingValue<int64_t>("detail-channel"));
        P.highDetail = m->getSettingValue<bool>("high-detail");

        auto groundY = m->getSettingValue<int64_t>("ground-y");
        if (groundY >= 0) P.groundY = static_cast<float>(groundY);

        auto z = m->getSettingValue<std::string>("z-layer");
        if (z == "B4") P.zLayer = -3;
        else if (z == "B3") P.zLayer = -1;
        else if (z == "B2") P.zLayer = 1;
        else if (z == "B1") P.zLayer = 3;
        else if (z == "T1") P.zLayer = 5;

        auto seed = m->getSettingValue<int64_t>("seed");
        P.seed = seed > 0 ? static_cast<uint32_t>(seed) : std::random_device{}();
        return P;
    }

    // ---- undo bookkeeping (valid for the current editor session only) -------
    WeakRef<LevelEditorLayer> g_lastLayer;
    std::vector<Ref<GameObject>> g_lastCreated;

}  // namespace

class $modify(AutoDecoPauseLayer, EditorPauseLayer) {
    bool init(LevelEditorLayer* editor) {
        if (!EditorPauseLayer::init(editor)) return false;

        auto menu = CCMenu::create();
        menu->setID("auto-decorator-menu"_spr);
        menu->setHandlerPriority(-510);  // [API] keep above the pause layer's own touch handler

        auto decoSpr = ButtonSprite::create("Auto Decorate");
        decoSpr->setScale(0.65f);
        auto decoBtn = CCMenuItemSpriteExtra::create(decoSpr, this, menu_selector(AutoDecoPauseLayer::onAutoDecorate));

        auto undoSpr = ButtonSprite::create("Undo Deco");
        undoSpr->setScale(0.65f);
        auto undoBtn = CCMenuItemSpriteExtra::create(undoSpr, this, menu_selector(AutoDecoPauseLayer::onUndoDecorate));

        menu->addChild(decoBtn);
        menu->addChild(undoBtn);
        menu->alignItemsVerticallyWithPadding(6.f);

        // Position is cosmetic - nudge it if it overlaps something in your layout.
        auto win = CCDirector::get()->getWinSize();
        menu->setPosition({win.width - 75.f, 60.f});
        this->addChild(menu);
        return true;
    }

    void onAutoDecorate(CCObject*) {
        createQuickPopup(
            "Auto Decorator",
            "This adds decoration to your level using your other levels as a library.\n"
            "<cy>Save a copy of your level first</c> - the editor's own Undo may not cover this "
            "(the <cg>Undo Deco</c> button will).",
            "Cancel", "Decorate",
            [this](FLAlertLayer*, bool confirmed) {
                if (confirmed) this->runAutoDecorate();
            }
        );
    }

    void runAutoDecorate() {
        auto* lel = m_editorLayer;
        if (!lel) return;

        // 1) library ---------------------------------------------------------
        auto filter = parseList(Mod::get()->getSettingValue<std::string>("source-levels"));
        auto sources = collectSources(lel->m_level);

        DecoClassifier isDeco;
        std::vector<autodeco::Snippet> library;
        size_t usedLevels = 0;
        for (auto* lvl : sources) {
            if (library.size() >= kMaxLibrarySnippets) break;
            if (!matchesFilter(lvl, filter)) continue;
            auto str = readLevelString(lvl);
            if (str.empty()) continue;
            auto objs = autodeco::parseLevel(str);
            auto snips = autodeco::buildSnippets(objs, [&](int id) { return isDeco(id); });
            if (snips.empty()) continue;
            ++usedLevels;
            for (auto& s : snips) library.push_back(std::move(s));
        }

        if (library.empty()) {
            FLAlertLayer::create(
                "Auto Decorator",
                "No decoration found. Check the <cy>Source Levels</c> setting - the levels need to be "
                "on this device (created, or downloaded and saved) and contain decoration objects.",
                "OK"
            )->show();
            return;
        }

        // 2) the level being edited -----------------------------------------
        auto obstacles = gatherObstacles(lel);
        if (obstacles.empty()) {
            FLAlertLayer::create("Auto Decorator", "Your level has no gameplay objects to decorate around yet.", "OK")->show();
            return;
        }

        // 3) place -----------------------------------------------------------
        auto result = autodeco::decorate(library, obstacles, readParams());
        if (result.objectCount == 0) {
            FLAlertLayer::create(
                "Auto Decorator",
                "Nothing fit. Try a higher <cy>Density</c>, mode <cy>Both</c>, or a lower <cy>Hazard Clearance</c>.",
                "OK"
            )->show();
            return;
        }

        // [API] LevelEditorLayer::createObjectsFromString(gd::string, bool, bool) -> CCArray*
        auto created = lel->createObjectsFromString(result.objects, true, true);

        g_lastLayer = WeakRef<LevelEditorLayer>(lel);
        g_lastCreated.clear();
        if (created)
            for (auto obj : CCArrayExt<GameObject*>(created)) g_lastCreated.push_back(obj);

        Notification::create(
            fmt::format("Added {} objects ({} clusters, {} source levels)", result.objectCount, result.snippets, usedLevels),
            NotificationIcon::Success
        )->show();
    }

    void onUndoDecorate(CCObject*) {
        auto* lel = m_editorLayer;
        if (!lel || g_lastLayer.lock() != lel || g_lastCreated.empty()) {
            Notification::create("Nothing to undo in this editor session", NotificationIcon::Warning)->show();
            return;
        }
        size_t n = g_lastCreated.size();
        // [API] LevelEditorLayer::removeObject(GameObject*, bool)
        for (auto& obj : g_lastCreated) lel->removeObject(obj, true);
        g_lastCreated.clear();
        Notification::create(fmt::format("Removed {} objects", n), NotificationIcon::Success)->show();
    }
};
