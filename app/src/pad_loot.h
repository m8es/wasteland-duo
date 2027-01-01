// The loot window's game side. Included by each host after its own helpers:
//   PadThing thingOf(Object*, int count), bool mayTouch(Object*), int weightOf,
//   heroWeight, heroLimit, bodyDistance ...

namespace fallout {

namespace {

    std::vector<Object*> bodiesNear(Object* first)
    {
        std::vector<Object*> list;
        if (first != nullptr) list.push_back(first);
        if (isInCombat()) return list; // a fight costs steps
        for (Object* o : allBodies()) {
            if (o != first && canReach(o)) list.push_back(o);
        }
        return list;
    }

    // Sets a weapon or armor beside what the hero has on.
    void compareWithWorn(PadThing& t, Object* self)
    {
        if (!isWeapon(self) && t.kind != 2) return;
        Object* worn = wornOf(t.kind);
        if (worn == nullptr) {
            if (t.kind == 2) t.better = 1;
            return;
        }
        if (worn == self) return;
        PadThing other = thingOf(worn, 1);
        t.versus = other.name;
        for (PadFact& fact : t.facts) {
            for (const PadFact& theirs : other.facts) {
                if (theirs.first != fact.first || fact.score == 0 || theirs.score == 0) continue;
                fact.other = theirs.second;
                double by = fact.less ? theirs.score - fact.score : fact.score - theirs.score;
                fact.better = by > 0.01 ? 1 : by < -0.01 ? -1 : 0;
            }
        }
        // A spear and a gun can't be told apart by numbers.
        auto reach = [](const PadThing& p) {
            for (const PadFact& fact : p.facts) {
                if (fact.first == "Range") return fact.score;
            }
            return 0.0;
        };
        if (t.kind == 1 && (reach(t) <= 3) != (reach(other) <= 3)) return;
        if (t.power > other.power * 1.03) t.better = 1;
        else if (t.power < other.power * 0.97) t.better = -1;
    }

} // namespace

bool padHostLoot(Object* target, bool steal, const std::function<int(Object* from, Object* to, Object* item, int count, bool planting)>& move)
{
    Object* hero = PAD_HERO;
    bool body = typeIs(target, OBJ_TYPE_CRITTER) && !steal;
    std::vector<Object*> bodies = body ? bodiesNear(target) : std::vector<Object*> { target };
    std::vector<Object*> touched = { target }, refused;
    bool near = bodies.size() > 1, caught = false, fresh = true;
    std::vector<Object*> openThere, openMine;
    struct Known {
        Object *item, *owner;
    };
    std::vector<Known> known[2];

    auto touch = [&](Object* o) {
        if (std::find(refused.begin(), refused.end(), o) != refused.end()) return false;
        if (std::find(touched.begin(), touched.end(), o) != touched.end()) return true;
        // Its own script has a say, as when it is opened alone.
        if (!mayTouch(o)) {
            refused.push_back(o);
            return false;
        }
        touched.push_back(o);
        return true;
    };
    auto sound = [](const char* name) { playSound(name); };
    auto nameOf = [](Object* o) {
        std::string name = thingName(o);
        return name.empty() ? std::string("Container") : name;
    };

    for (;;) {
        if (fresh) {
            fresh = false;
            PadLoot loot;
            loot.steal = steal;
            loot.near = near;
            loot.bodies = openThere.empty() ? static_cast<int>(bodies.size()) : 0;
            loot.inside = !openThere.empty() || !openMine.empty();
            loot.title = !openThere.empty() ? nameOf(openThere.back()) : near ? std::to_string(bodies.size()) + " bodies nearby" : (steal ? "Stealing from " : "") + nameOf(target);
            loot.mine = openMine.empty() ? "YOUR BAG, TAP TO PUT IN" : "IN YOUR " + nameOf(openMine.back());
            for (char& c : loot.mine) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
            loot.carried = heroWeight();
            loot.limit = heroLimit();
            std::vector<Object*> owners[2];
            if (!openThere.empty()) owners[0].push_back(openThere.back());
            else if (near) owners[0] = bodies;
            else owners[0].push_back(target);
            owners[1].push_back(openMine.empty() ? hero : openMine.back());
            for (int side = 0; side < 2; side++) {
                known[side].clear();
                for (Object* owner : owners[side]) {
                    if (std::find(refused.begin(), refused.end(), owner) != refused.end()) continue;
                    Inventory* bag = &(owner->data.inventory);
                    for (int i = 0; i < bag->length; i++) {
                        InventoryItem* entry = &(bag->items[i]);
                        if (isSecret(entry->item)) continue;
                        PadThing thing = thingOf(entry->item, entry->quantity);
                        if (side == 0) compareWithWorn(thing, entry->item);
                        thing.id = static_cast<int>(known[side].size());
                        known[side].push_back({ entry->item, owner });
                        loot.side[side].push_back(thing);
                    }
                }
            }
            padLootShow(loot);
        }

        padHostPump();
        if (PAD_QUIT || caught) break;
        PadLootWish wish;
        if (!padLootWish(&wish)) continue;
        fresh = true;
        if (wish.what == PadLootWish::kClose) break;
        int side = wish.what == PadLootWish::kPut || wish.what == PadLootWish::kOpenMine ? 1 : 0;
        const Known* thing = wish.thing >= 0 && wish.thing < static_cast<int>(known[side].size()) ? &known[side][wish.thing] : nullptr;
        switch (wish.what) {
        case PadLootWish::kNear:
            near = !near;
            break;
        case PadLootWish::kBack:
            if (!openThere.empty()) openThere.pop_back();
            else if (!openMine.empty()) openMine.pop_back();
            break;
        case PadLootWish::kOpenThere:
            if (thing != nullptr && touch(thing->owner)) openThere.push_back(thing->item);
            break;
        case PadLootWish::kOpenMine:
            if (thing != nullptr) openMine.push_back(thing->item);
            break;
        case PadLootWish::kPut:
            if (thing != nullptr) {
                Object* to = openThere.empty() ? target : openThere.back();
                if (to == thing->item) break;
                int result = move(thing->owner, to, thing->item, wish.count, true);
                caught = result == 1;
                if (result == 2) sound("iputdown");
                if (result == 0) padLootSay(openThere.empty() ? "You can't put that there." : "There is no room in there for that.");
            }
            break;
        case PadLootWish::kTake:
            if (thing != nullptr && touch(thing->owner)) {
                Object* to = openMine.empty() ? hero : openMine.back();
                int each = weightOf(thing->item), room = heroLimit() - heroWeight();
                if (each > 0 && each * wish.count > room && !steal) {
                    // As many as can be carried.
                    int fits = std::max(0, room / each);
                    if (fits == 0) {
                        padLootSay("Too heavy: you can carry " + std::to_string(std::max(0, room)) + " lbs more.");
                        break;
                    }
                    padLootSay("You can only carry " + std::to_string(fits) + " of them.");
                    wish.count = fits;
                }
                int result = move(thing->owner, to, thing->item, wish.count, false);
                caught = result == 1;
                if (result == 2) sound("ipickup1");
                if (result == 0) padLootSay(openMine.empty() ? "You can't carry that." : "There is no room in there for that.");
            }
            break;
        case PadLootWish::kTakeAll: {
            int taken = 0, left = 0;
            for (int id : wish.things) {
                if (id < 0 || id >= static_cast<int>(known[0].size())) continue;
                Known k = known[0][id];
                if (!touch(k.owner)) continue;
                int each = weightOf(k.item), room = heroLimit() - heroWeight();
                int have = countOf(k.owner, k.item), count = each > 0 ? std::min(have, std::max(0, room / each)) : have;
                if (count < have) left++;
                if (count <= 0) continue;
                if (move(k.owner, openMine.empty() ? hero : openMine.back(), k.item, count, false) == 2) taken++;
                else left++;
            }
            if (taken > 0) sound("ipickup1");
            if (left > 0) padLootSay(taken > 0 ? "You took what you can carry, the best first." : "You can't carry any of this.");
            break;
        }
        default:
            break;
        }
    }
    padLootHide();
    return caught;
}

} // namespace fallout
