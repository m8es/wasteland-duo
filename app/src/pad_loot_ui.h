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
        kLootSlide };

    struct LootButton {
        int id;
        SDL_FRect r;
    };

    struct LootPicture {
        SDL_Texture* texture = nullptr;
        int w = 0, h = 0;
    };

    const char* const kLootKinds[6] = { "ALL", "WEAPONS", "AMMO", "HEALING", "ARMOR", "OTHER" };
    const char* const kLootSorts[3] = { "BEST VALUE", "LIGHTEST", "NAME" };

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

    bool lootOpen() { return lv.open; }

    std::vector<std::pair<int, LootPicture>> lootPictures;

    float lootScore(const PadThing& t) { return static_cast<float>(t.value) / std::max(0.25f, static_cast<float>(t.weight)); }

    void lootArrange()
    {
        for (int side = 0; side < 2; side++) {
            lv.order[side].clear();
            const std::vector<PadThing>& all = lv.loot.side[side];
            for (size_t i = 0; i < all.size(); i++) {
                if (lv.filter == 0 || all[i].kind == lv.filter) lv.order[side].push_back(static_cast<int>(i));
            }
            std::stable_sort(lv.order[side].begin(), lv.order[side].end(), [&](int a, int b) {
                const PadThing &p = all[a], &q = all[b];
                if (lv.sort == 1) return p.weight != q.weight ? p.weight < q.weight : p.value > q.value;
                if (lv.sort == 2) return p.name < q.name;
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

    void lootSlide(float x)
    {
        float k = (x - lv.slide.x) / std::max(1.0f, lv.slide.w);
        lv.amount = std::min(std::max(static_cast<int>(1 + k * (lv.thing.count - 1) + 0.5f), 1), lv.thing.count);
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
        lv.amount = thing.count;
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
            if (!still) return;
            if (button >= kLootFilter && button < kLootFilter + 6) {
                lv.filter = button - kLootFilter;
                lv.scroll[0] = lv.scroll[1] = 0;
                lootArrange();
                return;
            }
            PadLootWish wish;
            switch (button) {
            case kLootClose: lootWish(PadLootWish::kClose); break;
            case kLootNear: lootWish(PadLootWish::kNear); break;
            case kLootBack: lootWish(PadLootWish::kBack); break;
            case kLootSort:
                lv.sort = (lv.sort + 1) % 3;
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
            SDL_FRect all = { picture.x + (picture.w - 440 * unit) / 2, picture.y + 60 * unit, 440 * unit, 360 * unit };
            if (SDL_GetTicks() - lv.downAt < kHoldMs && !inside(all, x, y)) lv.close = false;
            return;
        }
        if (lv.dragging) {
            if (SDL_GetTicks() - lv.moveAt > 70) lv.speed[lv.side] = 0;
            return;
        }
        if (const PadThing* thing = lootCard(lv.side, lv.card)) {
            padPhoneBump(0);
            lootWish(lv.side == 0 ? PadLootWish::kTake : PadLootWish::kPut, thing->id, thing->count);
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
        lv.buttons.push_back({ id, b });
    }

    void lootDrawCard(SDL_Renderer* r, const PadThing& t, const SDL_FRect& c, bool down)
    {
        box(r, kIconDisc, c, 7 * unit, down ? SDL_Color { 120, 88, 36, 255 } : SDL_Color { 40, 37, 26, 255 });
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
        SDL_FRect b = { picture.x + (picture.w - 440 * unit) / 2, picture.y + 60 * unit, 440 * unit, 360 * unit };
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
        float line = 17 * unit;
        for (const auto& fact : t.facts) {
            if (y > b.y + 178 * unit) break;
            text(r, fact.first.c_str(), left, y, 15.5f * unit, dim);
            text(r, fact.second.c_str(), left + 96 * unit, y, 15.5f * unit, white);
            y += line;
        }
        y = std::max(y, pic.y + pic.h) + 8 * unit;
        float bottom = b.y + b.h - (t.count > 1 ? 112 : 58) * unit, h = 15 * unit;
        std::vector<std::string> lines = wrap(plain(t.words), b.w - 28 * unit, h);
        for (const std::string& l : lines) {
            if (y + h > bottom) break;
            text(r, l.c_str(), b.x + 14 * unit, y, h, white);
            y += h * 1.1f;
        }
        lv.slide = { 0, 0, 0, 0 };
        if (t.count > 1) {
            float row = b.y + b.h - 104 * unit;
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
        text(r, lv.loot.title.c_str(), x0 + 2 * unit, y0 + 8 * unit + (25 * unit - s) / 2, s, kInk);

        // What is shown, and in which order.
        const float sortW = 150 * unit, chip = (wide - sortW - 6 * 6 * unit) / 6;
        for (int i = 0; i < 6; i++) lootButton(r, kLootFilter + i, { x0 + i * (chip + 6 * unit), y0 + 46 * unit, chip, 28 * unit }, kLootKinds[i], 15 * unit, lv.filter == i, true);
        lootButton(r, kLootSort, { x1 - sortW, y0 + 46 * unit, sortW, 28 * unit }, std::string("SORT: ") + kLootSorts[lv.sort], 15 * unit, false, true);

        const float gap = 6 * unit, pt = y0 + 98 * unit, pb = y0 + (viewH - 52) * unit;
        const float card = (wide - 14 * unit - 5 * gap) / 5;
        lv.panel[0] = { x0, pt, card * 3 + gap * 4, pb - pt };
        lv.panel[1] = { x1 - (card * 2 + gap * 3), pt, card * 2 + gap * 3, pb - pt };
        text(r, "TAP TO TAKE", lv.panel[0].x + 2 * unit, pt - 20 * unit, 15 * unit, dim);
        text(r, lv.loot.mine.c_str(), lv.panel[1].x + 2 * unit, pt - 20 * unit, 15 * unit, dim);
        const char* tip = "HOLD FOR MORE";
        text(r, tip, lv.panel[0].x + lv.panel[0].w - textWidth(tip, 15 * unit) - 2 * unit, pt - 20 * unit, 15 * unit, dim);
        for (int side = 0; side < 2; side++) {
            const SDL_FRect& p = lv.panel[side];
            box(r, kIconDisc, p, 8 * unit, { 28, 26, 19, 255 });
            int columns = side == 0 ? 3 : 2, n = static_cast<int>(lv.order[side].size());
            float h = 101 * unit, room = p.h - 2 * gap;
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
                const char* words = lv.loot.side[side].empty() ? (side == 0 ? "Nothing left here" : "Your bag is empty") : "None of this kind";
                text(r, words, p.x + (p.w - textWidth(words, 18 * unit)) / 2, p.y + p.h / 2 - 12 * unit, 18 * unit, dim);
            }
            if (most > 0) {
                float bar = p.h * p.h / (p.h + most);
                SDL_FRect b = { p.x + p.w - 4 * unit, p.y + (p.h - bar) * std::min(std::max(lv.scroll[side] / most, 0.0f), 1.0f), 3 * unit, bar };
                box(r, kIconDisc, b, 1.5f * unit, { 176, 132, 58, 170 });
            }
        }

        const float by = y0 + (viewH - 45) * unit;
        float noteX = x0;
        if (!lv.loot.steal && !lv.order[0].empty()) {
            std::string words = lv.filter == 0 ? "TAKE ALL" : std::string("TAKE ALL ") + kLootKinds[lv.filter];
            lootButton(r, kLootAll, { x0, by, 190 * unit, 38 * unit }, words, 22 * unit, true);
            noteX += 200 * unit;
        }
        if (lv.wordsUntil > now) {
            float size = 15 * unit, room = lv.panel[0].x + lv.panel[0].w - noteX;
            std::vector<std::string> lines = wrap(lv.words, room, size);
            for (size_t i = 0; i < lines.size() && i < 2; i++) text(r, lines[i].c_str(), noteX, by + (lines.size() > 1 ? 2 : 11) * unit + i * 17 * unit, size, { 255, 160, 110, 255 });
        } else if (lv.loot.steal) {
            text(r, "Every try can be noticed", x0, by + 10 * unit, 16 * unit, { 255, 160, 110, 255 });
        }
        // What is carried, always in view.
        const SDL_FRect& p = lv.panel[1];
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

