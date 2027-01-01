// The bag and the shop, game side. Included by each host after pad_loot.h. What
// touches the engine's own inventory code comes in as PadBagOps / PadTradeOps,
// filled in by the inventory files.

namespace fallout {

namespace {

    int placeOf(Object* owner, Object* item)
    {
        Inventory* bag = &(owner->data.inventory);
        for (int i = 0; i < bag->length; i++) {
            if (bag->items[i].item == item) return i;
        }
        return -1;
    }

    std::string loud(std::string words)
    {
        for (char& c : words) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
        return words;
    }

    bool takesReload(Object* weapon, Object* ammo) { return isGun(weapon) && !isGunFull(weapon) && fitsGun(weapon, ammo); }

} // namespace

void padHostBag(const PadBagOps& ops)
{
    Object* hero = PAD_HERO;
    std::vector<Object*> open; // bags looked into
    std::vector<Object*> shown;
    const int kFirst = 10; // ids below are the three slots
    bool fresh = true;
    Object* slots[3];

    for (;;) {
        if (fresh) {
            fresh = false;
            PadLoot loot;
            loot.mode = 1;
            loot.title = "Your bag";
            loot.inside = !open.empty();
            loot.mine = open.empty() ? "TAP A THING TO USE, EQUIP OR DROP IT" : "IN YOUR " + loud(thingName(open.back()));
            loot.carried = heroWeight();
            loot.limit = heroLimit();
            loot.stats = ops.stats();
            for (int i = 0; i < 3; i++) slots[i] = ops.worn(i);

            auto ammoFor = [&](Object* gun) -> Object* {
                Inventory* bag = &(hero->data.inventory);
                Object* any = nullptr;
                for (int i = 0; i < bag->length; i++) {
                    if (!takesReload(gun, bag->items[i].item)) continue;
                    if (any == nullptr || sameAmmo(gun, bag->items[i].item)) any = bag->items[i].item;
                }
                return any;
            };
            auto actions = [&](PadThing& t, Object* o, int slot) {
                auto add = [&](int what, const std::string& words) { t.actions.push_back({ what, words }); };
                if (!open.empty() && slot < 0) {
                    add(PadLootWish::kTakeOut, "TAKE OUT");
                    return;
                }
                bool weapon = isWeapon(o), armor = t.kind == 2, use = canUse(o) && !armor;
                if (t.container && slot < 0) add(PadLootWish::kOpenMine, "LOOK INSIDE");
                if (use && !weapon) add(PadLootWish::kUse, "USE");
                if (slot >= 0) add(PadLootWish::kUnequip, "UNEQUIP");
                else if (weapon || armor) add(PadLootWish::kEquip, "EQUIP");
                else if (use) add(PadLootWish::kEquip, "IN HAND");
                if (slot < 0 && weapon) add(PadLootWish::kEquipOther, "OTHER HAND");
                if (use && weapon) add(PadLootWish::kUse, "USE");
                add(PadLootWish::kDrop, "DROP");
                if (weapon && ammoFor(o) != nullptr) add(PadLootWish::kReload, "RELOAD");
                if (weapon && canUnload(o)) add(PadLootWish::kUnload, "UNLOAD");
                if (slot < 0) {
                    Inventory* bag = &(hero->data.inventory);
                    for (int i = 0, n = 0; i < bag->length && n < 2; i++) {
                        Object* c = bag->items[i].item;
                        if (c != o && isBox(c)) add(PadLootWish::kPutIn | (i << 8), "PUT IN " + loud(thingName(c))), n++;
                    }
                }
            };

            const int hand = ops.hand();
            const char* names[3] = { "HAND 1", "HAND 2", "ARMOR" };
            const char* nothing[3] = { "Empty", "Empty", "None" };
            for (int i = 0; i < 3; i++) {
                PadThing t;
                if (slots[i] != nullptr) {
                    t = thingOf(slots[i], 1);
                    actions(t, slots[i], i);
                } else {
                    t.empty = true;
                    t.kind = i == 2 ? 2 : 1;
                    t.name = nothing[i];
                }
                t.id = i;
                t.slot = names[i];
                t.held = i == hand;
                if (t.held) t.slot += ", IN USE";
                loot.side[0].push_back(t);
            }
            shown.clear();
            Inventory* bag = &((open.empty() ? hero : open.back())->data.inventory);
            for (int i = 0; i < bag->length; i++) {
                Object* o = bag->items[i].item;
                if (isSecret(o)) continue;
                PadThing t = thingOf(o, bag->items[i].quantity);
                t.id = kFirst + static_cast<int>(shown.size());
                shown.push_back(o);
                compareWithWorn(t, o);
                actions(t, o, -1);
                loot.side[1].push_back(t);
            }
            padLootShow(loot);
        }

        padHostPump();
        if (ops.stop()) break;
        PadLootWish wish;
        if (!padLootWish(&wish)) continue;
        fresh = true;
        if (wish.what == PadLootWish::kClose) break;
        if (wish.what == PadLootWish::kBack) {
            if (!open.empty()) open.pop_back();
            continue;
        }
        int slot = wish.thing >= 0 && wish.thing < 3 ? wish.thing : -1, index = wish.thing - kFirst;
        Object* item = slot >= 0 ? slots[slot] : index >= 0 && index < static_cast<int>(shown.size()) ? shown[index] : nullptr;
        if (item == nullptr) continue;
        std::string name = thingName(item);
        int have = slot >= 0 ? 1 : countOf(open.empty() ? hero : open.back(), item), count = std::max(1, std::min(wish.count, have));
        padHeard();
        switch (wish.what & 255) {
        case PadLootWish::kOpenMine:
            open.push_back(item);
            break;
        case PadLootWish::kEquip:
        case PadLootWish::kEquipOther: {
            bool armor = isArmor(item);
            int to = armor ? 2 : wish.what == PadLootWish::kEquip ? ops.hand() : 1 - ops.hand();
            if (ops.equip(item, to)) {
                playSound("iputdown");
                padLootSay(armor ? "You wear the " + name + "." : name + " is in hand " + std::to_string(to + 1) + ".");
            } else padLootSay("You can't equip that.");
            break;
        }
        case PadLootWish::kUnequip:
            if (ops.unequip(slot)) {
                playSound("ipickup1");
                padLootSay(name + " is back in your bag.");
            } else padLootSay("You can't take that off.");
            break;
        case PadLootWish::kUse: {
            // Some things open a window of the game.
            padLootAway(true);
            ops.use(item, slot);
            padLootAway(false);
            std::string heard = padHeard();
            padLootSay(heard.empty() ? "You used: " + name + "." : heard);
            break;
        }
        case PadLootWish::kDrop:
            if (ops.drop(item, slot, count)) {
                playSound("iputdown");
                padLootSay("You dropped " + (count > 1 ? std::to_string(count) + " of them." : name + "."));
            } else padLootSay("You can't drop that.");
            break;
        case PadLootWish::kUnload:
            ops.unload(item, slot);
            padLootSay("The ammo is in your bag.");
            break;
        case PadLootWish::kReload: {
            bool done = false;
            // Box after box, until it is full.
            for (int guard = 0; guard < 60; guard++) {
                Inventory* bag = &(hero->data.inventory);
                Object* ammo = nullptr;
                for (int i = 0; i < bag->length; i++) {
                    Object* o = bag->items[i].item;
                    if (takesReload(item, o) && (ammo == nullptr || sameAmmo(item, o))) ammo = o;
                }
                if (ammo == nullptr || !ops.reload(item, slot, ammo)) break;
                done = true;
            }
            padLootSay(done ? name + " is loaded." : "That doesn't fit.");
            break;
        }
        case PadLootWish::kTakeOut:
            if (!open.empty()) {
                if (ops.move(open.back(), hero, item, count)) playSound("ipickup1");
                else padLootSay("You can't carry that.");
            }
            break;
        case PadLootWish::kPutIn: {
            int place = static_cast<int>(wish.what) >> 8;
            Inventory* bag = &(hero->data.inventory);
            if (place < bag->length && isBox(bag->items[place].item)) {
                if (ops.move(hero, bag->items[place].item, item, count)) playSound("iputdown");
                else padLootSay("There is no room in there for that.");
            }
            break;
        }
        default:
            break;
        }
    }
    padLootHide();
}

void padHostTrade(const PadTradeOps& ops)
{
    Object* hero = PAD_HERO;
    struct Known {
        Object *item, *owner;
    };
    std::vector<Known> known;
    bool fresh = true;
    std::pair<int, int> price;
    for (;;) {
        if (fresh) {
            fresh = false;
            price = ops.price();
            const double markup = ops.gift ? 1 : ops.markup();
            PadLoot loot;
            loot.mode = 2;
            loot.title = (ops.gift ? "Sharing with " : "Trading with ") + thingName(ops.npc);
            loot.mine = ops.gift ? "YOUR BAG, TAP TO GIVE" : "YOUR BAG, TAP TO SELL";
            loot.carried = heroWeight();
            loot.limit = heroLimit();
            loot.gift = ops.gift;
            loot.ask = price.first;
            loot.offer = price.second;
            known.clear();
            Object* owners[4] = { ops.theirs, ops.npc, ops.mine, hero };
            for (int k = 0; k < 4; k++) {
                bool table = k == 0 || k == 2;
                Inventory* bag = &(owners[k]->data.inventory);
                for (int i = 0; i < bag->length; i++) {
                    Object* o = bag->items[i].item;
                    if (isSecret(o)) continue;
                    PadThing t = thingOf(o, bag->items[i].quantity);
                    t.id = static_cast<int>(known.size());
                    t.picked = table;
                    if (k < 2) compareWithWorn(t, o);
                    if (k < 2 && !isMoney(o) && !ops.gift) {
                        // What they want for it, not what it is worth.
                        t.value = static_cast<int>(t.value * markup + 0.5);
                        for (PadFact& fact : t.facts) {
                            if (fact.first == "Value") fact = { "Price", "$" + std::to_string(t.value) + (t.count > 1 ? " each" : "") };
                        }
                    }
                    if (table) t.slot = k == 0 ? (ops.gift ? "TAKING" : "BUYING") : (ops.gift ? "GIVING" : "SELLING");
                    if (isMoney(o) && k == 2 && !ops.gift) t.slot = "PAYING";
                    t.actions.push_back({ table ? PadLootWish::kUnpick : PadLootWish::kPick, table ? "PUT BACK" : k == 1 ? (ops.gift ? "TAKE" : "BUY") : isMoney(o) && !ops.gift ? "PAY" : ops.gift ? "GIVE" : "SELL" });
                    known.push_back({ o, owners[k] });
                    loot.side[k / 2].push_back(t);
                }
            }
            padLootShow(loot);
        }
        padHostPump();
        if (PAD_QUIT) break;
        PadLootWish wish;
        if (!padLootWish(&wish)) continue;
        fresh = true;
        if (wish.what == PadLootWish::kClose) break;
        const Known* thing = wish.thing >= 0 && wish.thing < static_cast<int>(known.size()) ? &known[wish.thing] : nullptr;
        auto caps = [](Object* owner) -> Object* {
            Inventory* bag = &(owner->data.inventory);
            for (int i = 0; i < bag->length; i++) {
                if (isMoney(bag->items[i].item)) return bag->items[i].item;
            }
            return nullptr;
        };
        // Moves up to that many caps, tells how many.
        auto pay = [&](Object* from, Object* to, int count) {
            Object* money = count > 0 ? caps(from) : nullptr;
            if (money == nullptr) return 0;
            count = std::min(count, countOf(from, money));
            return ops.move(from, to, money, count) ? count : 0;
        };
        switch (wish.what) {
        case PadLootWish::kPick:
        case PadLootWish::kUnpick:
            if (thing != nullptr) {
                Object* to = thing->owner == hero ? ops.mine : thing->owner == ops.mine ? hero : thing->owner == ops.npc ? ops.theirs : ops.npc;
                int count = std::max(1, std::min(wish.count, countOf(thing->owner, thing->item)));
                if (ops.move(thing->owner, to, thing->item, count)) playSound(wish.what == PadLootWish::kPick ? "iputdown" : "ipickup1");
                else padLootSay("That can't be traded.");
            }
            break;
        case PadLootWish::kEven: {
            // Caps already on the table go back first.
            int lack = price.first - price.second;
            if (lack > 0) {
                pay(ops.theirs, ops.npc, lack);
                price = ops.price();
                lack = price.first - price.second;
                int paid = pay(hero, ops.mine, lack);
                if (paid < lack) padLootSay("You are $" + std::to_string(lack - paid) + " short, even with all your caps.");
                else padLootSay("An even deal. Tap TRADE.");
            } else if (lack < 0) {
                pay(ops.mine, hero, -lack);
                price = ops.price();
                lack = price.first - price.second;
                if (lack < 0) pay(ops.npc, ops.theirs, -lack);
                price = ops.price();
                lack = price.first - price.second;
                if (lack < 0) padLootSay("They have no more caps. You give $" + std::to_string(-lack) + " too much.");
                else padLootSay("An even deal. Tap TRADE.");
            }
            playSound("ipickup1");
            break;
        }
        case PadLootWish::kDeal: {
            if (price.first == 0 && price.second == 0 && ops.theirs->data.inventory.length == 0 && ops.mine->data.inventory.length == 0) {
                padLootSay("Tap things on both sides first.");
                break;
            }
            int heavy = ops.weigh(ops.theirs), room = heroLimit() - heroWeight();
            if (heavy > 0 && heavy > room) {
                padLootSay("Too heavy: you can carry " + std::to_string(std::max(0, room)) + " lbs more, this is " + std::to_string(heavy) + ".");
                break;
            }
            if (!ops.gift && price.first > price.second) {
                padLootSay("Not enough: they want $" + std::to_string(price.first - price.second) + " more." + (caps(hero) != nullptr ? " EVEN OUT adds your caps." : " Offer more things."));
                break;
            }
            if (ops.deal()) {
                playSound("ipickup1");
                padLootSay(ops.gift ? "Done." : "That's a good trade.");
            } else padLootSay(ops.gift ? "They can't carry that much." : ops.mine->data.inventory.length == 0 ? "You have to offer something too." : "They don't want that deal.");
            break;
        }
        default:
            break;
        }
    }
    padLootHide();
}

} // namespace fallout
