// What pad_host1.cc and pad_host2.cc offer to the engine.
#pragma once

#include <functional>

namespace fallout {

struct Object;

// The loot window for fingers. move carries out one wish: 0 no room, 1 caught
// stealing, 2 done, 3 nothing happened. Returns whether the thief was caught.
bool padHostLoot(Object* target, bool steal, const std::function<int(Object* from, Object* to, Object* item, int count, bool planting)>& move);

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
