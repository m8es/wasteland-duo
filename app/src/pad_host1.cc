// The touch controls' view of Fallout 1.
#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "game/combat.h"
#include "game/combat_defs.h"
#include "game/critter.h"
#include "game/game.h"
#include "game/gdialog.h"
#include "game/gmouse.h"
#include "game/intface.h"
#include "game/inventry.h"
#include "game/item.h"
#include "game/map.h"
#include "game/object.h"
#include "game/protinst.h"
#include "game/proto.h"
#include "game/worldmap.h"
#include "plib/gnw/button.h"
#include "plib/gnw/gnw.h"
#include "plib/gnw/input.h"
#include "plib/gnw/mouse.h"
#include "plib/gnw/svga.h"

#include "pad.h"
#include "pad_host.h"

namespace fallout {
bool padSaveToSlot(int slot);
bool padMainMenuUp();
bool padDialogText(std::string* reply, std::vector<std::string>* options, int* replyWindow, int* optionWindow);
int padWindowCount();
Window* padWindowAt(int index);
bool padInventoryOpen();
static bool padBagOpen() { return padInventoryOpen(); }
static bool padTalking() { return dialog_active(); }
}

#define PAD_LEFT(r) (r).ulx
#define PAD_TOP(r) (r).uly
#define PAD_RIGHT(r) (r).lrx
#define PAD_BOTTOM(r) (r).lry
#define PAD_DOWN(b) (b)->lefMouseDownEventCode
#define PAD_ISO display_win
#define PAD_BAR interfaceWindow
#define PAD_FINDWINDOW GNW_find
#define PAD_SCROLL map_scroll
#define PAD_POINT mouse_set_position

namespace fallout {
// The weapon in the bar was tapped: the game shows its crosshair.
static bool weaponReady() { return gmouse_3d_get_mode() == GAME_MOUSE_MODE_CROSSHAIR; }
}

#include "pad_shared.h"

namespace fallout {

namespace {

    bool alive(Object* o) { return FID_TYPE(o->fid) == OBJ_TYPE_CRITTER && !critter_is_dead(o); }

    bool fighting(Object* o)
    {
        return alive(o) && o != obj_dude && o->data.critter.combat.team != obj_dude->data.critter.combat.team
            && ((o->data.critter.combat.maneuver & CRITTER_MANEUVER_ENGAGING) != 0 || o->data.critter.combat.whoHitMe == obj_dude);
    }

    bool shown(Object* o) { return (o->flags & OBJECT_HIDDEN) == 0; }

    bool isDoor(Object* o)
    {
        return FID_TYPE(o->fid) == OBJ_TYPE_SCENERY && proto_action_can_use(o->pid);
    }

    // Something a plain tap can act on.
    bool useful(Object* o)
    {
        if (o == nullptr || o == obj_dude) return false;
        switch (FID_TYPE(o->fid)) {
        case OBJ_TYPE_ITEM:
            return true;
        case OBJ_TYPE_CRITTER:
            return !alive(o) || !isInCombat();
        case OBJ_TYPE_SCENERY:
            return isDoor(o);
        }
        return false;
    }

    bool special()
    {
        return gmouse_3d_get_mode() >= GAME_MOUSE_MODE_USE_CROSSHAIR;
    }

} // namespace

PadScene padHostScene()
{
    if (world_win > 0) {
        Window* cover = coveringWindow();
        if (cover == nullptr || cover->id == world_win) return kSceneWorld;
        return kSceneScreen;
    }
    if (!isoShown() || coveringWindow() != nullptr || dialog_active()) return kSceneScreen;
    if (isInCombat()) {
        return (combat_state & COMBAT_STATE_0x02) != 0 && gmouse_is_enabled() ? kSceneTurn : kSceneWait;
    }
    return gmouse_is_enabled() && !game_ui_is_disabled() ? kSceneMap : kSceneWait;
}

bool padHostSpecialPointer() { return special(); }

void padHostCancelPointer()
{
    gmouse_set_cursor(MOUSE_CURSOR_NONE);
    gmouse_3d_set_mode(GAME_MOUSE_MODE_MOVE);
}

bool padHostAim(int x, int y, bool hold, int* outX, int* outY)
{
    auto any = [] { return object_under_mouse(-1, true, map_elevation); };
    if (special()) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return o != nullptr && FID_TYPE(o->fid) != OBJ_TYPE_WALL && FID_TYPE(o->fid) != OBJ_TYPE_MISC; }, outX, outY)) {
            padHostCancelPointer();
            return false;
        }
        return true;
    }
    if (!hold && weaponReady()) armed = true;
    if (hold) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return useful(o) || o == obj_dude; }, outX, outY)
            && !searchAround(x, y, 0, [&] { return any() != nullptr; }, outX, outY)) {
            return false;
        }
        gmouse_3d_set_mode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    auto foe = [] { Object* o = object_under_mouse(OBJ_TYPE_CRITTER, false, map_elevation); return o != nullptr && alive(o) && (armed || (isInCombat() && fighting(o))); };
    if (armed || isInCombat()) {
        if (searchAround(x, y, 16, foe, outX, outY)) {
            armed = false;
            gmouse_3d_set_mode(GAME_MOUSE_MODE_CROSSHAIR);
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
    if (at == obj_dude) return false;
    if (useful(at)) {
        *outX = x;
        *outY = y;
        gmouse_3d_set_mode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    if (searchAround(x, y, 12, [&] { Object* o = any(); return useful(o) && FID_TYPE(o->fid) != OBJ_TYPE_SCENERY; }, outX, outY)) {
        gmouse_3d_set_mode(GAME_MOUSE_MODE_ARROW);
        return true;
    }
    *outX = x;
    *outY = y;
    gmouse_3d_set_mode(GAME_MOUSE_MODE_MOVE);
    return true;
}

void padHostAimDone()
{
    int mode = gmouse_3d_get_mode();
    if (mode == GAME_MOUSE_MODE_ARROW || mode == GAME_MOUSE_MODE_CROSSHAIR) {
        gmouse_3d_set_mode(GAME_MOUSE_MODE_MOVE);
    }
}

int padHostHero(int* x, int* y)
{
    if (obj_dude == nullptr) return -1;
    Rect r;
    obj_bound(obj_dude, &r);
    *x = (PAD_LEFT(r) + PAD_RIGHT(r)) / 2;
    *y = (PAD_TOP(r) + PAD_BOTTOM(r)) / 2;
    return obj_dude->tile;
}

void padHostTags(std::vector<PadTag>* tags, bool all)
{
    for (Object* o = obj_find_first_at(map_elevation); o != nullptr; o = obj_find_next_at()) {
        if (o == obj_dude || !shown(o)) continue;
        int color = 0;
        std::string text;
        if (isInCombat()) {
            if (!fighting(o) && !(armed && alive(o))) continue;
            int chance = 0;
            bool can = combat_to_hit(o, &chance);
            color = 2;
            char buffer[32];
            if (can) snprintf(buffer, sizeof(buffer), "%d%%", chance);
            text = can ? buffer : "OUT OF REACH";
        } else {
            if (!all) continue;
            int type = FID_TYPE(o->fid);
            if (type != OBJ_TYPE_ITEM && type != OBJ_TYPE_CRITTER && !isDoor(o)) continue;
            char* name = object_name(o);
            if (name == nullptr || *name == '\0') continue;
            text = name;
            color = alive(o) ? 1 : 0;
        }
        Rect r;
        obj_bound(o, &r);
        if (r.lrx < 0 || r.lry < 0 || r.ulx > screenGetWidth() || r.uly > screenGetHeight() - kBarHeight) continue;
        tags->push_back({ (r.ulx + r.lrx) / 2, r.uly, text, color });
    }
}

std::string padHostAttackName()
{
    int hitMode;
    bool aiming;
    if (intface_get_attack(&hitMode, &aiming) == -1) return "";
    Object* weapon = nullptr;
    intface_get_current_item(&weapon);
    if (weapon != nullptr && item_get_type(weapon) != ITEM_TYPE_WEAPON) return "";
    std::string name = weapon != nullptr ? item_name(weapon) : hitMode == HIT_MODE_KICK || hitMode >= FIRST_ADVANCED_KICK_HIT_MODE ? "Kick" : "Punch";
    char cost[48];
    snprintf(cost, sizeof(cost), "%s: costs %d AP, you have %d", aiming ? ", aimed" : "", item_mp_cost(obj_dude, hitMode, aiming), obj_dude->data.critter.combat.ap);
    return name + cost;
}

bool padHostSave(int slot) { return padSaveToSlot(slot); }

bool padHostMainMenu() { return padMainMenuUp(); }

void padHostPump()
{
    sharedFpsLimiter.mark();
    get_input();
    renderPresent();
    sharedFpsLimiter.throttle();
}

} // namespace fallout
