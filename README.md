# Auto Decorator (Geode mod, Geometry Dash 2.2091)

Adds **Auto Decorate** and **Undo Deco** buttons to the editor pause menu. Harvests decoration clusters from your other levels and places them in the level you're editing.

## Getting the `.geode` file

A `.geode` is a zip containing `mod.json` plus a *compiled* Windows DLL, so it has to be built with the Geode SDK. Two ways:

### A) GitHub Actions (no setup on your machine)
1. `mod.json` is already set to Retroland LLC (`retroland.auto-decorator`).
2. Create a GitHub repo, push this folder.
3. Open the **Actions** tab -> the *Build .geode* run -> download the **Build Output** artifact. Inside is `retroland.auto-decorator.geode`.

The workflow first runs the engine's unit tests, then builds for Windows.

### B) Locally
1. Install the [Geode CLI](https://docs.geode-sdk.org/getting-started/geode-cli) and run `geode sdk install` and `geode sdk install-binaries` (Geode **v6**).
2. In this folder: `geode build`. The `.geode` appears in `build/`.

## Installing on the laptops
- GD must be **2.2091** with **Geode 6.0.0 or newer** installed.
- Copy the `.geode` into `Geometry Dash/geode/mods/` and restart GD (or use Geode's mod manager -> install from file).

## Using it
1. Open the level you want to decorate in the editor.
2. Open the pause menu -> **Auto Decorate** (bottom-right; position is set in `main.cpp`).
3. Tune **Mods -> Auto Decorator -> Settings** (density, mode, seed, colour channels, ...). 
4. **Undo Deco** removes the last run (current editor session only).

Tips for mini laptops: keep *Max Objects Added* modest (500-2000) and leave *Mark As High Detail* on.

## How it works
1. **Library**: reads the level strings of your created/saved levels, asks the game which object IDs are decoration, and groups nearby decoration objects into clusters. Triggers are filtered three ways (object type, known IDs, trigger-only properties), and only visual properties are kept, so groups/targets are never copied.
2. **Anchors**: top surfaces of blocks, the ground line, and (scatter mode) random points near gameplay.
3. **Placement**: a cluster is placed only if it doesn't overlap blocks, keeps clearance from hazards, doesn't overlap earlier clusters, and (on surfaces) is supported underneath. Seeded RNG -> repeatable.

## If the build fails
`src/core.hpp` is plain C++ and is tested (`g++ -std=c++20 -Isrc tests/test_core.cpp`). Only `src/main.cpp` talks to Geometry Dash/Geode. Every call that might need adjusting against your exact Geode 6 SDK is tagged `[API]` in that file - fix those first:

| Call | Used for |
|---|---|
| `LocalLevelManager::m_localLevels`, `GameLevelManager::getSavedLevels` | finding source levels |
| `ZipUtils::decompressString` | decoding level strings |
| `GameObject::createWithKey`, `m_objectType` | detecting decoration |
| `GJBaseGameLayer::m_objects`, `boundingBox()` | reading the level being edited |
| `LevelEditorLayer::createObjectsFromString(str, bool, bool)` | inserting objects |
| `LevelEditorLayer::removeObject` | Undo Deco |
| `CCMenu::setHandlerPriority` | making the button clickable |

Geode 6 migration notes: https://docs.geode-sdk.org/tutorials/migrate-v6

## Credit & permission
Only harvest from levels you made or have permission to reuse. Decoration in downloaded levels belongs to their creators.
