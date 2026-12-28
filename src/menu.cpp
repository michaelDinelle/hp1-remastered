#include "menu.h"
#include "gl.h"
#include "touch.h"
#include "aim.h"
#include "first.h"
#include "script.h"
#include "ui.h"
#include "video.h"
#include <algorithm>
#include <dirent.h>
#include <filesystem>
#include <functional>
#include <map>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

Settings settings;
enum Page { NONE, START, LOAD, OPTIONS, LEVEL, ASK, PAUSE };
static const bool MODERN = HP == 1; // a panel of glass over the living world; the second game has its gold and night sky
struct Row {
    std::string label, value, help;
    std::function<void()> act;           // Enter or a click
    std::function<void(int)> turn;       // left and right
    float slider = -1;                   // 0..1, or none
    std::function<void(float)> drag;
    const char *section = nullptr;       // a heading above it
    bool live = false;                   // ...which is the world itself
    std::function<void()> show;          // what it does, in the card's window
    const char *on = nullptr, *off = nullptr; // a choice of two
    bool is = false;
};
static Page page, behind[4];
static int hot_behind[4], depth, hot, tab, grab = -1;
static bool above;         // the arrows are in the bar on top...
static int cell;           // ...at this part of it: 0 is the way back, then the pages
static float scroll, wish; // how far the list has moved up, and how far it should
static std::vector<Row> rows;
static float mouse_x = -1, mouse_y = -1, opened, glide;
static bool dragging, titled; // titled: there is no game behind the menu
static std::string question;
static std::function<void()> yes;
static float seconds() { return now_ns() / 1e9f; }
bool menu_open() { return page != NONE; }

// --- pictures of ours ---
static std::string art_dir() {
    const char *b = SDL_GetBasePath();
    std::string d = std::string(b ? b : "") + "art/";
    if (const char *e = getenv("COS_ART")) d = e;
    return d;
}
const Picture &our_picture(const char *name) {
    static std::map<std::string, Picture> known;
    auto [i, fresh] = known.try_emplace(name);
    if (fresh)
        if (SDL_Surface *s = SDL_LoadPNG((art_dir() + name).c_str())) {
            SDL_Surface *c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
            i->second = make_picture(c->pixels, c->w, c->h);
            glTexParameterf(GL_TEXTURE_2D, 0x84FE, 16); // it turns: narrow does not mean small
            SDL_DestroySurface(s), SDL_DestroySurface(c);
        }
    return i->second;
}
void butterfly(float x, float y, float size, float turn, Color c = 0xffffffff) { // x, y: its middle; turn: around its long axis
    const Picture &p = our_picture("butterfly.png"); // the ribs' front, the ribs' sides, the glass
    float co = cosf(turn), si = sinf(turn), thick = size * .068f, near = co < 0 ? -thick : thick;
    auto layer = [&](float z, int cell, float light) {
        float w = size * (fabsf(co) < .07f ? copysignf(.07f, co) : co); // from the edge it is still a slab
        auto lit = [&](int k) { return (u32)SDL_min((c >> k & 255) * light, 255.f) << k; };
        ui_picture(p, x + z * si - w / 2, y - size / 2, w, size, lit(24) | lit(16) | lit(8) | (c & 255), (cell + .01f) / 3, 0, (cell + .99f) / 3, 1);
    };
    float side = 1 + .3f * fabsf(si);
    int n = SDL_clamp((int)(thick * fabsf(si) * ui_fineness() * 1.4f), 2, 48); // so many slices of metal in each half, the glass nearer to the front
    for (int i = 0; i < n; i++) layer(-near + near * i / n, 1, (.6f + .35f * i / n) * side);
    for (int i = 0; i < n; i++) {
        if (i == n / 2) layer(near / 2, 2, .85f + .4f * fabsf(co));
        layer(near * i / n, 1, (.95f + .3f * i / n) * side);
    }
    layer(near, 0, .8f + .3f * SDL_max(0.f, cosf((co < 0 ? turn + (float)M_PI : turn) + .5f)));
}
static float spin() { return seconds() * 2.1f; }

// --- the player's choices, kept next to the saved games ---
#define HOME HP == 1 ? "C:\\user\\Harry Potter" : "C:\\user\\Harry Potter II"
static std::string home() { return host_path(HOME); }
struct Field {
    const char *name;
    float *f;
    bool *b;
    int *i;
};
static std::vector<Field> fields() {
    Settings &s = settings;
    return {{"lens", &s.lens}, {"brightness", &s.bright}, {"music", &s.music}, {"sounds", &s.sound}, {"mouse speed", &s.speed},
            {"full screen", 0, &s.full}, {"invert", 0, &s.invert}, {"center camera", 0, &s.center}, {"drink potions", 0, &s.quaff},
            {"subtitles", 0, &s.subtitles}, {"screen sync", 0, &s.sync}, {"original look", 0, &s.old_look}, {"shake", 0, &s.shake}, {"malfoid", 0, &s.malfoid}, {"broom", 0, &s.broom},
            {"difficulty", 0, 0, &s.difficulty}};
}
static void save_settings() {
    if (FILE *f = fopen((home() + "/settings.txt").c_str(), "w")) {
        for (Field &x : fields()) x.f ? fprintf(f, "%s = %.3f\n", x.name, *x.f) : fprintf(f, "%s = %d\n", x.name, x.b ? *x.b : *x.i);
        fclose(f);
    }
}
static void load_settings() {
    if (FILE *f = fopen((home() + "/settings.txt").c_str(), "r")) {
        char l[200];
        while (fgets(l, 200, f))
            for (Field &x : fields()) {
                size_t n = strlen(x.name);
                if (strncmp(l, x.name, n) || strncmp(l + n, " = ", 3)) continue;
                float v = (float)atof(l + n + 3);
                if (x.f) *x.f = v;
                if (x.b) *x.b = v != 0;
                if (x.i) *x.i = (int)v;
            }
        fclose(f);
    }
}
static void tell(const char *fmt, ...) {
    char b[300];
    va_list a;
    va_start(a, fmt), vsnprintf(b, 300, fmt, a), va_end(a);
    console(b);
}
void full_screen(bool on) {
    if (hidden || !window) return;
    if (((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0) != on) SDL_SetWindowFullscreen(window, on);
}
static void apply() { // to the game: called after a change, and in every new level
    const Settings &s = settings;
    lens = s.lens;
    u32 h = player();
    if (!h) return;
    const float whole = HP == 1 ? 255 : 1;
    tell(HP == 1 ? "set ini:Engine.Engine.AudioDevice MusicVolume %.0f" : "set ini:Engine.Engine.AudioDevice MusicVolume %f", s.music * whole);
    tell(HP == 1 ? "set ini:Engine.Engine.AudioDevice SoundVolume %.0f" : "set ini:Engine.Engine.AudioDevice SoundVolume %f", s.sound * whole);
    set_flag(h, "bInvertBroomPitch", s.broom);
    set_flag(h, "bInvertMouse", s.invert), set_flag(h, "bAutoCenterCamera", s.center), set_flag(h, "bAutoQuaff", s.quaff);
    if (u32 a = var(h, "MouseSensitivity")) F32(a) = 2 + s.speed * 15; // in the middle 100 points of the mouse turn Harry by 17 degrees
    set_flag(h, "bMaxMouseSmoothing", s.old_look);
    if (u32 a = var(h, "Difficulty")) M8(a) = s.difficulty;
    keep_beat(true);
    original_look(s.old_look);
    full_screen(s.full);
}

// --- saved games: each game has a folder of its own ---
struct Slot {
    int number;
    time_t when;
    std::string place;
    Picture shot;
};
static std::vector<Slot> slots;
static std::string slot_dir(int n) { return home() + "/Save/Game " + std::to_string(n); }
static std::string place_name(const std::string &level) {
    if constexpr (HP == 1) { // it knows them itself
        std::string n = game_text("Dobby", "n_" + level.substr(0, level.find('.'))), t = game_text("HPMenu", "level_name_" + n);
        return t.empty() ? "Hogwarts" : t;
    }
    static const char *names[][2] = {
        {"PrivetDr", "Number Four, Privet Drive"}, {"FlyingFordCutScene", "The Flying Car"}, {"Adv1Willow", "The Whomping Willow"},
        {"Entryhall_hub", "The Entrance Hall"}, {"Grandstaircase_hub", "The Grand Staircase"}, {"Grounds_hub", "The Castle Grounds"},
        {"Grounds_Night", "The Grounds at Night"}, {"Ch1Rictusempra", "The Rictusempra Challenge"}, {"Ch2Skurge", "The Skurge Challenge"},
        {"Ch3Diffindo", "The Diffindo Challenge"}, {"Ch4Spongify", "The Spongify Challenge"}, {"Ch6WizardCard", "The Bronze Card Challenge"},
        {"Ch7Gryffindor", "The Gryffindor Challenge"}, {"Adv3DungeonQuest", "The Dungeons"}, {"Adv4Greenhouse", "The Greenhouses"},
        {"Adv6Goyle", "In Search of Goyle"}, {"Adv7SlythComRoom", "The Slytherin Common Room"}, {"Adv8Forest", "The Forbidden Forest"},
        {"Adv9Aragog", "Aragog's Lair"}, {"Adv11aCorridor", "The Hidden Corridor"}, {"Adv11bSecrets", "Below the School"},
        {"Adv12Chamber", "The Chamber of Secrets"}, {"Quidditch", "The Quidditch Pitch"}, {"Quidditch_Intro", "Quidditch Practice"},
        {"Arena", "The Duelling Club"}, {"BeanRewardRoom", "The Bean Bonus Room"}, {"GreatHall_G", "The Great Hall"}, {"Sepia_Hallway", "Riddle's Memory"}};
    for (auto &n : names)
        if (!strcasecmp(n[0], level.substr(0, level.find('.')).c_str())) return n[1];
    return level.substr(0, 4) == "Duel" ? "The Duelling Club" : "Hogwarts";
}
static void find_slots() {
    for (Slot &s : slots) drop_picture(s.shot);
    slots.clear();
    for (int n = 1; n < 100; n++) {
        struct stat st;
        if (stat((slot_dir(n) + "/Save0.usa").c_str(), &st)) continue;
        Slot s = {n, st.st_mtime, "Hogwarts"};
        if (FILE *f = fopen((slot_dir(n) + "/place.txt").c_str(), "r")) {
            char b[100] = "";
            if (fgets(b, 100, f)) s.place = place_name(b);
            fclose(f);
        }
        if (SDL_Surface *p = SDL_LoadBMP((slot_dir(n) + "/picture.bmp").c_str())) {
            SDL_Surface *c = SDL_ConvertSurface(p, SDL_PIXELFORMAT_ABGR8888);
            s.shot = make_picture(c->pixels, c->w, c->h);
            SDL_DestroySurface(p), SDL_DestroySurface(c);
        }
        slots.push_back(s);
    }
    std::sort(slots.begin(), slots.end(), [](const Slot &a, const Slot &b) { return a.when > b.when; });
}
static void use_slot(int n) { // where the engine saves and loads from now on
    mkdir((home() + "/Save").c_str(), 0755), mkdir(slot_dir(n).c_str(), 0755), mkdir((slot_dir(n) + "/cache").c_str(), 0755);
    std::string p = std::string(HOME) + "\\Save\\Game " + std::to_string(n) + "\\";
    u32 sys = M32(export_addr("Core", "?GSys@@3PAVUSystem@@A")), all = var(sys, "Paths"), paths = all ? M32(all) : 0;
    for (const char *n : {"SavePath", "CachePath"})
        if (u32 a = var(sys, n)) put_string(a, p);
        else logf_("the engine has no %s\n", n);
    for (u32 i = 0; paths && i < M32(all + 4); i++)
        if (utf8(M32(paths + 12 * i)).find(".usa") != std::string::npos) put_string(paths + 12 * i, p + "*.usa");
}
static int current;
static std::vector<u32> small;
static const int SW = 480, SH = 270;
extern bool grab_small(std::vector<u32> &to, int w, int h); // render.cpp
static std::string pictured; // a game saved as its level began: its picture is taken when there is something to see
static float picture_at;
static void write_picture(const std::string &d) {
    if (small.empty()) return;
    SDL_Surface *s = SDL_CreateSurfaceFrom(SW, SH, SDL_PIXELFORMAT_ABGR8888, small.data(), SW * 4), *b = SDL_ConvertSurface(s, SDL_PIXELFORMAT_BGR24);
    SDL_SaveBMP(b, (d + "/picture.bmp").c_str()), SDL_DestroySurface(s), SDL_DestroySurface(b);
}
void remember_picture() {
    static float last;
    if (page != NONE || seconds() - last < .4f || !player() || flag(player(), "bShowLoadingScreen") || flag(book(), "bIsOpen")) return;
    last = seconds();
    grab_small(small, SW, SH);
    if (!pictured.empty() && last > picture_at && !flag(console(), "bNoDrawWorld")) write_picture(pictured), pictured.clear();
}
void saved(const std::string &file) {
    std::string d = file.substr(0, file.rfind('/'));
    if (FILE *f = fopen((d + "/place.txt").c_str(), "w")) fputs(HP == 1 ? name_of(M32(obj(player(), "XLevel") + 0x18)).c_str() : text(obj(player(), "Level"), "LevelEnterText").c_str(), f), fclose(f); // 0x18: the file it came from
    if (float t = real(obj(player(), "Level"), "TimeSeconds"); HP == 1 && t < 3) pictured = d, picture_at = seconds() + 2.5f;
    else write_picture(d);
}

// --- the game's own sounds for menus ---
static void play(const char *name, float volume) {
    u32 sound = settings.sound ? load_object("Sound", ("HPSounds." + std::string(name)).c_str()) : 0;
    if (!sound) return;
    static u32 library, how = HP == 1 ? export_addr("Galaxy", "?PlaySoundW@UGalaxyAudioSubsystem@@UAEHPAVAActor@@HPAVUSound@@VFVector@@MMM@Z")
                                      : export_addr("ALAudio", "?PlaySound@UALAudioSubsystem@@UAEHPAVAActor@@HPAVUSound@@VFVector@@MMMHMM@Z");
    if (!library) each_object([](u32 o) { if (is_a(o, HP == 1 ? "GalaxyAudioSubsystem" : "ALAudioSubsystem")) library = o; });
    auto bits = [](float f) { u32 b; return memcpy(&b, &f, 4), b; };
    u32 h = player(), at = var(h, "Location");
    // as the game's menu book does it: heard anywhere, also while the world stands still; each replaces the one before
    if constexpr (HP == 1) return library && h ? void(guest_call(how, {h, 0x7f0006, sound, M32(at), M32(at + 4), M32(at + 8), bits(volume), bits(100000), bits(1)}, library)) : void();
    if (library && h) guest_call(how, {h, 0x7f0006, sound, M32(at), M32(at + 4), M32(at + 8), bits(volume), bits(100000), bits(1), 0x114, 0, 0}, library);
}

// --- moving between pages ---
static void show(Page p) { page = p, hot = 0, grab = -1, above = dragging = false, scroll = wish = 0, opened = seconds(); }
static void go(Page p) { hot_behind[depth & 3] = hot, behind[depth++ & 3] = page, show(p); }
static void still(bool on) { // the world, while our page is open
    if constexpr (HP == 1) run(player(), "SetPause", {{"bPause", on}});
}
static void back() {
    if (page == START) return;
    if (page == PAUSE) still(false);
    if (page == OPTIONS) save_settings();
    int was = depth > 0 ? hot_behind[(depth - 1) & 3] : 0;
    show(depth > 0 ? behind[--depth & 3] : NONE);
    hot = was;
}
static float curtain; // since when a new level is on its way: the old one must not blink through
static void close_all() { still(false), depth = 0, page = NONE, titled = false, view.on = false; }
static void ask(const std::string &q, std::function<void()> f) { question = q, yes = f, go(ASK), hot = 1; }
static void travel(const char *level) {
    if (u32 b = book())
        if (flag(b, "bIsOpen")) run(b, "CloseBook");
    if constexpr (HP == 1) tell("open %s", level); // ChangeLevel would save the game there
    else run(console(), "ChangeLevel", {{"lev", 0, level}, {"flag", 0}});
    curtain = seconds();
}
static void new_game() {
    find_slots();
    int n = 1;
    for (bool taken = true; taken; n += taken) {
        taken = false;
        for (Slot &s : slots) taken |= s.number == n;
    }
    use_slot(current = n);
    save_settings(), close_all();
    if constexpr (HP == 1) { // its story book opens first
        u32 pages = obj(book(), "SlotPage");
        run(pages, "SetSelectedSlot", {{"Slot", 0}});
        run(book(), "OpenBook", {{"PageName", 0, "SLOT"}}), run(pages, "CreateSelectedSlot");
        return;
    }
    travel("PrivetDr.unr");
}
static void quidditch() { // the first game's own pages for it
    save_settings(), close_all();
    run(obj(book(), "SlotPage"), "SetSelectedSlot", {{"Slot", (u32)-1}});
    run(book(), "OpenBook", {{"PageName", 0, "QUIDMATCH"}});
}
static void load(int n) {
    use_slot(current = n);
    close_all();
    if (u32 b = book())
        if (flag(b, "bIsOpen")) run(b, "CloseBook");
    curtain = seconds();
    if constexpr (HP == 1) run(obj(book(), "SlotPage"), "SetSelectedSlot", {{"Slot", 0}}), run(obj(book(), "SlotPage"), "LoadSelectedSlot");
    else console("LoadGame 0");
}
void open_options() { depth = 0, page = NONE, go(OPTIONS); }
void open_load() { depth = 0, page = NONE, find_slots(), go(LOAD); }
static void to_title() { travel(START_LEVEL), titled = true, depth = 0, find_slots(), show(START); }
void open_pause() { // instead of the game's own page for it
    if (titled || !player() || flag(console(), "bLocked")) return;
    still(true), depth = 0, find_slots(), show(PAUSE);
}
void open_start() { titled = true, depth = 0, find_slots(), show(START); }
void open_leave() {
    depth = 0, page = NONE;
    ask("Leave this game? What happened since your last save will be lost.", to_title);
}

// --- keys ---
struct Action {
    const char *label, *command; // what the game calls it
};
static const Action first[] = {{"Forward", "MoveForward | Button bBroomPitchUp"}, {"Back", "MoveBackward | Button bBroomPitchDown"},
                               {"Left", "RotLeft | StrafeLeft | Button bBroomYawLeft"}, {"Right", "RotRight | StrafeRight | Button bBroomYawRight"},
                               {"Cast a spell", "AltFire"}, {"Jump", "Jump"}, {"Broom: faster", "Button bBroomBoost"}, {"Broom: slower", "Button bBroomBrake"}};
static const Action second[] = {{"Forward", "MoveForward"}, {"Back", "MoveBackward"}, {"Step left", "StrafeLeft"}, {"Step right", "StrafeRight"},
                                {"Cast a spell", "AltFire"}, {"Jump", "Jump"}, {"Drink a potion", "Button bDrinkWiggenwell"},
                                {"Map", "button bOpenMap"}, {"Skip a scene", "button bSkipCutScene"}};
static const Action *const actions = HP == 1 ? first : second;
static const int ACTIONS = HP == 1 ? SDL_arraysize(first) : SDL_arraysize(second);
static std::vector<std::string> parts(const std::string &b) { // a key can do several things at once
    std::vector<std::string> all;
    for (size_t i = 0; i < b.size();) {
        size_t e = std::min(b.find('|', i), b.size());
        std::string p = b.substr(i, e - i);
        while (!p.empty() && p[0] == ' ') p.erase(0, 1);
        while (!p.empty() && p.back() == ' ') p.pop_back();
        if (!p.empty()) all.push_back(p);
        i = e + 1;
    }
    return all;
}
static std::string answer(const char *command) { // what the engine's console says to it
    static u32 exec = export_addr("WinDrv", "?Exec@UWindowsViewport@@UAEHPBGAAVFOutputDevice@@@Z");
    static std::string got;
    static u32 ear = 0;
    if (!ear) {
        ear = gmalloc(8), M32(ear) = gmalloc(8);
        M32(M32(ear)) = METHOD((u32, u32 t, u32) { got += utf8(t); });
    }
    got.clear();
    u32 line = gwide(command), at = 0x28, table = export_addr("WinDrv", "??_7UWindowsViewport@@6BFExec@@@");
    while (at < 0x40 && M32(viewport + at) != table) at += 4;
    guest_call(exec, {line, ear}, viewport + at);
    gfree(line);
    return got;
}
static std::string key_name(int vk) { return answer(("KEYNAME " + std::to_string(vk)).c_str()); }
static std::string binding(int vk) { return answer(("KEYBINDING " + key_name(vk)).c_str()); }
static bool does(const std::string &b, const char *cmd) { // the first of them tells
    for (auto &p : parts(b))
        if (!strcasecmp(p.c_str(), parts(cmd)[0].c_str())) return true;
    return false;
}
static std::string nice(std::string k) {
    static const char *t[][2] = {{"LeftMouse", "Left button"}, {"RightMouse", "Right button"}, {"MiddleMouse", "Middle button"}, {"Ctrl", "Control"}, {"Escape", "Esc"}};
    for (auto &x : t)
        if (k == x[0]) return x[1];
    return k;
}
static std::string keys_for(const Action &a) {
    static std::map<std::string, std::pair<float, std::string>> known; // asking takes a moment
    auto &[when, s] = known[a.command];
    if (seconds() - when < 1 && grab < 0) return s;
    when = seconds(), s.clear();
    int n = 0;
    for (int k = 1; k < 0xe0 && n < 3; k++)
        if (does(binding(k), a.command)) s += (n++ ? ", " : "") + nice(key_name(k));
    return s.empty() ? "none" : s;
}
bool menu_grab(int vk) {
    if (grab < 0) return false;
    const Action &a = actions[grab];
    grab = -1;
    if (vk == 27) return true;
    for (int k = 1; k < 0xe0; k++) { // the old keys lose this action, and keep the others they have
        std::string b = binding(k), rest;
        if (!does(b, a.command)) continue;
        auto all = parts(a.command);
        for (auto &p : parts(b))
            if (std::none_of(all.begin(), all.end(), [&](auto &x) { return !strcasecmp(x.c_str(), p.c_str()); })) rest += (rest.empty() ? "" : " | ") + p;
        tell("SET Input %s %s", key_name(k).c_str(), rest.c_str());
    }
    std::string b = binding(vk);
    tell("SET Input %s %s%s%s", key_name(vk).c_str(), b.c_str(), b.empty() ? "" : " | ", a.command);
    return true;
}

// --- what is on each page ---
static const char *tabs[] = {"Picture", "Sound", "Controls", "Game"};
static std::string percent(float v) { return std::to_string((int)(v * 100 + .5f)) + "%"; }
static Row slide(const char *label, float &v, float lo, float hi, float step, const char *help, std::function<std::string()> say = nullptr) {
    Row r;
    r.label = label, r.help = help, r.slider = (v - lo) / (hi - lo), r.value = say ? say() : percent(r.slider);
    r.turn = [&v, lo, hi, step](int d) { v = SDL_clamp(v + d * step, lo, hi), apply(); };
    r.drag = [&v, lo, hi](float k) { v = lo + SDL_clamp(k, 0.f, 1.f) * (hi - lo), apply(); };
    return r;
}
static Row choice(const char *label, bool &v, const char *help, const char *on = "On", const char *off = "Off") {
    Row r;
    r.label = label, r.help = help, r.value = v ? on : off, r.on = on, r.off = off, r.is = v;
    r.act = [&v] { v = !v, apply(); };
    r.turn = [&v](int) { v = !v, apply(); };
    return r;
}
// What a setting does, played in the card's window: drawn below, with the rest.
static void show_world(), show_shake(), show_window(), show_torn(), show_music(), show_sounds(), show_words(), show_speed(), show_tilt(), show_level(), show_keys(), show_spell(), show_potion(), show_malfoy(), show_broom();
static void build() {
    rows.clear();
    auto add = [](const char *l, std::function<void()> f, const char *help = "") { rows.push_back({l, "", help, f}); };
    static const char *levels[] = {"Easy", "Medium", "Hard"};
    if (page == START) {
        if (!slots.empty()) {
            rows.push_back({"Continue", "", "", [] { load(slots[0].number); }});
            rows.back().help = slots[0].place;
        }
        if constexpr (HP == 1) add("New Game", new_game, "Begin the first year at Hogwarts");
        else add("New Game", [] { go(LEVEL), hot = settings.difficulty; }, "Begin the second year at Hogwarts");
        if (!slots.empty()) add("Load Game", [] { find_slots(), go(LOAD); }, "Go back to one of your saved games");
        if constexpr (HP == 1) add("Quidditch", quidditch, "Practise on the broom, or play a match for a house");
        add("Options", [] { go(OPTIONS); }, "Picture, sound, controls and more");
        if (!PAD) add("Quit", [] { extern void leave(); leave(); }, "");
    } else if (page == PAUSE) {
        add("Resume", [] { back(); });
        if (!flag(book(), "bPlayingQuidditch")) add("Folio Magi", [] { close_all(), run(book(), "OpenBook", {{"PageName", 0, "FOLIO"}}); });
        add("Options", [] { go(OPTIONS); });
        if (!slots.empty()) add("Load Game", [] { find_slots(), go(LOAD); });
        add("Main Menu", [] { ask("Leave this game? What happened since your last save will be lost.", to_title); });
    } else if (page == LEVEL) {
        static const char *about[] = {"Spells come slowly, and enemies tire soon", "As the game was meant to be", "Spells come three times as fast, and enemies endure"};
        for (int i = 0; i < 3; i++) add(levels[i], [i] { settings.difficulty = i, new_game(); }, about[i]);
        add("Back", [] { back(); }, "");
    } else if (page == LOAD) {
        for (Slot &s : slots) {
            char b[64];
            strftime(b, 64, "%e %B, %H:%M", localtime(&s.when));
            int n = s.number;
            rows.push_back({s.place, b, "", [n] {
                                if (titled) load(n);
                                else ask("Load this game? What happened since your last save will be lost.", [n] { load(n); });
                            }});
        }
        if (rows.empty()) add("There are no saved games yet", [] { back(); }, "The game is saved when Harry touches one of the glowing books.");
        if (!MODERN) rows[0].section = "Your games";
    } else if (page == ASK) {
        add("Yes", [] { auto f = yes; back(), f(); });
        add("No", [] { back(); });
    } else if (page == OPTIONS) {
        Settings &s = settings;
        const char *section = nullptr;
        auto put = [&](Row r, void (*show)() = nullptr) { r.section = section, section = nullptr, r.show = show, r.live = show == show_world || show == show_malfoy || show == show_window, rows.push_back(r); };
        if (tab == 0) {
            section = "View";
            put(slide("Field of view", s.lens, .8f, 1.35f, .05f, "How much of the world you see to Harry's left and right. A wide view shows more, a narrow one brings everything closer.", [] {
                float k = (float)width / 480 / (4 / 3.f);
                return std::to_string((int)(2 * atanf(k * settings.lens) * 180 / (float)M_PI + .5f)) + "\u00b0";
            }), show_world);
            put(slide("Brightness", s.bright, 0, 1, .05f, "Set it so that you can only just make out what is in the dark corners."), show_world);
            put(choice("Camera shake", s.shake, "The picture trembles when something heavy lands nearby."), show_shake);
            section = "Screen";
            if (!PAD) put(choice("Window", s.full, "The whole screen, or a window beside your other ones. \u2318F changes it at any time.", "Full screen", "Window"), show_window);
            put(choice("Smooth pictures", s.sync, "Every picture waits for the screen, so that none is torn in two."), show_torn);
            put(choice("Look", s.old_look, "Original shows the game as it was: 640 by 480 points, black borders and all.", HP == 1 ? "Original 2001" : "Original 2002", "Remastered"), show_world);
        } else if (tab == 1) {
            section = "Volume";
            put(slide("Music", s.music, 0, 1, .05f, "How loud the orchestra plays."), show_music);
            put(slide("Sounds and voices", s.sound, 0, 1, .05f, "Spells, footsteps, and everyone at Hogwarts who has something to say."), show_sounds);
            section = "Words";
            put(choice("Subtitles", s.subtitles, "What people say, in writing at the foot of the picture."), show_words);
        } else if (tab == 2) {
            section = "Looking around";
            put(slide(touch ? "Speed of the view" : "Mouse speed", s.speed, 0, 1, .05f, touch ? "How far the view turns when your finger moves." : "How far the view turns when your hand moves."), show_speed);
            put(choice("Up and down", s.invert, "Which way the view tips when you push away from you.", "Inverted", "Normal"), show_tilt);
            put(choice("Camera", s.center, "Follows Harry: it levels itself while he walks, and comes round when you steer with one thumb. Stays put: only you move it.", "Follows Harry", "Stays put"), show_level);
            if constexpr (HP == 1) put(choice("Broom", s.broom, "Which way the broom tips. Pull back to climb is how aeroplanes do it.", "Pull back to climb", "Push to climb"), show_broom);
            if (!touch) section = "Keys";
            for (int i = 0; !touch && i < ACTIONS; i++) {
                Row r;
                r.label = actions[i].label, r.value = grab == i ? "press a key..." : keys_for(actions[i]);
                r.help = grab == i ? "Press the key or mouse button you want for this. Esc leaves it as it was." : "Press Enter, and then the key or mouse button you want for this.";
                r.act = [i] { grab = i; };
                put(r, show_keys);
            }
        } else {
            if constexpr (HP == 2) section = "Harry's year";
            Row r;
            r.label = "Difficulty", r.value = levels[SDL_clamp(s.difficulty, 0, 2)], r.help = "Medium: spells fly at Harry twice as fast as on Easy. Hard: three times. Those who chase him run faster, and his great enemies endure more.";
            r.turn = [](int d) { settings.difficulty = (settings.difficulty + d + 3) % 3, apply(); };
            r.act = [] { settings.difficulty = (settings.difficulty + 1) % 3, apply(); };
            if constexpr (HP == 2) put(r, show_spell);
            if constexpr (HP == 2) put(choice("Automatic potions", s.quaff, "Harry takes a Wiggenweld Potion by himself, if he has one, before it is too late."), show_potion);
            section = "The cast";
            put(choice("Malfoy", s.malfoid, "Who makes Harry's year miserable: Draco, as he was, or Malfoid. The same lines, the same moves, better hair.", "Malfoid", "Draco"), show_malfoy);
        }
    }
    hot = SDL_clamp(hot, 0, (int)rows.size() - 1);
}

// --- where things are ---
struct Box {
    float x, y, w, h;
    bool in(float a, float b) const { return a >= x && a < x + w && b >= y && b < y + h; }
};
static const float LEFT_X = 44;
static bool paged() { return page == OPTIONS || page == LOAD; } // these have a bar on top, a list, and a card that explains
static int cells() { return page == OPTIONS ? 5 : 1; }
static float panel_w() { return SDL_min(width * .54f, 452.f) + inset_left; }
static int across() { return width > 760 ? 3 : 2; } // cards in a row of the saved games
static bool phone() {
    int w = 1, h = 1;
    SDL_GetWindowSize(window, &w, &h);
    return touch && SDL_min(w, h) < 600;
}
static Box page_box() {
    float side = SDL_max(SDL_max(inset_left, inset_right) + 8, 20.f), w = SDL_min(width - 2 * side, 860.f);
    return {(width - w) / 2, 14, w, (touch ? 466.f : 438.f) - 14};
}
static Box bar_box() { return {page_box().x, page_box().y, page_box().w, 46}; }
static Box list_box() {
    if (MODERN && page == LOAD) return {0, 84, (float)width, 396};
    if (MODERN) return {inset_left + 26, 104, panel_w() - inset_left - 44, 288};
    Box p = page_box();
    return {p.x, p.y + 52, p.w * .6f - 3, p.h - 52};
}
static Box card_box() {
    Box p = page_box();
    return {p.x + p.w * .6f + 3, p.y + 52, p.w * .4f - 3, p.h - 52};
}
static Box cell_box(int i) {
    if constexpr (MODERN) {
        float x = inset_left + 34;
        if (!i) return {x - 8, 22, 200, 36};
        float w = (panel_w() - x - 24) / 4;
        return {x - 8 + (i - 1) * w, 64, w, 32};
    }
    Box b = bar_box();
    float first = 86, w = SDL_min((b.w - first - 30) / 4, 180.f);
    if (!i) return {b.x + 10, b.y + 4, first, b.h - 8};
    return {b.x + first + 18 + (i - 1) * w, b.y + 4, w, b.h - 8};
}
static Box row_box(int i);
static Box delete_box() {
    if constexpr (MODERN) {
        Box b = row_box(hot);
        return {b.x + b.w - 72, b.y + 8, 64, 24};
    }
    Box c = card_box();
    return {c.x + c.w / 2 - 62, c.y + c.h - 50, 124, 30};
}
static float card_w() { return (width - 2 * (SDL_max(inset_left, inset_right) + 40) - 18 * (across() - 1)) / across(); }
static float row_h() {
    if (MODERN && page == LOAD) return slots.empty() ? 40 : card_w() * 9 / 16 + 42;
    if constexpr (MODERN) return phone() ? 46 : touch ? 41 : 35;
    return page == LOAD ? 62 : phone() ? 42 : touch ? 34 : 28;
}
static float row_y(int i) { // in the list, before it is moved
    if (MODERN && page == LOAD) return 14 + i / across() * (row_h() + 16);
    float y = 12;
    for (int k = 0; k <= i; k++) y += (rows[k].section ? k ? 34 : 26 : 0) + (k < i ? row_h() : 0);
    return y;
}
static float most() { return rows.empty() ? 0 : SDL_max(0.f, row_y((int)rows.size() - 1) + row_h() + 14 - list_box().h); }
static Box row_box(int i) {
    if (page == PAUSE) return {inset_left + 44, 128.f + i * 42, 250, 40};
    if (MODERN && page == START) return {inset_left + LEFT_X, 236.f + i * 39, 250, 37};
    if (MODERN && page == LOAD && !slots.empty()) return {SDL_max(inset_left, inset_right) + 40 + i % across() * (card_w() + 18), list_box().y + row_y(i) - scroll, card_w(), row_h()};
    if (page == START || page == LEVEL) return {LEFT_X, (page == LEVEL ? 262.f : 236.f) + i * 36, 260, 34};
    if (MODERN && page == ASK) return {width / 2.f - 128 + i * 132, 262, 124, 36};
    if (page == ASK) return {width / 2.f - 130 + i * 140, 262, 120, 30};
    Box l = list_box();
    return {l.x + 14, l.y + row_y(i) - scroll, l.w - 28, row_h() - 1};
}
static bool seen(int i) { // not above or below the list's edges
    if (!paged()) return true;
    Box b = row_box(i), l = list_box();
    return b.y + b.h > l.y + 14 && b.y < l.y + l.h - 14;
}
static Box bar(int i) { // of a slider
    Box b = row_box(i);
    if constexpr (MODERN) return {b.x + b.w - 186, b.y + b.h / 2 - 1.5f, 128, 3};
    return {b.x + b.w * .53f, b.y + b.h / 2 - 2, b.w * .32f, 4};
}
static void in_sight() {
    if (!paged() || rows.empty()) return;
    float y = row_y(hot), h = list_box().h;
    wish = SDL_clamp(wish, y + row_h() + 18 - h, y - (rows[hot].section ? 38 : 14));
    wish = SDL_clamp(wish, 0.f, most());
}
static void open_page(int c) { // in the bar
    cell = c;
    if (c && c - 1 != tab) tab = c - 1, hot = 0, scroll = wish = 0, grab = -1;
}
static bool can_delete() { return page == LOAD && !slots.empty() && (titled || slots[hot].number != current); } // a game that is being played needs its place
static void ask_delete() {
    if (!can_delete()) return;
    int n = slots[hot].number;
    ask("Delete this saved game for good? \u201c" + slots[hot].place + "\u201d cannot be brought back.", [n] {
        std::error_code e;
        std::filesystem::remove_all(slot_dir(n), e);
        find_slots(), hot = 0;
    });
}

static void press(MenuKey k);
void menu_press(MenuKey k) {
    int was = hot, at = cell, part = above, on = page, old = tab;
    press(k);
    if (k == M_OK || on != page || old != tab) play("menu_sfx.GUI_Esc_Click3", .55f);
    else if (was != hot || part != above || at != cell || k == M_LEFT || k == M_RIGHT) play("menu_sfx.GUI_Esc_Rollover4", .4f);
}
static void press(MenuKey k) {
    build();
    int n = (int)rows.size();
    if (page == ASK && (k == M_LEFT || k == M_RIGHT)) k = k == M_LEFT ? M_UP : M_DOWN;
    if (k == M_BACK) return back();
    if (k == M_DELETE) return ask_delete();
    if ((k == M_NEXT || k == M_PREV) && page == OPTIONS) return open_page((tab + (k == M_NEXT ? 1 : 3)) % 4 + 1);
    if (paged() && above) {
        if (k == M_LEFT && cell > 0) open_page(cell - 1);
        if (k == M_RIGHT && cell < cells() - 1) open_page(cell + 1);
        if (k == M_OK && !cell) return back();
        if (k == M_DOWN || k == M_UP || k == M_OK) above = false, hot = k == M_UP ? n - 1 : 0;
        return in_sight();
    }
    if (MODERN && page == LOAD && k != M_OK) { // cards lie side by side
        int c = across(), was = hot;
        if (k == M_LEFT && hot % c) hot--;
        if (k == M_RIGHT && hot % c < c - 1 && hot < n - 1) hot++;
        if (k == M_UP) hot < c ? (above = true, cell = 0) : hot -= c;
        if (k == M_DOWN && hot / c < (n - 1) / c) hot = SDL_min(hot + c, n - 1);
        return was != hot ? in_sight() : void();
    }
    if (paged() && ((k == M_UP && hot == 0) || (k == M_DOWN && hot == n - 1))) return above = true, cell = k == M_UP && page == OPTIONS ? tab + 1 : 0, void();
    if (k == M_UP) hot = hot > 0 ? hot - 1 : n - 1;
    if (k == M_DOWN) hot = hot < n - 1 ? hot + 1 : 0;
    if ((k == M_LEFT || k == M_RIGHT) && n && rows[hot].turn) rows[hot].turn(k == M_RIGHT ? 1 : -1);
    if (k == M_OK && n && rows[hot].act) rows[hot].act();
    in_sight();
}
void menu_pointer(float x, float y) {
    bool moved = fabsf(x - mouse_x) + fabsf(y - mouse_y) > .5f;
    mouse_x = x, mouse_y = y;
    if (!moved || page == NONE) return;
    build();
    if (dragging) return void(rows[hot].drag && (rows[hot].drag((x - bar(hot).x) / bar(hot).w), 0));
    for (int i = 0; i < (int)rows.size(); i++)
        if (row_box(i).in(x, y) && seen(i)) {
            if (hot != i && !touch) play("menu_sfx.GUI_Esc_Rollover4", .4f);
            hot = i, above = false;
        }
}
bool menu_slides() { // the pointer is on a slider
    if (!paged()) return false;
    build();
    Box b = bar(hot);
    return !above && rows[hot].drag && row_box(hot).in(mouse_x, mouse_y) && mouse_x > b.x - 14;
}
static bool click();
void menu_click(bool down) {
    if (!down) return void(dragging = false);
    if (click()) play("menu_sfx.GUI_Esc_Click3", .55f);
}
static bool click() { // something was there
    build();
    if (paged()) {
        for (int i = 0; i < cells(); i++)
            if (cell_box(i).in(mouse_x, mouse_y)) return i ? (open_page(i), above = false, true) : (back(), true);
        if (can_delete() && delete_box().in(mouse_x, mouse_y)) return ask_delete(), true;
    }
    for (int i = 0; i < (int)rows.size(); i++) {
        if (!row_box(i).in(mouse_x, mouse_y) || !seen(i)) continue;
        hot = i, above = false;
        if (rows[i].drag && mouse_x > bar(i).x - 14) dragging = true, rows[i].drag((mouse_x - bar(i).x) / bar(i).w);
        else if (rows[i].act) rows[i].act();
        return true;
    }
    return false;
}
void menu_scroll(float by) { // a finger moves the list itself
    if (paged()) build(), scroll = wish = SDL_clamp(wish + by, 0.f, most());
}
void menu_wheel(float up) {
    if (paged()) build(), wish = SDL_clamp(wish - up * 40, 0.f, most());
}

// --- drawing ---
static const Color GOLD = 0xffe9a8ff, DEEP = 0xe0962aff, PALE = 0xe9e4d8ff, QUIET = 0xa9b0d0ff;
static void shade_left() { // darkness under the title's words
    static Picture p;
    if (!p.id) {
        u32 px[64];
        for (int i = 0; i < 64; i++) px[i] = 0x140402 | (u32)(190 * (1 - i / 63.f) * (1 - i / 63.f)) << 24;
        p = make_picture(px, 64, 1, true);
    }
    ui_picture(p, 0, 0, 432, 480);
}
static void draw_logo(float x, float y, float h, float alpha) {
    Color c = 0xffffff00 | (u32)(alpha * 255);
    if constexpr (HP == 1) return ui_picture(our_picture("title.png"), x - 8, y + 8, h * 1.78f, h * 1.78f * 302 / 620, c);
    const Picture &a = picture("HP_Titles.titles.cosLogo1"), &b = picture("HP_Titles.titles.cosLogo2");
    ui_add(true);
    ui_picture(a, x, y, h, h, c), ui_picture(b, x + h, y, h, h, c);
    ui_add(false);
}
static const Picture &soft_line() { // a point high, bright in the middle, gone at both ends
    static Picture p;
    if (!p.id) {
        u32 px[64];
        for (int i = 0; i < 64; i++) px[i] = 0xffffff | (u32)(255 * SDL_min(1.f, SDL_min(i, 63 - i) / 14.f)) << 24;
        p = make_picture(px, 64, 1, true);
    }
    return p;
}
static void draw_slider(const Row &r, int i, bool h) {
    Box b = bar(i);
    float at = b.x + b.w * r.slider, k = h ? 7.5f : 6;
    ui_rect(b.x - 1, b.y - 1, b.w + 2, b.h + 2, 0x05071acc);
    ui_rect(b.x, b.y, b.w, b.h, 0x2a3266ff, 0x3a4488ff);
    ui_rect(b.x, b.y, b.w * r.slider, b.h, 0xffe08aff, 0xc8811eff);
    ui_picture(our_picture("stick-knob.png"), at - k, b.y + b.h / 2 - k, 2 * k, 2 * k);
}
static bool loading; // the game shows its loading screen
static void arrow(float x, float y, float size) { // the game's golden arrow, its middle at x, y
    ui_picture(picture("HP2_Menu.Icons.HP2FolioRightOver"), x - size / 2 + sinf(seconds() * 5), y - size * .4f, size, size * .8f, 0xffffffff, 0, 0, .53f, .424f);
}
static void draw_pointer() { // what UWindowRootWindow.DrawMouse does: a hand with a wand, and the spark HPConsole puts at its tip
    float x, y;
    if (!pointer(x, y)) return;
    ui_picture(picture("UWindow.Icons.MouseCursor"), x, y, 64, 64);
    if constexpr (HP == 2) ui_fire("HP2_Menu.Icons.WandSpark", x - 32, y - 32, 64, 64);
}
static void scene_words() { // what is said, in the middle and clear of the edges, readable on any picture
    extern std::string words[2];
    for (int i = 0; i < 2; i++) {
        for (size_t a; (a = words[i].find('<')) != std::string::npos;) { // notes for the actors, like <laugh>
            size_t b = words[i].find('>', a);
            words[i].erase(a, b == std::string::npos ? b : b - a + 1);
        }
        if (words[i].find_first_not_of(' ') == std::string::npos || !settings.subtitles) continue;
        static const char *large = getenv("COS_WORDS"); // for films to be seen on a phone
        const float size = large ? atof(large) : MODERN ? 17 : 19, step = large ? size * 1.2f : 24;
        const int face = MODERN ? SANS : BOOK;
        auto lines = wrap(words[i], size, SDL_min(width - (large ? 50.f : 120.f), 620.f), face);
        float y = i ? 40 : 480 - 26 - step * (lines.size() - 1), middle = width / 2.f;
        if (i) ui_rect(0, 0, width, y + step * lines.size() + 10, 0x000010a0, 0x00001000);
        else ui_rect(0, y - 60, width, 540 - y, 0x00001000, 0x000010b0);
        for (auto &l : lines) {
            for (int a = 0; a < 8; a++) ui_text(l, size, middle + 1.2f * cosf(a * (float)M_PI / 4), y + 1.2f * sinf(a * (float)M_PI / 4) + .4f, CENTER, 0x05051860, 0x05051860, face);
            ui_text(l, size, middle, y, CENTER, MODERN ? 0xffffffff : 0xf4f1ffff, MODERN ? 0xffffffff : 0xc9ccffff, face);
            y += step;
        }
    }
    words[0].clear(), words[1].clear();
}
static void draw_skip() { // the last picture goes dark, the next one opens; the game's hourglass only if it takes a while
    float t = since_skip(), dark = t >= 0 ? t * 5 : 1 + t * 3;
    if (dark <= 0) return;
    ui_rect(0, 0, width, 480, (u32)(SDL_min(dark, 1.f) * 255), (u32)(SDL_min(dark, 1.f) * 255));
    if constexpr (HP == 1) { // the Snitch keeps one company
        float s = seconds();
        if (t > .8f) ui_picture(picture("HPBase.Icons.Snitch"), width / 2.f - 32 + 40 * sinf(s * 2.1f), 208 + 14 * sinf(s * 4.7f), 64, 64);
        return;
    }
    static const char *glass[] = {"HP2_Menu.Icons.FF1", "HP2_Menu.Icons.FF2", "HP2_Menu.Icons.FF3"};
    if (t > .8f) ui_picture(picture(glass[(int)(seconds() * 5) % 3]), width / 2.f - 48, 240 - 48, 96, 96);
}
// --- a page: the bar with the pages' names, the list, the card, and which key does what ---
static std::string spaced(const char *t) { // a heading's letters stand apart
    std::string o;
    for (; *t; t++) o += (char)toupper(*t), o += "\u200a";
    return o;
}
static void draw_bar(float in) {
    Box b = bar_box();
    ui_frame(b.x, b.y, b.w, b.h, in, true);
    for (int i = 0; i < cells(); i++) {
        Box c = cell_box(i);
        bool on = i && i - 1 == tab, lit = above && cell == i, over = c.in(mouse_x, mouse_y) && !touch;
        if (lit) ui_picture(soft_line(), c.x, c.y + 3, c.w, c.h - 6, 0x6a80e890);
        if (on) ui_picture(soft_line(), c.x + 6, c.y + c.h - 7, c.w - 12, 2, GOLD);
        ui_text(i ? tabs[i - 1] : "\u2039 Back", 18, c.x + c.w / 2, c.y + 25, CENTER, on || lit ? GOLD : over ? 0xffffffff : i ? QUIET : PALE, on || lit ? DEEP : 0, on || lit ? BOLD : BOOK);
    }
    Box c = cell_box(0);
    ui_rect(c.x + c.w + 3, c.y + 7, 1, c.h - 14, 0xe0a04070);
    if (page == LOAD) ui_text("Load Game", 19, c.x + c.w + 22, c.y + 25, LEFT, GOLD, DEEP, BOLD);
}
static void draw_list(float in) {
    Box l = list_box();
    ui_frame(l.x, l.y, l.w, l.h, .97f * in);
    ui_clip(l.x, l.y + 13, l.w, l.h - 26);
    for (int i = 0; i < (int)rows.size(); i++) {
        const Row &r = rows[i];
        Box b = row_box(i);
        bool h = i == hot && !above;
        float y = b.y + b.h / 2;
        if (r.section) {
            float w = ui_text(spaced(r.section), 11, b.x + 4, b.y - 9, LEFT, 0xe2b566ff);
            ui_rect(b.x + w + 12, b.y - 13, b.w - w - 16, 1, 0xe0a04058);
        }
        if (!seen(i)) continue;
        if (h) {
            ui_picture(soft_line(), b.x, b.y, b.w, b.h, 0x5468d078);
            ui_picture(soft_line(), b.x, b.y, b.w, 1, 0xf0c060b0), ui_picture(soft_line(), b.x, b.y + b.h - 1, b.w, 1, 0xf0c060b0);
        }
        if (page == LOAD && !slots.empty()) {
            Slot &s = slots[i];
            float pw = 92, ph = pw * SH / SW;
            ui_rect(b.x + 24, y - ph / 2 - 1, pw + 2, ph + 2, 0xc08a30ff, 0x7a4a12ff);
            if (s.shot.id) ui_picture(s.shot, b.x + 25, y - ph / 2, pw, ph);
            ui_text(r.label, 17, b.x + pw + 40, y - 3, LEFT, h ? GOLD : PALE, h ? DEEP : 0, h ? BOLD : BOOK);
            ui_text(r.value, 13, b.x + pw + 40, y + 16, LEFT, QUIET);
            if (h) arrow(b.x + 10, y, 16);
            continue;
        }
        if (h) arrow(b.x + 10, y, 16);
        ui_text(r.label, 16, b.x + 24, y + 5, LEFT, h ? GOLD : PALE, h ? DEEP : 0);
        if (r.slider >= 0) draw_slider(r, i, h), ui_text(r.value, 14, b.x + b.w - 6, y + 5, RIGHT, h ? 0xffffffff : QUIET);
        else {
            float mid = b.x + b.w * .755f;
            if (r.turn && h) ui_text("\u2039", 18, mid - b.w * .19f, y + 5, CENTER, GOLD), ui_text("\u203a", 18, mid + b.w * .19f, y + 5, CENTER, GOLD);
            ui_text(r.value, 15, mid, y + 5, CENTER, h ? 0xffffffff : QUIET);
        }
    }
    ui_clip();
    if (float m = most(); m > 0) { // how much there is, and where this is
        float h = l.h - 34, k = h * l.h / (l.h + m);
        ui_rect(l.x + l.w - 16, l.y + 17, 2, h, 0x8a94c840), ui_rect(l.x + l.w - 16, l.y + 17 + (h - k) * scroll / m, 2, k, 0xf0c060d0);
    }
}
static Box win; // the card's window
static float saw(float every) { return fmodf(seconds() - opened, every); }
static float smooth(float a, float b, float t) { return t = SDL_clamp((t - a) / (b - a), 0.f, 1.f), t * t * (3 - 2 * t); }
static void part(float cx, float cy, float zoom = .7f) { // a part of the world's picture, its middle at cx, cy
    float h = zoom / 2;
    cx = SDL_clamp(cx, h, 1 - h), cy = SDL_clamp(cy, h, 1 - h);
    ui_world(win.x, win.y, win.w, win.h, cx - h, cy - h, cx + h, cy + h);
}
static void hand(float x, float y) { ui_picture(picture("UWindow.Icons.MouseCursor"), x, y, 40, 40); }
static void show_world() { ui_world(win.x, win.y, win.w, win.h); } // it changes by itself
static void show_shake() {
    float t = saw(2.4f), k = settings.shake ? expf(-t * 4.5f) * .035f : 0;
    part(.5f + k * sinf(t * 61), .5f + k * cosf(t * 47), .9f);
}
static void show_window() { // a screen, and how much of it is the game's
    static float k = settings.full;
    k += (settings.full - k) * SDL_min(1.f, step_seconds * 9);
    ui_rect(win.x, win.y, win.w, win.h, 0x41538eff, 0x1d2342ff);
    ui_rect(win.x, win.y, win.w, 7, 0xd8dcee50), ui_rect(win.x + win.w * .28f, win.y + win.h - 13, win.w * .44f, 10, 0xd8dcee50);
    float m = (1 - k) * .14f, x = win.x + win.w * m, y = win.y + win.h * (m + .03f * (1 - k)), w = win.w * (1 - 2 * m), h = win.h * (1 - 2 * m), bar = 8 * (1 - k);
    ui_rect(x + 3, y - bar + 4, w, h + bar, 0x00000070), ui_rect(x, y - bar, w, bar + 1, 0x33363fff);
    for (int i = 0; i < 3 && k < .5f; i++) ui_picture(our_picture("dot.png"), x + 4 + i * 7, y - bar + 2, 4.5f, 4.5f, (const Color[]){0xff5f57ff, 0xfebc2eff, 0x28c840ff}[i]);
    ui_world(x, y, w, h);
}
static void show_torn() {
    auto at = [](float t) { return .5f + .15f * sinf(t * 3.4f); };
    float t = seconds() - opened, tear = settings.sync ? 0 : .5f + .42f * sinf(t * 2.3f), c = at(t), d = at(t - .2f), z = .35f;
    ui_world(win.x, win.y, win.w, win.h, c - z, .15f, c + z, .85f);
    if (tear > 0) ui_world(win.x, win.y, win.w, win.h * tear, d - z, .15f, d + z, .15f + .7f * tear); // above it is still the picture before
}
static void show_heard(int which) { // what is playing, as loud as it is
    if constexpr (!MODERN) ui_rect(win.x, win.y, win.w, win.h, 0x10143aff, 0x05071eff);
    float step = win.w / HEARD, mid = win.y + win.h / 2;
    for (int i = 0; i < HEARD; i++) {
        float v = SDL_min(1.f, powf(heard[which][(heard_at + i) % HEARD], .7f) * 1.5f), h = 2 + v * win.h * .8f;
        if constexpr (MODERN) {
            ui_round(win.x + i * step + step * .22f, mid - h / 2, step * .56f, h, 3, 0xf0c56aff);
            continue;
        }
        ui_rect(win.x + i * step + step * .22f, mid - h / 2, step * .56f, h / 2, 0xffe9a8ff, 0xe8a030ff);
        ui_rect(win.x + i * step + step * .22f, mid, step * .56f, h / 2, 0xe8a030ff, 0x8a5414ff);
    }
}
static void show_music() { show_heard(0); }
static void show_sounds() {
    static float last;
    if (seconds() - last > 2.6f) last = seconds(), play("Critters_sfx.owl_hoot01", 1);
    show_heard(1);
}
static void show_words() {
    show_world();
    if (!settings.subtitles) return;
    ui_rect(win.x, win.y + win.h - 40, win.w, 40, 0x00001000, 0x000010d0);
    ui_text("Mind the branches, Harry!", 12, win.x + win.w / 2, win.y + win.h - 11, CENTER, 0xf4f1ffff, 0xc9ccffff);
}
static void show_speed() { // the same way of the hand, and how far it takes the view
    float s = sinf((seconds() - opened) * 1.7f), far = .02f + .28f * settings.speed;
    part(.5f + far * s, .5f, .42f);
    hand(win.x + win.w * (.46f + .12f * s), win.y + win.h * .62f);
}
static void show_tilt() { // the hand goes up and down
    float s = -sinf((seconds() - opened) * 1.6f);
    part(.5f, .5f + .2f * (settings.invert ? -s : s), .55f);
    hand(win.x + win.w * .46f, win.y + win.h * (.46f + .17f * s));
}
static void show_level() { // the hand tips the view; then Harry walks on
    float t = saw(5.2f), y = smooth(.3f, 1.1f, t);
    y -= settings.center ? smooth(2.2f, 3.8f, t) : smooth(4.6f, 5.2f, t);
    part(.5f, .45f + .22f * y, .55f);
    if (t < 1.6f) hand(win.x + win.w * .46f, win.y + win.h * (.4f + .24f * smooth(.3f, 1.1f, t)));
}
static void show_keys() {
    if constexpr (!MODERN) ui_rect(win.x, win.y, win.w, win.h, 0x10143aff, 0x05071eff);
    std::vector<std::string> caps;
    std::string v = rows[hot].value;
    if (grab >= 0) v = "?";
    for (size_t i = 0; i < v.size();) {
        size_t e = std::min(v.find(", ", i), v.size());
        caps.push_back(v.substr(i, e - i)), i = e + 2;
    }
    float all = -10, x, h = 40;
    auto wide = [&](const std::string &c) { return SDL_max(h, text_width(c, 17, BOLD) + 24); };
    for (auto &c : caps) all += wide(c) + 10;
    float k = SDL_min(1.f, (win.w - 24) / all);
    x = win.x + (win.w - all * k) / 2;
    for (auto &c : caps) {
        float w = wide(c) * k, y = win.y + (win.h - h * k) / 2 + (grab >= 0 ? 2 * sinf(seconds() * 6) : 0);
        if constexpr (MODERN) {
            ui_round(x, y, w, h * k, 9, 0xffffff20), ui_round(x, y, w, h * k, 9, 0xffffff70, 1), ui_text(c, 16 * k, x + w / 2, y + h * k / 2 + 5.5f * k, CENTER, 0xf8f3e9ff, 0, SANS_BOLD);
            x += w + 10 * k;
            continue;
        }
        ui_rect(x, y + 4, w, h * k, 0x3a2408ff), ui_rect(x, y, w, h * k, 0xf0c060ff, 0x9a6420ff), ui_rect(x + 2, y + 2, w - 4, h * k - 4, 0x343d78ff, 0x1c2250ff);
        ui_text(c, 17 * k, x + w / 2, y + h * k / 2 + 6 * k, CENTER, GOLD, DEEP, BOLD);
        x += w + 10 * k;
    }
}
static void show_spell() { // one after the other, at the speeds they have
    show_world(), ui_rect(win.x, win.y, win.w, win.h, 0x04061c90);
    float way = win.w - 60, once = way / (62.f * (settings.difficulty + 1)), t = saw(once + .5f) / once, y = win.y + win.h * .52f, hx = win.x + win.w - 34;
    ui_picture(picture("HP2_Menu.Icons.HP2HealthOrangeInside"), hx - 6, y - 26, 52, 52, t > 1 ? 0xff5040ff : 0xffffffff);
    if (t < 1) ui_fire("HP2_Menu.Icons.WandSpark", win.x + 6 + way * t - 28, y - 28, 56, 56);
    else ui_add(true), ui_picture(our_picture("dot.png"), hx - 30, y - 34, 68, 68, 0xff704000 | (u32)(90 * SDL_max(0.f, 1 - (t - 1) * once * 2.4f))), ui_add(false);
}
static void show_potion() { // the last hit, with one potion left
    show_world(), ui_rect(win.x, win.y, win.w, win.h, 0x04061ca0);
    float t = saw(4.4f), life = 1 - .4f * smooth(.5f, .7f, t) - .6f * smooth(1.4f, 1.6f, t), y = win.y + win.h / 2 - 48, x = win.x + win.w / 2 - 66;
    bool saved_ = settings.quaff && t > 1.9f;
    if (saved_) life = smooth(2.1f, 3, t);
    ui_picture(picture("HP2_Menu.Icons.HP2HealthEmpty"), x, y, 96, 96);
    ui_picture(picture("HP2_Menu.Icons.HP2HealthOrangeInside"), x, y + 96 * (1 - life), 96, 96 * life, 0xffffffff, 0, 1 - life, 1, 1);
    float gone = saved_ ? 1 - smooth(1.9f, 2.4f, t) : 1;
    ui_picture(picture("HP2_Menu.Icons.HP2WiggenwellPotion"), x + 70 - 14 * (1 - gone), y + 22, 58, 58, 0xffffff00 | (u32)(gone * 255));
}
static void show_malfoy() { show_world(); } // the figure is in it: malfoid.cpp
static void show_broom() { // the hand pulls, and the broom answers
    float s = -sinf((seconds() - opened) * 1.6f);
    part(.5f, .5f + .2f * (settings.broom ? s : -s), .55f);
    ui_picture(picture("HPMenu.Icons.BroomstickPracticeTexture"), win.x + win.w / 2 - 44, win.y + win.h / 2 - 44, 88, 88);
    hand(win.x + win.w * .74f, win.y + win.h * (.46f + .17f * s));
}
static void draw_card(float in) {
    Box c = card_box();
    ui_frame(c.x, c.y, c.w, c.h, .97f * in);
    bool games = page == LOAD && !slots.empty();
    float w = c.w - 40, h = games ? w * SH / SW : SDL_min(w * 480 / width, 176.f), y = c.y + 20, mid = c.x + c.w / 2;
    if (!games) w = SDL_min(w, h * width / 480);
    win = {mid - w / 2, y, w, h};
    const Row &r = rows[hot];
    std::string title, words;
    if (above) {
        static const char *about[] = {"What you see, and how much of it.", "What you hear.", "Your hands, and Harry's.", "How the year goes."};
        title = cell ? tabs[tab] : "Back", words = cell ? about[tab] : titled ? "To the start menu." : "To the game.", y += 8;
    } else if (games) {
        char b[64];
        strftime(b, 64, "%A, %e %B %Y, %H:%M", localtime(&slots[hot].when));
        title = slots[hot].place, words = b;
    } else title = r.label, words = r.help;
    if (!above && (games || r.show)) {
        ui_rect(win.x - 2, win.y - 2, w + 4, h + 4, 0xf0c060ff, 0x7a4a12ff);
        ui_clip(win.x, win.y, win.w, win.h);
        if (!games) r.show();
        else if (slots[hot].shot.id) ui_picture(slots[hot].shot, win.x, win.y, w, h);
        ui_clip();
        y += h + 10;
    }
    y += 20;
    for (auto &l : wrap(title, 19, c.w - 36, BOLD)) ui_text(l, 19, mid, y, CENTER, GOLD, DEEP, BOLD), y += 22;
    ui_picture(soft_line(), mid - 60, y - 14, 120, 1, 0xe0a040a0);
    y += 6;
    for (auto &l : wrap(words, 14, c.w - 44)) ui_text(l, 14, mid, y, CENTER, PALE), y += 18;
    if (can_delete() && !above) {
        Box d = delete_box();
        bool over = d.in(mouse_x, mouse_y) && !touch;
        ui_rect(d.x, d.y, d.w, d.h, 0xe0a040ff, 0x7a4a12ff), ui_rect(d.x + 1, d.y + 1, d.w - 2, d.h - 2, over ? 0x343e7cff : 0x1a2050ff);
        ui_text("Delete", 15, d.x + d.w / 2, d.y + 20, CENTER, over ? GOLD : PALE);
    }
}
static void draw_hints() {
    float x = page_box().x + 4, y = 462;
    auto hint = [&](const char *key, const char *does) {
        float w = SDL_max(text_width(key, 12) + 12, 20.f);
        ui_rect(x, y - 14, w, 19, 0xc99a48ff), ui_rect(x + 1, y - 13, w - 2, 17, 0x0b0e2cff);
        ui_text(key, 12, x + w / 2, y, CENTER, 0xffe2a0ff);
        x += w + 7, x += ui_text(does, 13, x, y, LEFT, 0xc3c8e0ff) + 20;
    };
    bool pad = pad_used();
    if (above) hint(pad ? "A" : "Enter", cell ? "Open" : "Back");
    else if (page == LOAD) hint(pad ? "A" : "Enter", slots.empty() ? "Back" : "Load");
    else if (rows[hot].act || rows[hot].turn) hint(rows[hot].act ? pad ? "A" : "Enter" : "\u2039  \u203a", "Change");
    if (can_delete()) hint(pad ? "Y" : "Del", "Delete");
    if (page == OPTIONS) hint(pad ? "LB RB" : "Q  E", "Pages");
    hint(pad ? "B" : "Esc", "Back");
}
static void story_hints() { // what turns its pages, for a moment
    static float since;
    if (!story_open()) return void(since = 0);
    if (!since) since = seconds();
    float a = SDL_clamp(5 - (seconds() - since), 0.f, 1.f);
    if (touch || a <= 0) return;
    float x = width / 2.f - 92;
    for (auto [key, does] : {std::pair{pad_used() ? "A" : "Space", "Next page"}, {pad_used() ? "B" : "Esc", "Skip"}}) {
        float w = text_width(key, 12) + 12;
        u32 o = (u32)(a * 255);
        ui_rect(x, 455, w, 18, 0xc99a4800 | o), ui_rect(x + 1, 456, w - 2, 16, 0x1a0f0600 | o);
        ui_text(key, 12, x + w / 2, 468.5f, CENTER, 0xffe2a000 | o), x += w + 7;
        x += ui_text(does, 13, x, 469, LEFT, 0xe8dcc000 | o) + 18;
    }
}
static bool staged() { return page == OPTIONS && !above && hot < (int)rows.size() && rows[hot].label == "Malfoy"; } // a figure stands before the camera
// --- the modern pages: the world stays alive, and what one reads lies on glass before it ---
static const Color WHITE = 0xf8f3e9ff, DIM = 0xf8f3e9a8, FAINT = 0xf8f3e960, AMBER = 0xf0c56aff, NIGHT = 0x0d0b0ecc;
static float words_at(const std::string &t, float size, float x, float y, float w, Color c, int align = LEFT) {
    for (auto &l : wrap(t, size, w, SANS)) ui_text(l, size, x, y, align, c, 0, SANS), y += size * 1.38f;
    return y;
}
static float key_cap(const std::string &k, float x, float y, float h = 19) { // x: its left; returns its width
    float w = SDL_max(h, text_width(k, h * .58f, SANS_BOLD) + h * .7f);
    ui_round(x, y, w, h, 4.5f, 0xffffff1c), ui_round(x, y, w, h, 4.5f, 0xffffff50, .8f);
    ui_text(k, h * .58f, x + w / 2, y + h * .7f, CENTER, WHITE, 0, SANS_BOLD);
    return w;
}
static void hints() { // at the lower right, on the world
    if (touch) return;
    bool pad = pad_used();
    std::vector<std::pair<const char *, const char *>> all;
    if (page == OPTIONS && !above) all.push_back({"\u2190 \u2192", "Change"}), all.push_back({pad ? "LB  RB" : "Q  E", "Pages"});
    else if (page != OPTIONS) all.push_back({pad ? "A" : "Enter", page == LOAD ? "Load" : "Choose"});
    if (can_delete()) all.push_back({pad ? "Y" : "Del", "Delete"});
    if (page != START) all.push_back({pad ? "B" : "Esc", "Back"});
    float x = width - inset_right - 26;
    for (size_t i = all.size(); i--;) {
        x -= text_width(all[i].second, 11.5f, SANS), ui_text(all[i].second, 11.5f, x, 459, LEFT, DIM, 0, SANS);
        x -= SDL_max(18.f, text_width(all[i].first, 18 * .58f, SANS_BOLD) + 18 * .7f) + 6, key_cap(all[i].first, x, 445.5f, 18), x -= 16;
    }
}
static float ease(int i, bool on) { // rows light up and go out softly
    static float now[64];
    float &k = now[i & 63];
    return k += ((on ? 1 : 0) - k) * (1 - expf(-step_seconds * 16));
}
static void row_light(const Box &b, float k) {
    if (k < .02f) return;
    ui_round(b.x, b.y + 1, b.w, b.h - 2, 8, 0xffffff00 | (u32)(30 * k));
    ui_round(b.x, b.y + b.h / 2 - 9 * k, 3, 18 * k, 1.5f, AMBER);
}
static void toggle(float right, float y, bool on) {
    static std::map<int, float> at;
    float &k = at.try_emplace((int)y * 8 + tab, on).first->second;
    k += (on - k) * (1 - expf(-step_seconds * 18));
    ui_round(right - 36, y - 10, 36, 20, 10, k > .5f ? AMBER : 0xffffff30), ui_round(right - 34 + 16 * k, y - 8, 16, 16, 8, k > .5f ? 0x1a1408ff : 0xffffffe0);
}
static void either(const Row &r, float right, float y) { // both names, and the one that holds
    float a = text_width(r.on, 12, SANS_BOLD) + 20, b = text_width(r.off, 12, SANS_BOLD) + 20, x = right - a - b;
    ui_round(x - 2, y - 13, a + b + 4, 26, 13, 0xffffff16);
    ui_round(r.is ? x : x + a, y - 11, r.is ? a : b, 22, 11, AMBER);
    ui_text(r.on, 12, x + a / 2, y + 4.2f, CENTER, r.is ? 0x1a1408ff : DIM, 0, SANS_BOLD), ui_text(r.off, 12, x + a + b / 2, y + 4.2f, CENTER, r.is ? DIM : 0x1a1408ff, 0, SANS_BOLD);
}
static void way_back(const char *title) {
    Box c = cell_box(0);
    bool lit = (above && !cell) || (c.in(mouse_x, mouse_y) && !touch);
    ui_round(c.x, c.y + 4, 28, 28, 14, lit ? AMBER : 0xffffff20);
    ui_text("\u2039", 23, c.x + 13, c.y + 25.5f, CENTER, lit ? 0x1a1408ff : WHITE, 0, SANS);
    ui_text(title, 24, c.x + 40, c.y + 26, LEFT, WHITE, 0, TITLE);
}
static void modern_options(float in) {
    float w = panel_w(), x = -w * (1 - smooth(0, 1, in)) * .12f;
    ui_focus();
    ui_glass(-4, -4, w + 4, 488, 0, 0x0d0b0e00 | (u32)(0xd2 * in)), ui_rect(w, 0, 1, 480, 0xffffff28);
    way_back("Options");
    for (int i = 1; i < cells(); i++) {
        Box c = cell_box(i);
        bool on = i - 1 == tab, lit = above && cell == i, over = c.in(mouse_x, mouse_y) && !touch;
        if (lit) ui_round(c.x + 2, c.y + 2, c.w - 4, c.h - 6, 8, 0xffffff22);
        ui_text(tabs[i - 1], 14, c.x + c.w / 2, c.y + 18, CENTER, on ? AMBER : lit || over ? WHITE : DIM, 0, SANS_BOLD);
        if (on) ui_round(c.x + c.w / 2 - 14, c.y + c.h - 5, 28, 2.5f, 1.2f, AMBER);
    }
    Box l = list_box();
    ui_rect(inset_left + 26, 98, w - inset_left - 50, 1, 0xffffff20);
    ui_clip(0, l.y, w, l.h);
    for (int i = 0; i < (int)rows.size(); i++) {
        const Row &r = rows[i];
        Box b = row_box(i);
        bool h = i == hot && !above;
        float y = b.y + b.h / 2, right = b.x + b.w - 12, k = ease(i, h);
        if (r.section) ui_text(spaced(r.section), 9.5f, b.x + 12, b.y - 8, LEFT, 0xf0c56ac0, 0, SANS_BOLD);
        row_light(b, k);
        ui_text(r.label, 14.5f, b.x + 12 + 3 * k, y + 5, LEFT, h ? WHITE : 0xf8f3e9d0, 0, SANS);
        if (r.slider >= 0) {
            Box s = bar(i);
            float at = s.x + s.w * r.slider;
            ui_round(s.x, s.y, s.w, s.h, 1.5f, 0xffffff38), ui_round(s.x, s.y, SDL_max(3.f, s.w * r.slider), s.h, 1.5f, AMBER);
            ui_round(at - 6 - k, s.y - 4.5f - k, 12 + 2 * k, 12 + 2 * k, 7, 0xffffffff);
            ui_text(r.value, 12, right, y + 4.5f, RIGHT, h ? WHITE : DIM, 0, SANS_BOLD);
        } else if (r.on && !strcmp(r.on, "On")) toggle(right, y, r.is);
        else if (r.on) either(r, right, y);
        else if (page == OPTIONS && tab == 2) { // keys
            if (r.value.find(' ') != std::string::npos && r.value.back() == '.') ui_text(r.value, 12.5f, right, y + 4.5f, RIGHT, AMBER, 0, SANS_BOLD);
            else {
                std::vector<std::string> caps;
                for (size_t a = 0; a < r.value.size();) {
                    size_t e = std::min(r.value.find(", ", a), r.value.size());
                    caps.push_back(r.value.substr(a, e - a)), a = e + 2;
                }
                float at = right;
                for (size_t c = caps.size(); c--;) at -= SDL_max(19.f, text_width(caps[c], 19 * .58f, SANS_BOLD) + 19 * .7f), key_cap(caps[c], at, y - 9.5f), at -= 5;
            }
        } else ui_text(r.value, 13, right, y + 4.5f, RIGHT, WHITE, 0, SANS_BOLD);
    }
    ui_clip();
    if (float m = most(); m > 0) {
        float k = l.h * l.h / (l.h + m);
        ui_round(w - 9, l.y + (l.h - k) * scroll / m, 3, k, 1.5f, 0xffffff48);
    }
    static const char *about[] = {"What you see, and how much of it.", "What you hear.", "Your hands, and Harry's.", "Who plays whom."};
    float y = 416;
    ui_rect(inset_left + 26, 398, w - inset_left - 50, 1, 0xffffff20);
    words_at(above ? cell ? about[tab] : titled ? "To the start menu." : "Back to the game." : rows[hot].help, 12, inset_left + 38, y, w - inset_left - 66, DIM);
    if (void show_world(); !above && rows[hot].show && !rows[hot].live) { // what a setting does, beside the panel
        float room = width - inset_right - w, cw = SDL_min(room - 48, 330.f), ch = cw * 9 / 16, cx = w + (room - cw) / 2, cy = 240 - ch / 2;
        ui_glass(cx - 8, cy - 8, cw + 16, ch + 16, 14, 0x0d0b0e90), ui_round(cx - 8, cy - 8, cw + 16, ch + 16, 14, 0xffffff38, .8f);
        win = {cx, cy, cw, ch};
        ui_clip(cx, cy, cw, ch), rows[hot].show(), ui_clip();
    }
    hints();
}
static void modern_load(float in) {
    ui_blur(in), ui_rect(0, 0, width, 480, 0x0d0b0e00 | (u32)(150 * in));
    ui_clip(0, 80, width, 400);
    for (int i = 0; i < (int)rows.size(); i++) {
        Box b = row_box(i);
        if (slots.empty()) {
            ui_text("Nothing saved yet", 22, width / 2.f, 220, CENTER, WHITE, 0, TITLE);
            words_at("The game saves itself as each part begins, and when Harry touches one of the glowing books.", 13, width / 2.f, 246, 360, DIM, CENTER);
            break;
        }
        bool h = i == hot && !above;
        float k = ease(i, h), ph = b.w * 9 / 16, g = 3 * k;
        ui_round(b.x - g, b.y - g, b.w + 2 * g, b.h + 2 * g, 12, h ? 0xffffff24 : 0xffffff12);
        if (slots[i].shot.id) ui_picture(slots[i].shot, b.x + 5 - g, b.y + 5 - g, b.w - 10 + 2 * g, ph - 5 + 2 * g, h ? 0xffffffff : 0xffffffc8);
        else ui_rect(b.x + 5, b.y + 5, b.w - 10, ph - 5, 0x00000060);
        if (h) ui_round(b.x - g - 1, b.y - g - 1, b.w + 2 * g + 2, b.h + 2 * g + 2, 13, AMBER, 2);
        float size = SDL_min(13.5f, 13.5f * (b.w - 24) / SDL_max(1.f, text_width(rows[i].label, 13.5f, SANS_BOLD)));
        ui_text(rows[i].label, size, b.x + 12, b.y + ph + 17, LEFT, WHITE, 0, SANS_BOLD), ui_text(rows[i].value, 11, b.x + 12, b.y + ph + 32, LEFT, DIM, 0, SANS);
    }
    if (can_delete() && !above) {
        Box d = delete_box();
        bool over = d.in(mouse_x, mouse_y) && !touch;
        ui_round(d.x, d.y, d.w, d.h, 12, over ? 0xd8452eff : 0x0d0b0ed8), ui_text("Delete", 11.5f, d.x + d.w / 2, d.y + 16, CENTER, WHITE, 0, SANS_BOLD);
    }
    ui_clip();
    way_back("Load Game"), hints();
}
static void big_rows() { // the words of a start: one lit, with its butterfly
    for (int i = 0; i < (int)rows.size(); i++) {
        Box b = row_box(i);
        float k = ease(i, i == hot);
        ui_text(rows[i].label, 22 + 2 * k, b.x + 5 * k, b.y + 26, LEFT, i == hot ? AMBER : 0xf8f3e9d8, 0, TITLE);
    }
    Box b = row_box(hot);
    glide += (b.y + 18 - glide) * (fabsf(glide - b.y) > 200 ? 1 : 1 - expf(-step_seconds * 18));
    butterfly(b.x - 21, glide, 30, spin());
}
static void modern_start(float in) {
    shade_left(), draw_logo(inset_left + 26, 4, 200, in), big_rows();
    if (!slots.empty() && hot == 0) { // where it goes on
        float w = SDL_min(250.f, width * .3f), h = w * 9 / 16, x = width - inset_right - w - 36, y = 480 - h - 92, a = ease(63, true);
        ui_focus(), ui_glass(x - 8, y - 8, w + 16, h + 58, 14, NIGHT), ui_round(x - 8, y - 8, w + 16, h + 58, 14, 0xffffff30, .8f);
        if (slots[0].shot.id) ui_picture(slots[0].shot, x, y, w, h, 0xffffff00 | (u32)(255 * a));
        char b[64];
        strftime(b, 64, "%A, %H:%M", localtime(&slots[0].when));
        ui_text(slots[0].place, 13.5f, x + 6, y + h + 20, LEFT, WHITE, 0, SANS_BOLD), ui_text(b, 11.5f, x + 6, y + h + 37, LEFT, DIM, 0, SANS);
    } else words_at(rows[hot].help, 12.5f, inset_left + LEFT_X, 458, 340, DIM);
}
static void modern_pause(float in) {
    u32 h = player();
    ui_blur(in), ui_rect(0, 0, width, 480, 0x0d0b0e00 | (u32)(140 * in));
    ui_text("Paused", 32, inset_left + 44, 72, LEFT, WHITE, 0, TITLE);
    ui_text(place_name(name_of(M32(obj(h, "XLevel") + 0x18))), 13, inset_left + 45, 94, LEFT, AMBER, 0, SANS_BOLD);
    big_rows();
    float w = SDL_min(width * .46f, 380.f), x = width - inset_right - w - 40, y = 60;
    struct {
        const char *name, *picture, *points;
        Color c;
    } static const houses[] = {{"Gryffindor", "HPMenu.Icons.FEGrifLogoMed", "getNumHousePointsGryffindor", 0xd2452eff}, {"Ravenclaw", "HPMenu.Icons.FERaveLogoMed", "getNumHousePointsRavenclaw", 0x4f86e0ff},
                               {"Hufflepuff", "HPMenu.Icons.FEHuffLogoMed", "getNumHousePointsHufflePuff", 0xf0c040ff}, {"Slytherin", "HPMenu.Icons.FESlytLogoMed", "getNumHousePointsSlytherin", 0x3fa866ff}};
    static int points[4], cards;
    if (static float when; seconds() - when > .5f) {
        when = seconds(), cards = (int)run(h, "getNumCards");
        for (int i = 0; i < 4; i++) points[i] = (int)run(h, houses[i].points);
    }
    ui_glass(x, y, w, 232, 14, NIGHT), ui_round(x, y, w, 232, 14, 0xffffff28, .8f);
    ui_text(spaced("House Cup"), 9.5f, x + 20, y + 27, LEFT, 0xf0c56ac0, 0, SANS_BOLD);
    float grown = smooth(.1f, .9f, seconds() - opened), most = SDL_max(100.f, (float)*std::max_element(points, points + 4));
    for (int i = 0; i < 4; i++) {
        float ry = y + 44 + i * 45, bx = x + 66, bw = w - 66 - 62;
        ui_picture(picture(houses[i].picture), x + 18, ry, 38, 38);
        ui_text(houses[i].name, 13, bx, ry + 15, LEFT, WHITE, 0, SANS);
        ui_round(bx, ry + 23, bw, 6, 3, 0xffffff20), ui_round(bx, ry + 23, SDL_max(6.f, bw * points[i] / most * grown), 6, 3, houses[i].c);
        ui_text(std::to_string((int)(points[i] * grown + .5f)), 17, x + w - 20, ry + 28, RIGHT, WHITE, 0, SANS_BOLD);
    }
    y += 246;
    struct {
        const char *name, *picture;
        std::string v;
    } const has[] = {{"Every Flavour Beans", "HPMenu.Icons.BeanBadgeTexture", std::to_string(num(h, "numBeans"))}, {"Wizard Cards", "HPMenu.Icons.CardBadgeTexture", std::to_string(cards) + " / 25"}};
    for (int i = 0; i < 2; i++) {
        float cw = (w - 14) / 2, cx = x + i * (cw + 14);
        ui_glass(cx, y, cw, 78, 14, NIGHT), ui_round(cx, y, cw, 78, 14, 0xffffff28, .8f);
        ui_picture(picture(has[i].picture), cx + 10, y + 16, 60, 34, 0xffffffff, .02f, 0, .98f, .56f);
        ui_text(has[i].v, 20, cx + cw - 16, y + 41, RIGHT, WHITE, 0, SANS_BOLD), ui_text(has[i].name, 10.5f, cx + cw - 16, y + 60, RIGHT, DIM, 0, SANS);
    }
    hints();
}
static void modern_ask(float in) {
    ui_blur(in), ui_rect(0, 0, width, 480, 0x0d0b0e00 | (u32)(150 * in));
    float x = width / 2.f - 160, y = 166 + 10 * (1 - smooth(0, 1, in));
    ui_round(x, y, 320, 148, 16, 0x1b181eff), ui_round(x, y, 320, 148, 16, 0xffffff30, .8f);
    words_at(question, 14, width / 2.f, y + 36, 272, WHITE, CENTER);
    for (int i = 0; i < 2; i++) {
        Box b = row_box(i);
        bool h = i == hot;
        ui_round(b.x, b.y, b.w, b.h, 10, h ? AMBER : 0xffffff18);
        ui_text(rows[i].label, 14, b.x + b.w / 2, b.y + 23, CENTER, h ? 0x1a1408ff : WHITE, 0, SANS_BOLD);
    }
}
// The name of a place as one comes to it: on the dark while it loads, and then for a moment over the place itself.
std::string bound_for; // launcher.cpp: the game writes it into its log
static std::string chapter, task;
static float chapter_since;
static void name_chapter(const std::string &level) {
    std::string n = game_text("Dobby", "n_" + level.substr(0, level.find('.')));
    chapter = n.empty() ? "" : place_name(level), task = n.empty() ? "" : game_text("HPMenu", "objective_" + n), chapter_since = seconds();
}
static void draw_chapter(bool dark) {
    float t = seconds() - chapter_since, a = dark ? 1 : SDL_clamp(SDL_min(t * 3 + .4f, 5.5f - t), 0.f, 1.f), x = inset_left + 48;
    if (dark) ui_rect(0, 0, width, 480, 0x050406ff);
    if (chapter.empty() || a <= 0) return;
    u32 o = (u32)(a * 255);
    if (!dark) ui_rect(0, 270, width, 210, 0x00000000, 0x00000000 | (u32)(a * 130));
    ui_text(chapter, 30, x, 352, LEFT, 0xf8f3e900 | o, 0, TITLE);
    ui_rect(x, 364, SDL_min(1.f, .3f + t * .8f) * 150, 1.5f, 0xf0c56a00 | o);
    words_at(task, 13, x + 1, 385, 420, 0xf8f3e900 | (u32)(a * 200));
}
static void draw_tip() {
    extern std::string tip;
    static std::string last;
    static float shown;
    if (!tip.empty()) last = tip;
    shown += ((tip.empty() ? 0 : 1) - shown) * (1 - expf(-step_seconds * 10));
    tip.clear();
    if (shown < .02f || last.empty()) return;
    float size = 14.5f, w = text_width(last, size, SANS_BOLD) + 46, h = 32, x = (width - w) / 2, y = 18 - 14 * (1 - shown);
    u32 o = (u32)(shown * 255);
    ui_round(x, y, w, h, 16, 0x0d0b0e00 | o * 200 / 255), ui_round(x, y, w, h, 16, 0xffffff00 | o * 60 / 255, .8f);
    ui_round(x + 14, y + h / 2 - 3.5f, 7, 7, 3.5f, 0xf0c56a00 | o);
    ui_text(last, size, x + 29, y + 21, LEFT, 0xf8f3e900 | o, 0, SANS_BOLD);
}
static bool modern_draw(float in) {
    if constexpr (!MODERN) return false;
    if (paged()) scroll += (wish - scroll) * (1 - expf(-step_seconds * 16));
    if (page == START) modern_start(in);
    else if (page == PAUSE) modern_pause(in);
    else if (page == OPTIONS) modern_options(in);
    else if (page == LOAD) modern_load(in);
    else if (page == ASK) modern_ask(in);
    else return false;
    return true;
}
void menu_draw() {
    bool shown = loading;
    loading = false;
    if (curtain && !shown && seconds() - curtain < 4) return ui_begin(), ui_rect(0, 0, width, 480, 0x000000ff), ui_end();
    if (HP == 1 && !bound_for.empty()) { // the game shows its loading screen
        name_chapter(bound_for), bound_for.clear();
        return ui_begin(), draw_chapter(true), ui_end();
    }
    if (page == NONE) {
        ui_begin();
        draw_skip();
        if constexpr (HP == 1) if (!game_menu_open() && !skipping()) draw_chapter(false), draw_tip();
        scene_words();
        if constexpr (HP == 1) story_hints();
        aim_frame(), aim_draw();
        if (touch) touch_draw();
        if (game_menu_open() || shopping()) draw_pointer(); // the game leaves it to Windows
        ui_end();
        return;
    }
    build();
    float t = seconds() - opened, in = SDL_min(1.f, t * 5);
    ui_begin();
    if (modern_draw(in)) return draw_pointer(), ui_end();
    if (paged()) glide = 0;
    if (page == START || page == LEVEL) {
        shade_left();
        draw_logo(26, 4, 200, in);
        if (page == LEVEL) ui_text("How brave are you?", 22, LEFT_X, 246, LEFT, PALE);
        for (int i = 0; i < (int)rows.size(); i++) {
            Box b = row_box(i);
            bool h = i == hot;
            float size = h ? 27 : 24;
            ui_text(rows[i].label, size, b.x + (h ? 6 : 0), b.y + 26, LEFT, h ? GOLD : PALE, h ? DEEP : 0xb9b4a8ff, BOLD);
        }
        Box b = row_box(hot);
        glide += (b.y + 17 - glide) * (fabsf(glide - b.y) > 200 ? 1 : .25f); // it flies from row to row
        butterfly(b.x - 21, glide, 32, spin());
        ui_text(rows[hot].help, 13, LEFT_X, 456, LEFT, QUIET, 0, ITALIC);
    } else if (page == ASK) {
        ui_blur(.85f * in);
        Box p = {width / 2.f - 190, 160, 380, 150};
        ui_frame(p.x, p.y, p.w, p.h, .96f * in);
        float y = p.y + 44;
        for (auto &l : wrap(question, 17, p.w - 60)) ui_text(l, 17, width / 2.f, y, CENTER, PALE), y += 22;
        for (int i = 0; i < 2; i++) {
            Box b = row_box(i);
            bool h = i == hot;
            ui_text(rows[i].label, h ? 21 : 19, b.x + b.w / 2, b.y + 21, CENTER, h ? GOLD : PALE, h ? DEEP : 0, BOLD);
            if (h) arrow(b.x + b.w / 2 - text_width(rows[i].label, 21, BOLD) / 2 - 18, b.y + 15, 20);
        }
    } else {
        scroll += (wish - scroll) * SDL_min(1.f, step_seconds * 16);
        static float dark = 120;
        dark += ((staged() ? 246 : 120) - dark) * SDL_min(1.f, step_seconds * 12); // the figure belongs in the card, not behind the page
        ui_blur(.9f * in), ui_rect(0, 0, width, 480, 0x04061c00 | (u32)(dark * in));
        draw_bar(in), draw_list(in), draw_card(in);
        if (!touch) draw_hints();
    }
    draw_pointer();
    ui_end();
}
void loading_picture() { loading = true; }

// --- the title: the castle at night, seen from the air ---
static void title_camera() {
    float t = seconds() * .06f;
    view.on = true;
    if constexpr (HP == 1) { // the Entrance Hall by torchlight
        view.at[0] = -420 + 60 * sinf(t), view.at[1] = -760 + 40 * cosf(t * .7f), view.at[2] = -150 + 22 * sinf(t * 1.3f);
        view.turn[0] = 300 + (int)(260 * sinf(t * 1.1f)), view.turn[1] = 44500 + (int)(900 * sinf(t * .9f)), view.turn[2] = 0;
        view.angle = 78;
        return;
    }
    view.at[0] = 30 + 90 * sinf(t), view.at[1] = 760 + 90 * cosf(t * .7f), view.at[2] = 440 + 30 * sinf(t * 1.3f);
    view.turn[0] = 700 + (int)(200 * sinf(t * 1.1f)), view.turn[1] = 46500 + (int)(500 * sinf(t * .9f)), view.turn[2] = 0;
    view.angle = 70;
}
void menu_tick() { // before every picture
    extern bool hide_flat;
    static u32 level;
    static bool playing;
    u32 h = player(), now = obj(h, "Level");
    if (now && now != level) {
        level = now, playing = false, curtain = 0, apply();
        if constexpr (HP == 1) name_chapter(titled ? "" : name_of(M32(obj(h, "XLevel") + 0x18)));
    }
    if (titled && h) {
        title_camera();
        set_flag(h, "bHidden", true);
        if constexpr (HP == 1) {
            if (!playing) playing = true, run(h, "ClientSetMusic", {{"NewSong", load_object("Music", "Engine.JS_HP_Title_Screen_v2")}, {"NewCdTrack", 255}, {"NewTransition", 1}});
        } else if (!playing) playing = true, run(h, "StopAllMusic", {}), run(h, "PlayMusic", {{"Song", 0, "sm_dia_Ambient02_01"}, {"FadeInTime", 0x3f000000}});
    }
    if constexpr (HP == 1) { // its own start menu: ours instead. It is also passed on the way from a story to a level
        static int still;
        still = !titled && page == NONE && flag(book(), "bIsOpen") && is_a(obj(book(), "curPage"), "FEMainPage") && text(book(), "_URLToLoad").empty() ? still + 1 : 0;
        if (still > 2) still = 0, set_flag(book(), "bCameFromStoryBook", false), to_title();
    }
    extern float stage_x;
    if constexpr (MODERN) stage_x = (panel_w() + width - inset_right) / 2 / width;
    malfoid_stage(staged(), titled);
    hide_flat = titled || page == OPTIONS || (HP == 1 && page != NONE); // in the options you see the world change behind them
    if (u32 p = obj(book(), "curPage"); p && page == NONE && is_a(p, "FEInGamePage"))
        if (u32 w = obj(p, "ConfirmQuit")) M32(var(p, "ConfirmQuit")) = 0, run(w, "Close", {{"bByParent", 0}}), open_leave();
    if (u32 cam = obj(h, "Cam"); HP == 2 && cam && !old_look) // the eye turns with the hand, not an eighth of a second later
        if (u8 mode = M8(var(cam, "CameraMode")); mode == 3 || mode == 6 || mode == 8) F32(var(cam, "CurrentSet") + 16) = 0;
    if (static bool track = getenv("COS_TRACK"); track && h && HP == 2 && obj(h, "Cam")) { // for tests: where Harry and the camera are, picture by picture
        u32 a = var(h, "Location"), b = var(obj(h, "Cam"), "Location"), v = var(h, "Velocity");
        logf_("track %.3f %.3f %.3f  %.3f %.3f %.3f  %.2f\n", F32(a), F32(a + 4), F32(a + 8), F32(b), F32(b + 4), F32(b + 8), hypotf(F32(v), F32(v + 4)));
        u32 r = var(obj(h, "Cam"), "Rotation");
        u32 t = var(obj(obj(h, "Cam"), "CamTarget"), "Location");
        logf_("lens %.2f turned %d %d mode %d target %.2f %.2f %.2f drawn %.2f\n", last_angle, (s16)M32(r), (s16)M32(r + 4), M8(var(obj(h, "Cam"), "CameraMode")), F32(t), F32(t + 4), F32(t + 8), F32(a + 8) + F32(var(h, "PrePivot") + 8) + F32(var(h, "SavedPrePivotZ")));
    }
    if (h && !settings.shake)
        if (u32 a = var(h, "shaketimer")) F32(a) = 0;
    remember_picture();
}
void init_menu() {
    load_settings();
    if constexpr (HP == 1) {
        hook("ChangePage", "FEBook", [](Call &k) { // its own pages for a pause and for options: ours instead
            static bool inside;
            k.go();
            u32 p = obj(k.self, "curPage");
            if (inside || titled || !(is_a(p, "FEOptionsPage") || is_a(p, "FEReportPage"))) return;
            inside = true;
            run(k.self, "CloseBook"), open_pause();
            inside = false;
        });
        hook("StartPlaying", "CutScene", [](Call &k) { // nobody makes a speech behind the start menu
            if (titled) set_flag(k.self, "bCanPlay", false);
            k.go();
        });
        return;
    }
    hook("ChangePageNamed", "FEBook", [](Call &k) { // the old options pages: ours instead
        k.go();
        u32 b = k.self, p = obj(b, "curPage");
        static bool inside;
        if (inside || !(is_a(p, "FEInputPage") || is_a(p, "FESoundVideoPage") || is_a(p, "FEOptionsPage"))) return;
        inside = true;
        tab = is_a(p, "FEInputPage") ? 2 : 0;
        run(b, "ChangePageNamed", {{"Name", 0, "INGAME"}});
        open_options();
        inside = false;
    });
    hook("ProcessTrigger", "NewMusicTrigger", [](Call &k) { // the castle under the start menu has music of its own: one piece at a time
        if (titled) set_flag(k.self, "Triggered", true), set_flag(k.self, "FadeOutAllSongs", false);
        k.go();
    });
    hook("ExitFromGame", "FEBook", [](Call &k) {
        k.go();
        to_title();
    });
}
