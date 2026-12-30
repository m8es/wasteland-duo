# Wasteland Duo

An iPhone app that plays your own copies of Fallout, Fallout 2 and games made with Fallout 2, built for the iPhone Duo's large display, with large touch controls. It isn't sold and isn't connected to the makers of the games.

**There are no game files in this repository, in its builds or in its releases.** You need your own copy of each game. The Windows installer copies it from your PC to your phone.

## Playing by touch

- Tap the ground to walk, a thing to use it, a person to talk.
- Hold a finger on something for the list: look, use, use a skill on it.
- Drag to look around.
- SHOW names everything you can use. ATTACK, then a target, starts a fight.
- In a bag: tap for the list, drag to your hand or armor. When searching or trading, a tap moves a thing across.
- Tap beside a small window to close it.

## What is here

- `app/`: the list of games, the touch controls, and the parts that connect them to each engine
- `patches/`: this app's changes to the engines and to SDL
- `fetch.sh`: brings the engines at fixed versions and applies the patches
- `installer/`: the Windows installer

GitHub builds the iPhone app on every change (Actions, "iPhone app").

## Whose work this is

- [Fallout Community Edition](https://github.com/alexbatalov/fallout1-ce) and [Fallout 2 Community Edition](https://github.com/fallout2-ce/fallout2-ce), by Alexander Batalov and contributors, under the Sustainable Use License. `patches/fallout1.patch` and `patches/fallout2.patch` are modified versions of them: touch controls, one app for both, repairs. The code in `app/` builds on them and is under the same license: free for personal, non-commercial use.
- [SDL](https://libsdl.org), zlib license. `patches/sdl2.patch` changes it for iOS 27.
- [Oswald](https://github.com/googlefonts/OswaldFont), SIL Open Font License, see `app/art/Oswald-OFL.txt`.
- [isideload](https://github.com/nab138/isideload) and [idevice](https://github.com/jkcoxson/idevice), MIT license, in the installer.
