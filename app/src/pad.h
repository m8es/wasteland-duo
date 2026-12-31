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
void padEnd(SDL_Renderer* renderer); // draws the buttons
void padRendererGone(); // its textures went with it
PadPress padPress();
int padMenu(const std::vector<std::string>& items); // big list, returns the choice, -1 for none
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
bool padHostAim(int x, int y, bool hold, int* outX, int* outY);
void padHostAimDone();
bool padHostScroll(int dx, int dy); // one step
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
bool padHostTalk(PadTalk* talk); // false: nobody talks, or something is in front

} // namespace fallout
