// The part of the two hosts that is the same: windows, buttons, snapping.
// Included once by each, after it has named the engine's functions.

namespace fallout {

namespace {

    const int kBarHeight = 99;

    int areaOf(const Rect& r) { return (PAD_RIGHT(r) - PAD_LEFT(r) + 1) * (PAD_BOTTOM(r) - PAD_TOP(r) + 1); }

    // Windows that belong to the walking view: the bar below, its side
    // pieces, the small signs above it.
    bool belongsToMap(const Window* w)
    {
        return PAD_TOP(w->rect) >= screenGetHeight() - kBarHeight - 1 || w->height <= 24;
    }

    Window* frontWindow()
    {
        for (int i = padWindowCount() - 1; i > 0; i--) {
            Window* w = padWindowAt(i);
            if ((w->flags & WINDOW_HIDDEN) == 0) return w;
        }
        return nullptr;
    }

    // The window under a point. The engines' own search also finds hidden ones.
    int windowUnder(int x, int y)
    {
        for (int i = padWindowCount() - 1; i >= 0; i--) {
            Window* w = padWindowAt(i);
            if ((w->flags & WINDOW_HIDDEN) != 0) continue;
            if (x >= PAD_LEFT(w->rect) && x <= PAD_RIGHT(w->rect) && y >= PAD_TOP(w->rect) && y <= PAD_BOTTOM(w->rect)) return w->id;
        }
        return -1;
    }

    // The front window that isn't part of the walking view.
    Window* coveringWindow()
    {
        for (int i = padWindowCount() - 1; i > 0; i--) {
            Window* w = padWindowAt(i);
            if (w->id == PAD_ISO) return nullptr;
            if ((w->flags & WINDOW_HIDDEN) == 0 && !belongsToMap(w)) return w;
        }
        return nullptr;
    }

    bool isoShown()
    {
        for (int i = padWindowCount() - 1; i > 0; i--) {
            Window* w = padWindowAt(i);
            if (w->id == PAD_ISO) return (w->flags & WINDOW_HIDDEN) == 0;
        }
        return false;
    }

    bool isItem(const Button* b)
    {
        int code = PAD_DOWN(b);
        return code >= 1000 && code < 2500 && padBagOpen();
    }

    // The nearest button to a finger, so that small ones are easy to hit.
    Button* buttonNear(Window* w, int x, int y, int reach, int* outX, int* outY)
    {
        Button* best = nullptr;
        int bestScore = 0;
        for (Button* b = w->buttonListHead; b != nullptr; b = b->next) {
            if ((b->flags & BUTTON_FLAG_DISABLED) != 0) continue;
            if (PAD_DOWN(b) == -1 && b->leftMouseUpEventCode == -1 && b->leftMouseDownProc == nullptr && b->leftMouseUpProc == nullptr) continue;
            int l = PAD_LEFT(w->rect) + PAD_LEFT(b->rect), r = PAD_LEFT(w->rect) + PAD_RIGHT(b->rect);
            int t = PAD_TOP(w->rect) + PAD_TOP(b->rect), d = PAD_TOP(w->rect) + PAD_BOTTOM(b->rect);
            int dx = std::max(std::max(l - x, x - r), 0), dy = std::max(std::max(t - y, y - d), 0);
            if (dx > reach || dy > reach) continue;
            int score = (dx * dx + dy * dy) * 100000 + areaOf(b->rect);
            if (best == nullptr || score < bestScore) {
                best = b;
                bestScore = score;
                if (dx == 0 && dy == 0) {
                    *outX = x;
                    *outY = y;
                } else {
                    *outX = std::min(std::max(x, l + (r - l) / 3), r - (r - l) / 3);
                    *outY = (t + d) / 2;
                }
            }
        }
        return best;
    }

    // The main menu's buttons are only the red dots: take the word beside one
    // for the button too.
    Button* buttonOfLabel(Window* w, int x, int y, int* outX, int* outY)
    {
        int count = 0;
        for (Button* b = w->buttonListHead; b != nullptr; b = b->next) count++;
        if (count == 0 || count > 8 || w->height < 470) return nullptr;
        for (Button* b = w->buttonListHead; b != nullptr; b = b->next) {
            int l = PAD_LEFT(w->rect) + PAD_LEFT(b->rect), r = PAD_LEFT(w->rect) + PAD_RIGHT(b->rect);
            int t = PAD_TOP(w->rect) + PAD_TOP(b->rect), d = PAD_TOP(w->rect) + PAD_BOTTOM(b->rect);
            if (r - l > 40 || (b->flags & BUTTON_FLAG_DISABLED) != 0) continue;
            if (y < t - 6 || y > d + 6 || x < l - 20 || x > l + 190) continue;
            *outX = (l + r) / 2;
            *outY = (t + d) / 2;
            return b;
        }
        return nullptr;
    }

    // Rings of points around a finger, near ones first.
    template <typename Test> bool searchAround(int x, int y, int reach, Test test, int* outX, int* outY)
    {
        for (int ring = 0; ring <= reach; ring += 4) {
            int points = ring == 0 ? 1 : 8 + ring / 2;
            for (int i = 0; i < points; i++) {
                int px = x + static_cast<int>(ring * cos(6.28318 * i / points));
                int py = y + static_cast<int>(ring * sin(6.28318 * i / points));
                if (px < 1 || py < 1 || px > screenGetWidth() - 2 || py > screenGetHeight() - kBarHeight - 2) continue;
                PAD_POINT(px, py);
                if (test()) {
                    *outX = px;
                    *outY = py;
                    return true;
                }
            }
        }
        PAD_POINT(x, y);
        return false;
    }

    bool armed = false;

} // namespace

PadHit padHostHit(int x, int y, int* outX, int* outY)
{
    *outX = x;
    *outY = y;
    PadScene scene = padHostScene();
    Window* front = scene == kSceneMap || scene == kSceneTurn || scene == kSceneWait ? nullptr : coveringWindow();
    int topId = windowUnder(x, y);

    if (getenv("PAD_LOG") != nullptr) printf("pad: at %d,%d window %d scene %d front %d\n", x, y, topId, scene, front != nullptr ? front->id : -1);
    if (getenv("PAD_WINS") != nullptr) {
        for (int i = padWindowCount() - 1; i > 0; i--) {
            Window* w = padWindowAt(i);
            printf("  win %d flags %x %d,%d-%d,%d\n", w->id, w->flags, PAD_LEFT(w->rect), PAD_TOP(w->rect), PAD_RIGHT(w->rect), PAD_BOTTOM(w->rect));
            for (Button* b = w->buttonListHead; b != nullptr; b = b->next) printf("    down %d up %d at %d,%d-%d,%d\n", PAD_DOWN(b), b->leftMouseUpEventCode, PAD_LEFT(b->rect), PAD_TOP(b->rect), PAD_RIGHT(b->rect), PAD_BOTTOM(b->rect));
        }
    }
    if (scene == kSceneMap || scene == kSceneTurn) {
        if (topId == PAD_ISO) return kHitMap;
    }

    Window* top = PAD_FINDWINDOW(topId);
    if (top != nullptr && topId != PAD_ISO && topId != 0) {
        if (Button* b = buttonNear(top, x, y, 14, outX, outY)) {
            if (getenv("PAD_LOG") != nullptr) printf("pad: button down %d bag %d window %d\n", PAD_DOWN(b), padBagOpen(), top->id);
            if (topId == PAD_BAR && PAD_RIGHT(b->rect) - PAD_LEFT(b->rect) > 150) return kHitWeapon;
            return isItem(b) ? kHitItem : kHitButton;
        }
        if (buttonOfLabel(top, x, y, outX, outY)) return kHitButton;
    }
    if (front != nullptr && front != top) {
        if (Button* b = buttonNear(front, x, y, 14, outX, outY)) {
            return isItem(b) ? kHitItem : kHitButton;
        }
        if (buttonOfLabel(front, x, y, outX, outY)) return kHitButton;
        bool small = front->width < 620 || front->height < 470;
        bool beside = x < PAD_LEFT(front->rect) - 14 || x > PAD_RIGHT(front->rect) + 14 || y < PAD_TOP(front->rect) - 14 || y > PAD_BOTTOM(front->rect) + 14;
        if (small && beside && (topId == PAD_ISO || topId == PAD_BAR || top == nullptr || topId == 0) && !padTalking()) return kHitOutside;
    }
    if (scene == kSceneWorld) return kHitWorld;
    return kHitNothing;
}

bool padHostScroll(int dx, int dy)
{
    if (dx != 0) padHostKey(dx < 0 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT);
    if (dy != 0) padHostKey(dy < 0 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN);
    return true;
}

void padHostKey(int scancode)
{
    SDL_Event event;
    SDL_zero(event);
    event.type = SDL_KEYDOWN;
    event.key.state = SDL_PRESSED;
    event.key.keysym.scancode = static_cast<SDL_Scancode>(scancode);
    event.key.keysym.sym = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode));
    SDL_PushEvent(&event);
    event.type = SDL_KEYUP;
    event.key.state = SDL_RELEASED;
    SDL_PushEvent(&event);
}

bool padHostAttackArmed() { return armed || weaponReady(); }
void padHostArmAttack(bool on) { armed = on; }

bool padWantsItemMenu(bool ownBag)
{
    PadPress press = padPress();
    return press == kPressHold || (ownBag && press == kPressTap);
}

int padActionMenuNumbers(const int* items, int count, int objectType)
{
    // In the order of GameMouseActionMenuItem.
    static const char* names[] = { "CANCEL", "DROP", "USE ITEM ON", "LOOK", "TURN", "TALK", "USE", "UNLOAD", "USE SKILL", "PUSH" };
    std::vector<std::string> labels;
    int cancel = 0;
    for (int i = 0; i < count; i++) {
        const char* name = items[i] >= 0 && items[i] < 10 ? names[items[i]] : "?";
        if (items[i] == GAME_MOUSE_ACTION_MENU_ITEM_USE) {
            if (objectType == OBJ_TYPE_ITEM) name = "TAKE / OPEN";
            if (objectType == OBJ_TYPE_CRITTER) name = "SEARCH";
        }
        if (items[i] == GAME_MOUSE_ACTION_MENU_ITEM_CANCEL) cancel = i;
        labels.push_back(name);
    }
    std::vector<PadRow> rows;
    for (const std::string& label : labels) rows.push_back({ label, "", 0 });
    int choice = padMenu(rows);
    return choice < 0 || choice >= count ? cancel : choice;
}

void padHostPause(bool) { }

bool padHostTalk(PadTalk* talk)
{
    int replyId, answerId;
    if (!padTalking() || !padDialogText(&talk->reply, &talk->answers, &replyId, &answerId)) return false;
    Window* reply = PAD_FINDWINDOW(replyId);
    Window* answers = PAD_FINDWINDOW(answerId);
    if (reply == nullptr || answers == nullptr || ((reply->flags | answers->flags) & WINDOW_HIDDEN) != 0) return false;
    // Nothing may lie over the two.
    for (int i = padWindowCount() - 1; i > 0; i--) {
        Window* w = padWindowAt(i);
        if ((w->flags & WINDOW_HIDDEN) != 0) continue;
        if (w != reply && w != answers) return false;
        break;
    }
    talk->left = std::min(PAD_LEFT(reply->rect), PAD_LEFT(answers->rect));
    talk->right = std::max(PAD_RIGHT(reply->rect), PAD_RIGHT(answers->rect));
    talk->top = PAD_TOP(reply->rect);
    talk->bottom = PAD_BOTTOM(answers->rect);
    return true;
}

} // namespace fallout
