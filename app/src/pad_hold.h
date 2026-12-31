// Holding a finger on the map: a list in words of everything that can be done
// with what lies there. Included by each host after its own helpers:
//   hold::Facts factsOf(Object*), void doIt(hold::Do, Object*, int skill)

namespace fallout {

namespace {

    struct Choice {
        hold::Do what;
        Object* object;
        int skill;
    };

    void addRow(std::vector<PadRow>* rows, std::vector<Choice>* choices, const std::string& text, hold::Do what, Object* o, int skill = -1, const std::string& more = "")
    {
        rows->push_back({ text, more, 0 });
        choices->push_back({ what, o, skill });
    }

    void addSkill(std::vector<PadRow>* rows, std::vector<Choice>* choices, const char* text, Object* o, int skill)
    {
        addRow(rows, choices, text, hold::kSkill, o, skill, std::to_string(skillOf(skill)) + "%");
    }

    void addObject(std::vector<PadRow>* rows, std::vector<Choice>* choices, Object* o, const hold::Facts& f)
    {
        rows->push_back({ f.name, "", f.enemy ? 3 : f.person ? 2 : 1 });
        choices->push_back({ hold::kNothing, o, -1 });
        bool calm = !isInCombat();
        if (f.hero) {
            if (calm && f.hurt) addSkill(rows, choices, "First Aid", o, SKILL_FIRST_AID);
            if (calm && f.hurt) addSkill(rows, choices, "Doctor", o, SKILL_DOCTOR);
            addRow(rows, choices, f.sneaking ? "Stop sneaking" : "Sneak", hold::kSneak, o, -1, std::to_string(skillOf(SKILL_SNEAK)) + "%");
            addRow(rows, choices, "Use item on myself", hold::kItem, o);
            addRow(rows, choices, "Turn", hold::kTurn, o);
            return;
        }
        auto attack = [&] {
            if (!f.person) return;
            int chance = 0;
            bool can = hitChance(o, &chance);
            addRow(rows, choices, "Attack", hold::kAttack, o, -1, can ? std::to_string(chance) + "%" : "too far");
        };
        if (!calm) attack();
        if (calm && f.talk) addRow(rows, choices, "Talk to", hold::kTalk, o);
        if (f.loot) addRow(rows, choices, "Loot", hold::kLoot, o);
        if (f.take) addRow(rows, choices, "Pick up", hold::kTake, o);
        if (f.use != nullptr) addRow(rows, choices, f.use, f.container ? hold::kTake : hold::kUse, o);
        addRow(rows, choices, "Look at", hold::kLook, o);
        if (calm && f.trade) addRow(rows, choices, "Trade", hold::kSkill, o, SKILL_STEAL);
        else if (calm && f.steal) addSkill(rows, choices, "Steal", o, SKILL_STEAL);
        if (calm && f.locked) addSkill(rows, choices, "Lockpick", o, SKILL_LOCKPICK);
        if (calm && f.hurt) addSkill(rows, choices, "First Aid", o, SKILL_FIRST_AID);
        if (calm && f.hurt) addSkill(rows, choices, "Doctor", o, SKILL_DOCTOR);
        if (calm && f.skills && !f.person) {
            addSkill(rows, choices, "Traps", o, SKILL_TRAPS);
            if (!f.door && !f.container) addSkill(rows, choices, "Science", o, SKILL_SCIENCE);
            if (!f.door && !f.container) addSkill(rows, choices, "Repair", o, SKILL_REPAIR);
        }
        if (f.push) addRow(rows, choices, "Push aside", hold::kPush, o);
        if (f.items) addRow(rows, choices, "Use item on", hold::kItem, o);
        if (calm) attack();
    }

    // Everything a finger covers, the best meant first.
    std::vector<Object*> underFinger(int x, int y)
    {
        std::vector<Object*> found;
        auto add = [&](Object* o) {
            if (o != nullptr && std::find(found.begin(), found.end(), o) == found.end() && !factsOf(o).name.empty()) found.push_back(o);
        };
        Object* walls = nullptr;
        for (int ring = 0; ring <= 14; ring += 7) {
            int points = ring == 0 ? 1 : 12;
            for (int i = 0; i < points; i++) {
                int px = x + static_cast<int>(ring * cos(6.28318 * i / points)), py = y + static_cast<int>(ring * sin(6.28318 * i / points));
                if (px < 1 || py < 1 || px > screenGetWidth() - 2 || py > screenGetHeight() - kBarHeight - 2) continue;
                PAD_POINT(px, py);
                Object* o = objectHere();
                if (o == nullptr) continue;
                hold::Facts f = factsOf(o);
                if (f.person || f.loot || f.take || f.container || f.use != nullptr || f.hero || (f.skills && ring == 0)) add(o);
                else if (ring == 0) walls = o;
            }
        }
        PAD_POINT(x, y);
        // What lies behind something else counts too.
        for (Object* o : smallThings(x, y, 8)) add(o);
        if (found.empty()) add(walls);
        if (found.size() > 6) found.resize(6);
        return found;
    }

} // namespace

void padHostHoldMenu()
{
    int x, y;
    pointerAt(&x, &y);
    if (padHostSpecialPointer() || weaponReady()) padHostCancelPointer();
    armed = false;
    std::vector<Object*> objects = underFinger(x, y);
    const size_t most = 12;
    std::vector<Object*> bodies = bodiesNear(nullptr);
    Object* nearest = nullptr;
    for (Object* o : bodies) {
        if (nearest == nullptr || farFrom(o) < farFrom(nearest)) nearest = o;
    }
    Choice chosen = { hold::kNothing, nullptr, -1 };
    size_t open = 0;
    clockStops(true);
    for (;;) {
        std::vector<PadRow> rows;
        std::vector<Choice> choices;
        std::vector<std::vector<PadRow>> each(objects.size());
        std::vector<std::vector<Choice>> eachDoes(objects.size());
        size_t all = 0;
        for (size_t i = 0; i < objects.size(); i++) {
            addObject(&each[i], &eachDoes[i], objects[i], factsOf(objects[i]));
            all += each[i].size();
        }
        // Several things that don't fit together open one at a time.
        for (size_t i = 0; i < objects.size(); i++) {
            if (all > most && i != open) {
                rows.push_back({ each[i][0].text, "...", 0 });
                choices.push_back({ hold::kOther, objects[i], static_cast<int>(i) });
                continue;
            }
            rows.insert(rows.end(), each[i].begin(), each[i].end());
            choices.insert(choices.end(), eachDoes[i].begin(), eachDoes[i].end());
        }
        rows.push_back({ "The ground here", "", 1 });
        choices.push_back({ hold::kNothing, nullptr, -1 });
        addRow(&rows, &choices, "Walk here", hold::kWalk, nullptr);
        if (nearest != nullptr) addRow(&rows, &choices, "Loot bodies nearby", hold::kLoot, nearest, -1, std::to_string(bodies.size()));
        if (!isInCombat()) addRow(&rows, &choices, "Show names", hold::kNames, nullptr);
        addRow(&rows, &choices, "Cancel", hold::kNothing, nullptr);
        int row = padMenu(rows);
        if (row >= 0 && row < static_cast<int>(choices.size())) chosen = choices[row];
        if (chosen.what != hold::kOther) break;
        open = static_cast<size_t>(chosen.skill);
        chosen = { hold::kNothing, nullptr, -1 };
    }
    clockStops(false);
    PAD_POINT(x, y);
    padHostWalkMode();
    if (chosen.what == hold::kWalk) padWalkTo(x, y);
    else if (chosen.what == hold::kNames) padShowNames();
    else if (chosen.what != hold::kNothing) doIt(chosen.what, chosen.object, chosen.skill);
}

} // namespace fallout
