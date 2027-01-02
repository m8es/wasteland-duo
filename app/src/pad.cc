#include "pad.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <deque>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <zlib.h>

#include "pad_atlas.h"
#include "saves.h"

namespace fallout {

namespace {

    const Uint32 kHoldMs = 380;
    const float kSlop = 7.0f; // game pixels a finger may wander and still tap
    const int kStepX = 32; // one scroll step of the engine
    const int kStepY = 24;

    struct Step {
        int x, y, buttons;
        Uint32 ms;
        bool last;
    };

    struct Knob {
        int id;
        PadIcon icon;
        const char* label;
        SDL_FRect rect; // output pixels
        bool on;
        bool big;
    };

    enum KnobId { kMenu = 1,
        kSave,
        kShow,
        kSkills,
        kAttack,
        kEnd,
        kAim,
        kSwap,
        kPeace,
        kCancel,
        kContinue,
        kEarlier,
        kLetters };

    enum Track { kIdle, kWaiting, kPressing, kScrolling, kKnob, kDone, kPinching };

    bool active = false;
    int viewW = 640, viewH = 480;
    int outW = 0, outH = 0;
    SDL_FRect picture = { 0, 0, 640, 480 };
    float unit = 1;
    bool narrow = false; // only the middle 640 columns are used, and shown

    // The finger that plays; others only cancel it or push buttons.
    SDL_FingerID finger = 0;
    Track track = kIdle;
    PadHit hit = kHitNothing;
    float downX, downY, nowX, nowY;
    int snapX, snapY;
    bool snapped = false;
    Uint32 downAt = 0;
    float scrollX, scrollY;

    struct Spot {
        float x, y;
        Uint32 at;
    };
    std::deque<Spot> trail;
    float glideX = 0, glideY = 0; // pixels in a second
    Uint32 glideAt = 0;

    std::deque<Step> steps;
    Uint32 stepAt = 0;
    int stepReads = 0;
    bool running = false, finished = false;
    int mouseX = 320, mouseY = 240, mouseButtons = 0;
    PadPress press = kPressNone;
    bool aimPending = false;

    std::vector<Knob> knobs;
    int pushedKnob = 0;
    SDL_FingerID knobFinger = 0;

    Uint32 tagsUntil = 0, tagsAt = 0;
    std::vector<PadTag> tags;

    std::vector<PadRow> menuItems;
    std::vector<SDL_FRect> menuRects;
    bool menuOpen = false;
    int menuChoice = -1, menuPushed = -1;
    float menuX = 0, menuY = 0;

    SDL_Texture* atlas = nullptr;
    SDL_Renderer* atlasOwner = nullptr;

    // Pausing: folded shut, or another app is in front.
    bool away = false, folded = false, wasOpen = false, leaveWanted = false, shut = false;
    Uint32 leaveAt = 0, pausedMs = 0;

    // Autosaves.
    bool arrived = false, atSpot = false;
    Uint32 arrivedAt = 0, fightSavedAt = 0, savedNoteUntil = 0;
    std::vector<DuoSave> menuSaves;
    Uint32 menuSavesAt = 0;

    // The clock.
    bool rushing = false;

    // Large letters: conversations and messages.
    int largeText = -1; // not read yet
    PadTalk talk;
    bool talking = false;
    SDL_FRect talkArea = { 0, 0, 0, 0 };
    std::vector<SDL_FRect> answerRects;
    int answerPushed = -1, answerFocus = -1;
    SDL_FingerID answerFinger = 0;
    std::string note;
    Uint32 noteUntil = 0;

    // A game controller moves a pointer that acts like a finger.
    const SDL_FingerID kStick = 991;
    struct Control {
        float lx = 0, ly = 0, rx = 0, ry = 0;
        float x = -1, y = -1, scrollX = 0, scrollY = 0;
        bool down = false, rightTrigger = false;
        Uint32 usedAt = 0, tickAt = 0;
    } control;

    bool large()
    {
        if (largeText < 0) {
            // One choice for all games; the file lies beside their folders.
            largeText = 1;
            if (FILE* file = fopen("../letters.txt", "r")) {
                largeText = fgetc(file) == 's' ? 0 : 1;
                fclose(file);
            }
        }
        return largeText == 1;
    }

    bool inside(const SDL_FRect& r, float x, float y, float extra = 0)
    {
        return x >= r.x - extra && y >= r.y - extra && x < r.x + r.w + extra && y < r.y + r.h + extra;
    }

    float shownW() { return narrow ? 640.0f : viewW; }

    void toGame(float x, float y, float* gx, float* gy)
    {
        *gx = std::min(std::max((x - picture.x) * shownW() / picture.w + (viewW - shownW()) / 2, 0.0f), viewW - 1.0f);
        *gy = std::min(std::max((y - picture.y) * viewH / picture.h, 0.0f), viewH - 1.0f);
    }

    // --- The zoom
    //
    // The engine always draws the map at its own size. What the player sees is
    // a part of it, or more than it, drawn again and scaled. A point of the
    // screen shows the point "mid + look + (p - mid) / zoom" of the camera's
    // view; "look" is how far a magnified picture leaves the middle where the
    // engine's camera stops at the map's end.
    const float kZoomMin = 0.5f, kZoomMax = 2.2f;
    float zoom = 1, lookX = 0, lookY = 0;
    int mapW = 640, mapH = 380;
    SDL_FingerID pinchFinger = 0;
    float pinchX = 0, pinchY = 0, pinchFar = 1, pinchZoom = 1, pinchMidX = 0, pinchMidY = 0;
    Uint32 lastStepAt = 0;

    bool pan(float dx, float dy);

    bool onMap(PadScene scene) { return scene == kSceneMap || scene == kSceneTurn || scene == kSceneWait; }

    void keepLook()
    {
        float x = std::max(0.0f, mapW / 2.0f - mapW / 2.0f / zoom), y = std::max(0.0f, mapH / 2.0f - mapH / 2.0f / zoom);
        lookX = std::min(std::max(lookX, -x), x);
        lookY = std::min(std::max(lookY, -y), y);
    }

    void toCamera(float x, float y, float* cx, float* cy)
    {
        *cx = mapW / 2.0f + lookX + (x - mapW / 2.0f) / zoom;
        *cy = mapH / 2.0f + lookY + (y - mapH / 2.0f) / zoom;
    }

    // From the engine's view to the screen.
    void toShown(float x, float y, float* sx, float* sy)
    {
        int bx = 0, by = 0;
        padHostBorrowed(&bx, &by);
        *sx = mapW / 2.0f + (x + bx - mapW / 2.0f - lookX) * zoom;
        *sy = mapH / 2.0f + (y + by - mapH / 2.0f - lookY) * zoom;
    }

    // From the screen to the engine's view, which moves there if it must.
    void toEngine(float x, float y, int* ex, int* ey)
    {
        padHostMapSize(&mapW, &mapH);
        padHostGiveBack();
        float cx, cy;
        toCamera(x, y, &cx, &cy);
        *ex = static_cast<int>(floorf(cx));
        *ey = static_cast<int>(floorf(cy));
        if (*ex >= 4 && *ey >= 4 && *ex < mapW - 4 && *ey < mapH - 4) return;
        if (zoom < 1 && padHostBorrow(*ex - mapW / 2, *ey - mapH / 2)) {
            *ex = mapW / 2;
            *ey = mapH / 2;
        }
        *ex = std::min(std::max(*ex, 0), mapW - 1);
        *ey = std::min(std::max(*ey, 0), mapH - 1);
    }

    // The point of the map under the fingers stays under them.
    void zoomTo(float to, float oldX, float oldY, float x, float y)
    {
        padHostMapSize(&mapW, &mapH);
        float ax, ay, bx, by;
        toCamera(oldX, oldY, &ax, &ay);
        zoom = std::min(std::max(to, kZoomMin), kZoomMax);
        keepLook();
        toCamera(x, y, &bx, &by);
        pan(ax - bx, ay - by);
    }

    void queue(int x, int y, int buttons, Uint32 ms, bool last = false)
    {
        steps.push_back({ x, y, buttons, ms, last });
    }

    void click(int x, int y, PadPress kind)
    {
        press = kind;
        // The engines look at the pointer before they look at the button, so
        // it arrives first and rests for a moment.
        queue(x, y, 0, 25);
        queue(x, y, 1, 45);
        queue(x, y, 0, 25, true);
    }

    void release()
    {
        if (track == kPressing) {
            queue(-1, -1, 0, 20, true);
        }
        track = kIdle;
    }

    void lootBack();
    void lootRoll(float x, float y, float by);
    // The loot window, pad_loot_ui.h.
    bool lootOpen();
    void lootDown(SDL_FingerID id, float x, float y);
    void lootMove(SDL_FingerID id, float x, float y);
    void lootUp(SDL_FingerID id, float x, float y);

    bool menuOfSaves = false, inFight = false;

    void pushKnob(int id)
    {
        PadScene scene = padHostScene();
        switch (id) {
        case kMenu:
            padHostKey(SDL_SCANCODE_ESCAPE);
            break;
        case kSave:
            padHostKey(SDL_SCANCODE_F6);
            break;
        case kShow:
            tagsUntil = tagsUntil > SDL_GetTicks() ? 0 : SDL_GetTicks() + 6000;
            tagsAt = 0;
            break;
        case kSkills:
            padHostKey(SDL_SCANCODE_S);
            break;
        case kAttack:
            padHostArmAttack(!padHostAttackArmed());
            break;
        case kEnd:
            if (scene == kSceneTurn) padHostKey(SDL_SCANCODE_SPACE);
            break;
        case kAim:
            padHostKey(SDL_SCANCODE_N);
            break;
        case kSwap:
            padHostKey(SDL_SCANCODE_B);
            break;
        case kPeace:
            if (scene == kSceneTurn) padHostKey(SDL_SCANCODE_RETURN);
            break;
        case kCancel:
            padHostCancelPointer();
            break;
        case kLetters:
            largeText = large() ? 0 : 1;
            if (FILE* file = fopen("../letters.txt", "w")) {
                fputs(largeText == 1 ? "large\n" : "small\n", file);
                fclose(file);
            }
            break;
        case kContinue:
            if (!menuSaves.empty()) {
                duoContinueSlot = menuSaves[0].slot;
                padHostKey(SDL_SCANCODE_L);
            }
            break;
        case kEarlier:
            menuItems.clear();
            for (size_t i = 0; i < menuSaves.size() && i < 8; i++) menuItems.push_back({ menuSaves[i].place, duoAgo(menuSaves[i].when), 0 });
            menuRects.clear();
            menuChoice = menuPushed = -1;
            menuX = picture.x + picture.w;
            menuY = picture.y + picture.h / 2;
            menuOpen = menuOfSaves = true;
            break;
        }
    }

    void layout()
    {
        knobs.clear();
        if (padHostMainMenu()) {
            if (menuSavesAt == 0 || SDL_GetTicks() - menuSavesAt > 5000) {
                menuSavesAt = std::max(1u, SDL_GetTicks());
                menuSaves = duoSaves(".");
            }
            if (menuSaves.empty() || duoContinueSlot >= 0) return;
            float w = 190 * unit, h = 50 * unit, x = picture.x + picture.w - w - 14 * unit, y = picture.y + picture.h - h - 14 * unit;
            knobs.push_back({ kContinue, kIconNone, "CONTINUE", { x, y, w, h }, true, true });
            if (menuSaves.size() > 1) knobs.push_back({ kEarlier, kIconNone, "EARLIER SAVES", { x, y - 34 * unit, w, 28 * unit }, false, true });
            return;
        }
        if (talking) {
            knobs.push_back({ kLetters, kIconNone, "Aa", { picture.x + 12 * unit, picture.y + 12 * unit, 40 * unit, 34 * unit }, large(), true });
            return;
        }
        // Nothing lies over the map: the game's own bar below does it all.
    }

    void fingerDown(SDL_FingerID id, float x, float y)
    {
        if (lootOpen()) {
            lootDown(id, x, y);
            return;
        }
        if (menuOpen) {
            menuPushed = -1;
            for (size_t i = 0; i < menuRects.size(); i++) {
                if (menuRects[i].w > 0 && inside(menuRects[i], x, y, 1.5f * unit)) menuPushed = static_cast<int>(i);
            }
            finger = id;
            track = kKnob;
            return;
        }

        layout();
        for (const Knob& knob : knobs) {
            if (inside(knob.rect, x, y, 3 * unit)) {
                pushedKnob = knob.id;
                knobFinger = id;
                padPhoneBump(0);
                return;
            }
        }

        if (talking && large() && inside(talkArea, x, y)) {
            answerPushed = -1;
            for (size_t i = 0; i < answerRects.size(); i++) {
                if (inside(answerRects[i], x, y, 2 * unit)) answerPushed = static_cast<int>(i);
            }
            if (answerPushed >= 0) padPhoneBump(0);
            answerFinger = id;
            return;
        }

        if (track != kIdle) {
            // A second finger on the map zooms.
            if ((track == kWaiting || track == kScrolling) && hit == kHitMap && onMap(padHostScene())) {
                padHostGiveBack();
                track = kPinching;
                pinchFinger = id;
                toGame(x, y, &pinchX, &pinchY);
                pinchFar = std::max(30.0f, hypotf(pinchX - nowX, pinchY - nowY));
                pinchZoom = zoom;
                pinchMidX = (pinchX + nowX) / 2;
                pinchMidY = (pinchY + nowY) / 2;
                return;
            }
            // This was never a tap. On the world map it scrolls.
            if (track == kWaiting) {
                track = hit == kHitMap || hit == kHitWorld ? kScrolling : kDone;
                scrollX = nowX;
                scrollY = nowY;
            }
            return;
        }

        finger = id;
        downAt = SDL_GetTicks();
        // A finger on a sliding map only stops it.
        bool stopped = hypotf(glideX, glideY) > 60;
        glideX = glideY = 0;
        trail.clear();
        if (inFight && padHostScene() == kSceneWait) {
            // Somebody else's turn: a resting finger makes it faster.
            track = kDone;
            return;
        }
        toGame(x, y, &downX, &downY);
        nowX = downX;
        nowY = downY;
        snapX = static_cast<int>(downX);
        snapY = static_cast<int>(downY);
        hit = padHostHit(snapX, snapY, &snapX, &snapY);
        snapped = true;
        if (getenv("PAD_LOG") != nullptr) printf("pad: hit %d -> %d,%d\n", hit, snapX, snapY);

        if (hit == kHitWeapon) {
            // Tap: attack with it. Hold: aimed shots, bursts, reloading.
            track = kWaiting;
        } else if (hit == kHitButton || hit == kHitNothing) {
            press = kPressNone;
            queue(snapX, snapY, 0, 20);
            queue(snapX, snapY, 1, 40);
            track = kPressing;
        } else {
            track = kWaiting;
            if (stopped && hit == kHitMap) {
                track = kScrolling;
                scrollX = nowX;
                scrollY = nowY;
            }
        }
    }

    void fingerMove(SDL_FingerID id, float x, float y)
    {
        if (lootOpen()) {
            lootMove(id, x, y);
            return;
        }
        if (menuOpen) {
            menuPushed = -1;
            for (size_t i = 0; i < menuRects.size(); i++) {
                if (menuRects[i].w > 0 && inside(menuRects[i], x, y, 1.5f * unit)) menuPushed = static_cast<int>(i);
            }
            return;
        }
        if (track == kPinching) {
            if (id != finger && id != pinchFinger) return;
            if (id == finger) toGame(x, y, &nowX, &nowY);
            else toGame(x, y, &pinchX, &pinchY);
            if (!onMap(padHostScene())) return;
            float far = std::max(30.0f, hypotf(pinchX - nowX, pinchY - nowY)), mx = (pinchX + nowX) / 2, my = (pinchY + nowY) / 2;
            zoomTo(pinchZoom * far / pinchFar, pinchMidX, pinchMidY, mx, my);
            pinchMidX = mx;
            pinchMidY = my;
            return;
        }
        if (id != finger || track == kIdle) return;
        toGame(x, y, &nowX, &nowY);
        bool moved = fabsf(nowX - downX) > kSlop || fabsf(nowY - downY) > kSlop;

        if (track == kWaiting && moved) {
            if (hit == kHitItem) {
                press = kPressDrag;
                queue(snapX, snapY, 0, 20);
                queue(snapX, snapY, 1, 60);
                track = kPressing;
                snapped = false;
            } else if (hit == kHitMap || hit == kHitWorld) {
                track = kScrolling;
                scrollX = downX;
                scrollY = downY;
            } else {
                track = kDone;
            }
        }

        if (track == kPressing) {
            if (snapped && !moved) return;
            snapped = false;
            if (steps.empty()) {
                queue(static_cast<int>(nowX), static_cast<int>(nowY), 1, 0);
            } else {
                Step& step = steps.back();
                if (step.buttons == 1 && step.ms == 0) {
                    step.x = static_cast<int>(nowX);
                    step.y = static_cast<int>(nowY);
                } else {
                    queue(static_cast<int>(nowX), static_cast<int>(nowY), 1, 0);
                }
            }
        }
    }

    void fingerUp(SDL_FingerID id, float x, float y)
    {
        if (lootOpen()) {
            lootUp(id, x, y);
            return;
        }
        if (menuOpen) {
            // Lifting the finger that opened the list must not choose.
            if (track == kKnob && id == finger) {
                fingerMove(id, x, y);
                menuChoice = menuPushed;
                menuOpen = false;
            }
            track = kIdle;
            return;
        }
        if (pushedKnob != 0 && id == knobFinger) {
            int pushed = pushedKnob;
            pushedKnob = 0;
            layout();
            for (const Knob& knob : knobs) {
                if (knob.id == pushed && inside(knob.rect, x, y, 12 * unit)) {
                    pushKnob(pushed);
                    break;
                }
            }
            return;
        }
        if (answerPushed >= 0 && id == answerFinger) {
            int answer = answerPushed;
            answerPushed = -1;
            if (talking && answer < static_cast<int>(answerRects.size()) && inside(answerRects[answer], x, y, 10 * unit)) {
                answerFocus = -1;
                padHostKey(SDL_SCANCODE_1 + answer);
            }
            return;
        }
        if (track == kPinching) {
            if (id != finger && id != pinchFinger) return;
            // The finger that stays drags on.
            if (id == finger) {
                finger = pinchFinger;
                nowX = pinchX;
                nowY = pinchY;
            }
            track = kScrolling;
            scrollX = nowX;
            scrollY = nowY;
            trail.clear();
            return;
        }
        if (id != finger) return;
        if (track == kScrolling && hit == kHitMap && trail.size() > 1) {
            float dt = (SDL_GetTicks() - trail.front().at) / 1000.0f;
            if (dt > 0.01f && SDL_GetTicks() - trail.back().at < 60) {
                glideX = (trail.front().x - nowX) / dt;
                glideY = (trail.front().y - nowY) / dt;
                float speed = hypotf(glideX, glideY);
                if (speed < 60) glideX = glideY = 0;
                if (speed > 2600) {
                    glideX *= 2600 / speed;
                    glideY *= 2600 / speed;
                }
                glideAt = SDL_GetTicks();
            }
        }
        if (track == kWaiting) {
            if (hit == kHitMap) {
                int ax, ay, ex, ey;
                toEngine(downX, downY, &ex, &ey);
                if (padHostAim(ex, ey, &ax, &ay)) {
                    aimPending = true;
                    click(ax, ay, kPressTap);
                }
            } else if (hit == kHitWeapon && !padHostSpecialPointer() && !padHostAttackName().empty()) {
                // Not the game's own way, which starts a fight with nobody.
                padHostArmAttack(!padHostAttackArmed());
            } else if (hit == kHitOutside) {
                padHostKey(SDL_SCANCODE_ESCAPE);
            } else {
                click(snapX, snapY, kPressTap);
            }
            track = kIdle;
            return;
        }
        release();
    }

    // The view of the map, by parts of pixels.
    float restX = 0, restY = 0;

    bool pan(float dx, float dy)
    {
        if (!onMap(padHostScene())) return false;
        padHostGiveBack();
        padHostMapSize(&mapW, &mapH);
        // Back to the middle first.
        auto back = [](float* look, float* d) {
            if (*look * *d >= 0) return;
            float part = fabsf(*d) < fabsf(*look) ? *d : -*look;
            *look += part;
            *d -= part;
        };
        float hadX = lookX, hadY = lookY;
        back(&lookX, &dx);
        back(&lookY, &dy);
        restX += dx;
        restY += dy;
        int px = static_cast<int>(restX), py = static_cast<int>(restY);
        if (px == 0 && py == 0) return true;
        restX -= px;
        restY -= py;
        tagsAt = 0;
        Uint64 begin = SDL_GetPerformanceCounter();
        int moved = padHostPan(px, py);
        if (getenv("PAD_LOG") != nullptr) printf("pad: pan %d,%d at %u moved %d in %.2f ms\n", px, py, SDL_GetTicks(), moved, (SDL_GetPerformanceCounter() - begin) * 1000.0 / SDL_GetPerformanceFrequency());
        // The engine's camera stops before the map's end; a magnified picture
        // can still look further.
        if (px != 0 && (moved & 1) == 0) lookX += px;
        if (py != 0 && (moved & 2) == 0) lookY += py;
        keepLook();
        return (px != 0 && (moved & 1) != 0) || (py != 0 && (moved & 2) != 0) || lookX != hadX || lookY != hadY;
    }

    // A map let go of slides on and comes to rest.
    void glide()
    {
        if (glideX == 0 && glideY == 0) return;
        Uint32 now = SDL_GetTicks();
        float dt = std::min(50u, now - glideAt) / 1000.0f;
        glideAt = now;
        float x = glideX * dt / zoom, y = glideY * dt / zoom, keep = expf(-dt / 0.3f);
        glideX *= keep;
        glideY *= keep;
        if (hypotf(glideX, glideY) < 14 || !pan(x, y)) {
            if (hypotf(x, y) >= 1 || hypotf(glideX, glideY) < 14) glideX = glideY = 0;
        }
    }

    // The view goes along when the hero walks toward the edge, and to the hero
    // when a turn in a fight begins.
    int heroTile = -1;
    bool following = false, wasWaiting = false;
    Uint32 followAt = 0;

    void follow()
    {
        PadScene scene = padHostScene();
        bool begins = scene == kSceneTurn && wasWaiting;
        if (glideX != 0 || glideY != 0) return;
        wasWaiting = scene == kSceneWait && inFight;
        if ((scene != kSceneMap && scene != kSceneTurn) || (track != kIdle && track != kDone) || !steps.empty()) {
            following = false;
            return;
        }
        int x = 0, y = 0;
        int tile = padHostHero(&x, &y);
        bool walks = tile != heroTile && heroTile != -1;
        heroTile = tile;
        if (tile == -1) return;
        float sx = 0, sy = 0;
        toShown(static_cast<float>(x), static_cast<float>(y), &sx, &sy);
        x = static_cast<int>(sx);
        y = static_cast<int>(sy);
        bool far = x < viewW / 5 || x > viewW * 4 / 5 || y < 90 || y > 290;
        if (far && (walks || begins)) {
            following = true;
            followAt = SDL_GetTicks();
        }
        if (!following) return;
        float dt = std::min(50u, SDL_GetTicks() - followAt) / 1000.0f;
        followAt = SDL_GetTicks();
        float dx = (x - viewW / 2) / zoom, dy = (y - 180) / zoom;
        // The map ends here, or the hero is in the middle.
        // Quick from far away, gentle at the end.
        float far2 = hypotf(dx, dy), step = std::min(std::max(far2 * 4, 90.0f), 2400.0f) * dt;
        if (far2 < 6) {
            following = false;
            return;
        }
        dx *= std::min(1.0f, step / far2);
        dy *= std::min(1.0f, step / far2);
        if (!pan(dx, dy) && hypotf(dx, dy) >= 1) following = false;
    }

    // Holding still, and scrolling, happen without new events.
    // The app is left or the phone is folded: save, then stand still.
    void leave(bool gone)
    {
        release();
        pushedKnob = 0;
        knobFinger = 0;
        rushing = false;
        away = gone;
        folded = !gone;
        leaveWanted = true;
        leaveAt = SDL_GetTicks();
        padPhoneStay(true);
    }

    void save(int kind)
    {
        // Of a pair, the older one goes.
        int slot = kind;
        if (kind != kAutoLeave) {
            time_t age[2] = { 0, 0 };
            for (const DuoSave& s : duoSaves(".")) {
                if (s.slot == kind || s.slot == kind + 1) age[s.slot - kind] = s.when;
            }
            slot = age[1] < age[0] ? kind + 1 : kind;
        }
        atSpot = true;
        Uint32 start = SDL_GetTicks();
        bool good = padHostSave(slot);
        atSpot = false;
        if (getenv("PAD_LOG") != nullptr) printf("pad: autosave %d %s in %u ms\n", slot + 1, good ? "good" : "FAILED", SDL_GetTicks() - start);
        if (good && kind != kAutoLeave) savedNoteUntil = SDL_GetTicks() + 1800;
    }

    void controlButton(int button, bool down)
    {
        control.usedAt = std::max(1u, SDL_GetTicks());
        if (button == SDL_CONTROLLER_BUTTON_A) {
            if (down == control.down) return;
            control.down = down;
            if (down && talking && large() && answerFocus >= 0) {
                padHostKey(SDL_SCANCODE_1 + answerFocus);
                answerFocus = -1;
                control.down = false;
            } else if (down) {
                fingerDown(kStick, control.x, control.y);
            } else {
                fingerUp(kStick, control.x, control.y);
            }
            return;
        }
        if (!down) return;
        if (lootOpen()) {
            if (button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_START) lootBack();
            return;
        }
        PadScene scene = padHostScene();
        bool map = scene == kSceneMap || scene == kSceneTurn;
        if (menuOpen) {
            if (button == SDL_CONTROLLER_BUTTON_B) {
                menuChoice = -1;
                menuOpen = false;
            }
            return;
        }
        switch (button) {
        case SDL_CONTROLLER_BUTTON_B:
            if (map && padHostSpecialPointer()) pushKnob(kCancel);
            else if (map && padHostAttackArmed()) pushKnob(kAttack);
            else if (!map) padHostKey(SDL_SCANCODE_ESCAPE);
            break;
        case SDL_CONTROLLER_BUTTON_X:
            if (map) padHostKey(SDL_SCANCODE_I);
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            if (map) pushKnob(kShow);
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            if (map) pushKnob(kSkills);
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            if (map) pushKnob(kAttack);
            break;
        case SDL_CONTROLLER_BUTTON_START:
            padHostKey(SDL_SCANCODE_ESCAPE);
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            if (map) pushKnob(kSave);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            if (talking && !answerRects.empty()) {
                int n = static_cast<int>(answerRects.size());
                int step = button == SDL_CONTROLLER_BUTTON_DPAD_UP ? -1 : 1;
                answerFocus = answerFocus < 0 ? (step > 0 ? 0 : n - 1) : (answerFocus + step + n) % n;
            } else if (scene == kSceneTurn && button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
                pushKnob(kPeace);
            }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            if (scene == kSceneTurn) pushKnob(kAim);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            if (map) pushKnob(kSwap);
            break;
        }
    }

    void controlAxis(int axis, float value)
    {
        if (fabsf(value) < 0.18f) value = 0;
        if (axis == SDL_CONTROLLER_AXIS_LEFTX) control.lx = value;
        if (axis == SDL_CONTROLLER_AXIS_LEFTY) control.ly = value;
        if (axis == SDL_CONTROLLER_AXIS_RIGHTX) control.rx = value;
        if (axis == SDL_CONTROLLER_AXIS_RIGHTY) control.ry = value;
        if (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            bool down = value > 0.5f;
            if (down && !control.rightTrigger && padHostScene() == kSceneTurn) pushKnob(kEnd);
            control.rightTrigger = down;
        }
        if (value != 0) control.usedAt = std::max(1u, SDL_GetTicks());
    }

    void moveControl()
    {
        Uint32 now = SDL_GetTicks();
        float dt = std::min(50u, now - control.tickAt) / 1000.0f;
        control.tickAt = now;
        if (control.usedAt == 0) return;
        if (control.x < 0) {
            control.x = picture.x + picture.w / 2;
            control.y = picture.y + picture.h / 2;
        }
        if (control.lx != 0 || control.ly != 0) {
            // Gentle near the middle, quick at the edge.
            float push = std::min(1.0f, sqrtf(control.lx * control.lx + control.ly * control.ly));
            float speed = picture.w * (0.12f + 0.75f * push * push) * dt;
            control.x = std::min(std::max(control.x + control.lx * speed, picture.x), picture.x + picture.w - 1);
            control.y = std::min(std::max(control.y + control.ly * speed, picture.y), picture.y + picture.h - 1);
            control.usedAt = now;
            answerFocus = -1;
            if (control.down) fingerMove(kStick, control.x, control.y);
        }
        if (control.rx != 0 || control.ry != 0) {
            control.usedAt = now;
            if (lootOpen()) {
                lootRoll(control.x, control.y, control.ry * 900 * unit * dt);
                return;
            }
            control.scrollX += control.rx * 700 * dt;
            control.scrollY += control.ry * 700 * dt;
            if (padHostScene() != kSceneWorld) {
                pan(control.scrollX / zoom, control.scrollY / zoom);
                control.scrollX = control.scrollY = 0;
            }
            for (int guard = 0; guard < 6; guard++) {
                int dx = control.scrollX >= kStepX ? 1 : control.scrollX <= -kStepX ? -1 : 0;
                int dy = control.scrollY >= kStepY ? 1 : control.scrollY <= -kStepY ? -1 : 0;
                if (dx == 0 && dy == 0) break;
                PadScene scene = padHostScene();
                if (scene == kSceneWorld) padHostScroll(dx, dy);
                control.scrollX -= dx * kStepX;
                control.scrollY -= dy * kStepY;
            }
        }
    }

    void tick()
    {
        if (!steps.empty() || running || finished) lastStepAt = SDL_GetTicks();
        if (steps.empty() && !running && !finished && press == kPressNone && !menuOpen && onMap(padHostScene())) padHostGiveBack();
        moveControl();
        follow();
        // Almost the normal size becomes the normal size.
        if (track != kPinching && zoom != 1 && fabsf(zoom - 1) < 0.08f && onMap(padHostScene())) {
            float to = 1 + (zoom - 1) * 0.8f;
            zoomTo(fabsf(to - 1) < 0.004f ? 1 : to, mapW / 2.0f, mapH / 2.0f, mapW / 2.0f, mapH / 2.0f);
        }
        if (menuOfSaves && !menuOpen) {
            menuOfSaves = false;
            if (menuChoice >= 0) {
                duoContinueSlot = menuSaves[menuChoice].slot;
                padHostKey(SDL_SCANCODE_L);
            }
        }
        // The Duo's outer display is much smaller than the inner one.
        int pw = 0, ph = 0;
        if (padPhoneSize(&pw, &ph)) {
            bool small = std::min(pw, ph) < 540;
            if (!small) wasOpen = true;
            if (small && wasOpen && !shut) {
                shut = true;
                leave(false);
            }
            if (!small) shut = folded = false;
        }
        rushing = track == kDone && padHostScene() == kSceneWait && inFight && SDL_GetTicks() - downAt > 250;
        if (track == kWaiting && SDL_GetTicks() - downAt >= kHoldMs) {
            if (hit == kHitMap) {
                // The engine answers with padHostHoldMenu().
                int ax, ay;
                toEngine(downX, downY, &ax, &ay);
                track = kDone;
                padPhoneBump(1);
                press = kPressHold;
                queue(ax, ay, 0, 25);
                queue(ax, ay, 1, 600);
                queue(ax, ay, 0, 25, true);
            } else if (hit == kHitWeapon) {
                padPhoneBump(1);
                track = kDone;
                padHostKey(SDL_SCANCODE_N);
            } else if (hit == kHitItem) {
                padPhoneBump(1);
                track = kDone;
                click(snapX, snapY, kPressHold);
            }
        }
        if (track == kScrolling && hit == kHitMap) {
            pan((scrollX - nowX) / zoom, (scrollY - nowY) / zoom);
            scrollX = nowX;
            scrollY = nowY;
            // How fast the finger is, for the glide after it.
            trail.push_back({ nowX, nowY, SDL_GetTicks() });
            while (trail.size() > 2 && SDL_GetTicks() - trail.front().at > 110) trail.pop_front();
        }
        glide();
        if (track == kScrolling && hit == kHitWorld) {
            for (int guard = 0; guard < 12; guard++) {
                int dx = nowX - scrollX >= kStepX ? -1 : nowX - scrollX <= -kStepX ? 1 : 0;
                int dy = nowY - scrollY >= kStepY ? -1 : nowY - scrollY <= -kStepY ? 1 : 0;
                if (dx == 0 && dy == 0) break;
                padHostScroll(dx, dy);
                scrollX -= dx * kStepX;
                scrollY -= dy * kStepY;
            }
        }
    }

    // --- Drawing

    void makeAtlas(SDL_Renderer* r)
    {
        if (atlas != nullptr && atlasOwner == r) return;
        std::vector<unsigned char> alpha(kAtlasW * kAtlasH);
        uLongf size = static_cast<uLongf>(alpha.size());
        uncompress(alpha.data(), &size, kAtlasZ, sizeof(kAtlasZ));
        std::vector<Uint32> pixels(alpha.size());
        for (size_t i = 0; i < alpha.size(); i++) pixels[i] = 0xFFFFFFu | (static_cast<Uint32>(alpha[i]) << 24);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        atlas = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kAtlasW, kAtlasH);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        SDL_UpdateTexture(atlas, nullptr, pixels.data(), kAtlasW * 4);
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
        atlasOwner = r;
    }

    void part(SDL_Renderer* r, SDL_Rect from, SDL_FRect to, SDL_Color c)
    {
        SDL_SetTextureColorMod(atlas, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(atlas, c.a);
        SDL_RenderCopyF(r, atlas, &from, &to);
    }

    void box(SDL_Renderer* r, PadIcon shape, const SDL_FRect& b, float radius, SDL_Color c)
    {
        const int s = kIconSize / 2;
        int x = kIconPos[shape][0], y = kIconPos[shape][1];
        radius = std::min(radius, std::min(b.w, b.h) / 2);
        part(r, { x, y, s, s }, { b.x, b.y, radius, radius }, c);
        part(r, { x + s, y, s, s }, { b.x + b.w - radius, b.y, radius, radius }, c);
        part(r, { x, y + s, s, s }, { b.x, b.y + b.h - radius, radius, radius }, c);
        part(r, { x + s, y + s, s, s }, { b.x + b.w - radius, b.y + b.h - radius, radius, radius }, c);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
        if (shape == kIconDisc) {
            SDL_FRect mid[3] = { { b.x + radius, b.y, b.w - 2 * radius, b.h }, { b.x, b.y + radius, radius, b.h - 2 * radius }, { b.x + b.w - radius, b.y + radius, radius, b.h - 2 * radius } };
            SDL_RenderFillRectsF(r, mid, 3);
        } else {
            float t = std::max(1.0f, radius * 0.1f), in = radius * 0.02f;
            SDL_FRect edge[4] = { { b.x + radius, b.y + in, b.w - 2 * radius, t }, { b.x + radius, b.y + b.h - t - in, b.w - 2 * radius, t }, { b.x + in, b.y + radius, t, b.h - 2 * radius }, { b.x + b.w - t - in, b.y + radius, t, b.h - 2 * radius } };
            SDL_RenderFillRectsF(r, edge, 4);
        }
    }

    float textWidth(const char* s, float h)
    {
        float w = 0;
        for (; *s; s++) {
            int c = static_cast<unsigned char>(*s);
            if (c < 32 || c > 126) c = '?';
            w += kGlyphs[c - 32].adv;
        }
        return w * h / kGlyphH;
    }

    void text(SDL_Renderer* r, const char* s, float x, float y, float h, SDL_Color c)
    {
        float k = h / kGlyphH;
        for (; *s; s++) {
            int ch = static_cast<unsigned char>(*s);
            if (ch < 32 || ch > 126) ch = '?';
            const auto& g = kGlyphs[ch - 32];
            part(r, { g.x, g.y, g.w, kGlyphH }, { x - 2 * k, y, g.w * k, h }, c);
            x += g.adv * k;
        }
    }

    const SDL_Color kInk = { 255, 214, 120, 255 };
    const SDL_Color kDark = { 18, 17, 12, 190 };
    const SDL_Color kEdge = { 176, 132, 58, 220 };

    void drawKnobs(SDL_Renderer* r)
    {
        layout();
        for (const Knob& knob : knobs) {
            bool down = pushedKnob == knob.id;
            SDL_FRect b = knob.rect;
            SDL_Color back = kDark, ink = kInk;
            if (down || knob.on) {
                back = { 214, 150, 48, 235 };
                ink = { 24, 18, 6, 255 };
            } else if (knob.id == kEnd) {
                back = { 112, 28, 18, 215 };
            }
            float round = std::min(b.w, b.h) * 0.24f;
            box(r, kIconDisc, b, round, back);
            box(r, kIconRing, b, round, kEdge);
            if (knob.id == kLetters) {
                float big = 27 * unit, tiny = 17 * unit;
                float w = textWidth("A", big) + textWidth("a", tiny);
                text(r, "A", b.x + (b.w - w) / 2, b.y + 2 * unit, big, ink);
                text(r, "a", b.x + (b.w - w) / 2 + textWidth("A", big), b.y + 9.5f * unit, tiny, ink);
                continue;
            }
            if (knob.big) {
                bool main = knob.id == kContinue;
                std::string more = main ? menuSaves[0].place + ", " + duoAgo(menuSaves[0].when) : "";
                float h = (main ? 24 : 17) * unit;
                text(r, knob.label, b.x + (b.w - textWidth(knob.label, h)) / 2, main ? b.y + 4 * unit : b.y + (b.h - h) / 2, h, ink);
                float small = std::min(15 * unit, 15 * unit * (b.w - 10 * unit) / std::max(1.0f, textWidth(more.c_str(), 15 * unit)));
                text(r, more.c_str(), b.x + (b.w - textWidth(more.c_str(), small)) / 2, b.y + 29 * unit, small, ink);
                continue;
            }
            float s = b.w * 0.5f;
            part(r, { kIconPos[knob.icon][0], kIconPos[knob.icon][1], kIconSize, kIconSize }, { b.x + (b.w - s) / 2, b.y + b.h * 0.1f, s, s }, ink);
            float h = b.h * 0.29f;
            float w = textWidth(knob.label, h);
            if (w > b.w * 0.88f) {
                h *= b.w * 0.88f / w;
                w = b.w * 0.88f;
            }
            text(r, knob.label, b.x + (b.w - w) / 2, b.y + b.h * 0.79f - h / 2, h, ink);
        }

        // What the next tap will do.
        PadScene scene = padHostScene();
        if (scene != kSceneMap && scene != kSceneTurn) return;
        std::string words;
        if (padHostSpecialPointer()) words = "Tap what to use it on, or the bare ground to stop";
        else if (padHostAttackArmed()) words = "Tap who to attack, or the bare ground to stop";
        else if (scene == kSceneTurn) words = padHostAttackName();
        if (words.empty()) return;
        float h = 15 * unit;
        float w = textWidth(words.c_str(), h) + 14 * unit;
        SDL_FRect b = { picture.x + (picture.w - w) / 2, picture.y + 6 * unit, w, 19 * unit };
        box(r, kIconDisc, b, 5 * unit, kDark);
        text(r, words.c_str(), b.x + 7 * unit, b.y + 2 * unit, h, kInk);
    }

    void drawTags(SDL_Renderer* r)
    {
        PadScene scene = padHostScene();
        bool all = tagsUntil > SDL_GetTicks();
        if ((scene != kSceneMap && scene != kSceneTurn) || (!all && scene != kSceneTurn)) return;
        if (SDL_GetTicks() - tagsAt > 150) {
            tagsAt = SDL_GetTicks();
            tags.clear();
            padHostTags(&tags, all && scene == kSceneMap);
        }
        std::vector<SDL_FRect> used;
        for (const PadTag& tag : tags) {
            float h = (large() ? 14 : 11) * unit;
            float w = textWidth(tag.text.c_str(), h) + 7 * unit;
            float sx, sy;
            toShown(static_cast<float>(tag.x), static_cast<float>(tag.y), &sx, &sy);
            if (sx < 0 || sx > viewW) continue;
            SDL_FRect b = { picture.x + sx * picture.w / viewW - w / 2, picture.y + sy * unit - h - 3 * unit, w, h + 2 * unit };
            b.x = std::min(std::max(b.x, picture.x), picture.x + picture.w - w);
            b.y = std::max(b.y, picture.y);
            bool clash = true;
            for (int tries = 0; tries < 8 && clash; tries++) {
                clash = false;
                for (const SDL_FRect& u : used) {
                    if (b.x < u.x + u.w && u.x < b.x + b.w && b.y < u.y + u.h && u.y < b.y + b.h) {
                        b.y = u.y - b.h - unit;
                        clash = true;
                        break;
                    }
                }
            }
            if (b.y < picture.y || b.y + b.h > picture.y + (viewH - 100) * unit) continue;
            used.push_back(b);
            SDL_Color ink = tag.color == 2 ? SDL_Color { 255, 128, 100, 255 } : tag.color == 1 ? SDL_Color { 150, 230, 140, 255 } : kInk;
            box(r, kIconDisc, b, 3 * unit, { 12, 12, 9, 200 });
            text(r, tag.text.c_str(), b.x + 3.5f * unit, b.y + unit, h, ink);
        }
    }

    // The games' letters outside ASCII that English texts use.
    std::string plain(const std::string& s)
    {
        std::string out;
        for (unsigned char c : s) {
            if (c == 0x91 || c == 0x92 || c == 0xB4) out += '\'';
            else if (c == 0x93 || c == 0x94) out += '"';
            else if (c == 0x85) out += "...";
            else if (c == 0x96 || c == 0x97) out += '-';
            else if (c == 0x95) continue;
            else if (c == '\n' || c == '\r' || c == '\t') out += ' ';
            else out += static_cast<char>(c);
        }
        size_t from = out.find_first_not_of(' ');
        return from == std::string::npos ? std::string() : out.substr(from);
    }

    std::vector<std::string> wrap(const std::string& s, float width, float h)
    {
        std::vector<std::string> lines;
        std::string line;
        size_t i = 0;
        while (i < s.size()) {
            size_t end = s.find(' ', i);
            if (end == std::string::npos) end = s.size();
            std::string word = s.substr(i, end - i);
            i = end + 1;
            if (word.empty()) continue;
            std::string longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && textWidth(longer.c_str(), h) > width) {
                lines.push_back(line);
                line = word;
            } else {
                line = longer;
            }
        }
        if (!line.empty()) lines.push_back(line);
        return lines;
    }

    // The conversation in large letters, over the games' small ones.
    void drawTalk(SDL_Renderer* r)
    {
        talking = padHostTalk(&talk);
        answerRects.clear();
        if (!talking) {
            answerFocus = answerPushed = -1;
            return;
        }
        if (!large()) return;
        talkArea = { picture.x + (talk.left - 2 - (viewW - shownW()) / 2) * picture.w / shownW(), picture.y + (talk.top - 2) * unit, (talk.right - talk.left + 5) * picture.w / shownW(), (talk.bottom - talk.top + 5) * unit };
        float inner = talkArea.w - 20 * unit;
        std::string reply = plain(talk.reply);
        std::vector<std::string> said;
        std::vector<std::vector<std::string>> answers;
        float h = 18.5f * unit, gap = 0, pad = 0, line = 0;
        for (;; h -= 0.75f * unit) {
            line = h * 1.02f;
            gap = h * 0.24f;
            pad = h * 0.16f;
            said = wrap(reply, inner, h);
            float tall = 8 * unit + said.size() * line + gap;
            answers.clear();
            for (const std::string& a : talk.answers) {
                answers.push_back(wrap(plain(a), inner - 10 * unit, h));
                tall += std::max<size_t>(1, answers.back().size()) * line + 2 * pad + gap;
            }
            if (tall <= talkArea.h || h < 10 * unit) break;
        }
        box(r, kIconDisc, talkArea, 8 * unit, { 14, 14, 10, 255 });
        box(r, kIconRing, talkArea, 8 * unit, kEdge);
        float y = talkArea.y + 4 * unit;
        for (const std::string& s : said) {
            text(r, s.c_str(), talkArea.x + 10 * unit, y, h, { 236, 230, 212, 255 });
            y += line;
        }
        y += gap;
        // Answers at the bottom, near the thumbs.
        float rest = 0;
        for (const auto& a : answers) rest += std::max<size_t>(1, a.size()) * line + 2 * pad + gap;
        y = std::max(y, talkArea.y + talkArea.h - rest - 2 * unit);
        for (size_t i = 0; i < answers.size(); i++) {
            SDL_FRect b = { talkArea.x + 5 * unit, y, talkArea.w - 10 * unit, std::max<size_t>(1, answers[i].size()) * line + 2 * pad };
            answerRects.push_back(b);
            bool down = answerPushed == static_cast<int>(i) || answerFocus == static_cast<int>(i);
            box(r, kIconDisc, b, 5 * unit, down ? SDL_Color { 214, 150, 48, 255 } : SDL_Color { 44, 40, 26, 255 });
            for (size_t n = 0; n < answers[i].size(); n++) text(r, answers[i][n].c_str(), b.x + 10 * unit, b.y + pad + n * line - h * 0.02f, h, down ? SDL_Color { 24, 18, 6, 255 } : kInk);
            y += b.h + gap;
        }
    }

    // The newest line of the small green screen, large for a moment.
    void drawNote(SDL_Renderer* r)
    {
        PadScene scene = padHostScene();
        if (noteUntil < SDL_GetTicks() || !large() || (scene != kSceneMap && scene != kSceneTurn && scene != kSceneWait) || talking) return;
        float h = 17 * unit, width = picture.w - 170 * unit;
        std::vector<std::string> lines = wrap(note, width, h);
        if (lines.size() > 4) lines.resize(4);
        float w = 0;
        for (const std::string& s : lines) w = std::max(w, textWidth(s.c_str(), h));
        float tall = lines.size() * h * 1.05f + 6 * unit;
        SDL_FRect b = { picture.x + (picture.w - w) / 2 - 9 * unit, picture.y + (viewH - 106) * unit - tall, w + 18 * unit, tall };
        Uint32 left = noteUntil - SDL_GetTicks();
        Uint8 fade = static_cast<Uint8>(std::min(255u, left * 255 / 400));
        box(r, kIconDisc, b, 6 * unit, { 12, 14, 9, static_cast<Uint8>(fade * 0.8f) });
        for (size_t i = 0; i < lines.size(); i++) text(r, lines[i].c_str(), b.x + (b.w - textWidth(lines[i].c_str(), h)) / 2, b.y + 2 * unit + i * h * 1.05f, h, { 150, 230, 140, fade });
    }

    void drawPointer(SDL_Renderer* r)
    {
        if (control.usedAt == 0 || SDL_GetTicks() - control.usedAt > 8000 || answerFocus >= 0) return;
        float s = (control.down ? 9 : 12) * unit;
        SDL_FRect ring = { control.x - s, control.y - s, 2 * s, 2 * s };
        box(r, kIconRing, { ring.x - unit, ring.y - unit, ring.w + 2 * unit, ring.h + 2 * unit }, s + unit, { 0, 0, 0, 160 });
        box(r, kIconRing, ring, s, { 255, 224, 150, 255 });
        box(r, kIconDisc, { control.x - 2 * unit, control.y - 2 * unit, 4 * unit, 4 * unit }, 2 * unit, { 255, 224, 150, 255 });
    }

    void drawMenu(SDL_Renderer* r)
    {
        menuRects.clear();
        if (!menuOpen) return;
        bool titles = false;
        float shares = 0, w = 128 * unit;
        for (const PadRow& row : menuItems) shares += row.title != 0 ? 0.72f : 1.0f;
        for (const PadRow& row : menuItems) titles = titles || row.title != 0;
        float gap = 3 * unit, h = std::min((titles ? 35 : 40) * unit, (picture.h - 20 * unit - gap * menuItems.size()) / std::max(shares, 1.0f));
        float th = std::min(21 * unit, h * 0.68f);
        for (const PadRow& row : menuItems) {
            float wide = textWidth(row.text.c_str(), row.title != 0 ? th * 0.9f : th) + 24 * unit;
            if (!row.more.empty()) wide += textWidth(row.more.c_str(), th * 0.86f) + 20 * unit;
            w = std::max(w, std::min(wide, picture.w * 0.6f));
        }
        float total = shares * h + gap * menuItems.size() - gap;
        float x = menuX + 26 * unit;
        if (x + w > picture.x + picture.w - 6 * unit) x = menuX - 26 * unit - w;
        x = std::max(x, picture.x + 6 * unit);
        float y = std::min(std::max(menuY - h, picture.y + 8 * unit), picture.y + picture.h - total - 8 * unit);
        SDL_FRect all = { x - 6 * unit, y - 6 * unit, w + 12 * unit, total + 12 * unit };
        box(r, kIconDisc, all, 10 * unit, { 10, 10, 7, 228 });
        box(r, kIconRing, all, 10 * unit, kEdge);
        for (size_t i = 0; i < menuItems.size(); i++) {
            const PadRow& row = menuItems[i];
            SDL_FRect b = { x, y, w, row.title != 0 ? h * 0.72f : h };
            y += b.h + gap;
            menuRects.push_back(row.title != 0 ? SDL_FRect { 0, 0, 0, 0 } : b);
            if (row.title != 0) {
                SDL_Color ink = row.title == 3 ? SDL_Color { 255, 128, 100, 255 } : row.title == 2 ? SDL_Color { 150, 230, 140, 255 } : SDL_Color { 236, 230, 212, 255 };
                float size = th * 0.9f, wide = textWidth(row.text.c_str(), size);
                if (wide > w - 8 * unit) size *= (w - 8 * unit) / wide;
                text(r, row.text.c_str(), b.x + 4 * unit, b.y + (b.h - size) / 2, size, ink);
                continue;
            }
            bool down = menuPushed == static_cast<int>(i);
            SDL_Color ink = down ? SDL_Color { 24, 18, 6, 255 } : kInk;
            box(r, kIconDisc, b, 7 * unit, down ? SDL_Color { 214, 150, 48, 255 } : SDL_Color { 48, 44, 29, 255 });
            float left = titles ? b.x + 12 * unit : b.x + (w - textWidth(row.text.c_str(), th)) / 2;
            if (!row.more.empty()) {
                float small = th * 0.86f;
                left = b.x + 12 * unit;
                text(r, row.more.c_str(), b.x + w - 12 * unit - textWidth(row.more.c_str(), small), b.y + (b.h - small) / 2, small, down ? ink : SDL_Color { 236, 230, 212, 255 });
            }
            text(r, row.text.c_str(), left, b.y + (b.h - th) / 2, th, ink);
        }
    }

#include "pad_loot_ui.h"

    // --- Test script: fingers from a file (PAD_SCRIPT), for play-testing.

    struct Script {
        FILE* file = nullptr;
        Uint32 until = 0;
        bool lifting = false, dragging = false;
        float x1, y1, x2, y2;
        float px = 0, py = 0, from = 0, to = 0; // a pinch
        bool pinching = false;
        Uint32 start = 0, length = 0;
        long line = 0;
    } script;

    void outAt(float gx, float gy, float* x, float* y)
    {
        *x = picture.x + (gx + 0.5f - (viewW - shownW()) / 2) * picture.w / shownW();
        *y = picture.y + (gy + 0.5f) * unit;
    }

    void runScript(SDL_Renderer* r)
    {
        static bool opened = false;
        if (!opened) {
            opened = true;
            const char* path = getenv("PAD_SCRIPT");
            if (path != nullptr) script.file = fopen(path, "r");
        }
        if (script.file == nullptr) return;
        Uint32 now = SDL_GetTicks();
        if (script.dragging) {
            float k = std::min(1.0f, (now - script.start) / static_cast<float>(script.length));
            fingerMove(77, script.x1 + (script.x2 - script.x1) * k, script.y1 + (script.y2 - script.y1) * k);
            if (k < 1) return;
            script.dragging = false;
            script.lifting = true;
            script.until = now + 60;
            return;
        }
        if (script.pinching) {
            float k = std::min(1.0f, (now - script.start) / static_cast<float>(script.length)), d = script.from + (script.to - script.from) * k, x, y;
            outAt(script.px - d / 2, script.py, &x, &y);
            fingerMove(77, x, y);
            outAt(script.px + d / 2, script.py, &x, &y);
            fingerMove(78, x, y);
            if (k < 1) return;
            script.pinching = false;
            fingerUp(78, x, y);
            outAt(script.px - d / 2, script.py, &x, &y);
            fingerUp(77, x, y);
            script.until = now + 200;
            return;
        }
        if (now < script.until) return;
        if (script.lifting) {
            script.lifting = false;
            fingerUp(77, script.x2, script.y2);
            script.until = now + 120;
            return;
        }
        char line[256];
        script.line = ftell(script.file);
        if (fgets(line, sizeof(line), script.file) == nullptr) {
            fclose(script.file);
            script.file = nullptr;
            return;
        }
        char word[32] = "", arg[200] = "";
        float a = 0, b = 0, c = 0, d = 0, e = 300;
        sscanf(line, "%31s %199[^\n]", word, arg);
        int count = sscanf(arg, "%f %f %f %f %f", &a, &b, &c, &d, &e);
        if (strcmp(word, "wait") == 0) {
            script.until = now + static_cast<Uint32>(a);
        } else if (strcmp(word, "map") == 0) {
            // Taps films away until the map is there.
            static int calm = 0;
            calm = padHostScene() == kSceneMap ? calm + 1 : 0;
            script.until = now + 300;
            if (calm < 5) {
                fseek(script.file, script.line, SEEK_SET);
                if (calm == 0 && (now / 300) % 3 == 0) {
                    outAt(340, 20, &script.x2, &script.y2);
                    fingerDown(77, script.x2, script.y2);
                    script.lifting = true;
                    script.until = now + 90;
                }
            } else {
                calm = 0;
            }
        } else if (strcmp(word, "tap") == 0 || strcmp(word, "hold") == 0) {
            outAt(a, b, &script.x2, &script.y2);
            fingerDown(77, script.x2, script.y2);
            script.lifting = true;
            script.until = now + (count > 2 ? static_cast<Uint32>(c) : word[0] == 't' ? 70 : 700);
        } else if (strcmp(word, "press") == 0) {
            outAt(a, b, &script.x2, &script.y2);
            fingerDown(77, script.x2, script.y2);
            script.until = now + 60;
        } else if (strcmp(word, "lift") == 0) {
            fingerUp(77, script.x2, script.y2);
            script.until = now + 120;
        } else if (strcmp(word, "pinch") == 0) {
            // pinch x y from to ms: the distance between two fingers
            script.px = a;
            script.py = b;
            script.from = c;
            script.to = d;
            float x, y;
            outAt(a - c / 2, b, &x, &y);
            fingerDown(77, x, y);
            outAt(a + c / 2, b, &x, &y);
            fingerDown(78, x, y);
            script.pinching = true;
            script.start = now;
            script.length = static_cast<Uint32>(e);
        } else if (strcmp(word, "drag") == 0) {
            outAt(a, b, &script.x1, &script.y1);
            outAt(c, d, &script.x2, &script.y2);
            fingerDown(77, script.x1, script.y1);
            script.dragging = true;
            script.start = now;
            script.length = static_cast<Uint32>(e);
        } else if (strcmp(word, "knob") == 0 || strcmp(word, "pick") == 0) {
            layout();
            bool found = false;
            auto push = [&](const SDL_FRect& rect) {
                script.x2 = rect.x + rect.w / 2;
                script.y2 = rect.y + rect.h / 2;
                fingerDown(77, script.x2, script.y2);
                script.lifting = true;
                script.until = now + 90;
                found = true;
            };
            if (lv.open) {
                std::string wanted = arg;
                std::replace(wanted.begin(), wanted.end(), '_', ' ');
                for (const LootButton& b : lv.buttons) {
                    if (!found && b.words == wanted) push(b.r);
                }
                for (int side = 0; side < 2; side++) {
                    for (size_t i = 0; i < lv.cards[side].size() && i < lv.order[side].size(); i++) {
                        if (!found && lv.loot.side[side][lv.order[side][i]].name == wanted) push(lv.cards[side][i]);
                    }
                }
            } else if (word[0] == 'k') {
                for (const Knob& knob : knobs) {
                    if (!found && strcmp(knob.label, arg) == 0) push(knob.rect);
                }
            } else {
                for (size_t i = 0; i < menuRects.size() && i < menuItems.size(); i++) {
                    if (!found && menuItems[i].title == 0 && menuItems[i].text == arg) push(menuRects[i]);
                }
            }
            if (!found) printf("pad: no %s \"%s\"\n", word, arg);
        } else if (strcmp(word, "key") == 0) {
            padHostKey(static_cast<int>(a));
            script.until = now + 80;
        } else if (strcmp(word, "stick") == 0) {
            // stick 0|1 x y: left or right stick of a controller
            controlAxis(a > 0 ? SDL_CONTROLLER_AXIS_RIGHTX : SDL_CONTROLLER_AXIS_LEFTX, b);
            controlAxis(a > 0 ? SDL_CONTROLLER_AXIS_RIGHTY : SDL_CONTROLLER_AXIS_LEFTY, c);
        } else if (strcmp(word, "button") == 0) {
            controlButton(SDL_GameControllerGetButtonFromString(arg), true);
            controlButton(SDL_GameControllerGetButtonFromString(arg), false);
        } else if (strcmp(word, "answer") == 0) {
            size_t i = static_cast<size_t>(a) - 1;
            if (i < answerRects.size()) {
                script.x2 = answerRects[i].x + answerRects[i].w / 2;
                script.y2 = answerRects[i].y + answerRects[i].h / 2;
                fingerDown(77, script.x2, script.y2);
                script.lifting = true;
                script.until = now + 90;
            } else {
                printf("pad: no answer %s of %zu\n", arg, answerRects.size());
            }
        } else if (strcmp(word, "at") == 0) {
            // A finger rests on the thing of that name.
            std::vector<PadTag> all;
            padHostTags(&all, true);
            bool found = false;
            for (const PadTag& tag : all) {
                if (found || (strcmp(arg, "*") == 0 ? tag.color == 0 || tag.y < 20 || tag.y > 330 || tag.x < 20 || tag.x > viewW - 20 : tag.text != arg)) continue;
                found = true;
                float sx, sy;
                toShown(static_cast<float>(tag.x), static_cast<float>(tag.y + (tag.color > 0 ? 25 : 8)), &sx, &sy);
                outAt(sx, sy, &script.x2, &script.y2);
                fingerDown(77, script.x2, script.y2);
                script.lifting = true;
                script.until = now + 700;
            }
            if (!found) printf("pad: nothing named \"%s\"\n", arg);
        } else if (strcmp(word, "foe") == 0) {
            // A tap on the enemy nearest to the middle.
            std::vector<PadTag> all;
            padHostTags(&all, true);
            float best = 1e9f;
            for (const PadTag& tag : all) {
                float d = hypotf(tag.x - viewW / 2.0f, tag.y - 190.0f);
                d += tag.color == 2 ? 0 : 1000;
                if (tag.color > 0 && d < best && tag.y > 10 && tag.y < 350) {
                    best = d;
                    outAt(static_cast<float>(tag.x), static_cast<float>(tag.y) + 25, &script.x2, &script.y2);
                }
            }
            printf("pad: foe %s, %zu tags\n", best < 1e8f ? "tapped" : "none", all.size());
            if (best < 1e8f) {
                fingerDown(77, script.x2, script.y2);
                script.lifting = true;
                script.until = now + (strcmp(arg, "hold") == 0 ? 700 : 90);
            }
        } else if (strcmp(word, "size") == 0) {
            // The phone is folded or unfolded: size 466x678
            setenv("PAD_SIZE", arg, 1);
        } else if (strcmp(word, "window") == 0) {
            // The phone tells about a new size, even when it is the old one.
            SDL_Event event;
            SDL_zero(event);
            event.type = SDL_WINDOWEVENT;
            event.window.event = SDL_WINDOWEVENT_SIZE_CHANGED;
            SDL_PushEvent(&event);
        } else if (strcmp(word, "app") == 0) {
            // The app is left (app 0) and comes back (app 1).
            SDL_Event event;
            SDL_zero(event);
            event.type = a > 0 ? SDL_APP_DIDENTERFOREGROUND : SDL_APP_WILLENTERBACKGROUND;
            SDL_PushEvent(&event);
        } else if (strcmp(word, "give") == 0 || strcmp(word, "travel") == 0 || strcmp(word, "bodies") == 0 || strcmp(word, "place") == 0 || strcmp(word, "hurt") == 0 || strcmp(word, "shop") == 0 || strcmp(word, "who") == 0 || strcmp(word, "perk") == 0) {
            padHostTest(word, static_cast<int>(a), static_cast<int>(b));
        } else if (strcmp(word, "loot") == 0) {
            // A button of the loot window: loot 2; or a card: loot card 0 3
            char kind[16] = "";
            int side = 0, card = 0, id = atoi(arg);
            sscanf(arg, "%15s %d %d", kind, &side, &card);
            bool isCard = strcmp(kind, "card") == 0 || strcmp(kind, "hold") == 0;
            SDL_FRect r = { -1, -1, 0, 0 };
            if (isCard && card < static_cast<int>(lv.cards[side].size())) r = lv.cards[side][card];
            for (const LootButton& b : lv.buttons) {
                if (!isCard && b.id == id) r = b.r;
            }
            if (r.w > 0) {
                script.x2 = r.x + r.w / 2;
                script.y2 = r.y + r.h / 2;
                fingerDown(77, script.x2, script.y2);
                script.lifting = true;
                script.until = now + (kind[0] == 'h' ? 700 : 80);
            } else {
                printf("pad: no loot %s\n", arg);
            }
        } else if (strcmp(word, "scene") == 0) {
            printf("pad: scene %d %s\n", padHostScene(), arg);
        } else if (strcmp(word, "shot") == 0) {
            SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, outW, outH, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
            const char* folder = getenv("PAD_SHOTS");
            SDL_SaveBMP(s, ((folder != nullptr ? std::string(folder) + "/" : std::string()) + arg).c_str());
            SDL_FreeSurface(s);
        } else if (strcmp(word, "quit") == 0) {
            fflush(stdout);
            _Exit(0);
        }
        fflush(stdout);
    }

} // namespace

// The camera and the status bar only take room on the outer display. The inner
// one has its camera behind the picture, so all of it can be used.
static void covered(int* l, int* t, int* r, int* b)
{
    padPhoneInsets(l, t, r, b);
    int w = 0, h = 0;
    if (padPhoneSize(&w, &h) && std::min(w, h) >= 540) *l = *t = *r = *b = 0;
}

bool padActive() { return active; }

void padInit()
{
#if defined(__APPLE__) && TARGET_OS_IOS
    active = true;
#else
    active = getenv("PAD") != nullptr;
#endif
    if (!active) return;
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    // Both games are drawn 480 lines high, their smallest, so that letters and
    // buttons are as large as they can be; the width follows the screen.
    int w = 0, h = 0, l = 0, t = 0, r = 0, b = 0;
    if (padPhoneSize(&w, &h)) {
        covered(&l, &t, &r, &b);
        w -= l + r;
        h -= t + b;
        if (w > h && h > 0) {
            viewW = std::max(640, static_cast<int>(480.0 * w / h + 0.5)) & ~1;
            viewW = std::min(viewW, 1066);
        }
    }
    viewH = 480;
}

void padViewSize(int* width, int* height)
{
    *width = viewW;
    *height = viewH;
}

bool padEvent(const SDL_Event& event)
{
    if (!active) return false;
    float x = event.tfinger.x * outW, y = event.tfinger.y * outH;
    switch (event.type) {
    case SDL_FINGERDOWN:
        fingerDown(event.tfinger.fingerId, x, y);
        return true;
    case SDL_FINGERMOTION:
        fingerMove(event.tfinger.fingerId, x, y);
        return true;
    case SDL_FINGERUP:
        fingerUp(event.tfinger.fingerId, x, y);
        return true;
    case SDL_KEYDOWN:
        if (!lv.open) return false;
        if (event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) lootBack();
        return true;
    case SDL_CONTROLLERDEVICEADDED:
        SDL_GameControllerOpen(event.cdevice.which);
        return true;
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
        controlButton(event.cbutton.button, event.type == SDL_CONTROLLERBUTTONDOWN);
        return true;
    case SDL_CONTROLLERAXISMOTION:
        controlAxis(event.caxis.axis, event.caxis.value / 32767.0f);
        return true;
    case SDL_APP_WILLENTERBACKGROUND:
        leave(true);
        return true;
    case SDL_APP_DIDENTERFOREGROUND:
        away = false;
        return true;
    }
    return false;
}

bool padMouse(int* x, int* y, int* buttons, int* wheelX, int* wheelY)
{
    if (!active) return false;
    tick();
    Uint32 now = SDL_GetTicks();
    if (finished) {
        // The engine has seen the button come up.
        finished = false;
        if (aimPending) {
            aimPending = false;
            padHostAimDone();
        }
        if (steps.empty()) press = kPressNone;
    }
    stepReads++;
    // The engine must have seen each step: leaving one button, arriving at the
    // next and pressing it take it several looks.
    if (running && !steps.empty() && now - stepAt >= steps.front().ms && stepReads > (steps.front().ms == 0 ? 0 : steps.front().buttons == 0 ? 4 : 2)) {
        finished = steps.front().last;
        steps.pop_front();
        running = false;
    }
    if (!running && !steps.empty() && !finished) {
        Step& step = steps.front();
        if (step.x >= 0) {
            mouseX = step.x;
            mouseY = step.y;
        }
        mouseButtons = step.buttons;
        stepAt = now;
        stepReads = 0;
        running = true;
    }
    *x = mouseX;
    *y = mouseY;
    *buttons = mouseButtons;
    *wheelX = 0;
    *wheelY = 0;
    return true;
}

static Uint32 coverAt = 0;

static void keepCover(SDL_Renderer* renderer)
{
    if (coverAt == 0 || SDL_GetTicks() < coverAt) return;
    coverAt = 0;
    FILE* there = fopen("cover.bmp", "rb");
    if (there != nullptr) {
        fclose(there);
        return;
    }
    SDL_Rect from = { static_cast<int>(picture.x), static_cast<int>(picture.y), static_cast<int>(picture.w), static_cast<int>(picture.h) };
    SDL_Surface* full = SDL_CreateRGBSurfaceWithFormat(0, from.w, from.h, 32, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(0, viewW, viewH, 24, SDL_PIXELFORMAT_RGB24);
    if (full != nullptr && small != nullptr && SDL_RenderReadPixels(renderer, &from, SDL_PIXELFORMAT_ARGB8888, full->pixels, full->pitch) == 0) {
        SDL_SetSurfaceBlendMode(full, SDL_BLENDMODE_NONE);
        SDL_BlitScaled(full, nullptr, small, nullptr);
        SDL_SaveBMP(small, "cover.bmp");
    }
    SDL_FreeSurface(full);
    SDL_FreeSurface(small);
}

// Menus are 640 wide. Where nothing is beside them, they fill the display too.
void padSides(const SDL_Surface* s)
{
    if (!active || s == nullptr || s->format->BytesPerPixel != 4) return;
    int side = (s->w - 640) / 2;
    PadScene scene = padHostScene();
    if (side <= 0 || side > 32 || (scene != kSceneScreen && scene != kSceneWorld)) {
        narrow = false;
        return;
    }
    Uint32 color = s->format->Rmask | s->format->Gmask | s->format->Bmask;
    bool dark = true; // all of it, between two screens
    for (int y = 0; y < s->h; y++) {
        const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(s->pixels) + y * s->pitch);
        for (int x = 0; x < side; x++) {
            if (((row[x] | row[s->w - 1 - x]) & color) != 0) {
                narrow = false;
                return;
            }
        }
        for (int x = side + y % 7; dark && x < s->w - side; x += 7) dark = (row[x] & color) == 0;
    }
    if (!dark) narrow = true;
}

void padBegin(SDL_Renderer* renderer, int width, int height)
{
    if (!active) return;
    viewW = width;
    viewH = height;
    SDL_RenderSetScale(renderer, 1, 1);
    SDL_RenderSetViewport(renderer, nullptr);
    SDL_GetRendererOutputSize(renderer, &outW, &outH);
    int l = 0, t = 0, r = 0, b = 0;
    int phoneW = 0, phoneH = 0;
    covered(&l, &t, &r, &b);
    if (padPhoneSize(&phoneW, &phoneH) && phoneW > 0) {
        float k = static_cast<float>(outW) / phoneW;
        l = static_cast<int>(l * k);
        t = static_cast<int>(t * k);
        r = static_cast<int>(r * k);
        b = static_cast<int>(b * k);
    }
    float w = static_cast<float>(outW - l - r), h = static_cast<float>(outH - t - b);
    unit = std::min(w / width, h / height);
    picture.w = width * unit;
    picture.h = height * unit;
    // A sliver beside the picture is worse than a picture a little wider.
    if (w / picture.w < 1.08f) picture.w = w;
    if (h / picture.h < 1.08f) picture.h = h;
    picture.x = l + (w - picture.w) / 2;
    picture.y = t + (h - picture.h) / 2;
    SDL_Rect view = { static_cast<int>(picture.x + 0.5f), static_cast<int>(picture.y + 0.5f), static_cast<int>(picture.w + 0.5f), static_cast<int>(picture.h + 0.5f) };
    if (narrow) {
        view.w = static_cast<int>(picture.w * width / 640 + 0.5f);
        view.x = static_cast<int>(picture.x - (view.w - picture.w) / 2);
    }
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderSetViewport(renderer, &view);
    SDL_RenderSetScale(renderer, static_cast<float>(view.w) / width, picture.h / height);
}

static void standStill(SDL_Renderer* renderer);

// --- Films

static bool filmOn = false, filmNew = false;
static int filmW = 0, filmH = 0;
static std::vector<Uint32> filmPixels;
static SDL_Texture* filmTexture = nullptr;
static SDL_Renderer* filmOwner = nullptr;
static std::string filmWords;

void padFilm(bool on)
{
    filmOn = active && on;
    filmNew = false;
    filmW = filmH = 0;
    filmWords.clear();
}

bool padFilmFrame(const unsigned char* pixels, int width, int height, int pitch, const SDL_Color* colors)
{
    if (!filmOn || width <= 0 || height <= 0) return false;
    Uint32 colour[256];
    for (int i = 0; i < 256; i++) colour[i] = 0xFF000000u | colors[i].r << 16 | colors[i].g << 8 | colors[i].b;
    filmPixels.resize(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) filmPixels[static_cast<size_t>(y) * width + x] = colour[pixels[y * pitch + x]];
    }
    filmW = width;
    filmH = height;
    filmNew = true;
    return true;
}

bool padFilmWords(const char* words)
{
    if (!filmOn) return false;
    filmWords = plain(words);
    return true;
}

// --- The zoomed map

static SDL_Texture* wideTexture = nullptr;
static int wideW = 0, wideH = 0, wideLeft = 0, wideTop = 0;
static bool wideShown = false;

static void drawZoomed(SDL_Renderer* r, SDL_Texture* game)
{
    PadScene scene = padHostScene();
    int bx = 0, by = 0;
    bool borrowed = false;
    if (onMap(scene)) {
        borrowed = padHostBorrowed(&bx, &by);
        if (zoom == 1 && lookX == 0 && lookY == 0 && !borrowed) {
            wideShown = false;
            return;
        }
        padHostMapSize(&mapW, &mapH);
        float left, top, right, bottom;
        toCamera(0, 0, &left, &top);
        toCamera(static_cast<float>(mapW), static_cast<float>(mapH), &right, &bottom);
        wideLeft = static_cast<int>(floorf(left));
        wideTop = static_cast<int>(floorf(top));
        int w = static_cast<int>(ceilf(right)) - wideLeft + 1, h = static_cast<int>(ceilf(bottom)) - wideTop + 1;
        static std::vector<unsigned int> pixels;
        Uint64 begin = SDL_GetPerformanceCounter();
        padHostWide(w, h, wideLeft - bx, wideTop - by, &pixels);
        static int count = 0;
        if (getenv("PAD_LOG") != nullptr && ++count % 50 == 0) printf("pad: zoom %.2f look %.0f,%.0f drawn %dx%d in %.2f ms\n", zoom, lookX, lookY, w, h, (SDL_GetPerformanceCounter() - begin) * 1000.0 / SDL_GetPerformanceFrequency());
        if (wideTexture == nullptr || w > wideW || h > wideH) {
            if (wideTexture != nullptr) SDL_DestroyTexture(wideTexture);
            wideW = std::max(wideW, w);
            wideH = std::max(wideH, h);
            wideTexture = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, wideW, wideH);
            if (wideTexture == nullptr) return;
        }
        SDL_SetTextureScaleMode(wideTexture, zoom < 1 ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
        SDL_Rect to = { 0, 0, w, h };
        SDL_UpdateTexture(wideTexture, &to, pixels.data(), w * 4);
        wideShown = true;
    } else if (scene == kSceneWorld || !padHostMapShown()) {
        wideShown = false;
    }
    // Behind the bag and other windows the map stays as it was.
    if (!wideShown || wideTexture == nullptr) return;
    float kx = picture.w / viewW, ky = picture.h / viewH;
    SDL_Rect clip = { static_cast<int>(picture.x), static_cast<int>(picture.y), static_cast<int>(picture.w + 0.5f), static_cast<int>(mapH * ky + 0.5f) };
    SDL_RenderSetClipRect(r, &clip);
    SDL_FRect to = { picture.x + (mapW / 2.0f + (wideLeft - mapW / 2.0f - lookX) * zoom) * kx, picture.y + (mapH / 2.0f + (wideTop - mapH / 2.0f - lookY) * zoom) * ky, wideW * zoom * kx, wideH * zoom * ky };
    SDL_RenderCopyF(r, wideTexture, nullptr, &to);
    SDL_RenderSetClipRect(r, nullptr);
    std::vector<SDL_Rect> windows;
    padHostOverMap(&windows);
    SDL_Rect all = { 0, 0, viewW, viewH };
    for (const SDL_Rect& w : windows) {
        SDL_Rect from;
        if (!SDL_IntersectRect(&w, &all, &from)) continue;
        SDL_FRect at = { picture.x + from.x * kx, picture.y + from.y * ky, from.w * kx, from.h * ky };
        SDL_RenderCopyF(r, game, &from, &at);
    }
}

// A new renderer can lie at the same address as the old one, so its address
// says nothing about whether the textures are still there.
void padRendererGone()
{
    atlas = nullptr;
    atlasOwner = nullptr;
    filmTexture = nullptr;
    filmOwner = nullptr;
    wideTexture = nullptr;
    wideShown = false;
    lootPictures.clear();
}

static void drawFilm(SDL_Renderer* renderer)
{
    if (!filmOn || filmW == 0) return;
    int w = 0, h = 0;
    if (filmTexture != nullptr && filmOwner == renderer) SDL_QueryTexture(filmTexture, nullptr, nullptr, &w, &h);
    if (w != filmW || h != filmH) {
        if (filmTexture != nullptr && filmOwner == renderer) SDL_DestroyTexture(filmTexture);
        filmTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, filmW, filmH);
        filmOwner = renderer;
        if (filmTexture == nullptr) return;
        SDL_SetTextureScaleMode(filmTexture, SDL_ScaleModeLinear);
        filmNew = true;
    }
    if (filmNew) SDL_UpdateTexture(filmTexture, nullptr, filmPixels.data(), filmW * 4);
    filmNew = false;

    // The whole display: first a little is cut off, then the picture is
    // stretched a little, and only very wide films lose more at their sides.
    float wide = static_cast<float>(filmW) / filmH, screen = static_cast<float>(outW) / outH;
    float off = std::max(wide / screen, screen / wide), stretch = std::min(std::max(off / 1.08f, 1.0f), 1.15f);
    float cut = stretch / off; // how much of the longer side stays
    SDL_Rect from = { 0, 0, filmW, filmH };
    if (wide > screen) {
        from.w = std::min(filmW, static_cast<int>(filmW * cut + 0.5f));
        from.x = (filmW - from.w) / 2;
    } else {
        from.h = std::min(filmH, static_cast<int>(filmH * cut + 0.5f));
        from.y = (filmH - from.h) / 2;
    }
    SDL_RenderCopy(renderer, filmTexture, &from, nullptr);

    if (filmWords.empty()) return;
    float size = 19 * unit;
    std::vector<std::string> lines = wrap(filmWords, outW * 0.8f, size);
    float most = 0;
    for (const std::string& s : lines) most = std::max(most, textWidth(s.c_str(), size));
    float tall = lines.size() * size * 1.05f + 6 * unit;
    SDL_FRect b = { (outW - most) / 2 - 10 * unit, outH - tall - 14 * unit, most + 20 * unit, tall };
    box(renderer, kIconDisc, b, 6 * unit, { 0, 0, 0, 150 });
    for (size_t i = 0; i < lines.size(); i++) text(renderer, lines[i].c_str(), (outW - textWidth(lines[i].c_str(), size)) / 2, b.y + 2 * unit + i * size * 1.05f, size, { 245, 242, 232, 255 });
}

void padEnd(SDL_Renderer* renderer, SDL_Texture* game)
{
    if (!active) return;
    SDL_RenderSetScale(renderer, 1, 1);
    SDL_RenderSetViewport(renderer, nullptr);
    keepCover(renderer);
    makeAtlas(renderer);
    if (!filmOn && !lv.open) drawZoomed(renderer, game);
    if (filmOn && filmW > 0) {
        drawFilm(renderer);
        runScript(renderer);
        standStill(renderer);
        return;
    }
    if (lv.open) {
        drawLoot(renderer);
        drawPointer(renderer);
        runScript(renderer);
        standStill(renderer);
        return;
    }
    drawTalk(renderer);
    if (menuOpen) {
        drawMenu(renderer);
    } else {
        drawTags(renderer);
        drawNote(renderer);
        drawKnobs(renderer);
    }
    drawPointer(renderer);
    if (savedNoteUntil > SDL_GetTicks()) {
        text(renderer, "SAVED", picture.x + picture.w - textWidth("SAVED", 13 * unit) - 18 * unit, picture.y + 12 * unit, 13 * unit, { 255, 214, 120, 200 });
    }
    if (inFight && padHostScene() == kSceneWait) {
        const char* words = rushing ? ">>  FAST" : "HOLD TO SPEED UP";
        float h = 15 * unit, w = textWidth(words, h);
        SDL_FRect b = { picture.x + (picture.w - w) / 2 - 7 * unit, picture.y + 6 * unit, w + 14 * unit, 19 * unit };
        box(renderer, kIconDisc, b, 5 * unit, kDark);
        text(renderer, words, b.x + 7 * unit, b.y + 2 * unit, h, rushing ? SDL_Color { 255, 190, 80, 255 } : kInk);
    }
    runScript(renderer);
    standStill(renderer);
}

PadPress padPress() { return press; }

bool padPointerRests()
{
    return steps.empty() && !running && !finished && track != kPressing && SDL_GetTicks() - lastStepAt > 900;
}

void padBeyond(int* x, int* y)
{
    *x = *y = 0;
    if (zoom >= 1) return;
    *x = static_cast<int>(mapW / 2.0f / zoom - mapW / 2.0f);
    *y = static_cast<int>(mapH / 2.0f / zoom - mapH / 2.0f);
}

unsigned int padTicks() { return SDL_GetTicks() - pausedMs; }

unsigned int padGameTicks()
{
    static unsigned int last = padTicks(), clock = last;
    unsigned int now = padTicks();
    clock += (now - last) * padSpeed() / 100;
    last = now;
    return clock;
}

int padSpeed() { return rushing ? 400 : 100; }

void padArrived()
{
    arrived = active;
    arrivedAt = SDL_GetTicks();
}

void padSpot()
{
    if (!active || atSpot) return;
    PadScene scene = padHostScene();
    inFight = scene == kSceneTurn;
    bool calm = scene == kSceneMap || scene == kSceneTurn;
    if (leaveWanted && calm) {
        leaveWanted = false;
        save(kAutoLeave);
        return;
    }
    if (arrived && scene == kSceneMap && !padHostSpecialPointer() && SDL_GetTicks() - arrivedAt > 1200) {
        arrived = false;
        save(kAutoArea);
    }
}

void padFight()
{
    if (!active) return;
    inFight = true;
    // Fights that stop and start again count as one.
    if (fightSavedAt != 0 && SDL_GetTicks() - fightSavedAt < 45000) return;
    fightSavedAt = std::max(1u, SDL_GetTicks());
    arrived = false;
    save(kAutoFight);
}

void padHurt(int damage, bool hero)
{
    if (active && damage > 0) padPhoneBump(hero ? 1 : 0);
}

static std::string heardWords;

std::string padHeard()
{
    std::string words;
    words.swap(heardWords);
    return words;
}

void padNote(const char* text)
{
    if (!active || text == nullptr) return;
    std::string words = plain(text);
    if (words.empty()) return;
    heardWords += (heardWords.empty() ? "" : "  ") + words;
    if (heardWords.size() > 300) heardWords.erase(0, heardWords.size() - 300);
    // Lines that come together stay together.
    Uint32 now = SDL_GetTicks();
    static Uint32 last = 0;
    note = now - last < 250 && note.size() + words.size() < 160 && noteUntil > now ? note + "  " + words : words;
    last = now;
    noteUntil = now + 2600 + static_cast<Uint32>(note.size()) * 35;
}

// Everything waits here while the phone is folded or the app is away.
static void standStill(SDL_Renderer* renderer)
{
    if (!away && !folded) return;
    // First the game's loop gets a chance to save.
    if (leaveWanted && SDL_GetTicks() - leaveAt < 500) return;
    leaveWanted = false;
    padPhoneStay(false);
    Uint32 start = SDL_GetTicks();
    SDL_PauseAudioDevice(1, 1);
    SDL_PauseAudioDevice(2, 1);
    bool here = false;
    while ((away || folded) && !here) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_CONTROLLERBUTTONDOWN && folded && !away) here = true;
            if (event.type == SDL_APP_WILLENTERBACKGROUND) away = true;
            if (event.type == SDL_APP_DIDENTERFOREGROUND) away = false;
            if (event.type == SDL_FINGERUP && folded && !away) here = true;
            if (event.type == SDL_QUIT) {
                SDL_PushEvent(&event);
                here = true;
                break;
            }
        }
        int w = 0, h = 0, pw = 0, ph = 0;
        if (padPhoneSize(&pw, &ph) && std::min(pw, ph) >= 540) shut = folded = false;
        if (!away && folded) {
            SDL_GetRendererOutputSize(renderer, &w, &h);
            SDL_RenderSetViewport(renderer, nullptr);
            SDL_RenderSetScale(renderer, 1, 1);
            SDL_SetRenderDrawColor(renderer, 14, 14, 12, 255);
            SDL_RenderClear(renderer);
            float u = std::min(w, h) / 100.0f;
            auto middle = [&](const char* s, float y, float size, SDL_Color c) {
                size *= std::min(1.0f, w * 0.9f / textWidth(s, size));
                text(renderer, s, (w - textWidth(s, size)) / 2, y, size, c);
            };
            middle("PAUSED", h / 2 - 18 * u, 16 * u, { 255, 214, 120, 255 });
            middle("Unfold the phone to play on", h / 2 + 2 * u, 7 * u, { 236, 228, 208, 255 });
            middle("or tap to play here", h / 2 + 12 * u, 5 * u, { 176, 160, 128, 255 });
            runScript(renderer);
            SDL_RenderPresent(renderer);
        } else {
            runScript(renderer);
        }
        SDL_Delay(30);
    }
    folded = false;
    SDL_PauseAudioDevice(1, 0);
    SDL_PauseAudioDevice(2, 0);
    pausedMs += SDL_GetTicks() - start;
}

void padLootShow(const PadLoot& loot)
{
    if (!lv.open) {
        // A new one; the order chosen last stays.
        int sort = lv.sort;
        lv = LootView();
        lv.sort = sort;
        lv.open = true;
        if (track != kIdle) track = kDone;
        steps.clear();
        running = finished = false;
        mouseButtons = 0;
        press = kPressNone;
    }
    lv.loot = loot;
    lootArrange();
}

bool padLootWish(PadLootWish* wish)
{
    if (lv.wishes.empty()) return false;
    *wish = lv.wishes.front();
    lv.wishes.erase(lv.wishes.begin());
    return true;
}

void padLootSay(const std::string& words)
{
    lv.words = words;
    lv.wordsUntil = SDL_GetTicks() + 3500;
}

void padLootAway(bool away)
{
    lv.open = !away;
    lv.down = false;
    lv.wishes.clear();
}

void padLootHide()
{
    lv.open = false;
}

void padShowNames()
{
    tagsUntil = SDL_GetTicks() + 7000;
    tagsAt = 0;
}

void padWalkTo(int x, int y)
{
    padHostWalkMode();
    click(x, y, kPressTap);
}

int padMenu(const std::vector<PadRow>& items)
{
    // The finger may still be down from the hold; it doesn't choose.
    steps.clear();
    running = finished = false;
    mouseButtons = 0;
    float shownX = static_cast<float>(mouseX), shownY = static_cast<float>(mouseY);
    if (press == kPressHold && hit == kHitMap) toShown(shownX, shownY, &shownX, &shownY);
    outAt(shownX, shownY, &menuX, &menuY);
    menuItems = items;
    menuRects.clear();
    menuChoice = -1;
    menuPushed = -1;
    menuOpen = true;
    if (track != kIdle) track = kDone;
    while (menuOpen) padHostPump();
    press = kPressNone;
    if (aimPending) {
        aimPending = false;
        padHostAimDone();
    }
    return menuChoice;
}

void padCover()
{
    coverAt = SDL_GetTicks() + 1500;
}

bool padHidesCursor()
{
    return active && press != kPressDrag;
}

} // namespace fallout
