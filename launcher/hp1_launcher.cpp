// The Philosopher's or Sorcerer's Stone launcher: the window the game opens with.
//
// It takes the place of recomp-ui's own front page. The linker sends the calls
// for launcher_backend_run() here (see launcher.cmake), so everything around it
// stays as it was: the settings live in recomp-ui's LauncherModel, the
// improvements in its mod list, and the host saves both. The standard launcher
// is still there. It serves the page for changing buttons, and takes over when
// the pictures or fonts can't be loaded.
//
// hall.frag draws the hall. The eight improvements are its eight candles: turn
// one on and its candle lights.
#include "launcher_backend.h"
#include "launcher_binds.h"
#include "launcher_debug.h"
#include "launcher_files.h"
#include "launcher_gl.h"
#include "launcher_input.h"
#include "launcher_model.h"
#include "launcher_platform.h"
#include "launcher_theme.h"
#include "launcher_update.h"

#include "backends/imgui_impl_opengl3.h"
#include "imgui.h"

#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
LngAction __real_launcher_backend_run(LauncherPlatform*, LauncherModel*, const LauncherTheme*);
LngAction __wrap_launcher_backend_run(LauncherPlatform*, LauncherModel*, const LauncherTheme*);
void __real_launcher_platform_present(LauncherPlatform*);
void __wrap_launcher_platform_present(LauncherPlatform*);
int hp1_achievement_count(void);
}

namespace {

// ---- the disc this was built from --------------------------------------------

#ifdef HP1_EUROPE
constexpr bool EUROPE = true;
constexpr char SUBTITLE[] = "and the Philosopher\xE2\x80\x99s Stone";
constexpr char WINDOW_TITLE[] = "Harry Potter and the Philosopher's Stone YOL Edition - Launcher";
constexpr char THIS_SERIAL[] = HP1_EUROPE;
#else
constexpr bool EUROPE = false;
constexpr char SUBTITLE[] = "and the Sorcerer\xE2\x80\x99s Stone";
constexpr char WINDOW_TITLE[] = "Harry Potter and the Sorcerer's Stone YOL Edition - Launcher";
constexpr char THIS_SERIAL[] = "SLUS-01415";
#endif

// The discs of this game that can be built, by number.
struct Version { const char *serial, *name; };
constexpr Version VERSIONS[] = {
    {"SLUS-01415", "USA version"},
    {"SLES-03662", "European version in English, French and German"},
    {"SLES-03663", "European version in Spanish, Italian and Portuguese"},
    {"SLES-03664", "European version in Swedish, Norwegian and Finnish"},
    {"SLES-03665", "European version in English, Dutch and Danish"},
};

// Its name, or null for any other disc.
const char* version_name(const char* serial) {
    for (const Version& v : VERSIONS)
        if (!std::strcmp(v.serial, serial)) return v.name;
    return nullptr;
}

// ---- look -------------------------------------------------------------------

constexpr ImU32 VELLUM = IM_COL32(236, 221, 188, 255);
constexpr ImU32 GOLD   = IM_COL32(243, 196, 112, 255);
constexpr ImU32 ASH    = IM_COL32(176, 156, 130, 255);
constexpr ImU32 GARNET = IM_COL32(190, 24, 34, 255);
constexpr ImU32 WAX    = IM_COL32(222, 203, 164, 255);

constexpr int CANDLES = 8;
constexpr float MARGIN = 72, COLUMN = 500;   // the text column, at scale 1

ImU32 fade(ImU32 c, float a) {
    const int alpha = (int)((c >> IM_COL32_A_SHIFT & 255) * std::clamp(a, 0.0f, 1.0f) + 0.5f);
    return (c & ~IM_COL32_A_MASK) | ((ImU32)alpha << IM_COL32_A_SHIFT);
}

ImU32 blend(ImU32 a, ImU32 b, float t) {
    ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t,
                                                 x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}

// Moves a value toward its goal at the same pace whatever the frame rate.
float ease(float now, float goal, float dt, float rate) {
    return goal + (now - goal) * std::exp(-rate * dt);
}

// The standard launcher's pages in this one's colors.
LauncherTheme garnet_theme() {
    LauncherTheme t = launcher_theme_psx();
    t.background      = lng_rgba(0.055f, 0.031f, 0.031f, 1);
    t.background2     = lng_rgba(0.106f, 0.051f, 0.047f, 1);
    t.panel           = lng_rgba(0.102f, 0.063f, 0.055f, 1);
    t.panel_hovered   = lng_rgba(0.208f, 0.106f, 0.086f, 1);
    t.control         = lng_rgba(0.153f, 0.086f, 0.071f, 1);
    t.control_hovered = lng_rgba(0.243f, 0.118f, 0.094f, 1);
    t.border          = lng_rgba(0.337f, 0.216f, 0.153f, 1);
    t.accent          = lng_rgba(0.784f, 0.114f, 0.141f, 1);
    t.accent_dim      = lng_rgba(0.533f, 0.059f, 0.090f, 1);
    t.accent_text     = lng_rgba(1.0f, 0.945f, 0.843f, 1);
    t.accent2         = lng_rgba(0.953f, 0.769f, 0.439f, 1);
    t.text            = lng_rgba(0.925f, 0.867f, 0.737f, 1);
    t.text_muted      = lng_rgba(0.690f, 0.612f, 0.510f, 1);
    t.focus_ring      = t.accent2;
    return t;
}

// ---- drawing the hall -------------------------------------------------------

struct Gl {
    PFNGLCREATESHADERPROC CreateShader;
    PFNGLSHADERSOURCEPROC ShaderSource;
    PFNGLCOMPILESHADERPROC CompileShader;
    PFNGLGETSHADERIVPROC GetShaderiv;
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog;
    PFNGLDELETESHADERPROC DeleteShader;
    PFNGLCREATEPROGRAMPROC CreateProgram;
    PFNGLATTACHSHADERPROC AttachShader;
    PFNGLLINKPROGRAMPROC LinkProgram;
    PFNGLGETPROGRAMIVPROC GetProgramiv;
    PFNGLDELETEPROGRAMPROC DeleteProgram;
    PFNGLUSEPROGRAMPROC UseProgram;
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation;
    PFNGLUNIFORM1IPROC Uniform1i;
    PFNGLUNIFORM1FPROC Uniform1f;
    PFNGLUNIFORM1FVPROC Uniform1fv;
    PFNGLUNIFORM2FPROC Uniform2f;
    PFNGLUNIFORM3FPROC Uniform3f;
    PFNGLUNIFORM4FPROC Uniform4f;
    PFNGLUNIFORM4FVPROC Uniform4fv;
    PFNGLUNIFORMMATRIX3FVPROC UniformMatrix3fv;
    PFNGLGENVERTEXARRAYSPROC GenVertexArrays;
    PFNGLBINDVERTEXARRAYPROC BindVertexArray;
    PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays;
    PFNGLACTIVETEXTUREPROC ActiveTexture;
    PFNGLGENERATEMIPMAPPROC GenerateMipmap;

    bool load() {
        bool ok = true;
        auto get = [&](auto& f, const char* name) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(SDL_GL_GetProcAddress(name));
            ok = ok && f;
        };
#define GET(name) get(name, "gl" #name)
        GET(CreateShader); GET(ShaderSource); GET(CompileShader); GET(GetShaderiv);
        GET(GetShaderInfoLog); GET(DeleteShader); GET(CreateProgram); GET(AttachShader);
        GET(LinkProgram); GET(GetProgramiv); GET(DeleteProgram); GET(UseProgram);
        GET(GetUniformLocation); GET(Uniform1i); GET(Uniform1f); GET(Uniform1fv);
        GET(Uniform2f); GET(Uniform3f); GET(Uniform4f); GET(Uniform4fv);
        GET(UniformMatrix3fv); GET(GenVertexArrays); GET(BindVertexArray);
        GET(DeleteVertexArrays); GET(ActiveTexture); GET(GenerateMipmap);
#undef GET
        return ok;
    }
};

std::string folder() {
    const char* base = SDL_GetBasePath();
    return base ? base : "";
}

std::string asset(const char* name) { return folder() + "assets/hp1/" + name; }

std::string read_file(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

// The cut of the Stone: planes as normal and distance, in Stone radii.
const float FACETS[18][4] = {
    { 0.345f,  0.915f,  0.209f, 0.936f}, {-0.466f,  0.842f,  0.271f, 0.931f}, { 0.105f,  0.620f, -0.778f, 0.865f},
    { 0.307f,  0.614f,  0.727f, 0.823f}, {-0.755f,  0.648f, -0.098f, 0.918f}, { 0.769f,  0.243f, -0.591f, 0.795f},
    {-0.462f,  0.198f,  0.864f, 0.854f}, {-0.472f,  0.230f, -0.851f, 0.882f}, { 0.941f,  0.091f,  0.325f, 0.823f},
    {-0.795f,  0.099f,  0.599f, 0.887f}, { 0.316f, -0.202f, -0.927f, 0.795f}, { 0.345f, -0.224f,  0.912f, 0.843f},
    {-0.637f, -0.252f, -0.729f, 0.818f}, { 0.921f, -0.388f,  0.023f, 0.856f}, {-0.578f, -0.434f,  0.692f, 0.840f},
    {-0.315f, -0.766f, -0.561f, 0.958f}, { 0.305f, -0.928f,  0.216f, 0.871f}, {-0.217f, -0.975f,  0.044f, 0.944f},
};

struct Hall {
    Gl gl{};
    GLuint program = 0, vao = 0;
    LauncherTexture tex[3]{};
    float gem_x = 0, gem_y = 0, gem_r = 0;
    float flame[CANDLES][3]{};

    bool load() {
        if (!gl.load()) return false;
        int found = 0;
        bool stone = false;
        if (FILE* f = std::fopen(asset("hall.txt").c_str(), "r")) {
            char name[16];
            float x, y, h;
            while (std::fscanf(f, "%15s %f %f %f", name, &x, &y, &h) == 4) {
                if (!std::strcmp(name, "stone")) {
                    gem_x = x; gem_y = y; gem_r = h;
                    stone = true;
                } else if (found < CANDLES) {
                    flame[found][0] = x; flame[found][1] = y; flame[found++][2] = h;
                }
            }
            std::fclose(f);
        }
        static const char* const names[3] = {"hall-night.jpg", "hall-stone.jpg", "hall-candles.jpg"};
        for (int i = 0; i < 3; i++) {
            tex[i] = launcher_texture_load(asset(names[i]).c_str());
            if (!tex[i].id) return false;
            glBindTexture(GL_TEXTURE_2D, tex[i].id);
            gl.GenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        }
        return found == CANDLES && stone && compile();
    }

    GLuint shader(GLenum kind, const char* text) {
        const GLuint s = gl.CreateShader(kind);
        GLint ok = 0;
        gl.ShaderSource(s, 1, &text, nullptr);
        gl.CompileShader(s);
        gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (ok) return s;
        char log[2048] = "";
        gl.GetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "launcher: %s\n", log);
        gl.DeleteShader(s);
        return 0;
    }

    bool compile() {
        static const char* const corner =
            "#version 330 core\nout vec2 frag;\nvoid main() {\n"
            "    vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0;\n"
            "    frag = vec2(p.x, 1.0 - p.y);\n"
            "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";
        const std::string text = read_file(asset("hall.frag"));
        const GLuint v = shader(GL_VERTEX_SHADER, corner), f = shader(GL_FRAGMENT_SHADER, text.c_str());
        GLint ok = 0;
        if (v && f) {
            program = gl.CreateProgram();
            gl.AttachShader(program, v);
            gl.AttachShader(program, f);
            gl.LinkProgram(program);
            gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
        }
        if (v) gl.DeleteShader(v);
        if (f) gl.DeleteShader(f);
        gl.GenVertexArrays(1, &vao);
        return ok != 0;
    }

    void free() {
        for (LauncherTexture& t : tex) if (t.id) launcher_texture_free(&t);
        if (program) gl.DeleteProgram(program);
        if (vao) gl.DeleteVertexArrays(1, &vao);
        program = vao = 0;
    }

    GLint at(const char* name) { return gl.GetUniformLocation(program, name); }
};

// ---- updates ----------------------------------------------------------------

// recomp-update beside the game does the work, launcher_update.h asks it. This
// program is the launcher and the game in one: it ends the usual way after an
// update, so the host saves the settings, and the new version starts in its place.
launcher_update::Updates* s_updates;
std::vector<std::string> s_arguments;      // what this program was started with

void start_new_version() {
    std::fflush(nullptr);
    if (std::find(s_arguments.begin(), s_arguments.end(), "--launcher") == s_arguments.end())
        s_arguments.push_back("--launcher");    // also when it is usually skipped
    std::vector<char*> argv;
    for (std::string& a : s_arguments) argv.push_back(a.data());
    argv.push_back(nullptr);
    s_updates->start_again(argv.data());
    std::perror("launcher: the new version doesn't start");
    std::_Exit(1);                              // play.sh goes back to the version before
}

// Tells recomp-update that this version works, and waits for it (milliseconds).
// Without that a crash in the middle of the game would count as a version that
// doesn't start, and play.sh would go back to the one before.
void version_works() {
    std::string program = folder() + "recomp-update", where = folder(), ok = "ok", dir = "--dir";
    if (access(program.c_str(), X_OK) || access((where + "recomp.cfg").c_str(), R_OK)) return;
    char* const argv[] = {program.data(), ok.data(), dir.data(), where.data(), nullptr};
    pid_t pid;
    if (posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv, environ) == 0) waitpid(pid, nullptr, 0);
}

// A copy that is built from the disc can only learn that a version is out.
bool can_install() {
    const std::string cfg = "\n" + read_file(folder() + "recomp.cfg");
    return cfg.find("\ngithub ") == std::string::npos || cfg.find("\nasset ") != std::string::npos;
}

// "v0.3.1" is a name on GitHub; people read 0.3.1.
std::string number(const std::string& version) {
    return version.size() > 1 && version[0] == 'v' && std::isdigit((unsigned char)version[1]) ? version.substr(1) : version;
}

// ---- settings ---------------------------------------------------------------

enum class Kind { Toggle, Choice, Slider, Action, Note };

struct Row {
    Kind kind = Kind::Toggle;
    std::string label, help, value;
    bool on = false;
    int candle = -1;                    // the hall's candle for this one
    int now = 0, low = 0, high = 0, step = 1;
    std::function<void(int)> change;    // Toggle, Action: 0. Choice: -1 or 1. Slider: the value. Note: none.
};

// BUTTONS opens from Controls and UPDATES from Extras; they have no name at the top.
enum Page { HOME, PICTURE, GAME, CONTROLS, SOUND, EXTRAS, PAGES, BUTTONS = PAGES, UPDATES };
const char* const PAGE_NAMES[] = {"", "Picture", "Game", "Controls", "Sound", "Extras", "Buttons", "Updates"};
int page_above(int page) { return page == BUTTONS ? CONTROLS : page == UPDATES ? EXTRAS : page; }

// H_UPDATE is there only while there is a new version.
enum HomeItem { H_PLAY, H_PICTURE, H_GAME, H_CONTROLS, H_SOUND, H_EXTRAS, H_UPDATE, H_QUIT, HOME_ITEMS };

const char* const SIXTY_HZ = "hp1.enhancement.sixty-hz";     // only in the European build

struct Improvement { const char *package, *feature; };
const Improvement IMPROVEMENTS[CANDLES] = {
    {"hp1.enhancement.widescreen", "widescreen"},
    {"hp1.enhancement.hd-textures", "hd-textures"},
    {"hp1.enhancement.steady-rate", "steady-rate"},
    {"hp1.enhancement.right-stick-camera", "right-stick-camera"},
    {"hp1.enhancement.button-prompts", "button-prompts"},
    {"hp1.enhancement.achievements", "quick-saves"},
    {"hp1.enhancement.achievements", "achievements"},
    {"hp1.enhancement.achievements", "notification-sounds"},
};

// The PlayStation's buttons, with their numbers in recomp-ui's list.
struct PsxButton { const char* name; int index; bool keyboard_only; };
const PsxButton BUTTON_ROWS[] = {
    {"Cross", 6, false}, {"Circle", 5, false}, {"Square", 7, false}, {"Triangle", 4, false},
    {"L1", 8, false}, {"R1", 10, false}, {"L2", 9, false}, {"R2", 11, false},
    {"Start", 14, false}, {"Select", 15, false},
    {"Up", 0, true}, {"Down", 1, true}, {"Left", 2, true}, {"Right", 3, true},
};

// SDL's names for a controller's buttons, as they are written on it.
std::string written(const char* sdl) {
    static const char* const names[][2] = {
        {"a", "A"}, {"b", "B"}, {"x", "X"}, {"y", "Y"}, {"leftshoulder", "LB"}, {"rightshoulder", "RB"},
        {"lefttrigger", "LT"}, {"righttrigger", "RT"}, {"lefttrigger+", "LT"}, {"righttrigger+", "RT"}, {"start", "Menu"}, {"back", "View"},
        {"leftstick", "Left stick press"}, {"rightstick", "Right stick press"}, {"", "Nothing"},
    };
    for (const auto& n : names) if (!std::strcmp(sdl, n[0])) return n[1];
    return sdl;
}

enum class Back { No, FromButtons };
Back s_back = Back::No;     // the standard launcher shows one page for us
bool s_came_back;
LauncherModel* s_model;

struct Launcher {
    LauncherPlatform* p;
    LauncherModel* m;
    Hall hall;

    // look
    float u = 1;            // size of everything
    float baked = 0;
    ImFont *title{}, *title2{}, *head{}, *menu{}, *body{}, *slant{};
    ImDrawList* d{};

    // state
    int page = HOME, focus = H_PLAY, home_focus = H_PLAY;
    float scroll = 0, page_in = 0;
    double time = 0;
    float dt = 0.016f;
    float lit[CANDLES]{}, mark[CANDLES]{};
    bool lit_goal[CANDLES]{};
    std::map<std::string, float> anim;
    std::vector<Row> rows;
    std::vector<RecompLauncherCModFeature> features;
    std::string notice;
    double notice_until = 0;
    double starting = -1;    // when Play was pressed
    float flare = 0;         // how far the Stone's flare is, 0..1
    std::thread checker;     // reads the whole disc once, which takes seconds
    std::atomic<int> checked{-1};
    bool mods_changed = false;
    bool finished = false;

    // input
    LauncherPad pads[LNG_MAX_PADS]{};
    int pad_count = 0;
    float mx = -1, my = -1;
    bool mouse_moved = false, clicked = false, held = false, back_click = false;
    float wheel = 0;
    bool use_pad = false;
    int drag = -1;
    struct Repeat { int dir = 0; double next = 0; } repeat_pad;
    std::map<SDL_JoystickID, std::pair<bool, bool>> centred;   // stick axes seen at rest
    std::map<SDL_JoystickID, std::pair<int, int>> stick;
    int dpad_x = 0, dpad_y = 0;

    // disc picker
    std::thread picker;
    std::atomic<int> picked{-2};     // -2 not running, -3 running, else its answer
    char picked_path[1024]{};

    Launcher(LauncherPlatform* p_, LauncherModel* m_) : p(p_), m(m_) {}

    void say(const std::string& s, double seconds = 5) {
        notice = s;
        notice_until = time + seconds;
    }

    // -- improvements ----------------------------------------------------------

    void read_features() {
        features.clear();
        const RecompLauncherCModProvider* q = m->mods;
        if (q && q->feature_count && q->feature_get)
            for (int i = 0, n = q->feature_count(q->ctx); i < n; i++) {
                RecompLauncherCModFeature f{};
                if (q->feature_get(q->ctx, i, &f)) features.push_back(f);
            }
        for (int i = 0; i < CANDLES; i++) {
            const RecompLauncherCModFeature* f = feature(IMPROVEMENTS[i].package, IMPROVEMENTS[i].feature);
            lit_goal[i] = f && f->enabled;
        }
    }

    const RecompLauncherCModFeature* feature(const char* package, const char* id) const {
        for (const auto& f : features)
            if (!std::strcmp(f.package_id, package) && !std::strcmp(f.id, id)) return &f;
        return nullptr;
    }

    // The European game runs at 50 Hz, which makes 25 pictures a second, unless
    // it is set to run at the USA version's speed.
    int pictures() const {
        const RecompLauncherCModFeature* f = EUROPE ? feature(SIXTY_HZ, "sixty-hz") : nullptr;
        return !EUROPE || (f && f->enabled) ? 30 : 25;
    }

    void check_mods(int ok) {
        const char* e = m->mods->last_error ? m->mods->last_error(m->mods->ctx) : nullptr;
        if (!ok) say(e && e[0] ? e : "That setting could not be changed.");
        mods_changed = true;
        read_features();
    }

    void add_feature(const char* package, const char* id, const char* label, const char* help) {
        const RecompLauncherCModFeature* f = feature(package, id);
        if (!f) return;
        Row r;
        r.label = label;
        r.help = help;
        r.on = f->enabled != 0;
        for (int i = 0; i < CANDLES; i++)
            if (!std::strcmp(package, IMPROVEMENTS[i].package) && !std::strcmp(id, IMPROVEMENTS[i].feature)) r.candle = i;
        const bool on = r.on;
        r.change = [=, this](int) {
            check_mods(m->mods->feature_enable(m->mods->ctx, package, id, on ? 0 : 1));
        };
        rows.push_back(r);
    }

    // An option of an improvement, shown only while the improvement is on.
    void add_option(const char* package, const char* id, const char* option, const char* label,
                    const char* help, const char* unit = "") {
        const RecompLauncherCModFeature* f = feature(package, id);
        if (!f || !f->enabled || !m->mods->feature_option_get) return;
        for (int i = 0; i < f->option_count; i++) {
            RecompLauncherCModOption o{};
            if (!m->mods->feature_option_get(m->mods->ctx, package, id, i, &o) || std::strcmp(o.id, option)) continue;
            Row r;
            r.label = label;
            r.help = help;
            const std::string name = option;
            auto set = [=, this](const std::string& v) {
                check_mods(m->mods->feature_set_option(m->mods->ctx, package, id, name.c_str(), v.c_str()));
            };
            if (o.type == RECOMP_MOD_OPTION_BOOLEAN) {
                r.on = !std::strcmp(o.value, "true");
                const bool on = r.on;
                r.change = [=](int) { set(on ? "false" : "true"); };
            } else {
                r.kind = Kind::Slider;
                r.now = std::atoi(o.value);
                r.low = (int)o.min_value;
                r.high = (int)std::min<int64_t>(o.max_value, 64 * std::max<int64_t>(1, o.step));
                r.step = std::max(1, (int)o.step);
                r.value = std::to_string(r.now) + unit;
                r.change = [=](int v) { set(std::to_string(v)); };
            }
            rows.push_back(r);
            return;
        }
    }

    // The smooth motion improvement, on or off and its rate, as one choice.
    void add_frame_rate() {
        const char* const package = "hp1.enhancement.smooth-motion";
        const char* const id = "smooth-motion";
        const RecompLauncherCModFeature* f = feature(package, id);
        if (!f || !m->mods->feature_option_get) return;
        const std::string original = std::to_string(pictures());
        static const struct { const char *rate, *label; } RATES[] = {
            {"", ""}, {"60", "60"}, {"120", "120"}, {"0", "Match the screen"}};
        const int count = (int)std::size(RATES);
        int now = 0;
        RecompLauncherCModOption o{};
        if (f->enabled && m->mods->feature_option_get(m->mods->ctx, package, id, 0, &o))
            for (int i = 1; i < count; i++)
                if (!std::strcmp(o.value, RATES[i].rate)) now = i;
        choice("Pictures a second", now ? RATES[now].label : original,
               "The game draws " + original + ". More is smoother at the same speed, but needs a faster computer. Match the screen looks most even.",
               [=, this](int dir) {
                   const int next = (now + dir + count) % count;
                   int ok = m->mods->feature_enable(m->mods->ctx, package, id, next != 0);
                   if (ok && next) ok = m->mods->feature_set_option(m->mods->ctx, package, id, "rate", RATES[next].rate);
                   check_mods(ok);
               });
    }

    // -- the pages ---------------------------------------------------------------

    void toggle(const char* label, bool on, const char* help, std::function<void()> f) {
        Row r;
        r.label = label;
        r.help = help;
        r.on = on;
        r.change = [f](int) { f(); };
        rows.push_back(r);
    }

    void choice(const char* label, const std::string& value, const std::string& help, std::function<void(int)> f) {
        Row r;
        r.kind = Kind::Choice;
        r.label = label;
        r.help = help;
        r.value = value;
        r.change = std::move(f);
        rows.push_back(r);
    }

    void slider(const char* label, int now, int low, int high, int step, const char* unit, const char* help,
                std::function<void(int)> f) {
        Row r;
        r.kind = Kind::Slider;
        r.label = label;
        r.help = help;
        r.now = now; r.low = low; r.high = high; r.step = step;
        r.value = std::to_string(now) + unit;
        r.change = std::move(f);
        rows.push_back(r);
    }

    void action(const std::string& label, const std::string& value, const std::string& help, std::function<void()> f) {
        Row r;
        r.kind = Kind::Action;
        r.label = label;
        r.help = help;
        r.value = value;
        r.change = [f](int) { f(); };
        rows.push_back(r);
    }

    void note(const char* label, const std::string& value, const std::string& help) {
        Row r;
        r.kind = Kind::Note;
        r.label = label;
        r.help = help;
        r.value = value;
        rows.push_back(r);
    }

    void add_updates() {
        const launcher_update::Info& now = s_updates->now();
        const std::string safe = "Your saves and settings stay as they are.";
        if (changing()) {
            Row r;
            r.kind = Kind::Slider;
            r.label = now.busy && !now.doing.empty() ? now.doing : "Getting ready";
            r.help = safe + " The launcher opens again when it is done.";
            r.now = now.busy ? now.percent : 0;
            r.high = 100;
            r.value = std::to_string(r.now) + "%";
            rows.push_back(r);
            return;
        }
        if (!now.ready.empty()) {
            std::string news;
            for (const std::string& n : now.notes) news += n + " ";
            action("Update to " + number(now.ready), "Install", news + safe, [this] { change_version(Then::Install); });
        } else if (!now.newer.empty())
            action("Version " + number(now.newer) + " is out", "Open its page",
                   "Its page says what is new. Get the new source and build it into the same folder. " + safe, [this] {
                       if (!SDL_OpenURL(s_updates->now().page.c_str())) say("No browser opened. The page is " + s_updates->now().page, 20);
                   });
        note("Installed version", number(now.current), now.error.empty() ? "What you play now." : now.error + ".");
        action("Look for updates", now.looking ? "Looking" : "", "The launcher also looks each time it opens.", [] { s_updates->look(); });
        if (installs)
            toggle("Install updates by itself", want_auto >= 0 ? want_auto : now.automatic,
                   "A new version goes in when the launcher opens, without asking.",
                   [this] { want_auto = !(want_auto >= 0 ? want_auto : s_updates->now().automatic); auto_sent = false; });
        if (!now.previous.empty())
            action("Change to version " + number(now.previous), "",
                   "The version you had before. You can change back again the same way.", [this] { change_version(Then::Back); });
    }

    // For the model's settings that only have a "next one".
    static std::function<void(int)> cycle(LauncherModel* m, void (*next)(LauncherModel*), int count) {
        return [=](int dir) {
            for (int i = 0, n = dir < 0 ? count - 1 : 1; i < n; i++) next(m);
        };
    }

    void build_rows() {
        rows.clear();
        LauncherModel* const m = this->m;
        switch (page) {
        case PICTURE: {
            add_feature("hp1.enhancement.widescreen", "widescreen", "Widescreen",
                        "Shows more of the castle on each side, without stretching. Movies keep their shape.");
            add_feature("hp1.enhancement.hd-textures", "hd-textures", "Sharper textures",
                        "Four times sharper walls, floors, characters, objects and menus.");
            add_frame_rate();
            if (launcher_model_internal_resolution_offered(m)) {
                const int n = launcher_model_internal_resolution_count(m), i = launcher_model_internal_resolution_index(m);
                choice("Resolution", launcher_model_internal_resolution_label(m),
                       "How finely the 3D picture is drawn. Match your screen, or go lower on a slower graphics card.",
                       [=](int dir) { launcher_model_set_internal_resolution(m, (i + dir + n) % n); });
            }
            if (m->has_antialiasing)
                toggle("Smooth edges", m->s.antialiasing != 0, "Softens the jagged edges of walls and characters.",
                       [=] { launcher_model_cycle_aa(m); });
            if (m->has_texture_filter)
                toggle("Smooth textures", m->s.texture_filter != 0,
                       "Blends the dots of a texture into each other. Off keeps them crisp, like on the PlayStation.",
                       [=] { launcher_model_toggle_texture_filter(m); });
            if (m->has_fmv_filter)
                choice("Movies", launcher_model_fmv_filter_label(m),
                       "How movies are enlarged. Nearest shows the original dots, Bicubic is the softest.",
                       cycle(m, launcher_model_cycle_fmv_filter, 4));
            if (m->has_screen_kind)
                choice("Screen", m->s.screen_kind ? launcher_model_screen_kind_label(m) : "Clean",
                       "Makes the picture look like an old television.", cycle(m, launcher_model_cycle_screen_kind, screen_kinds()));
            if (m->has_scanlines) {
                toggle("Scan lines", m->s.scanlines != 0, "Thin dark lines across the picture, like on a television.",
                       [=] { launcher_model_toggle_scanlines(m); });
                if (m->s.scanlines)
                    slider("Scan line strength", launcher_model_scanline_strength_pct(m), 5, 100, 5, "%", "How dark the lines are.",
                           [=](int v) { launcher_model_set_scanline_strength_pct(m, v); });
            }
            choice("Full screen", launcher_model_fullscreen_label(m),
                   "Borderless switches quickly to other windows. Exclusive takes over the whole screen.",
                   [=](int dir) { launcher_model_set_fullscreen(m, (m->s.fullscreen + dir + 3) % 3); });
            if (m->has_window_size && !m->s.fullscreen)
                choice("Window size", launcher_model_window_size_label(m), "The size of the game's window.",
                       cycle(m, launcher_model_cycle_window_size, 4));
            break;
        }
        case GAME:
            if (EUROPE)
                add_feature(SIXTY_HZ, "sixty-hz", "Speed of the USA version",
                            "The European game was made for 50 Hz televisions and runs a sixth slower. This runs it at 60, as in the USA.");
            add_feature("hp1.enhancement.steady-rate", "steady-rate", "Steady frame rate",
                        pictures() == 30 ? "Holds 30 frames a second in fights and outdoors, where the PlayStation slowed down."
                                         : "Holds 25 frames a second in fights and outdoors, where the PlayStation slowed down.");
            add_feature("hp1.enhancement.puffskeins", "puffskein-range", "Attentive Puffskeins",
                        "The Puffskeins in the forest notice Harry from further away, so they are easier to lead.");
            add_option("hp1.enhancement.puffskeins", "puffskein-range", "range", "Puffskein range",
                       "100% is the original game.", "%");
            add_feature("hp1.enhancement.achievements", "quick-saves", "Quick saves",
                        "Hold View and press X to save anywhere, View and Y to go back there. Keep using the save books too.");
            add_feature("hp1.enhancement.achievements", "achievements", "Achievements",
                        "For the story, the bosses and the collectibles. Hold View and press B in the game to see them.");
            add_option("hp1.enhancement.achievements", "achievements", "count-saves", "Count earlier progress",
                       "Also unlocks what a save had already done before you turned achievements on.");
            add_feature("hp1.enhancement.achievements", "notification-sounds", "Notification sounds",
                        "A chime for a new achievement, for saving and for loading.");
            break;
        case CONTROLS: {
            add_player_row();
            add_feature("hp1.enhancement.right-stick-camera", "right-stick-camera", "Right-stick camera",
                        "Turn the camera with the right stick. The triggers still turn it too.");
            const char* const camera = "hp1.enhancement.right-stick-camera";
            add_option(camera, "right-stick-camera", "speed", "Camera speed", "100% is as fast as the triggers turn it.", "%");
            add_option(camera, "right-stick-camera", "tilt", "Look up and down", "The view levels out when you let go of the stick.");
            add_option(camera, "right-stick-camera", "invert-x", "Invert left and right", "Turns the camera the other way.");
            add_option(camera, "right-stick-camera", "invert-y", "Invert up and down", "Tilts the camera the other way.");
            add_feature("hp1.enhancement.button-prompts", "button-prompts", "Xbox button prompts",
                        "Shows A, B, X and Y instead of the PlayStation buttons. The voices still say the PlayStation names.");
            slider("Stick dead zone", m->s.deadzone[0], 0, 50, 5, "%",
                   "How far the sticks move before they count. Raise it if Harry walks by himself.",
                   [=](int v) { launcher_model_set_deadzone(m, 0, v); });
            action("Change buttons", "", "Choose which button does what.", [this] { open_page(BUTTONS); });
            break;
        }
        case BUTTONS: {
            const bool pad = m->s.player_src[0] == 2;
            for (const PsxButton& b : BUTTON_ROWS) {
                if (pad && b.keyboard_only) continue;
                const int k = b.index;
                action(b.name, catching == k ? (pad ? "Press a button" : "Press a key") : pad ? written(m->pad_binds[0][k]) : m->binds[0][k],
                       pad ? "Choose this, then press the button on your controller that should be this PlayStation button."
                           : "Choose this, then press the key that should be this PlayStation button.",
                       [this, k] { catch_button(k); });
            }
            action("Back to normal", "", "Puts every button back where it was at first.", [this] { launcher_binds_reset_player(this->m, 1); });
            action("Sticks and shortcuts", "", "Opens the classic launcher's page, with every button there is.", [this] { leave = Leave::Buttons; });
            break;
        }
        case SOUND:
            slider("Volume", m->s.volume, 0, 100, 5, "%", "Everything you hear in the game.",
                   [=](int v) { launcher_model_volume_delta(m, v - m->s.volume); });
            if (m->has_spu_hq)
                toggle("Cleaner sound", m->s.spu_hq != 0,
                       "Plays voices and music more smoothly than the PlayStation's sound chip did.",
                       [=] { launcher_model_toggle_spu_hq(m); });
            choice("Sample rate", std::to_string(m->s.audio_freq / 1000) + (m->s.audio_freq % 1000 ? ".1 kHz" : " kHz"),
                   "44.1 kHz is what the disc uses.", cycle(m, launcher_model_cycle_freq, 3));
            add_feature("hp1.enhancement.achievements", "notification-sounds", "Notification sounds",
                        "A chime for a new achievement, for saving and for loading.");
            break;
        case EXTRAS:
            action("Game disc", m->rom_file, "Choose the .cue file of your disc if you moved it.", [this] { pick_disc(); });
            if (m->has_renderer)
                choice("Graphics", launcher_model_renderer_label(m),
                       "OpenGL uses your graphics card. Sharper textures and Xbox prompts need it.",
                       [=](int dir) {
                           const int n = std::max(2, launcher_model_renderer_count(m));
                           launcher_model_set_renderer(m, (m->s.renderer + dir + n) % n);
                       });
            add_feature("psx.enhancement.cd-speed", "cd-speed", "Faster disc",
                        "Shorter loading. Experimental: lower the speed if a load gets stuck.");
            add_option("psx.enhancement.cd-speed", "cd-speed", "multiplier", "Disc speed", "1 is a PlayStation. Try 4 first.", "x");
            add_feature("psx.enhancement.fast-loading", "fast-loading", "Fast forward loading",
                        "Experimental: runs the game faster while it loads, which can make it jump.");
            add_feature("psx.enhancement.pgxp", "pgxp", "Steadier 3D shapes",
                        "Experimental: less wobble in walls and floors. Looks bad together with sharper textures.");
            if (s_updates && s_updates->now().available) {
                const launcher_update::Info& now = s_updates->now();
                action("Updates", !now.ready.empty() ? number(now.ready) + " is ready" : !now.newer.empty() ? number(now.newer) + " is out" : number(now.current),
                       installs ? "Look for a new version, install it, or go back to the one before." : "Look for a new version.", [this] { open_page(UPDATES); });
            }
            toggle("Skip this launcher", m->s.skip_launcher != 0,
                   "Starts the game right away next time. To get back here, start play.sh with --launcher.",
                   [=] { m->s.skip_launcher = !m->s.skip_launcher; });
            action("Classic launcher", "", "Opens the plain launcher, with every setting there is. This one is back the next time you start.",
                   [this] { leave = Leave::Classic; });
            break;
        case UPDATES: add_updates(); break;
        default: break;
        }
    }

    int screen_kinds() const {
        // The model only has labels and "next", so count until they come around.
        static int count = 0;
        if (!count) {
            LauncherModel* q = new LauncherModel(*m);
            const int first = q->s.screen_kind;
            do { launcher_model_cycle_screen_kind(q); count++; } while (q->s.screen_kind != first && count < 16);
            delete q;
        }
        return count;
    }

    void add_player_row() {
        std::string value = "Keyboard";
        if (m->s.player_src[0] == 2) value = m->player_pad_name[0][0] ? m->player_pad_name[0] : "Controller";
        choice("Play with", value, pad_count ? "The controller or keyboard you play with."
                                             : "The controller or keyboard you play with. No controller is connected right now.",
               [this](int dir) {
                   int now = 0;     // 0 is the keyboard, then the controllers
                   for (int i = 0; i < pad_count; i++)
                       if (m->s.player_src[0] == 2 && !std::strcmp(pads[i].guid, m->s.player_gamepad_guid[0])) now = i + 1;
                   if (now == 0 && m->s.player_src[0] == 2 && !pad_count) { launcher_model_set_source(m, 0, 1, 0, nullptr, nullptr); return; }
                   const int n = pad_count + 1, want = (now + dir + n) % n;
                   if (want == 0) launcher_model_set_source(m, 0, 1, 0, nullptr, nullptr);
                   else launcher_model_set_source(m, 0, 2, pads[want - 1].id, pads[want - 1].name, pads[want - 1].guid);
               });
    }

    // -- things that take over ----------------------------------------------------

    enum class Leave { No, Classic, Buttons } leave = Leave::No;

    // Waits for the button or key that should become PlayStation button k.
    int catching = -1;
    double catch_until = 0;

    void catch_button(int k) {
        if (m->s.player_src[0] == 2 && !selected_pad()) { say("Connect your controller first."); return; }
        catching = k;
        catch_until = time + 8;
    }

    SDL_JoystickID selected_pad() const {
        for (int i = 0; i < pad_count; i++)
            if (!std::strcmp(pads[i].guid, m->s.player_gamepad_guid[0])) return pads[i].id;
        return 0;
    }

    // Takes every event while waiting. True: it was for this.
    bool caught(const SDL_Event& e) {
        if (catching < 0) return false;
        const bool pad = m->s.player_src[0] == 2;
        switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat) return true;
            if (e.key.key != SDLK_ESCAPE) {
                if (pad) return true;
                launcher_binds_set_button(m, 1, catching, e.key.scancode);
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            const int b = e.gbutton.button;
            if (!pad || e.gbutton.which != selected_pad() || (b >= SDL_GAMEPAD_BUTTON_DPAD_UP && b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) return true;
            launcher_binds_set_pad_button(m, 1, catching, LNG_PADBIND_BUTTON, b, 0);
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const int a = e.gaxis.axis;
            const bool trigger = a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            if (!pad || !trigger || e.gaxis.which != selected_pad() || e.gaxis.value < 20000) return true;
            launcher_binds_set_pad_button(m, 1, catching, LNG_PADBIND_AXIS, a, 1);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP: case SDL_EVENT_KEY_UP: return true;
        default: return false;
        }
        catching = -1;
        return true;
    }

    void pick_disc(const std::string& why = "") {
        if (picked != -2) return;
        picked = -3;
        std::snprintf(picked_path, sizeof picked_path, "%s", m->rom_full);
        picker = std::thread([this] {
            static const char* const patterns[] = {"*.cue"};
            picked = launcher_try_pick_file("Choose your disc's .cue file", patterns, 1, "Disc image", picked_path, sizeof picked_path);
        });
        say(why + "Choose the .cue file in the window that opened.", 60);
    }

    void poll_picker() {
        if (picked < -1) return;
        picker.join();
        const int r = picked;
        picked = -2;
        notice_until = 0;
        if (r == 1) {
            launcher_model_set_rom(m, picked_path);
            // The host learns the disc from Play; this is for closing instead.
            if (disc_ok()) {
                if (FILE* f = std::fopen((folder() + "disc.cfg").c_str(), "w")) {
                    std::fprintf(f, "%s\n", m->rom_full);
                    std::fclose(f);
                }
            }
            say(disc_ok() ? "Disc verified." : wrong_disc(), 8);
        } else if (r < 0)
            say((m->rom_present && !disc_ok() ? wrong_disc() + " " : "") +
                "No file window is available here. The classic launcher can browse for the disc.", 12);
    }

    bool disc_ok() const { return launcher_model_can_launch(m); }

    // Which other version of the game the disc in the settings is, or null.
    const char* other_disc() const {
        return m->rom_present && std::strcmp(m->verify.serial, THIS_SERIAL) ? version_name(m->verify.serial) : nullptr;
    }

    std::string wrong_disc() const {
        const std::string needed = version_name(THIS_SERIAL);
        if (const char* other = other_disc())
            return std::string("That is the ") + other + ". This game was built from the " + needed + " and needs that disc.";
        return "That disc can't be used. This game needs the " + needed + " (" + THIS_SERIAL + ").";
    }

    bool save_mods() {
        const char* disc = launcher_model_effective_rom_path(m);
        return !m->mods || !m->mods->commit || m->mods->commit(m->mods->ctx, disc ? disc : "");
    }

    void play() {
        if (starting >= 0 || changing()) return;
        if (!disc_ok()) {
            pick_disc(m->rom_present ? wrong_disc() + " " : "");
            return;
        }
        starting = time;
        save_mods_aside();
    }

    void save_mods_aside() {
        checked = -1;
        checker = std::thread([this] { checked = save_mods(); });
    }

    // The Stone glows while the disc is read, and flares up once it's done.
    // Nothing else may use m->mods until then.
    void start_game() {
        if (starting < 0) return;
        flare = std::min(flare + dt / 1.35f, checked < 0 ? 0.42f : 1.05f);
        if (checked < 0) return;
        if (checker.joinable()) checker.join();
        if (!checked) {
            const char* e = m->mods->last_error ? m->mods->last_error(m->mods->ctx) : nullptr;
            say(e && e[0] ? e : "An improvement could not be loaded.", 10);
            starting = -1;
            flare = 0;
        }
    }

    void quit() { if (!changing()) p->should_quit = true; }

    // -- updates ---------------------------------------------------------------------

    enum class Then { No, Install, Back } then = Then::No;
    int want_auto = -1;             // 0 or 1 until recomp-update has written it down
    bool auto_sent = false;
    const bool installs = can_install();
    const Uint64 opened = SDL_GetTicks();
    std::string told;               // the updater's last words, said once

    // Another version is going in: nothing else may happen until it is there.
    bool changing() const {
        return starting < 0 && (then != Then::No || checker.joinable() || (s_updates && s_updates->now().busy));
    }

    // What was changed on the pages is saved first. The new version reads it.
    void change_version(Then to) {
        then = to;
        if (mods_changed) save_mods_aside();
        mods_changed = false;
    }

    void follow_updates() {
        if (!s_updates || starting >= 0) return;
        const launcher_update::Info& now = s_updates->now();
        if (!checker.joinable() || checked >= 0) {
            if (checker.joinable()) checker.join();
            // It takes one thing at a time, so ask until it has begun.
            if (then == Then::Install) s_updates->install();
            if (then == Then::Back) s_updates->back();
            if (now.busy || (then == Then::Install ? now.ready : now.previous).empty()) then = Then::No;
        }
        if (want_auto >= 0) {                       // sent at once: the launcher may be closed the next moment
            if (!auto_sent) auto_sent = s_updates->set_auto(want_auto);
            if (auto_sent && (now.automatic == want_auto || !now.error.empty())) want_auto = -1;
        }
        s_updates->poll();
        if (SDL_GetTicks() - opened > 1500) s_updates->opened();
        if (s_updates->restart()) {
            p->should_quit = true;
            return;
        }
        if (now.busy) {
            if (page != UPDATES) open_page(UPDATES);            // it installs by itself
            if (mods_changed) change_version(Then::No);
        }
        const std::string words = !now.error.empty() ? now.error : now.message;
        if (words != told && !words.empty()) say(words + ".", words == now.undone ? 15 : 5); // a new version that didn't start: seen late
        told = words;
        if (page == HOME && focus == H_UPDATE && !update_out()) focus = H_EXTRAS;
    }

    bool update_out() const { return s_updates && !(s_updates->now().ready.empty() && s_updates->now().newer.empty()); }

    // -- input ---------------------------------------------------------------------

    void open_page(int to) {
        if (page == HOME) home_focus = focus;
        catching = -1;
        page = to;
        focus = to == HOME ? home_focus : 0;
        if (to == HOME && focus == H_UPDATE && !update_out()) focus = H_EXTRAS;
        scroll = 0;
        page_in = 0;
        drag = -1;
        build_rows();
    }

    void turn_page(int dir) {
        if (page == HOME || page_above(page) != page) return;
        const int n = PAGES - 1;
        open_page((page - 1 + dir + n) % n + 1);
        home_focus = H_PICTURE + page - 1;
    }

    void up_down(int dir) {
        const int n = page == HOME ? (int)HOME_ITEMS : (int)rows.size();
        if (n) focus = (focus + dir + n) % n;
        if (page == HOME && focus == H_UPDATE && !update_out()) focus += dir;
        follow = true;
    }

    void left_right(int dir) {
        if (page == HOME || focus >= (int)rows.size()) return;
        const Row r = rows[focus];
        switch (r.kind) {
        case Kind::Toggle: if ((dir > 0) != r.on) r.change(0); break;
        case Kind::Choice: r.change(dir); break;
        case Kind::Slider: {
            // From a value between two steps, go to the nearer step first.
            const int v = dir > 0 ? (r.now / r.step + 1) * r.step : ((r.now + r.step - 1) / r.step - 1) * r.step;
            const int to = std::clamp(v, r.low, r.high);
            if (to != r.now) r.change(to);
            break;
        }
        case Kind::Action: case Kind::Note: break;
        }
        build_rows();
    }

    void accept() {
        if (page == HOME) {
            if (focus == H_PLAY) play();
            else if (focus == H_QUIT) quit();
            else if (focus == H_UPDATE) open_page(UPDATES);
            else open_page(PICTURE + focus - H_PICTURE);
            return;
        }
        if (focus >= (int)rows.size()) return;
        const Row r = rows[focus];
        if (r.kind == Kind::Choice) r.change(1);
        else if (r.kind == Kind::Toggle || r.kind == Kind::Action) r.change(0);
        build_rows();
    }

    void back() {
        if (page == BUTTONS || page == UPDATES) {
            const char* const from = page == BUTTONS ? "Change buttons" : "Updates";
            open_page(page_above(page));
            for (int i = 0; i < (int)rows.size(); i++) if (rows[i].label == from) focus = i;
            follow = true;
        } else if (page != HOME) open_page(HOME);
        else focus = H_QUIT;
    }

    bool follow = false;    // scroll to the chosen row

    void key(SDL_Keycode k, bool again) {
        use_pad = false;
        switch (k) {
        case SDLK_UP: up_down(-1); break;
        case SDLK_DOWN: up_down(1); break;
        case SDLK_LEFT: left_right(-1); break;
        case SDLK_RIGHT: left_right(1); break;
        case SDLK_TAB: case SDLK_E: case SDLK_PAGEDOWN: turn_page(1); break;
        case SDLK_Q: case SDLK_PAGEUP: turn_page(-1); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: if (!again) accept(); break;
        case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!again) back(); break;
        default: break;
        }
    }

    void button(int b, bool down) {
        if (down) use_pad = true;
        switch (b) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: dpad_y = down ? -1 : 0; break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: dpad_y = down ? 1 : 0; break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: dpad_x = down ? -1 : 0; break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: dpad_x = down ? 1 : 0; break;
        case SDL_GAMEPAD_BUTTON_SOUTH: if (down) accept(); break;
        case SDL_GAMEPAD_BUTTON_EAST: if (down) back(); break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: if (down) turn_page(-1); break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: if (down) turn_page(1); break;
        case SDL_GAMEPAD_BUTTON_START: if (down) play(); break;
        default: break;
        }
    }

    // A stick counts only after it has been seen at rest: some virtual pads
    // report an axis pushed all the way from the start.
    void axis(SDL_JoystickID id, int a, int value) {
        if (a != SDL_GAMEPAD_AXIS_LEFTX && a != SDL_GAMEPAD_AXIS_LEFTY) return;
        const bool x = a == SDL_GAMEPAD_AXIS_LEFTX;
        bool& rest = x ? centred[id].first : centred[id].second;
        int& at = x ? stick[id].first : stick[id].second;
        if (std::abs(value) < 9000) { rest = true; at = 0; }
        else if (rest && std::abs(value) > 19000) { at = value < 0 ? -1 : 1; use_pad = true; }
    }

    void pad_directions() {
        int x = dpad_x, y = dpad_y;
        for (const auto& s : stick) {
            if (!x) x = s.second.first;
            if (!y) y = s.second.second;
        }
        const int dir = y ? (y < 0 ? 1 : 2) : x ? (x < 0 ? 3 : 4) : 0;
        if (dir != repeat_pad.dir) repeat_pad = {dir, time + 0.38};
        else if (dir && time >= repeat_pad.next) repeat_pad.next = time + 0.085;
        else return;
        if (dir == 1) up_down(-1);
        else if (dir == 2) up_down(1);
        else if (dir == 3) left_right(-1);
        else if (dir == 4) left_right(1);
    }

    void events() {
        mouse_moved = clicked = back_click = false;
        wheel = 0;
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 8)) return;
        do {
            const float s = p->input_scale > 0 ? p->input_scale : 1;
            if (caught(e)) continue;
            if (starting >= 0 && e.type != SDL_EVENT_QUIT && e.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED) continue;
            // While a version goes in nothing can be chosen, but letting go of something counts.
            if (changing() && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                               e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL)) continue;
            switch (e.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit(); break;
            case SDL_EVENT_KEY_DOWN: key(e.key.key, e.key.repeat); break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: button(e.gbutton.button, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN); break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: axis(e.gaxis.which, e.gaxis.axis, e.gaxis.value); break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                stick.erase(e.gdevice.which);
                centred.erase(e.gdevice.which);
                dpad_x = dpad_y = 0;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                mx = e.motion.x / s; my = e.motion.y / s;
                mouse_moved = true;
                use_pad = false;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                mx = e.button.x / s; my = e.button.y / s;
                if (e.button.button == SDL_BUTTON_LEFT) clicked = held = true;
                else if (e.button.button == SDL_BUTTON_RIGHT || e.button.button == SDL_BUTTON_X1) back_click = true;
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.button == SDL_BUTTON_LEFT) { held = false; drag = -1; }
                break;
            case SDL_EVENT_MOUSE_WHEEL: wheel += e.wheel.y; break;
            default: break;
            }
        } while (SDL_PollEvent(&e));
    }

    // -- text ------------------------------------------------------------------------

    float width(ImFont* f, float size, const std::string& s) const {
        return f->CalcTextSizeA(size * u, 1e9f, 0, s.c_str()).x;
    }

    ImVec2 snap(float x, float y) const {
        const float k = p->display_scale > 0 ? p->display_scale : 1;
        return ImVec2(std::round(x * k) / k, std::round(y * k) / k);
    }

    void text(ImFont* f, float size, float x, float y, ImU32 c, const std::string& s, float wrap = 0) {
        d->AddText(f, size * u, snap(x, y + 1.5f * u), fade(IM_COL32_BLACK, 0.55f * (c >> 24) / 255.0f), s.c_str(), nullptr, wrap);
        d->AddText(f, size * u, snap(x, y), c, s.c_str(), nullptr, wrap);
    }

    // Lit from above: the letters go from one color to another downward.
    void gilded(ImFont* f, float size, float x, float y, ImU32 top, ImU32 bottom, const std::string& s) {
        const ImVec2 at = snap(x, y);
        for (int i = 3; i > 0; i--)
            d->AddText(f, size * u, ImVec2(at.x, at.y + i * u), fade(IM_COL32_BLACK, 0.28f * (top >> 24) / 255.0f), s.c_str());
        const int first = d->VtxBuffer.Size;
        d->AddText(f, size * u, at, IM_COL32_WHITE, s.c_str());
        const float from = at.y + size * u * 0.18f, to = at.y + size * u * 0.88f;
        for (int i = first; i < d->VtxBuffer.Size; i++) {
            ImDrawVert& v = d->VtxBuffer[i];
            v.col = blend(top, bottom, std::clamp((v.pos.y - from) / (to - from), 0.0f, 1.0f));
        }
    }

    bool over(float x, float y, float w, float h) const { return mx >= x && my >= y && mx < x + w && my < y + h; }

    // A small cut ruby, the mark of the chosen line.
    void ruby(float x, float y, float r, float a) {
        const ImVec2 t(x, y - r * 1.25f), b(x, y + r * 1.25f), l(x - r, y), e(x + r, y), c(x - r * 0.12f, y - r * 0.12f);
        for (int i = 4; i > 0; i--)
            d->AddCircleFilled(ImVec2(x, y), r * (1.0f + i * 0.55f), fade(IM_COL32(255, 40, 30, 255), a * 0.055f), 24);
        d->AddTriangleFilled(l, t, c, fade(IM_COL32(255, 92, 78, 255), a));
        d->AddTriangleFilled(t, e, c, fade(IM_COL32(214, 24, 32, 255), a));
        d->AddTriangleFilled(e, b, c, fade(IM_COL32(122, 8, 20, 255), a));
        d->AddTriangleFilled(b, l, c, fade(IM_COL32(176, 14, 26, 255), a));
    }

    // A setting that is on or off: a candle, burning or not.
    void candle(float x, float y, float on, float a, float seed) {
        const float w = 7 * u, h = 15 * u, top = y - 1 * u;
        const ImU32 wax = blend(IM_COL32(118, 104, 84, 255), WAX, 0.5f + 0.5f * on);
        d->AddRectFilledMultiColor(ImVec2(x - w / 2, top), ImVec2(x + w / 2, top + h),
                                   fade(blend(wax, IM_COL32(255, 226, 160, 255), on * 0.8f), a), fade(blend(wax, IM_COL32(255, 226, 160, 255), on * 0.8f), a),
                                   fade(blend(wax, IM_COL32_BLACK, 0.45f), a), fade(blend(wax, IM_COL32_BLACK, 0.3f), a));
        d->AddLine(ImVec2(x, top), ImVec2(x, top - 3.5f * u), fade(blend(IM_COL32(150, 132, 108, 255), IM_COL32(40, 28, 20, 255), on), a), 1.4f * u);
        if (on < 0.02f) return;
        const float t = (float)time * 6 + seed * 9, sway = (std::sin(t) + std::sin(t * 1.7f + 1)) * 0.45f * u;
        const float tall = (13 + std::sin(t * 1.3f)) * u * on, wide = 3.9f * u * std::sqrt(on), foot = top - 2 * u;
        for (int i = 5; i > 0; i--)
            d->AddCircleFilled(ImVec2(x, foot - tall * 0.4f), i * 4.6f * u, fade(IM_COL32(255, 160, 60, 255), a * on * 0.05f), 28);
        auto shape = [&](float k, ImU32 c) {
            const ImVec2 tip(x + sway, foot - tall * k);
            d->PathLineTo(ImVec2(x, foot));
            d->PathBezierCubicCurveTo(ImVec2(x - wide * k * 1.5f, foot - tall * 0.12f * k), ImVec2(x - wide * k * 0.9f, foot - tall * 0.55f * k), tip, 12);
            d->PathBezierCubicCurveTo(ImVec2(x + wide * k * 0.9f, foot - tall * 0.55f * k), ImVec2(x + wide * k * 1.5f, foot - tall * 0.12f * k), ImVec2(x, foot), 12);
            d->PathFillConvex(c);
        };
        shape(1.0f, fade(IM_COL32(255, 150, 48, 255), a * on));
        shape(0.66f, fade(IM_COL32(255, 226, 150, 255), a * on));
    }

    void chevron(float x, float y, int dir, ImU32 c) {
        const float r = 4.5f * u;
        const ImVec2 q[3] = {ImVec2(x - dir * r * 0.5f, y - r), ImVec2(x + dir * r * 0.5f, y), ImVec2(x - dir * r * 0.5f, y + r)};
        d->AddPolyline(q, 3, c, 0, 1.8f * u);
    }

    // -- pages on screen ---------------------------------------------------------------

    float& smooth(const std::string& name, float goal, float rate) {
        auto it = anim.find(name);
        if (it == anim.end()) it = anim.emplace(name, goal).first;
        it->second = ease(it->second, goal, dt, rate);
        return it->second;
    }

    float in(float delay) const {     // a line's part of the page appearing
        const float t = std::clamp((page_in - delay) / 0.28f, 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    }

    void draw_home(float a) {
        const float x = MARGIN * u, h = (float)p->logical_h;
        float y = std::max(44 * u, h * 0.115f);
        gilded(title, 82, x - 3 * u, y, fade(IM_COL32(255, 240, 206, 255), a), fade(IM_COL32(222, 158, 74, 255), a), "Harry Potter");
        gilded(title2, 37, x, y + 84 * u, fade(IM_COL32(246, 228, 190, 255), a), fade(IM_COL32(206, 158, 92, 255), a),
               SUBTITLE);
        gilded(title2, 28, x, y + 127 * u, fade(IM_COL32(246, 228, 190, 255), a), fade(IM_COL32(206, 158, 92, 255), a),
               "YOL Edition (Year of Linux)");

        const bool news = update_out();
        const std::string update = !news ? "" : !s_updates->now().ready.empty() ? "Update to " + number(s_updates->now().ready)
                                                                               : "Version " + number(s_updates->now().newer) + " is out";
        const char* const names[HOME_ITEMS] = {"Play", "Picture", "Game", "Controls", "Sound", "Extras", update.c_str(), "Quit"};
        y += 184 * u;
        const float step = std::clamp((h - y - 96 * u) / (HOME_ITEMS - !news + 0.35f), 38 * u, 52 * u);
        for (int i = 0; i < HOME_ITEMS; i++) {
            if (i == H_UPDATE && !news) continue;
            const float size = i == H_PLAY ? 46.0f : 31.0f, line = i == H_PLAY ? step * 1.35f : step;
            const float w = width(i == H_PLAY ? head : menu, size, names[i]);
            if (over(x - 34 * u, y, w + 60 * u, line) && starting < 0) {
                if (mouse_moved || clicked) focus = i;
                if (clicked) { accept(); if (page != HOME) return; }
            }
            const float f = smooth(std::string("home") + names[i], focus == i ? 1.0f : 0.0f, 16);
            const float ty = y + (line - size * u) / 2 - 2 * u, tx = x + 6 * u * f;
            if (f > 0.01f) ruby(x - 20 * u, y + line / 2 + 1 * u, 7.5f * u, f * a);
            if (i == H_PLAY)
                gilded(head, size, tx, ty, fade(blend(VELLUM, IM_COL32(255, 244, 214, 255), f), a), fade(blend(IM_COL32(206, 170, 116, 255), GOLD, f), a), names[i]);
            else text(menu, size, tx, ty, fade(blend(i == H_UPDATE ? GOLD : IM_COL32(204, 184, 150, 255), IM_COL32(255, 240, 208, 255), f), a), names[i]);
            y += line;
        }
    }

    void draw_page(float a) {
        const float x = MARGIN * u, w = std::min(COLUMN * u, p->logical_w - 2 * x), h = (float)p->logical_h;
        // The pages, by name; the open one is lit.
        float tx = x, y = std::max(40 * u, h * 0.075f);
        for (int i = PICTURE; i < PAGES; i++) {
            const float f = smooth(std::string("tab") + PAGE_NAMES[i], page_above(page) == i ? 1.0f : 0.0f, 14);
            const float tw = width(menu, 29, PAGE_NAMES[i]);
            const bool hover = over(tx - 8 * u, y - 4 * u, tw + 16 * u, 44 * u);
            text(menu, 29, tx, y, fade(blend(hover ? IM_COL32(224, 202, 164, 255) : ASH, IM_COL32(255, 238, 202, 255), f), a), PAGE_NAMES[i]);
            if (f > 0.01f) {
                const float mid = tx + tw / 2, half = tw * 0.5f * f;
                d->AddRectFilledMultiColor(ImVec2(mid - half, y + 38 * u), ImVec2(mid, y + 40 * u), fade(GARNET, 0), fade(IM_COL32(255, 60, 48, 255), a * f),
                                           fade(IM_COL32(255, 60, 48, 255), a * f), fade(GARNET, 0));
                d->AddRectFilledMultiColor(ImVec2(mid, y + 38 * u), ImVec2(mid + half, y + 40 * u), fade(IM_COL32(255, 60, 48, 255), a * f), fade(GARNET, 0),
                                           fade(GARNET, 0), fade(IM_COL32(255, 60, 48, 255), a * f));
            }
            if (hover && clicked && page != i) { open_page(i); home_focus = H_PICTURE + i - 1; clicked = false; }
            tx += tw + 27 * u;
        }

        const float top = y + 64 * u, help_h = 84 * u, foot = h - 62 * u, line = 45 * u;
        const float bottom = foot - help_h, all = line * rows.size(), room = std::max(line, bottom - top);
        if (follow || drag < 0) {
            if (follow) {
                const float at = focus * line;
                goal = std::clamp(goal, at + line * 1.6f - room, at - line * 0.6f);
                follow = false;
            }
            goal -= wheel * line * 1.2f;
            goal = std::clamp(goal, 0.0f, std::max(0.0f, all - room));
            scroll = ease(scroll, goal, dt, 18);
        }

        d->PushClipRect(ImVec2(0, top), ImVec2(x + w + 40 * u, top + room), true);
        for (int i = 0; i < (int)rows.size(); i++) {
            const Row r = rows[i];
            const float ry = top + i * line - scroll, mid = ry + line / 2, ra = a * in(0.02f * i);
            if (ry > top + room || ry + line < top) continue;
            const bool hover = over(x - 16 * u, std::max(ry, top), w + 32 * u, std::min(line, top + room - ry)) && my < top + room && drag < 0;
            if (hover && (mouse_moved || clicked)) focus = i;
            const float f = smooth(std::string(PAGE_NAMES[page]) + r.label, focus == i ? 1.0f : 0.0f, 18);
            if (f > 0.01f) {
                d->AddRectFilledMultiColor(ImVec2(x - 16 * u, ry + 2 * u), ImVec2(x + w + 16 * u, ry + line - 2 * u), fade(IM_COL32(150, 20, 28, 255), 0.46f * f * ra),
                                           fade(IM_COL32(120, 16, 24, 255), 0.10f * f * ra), fade(IM_COL32(120, 16, 24, 255), 0.10f * f * ra), fade(IM_COL32(150, 20, 28, 255), 0.46f * f * ra));
                ruby(x - 30 * u, mid, 6 * u, f * ra);
            }
            text(body, 22, x, mid - 14 * u, fade(blend(VELLUM, IM_COL32(255, 243, 216, 255), f), ra), r.label);
            draw_control(r, i, x + w, mid, f, ra, hover);
        }
        d->PopClipRect();
        if (all > room + 1) {      // how far down the list is
            const float bar = room * room / all, by = top + (room - bar) * scroll / (all - room);
            d->AddRectFilled(ImVec2(x + w + 26 * u, by), ImVec2(x + w + 28.5f * u, by + bar), fade(ASH, 0.5f * a), 2 * u);
        }
        if (focus < (int)rows.size())
            text(slant, 20, x, bottom + 16 * u, fade(IM_COL32(214, 194, 160, 255), a), shortened(rows[focus].help, w, foot - bottom - 16 * u), w);
    }

    // What is new in a version can be longer than the room for it.
    std::string shortened(const std::string& s, float wrap, float room) const {
        auto fits = [&](const std::string& t) { return slant->CalcTextSizeA(20 * u, 1e9f, wrap, t.c_str()).y <= room; };
        std::string t = s;
        for (size_t cut = s.size(); !fits(t) && (cut = s.rfind(' ', cut - 1)) != std::string::npos && cut;) t = s.substr(0, cut) + "\xE2\x80\xA6";
        return t;
    }
    float goal = 0;

    void draw_control(const Row& r, int i, float right, float mid, float f, float a, bool hover) {
        switch (r.kind) {
        case Kind::Toggle: {
            const float on = smooth(std::string("on") + PAGE_NAMES[page] + r.label, r.on ? 1.0f : 0.0f, 10);
            const char* const word = r.on ? "On" : "Off";
            candle(right - 9 * u, mid + 2 * u, on, a, (float)i);
            text(body, 20, right - 32 * u - width(body, 20, word), mid - 12.5f * u, fade(blend(ASH, GOLD, on), a), word);
            break;
        }
        case Kind::Choice: {
            const float vw = std::min(width(body, 20, r.value), 250 * u), box = std::max(vw, 96 * u);
            const float cx = right - 16 * u - box / 2;
            d->PushClipRect(ImVec2(cx - box / 2 - 2 * u, mid - 20 * u), ImVec2(cx + box / 2 + 2 * u, mid + 20 * u), true);
            text(body, 20, cx - vw / 2, mid - 12.5f * u, fade(blend(IM_COL32(222, 190, 134, 255), GOLD, f), a), r.value);
            d->PopClipRect();
            const ImU32 c = fade(blend(ASH, GOLD, f), a * (0.45f + 0.55f * f));
            chevron(right - 5 * u, mid, 1, c);
            chevron(right - 27 * u - box, mid, -1, c);
            if (hover && clicked) { r.change(mx < cx - box / 2 ? -1 : 1); build_rows(); clicked = false; }
            return;
        }
        case Kind::Slider: {
            const float num = 58 * u, x1 = right - num, x0 = x1 - 170 * u;
            const float k = (float)(std::clamp(r.now, r.low, r.high) - r.low) / std::max(1, r.high - r.low);
            const float at = x0 + (x1 - x0) * smooth(std::string("sl") + r.label, k, 22);
            d->AddRectFilled(ImVec2(x0, mid - 1.2f * u), ImVec2(x1, mid + 1.2f * u), fade(IM_COL32(150, 128, 100, 255), 0.55f * a), 2 * u);
            d->AddRectFilledMultiColor(ImVec2(x0, mid - 1.8f * u), ImVec2(at, mid + 1.8f * u), fade(IM_COL32(120, 12, 24, 255), a), fade(IM_COL32(236, 54, 46, 255), a),
                                       fade(IM_COL32(236, 54, 46, 255), a), fade(IM_COL32(120, 12, 24, 255), a));
            ruby(at, mid, (7 + 1.5f * f) * u, a);
            text(body, 20, right - width(body, 20, r.value), mid - 12.5f * u, fade(blend(IM_COL32(222, 190, 134, 255), GOLD, f), a), r.value);
            if (hover && clicked && mx > x0 - 12 * u && mx < x1 + 12 * u) drag = i;
            if (drag == i && held) {
                const float t = std::clamp((mx - x0) / (x1 - x0), 0.0f, 1.0f);
                const int v = std::clamp((int)std::lround((r.low + t * (r.high - r.low)) / r.step) * r.step, r.low, r.high);
                if (v != r.now) { r.change(v); build_rows(); }
            }
            return;
        }
        case Kind::Action: {
            std::string v = r.value;
            while (v.size() > 4 && width(body, 20, v) > 300 * u) v = v.substr(0, v.size() - 4) + "\xE2\x80\xA6";
            if (!v.empty()) text(body, 20, right - 16 * u - width(body, 20, v), mid - 12.5f * u, fade(blend(IM_COL32(222, 190, 134, 255), GOLD, f), a), v);
            chevron(right - 5 * u, mid, 1, fade(blend(ASH, GOLD, f), a * (0.45f + 0.55f * f)));
            break;
        }
        case Kind::Note:
            text(body, 20, right - width(body, 20, r.value), mid - 12.5f * u, fade(ASH, a), r.value);
            return;
        }
        if (hover && clicked) { clicked = false; r.change(0); build_rows(); }
    }

    // A button's name, as it looks on the controller or keyboard.
    float cap(float x, float y, const char* name, float a) {
        const float size = 15, w = width(body, size, name);
        const bool round = use_pad && std::strlen(name) == 1;
        const float box = round ? 22 * u : w + 14 * u;
        const ImU32 ink = !round ? ASH : name[0] == 'A' ? IM_COL32(126, 196, 92, 255) : IM_COL32(232, 88, 74, 255);
        d->AddRect(ImVec2(x, y), ImVec2(x + box, y + 22 * u), fade(ink, a * 0.8f), round ? 11 * u : 5 * u, 0, 1.3f * u);
        d->AddText(body, size * u, snap(x + (box - w) / 2, y + 1.5f * u), fade(ink, a), name);
        return box;
    }

    void draw_foot(float a) {
        const float y = p->logical_h - 46 * u;
        struct Hint { const char *key, *pad, *text; int what; };
        std::vector<Hint> hints;
        if (page == HOME) hints = {{"Enter", "A", focus == H_PLAY ? "Play" : focus == H_QUIT ? "Quit" : "Open", 0}};
        else if (page == BUTTONS) hints = {{"Esc", "B", catching >= 0 ? "" : "Back", 1}, {"Enter", "A", catching >= 0 ? "" : "Change", 0}};
        else if (page == UPDATES) hints = {{"Esc", "B", changing() ? "" : "Back", 1},
                                           {"Enter", "A", changing() || focus >= (int)rows.size() || rows[focus].kind == Kind::Note ? "" : "Choose", 0}};
        else hints = {{"Q", "LB", "", 3}, {"E", "RB", "Page", 4}, {"Esc", "B", "Back", 1},
                      {"Enter", "A", focus < (int)rows.size() && rows[focus].kind == Kind::Slider ? "" : "Change", 0}};
        float x = p->logical_w - 40 * u;
        for (int i = (int)hints.size() - 1; i >= 0; i--) {
            const Hint& t = hints[i];
            if (t.what <= 1 && !t.text[0]) continue;
            const char* const name = use_pad ? t.pad : t.key;
            const float tw = t.text[0] ? width(body, 18, t.text) + 7 * u : 0;
            const float kw = use_pad && std::strlen(name) == 1 ? 22 * u : width(body, 15, name) + 14 * u;
            x -= tw + kw;
            const bool hover = over(x - 6 * u, y - 6 * u, tw + kw + 12 * u, 34 * u);
            cap(x, y, name, a * (hover ? 1.0f : 0.85f));
            if (t.text[0]) text(body, 18, x + kw + 7 * u, y - 0.5f * u, fade(hover ? VELLUM : ASH, a), t.text);
            if (hover && clicked) {
                clicked = false;
                if (t.what == 0) accept();
                else if (t.what == 1) back();
                else turn_page(t.what == 3 ? -1 : 1);
                return;
            }
            x -= (t.text[0] || i == 0 ? 22 : 7) * u;
            if (i > 0 && !hints[i - 1].text[0]) x += 15 * u;
        }

        // What the game will start with.
        float sx = MARGIN * u;
        if (time < notice_until) {
            text(body, 19, sx, y - 1 * u, fade(GOLD, a), notice, std::max(200.0f, x - sx));
            return;
        }
        if (page != HOME) return;
        std::vector<std::pair<std::string, bool>> facts;
        const bool ok = disc_ok();
        facts.push_back({ok ? "Disc verified" : other_disc() ? "This is another version\xE2\x80\x99s disc"
                            : m->rom_present ? "This disc can\xE2\x80\x99t be used" : "No disc yet", ok});
        if (m->s.player_src[0] == 2) {
            bool here = false;
            for (int i = 0; i < pad_count; i++) here = here || !std::strcmp(pads[i].guid, m->s.player_gamepad_guid[0]);
            const std::string name = m->player_pad_name[0][0] ? m->player_pad_name[0] : "Controller";
            facts.push_back({here ? name : name + " is not connected", here});
        } else facts.push_back({"Keyboard", true});
        if (lit_goal[6]) {
            char s[64];
            std::snprintf(s, sizeof s, "%d of %d achievements", earned, hp1_achievement_count());
            facts.push_back({s, true});
        }
        for (const auto& f : facts) {
            const float w = width(body, 18, f.first);
            if (sx + w > x) break;
            ruby(sx + 4 * u, y + 11 * u, 3.6f * u, a * (f.second ? 0.9f : 0.25f));
            text(body, 18, sx + 15 * u, y - 0.5f * u, fade(f.second ? ASH : IM_COL32(240, 150, 110, 255), a), f.first);
            sx += w + 42 * u;
        }
    }

    int earned = 0;
    void count_achievements() {
        char line[128], id[64];
        long long when;
        if (FILE* f = std::fopen((folder() + "saves/achievements.cfg").c_str(), "r")) {
            while (std::fgets(line, sizeof line, f)) earned += std::sscanf(line, "%63[^=\n]=%lld", id, &when) == 2 && when > 0;
            std::fclose(f);
        }
    }

    // -- a frame -----------------------------------------------------------------------

    bool fonts() {
        const float want = std::clamp(std::min(p->logical_w / 1100.0f, p->logical_h / 800.0f), 0.55f, 4.0f);
        u = std::round(want * 32) / 32;
        const float px = u * (p->display_scale > 0 ? p->display_scale : 1);
        if (std::fabs(px - baked) < 1e-3f) return true;
        ImFontAtlas* atlas = ImGui::GetIO().Fonts;
        atlas->Clear();
        static const ImWchar ranges[] = {0x20, 0xFF, 0x2013, 0x2026, 0};
        auto add = [&](const char* file, float size) {
            ImFontConfig c;
            c.OversampleH = 2;
            c.PixelSnapH = false;
            const std::string path = asset(file);
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                return atlas->AddFontFromFileTTF(path.c_str(), size * px, &c, ranges);
            }
            return (ImFont*)nullptr;
        };
        const char* const fell = "IMFellDoublePica-Regular.ttf";
        title = add(fell, 82);
        title2 = add(fell, 37);
        head = add(fell, 46);
        menu = add(fell, 31);
        body = add("EBGaramond-Medium.ttf", 22);
        slant = add("EBGaramond-MediumItalic.ttf", 20);
        if (!title || !title2 || !head || !menu || !body || !slant || !atlas->Build()) return false;
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        ImGui_ImplOpenGL3_CreateFontsTexture();
        baked = px;
        return true;
    }

    void draw_hall() {
        Gl& gl = hall.gl;
        const float w = (float)p->logical_w, h = (float)p->logical_h, shape = w / h;
        // The picture is 2:1. Fill the window, and keep the Stone beside the text.
        shade = ease(shade, page == HOME ? 0.0f : 1.0f, dt, 7);
        float vw = 1, vh = 1, vx = 0, vy = 0;
        if (shape < 2) {
            vw = shape / 2;
            vx = std::clamp(hall.gem_x - vw * (shape < 1.5f ? 0.735f + 0.045f * shade : 0.69f), 0.0f, 1 - vw);
        } else {
            vh = 2 / shape;
            vy = std::clamp(hall.gem_y - vh * 0.52f, 0.0f, 1 - vh);
        }
        float burning = 0;
        for (int i = 0; i < CANDLES; i++) {
            // One after the other as the launcher opens.
            const float goal_ = lit_goal[i] && time > 0.9 + 0.11 * i ? 1.0f : 0.0f;
            lit[i] = ease(lit[i], goal_, dt, goal_ > lit[i] ? 5.0f : 9.0f);
            const bool chosen = page != HOME && focus < (int)rows.size() && rows[focus].candle == i;
            mark[i] = ease(mark[i], chosen ? 1.0f : 0.0f, dt, 8);
            burning += lit[i] / CANDLES;
        }
        const float t = (float)time, flicker = 1 + 0.035f * std::sin(t * 7.3f) + 0.025f * std::sin(t * 11.9f + 1);
        const float dawn = std::clamp(t / 1.1f, 0.0f, 1.0f), wake = std::clamp((t - 0.35f) / 1.2f, 0.0f, 1.0f);
        const float breath = 0.86f + 0.14f * std::sin(t * 1.15f), glow = wake * wake * (3 - 2 * wake) * breath;
        const float flare = std::min(this->flare, 1.0f);

        glViewport(0, 0, p->pixel_w, p->pixel_h);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        gl.UseProgram(hall.program);
        static const char* const names[3] = {"night", "stone", "candles"};
        for (int i = 0; i < 3; i++) {
            gl.ActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, hall.tex[i].id);
            gl.Uniform1i(hall.at(names[i]), i);
        }
        gl.ActiveTexture(GL_TEXTURE0);
        gl.Uniform4f(hall.at("view"), vx, vy, vw, vh);
        gl.Uniform1f(hall.at("time"), t);
        gl.Uniform3f(hall.at("light"), dawn * dawn, glow * (0.95f + 7.0f * flare * flare), (0.02f + 1.05f * burning * flicker) * dawn);
        float q[CANDLES][4];
        for (int i = 0; i < CANDLES; i++) {
            q[i][0] = hall.flame[i][0] * 2; q[i][1] = hall.flame[i][1]; q[i][2] = hall.flame[i][2]; q[i][3] = lit[i];
        }
        gl.Uniform4fv(hall.at("flame"), CANDLES, q[0]);
        gl.Uniform1fv(hall.at("mark"), CANDLES, mark);
        const float bob = 0.0042f * std::sin(t * 0.8f);
        gl.Uniform4f(hall.at("gem"), hall.gem_x * 2, hall.gem_y + bob - 0.012f - 0.05f * flare * flare, hall.gem_r, glow);
        gl.Uniform4fv(hall.at("facet"), 18, FACETS[0]);
        const float s1 = std::sin(t * 0.32f + 3 * flare * flare), c1 = std::cos(t * 0.32f + 3 * flare * flare);
        const float s2 = std::sin(0.16f + 0.05f * std::sin(t * 0.5f)), c2 = std::cos(0.16f + 0.05f * std::sin(t * 0.5f));
        const float turn[9] = {c1, 0, -s1, s1 * s2, c2, c1 * s2, s1 * c2, -s2, c1 * c2};
        gl.UniformMatrix3fv(hall.at("turn"), 1, GL_FALSE, turn);
        gl.Uniform1f(hall.at("flare"), flare);
        const float reach = (MARGIN + COLUMN) * u / w;
        gl.Uniform3f(hall.at("shade"), reach * (0.34f + 0.52f * shade), reach * (1.12f + 0.20f * shade), 0.60f + 0.33f * shade);
        gl.BindVertexArray(hall.vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.BindVertexArray(0);
    }
    float shade = 0;

    bool frame() {
        static Uint64 last = 0;
        const Uint64 now = SDL_GetTicksNS();
        dt = last ? std::min(0.05f, (now - last) / 1e9f) : 0.016f;
        last = now;
        time += dt;
        page_in += dt;

        launcher_platform_refresh_metrics(p);
        if (!fonts()) return false;
        pad_count = launcher_input_poll(pads, LNG_MAX_PADS, 0);
        launcher_binds_sync_psx_pad_sources(m, pads, pad_count);
        poll_picker();
        if (catching >= 0 && time > catch_until) catching = -1;
        follow_updates();
        if (starting < 0 && !changing()) pad_directions();
        if (back_click && starting < 0 && !changing()) back();
        start_game();
        if (page != HOME && starting < 0) {
            const std::string chosen = focus < (int)rows.size() ? rows[focus].label : "";
            build_rows();
            if (page == UPDATES)        // the update comes and goes above the others
                for (int i = 0; i < (int)rows.size(); i++) if (rows[i].label == chosen) focus = i;
            focus = std::clamp(focus, 0, std::max(0, (int)rows.size() - 1));
        }

        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2((float)p->logical_w, (float)p->logical_h);
        io.DisplayFramebufferScale = ImVec2((float)p->pixel_w / std::max(1, p->logical_w), (float)p->pixel_h / std::max(1, p->logical_h));
        io.DeltaTime = dt;
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        d = ImGui::GetBackgroundDrawList();
        const float gone = starting >= 0 ? std::clamp((float)(time - starting) / 0.35f, 0.0f, 1.0f) : 0;
        const float a = std::clamp(((float)time - 0.35f) / 0.7f, 0.0f, 1.0f) * (1 - gone);
        if (page == HOME) draw_home(a * in(0));
        else draw_page(a * in(0));
        draw_foot(a);
        ImGui::Render();

        draw_hall();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        launcher_debug_step(p, m);
        __real_launcher_platform_present(p);
        if (flare > 1.04f) m->action = LNG_ACTION_LAUNCH;
        return true;
    }

    bool open() {
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui_ImplOpenGL3_Init("#version 330");
        const bool ok = hall.load() && (launcher_platform_refresh_metrics(p), fonts());
        if (ok) read_features();
        return ok;
    }

    void close() {
        hall.free();
        baked = 0;
        ImGui_ImplOpenGL3_Shutdown();
        ImGui::DestroyContext();
    }
};

LngAction standard(LauncherPlatform* p, LauncherModel* m) {
    static const LauncherTheme theme = garnet_theme();
    return __real_launcher_backend_run(p, m, &theme);
}

}  // namespace

// The standard launcher presents each of its frames through here. When it
// leaves the page it was opened for, end it, so this launcher comes back.
void __wrap_launcher_platform_present(LauncherPlatform* p) {
    __real_launcher_platform_present(p);
    if (s_back != Back::FromButtons) return;
    // Esc and B leave too, unless they are being given to a button.
    static bool held = true, listened = true;
    const bool listens = s_model->capturing || s_model->hk_capturing;
    const bool now = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_ESCAPE] ||
                     (launcher_input_gamepad_button_mask(s_model->player_pad_id[0]) >> SDL_GAMEPAD_BUTTON_EAST & 1);
    const bool left = now && !held && !listens && !listened;
    held = now;
    listened = listens;
    if ((left || s_model->view != LNG_VIEW_CONTROLLER) && !p->should_quit && s_model->action == LNG_ACTION_NONE) {
        s_came_back = true;
        p->should_quit = true;
    }
}

static LngAction run(LauncherPlatform* p, LauncherModel* m) {
    const char* const classic = std::getenv("HP1_CLASSIC_LAUNCHER");
    if (m->setup_wizard_open || (classic && classic[0] == '1')) return standard(p, m);

    Launcher* l = new Launcher(p, m);
    if (!l->open()) {
        std::fprintf(stderr, "launcher: assets/hp1 is missing or can't be used here; opening the standard launcher\n");
        l->close();
        delete l;
        return standard(p, m);
    }
    launcher_debug_init();
    l->count_achievements();
    s_updates = new launcher_update::Updates(folder());
    LngAction result = LNG_ACTION_NONE;
    while (m->action == LNG_ACTION_NONE && !p->should_quit) {
        l->events();
        if (!p->should_quit && !l->frame()) break;
        if (l->leave == Launcher::Leave::No) continue;

        const bool buttons = l->leave == Launcher::Leave::Buttons;
        l->leave = Launcher::Leave::No;
        l->close();
        s_model = m;
        s_came_back = false;
        s_back = buttons ? Back::FromButtons : Back::No;
        if (buttons) launcher_model_open_config(m, 0);
        else launcher_model_set_view(m, LNG_VIEW_DASHBOARD);
        result = standard(p, m);
        s_back = Back::No;
        if (!s_came_back) { delete l; return result; }
        p->should_quit = false;
        m->action = LNG_ACTION_NONE;
        if (!l->open()) { delete l; return standard(p, m); }
        l->stick.clear();
        l->centred.clear();
        l->mods_changed = true;   // maybe, on its pages
        l->dpad_x = l->dpad_y = 0;
        l->page_in = 0;
    }
    if (m->action == LNG_ACTION_NONE) m->action = LNG_ACTION_QUIT;
    if (l->checker.joinable()) l->checker.join();
    if (m->action == LNG_ACTION_QUIT && l->mods_changed) {   // Play has done it already
        SDL_HideWindow(p->window);
        l->save_mods();
    }
    launcher_input_poll(l->pads, LNG_MAX_PADS, 0);
    if (m->action == LNG_ACTION_LAUNCH) launcher_binds_prepare_psx_launch(m, l->pads, l->pad_count);
    launcher_input_shutdown();
    l->close();
    if (l->picker.joinable()) l->picker.detach();   // its window is still open and writes into l
    else delete l;
    return m->action;
}

LngAction __wrap_launcher_backend_run(LauncherPlatform* p, LauncherModel* m, const LauncherTheme*) {
    if (m->in_session) return standard(p, m);
    SDL_SetWindowTitle(SDL_GL_GetCurrentWindow(), WINDOW_TITLE);
    const Uint64 opened = SDL_GetTicks();
    std::string argument;
    for (const char c : read_file("/proc/self/cmdline"))
        if (c) argument += c;
        else { s_arguments.push_back(argument); argument.clear(); }

    const LngAction result = run(p, m);
    if (s_updates && s_updates->restart()) {
        std::atexit(start_new_version);
        return result;
    }
    delete s_updates;       // and with it a question to the web that is still open
    s_updates = nullptr;
    if (result == LNG_ACTION_LAUNCH || SDL_GetTicks() - opened > 1500) version_works();
    return result;
}
