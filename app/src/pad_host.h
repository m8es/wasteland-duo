// What pad_host1.cc and pad_host2.cc offer to the engine.
#pragma once

#include <functional>
#include <string>
#include <utility>

namespace fallout {

struct Object;

// The loot window for fingers. move carries out one wish: 0 no room, 1 caught
// stealing, 2 done, 3 nothing happened. Returns whether the thief was caught.
bool padHostLoot(Object* target, bool steal, const std::function<int(Object* from, Object* to, Object* item, int count, bool planting)>& move);

// The own bag. Slots: 0 the first hand, 1 the second, 2 the armor, -1 in the bag.
struct PadBagOps {
    std::function<Object*(int slot)> worn;
    std::function<int()> hand; // the one in use
    std::function<bool(Object* item, int slot)> equip;
    std::function<bool(int slot)> unequip;
    std::function<void(Object* item, int slot)> use;
    std::function<bool(Object* item, int slot, int count)> drop;
    std::function<void(Object* item, int slot)> unload;
    std::function<bool(Object* item, int slot, Object* ammo)> reload;
    std::function<bool(Object* from, Object* to, Object* item, int count)> move;
    std::function<std::string()> stats;
    std::function<bool()> stop;
};
void padHostBag(const PadBagOps& ops);

// A trade, over the two tables of the engine.
struct PadTradeOps {
    Object *npc = nullptr, *mine = nullptr, *theirs = nullptr;
    bool gift = false; // a companion: only weight counts
    std::function<bool(Object* from, Object* to, Object* item, int count)> move;
    std::function<std::pair<int, int>()> price; // asked, offered
    std::function<double()> markup; // their price for a thing worth 1
    std::function<int(Object* table)> weigh;
    std::function<bool()> deal;
};
void padHostTrade(const PadTradeOps& ops);

// The game's action list (talk, look, use ...) as big buttons.
template <typename Item> int padActionMenuIndex(const Item* items, int count, int objectType);
int padActionMenuNumbers(const int* items, int count, int objectType);

template <typename Item> int padActionMenuIndex(const Item* items, int count, int objectType)
{
    int numbers[16];
    for (int i = 0; i < count && i < 16; i++) numbers[i] = static_cast<int>(items[i]);
    return padActionMenuNumbers(numbers, count, objectType);
}

template <typename Item> Item padActionMenu(const Item* items, int count, int objectType)
{
    return items[padActionMenuIndex(items, count, objectType)];
}

// Whether this press on a thing in a bag asks for the list.
bool padWantsItemMenu(bool ownBag);

} // namespace fallout
