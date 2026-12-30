// The first screen: the list of games on the phone.
//
// Every game is a folder with the player's own files. The installer adds a
// small file "duo.txt" to it: the title in the first line, the engine (1 for
// Fallout, 2 for Fallout 2) in the second, a few words in the third, and a
// number for the order in the fourth. Lines after that go into the [system]
// part of the engine's settings.
#include <SDL.h>
#include <SDL_main.h>

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include <zlib.h>

#include "pad.h"
#include "pad_atlas.h"
#include "saves.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && TARGET_OS_IOS
const char* iOSGetDocumentsPath();
#endif

namespace fallout {
int duoMain(int argc, char* argv[]);
}

namespace fallout1 {
int duoMain(int argc, char* argv[]);
}

using namespace fallout;

namespace {

struct Game {
    std::string system;
    std::string folder, title, words;
    int engine = 0, order = 100;
    SDL_Texture* cover = nullptr;
    int coverW = 0, coverH = 0;
    SDL_FRect card = {}, go = {};
    std::vector<DuoSave> saves;
};

std::vector<Game> games;
SDL_Texture* atlas = nullptr;
float scrollBy = 0;

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> filesIn(const std::string& folder)
{
    std::vector<std::string> names;
    if (DIR* dir = opendir(folder.c_str())) {
        while (dirent* entry = readdir(dir)) names.push_back(entry->d_name);
        closedir(dir);
    }
    return names;
}

std::string line(FILE* file)
{
    char buffer[300] = "";
    if (fgets(buffer, sizeof(buffer), file) == nullptr) return "";
    std::string s = buffer;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

void findGames(const std::string& home)
{
    games.clear();
    for (const std::string& name : filesIn(home)) {
        if (name[0] == '.') continue;
        std::string folder = home + "/" + name;
        struct stat info;
        if (stat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) continue;
        Game game;
        game.folder = folder;
        game.title = name;
        bool master = false, second = false;
        for (const std::string& file : filesIn(folder)) {
            std::string f = lower(file);
            if (f == "master.dat") master = true;
            if (f == "patch000.dat" || f == "fallout2.exe" || f == "f2_res.dat" || f == "fallout2.cfg") second = true;
        }
        if (FILE* file = fopen((folder + "/duo.txt").c_str(), "r")) {
            game.title = line(file);
            game.engine = atoi(line(file).c_str());
            game.words = line(file);
            std::string order = line(file);
            if (!order.empty()) game.order = atoi(order.c_str());
            // Where a mod keeps its files, as "critter_patches=mod.dat".
            for (std::string more = line(file); !more.empty(); more = line(file)) game.system += more + "\n";
            fclose(file);
        }
        // While the installer is still copying, the game isn't there yet.
        if (!master || access((folder + "/duo.part").c_str(), F_OK) == 0) continue;
        if (game.engine != 1 && game.engine != 2) game.engine = second ? 2 : 1;
        game.saves = duoSaves(folder);
        games.push_back(game);
    }
    std::sort(games.begin(), games.end(), [](const Game& a, const Game& b) { return a.order != b.order ? a.order < b.order : a.title < b.title; });
}

void part(SDL_Renderer* r, SDL_Rect from, SDL_FRect to, SDL_Color c)
{
    SDL_SetTextureColorMod(atlas, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(atlas, c.a);
    SDL_RenderCopyF(r, atlas, &from, &to);
}

float text(SDL_Renderer* r, const std::string& s, float x, float y, float h, SDL_Color c, bool draw = true)
{
    float k = h / kGlyphH, start = x;
    for (char letter : s) {
        int ch = static_cast<unsigned char>(letter);
        if (ch < 32 || ch > 126) ch = '?';
        const auto& g = kGlyphs[ch - 32];
        if (draw) part(r, { g.x, g.y, g.w, kGlyphH }, { x - 2 * k, y, g.w * k, h }, c);
        x += g.adv * k;
    }
    return x - start;
}

void fill(SDL_Renderer* r, SDL_FRect b, SDL_Color c)
{
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRectF(r, &b);
}

const SDL_Color kGold = { 255, 214, 120, 255 };
const SDL_Color kDim = { 176, 160, 128, 255 };

void load(SDL_Renderer* r)
{
    std::vector<unsigned char> alpha(kAtlasW * kAtlasH);
    uLongf size = static_cast<uLongf>(alpha.size());
    uncompress(alpha.data(), &size, kAtlasZ, sizeof(kAtlasZ));
    std::vector<Uint32> pixels(alpha.size());
    for (size_t i = 0; i < alpha.size(); i++) pixels[i] = 0xFFFFFFu | (static_cast<Uint32>(alpha[i]) << 24);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    atlas = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kAtlasW, kAtlasH);
    SDL_UpdateTexture(atlas, nullptr, pixels.data(), kAtlasW * 4);
    SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
    for (Game& game : games) {
        if (SDL_Surface* s = SDL_LoadBMP((game.folder + "/cover.bmp").c_str())) {
            game.cover = SDL_CreateTextureFromSurface(r, s);
            game.coverW = s->w;
            game.coverH = s->h;
            SDL_FreeSurface(s);
        }
    }
}

void draw(SDL_Renderer* r, int pushed, bool onGo)
{
    int w = 0, h = 0, il = 0, it = 0, ir = 0, ib = 0, pw = 0, ph = 0;
    SDL_GetRendererOutputSize(r, &w, &h);
    padPhoneInsets(&il, &it, &ir, &ib);
    float k = padPhoneSize(&pw, &ph) && pw > 0 ? static_cast<float>(w) / pw : 1;
    float unit = std::min(w, h) / 100.0f;
    float left = il * k + 6 * unit, right = w - ir * k - 6 * unit, top = it * k + 5 * unit;

    SDL_SetRenderDrawColor(r, 14, 14, 12, 255);
    SDL_RenderClear(r);
    text(r, "WASTELAND DUO", left, top, 8 * unit, kGold);

    float cardsTop = top + 14 * unit;
    if (games.empty()) {
        text(r, "No games here yet.", left, cardsTop, 6 * unit, kGold);
        text(r, "Plug the phone into your PC and open the Wasteland Duo installer.", left, cardsTop + 9 * unit, 4 * unit, kDim);
        SDL_RenderPresent(r);
        return;
    }

    // As many beside each other as fit with a good size.
    float gap = 3 * unit;
    int columns = std::max(1, std::min(static_cast<int>(games.size()), static_cast<int>((right - left + gap) / (56 * unit + gap))));
    if (games.size() > 4) columns = std::max(columns, 3);
    float cw = std::min((right - left - gap * (columns - 1)) / columns, 100 * unit);
    float ch = cw * 0.75f + (games.size() > 4 ? 9 : 14) * unit;
    if (games.size() <= static_cast<size_t>(columns)) {
        ch = std::min(ch, h - ib * k - 5 * unit - cardsTop);
    }
    int rows = (static_cast<int>(games.size()) + columns - 1) / columns;
    float tall = rows * (ch + gap);
    scrollBy = std::max(std::min(scrollBy, 0.0f), std::min(0.0f, h - 3 * unit - cardsTop - tall));

    SDL_Rect clip = { 0, static_cast<int>(cardsTop - 2 * unit), w, h };
    SDL_RenderSetClipRect(r, &clip);
    for (size_t i = 0; i < games.size(); i++) {
        Game& game = games[i];
        SDL_FRect b = { left + (i % columns) * (cw + gap), cardsTop + scrollBy + (i / columns) * (ch + gap), cw, ch };
        game.card = b;
        bool down = pushed == static_cast<int>(i) && !onGo;
        fill(r, { b.x - unit * 0.4f, b.y - unit * 0.4f, b.w + unit * 0.8f, b.h + unit * 0.8f }, down ? SDL_Color { 255, 190, 80, 255 } : SDL_Color { 104, 80, 38, 255 });
        fill(r, b, { 30, 28, 22, 255 });
        // Back to the newest save, whoever made it.
        game.go = {};
        float button = game.saves.empty() ? 0 : (games.size() > 4 ? 9 : 13) * unit;
        if (button > 0) {
            game.go = { b.x + 2 * unit, b.y + b.h - button, b.w - 4 * unit, button - 2 * unit };
            bool lit = pushed == static_cast<int>(i) && onGo;
            fill(r, game.go, lit ? SDL_Color { 255, 224, 150, 255 } : SDL_Color { 224, 160, 56, 255 });
            const SDL_Color ink = { 24, 18, 6, 255 };
            float big = game.go.h * 0.72f, wide = text(r, "CONTINUE", 0, 0, big, ink, false);
            std::string more = game.saves[0].place + ", " + duoAgo(game.saves[0].when);
            float small = big * 0.62f, rest = text(r, more, 0, 0, small, ink, false);
            float space = game.go.w - wide - 6 * unit;
            if (space < rest * 0.6f) more.clear();
            small *= std::min(1.0f, space / std::max(rest, 1.0f));
            text(r, "CONTINUE", more.empty() ? game.go.x + (game.go.w - wide) / 2 : game.go.x + 2 * unit, game.go.y + (game.go.h - big) / 2, big, ink);
            text(r, more, game.go.x + game.go.w - std::min(rest, space) - 2 * unit, game.go.y + (game.go.h - small) / 2, small, ink);
            b.h -= button;
        }
        float words = game.words.empty() || games.size() > 4 ? 9 * unit : 14 * unit;
        SDL_FRect picture = { b.x, b.y, b.w, b.h - words };
        if (game.cover != nullptr) {
            // Fills its place; what is too much is cut off evenly.
            float want = picture.w / picture.h, has = static_cast<float>(game.coverW) / game.coverH;
            SDL_Rect from = { 0, 0, game.coverW, game.coverH };
            if (has > want) {
                from.w = static_cast<int>(game.coverH * want);
                from.x = (game.coverW - from.w) / 2;
            } else {
                from.h = static_cast<int>(game.coverW / want);
            }
            SDL_RenderCopyF(r, game.cover, &from, &picture);
        } else {
            fill(r, picture, game.engine == 1 ? SDL_Color { 58, 66, 48, 255 } : SDL_Color { 44, 58, 74, 255 });
            std::string number = game.title.substr(0, 1);
            float size = picture.h * 0.6f;
            text(r, number, picture.x + (picture.w - text(r, number, 0, 0, size, kGold, false)) / 2, picture.y + picture.h * 0.2f, size, { 255, 214, 120, 60 });
        }
        float size = 6 * unit, wide = text(r, game.title, 0, 0, size, kGold, false);
        size *= std::min(1.0f, (b.w - 5 * unit) / wide);
        text(r, game.title, b.x + 2.5f * unit, picture.y + picture.h + 1.2f * unit, size, kGold);
        if (words > 10 * unit) {
            text(r, game.words, b.x + 2.5f * unit, picture.y + picture.h + 8.4f * unit, 3.6f * unit, kDim);
        }
    }
    SDL_RenderSetClipRect(r, nullptr);
    SDL_RenderPresent(r);
}

int choose()
{
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
    SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER);
    int w = 1200, h = 900;
    padPhoneSize(&w, &h);
#if defined(__APPLE__)
    SDL_Window* window = SDL_CreateWindow("Wasteland Duo", 0, 0, w, h, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI);
#else
    SDL_Window* window = SDL_CreateWindow("Wasteland Duo", 0, 0, w, h, 0);
#endif
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    load(renderer);

    const char* wanted = getenv("DUO_GAME"); // for tests
    int chosen = -1, pushed = -1;
    bool onGo = false;
    float downY = 0, lastY = 0;
    bool moved = false;
    Uint32 start = SDL_GetTicks();
    while (chosen < 0) {
        int outW = 0, outH = 0;
        SDL_GetRendererOutputSize(renderer, &outW, &outH);
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            float x = event.tfinger.x * outW, y = event.tfinger.y * outH;
            switch (event.type) {
            case SDL_QUIT:
                exit(0);
            case SDL_CONTROLLERDEVICEADDED:
                SDL_GameControllerOpen(event.cdevice.which);
                break;
            case SDL_CONTROLLERBUTTONDOWN:
                // A controller walks from card to card; A goes on with the newest save.
                if (games.empty()) break;
                if (event.cbutton.button == SDL_CONTROLLER_BUTTON_A && pushed >= 0) {
                    chosen = pushed;
                    if (onGo) duoContinueSlot = games[pushed].saves[0].slot;
                } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT || event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                    int n = static_cast<int>(games.size());
                    pushed = pushed < 0 ? 0 : (pushed + (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? n - 1 : 1)) % n;
                    onGo = !games[pushed].saves.empty();
                } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP || event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
                    pushed = std::max(pushed, 0);
                    onGo = event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN && !games[pushed].saves.empty();
                }
                break;
            case SDL_FINGERDOWN:
                pushed = -1;
                moved = false;
                downY = lastY = y;
                for (size_t i = 0; i < games.size(); i++) {
                    const SDL_FRect& b = games[i].card;
                    if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
                        pushed = static_cast<int>(i);
                        const SDL_FRect& g = games[i].go;
                        onGo = g.h > 0 && y >= g.y - g.h * 0.2f;
                    }
                }
                break;
            case SDL_FINGERMOTION:
                if (SDL_fabsf(y - downY) > std::min(outW, outH) / 60.0f) {
                    moved = true;
                    pushed = -1;
                }
                if (moved) scrollBy += y - lastY;
                lastY = y;
                break;
            case SDL_FINGERUP:
                if (pushed >= 0) {
                    padPhoneBump(1);
                    chosen = pushed;
                    if (onGo) duoContinueSlot = games[pushed].saves[0].slot;
                }
                break;
            }
        }
        draw(renderer, pushed, onGo);
        if (wanted != nullptr && SDL_GetTicks() - start > 600) {
            if (const char* shot = getenv("DUO_SHOT")) {
                SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, outW, outH, 32, SDL_PIXELFORMAT_ARGB8888);
                draw(renderer, pushed, onGo);
                SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
                SDL_SaveBMP(s, shot);
                SDL_FreeSurface(s);
            }
            if (*wanted == '-') exit(0);
            chosen = atoi(wanted);
            if (getenv("DUO_CONTINUE") != nullptr && !games[chosen].saves.empty()) duoContinueSlot = games[chosen].saves[0].slot;
        }
        SDL_Delay(8);
    }
    for (Game& game : games) {
        if (game.cover != nullptr) SDL_DestroyTexture(game.cover);
    }
    SDL_DestroyTexture(atlas);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return chosen;
}

// What makes the games comfortable on a phone, unless the player's own
// settings say something else.
void settings(const Game& game)
{
    std::string path = game.folder + (game.engine == 1 ? "/fallout.cfg" : "/fallout2.cfg");
    if (access(path.c_str(), F_OK) == 0) return;
    if (FILE* file = fopen(path.c_str(), "w")) {
        fputs("[preferences]\nrunning=1\nitem_highlight=1\nsubtitles=1\nplayer_speed=0\ncombat_speed=25\n", file);
        if (!game.system.empty()) fprintf(file, "[system]\n%s", game.system.c_str());
        fclose(file);
    }
}

void copyFile(const std::string& from, const std::string& to)
{
    FILE* in = fopen(from.c_str(), "rb");
    if (in == nullptr) return;
    if (FILE* out = fopen(to.c_str(), "wb")) {
        static char buffer[65536];
        size_t n;
        while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0) fwrite(buffer, 1, n, out);
        fclose(out);
    }
    fclose(in);
}

} // namespace

int main(int argc, char* argv[])
{
#if defined(__APPLE__) && TARGET_OS_IOS
    std::string home = iOSGetDocumentsPath();
    while (home.size() > 1 && home.back() == '/') home.pop_back();
#else
    const char* folder = getenv("DUO_HOME");
    std::string home = folder != nullptr ? folder : ".";
    setenv("PAD", "1", 1);
#endif
    char* base = SDL_GetBasePath();
    std::string resources = base != nullptr ? base : "./";
    SDL_free(base);

    findGames(home);
#if defined(__APPLE__)
    if (games.empty()) {
        // An empty folder doesn't show in the Files app.
        if (FILE* file = fopen((home + "/Games go here.txt").c_str(), "w")) {
            fputs("The Wasteland Duo installer on your PC puts the games into this folder.\n", file);
            fclose(file);
        }
    }
#endif
    const Game& game = games[static_cast<size_t>(choose()) % std::max<size_t>(games.size(), 1)];
    settings(game);
    if (game.engine == 2) copyFile(resources + "ce.dat", game.folder + "/ce.dat");
    if (chdir(game.folder.c_str()) != 0) return 1;
    return game.engine == 1 ? fallout1::duoMain(argc, argv) : fallout::duoMain(argc, argv);
}
