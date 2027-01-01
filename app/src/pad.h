// Touch controls for phones, shared by Fallout 1 and Fallout 2.
//
// pad.cc knows nothing about either game. It turns fingers into a virtual
// mouse, draws the big buttons over the picture, and asks the "host" (one file
// per game, pad_host1.cc and pad_host2.cc) what is under a finger.
#pragma once

#include <SDL.h>

#include <string>
#include <vector>

// Answered by the phone (phone_ios.mm), with stand-ins elsewhere. Inset and
// size share one unit, whatever it is.
void padPhoneInsets(int* left, int* top, int* right, int* bottom);
bool padPhoneSize(int* width, int* height); // as it is held
void padPhoneBump(int strength);
void padPhoneStay(bool on); // asks for a moment to finish when the app is left

namespace fallout {

// What the player is looking at.
enum PadScene {
    kSceneScreen, // menus, inventory, talking: everything that isn't the map
    kSceneMap, // walking around
    kSceneTurn, // a fight, the player's turn
    kSceneWait, // a fight, somebody else's turn, or the game is busy
    kSceneWorld, // the world map
};

// What is under a finger on a screen.
enum PadHit {
    kHitNothing,
    kHitButton, // press at once, so that holding "+" keeps counting
    kHitItem, // a thing in a bag: tap, hold and drag mean different things
    kHitMap, // the ground
    kHitOutside, // beside a small window: closes it
    kHitWorld,
    kHitWeapon, // the weapon in the bar
};

// How the current press of the virtual mouse came to be.
enum PadPress { kPressNone, kPressTap, kPressHold, kPressDrag };

struct PadTag {
    int x, y;
    std::string text;
    int color; // 0 thing, 1 person, 2 enemy
};

// Called by the engine.
bool padActive();
void padInit(); // before the window is made
void padViewSize(int* width, int* height); // the size the engine should draw
bool padEvent(const SDL_Event& event); // true: it was a finger, and is done
bool padMouse(int* x, int* y, int* buttons, int* wheelX, int* wheelY); // buttons: 1 left, 2 right
void padSides(const SDL_Surface* picture); // looks whether a menu leaves the sides black
void padBegin(SDL_Renderer* renderer, int width, int height); // before the picture is drawn
void padEnd(SDL_Renderer* renderer, SDL_Texture* game); // the zoomed map and the buttons
bool padPointerRests(); // no finger has used the pointer for a while
void padBeyond(int* x, int* y); // how far the zoomed out map reaches past the engine's view
void padRendererGone(); // its textures went with it
PadPress padPress();
struct PadRow {
    std::string text, more; // more: at the right end
    int title; // 0 something to choose; else a heading: 1 thing, 2 person, 3 enemy
};
int padMenu(const std::vector<PadRow>& rows); // big list, returns the choice, -1 for none
// The loot window. The host shows two lists and is told what the player wants.
struct PadFact {
    std::string first, second;
    double score = 0; // for comparing with what is worn; 0 doesn't compare
    bool less = false; // less is better
    std::string other = ""; // the same of what is worn
    int better = 0;
};
struct PadThing {
    int id = 0, fid = 0, count = 1, weight = 0, value = 0; // weight and value of one
    int kind = 4; // the tab: 1 weapons and ammo, 2 armor, 3 food and health, 4 misc, 5 junk
    std::string name, amount, heavy, words;
    bool container = false;
    std::vector<PadFact> facts;
    std::string versus; // the worn thing it is compared with
    int better = 0; // 1 better than it, -1 worse
    double power = 0; // how good a weapon or armor is for this hero
    bool held = false; // the hand in use
    std::string slot; // "HAND 1", for the equipped things
    bool empty = false, picked = false; // nothing in that slot; on the table of a trade
    std::vector<std::pair<int, std::string>> actions; // wishes, for the bag and the shop
};
struct PadLoot {
    int mode = 0; // 0 loot, 1 the own bag, 2 a trade
    std::string stats; // a line at the bottom of the bag
    int ask = 0, offer = 0; // the two sides of a trade
    bool gift = false; // a companion: nothing has to be paid
    std::string title, mine;
    std::vector<PadThing> side[2]; // there, and the player's own
    int carried = 0, limit = 0, bodies = 0;
    bool steal = false, near = false, inside = false;
};
struct PadLootWish {
    enum What : int { kTake, kPut, kTakeAll, kClose, kNear, kBack, kOpenThere, kOpenMine,
        kEquip, kEquipOther, kUnequip, kUse, kDrop, kUnload, kReload, kPutIn, kTakeOut, kPick, kUnpick, kEven, kDeal } what = kClose;
    int thing = -1, count = 0; // an id
    std::vector<int> things;
};
void padLootShow(const PadLoot& loot);
bool padLootWish(PadLootWish* wish);
void padLootSay(const std::string& words);
void padLootHide();
void padLootAway(bool away); // steps aside for a window of the game
std::string padHeard(); // what the game wrote since the last call
void padShowNames(); // every name on the map, for some seconds
void padWalkTo(int x, int y);
bool padHidesCursor();
void padCover(); // the main menu is up: its picture is kept for the list of games
unsigned int padTicks(); // the clock: stands still while paused
unsigned int padGameTicks(); // the same with padSpeed in it, for Fallout 1
int padSpeed(); // in percent: faster while a finger rests on somebody else's turn
void padArrived(); // a map was loaded, but not by loading a save
void padSpot(); // the engine's loop is at a point where saving is fine
void padFight(); // a fight is about to begin
void padHurt(int damage, bool hero); // a blow landed
void padNote(const char* text); // a line for the small green screen
// Films fill the display: padFilm(true) before one, padFilm(false) after it.
void padFilm(bool on);
bool padFilmFrame(const unsigned char* pixels, int width, int height, int pitch, const SDL_Color* colors); // true: taken
bool padFilmWords(const char* text); // the subtitle from now on; true: taken

// Answered by the game's own part.
PadScene padHostScene();
PadHit padHostHit(int x, int y, int* outX, int* outY);
// Finds what a finger on the map means and readies the game's pointer for it.
// Returns false when nothing should happen.
bool padHostAim(int x, int y, int* outX, int* outY);
void padHostWalkMode();
void padHostAimDone();
bool padHostScroll(int dx, int dy); // one step of the world map
bool padHostMapShown();
void padHostMapSize(int* width, int* height);
bool padHostBorrow(int dx, int dy); // moves the engine's view without the player seeing it
bool padHostBorrowed(int* dx, int* dy);
void padHostGiveBack();
void padHostWide(int width, int height, int left, int top, std::vector<unsigned int>* pixels); // the map, as large as asked
void padHostOverMap(std::vector<SDL_Rect>* windows); // the bar and small signs
int padHostPan(int dx, int dy); // the map, in pixels; 1 moved sideways, 2 up or down
void padHostHoldMenu(); // what a finger resting on the map can do; the engine calls it
int padHostHero(int* x, int* y); // where the hero stands on the screen; the tile
bool padHostAttackArmed();
void padHostArmAttack(bool on);
bool padHostSpecialPointer(); // a skill or an item waits for its target
void padHostCancelPointer();
void padHostTags(std::vector<PadTag>* tags, bool all);
void padHostPump(); // one turn of the game's own waiting loop
void padHostKey(int scancode);
void padHostPause(bool paused);
std::string padHostAttackName();
bool padHostSave(int slot); // counted from 0
bool padHostMainMenu();
struct PadTalk {
    std::string reply;
    std::vector<std::string> answers;
    int left, top, right, bottom; // the place of the two text windows
};
void padHostTest(const char* what, int a, int b); // sets a scene for a test script
bool padHostPicture(int fid, int* width, int* height, std::vector<unsigned int>* pixels);
bool padHostTalk(PadTalk* talk); // false: nobody talks, or something is in front

} // namespace fallout
