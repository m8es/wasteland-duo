// The touch controls' view of Fallout 2.
#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "combat.h"
#include "combat_defs.h"
#include "critter.h"
#include "game.h"
#include "game_dialog.h"
#include "game_mouse.h"
#include "input.h"
#include "interface.h"
#include "inventory.h"
#include "item.h"
#include "map.h"
#include "mouse.h"
#include "object.h"
#include "proto.h"
#include "proto_instance.h"
#include "scheduler.h"
#include "svga.h"
#include "window_manager.h"

#include "pad.h"
#include "pad_host.h"

namespace fallout {
bool padSaveToSlot(int slot);
bool padMainMenuUp();
bool padDialogText(std::string* reply, std::vector<std::string>* options, int* replyWindow, int* optionWindow);
int padWindowCount();
Window* padWindowAt(int index);
bool padMouseEnabled();
static bool in(GameMode::Flags f) { return GameMode::isInGameMode(f); }
static bool padBagOpen() { return in(GameMode::kInventory) || in(GameMode::kLoot) || in(GameMode::kBarter) || in(GameMode::kUseOn); }
static bool padTalking() { return in(GameMode::kDialog) || in(GameMode::kBarter); }
}

#define PAD_LEFT(r) (r).left
#define PAD_TOP(r) (r).top
#define PAD_RIGHT(r) (r).right
#define PAD_BOTTOM(r) (r).bottom
#define PAD_DOWN(b) (b)->leftMouseDownEventCode
#define PAD_ISO gIsoWindow
#define PAD_BAR gInterfaceBarWindow
#define PAD_FINDWINDOW windowGetWindow
#define PAD_SCROLL mapScroll
#define PAD_POINT _mouse_set_position

namespace fallout {
// The weapon in the bar was tapped: the game shows its crosshair.
static bool weaponReady() { return gameMouseGetMode() == GAME_MOUSE_MODE_CROSSHAIR; }
}

#include "pad_shared.h"

namespace fallout {

namespace {

    ObjectType typeOf(Object* o) { return FrmId(o).objectType(); }

    bool alive(Object* o) { return typeOf(o) == OBJ_TYPE_CRITTER && !critterIsDead(o); }

    bool fighting(Object* o)
    {
        return alive(o) && o != gDude && o->data.critter.combat.team != gDude->data.critter.combat.team
            && ((o->data.critter.combat.maneuver & CRITTER_MANEUVER_ENGAGING) != 0 || o->data.critter.combat.whoHitMe == gDude);
    }

    bool isDoor(Object* o) { return typeOf(o) == OBJ_TYPE_SCENERY && _obj_action_can_use(o); }

    bool useful(Object* o)
    {
        if (o == nullptr || o == gDude) return false;
        switch (typeOf(o)) {
        case OBJ_TYPE_ITEM:
            return true;
        case OBJ_TYPE_CRITTER:
            return !alive(o) || !isInCombat();
        case OBJ_TYPE_SCENERY:
            return isDoor(o);
        default:
            return false;
        }
    }

    bool special() { return gameMouseGetMode() >= GAME_MOUSE_MODE_USE_CROSSHAIR; }

} // namespace

PadScene padHostScene()
{
    if (in(GameMode::kWorldmap)) {
        Window* cover = coveringWindow();
        return cover == nullptr || cover->height >= 440 ? kSceneWorld : kSceneScreen;
    }
    const GameMode::Flags screens = static_cast<GameMode::Flags>(~static_cast<unsigned int>(GameMode::kCombat | GameMode::kPlayerTurn | GameMode::kHero | GameMode::kSpecial));
    if (!isoShown() || coveringWindow() != nullptr || (GameMode::getCurrentGameMode() & screens) != 0) return kSceneScreen;
    if (isInCombat()) {
        return (gCombatState & COMBAT_STATE_PLAYER_TURN) != 0 && padMouseEnabled() ? kSceneTurn : kSceneWait;
    }
    return padMouseEnabled() && !gameUiIsDisabled() ? kSceneMap : kSceneWait;
}

bool padHostSpecialPointer() { return special(); }

void padHostCancelPointer()
{
    gameMouseSetCursor(MOUSE_CURSOR_NONE);
    gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
}

bool padHostAim(int x, int y, bool hold, int* outX, int* outY)
{
    auto any = [] { return gameMouseGetObjectUnderCursor(OBJ_TYPE_INVALID, true, gElevation); };
    if (special()) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return o != nullptr && typeOf(o) != OBJ_TYPE_WALL && typeOf(o) != OBJ_TYPE_MISC; }, outX, outY)) {
            padHostCancelPointer();
            return false;
        }
        return true;
    }
    if (!hold && weaponReady()) armed = true;
    if (hold) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return useful(o) || o == gDude; }, outX, outY)
            && !searchAround(x, y, 0, [&] { return any() != nullptr; }, outX, outY)) {
            return false;
        }
        gameMouseSetMode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    auto foe = [] { Object* o = gameMouseGetObjectUnderCursor(OBJ_TYPE_CRITTER, false, gElevation); return o != nullptr && alive(o) && (armed || (isInCombat() && fighting(o))); };
    if (armed || isInCombat()) {
        if (searchAround(x, y, 16, foe, outX, outY)) {
            armed = false;
            gameMouseSetMode(GAME_MOUSE_MODE_CROSSHAIR);
            return true;
        }
        // Nobody there: no attack after all.
        if (armed) {
            armed = false;
            padHostCancelPointer();
            return false;
        }
    }
    PAD_POINT(x, y);
    Object* at = any();
    if (at == gDude) return false;
    if (useful(at)) {
        *outX = x;
        *outY = y;
        gameMouseSetMode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    if (searchAround(x, y, 12, [&] { Object* o = any(); return useful(o) && typeOf(o) != OBJ_TYPE_SCENERY; }, outX, outY)) {
        gameMouseSetMode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    *outX = x;
    *outY = y;
    gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
    return true;
}

void padHostAimDone()
{
    GameMouseMode mode = gameMouseGetMode();
    if (mode == GAME_MOUSE_MODE_ARROW || mode == GAME_MOUSE_MODE_CROSSHAIR) {
        gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
    }
}

int padHostHero(int* x, int* y)
{
    if (gDude == nullptr) return -1;
    Rect r;
    objectGetRect(gDude, &r);
    *x = (PAD_LEFT(r) + PAD_RIGHT(r)) / 2;
    *y = (PAD_TOP(r) + PAD_BOTTOM(r)) / 2;
    return gDude->tile;
}

void padHostTags(std::vector<PadTag>* tags, bool all)
{
    for (Object* o = objectFindFirstAtElevation(gElevation); o != nullptr; o = objectFindNextAtElevation()) {
        if (o == gDude || (o->flags & OBJECT_HIDDEN) != 0) continue;
        int color = 0;
        std::string text;
        if (isInCombat()) {
            if (!fighting(o) && !(armed && alive(o))) continue;
            int chance = 0;
            bool can = _combat_to_hit(o, &chance);
            color = 2;
            char buffer[32];
            if (can) snprintf(buffer, sizeof(buffer), "%d%%", chance);
            text = can ? buffer : "OUT OF REACH";
        } else {
            if (!all) continue;
            ObjectType type = typeOf(o);
            if (type != OBJ_TYPE_ITEM && type != OBJ_TYPE_CRITTER && !isDoor(o)) continue;
            char* name = objectGetName(o);
            if (name == nullptr || *name == '\0') continue;
            text = name;
            color = alive(o) ? 1 : 0;
        }
        Rect r;
        objectGetRect(o, &r);
        if (r.right < 0 || r.bottom < 0 || r.left > screenGetWidth() || r.top > screenGetHeight() - kBarHeight) continue;
        tags->push_back({ (r.left + r.right) / 2, r.top, text, color });
    }
}

std::string padHostAttackName()
{
    HitMode hitMode;
    bool aiming;
    if (interfaceGetCurrentHitMode(&hitMode, &aiming) == -1) return "";
    Object* weapon = nullptr;
    interfaceGetActiveItem(&weapon);
    if (weapon != nullptr && itemGetType(weapon) != ITEM_TYPE_WEAPON) return "";
    std::string name = weapon != nullptr ? itemGetName(weapon) : hitMode == HIT_MODE_KICK || hitMode >= FIRST_ADVANCED_KICK_HIT_MODE ? "Kick" : "Punch";
    char cost[48];
    snprintf(cost, sizeof(cost), "%s: costs %d AP, you have %d", aiming ? ", aimed" : "", itemGetActionPointCost(gDude, hitMode, aiming), gDude->data.critter.combat.ap);
    return name + cost;
}

bool padHostSave(int slot) { return padSaveToSlot(slot); }

bool padHostMainMenu() { return padMainMenuUp(); }

void padHostPump()
{
    inputGetInput();
    scheduler.finishUpdate();
}

} // namespace fallout
