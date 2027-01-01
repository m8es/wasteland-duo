// The touch controls' view of Fallout 1.
#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <functional>

#include "game/art.h"
#include "game/gsound.h"
#include "plib/color/color.h"
#include "game/actions.h"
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
#include "game/scripts.h"
#include "game/skill.h"
#include "game/stat.h"
#include "game/tile.h"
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

bool padHostAim(int x, int y, int* outX, int* outY)
{
    auto any = [] { return object_under_mouse(-1, true, map_elevation); };
    if (special()) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return o != nullptr && FID_TYPE(o->fid) != OBJ_TYPE_WALL && FID_TYPE(o->fid) != OBJ_TYPE_MISC; }, outX, outY)) {
            padHostCancelPointer();
            return false;
        }
        return true;
    }
    if (weaponReady()) armed = true;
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
        int beyondX, beyondY;
        padBeyond(&beyondX, &beyondY);
        if (r.lrx < -beyondX || r.lry < -beyondY || r.ulx > screenGetWidth() + beyondX || r.uly > screenGetHeight() - kBarHeight + beyondY) continue;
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

// Holding a finger on the map.
namespace fallout {
int padPanTiles(int dx, int dy);
}

namespace fallout {
namespace hold {
    enum Do { kNothing, kTalk, kLoot, kTake, kUse, kLook, kSkill, kPush, kItem, kAttack, kTurn, kSneak, kWalk, kNames, kOther };
    struct Facts {
        std::string name;
        bool person = false, hero = false, enemy = false, talk = false, loot = false, take = false, container = false, door = false, locked = false, hurt = false, steal = false, trade = false, push = false, skills = false, items = true, sneaking = false;
        const char* use = nullptr;
    };
}
}

namespace fallout {

namespace {

    int skillOf(int skill) { return skill_level(obj_dude, skill); }
    bool hitChance(Object* o, int* chance) { return combat_to_hit(o, chance); }
    Object* objectHere() { return object_under_mouse(-1, true, map_elevation); }
    void pointerAt(int* x, int* y) { mouse_get_position(x, y); }
    void clockStops(bool on) {
        if (on) map_disable_bk_processes();
        else map_enable_bk_processes();
    }

    std::vector<Object*> smallThings(int x, int y, int reach)
    {
        std::vector<Object*> list;
        for (Object* o = obj_find_first_at(map_elevation); o != nullptr; o = obj_find_next_at()) {
            int type = FID_TYPE(o->fid);
            if (!shown(o) || (type != OBJ_TYPE_ITEM && type != OBJ_TYPE_CRITTER)) continue;
            Rect r;
            obj_bound(o, &r);
            if (x >= r.ulx - reach && x <= r.lrx + reach && y >= r.uly - reach && y <= r.lry + reach) list.push_back(o);
        }
        return list;
    }

    hold::Facts factsOf(Object* o)
    {
        hold::Facts f;
        char* name = object_name(o);
        if (name != nullptr) f.name = name;
        int type = FID_TYPE(o->fid);
        Script* script = nullptr;
        f.skills = o->sid != -1 && scr_ptr(o->sid, &script) != -1 && script->procs[SCRIPT_PROC_USE_SKILL_ON] > 0;
        if (type == OBJ_TYPE_CRITTER) {
            f.hero = o == obj_dude;
            f.person = alive(o);
            f.hurt = alive(o) && critter_get_hits(o) < stat_level(o, STAT_MAXIMUM_HIT_POINTS);
            if (f.hero) {
                f.name = critter_name(o);
                f.sneaking = is_pc_flag(PC_FLAG_SNEAKING);
                return f;
            }
            Proto* proto;
            bool closed = proto_ptr(o->pid, &proto) != -1 && (proto->critter.data.flags & CRITTER_NO_STEAL) != 0;
            f.enemy = isInCombat() && fighting(o);
            f.talk = alive(o) && obj_action_can_talk_to(o) && script != nullptr && script->procs[SCRIPT_PROC_TALK] > 0;
            f.loot = !alive(o) && !closed;
            f.steal = alive(o) && !closed;
            if (!alive(o)) f.name += " (dead)";
        } else if (type == OBJ_TYPE_ITEM) {
            f.container = item_get_type(o) == ITEM_TYPE_CONTAINER;
            f.take = !f.container;
            f.items = f.container;
            if (f.container) f.use = "Open";
            f.locked = f.container && obj_is_locked(o);
        } else if (type == OBJ_TYPE_SCENERY) {
            Proto* proto;
            if (proto_action_can_use(o->pid) && proto_ptr(o->pid, &proto) != -1) {
                f.door = proto->scenery.type == SCENERY_TYPE_DOOR;
                f.locked = f.door && obj_is_locked(o);
                switch (proto->scenery.type) {
                case SCENERY_TYPE_DOOR: f.use = obj_is_open(o) ? "Close" : "Open"; break;
                case SCENERY_TYPE_STAIRS: f.use = "Take the stairs"; break;
                case SCENERY_TYPE_ELEVATOR: f.use = "Use the elevator"; break;
                case SCENERY_TYPE_LADDER_UP: f.use = "Climb up"; break;
                case SCENERY_TYPE_LADDER_DOWN: f.use = "Climb down"; break;
                default: f.use = "Use";
                }
            }
        } else {
            f.items = type == OBJ_TYPE_WALL && proto_action_can_use(o->pid);
        }
        return f;
    }

    void doIt(hold::Do what, Object* o, int skill)
    {
        Rect r;
        switch (what) {
        case hold::kTalk: action_talk_to(obj_dude, o); break;
        case hold::kLoot: action_loot_container(obj_dude, o); break;
        case hold::kTake: action_get_an_object(obj_dude, o); break;
        case hold::kUse: action_use_an_object(obj_dude, o); break;
        case hold::kLook: if (obj_examine(obj_dude, o) == -1) obj_look_at(obj_dude, o); break;
        case hold::kSkill: action_use_skill_on(obj_dude, o, skill); break;
        case hold::kItem: use_inventory_on(o); break;
        case hold::kAttack: combat_attack_this(o); break;
        case hold::kSneak: action_skill_use(SKILL_SNEAK); break;
        case hold::kTurn: if (obj_inc_rotation(o, &r) == 0) tile_refresh_rect(&r, o->elevation); break;
        default: break;
        }
    }

} // namespace

int padHostPan(int dx, int dy)
{
    gmouse_3d_off();
    return padPanTiles(dx, dy);
}

void padMapSize(int* width, int* height);
void padWide(unsigned char* out, int width, int height, int left, int top);
bool padBorrow(int dx, int dy);
bool padBorrowed(int* dx, int* dy);
void padGiveBack();

bool padHostMapShown() { return isoShown(); }
void padHostMapSize(int* width, int* height) { padMapSize(width, height); }
bool padHostBorrow(int dx, int dy) { return padBorrow(dx, dy); }
bool padHostBorrowed(int* dx, int* dy) { return padBorrowed(dx, dy); }
void padHostGiveBack() { padGiveBack(); }

void padHostWide(int width, int height, int left, int top, std::vector<unsigned int>* pixels)
{
    static std::vector<unsigned char> wide;
    size_t size = static_cast<size_t>(width) * height;
    wide.resize(size);
    pixels->resize(size);
    padWide(wide.data(), width, height, left, top);
    unsigned int colors[256];
    const SDL_Color* c = gSdlSurface->format->palette->colors;
    for (int i = 0; i < 256; i++) colors[i] = 0xFF000000u | c[i].r << 16 | c[i].g << 8 | c[i].b;
    for (size_t i = 0; i < size; i++) (*pixels)[i] = colors[wide[i]];
}

void padHostOverMap(std::vector<SDL_Rect>* windows)
{
    for (int i = 1; i < padWindowCount(); i++) {
        Window* w = padWindowAt(i);
        if (w->id == PAD_ISO || (w->flags & WINDOW_HIDDEN) != 0) continue;
        windows->push_back({ PAD_LEFT(w->rect), PAD_TOP(w->rect), PAD_RIGHT(w->rect) - PAD_LEFT(w->rect) + 1, PAD_BOTTOM(w->rect) - PAD_TOP(w->rect) + 1 });
    }
}

void padHostWalkMode() { gmouse_3d_set_mode(GAME_MOUSE_MODE_MOVE); }

} // namespace fallout

#define PAD_HERO obj_dude
#define PAD_QUIT (game_user_wants_to_quit != 0)

namespace fallout {

namespace {

    std::string pounds(int each, int count)
    {
        return each == 0 ? std::string("no weight") : std::to_string(each * count) + (each * count == 1 ? " lb" : " lbs");
    }

    bool typeIs(Object* o, int type) { return FID_TYPE(o->fid) == type; }
    std::string thingName(Object* o)
    {
        char* name = object_name(o);
        return name != nullptr ? name : "";
    }
    bool isSecret(Object*) { return false; }
    int weightOf(Object* o) { return item_weight(o); }
    int countOf(Object* owner, Object* o)
    {
        Inventory* bag = &(owner->data.inventory);
        for (int i = 0; i < bag->length; i++) {
            if (bag->items[i].item == o) return bag->items[i].quantity;
        }
        return 0;
    }
    int heroWeight() { return item_total_weight(obj_dude); }
    int heroLimit() { return stat_level(obj_dude, STAT_CARRY_WEIGHT); }
    void playSound(const char* name)
    {
        char file[16];
        snprintf(file, sizeof(file), "%s", name);
        gsound_play_sfx_file(file);
    }

    std::vector<Object*> allBodies()
    {
        std::vector<Object*> list;
        for (Object* o = obj_find_first_at(map_elevation); o != nullptr; o = obj_find_next_at()) {
            if (!shown(o) || FID_TYPE(o->fid) != OBJ_TYPE_CRITTER || o == obj_dude || alive(o) || o->data.inventory.length == 0) continue;
            Proto* proto;
            if (proto_ptr(o->pid, &proto) != -1 && (proto->critter.data.flags & CRITTER_NO_STEAL) != 0) continue;
            list.push_back(o);
        }
        return list;
    }

    int farFrom(Object* o) { return obj_dist(obj_dude, o); }

    bool canReach(Object* o)
    {
        int far = obj_dist(obj_dude, o);
        return far <= 14 && (far <= 1 || make_path(obj_dude, obj_dude->tile, o->tile, nullptr, 0) > 0);
    }

    bool mayTouch(Object* o)
    {
        int sid = -1;
        if (obj_sid(o, &sid) == -1) return true;
        scr_set_objs(sid, obj_dude, nullptr);
        exec_script_proc(sid, SCRIPT_PROC_PICKUP);
        Script* script;
        return scr_ptr(sid, &script) == -1 || !script->scriptOverrides;
    }

    bool isWeapon(Object* o) { return item_get_type(o) == ITEM_TYPE_WEAPON; }
    bool isArmor(Object* o) { return item_get_type(o) == ITEM_TYPE_ARMOR; }
    bool isBox(Object* o) { return item_get_type(o) == ITEM_TYPE_CONTAINER; }
    bool isMoney(Object* o) { return o->pid == PROTO_ID_MONEY; }
    bool isGun(Object* o) { return isWeapon(o) && item_w_max_ammo(o) > 0; }
    bool isGunFull(Object* o) { return item_w_curr_ammo(o) >= item_w_max_ammo(o); }
    bool fitsGun(Object* gun, Object* o) { return item_get_type(o) == ITEM_TYPE_AMMO && item_w_can_reload(gun, o); }
    bool sameAmmo(Object* gun, Object* o) { return item_w_ammo_pid(gun) == o->pid; }
    bool canUnload(Object* o) { return item_w_can_unload(o); }
    bool canUse(Object* o) { return item_get_type(o) == ITEM_TYPE_DRUG || proto_action_can_use(o->pid) || proto_action_can_use_on(o->pid); }
    Object* wornOf(int kind)
    {
        if (kind == 2) return inven_worn(obj_dude);
        Object *right = inven_right_hand(obj_dude), *left = inven_left_hand(obj_dude);
        if (!intface_is_item_right_hand()) std::swap(right, left);
        if (right != nullptr && isWeapon(right)) return right;
        return left != nullptr && isWeapon(left) ? left : nullptr;
    }

    PadThing thingOf(Object* o, int count)
    {
        PadThing t;
        t.fid = item_inv_fid(o);
        t.count = count;
        t.weight = item_weight(o);
        t.value = item_cost(o);
        t.name = item_name(o);
        t.heavy = pounds(t.weight, count);
        if (count > 1) t.amount = "x" + std::to_string(count);
        char* words = item_description(o);
        if (words != nullptr) t.words = words;
        Proto* proto;
        if (proto_ptr(o->pid, &proto) == -1) return t;
        auto add = [&](const char* what, const std::string& value, double score = 0, bool less = false) { t.facts.push_back({ what, value, score, less }); };
        switch (item_get_type(o)) {
        case ITEM_TYPE_WEAPON: {
            t.kind = 1;
            int least = 0, most = 0;
            item_w_damage_min_max(o, &least, &most);
            add("Damage", std::to_string(least) + " to " + std::to_string(most), (least + most) / 2.0);
            add("Range", std::to_string(proto->item.data.weapon.maxRange1) + (proto->item.data.weapon.maxRange1 == 1 ? " step" : " steps"), proto->item.data.weapon.maxRange1);
            add("One attack", std::to_string(item_w_primary_mp_cost(o)) + " AP", item_w_primary_mp_cost(o), true);
            int need = item_w_min_st(o);
            if (need > stat_level(obj_dude, STAT_STRENGTH)) add("Strength", std::to_string(need) + " needed, you have " + std::to_string(stat_level(obj_dude, STAT_STRENGTH)));
            if (item_w_max_ammo(o) > 0) {
                char* ammo = item_w_ammo_pid(o) != -1 ? proto_name(item_w_ammo_pid(o)) : nullptr;
                add("Loaded", std::to_string(item_w_curr_ammo(o)) + " of " + std::to_string(item_w_max_ammo(o)) + (ammo != nullptr ? std::string(", ") + ammo : std::string()));
            }
            {
                // For this hero: damage for each action point, times the chance
                // their skill gives. A burst lands about half.
                auto skill = item_w_skill(o, HIT_MODE_RIGHT_WEAPON_PRIMARY);
                int level = skill_level(obj_dude, skill), one = item_w_primary_mp_cost(o), two = item_w_secondary_mp_cost(o);
                add("Your skill", std::string(skill_name(skill)) + " " + std::to_string(level) + "%", std::max(1, level));
                double mean = (least + most) / 2.0;
                t.power = mean / std::max(1, one);
                int kinds[2] = { static_cast<int>(proto->item.extendedFlags) & 0xF, (static_cast<int>(proto->item.extendedFlags) >> 4) & 0xF };
                for (int i = 0; i < 2; i++) {
                    if (kinds[i] != 7 && kinds[i] != 8) continue;
                    int shots = std::max(1, item_w_rounds(o)), cost = i == 0 ? one : two;
                    t.power = std::max(t.power, mean * std::max(1.0, shots * 0.5) / std::max(1, cost));
                    if (shots > 1) add("Burst", std::to_string(shots) + " shots, " + std::to_string(cost) + " AP", shots);
                    break;
                }
                t.power *= std::min(95, std::max(10, level)) / 100.0;
            }
            break;
        }
        case ITEM_TYPE_AMMO:
            t.kind = 1;
            t.amount = std::to_string((count - 1) * item_w_max_ammo(o) + item_w_curr_ammo(o)) + " shots";
            if (t.amount == "1 shots") t.amount = "1 shot";
            add("Boxes", std::to_string(count));
            add("Shots", std::to_string((count - 1) * item_w_max_ammo(o) + item_w_curr_ammo(o)));
            break;
        case ITEM_TYPE_DRUG:
            t.kind = 3;
            break;
        case ITEM_TYPE_ARMOR:
            t.kind = 2;
            add("Armor class", std::to_string(item_ar_ac(o)), item_ar_ac(o) + 1);
            {
                auto against = [&](const char* what, auto type) {
                    int off = item_ar_dt(o, type), share = item_ar_dr(o, type);
                    t.power += (off * 2 + share) * (type == DAMAGE_TYPE_NORMAL ? 3 : 1);
                    add(what, std::to_string(off) + " / " + std::to_string(share) + "%", 1 + off + (25 - std::min(off, 25)) * share / 100.0);
                };
                against("Normal", DAMAGE_TYPE_NORMAL);
                against("Laser", DAMAGE_TYPE_LASER);
                against("Fire", DAMAGE_TYPE_FIRE);
                against("Plasma", DAMAGE_TYPE_PLASMA);
                against("Explosion", DAMAGE_TYPE_EXPLOSION);
                t.words += (t.words.empty() ? "" : " ") + std::string("(4 / 30% means: every hit loses 4, then 30% of the rest.)");
            }
            break;
        case ITEM_TYPE_CONTAINER:
            t.container = true;
            add("Inside", std::to_string(o->data.inventory.length) + (o->data.inventory.length == 1 ? " thing" : " things"));
            break;
        case ITEM_TYPE_MISC:
            if (o->pid == PROTO_ID_FIRST_AID_KIT || o->pid == PROTO_ID_DOCTORS_BAG) t.kind = 3;
            if (t.kind == 4 && o->pid != 41 && t.value != 0 && o->sid == -1 && !item_m_uses_charges(o) && !(proto_action_can_use(o->pid) || proto_action_can_use_on(o->pid))) t.kind = 5;
            if (item_m_uses_charges(o)) add("Charges", std::to_string(item_m_curr_charges(o)) + " of " + std::to_string(item_m_max_charges(o)));
            break;
        }
        add("Value", "$" + std::to_string(t.value) + (count > 1 ? " each" : ""));
        add("Weight", pounds(t.weight, 1) + (count > 1 && t.weight > 0 ? " each" : ""));
        return t;
    }

} // namespace

// place <pid> <direction>: a thing or person two steps away; hurt <points>;
// give <pid> <how many>; bodies <how many>: the nearest people drop dead beside
// the hero, with things on them.
void padHostTest(const char* what, int a, int b)
{
    auto give = [](Object* to, int pid, int count) {
        Object* o = nullptr;
        if (obj_pid_new(&o, pid) != -1 && o != nullptr) {
            obj_disconnect(o, nullptr);
            item_add_force(to, o, count);
        }
    };
    if (strcmp(what, "who") == 0) {
        int alive = 0, dead = 0;
        for (Object* o = obj_find_first(); o != nullptr; o = obj_find_next()) {
            if (FID_TYPE(o->fid) != OBJ_TYPE_CRITTER || o == obj_dude) continue;
            (critter_is_dead(o) ? dead : alive)++;
            if (a != 2) printf("pad: who %s at %d, level %d, %s, %d hp, results %x\n", object_name(o), o->tile, o->elevation, critter_is_dead(o) ? "DEAD" : "alive", critter_get_hits(o), o->data.critter.combat.results);
            if (a == 1 && !critter_is_dead(o)) critter_kill(o, ANIM_FALL_BACK_SF, true);
        }
        printf("pad: map %d %s, %d alive, %d dead\n", map_data.field_34, map_data.name, alive, dead);
        return;
    }
    if (what[0] == 'g') {
        give(obj_dude, a, b);
        return;
    }
    if (what[0] == 't') {
        MapTransition way = { a, b, -1, 0 };
        map_leave_map(&way);
        return;
    }
    if (what[0] == 'h') {
        critter_adjust_hits(obj_dude, -a);
        return;
    }
    if (what[0] == 'p') {
        Object* o = nullptr;
        if (obj_pid_new(&o, a) == -1 || o == nullptr) return;
        obj_move_to_tile(o, tile_num_in_direction(obj_dude->tile, b % 10, 2), map_elevation, nullptr);
        obj_turn_on(o, nullptr);
        for (int n = 0; n < 3; n++) give(o, n == 0 ? 40 : n == 1 ? 8 : 41, 4);
        if (b >= 10) obj_lock(o);
        printf("pad: placed %s\n", object_name(o));
        return;
    }
    std::vector<Object*> list;
    for (Object* o = obj_find_first_at(map_elevation); o != nullptr; o = obj_find_next_at()) {
        if (alive(o) && o != obj_dude) list.push_back(o);
    }
    if (what[0] == 's') {
        // shop: the nearest person comes over, with goods.
        Object* shop = nullptr;
        for (Object* o : list) {
            printf("pad: person %d %s\n", o->pid & 0xFFFFFF, thingName(o).c_str());
            if (o->sid != -1 && (a <= 0 || (o->pid & 0xFFFFFF) == a) && (shop == nullptr || obj_dist(obj_dude, o) < obj_dist(obj_dude, shop))) shop = o;
        }
        if (shop == nullptr) return;
        obj_move_to_tile(shop, tile_num_in_direction(obj_dude->tile, 2, 2), map_elevation, nullptr);
        for (int pid : { 8, 9, 2, 40, 47, 41, 30, 79, 53 }) give(shop, pid, pid == 41 ? 500 : pid == 40 ? 6 : 1);
        printf("pad: shop %s\n", thingName(shop).c_str());
        action_talk_to(obj_dude, shop);
        return;
    }
    static const int things[][4] = { { 8, 30, 40, 41 }, { 7, 29, 47, 53 }, { 4, 1, 49, 100 }, { 9, 31, 2, 40 } };
    for (int i = 0; i < a && i < static_cast<int>(list.size()); i++) {
        obj_move_to_tile(list[i], tile_num_in_direction(obj_dude->tile, i % 6, 2 + i / 6), map_elevation, nullptr);
        for (int n = 0; n < 4; n++) give(list[i], things[i % 4][n], n == 1 || n == 3 ? 5 : 1);
        critter_kill(list[i], -1, true);
    }
}

bool padHostPicture(int fid, int* width, int* height, std::vector<unsigned int>* pixels)
{
    CacheEntry* handle;
    Art* art = art_ptr_lock(fid, &handle);
    if (art == nullptr) return false;
    *width = art_frame_width(art, 0, 0);
    *height = art_frame_length(art, 0, 0);
    unsigned char* data = art_frame_data(art, 0, 0);
    pixels->resize(static_cast<size_t>(*width) * *height);
    for (size_t i = 0; i < pixels->size(); i++) {
        const unsigned char* c = cmap + data[i] * 3;
        (*pixels)[i] = data[i] == 0 ? 0 : 0xFF000000u | c[0] << 18 | c[1] << 10 | c[2] << 2;
    }
    art_ptr_unlock(handle);
    return true;
}

} // namespace fallout

#include "pad_loot.h"
#include "pad_bag.h"
#include "pad_hold.h"
