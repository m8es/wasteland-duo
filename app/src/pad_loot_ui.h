// The loot window: two bags side by side, made for fingers. Part of pad.cc,
// inside its nameless namespace. The hosts fill it (pad_loot.h) and carry out
// what the player wishes.

    enum LootKnob { kLootClose = 1,
        kLootAll,
        kLootNear,
        kLootBack,
        kLootSort,
        kLootFilter, // and the five after it
        kLootDo = 20,
        kLootOpen,
        kLootAway,
        kLootLess,
        kLootMore,
        kLootHalf,
        kLootWhole,
        kLootSlide,
        kLootBar, // and the one after it: the scroll bars
        kLootEven = 40,
        kLootDeal,
        kLootAct = 50 }; // and those after it: what can be done with a thing

    struct LootButton {
        int id;
        SDL_FRect r;
        std::string words = "";
    };

    struct LootPicture {
        SDL_Texture* texture = nullptr;
        int w = 0, h = 0;
    };

    const char* const kLootKinds[6] = { "ALL", "WEAPONS", "ARMOR", "FOOD & HEALTH", "MISC", "JUNK" };
    const char* const kLootSorts[4] = { "WORTH PER LB", "WORTH", "HEAVIEST", "NAME" };

    struct LootView {
        bool open = false;
        PadLoot loot;
        std::vector<int> order[2]; // places in loot.side[n], as shown
        std::vector<SDL_FRect> cards[2];
        SDL_FRect panel[2] = {};
        float scroll[2] = { 0, 0 }, tall[2] = { 0, 0 }, speed[2] = { 0, 0 };
        Uint32 at = 0;
        std::vector<LootButton> buttons;
        std::vector<PadLootWish> wishes;
        int filter = 0, sort = 0;
        std::string words;
        Uint32 wordsUntil = 0;

        // The finger.
        bool down = false, dragging = false, stopped = false;
        SDL_FingerID finger = 0;
        int button = 0, side = -1, card = -1;
        float x = 0, y = 0, lastY = 0;
        Uint32 downAt = 0, moveAt = 0;

        // One thing up close.
        bool close = false;
        int closeSide = 0, amount = 1;
        PadThing thing;
        SDL_FRect slide = {};
    } lv;

    const float kCloseY = 26, kCloseH = 428;

    bool lootOpen() { return lv.open; }

    std::vector<std::pair<int, LootPicture>> lootPictures;

    float lootScore(const PadThing& t) { return static_cast<float>(t.value) / std::max(0.25f, static_cast<float>(t.weight)); }

    void lootArrange()
    {
        for (int side = 0; side < 2; side++) {
            lv.order[side].clear();
            const std::vector<PadThing>& all = lv.loot.side[side];
            for (size_t i = 0; i < all.size(); i++) {
                if (lv.filter == 0 || all[i].kind == lv.filter || (lv.loot.mode == 1 && side == 0) || all[i].picked) lv.order[side].push_back(static_cast<int>(i));
            }
            std::stable_sort(lv.order[side].begin(), lv.order[side].end(), [&](int a, int b) {
                const PadThing &p = all[a], &q = all[b];
                if (lv.loot.mode == 1 && side == 0) return false;
                if (p.picked != q.picked) return p.picked;
                if (lv.sort == 1) return p.value * p.count > q.value * q.count;
                if (lv.sort == 2) return p.weight * p.count > q.weight * q.count;
                if (lv.sort == 3) return p.name < q.name;
                return lootScore(p) > lootScore(q);
            });
        }
    }

    LootPicture lootPicture(SDL_Renderer* r, int fid)
    {
        for (const auto& known : lootPictures) {
            if (known.first == fid) return known.second;
        }
        LootPicture p;
        std::vector<unsigned int> pixels;
        if (padHostPicture(fid, &p.w, &p.h, &pixels) && p.w > 0 && p.h > 0) {
            p.texture = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, p.w, p.h);
            if (p.texture != nullptr) {
                SDL_UpdateTexture(p.texture, nullptr, pixels.data(), p.w * 4);
                SDL_SetTextureBlendMode(p.texture, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(p.texture, SDL_ScaleModeLinear);
            }
        }
        lootPictures.push_back({ fid, p });
        return p;
    }

    void lootDrawPicture(SDL_Renderer* r, int fid, const SDL_FRect& room)
    {
        LootPicture p = lootPicture(r, fid);
        if (p.texture == nullptr) return;
        float k = std::min(std::min(room.w / p.w, room.h / p.h), 2.2f * unit);
        SDL_FRect to = { room.x + (room.w - p.w * k) / 2, room.y + (room.h - p.h * k) / 2, p.w * k, p.h * k };
        SDL_RenderCopyF(r, p.texture, nullptr, &to);
    }

    void lootWish(PadLootWish::What what, int thing = -1, int count = 0)
    {
        PadLootWish wish;
        wish.what = what;
        wish.thing = thing;
        wish.count = count;
        lv.wishes.push_back(wish);
    }

    const PadThing* lootCard(int side, int card)
    {
        if (side < 0 || card < 0 || card >= static_cast<int>(lv.order[side].size())) return nullptr;
        return &lv.loot.side[side][lv.order[side][card]];
    }

    float lootBarSize(int side)
    {
        const SDL_FRect& p = lv.panel[side];
        return std::max(46 * unit, p.h * std::min(1.0f, p.h / std::max(1.0f, lv.tall[side] + 12 * unit)));
    }

    void lootSlide(float x)
    {
        float k = (x - lv.slide.x) / std::max(1.0f, lv.slide.w);
        lv.amount = std::min(std::max(static_cast<int>(1 + k * (lv.thing.count - 1) + 0.5f), 1), lv.thing.count);
    }

    // The finger on a scroll bar goes straight to that place.
    void lootBar(int side, float y)
    {
        const SDL_FRect& p = lv.panel[side];
        float most = std::max(0.0f, lv.tall[side] - (p.h - 12 * unit)), bar = lootBarSize(side);
        lv.speed[side] = 0;
        lv.scroll[side] = most * std::min(std::max((y - p.y - bar / 2) / std::max(1.0f, p.h - bar), 0.0f), 1.0f);
    }

    void lootRoll(float x, float y, float by)
    {
        int side = inside(lv.panel[0], x, y) && lv.loot.mode != 1 ? 0 : 1;
        lv.speed[side] = 0;
        lv.scroll[side] += by;
    }

    // One step back, for a controller or a keyboard.
    void lootBack()
    {
        if (lv.close) lv.close = false;
        else lootWish(lv.loot.inside ? PadLootWish::kBack : PadLootWish::kClose);
    }

    void lootDown(SDL_FingerID id, float x, float y)
    {
        if (lv.down) return;
        lv.down = true;
        lv.finger = id;
        lv.dragging = false;
        lv.x = x;
        lv.y = lv.lastY = y;
        lv.downAt = lv.moveAt = SDL_GetTicks();
        lv.button = 0;
        lv.side = lv.card = -1;
        for (const LootButton& b : lv.buttons) {
            if (inside(b.r, x, y, 3 * unit)) lv.button = b.id;
        }
        if (lv.button != 0) {
            padPhoneBump(0);
            if (lv.button == kLootSlide) lootSlide(x);
            if (lv.button == kLootBar || lv.button == kLootBar + 1) lootBar(lv.button - kLootBar, y);
            return;
        }
        if (lv.close) return;
        for (int side = 0; side < 2; side++) {
            if (!inside(lv.panel[side], x, y)) continue;
            lv.side = side;
            lv.stopped = fabsf(lv.speed[side]) > 60 * unit;
            lv.speed[side] = 0;
            if (lv.stopped) continue;
            for (size_t i = 0; i < lv.cards[side].size(); i++) {
                if (inside(lv.cards[side][i], x, y)) lv.card = static_cast<int>(i);
            }
        }
    }

    void lootMove(SDL_FingerID id, float x, float y)
    {
        if (!lv.down || id != lv.finger) return;
        if (lv.button == kLootSlide) {
            lootSlide(x);
            return;
        }
        if (lv.button == kLootBar || lv.button == kLootBar + 1) {
            lootBar(lv.button - kLootBar, y);
            return;
        }
        if (lv.side < 0 || lv.close) return;
        if (!lv.dragging && fabsf(y - lv.y) > kSlop * unit) {
            lv.dragging = true;
            lv.card = -1;
            lv.lastY = y;
        }
        if (!lv.dragging) return;
        Uint32 now = SDL_GetTicks();
        float dy = lv.lastY - y, dt = std::max(1u, now - lv.moveAt) / 1000.0f;
        lv.scroll[lv.side] += dy;
        lv.speed[lv.side] = lv.speed[lv.side] * 0.6f + dy / dt * 0.4f;
        lv.lastY = y;
        lv.moveAt = now;
    }

    void lootLook(int side, const PadThing& thing)
    {
        lv.close = true;
        lv.closeSide = side;
        lv.thing = thing;
        lv.amount = lv.loot.mode == 0 || thing.picked ? thing.count : 1;
        lv.card = -1;
    }

    void lootUp(SDL_FingerID id, float x, float y)
    {
        if (!lv.down || id != lv.finger) return;
        lv.down = false;
        if (lv.button != 0) {
            int button = lv.button;
            lv.button = 0;
            bool still = false;
            for (const LootButton& b : lv.buttons) {
                if (b.id == button && inside(b.r, x, y, 12 * unit)) still = true;
            }
            if (button == kLootBar || button == kLootBar + 1 || button == kLootSlide) return;
            if (!still) return;
            if (button >= kLootAct && button - kLootAct < static_cast<int>(lv.thing.actions.size())) {
                lootWish(static_cast<PadLootWish::What>(lv.thing.actions[button - kLootAct].first), lv.thing.id, lv.amount);
                lv.close = false;
                return;
            }
            if (button >= kLootFilter && button < kLootFilter + 6) {
                lv.filter = button - kLootFilter;
                lv.scroll[0] = lv.scroll[1] = 0;
                lootArrange();
                return;
            }
            PadLootWish wish;
            switch (button) {
            case kLootClose: lootWish(PadLootWish::kClose); break;
            case kLootEven: lootWish(PadLootWish::kEven); break;
            case kLootDeal: lootWish(PadLootWish::kDeal); break;
            case kLootNear: lootWish(PadLootWish::kNear); break;
            case kLootBack: lootWish(PadLootWish::kBack); break;
            case kLootSort:
                lv.sort = (lv.sort + 1) % 4;
                lv.scroll[0] = lv.scroll[1] = 0;
                lootArrange();
                break;
            case kLootAll:
                // The best for its weight first, whatever the order shown.
                wish.what = PadLootWish::kTakeAll;
                for (int i : lv.order[0]) wish.things.push_back(i);
                std::stable_sort(wish.things.begin(), wish.things.end(), [](int a, int b) { return lootScore(lv.loot.side[0][a]) > lootScore(lv.loot.side[0][b]); });
                for (int& i : wish.things) i = lv.loot.side[0][i].id;
                lv.wishes.push_back(wish);
                break;
            case kLootLess: lv.amount = std::max(1, lv.amount - 1); break;
            case kLootMore: lv.amount = std::min(lv.thing.count, lv.amount + 1); break;
            case kLootHalf: lv.amount = std::max(1, lv.thing.count / 2); break;
            case kLootWhole: lv.amount = lv.thing.count; break;
            case kLootAway: lv.close = false; break;
            case kLootDo:
                lootWish(lv.closeSide == 0 ? PadLootWish::kTake : PadLootWish::kPut, lv.thing.id, lv.amount);
                lv.close = false;
                break;
            case kLootOpen:
                lootWish(lv.closeSide == 0 ? PadLootWish::kOpenThere : PadLootWish::kOpenMine, lv.thing.id);
                lv.close = false;
                break;
            }
            return;
        }
        if (lv.close) {
            // Beside the close-up: back to the bags.
            SDL_FRect all = { picture.x + (picture.w - 440 * unit) / 2, picture.y + kCloseY * unit, 440 * unit, kCloseH * unit };
            if (SDL_GetTicks() - lv.downAt < kHoldMs && !inside(all, x, y)) lv.close = false;
            return;
        }
        if (lv.dragging) {
            if (SDL_GetTicks() - lv.moveAt > 70) lv.speed[lv.side] = 0;
            return;
        }
        if (const PadThing* thing = lootCard(lv.side, lv.card)) {
            padPhoneBump(0);
            if (lv.loot.mode == 1 && thing->empty) {
                // An empty slot shows what would fit there.
                lv.filter = thing->kind;
                lv.scroll[1] = 0;
                lootArrange();
            } else if (lv.loot.mode == 1 || (lv.loot.mode == 2 && !thing->picked && thing->count > 1)) {
                lootLook(lv.side, *thing);
            } else if (lv.loot.mode == 2) {
                lootWish(thing->picked ? PadLootWish::kUnpick : PadLootWish::kPick, thing->id, thing->count);
            } else lootWish(lv.side == 0 ? PadLootWish::kTake : PadLootWish::kPut, thing->id, thing->count);
        }
        lv.card = -1;
    }

    void lootButton(SDL_Renderer* r, int id, const SDL_FRect& b, const std::string& words, float size, bool on, bool quiet = false)
    {
        bool down = lv.down && lv.button == id;
        SDL_Color back = down || on ? SDL_Color { 214, 150, 48, 255 } : quiet ? SDL_Color { 34, 32, 22, 255 } : SDL_Color { 62, 55, 34, 255 };
        SDL_Color ink = down || on ? SDL_Color { 24, 18, 6, 255 } : kInk;
        box(r, kIconDisc, b, 7 * unit, back);
        box(r, kIconRing, b, 7 * unit, kEdge);
        float wide = textWidth(words.c_str(), size);
        if (wide > b.w - 10 * unit) {
            size *= (b.w - 10 * unit) / wide;
            wide = b.w - 10 * unit;
        }
        text(r, words.c_str(), b.x + (b.w - wide) / 2, b.y + (b.h - size) / 2, size, ink);
        lv.buttons.push_back({ id, b, words });
    }

    void lootDrawCard(SDL_Renderer* r, const PadThing& t, const SDL_FRect& c, bool down)
    {
        box(r, kIconDisc, c, 7 * unit, down ? SDL_Color { 120, 88, 36, 255 } : t.picked ? SDL_Color { 84, 66, 26, 255 } : SDL_Color { 40, 37, 26, 255 });
        if (t.picked || t.held) box(r, kIconRing, c, 7 * unit, { 236, 180, 80, 255 });
        if (t.empty) {
            if (!t.slot.empty()) text(r, t.slot.c_str(), c.x + 6 * unit, c.y + 4 * unit, 13 * unit, t.picked ? SDL_Color { 255, 214, 120, 255 } : SDL_Color { 176, 166, 138, 255 });
            text(r, t.name.c_str(), c.x + (c.w - textWidth(t.name.c_str(), 15.5f * unit)) / 2, c.y + c.h / 2 - 8 * unit, 15.5f * unit, { 120, 113, 92, 255 });
            return;
        }
        lootDrawPicture(r, t.fid, { c.x + 6 * unit, c.y + 5 * unit, c.w - 12 * unit, 58 * unit });
        SDL_Color white = { 236, 230, 212, 255 }, dim = { 176, 166, 138, 255 };
        if (!t.amount.empty()) {
            float s = 16 * unit, w = textWidth(t.amount.c_str(), s);
            SDL_FRect b = { c.x + c.w - w - 11 * unit, c.y + 4 * unit, w + 7 * unit, s + 2 * unit };
            box(r, kIconDisc, b, 5 * unit, { 16, 15, 10, 225 });
            text(r, t.amount.c_str(), b.x + 3.5f * unit, b.y + unit, s, white);
        }
        float s = 15.5f * unit, w = textWidth(t.name.c_str(), s), room = c.w - 10 * unit;
        if (w > room) {
            s = std::max(11.5f * unit, s * room / w);
            w = textWidth(t.name.c_str(), s);
        }
        std::string name = t.name;
        while (w > room && name.size() > 4) {
            name = name.substr(0, name.size() - 1);
            w = textWidth((name + "...").c_str(), s);
            if (w <= room) name += "...";
        }
        text(r, name.c_str(), c.x + (c.w - w) / 2, c.y + 65 * unit + (15.5f * unit - s) / 2, s, kInk);
        if (!t.slot.empty()) text(r, t.slot.c_str(), c.x + 6 * unit, c.y + 4 * unit, 13 * unit, t.picked ? SDL_Color { 255, 214, 120, 255 } : SDL_Color { 176, 166, 138, 255 });
        if (t.better != 0) {
            // Better or worse than what is worn.
            SDL_FRect b = { c.x + 4 * unit, c.y + (t.slot.empty() ? 4 : 20) * unit, 20 * unit, 20 * unit };
            box(r, kIconDisc, b, 10 * unit, t.better > 0 ? SDL_Color { 60, 130, 56, 255 } : SDL_Color { 140, 50, 36, 255 });
            const char* sign = t.better > 0 ? "+" : "-";
            text(r, sign, b.x + (b.w - textWidth(sign, 20 * unit)) / 2, b.y - unit, 20 * unit, white);
        }
        std::string info = t.heavy + "   $" + std::to_string(t.value * t.count);
        float i = 12.5f * unit;
        text(r, info.c_str(), c.x + (c.w - textWidth(info.c_str(), i)) / 2, c.y + 83 * unit, i, dim);
    }

    void lootDrawClose(SDL_Renderer* r)
    {
        const PadThing& t = lv.thing;
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 150);
        SDL_RenderFillRectF(r, &picture);
        SDL_FRect b = { picture.x + (picture.w - 440 * unit) / 2, picture.y + kCloseY * unit, 440 * unit, kCloseH * unit };
        box(r, kIconDisc, b, 12 * unit, { 24, 23, 16, 255 });
        box(r, kIconRing, b, 12 * unit, kEdge);
        SDL_FRect pic = { b.x + 12 * unit, b.y + 12 * unit, 150 * unit, 110 * unit };
        box(r, kIconDisc, pic, 8 * unit, { 44, 41, 29, 255 });
        lootDrawPicture(r, t.fid, { pic.x + 6 * unit, pic.y + 6 * unit, pic.w - 12 * unit, pic.h - 12 * unit });
        float left = pic.x + pic.w + 14 * unit, wide = b.x + b.w - left - 12 * unit, y = b.y + 12 * unit;
        SDL_Color white = { 236, 230, 212, 255 }, dim = { 176, 166, 138, 255 };
        float s = std::min(24 * unit, 24 * unit * wide / std::max(1.0f, textWidth(t.name.c_str(), 24 * unit)));
        text(r, t.name.c_str(), left, y, s, kInk);
        y += 29 * unit;
        float line = 17 * unit, second = left + 90 * unit, third = second + (wide - 90 * unit) * 0.5f;
        if (!t.versus.empty()) {
            text(r, "THIS", second, y, 13 * unit, kInk);
            std::string worn = "YOURS: " + t.versus;
            while (worn.size() > 6 && textWidth(worn.c_str(), 13 * unit) > b.x + b.w - third - 6 * unit) worn.pop_back();
            text(r, worn.c_str(), third, y, 13 * unit, dim);
            y += 15 * unit;
        }
        for (const PadFact& fact : t.facts) {
            if (y > b.y + 196 * unit) break;
            SDL_Color ink = fact.better > 0 ? SDL_Color { 130, 220, 110, 255 } : fact.better < 0 ? SDL_Color { 255, 128, 100, 255 } : white;
            text(r, fact.first.c_str(), left, y, 15.5f * unit, dim);
            float size = 15.5f * unit, room = (fact.other.empty() ? b.x + b.w - 8 * unit : third - 4 * unit) - second, w = textWidth(fact.second.c_str(), size);
            text(r, fact.second.c_str(), second, y, w > room ? size * room / w : size, ink);
            if (!fact.other.empty()) {
                room = b.x + b.w - 8 * unit - third;
                w = textWidth(fact.other.c_str(), size);
                text(r, fact.other.c_str(), third, y, w > room ? size * room / w : size, dim);
            }
            y += line;
        }
        y = std::max(y, pic.y + pic.h) + 8 * unit;
        const int acts = static_cast<int>(t.actions.size()), rows = lv.loot.mode == 0 ? 1 : (acts + 1 + 2) / 3;
        float low = b.y + b.h - (54 + (rows - 1) * 48) * unit, bottom = low - (t.count > 1 ? 58 : 4) * unit, h = 15 * unit;
        std::vector<std::string> lines = wrap(plain(t.words), b.w - 28 * unit, h);
        for (const std::string& l : lines) {
            if (y + h > bottom) break;
            text(r, l.c_str(), b.x + 14 * unit, y, h, white);
            y += h * 1.1f;
        }
        lv.slide = { 0, 0, 0, 0 };
        if (t.count > 1) {
            float row = low - 50 * unit;
            lootButton(r, kLootLess, { b.x + 12 * unit, row, 40 * unit, 38 * unit }, "-", 26 * unit, false);
            lootButton(r, kLootMore, { b.x + b.w - 166 * unit, row, 40 * unit, 38 * unit }, "+", 24 * unit, false);
            lootButton(r, kLootHalf, { b.x + b.w - 120 * unit, row, 50 * unit, 38 * unit }, "HALF", 16 * unit, false);
            lootButton(r, kLootWhole, { b.x + b.w - 64 * unit, row, 52 * unit, 38 * unit }, "ALL", 16 * unit, false);
            lv.slide = { b.x + 72 * unit, row, b.w - 258 * unit, 38 * unit };
            SDL_FRect bar = { lv.slide.x, row + 16 * unit, lv.slide.w, 6 * unit };
            box(r, kIconDisc, bar, 3 * unit, { 80, 72, 46, 255 });
            float at = lv.slide.x + lv.slide.w * (lv.amount - 1) / std::max(1, t.count - 1);
            box(r, kIconDisc, { bar.x, bar.y, at - bar.x, bar.h }, 3 * unit, { 214, 150, 48, 255 });
            box(r, kIconDisc, { at - 13 * unit, row + 6 * unit, 26 * unit, 26 * unit }, 13 * unit, { 236, 190, 90, 255 });
            lv.buttons.push_back({ kLootSlide, { lv.slide.x - 10 * unit, row, lv.slide.w + 20 * unit, 38 * unit } });
        }
        if (lv.loot.mode != 0) {
            float w = (b.w - 24 * unit - 2 * 8 * unit) / 3;
            for (int i = 0; i <= acts; i++) {
                SDL_FRect at = { b.x + 12 * unit + (i % 3) * (w + 8 * unit), low + (i / 3) * 48 * unit, w, 42 * unit };
                if (i == acts) {
                    at.x = b.x + b.w - 12 * unit - w;
                    lootButton(r, kLootAway, at, "BACK", 19 * unit, false);
                    break;
                }
                std::string words = t.actions[i].second;
                int what = t.actions[i].first & 255;
                if (t.count > 1 && (what == PadLootWish::kDrop || what == PadLootWish::kPick || what == PadLootWish::kUnpick || what == PadLootWish::kPutIn || what == PadLootWish::kTakeOut)) words += lv.amount == t.count ? " ALL " + std::to_string(t.count) : " " + std::to_string(lv.amount);
                lootButton(r, kLootAct + i, at, words, 19 * unit, i == 0);
            }
            return;
        }
        std::string act = lv.closeSide == 0 ? "TAKE" : "PUT IN";
        if (t.count > 1) act += lv.amount == t.count ? " ALL " + std::to_string(t.count) : " " + std::to_string(lv.amount);
        float row = b.y + b.h - 54 * unit, w = (b.w - 24 * unit - (t.container ? 16 : 8) * unit) / (t.container ? 3 : 2);
        lootButton(r, kLootDo, { b.x + 12 * unit, row, w, 42 * unit }, act, 20 * unit, true);
        if (t.container) lootButton(r, kLootOpen, { b.x + 20 * unit + w, row, w, 42 * unit }, "LOOK INSIDE", 18 * unit, false);
        lootButton(r, kLootAway, { b.x + b.w - 12 * unit - w, row, w, 42 * unit }, "BACK", 20 * unit, false);
    }

    void drawLoot(SDL_Renderer* r)
    {
        Uint32 now = SDL_GetTicks();
        float dt = std::min(50u, now - lv.at) / 1000.0f;
        lv.at = now;
        if (lv.down && !lv.dragging && !lv.close && lv.card >= 0 && now - lv.downAt >= kHoldMs) {
            if (const PadThing* thing = lootCard(lv.side, lv.card)) {
                padPhoneBump(1);
                lootLook(lv.side, *thing);
            }
        }
        lv.buttons.clear();
        SDL_Color white = { 236, 230, 212, 255 }, dim = { 176, 166, 138, 255 };
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(r, 20, 19, 14, 255);
        SDL_RenderFillRect(r, nullptr);
        const float x0 = picture.x + 8 * unit, x1 = picture.x + picture.w - 8 * unit, y0 = picture.y, wide = x1 - x0;
        float right = x1;
        auto top = [&](int id, float w, const char* words, bool on) {
            right -= w * unit;
            lootButton(r, id, { right, y0 + 6 * unit, w * unit, 34 * unit }, words, 18 * unit, on);
            right -= 8 * unit;
        };
        top(kLootClose, 96, "CLOSE", false);
        if (lv.loot.bodies > 1) top(kLootNear, 150, lv.loot.near ? "ONLY THIS ONE" : ("ALL " + std::to_string(lv.loot.bodies) + " BODIES").c_str(), false);
        if (lv.loot.inside) top(kLootBack, 96, "< BACK", false);
        float s = 25 * unit, w = textWidth(lv.loot.title.c_str(), s);
        if (w > right - x0) s *= (right - x0) / w;
        const int mode = lv.loot.mode;
        text(r, lv.loot.title.c_str(), x0 + 2 * unit, y0 + 8 * unit + (25 * unit - s) / 2, s, kInk);

        // What is shown, and in which order.
        const float sortW = 150 * unit, chip = (wide - sortW - 6 * 6 * unit) / 6;
        for (int i = 0; i < 6; i++) lootButton(r, kLootFilter + i, { x0 + i * (chip + 6 * unit), y0 + 46 * unit, chip, 28 * unit }, kLootKinds[i], 15 * unit, lv.filter == i, true);
        lootButton(r, kLootSort, { x1 - sortW, y0 + 46 * unit, sortW, 28 * unit }, std::string("SORT: ") + kLootSorts[lv.sort], 15 * unit, false, true);

        const float gap = 6 * unit, pt = y0 + 98 * unit, pb = y0 + (viewH - 52) * unit;
        const float left = mode == 1 ? 138 * unit : (wide - 10 * unit) * 0.59f;
        lv.panel[0] = { x0, pt, left, pb - pt };
        lv.panel[1] = { x0 + left + 10 * unit, pt, wide - left - 10 * unit, pb - pt };
        const char* hint = mode == 1 ? "EQUIPPED" : lv.loot.side[0].empty() ? "" : mode == 2 ? "THEIR GOODS, TAP TO BUY" : "TAP TO TAKE, HOLD FOR MORE";
        text(r, hint, lv.panel[0].x + 2 * unit, pt - 20 * unit, 15 * unit, dim);
        text(r, lv.loot.mine.c_str(), lv.panel[1].x + 2 * unit, pt - 20 * unit, 15 * unit, dim);
        for (int side = 0; side < 2; side++) {
            const SDL_FRect& p = lv.panel[side];
            box(r, kIconDisc, p, 8 * unit, { 28, 26, 19, 255 });
            int columns = mode == 1 ? (side == 0 ? 1 : 4) : side == 0 ? 3 : 2, n = static_cast<int>(lv.order[side].size());
            const bool barred = !(mode == 1 && side == 0);
            float h = 101 * unit, room = p.h - 2 * gap, card = (p.w - (barred ? 20 * unit : 0) - (columns + 1) * gap) / columns;
            lv.tall[side] = ((n + columns - 1) / columns) * (h + gap) - gap;
            float most = std::max(0.0f, lv.tall[side] - room);
            if (!(lv.down && lv.dragging && lv.side == side)) {
                lv.scroll[side] += lv.speed[side] * dt;
                lv.speed[side] *= expf(-dt / 0.3f);
                if (fabsf(lv.speed[side]) < 12 * unit) lv.speed[side] = 0;
                // Pulled past the end it comes back.
                float at = std::min(std::max(lv.scroll[side], 0.0f), most);
                if (at != lv.scroll[side]) {
                    lv.speed[side] *= 0.5f;
                    lv.scroll[side] += (at - lv.scroll[side]) * std::min(1.0f, dt * 14);
                    if (fabsf(at - lv.scroll[side]) < unit) lv.scroll[side] = at;
                }
            } else {
                lv.scroll[side] = std::min(std::max(lv.scroll[side], -40 * unit), most + 40 * unit);
            }
            lv.cards[side].clear();
            SDL_Rect clip = { static_cast<int>(p.x), static_cast<int>(p.y + 2 * unit), static_cast<int>(p.w), static_cast<int>(p.h - 4 * unit) };
            SDL_RenderSetClipRect(r, &clip);
            for (int i = 0; i < n; i++) {
                SDL_FRect c = { p.x + gap + (i % columns) * (card + gap), p.y + gap + (i / columns) * (h + gap) - lv.scroll[side], card, h };
                lv.cards[side].push_back(c);
                if (c.y > p.y + p.h || c.y + c.h < p.y) continue;
                lootDrawCard(r, lv.loot.side[side][lv.order[side][i]], c, lv.down && lv.side == side && lv.card == i);
            }
            SDL_RenderSetClipRect(r, nullptr);
            if (n == 0) {
                const char* words = lv.loot.side[side].empty() ? (side == 0 ? (mode == 2 ? "Nothing for sale" : "Nothing left here") : lv.loot.inside ? "Nothing in there" : "Your bag is empty") : "None of this kind";
                text(r, words, p.x + (p.w - textWidth(words, 18 * unit)) / 2, p.y + p.h / 2 - 12 * unit, 18 * unit, dim);
            }
            if (most > 0 && barred) {
                // Wide enough for a thumb.
                float bar = lootBarSize(side);
                SDL_FRect track = { p.x + p.w - 20 * unit, p.y + 4 * unit, 16 * unit, p.h - 8 * unit };
                box(r, kIconDisc, track, 8 * unit, { 44, 41, 29, 255 });
                SDL_FRect b = { track.x, p.y + 4 * unit + (track.h - bar) * std::min(std::max(lv.scroll[side] / most, 0.0f), 1.0f), track.w, bar };
                box(r, kIconDisc, b, 8 * unit, lv.down && lv.button == kLootBar + side ? SDL_Color { 236, 180, 80, 255 } : SDL_Color { 176, 132, 58, 255 });
                lv.buttons.push_back({ kLootBar + side, { track.x - 2 * unit, p.y, track.w + 6 * unit, p.h } });
            }
        }

        const float by = y0 + (viewH - 45) * unit;
        float noteX = x0;
        float noteRoom = lv.panel[1].x - 8 * unit;
        if (mode == 2) {
            int lack = lv.loot.ask - lv.loot.offer;
            bool any = lv.loot.ask != 0 || lv.loot.offer != 0, fair = lv.loot.gift || (any && lack <= 0 && lv.loot.offer > 0);
            lootButton(r, kLootDeal, { x0, by, 96 * unit, 38 * unit }, lv.loot.gift ? "HAND OVER" : "TRADE", 21 * unit, fair);
            noteX += 104 * unit;
            if (!lv.loot.gift) {
                lootButton(r, kLootEven, { noteX, by, 92 * unit, 38 * unit }, "EVEN OUT", 18 * unit, any && lack != 0);
                noteX += 100 * unit;
                if (lv.wordsUntil <= now) {
                    std::string sums = "You pay $" + std::to_string(lv.loot.ask) + ", you offer $" + std::to_string(lv.loot.offer);
                    std::string rest = !any ? "Tap things on both sides" : lack > 0 ? "They want $" + std::to_string(lack) + " more" : lack < 0 ? "You give $" + std::to_string(-lack) + " too much" : "An even deal";
                    text(r, sums.c_str(), noteX, by + 2 * unit, 15 * unit, white);
                    text(r, rest.c_str(), noteX, by + 20 * unit, 15 * unit, lack > 0 ? SDL_Color { 255, 128, 100, 255 } : SDL_Color { 150, 230, 140, 255 });
                }
            }
        } else if (mode == 1) {
            noteRoom = x0 + wide * 0.56f;
            if (lv.wordsUntil <= now) text(r, lv.loot.stats.c_str(), x0 + 2 * unit, by + 10 * unit, 17 * unit, white);
        } else if (!lv.loot.steal && !lv.order[0].empty()) {
            std::string words = lv.filter == 0 ? "TAKE ALL" : std::string("TAKE ALL ") + kLootKinds[lv.filter];
            lootButton(r, kLootAll, { x0, by, 190 * unit, 38 * unit }, words, 22 * unit, true);
            noteX += 200 * unit;
        }
        if (lv.wordsUntil > now) {
            float size = 15 * unit, room = noteRoom - noteX;
            std::vector<std::string> lines = wrap(lv.words, room, size);
            for (size_t i = 0; i < lines.size() && i < 2; i++) text(r, lines[i].c_str(), noteX, by + (lines.size() > 1 ? 2 : 11) * unit + i * 17 * unit, size, { 255, 214, 120, 255 });
        } else if (lv.loot.steal) {
            text(r, "Every try can be noticed", x0, by + 10 * unit, 16 * unit, { 255, 160, 110, 255 });
        }
        // What is carried, always in view.
        SDL_FRect p = lv.panel[1];
        if (mode == 1) p = { x0 + wide * 0.58f, p.y, wide * 0.42f, p.h };
        float full = std::min(1.0f, static_cast<float>(lv.loot.carried) / std::max(1, lv.loot.limit));
        std::string words = "CARRYING " + std::to_string(lv.loot.carried) + " OF " + std::to_string(lv.loot.limit) + " LBS";
        text(r, words.c_str(), p.x + 2 * unit, by + 2 * unit, 17 * unit, white);
        SDL_FRect bar = { p.x, by + 24 * unit, p.w, 10 * unit };
        box(r, kIconDisc, bar, 5 * unit, { 58, 53, 36, 255 });
        if (full > 0.02f) box(r, kIconDisc, { bar.x, bar.y, bar.w * full, bar.h }, 5 * unit, full > 0.9f ? SDL_Color { 220, 90, 60, 255 } : SDL_Color { 126, 190, 100, 255 });
        if (lv.close) {
            lv.buttons.clear();
            lootDrawClose(r);
        }
    }

