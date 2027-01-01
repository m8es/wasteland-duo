// The touch controls' view of Fallout 2.
#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <functional>

#include "art.h"
#include "color.h"
#include "game_sound.h"
#include "actions.h"
#include "animation.h"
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
#include "party_member.h"
#include "perk.h"
#include "palette.h"
#include "proto.h"
#include "proto_instance.h"
#include "scripts.h"
#include "skill.h"
#include "stat.h"
#include "tile.h"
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

bool padHostAim(int x, int y, int* outX, int* outY)
{
    auto any = [] { return gameMouseGetObjectUnderCursor(OBJ_TYPE_INVALID, true, gElevation); };
    if (special()) {
        if (!searchAround(x, y, 14, [&] { Object* o = any(); return o != nullptr && typeOf(o) != OBJ_TYPE_WALL && typeOf(o) != OBJ_TYPE_MISC; }, outX, outY)) {
            padHostCancelPointer();
            return false;
        }
        return true;
    }
    if (weaponReady()) armed = true;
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
        int beyondX, beyondY;
        padBeyond(&beyondX, &beyondY);
        if (r.right < -beyondX || r.bottom < -beyondY || r.left > screenGetWidth() + beyondX || r.top > screenGetHeight() - kBarHeight + beyondY) continue;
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

    int skillOf(int skill) { return skillGetValue(gDude, static_cast<Skill>(skill)); }
    bool hitChance(Object* o, int* chance) { return _combat_to_hit(o, chance); }
    Object* objectHere() { return gameMouseGetObjectUnderCursor(OBJ_TYPE_INVALID, true, gElevation); }
    void pointerAt(int* x, int* y) { mouseGetPosition(x, y); }
    void clockStops(bool on) {
        if (on) isoDisable();
        else isoEnable();
    }

    std::vector<Object*> smallThings(int x, int y, int reach)
    {
        std::vector<Object*> list;
        for (Object* o = objectFindFirstAtElevation(gElevation); o != nullptr; o = objectFindNextAtElevation()) {
            ObjectType type = FrmId(o).objectType();
            if ((o->flags & OBJECT_HIDDEN) != OBJECT_NONE || (type != OBJ_TYPE_ITEM && type != OBJ_TYPE_CRITTER)) continue;
            Rect r;
            objectGetRect(o, &r);
            if (x >= r.left - reach && x <= r.right + reach && y >= r.top - reach && y <= r.bottom + reach) list.push_back(o);
        }
        return list;
    }

    hold::Facts factsOf(Object* o)
    {
        hold::Facts f;
        char* name = objectGetName(o);
        if (name != nullptr) f.name = name;
        ObjectType type = FrmId(o).objectType();
        f.skills = o->sid != -1 && scriptHasProc(o->sid, SCRIPT_PROC_USE_SKILL_ON);
        if (type == OBJ_TYPE_CRITTER) {
            f.hero = o == gDude;
            f.person = alive(o);
            f.hurt = alive(o) && critterGetHitPoints(o) < critterGetStat(o, STAT_MAXIMUM_HIT_POINTS);
            if (f.hero) {
                f.name = critterGetName(o);
                f.sneaking = dudeHasState(DUDE_STATE_SNEAKING);
                return f;
            }
            bool closed = critterFlagCheck(o, CRITTER_NO_STEAL);
            f.enemy = isInCombat() && fighting(o);
            f.talk = alive(o) && _obj_action_can_talk_to(o) && o->sid != -1 && scriptHasProc(o->sid, SCRIPT_PROC_TALK);
            f.loot = !alive(o) && !closed;
            f.trade = alive(o) && objectIsPartyMember(o);
            f.steal = alive(o) && !closed;
            f.push = alive(o) && actionCheckPush(gDude, o);
            if (!alive(o)) f.name += " (dead)";
        } else if (type == OBJ_TYPE_ITEM) {
            f.container = itemGetType(o) == ITEM_TYPE_CONTAINER;
            f.take = !f.container;
            f.items = f.container;
            if (f.container) f.use = "Open";
            f.locked = f.container && objectIsLocked(o);
        } else if (type == OBJ_TYPE_SCENERY) {
            Proto* proto;
            if (_obj_action_can_use(o) && protoGetProto(ProtoId(o), &proto) != -1) {
                f.door = proto->scenery.type == SCENERY_TYPE_DOOR;
                f.locked = f.door && objectIsLocked(o);
                switch (proto->scenery.type) {
                case SCENERY_TYPE_DOOR: f.use = objectIsOpen(o) ? "Close" : "Open"; break;
                case SCENERY_TYPE_STAIRS: f.use = "Take the stairs"; break;
                case SCENERY_TYPE_ELEVATOR: f.use = "Use the elevator"; break;
                case SCENERY_TYPE_LADDER_UP: f.use = "Climb up"; break;
                case SCENERY_TYPE_LADDER_DOWN: f.use = "Climb down"; break;
                default: f.use = "Use";
                }
            }
        } else {
            f.items = type == OBJ_TYPE_WALL && _obj_action_can_use(o);
        }
        return f;
    }

    void doIt(hold::Do what, Object* o, int skill)
    {
        Rect r;
        switch (what) {
        case hold::kTalk: actionTalk(gDude, o); break;
        case hold::kLoot: actionLootCritter(gDude, o); break;
        case hold::kTake: actionPickUp(gDude, o); break;
        case hold::kUse: _action_use_an_object(gDude, o); break;
        case hold::kLook: if (objectExamine(gDude, o) == -1) objectLookAt(gDude, o); break;
        case hold::kSkill: actionUseSkill(gDude, o, static_cast<Skill>(skill)); break;
        case hold::kPush: actionPush(gDude, o); break;
        case hold::kItem: inventoryOpenUseItemOn(o); break;
        case hold::kAttack: _combat_attack_this(o, true); break;
        case hold::kSneak: _action_skill_use(SKILL_SNEAK); break;
        case hold::kTurn: if (objectRotateClockwise(o, &r) == 0) tileWindowRefreshRect(&r, o->elevation); break;
        default: break;
        }
    }

} // namespace

int padHostPan(int dx, int dy)
{
    gameMouseObjectsHide();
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

void padHostWalkMode() { gameMouseSetMode(GAME_MOUSE_MODE_MOVE); }

} // namespace fallout

#define PAD_HERO gDude
#define PAD_QUIT (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE)

namespace fallout {

namespace {

    std::string pounds(int each, int count)
    {
        return each == 0 ? std::string("no weight") : std::to_string(each * count) + (each * count == 1 ? " lb" : " lbs");
    }

    bool typeIs(Object* o, ObjectType type) { return FrmId(o).objectType() == type; }
    std::string thingName(Object* o)
    {
        char* name = objectGetName(o);
        return name != nullptr ? name : "";
    }
    bool isSecret(Object* o) { return itemIsHidden(o); }
    int weightOf(Object* o) { return itemGetWeight(o); }
    int countOf(Object* owner, Object* o)
    {
        Inventory* bag = &(owner->data.inventory);
        for (int i = 0; i < bag->length; i++) {
            if (bag->items[i].item == o) return bag->items[i].quantity;
        }
        return 0;
    }
    int heroWeight() { return objectGetInventoryWeight(gDude); }
    int heroLimit() { return critterGetStat(gDude, STAT_CARRY_WEIGHT); }
    void playSound(const char* name)
    {
        char file[16];
        snprintf(file, sizeof(file), "%s", name);
        soundPlayFile(file);
    }

    std::vector<Object*> allBodies()
    {
        std::vector<Object*> list;
        for (Object* o = objectFindFirstAtElevation(gElevation); o != nullptr; o = objectFindNextAtElevation()) {
            if ((o->flags & OBJECT_HIDDEN) != OBJECT_NONE || typeOf(o) != OBJ_TYPE_CRITTER || o == gDude || alive(o) || o->data.inventory.length == 0) continue;
            if (critterFlagCheck(o, CRITTER_NO_STEAL)) continue;
            list.push_back(o);
        }
        return list;
    }

    int farFrom(Object* o) { return objectGetDistanceBetween(gDude, o); }

    bool canReach(Object* o)
    {
        int far = objectGetDistanceBetween(gDude, o);
        return far <= 14 && (far <= 1 || _make_path(gDude, gDude->tile, o->tile, nullptr, 0) > 0);
    }

    bool mayTouch(Object* o)
    {
        int sid = -1;
        if (objectGetSid(o, &sid) == -1) return true;
        scriptSetObjects(sid, gDude, nullptr);
        scriptExecProc(sid, SCRIPT_PROC_PICKUP);
        Script* script;
        return scriptGetScript(sid, &script) == -1 || !script->scriptOverrides;
    }

    bool isWeapon(Object* o) { return itemGetType(o) == ITEM_TYPE_WEAPON; }
    bool isArmor(Object* o) { return itemGetType(o) == ITEM_TYPE_ARMOR; }
    bool isBox(Object* o) { return itemGetType(o) == ITEM_TYPE_CONTAINER; }
    bool isMoney(Object* o) { return ProtoId(o) == ItemProtoTypeId::Money; }
    bool isGun(Object* o) { return isWeapon(o) && ammoGetCapacity(o) > 0 && ProtoId(o) != ItemProtoTypeId::SolarScorcher; }
    bool isGunFull(Object* o) { return ammoGetQuantity(o) >= ammoGetCapacity(o); }
    bool fitsGun(Object* gun, Object* o) { return itemGetType(o) == ITEM_TYPE_AMMO && weaponCanBeReloadedWith(gun, o); }
    bool sameAmmo(Object* gun, Object* o) { return weaponGetAmmoTypeProtoId(gun) == ProtoId(o); }
    bool canUnload(Object* o) { return weaponCanBeUnloaded(o); }
    bool canUse(Object* o) { return itemGetType(o) == ITEM_TYPE_DRUG || _obj_action_can_use(o) || _proto_action_can_use_on(ProtoId(o)); }
    Object* wornOf(int kind)
    {
        if (kind == 2) return critterGetArmor(gDude);
        Object *right = critterGetItem2(gDude), *left = critterGetItem1(gDude);
        if (interfaceGetCurrentHand() != HAND_RIGHT) std::swap(right, left);
        if (right != nullptr && isWeapon(right)) return right;
        return left != nullptr && isWeapon(left) ? left : nullptr;
    }

    PadThing thingOf(Object* o, int count)
    {
        PadThing t;
        t.fid = itemGetInventoryFrmId(o).fid();
        t.count = count;
        t.weight = itemGetWeight(o);
        t.value = itemGetCost(o);
        t.name = itemGetName(o);
        t.heavy = pounds(t.weight, count);
        if (count > 1) t.amount = "x" + std::to_string(count);
        char* words = itemGetDescription(o);
        if (words != nullptr) t.words = words;
        Proto* proto;
        if (protoGetProto(ProtoId(o), &proto) == -1) return t;
        auto add = [&](const char* what, const std::string& value, double score = 0, bool less = false) { t.facts.push_back({ what, value, score, less }); };
        switch (itemGetType(o)) {
        case ITEM_TYPE_WEAPON: {
            t.kind = 1;
            int least = 0, most = 0;
            weaponGetDamageMinMax(o, &least, &most);
            add("Damage", std::to_string(least) + " to " + std::to_string(most), (least + most) / 2.0);
            add("Range", std::to_string(proto->item.data.weapon.maxRange1) + (proto->item.data.weapon.maxRange1 == 1 ? " step" : " steps"), proto->item.data.weapon.maxRange1);
            add("One attack", std::to_string(weaponGetPrimaryActionPointCost(o)) + " AP", weaponGetPrimaryActionPointCost(o), true);
            int need = weaponGetMinStrengthRequired(o);
            if (need > critterGetStat(gDude, STAT_STRENGTH)) add("Strength", std::to_string(need) + " needed, you have " + std::to_string(critterGetStat(gDude, STAT_STRENGTH)));
            if (ammoGetCapacity(o) > 0) {
                char* ammo = static_cast<bool>(ammoGetCapacity(o)) && protoGetName(weaponGetAmmoTypeProtoId(o)) != nullptr ? protoGetName(weaponGetAmmoTypeProtoId(o)) : nullptr;
                add("Loaded", std::to_string(ammoGetQuantity(o)) + " of " + std::to_string(ammoGetCapacity(o)) + (ammo != nullptr ? std::string(", ") + ammo : std::string()));
            }
            {
                // For this hero: damage for each action point, times the chance
                // their skill gives. A burst lands about half.
                auto skill = weaponGetSkillForHitMode(o, HIT_MODE_RIGHT_WEAPON_PRIMARY);
                int level = skillGetValue(gDude, skill), one = weaponGetPrimaryActionPointCost(o), two = weaponGetSecondaryActionPointCost(o);
                add("Your skill", std::string(skillGetName(skill)) + " " + std::to_string(level) + "%", std::max(1, level));
                double mean = (least + most) / 2.0;
                t.power = mean / std::max(1, one);
                int kinds[2] = { static_cast<int>(proto->item.extendedFlags) & 0xF, (static_cast<int>(proto->item.extendedFlags) >> 4) & 0xF };
                for (int i = 0; i < 2; i++) {
                    if (kinds[i] != 7 && kinds[i] != 8) continue;
                    int shots = std::max(1, weaponGetBurstRounds(o)), cost = i == 0 ? one : two;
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
            t.amount = std::to_string((count - 1) * ammoGetCapacity(o) + ammoGetQuantity(o)) + " shots";
            if (t.amount == "1 shots") t.amount = "1 shot";
            add("Boxes", std::to_string(count));
            add("Shots", std::to_string((count - 1) * ammoGetCapacity(o) + ammoGetQuantity(o)));
            break;
        case ITEM_TYPE_DRUG:
            t.kind = 3;
            break;
        case ITEM_TYPE_ARMOR:
            t.kind = 2;
            add("Armor class", std::to_string(armorGetArmorClass(o)), armorGetArmorClass(o) + 1);
            {
                auto against = [&](const char* what, auto type) {
                    int off = armorGetDamageThreshold(o, type), share = armorGetDamageResistance(o, type);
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
            if (itemIsHealing(ProtoId(o)) || o->pid == 47 || o->pid == 91) t.kind = 3;
            if (t.kind == 4 && o->pid != 41 && t.value != 0 && o->sid == -1 && !miscItemUsesCharges(o) && !(_obj_action_can_use(o) || _proto_action_can_use_on(ProtoId(o)))) t.kind = 5;
            if (miscItemUsesCharges(o)) add("Charges", std::to_string(miscItemGetCharges(o)) + " of " + std::to_string(miscItemGetMaxCharges(o)));
            break;
        default:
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
        if (objectCreateWithProtoId(&o, ProtoId(pid)) != -1 && o != nullptr) {
            _obj_disconnect(o, nullptr);
            itemAdd(to, o, count);
        }
    };
    if (strcmp(what, "who") == 0) {
        int alive = 0, dead = 0;
        for (Object* o = objectFindFirst(); o != nullptr; o = objectFindNext()) {
            if (!(typeOf(o) == OBJ_TYPE_CRITTER) || o == gDude) continue;
            (critterIsDead(o) ? dead : alive)++;
            if (a != 2) printf("pad: who %s at %d, level %d, %s, %d hp, results %x\n", objectGetName(o), o->tile, static_cast<int>(o->elevation), critterIsDead(o) ? "DEAD" : "alive", critterGetHitPoints(o), static_cast<unsigned>(o->data.critter.combat.results));
        }
        printf("pad: map %d %s, %d alive, %d dead%s\n", static_cast<int>(gMapHeader.index), gMapHeader.name, alive, dead, paletteIsBlack() ? ", ALL BLACK" : "");
        return;
    }
    if (strcmp(what, "perk") == 0) {
        perkAddForce(gDude, static_cast<Perk>(a));
        return;
    }
    if (what[0] == 'g') {
        give(gDude, a, b);
        return;
    }
    if (what[0] == 't') {
        if (a >= 0 && !mapIsValid(static_cast<Map>(a))) {
            printf("pad: there are %d maps\n", wmMapMaxCount());
            return;
        }
        MapTransition way = { static_cast<decltype(MapTransition::map)>(a), static_cast<decltype(MapTransition::elevation)>(b), -1, static_cast<decltype(MapTransition::rotation)>(0) };
        mapSetTransition(&way);
        return;
    }
    if (what[0] == 'h') {
        critterAdjustHitPoints(gDude, -a);
        return;
    }
    if (what[0] == 'p') {
        Object* o = nullptr;
        if (objectCreateWithProtoId(&o, ProtoId(a)) == -1 || o == nullptr) return;
        objectSetLocation(o, tileGetTileInDirection(gDude->tile, static_cast<Rotation>(b % 10), 2), gElevation, nullptr);
        objectShow(o, nullptr);
        for (int n = 0; n < 3; n++) give(o, n == 0 ? 40 : n == 1 ? 8 : 41, 4);
        if (b >= 10) objectLock(o);
        printf("pad: placed %s\n", objectGetName(o));
        return;
    }
    std::vector<Object*> list;
    for (Object* o = objectFindFirstAtElevation(gElevation); o != nullptr; o = objectFindNextAtElevation()) {
        if (alive(o) && o != gDude) list.push_back(o);
    }
    if (what[0] == 's') {
        // shop: the nearest person comes over, with goods.
        Object* shop = nullptr;
        for (Object* o : list) {
            printf("pad: person %d %s\n", o->pid & 0xFFFFFF, thingName(o).c_str());
            if (o->sid != -1 && (a <= 0 || (o->pid & 0xFFFFFF) == a) && (shop == nullptr || objectGetDistanceBetween(gDude, o) < objectGetDistanceBetween(gDude, shop))) shop = o;
        }
        if (shop == nullptr) return;
        objectSetLocation(shop, tileGetTileInDirection(gDude->tile, static_cast<Rotation>(2), 2), gElevation, nullptr);
        for (int pid : { 8, 9, 2, 40, 47, 41, 30, 79, 53 }) give(shop, pid, pid == 41 ? 500 : pid == 40 ? 6 : 1);
        printf("pad: shop %s\n", thingName(shop).c_str());
        actionTalk(gDude, shop);
        return;
    }
    static const int things[][4] = { { 8, 30, 40, 41 }, { 7, 29, 47, 53 }, { 4, 1, 49, 100 }, { 9, 31, 2, 40 } };
    for (int i = 0; i < a && i < static_cast<int>(list.size()); i++) {
        objectSetLocation(list[i], tileGetTileInDirection(gDude->tile, static_cast<Rotation>(i % 6), 2 + i / 6), gElevation, nullptr);
        for (int n = 0; n < 4; n++) give(list[i], things[i % 4][n], n == 1 || n == 3 ? 5 : 1);
        critterKill(list[i], static_cast<AnimationType>(-1), true);
    }
}

bool padHostPicture(int fid, int* width, int* height, std::vector<unsigned int>* pixels)
{
    CacheEntry* handle;
    Art* art = artLock(FrmId(fid), &handle);
    if (art == nullptr) return false;
    *width = artGetWidth(art);
    *height = artGetHeight(art);
    unsigned char* data = artGetFrameData(art);
    pixels->resize(static_cast<size_t>(*width) * *height);
    for (size_t i = 0; i < pixels->size(); i++) {
        const unsigned char* c = _cmap + data[i] * 3;
        (*pixels)[i] = data[i] == 0 ? 0 : 0xFF000000u | c[0] << 18 | c[1] << 10 | c[2] << 2;
    }
    artUnlock(handle);
    return true;
}

} // namespace fallout

#include "pad_loot.h"
#include "pad_bag.h"
#include "pad_hold.h"
