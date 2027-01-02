#include "apart.hpp"

#include <algorithm>
#include <cmath>

#include "pull.hpp"
#include "text.hpp"

namespace {
enum Flag { kPopup = 1, kSizes = 2, kMinimized = 4, kMaximized = 8, kFull = 16, kTip = 32 };
constexpr Uint64 kSettle = 700;  // ms: so long after the user has sized a window, what Windows says of its size may be from before

// Pixels for a unit of the computer's coordinates.
double density(SDL_Window* w) {
    double d = w ? static_cast<double>(SDL_GetWindowPixelDensity(w)) : 1;
    if (!w || SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN) {  // not known yet: as on the screen where it is going to be
        const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(w ? SDL_GetDisplayForWindow(w) : SDL_GetPrimaryDisplay());
        if (m) d = static_cast<double>(m->pixel_density);
    }
    return d > 0 ? d : 1;
}
int units(int pixels, double by) { return std::max(1, static_cast<int>(std::lround(pixels / by))); }
}  // namespace

struct Apart::Win {
    Uint64 hwnd = 0, owner = 0;
    int x = 0, y = 0, w = 0, h = 0, flags = 0;  // as Windows has it, in its pixels
    std::string title;
    SDL_Window* window = nullptr;
    SDL_Renderer* to = nullptr;
    SDL_Texture* texture = nullptr;
    Picture picture;
    Session session;
    bool drawn = false, shown = false, dirty = false;
    int set_w = 0, set_h = 0;              // the size it was given here
    Uint64 size_at = 0, settled = 0;       // when Windows is to be told of another one, and when that is done

    ~Win() {
        session.end();
        if (texture) SDL_DestroyTexture(texture);
        if (to) SDL_DestroyRenderer(to);
        if (window) SDL_DestroyWindow(window);
        if (picture.memory) munmap(picture.memory, picture.size);
    }
    bool popup() const { return flags & kPopup; }
};

Apart::Apart(bool test) : test(test) {}
Apart::~Apart() { clear(); }

Apart::Win* Apart::of(Uint64 hwnd) const {
    for (auto& w : wins) if (w->hwnd == hwnd) return w.get();
    return nullptr;
}
Apart::Win* Apart::of_window(SDL_WindowID id) const {
    for (auto& w : wins) if (w->window && SDL_GetWindowID(w->window) == id) return w.get();
    return nullptr;
}
SDL_Window* Apart::front() const {
    const Win* w = of(focus);
    return w ? w->window : nullptr;
}

void Apart::begin(const Session& session) {
    clear();
    to = &session;
    send("A on");
}
void Apart::clear() {
    for (bool popups : {true, false}) std::erase_if(wins, [&](auto& w) { return !popups || w->popup(); });
    to = nullptr, focus = 0, buttons = 0, left_at = 0, pulling = {}, marked.clear();
}

std::string Apart::screen(int dpi) {
    const SDL_DisplayID d = SDL_GetPrimaryDisplay();
    SDL_Rect r{0, 0, 1280, 800};
    SDL_GetDisplayBounds(d, &r);
    const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(d);
    const float by = m && m->pixel_density > 0 ? m->pixel_density : 1;
    const auto side = [&](int v) { return std::to_string(std::clamp(static_cast<int>(static_cast<float>(v) * by + 0.5f), 640, 3840)); };
    return "z " + side(r.w) + " " + side(r.h) + " " + std::to_string(dpi);
}

// ---- what Windows says ----

bool Apart::says(const std::string& s) {
    unsigned long long hwnd = 0, owner = 0;
    int at[4], flags = 0;
    if (s.starts_with("W ")) {
        const size_t tab = s.find('\t');
        if (std::sscanf(s.c_str(), "W %llu %llu %d %d %d %d %d", &hwnd, &owner, &at[0], &at[1], &at[2], &at[3], &flags) == 7)
            told(hwnd, owner, at, flags, tab == s.npos ? "" : s.substr(tab + 1));
    } else if (std::sscanf(s.c_str(), "V %llu", &hwnd) == 1) gone(hwnd);
    else if (std::sscanf(s.c_str(), "G %llu %d", &hwnd, &flags) == 2) {
        if (Win* w = of(hwnd)) pull(*w, flags);
    } else if (std::sscanf(s.c_str(), "w %llu", &hwnd) == 1) {
        if (Win* w = of(hwnd); w && w->shown && hwnd != focus && (focus || SDL_GetTicks() < raise_until)) SDL_RaiseWindow(w->window);
    } else return false;
    return true;
}

void Apart::told(Uint64 hwnd, Uint64 owner, const int (&at)[4], int flags, const std::string& title) {
    Win* w = of(hwnd);
    // A tip that becomes a window, or goes to another one, is made anew.
    if (w && (w->popup() != bool(flags & kPopup) || (w->popup() && w->owner != owner))) gone(hwnd), w = nullptr;
    const bool fresh = !w;
    if (fresh) {
        if (!of(owner)) owner = 0;
        wins.push_back(std::make_unique<Win>());
        w = wins.back().get();
        w->hwnd = hwnd, w->title = title;
    }
    const int before = w->flags;
    w->owner = owner, w->flags = flags;
    if (!(flags & kMinimized)) w->x = at[0], w->y = at[1], w->w = at[2], w->h = at[3];
    if (fresh) {
        if (!(flags & kMinimized)) make(*w);
        return;
    }
    if (!w->window) {  // it was minimized from the start
        if (!(flags & kMinimized)) make(*w);
        return;
    }
    if (w->title != title) w->title = title, SDL_SetWindowTitle(w->window, title.c_str());
    state(*w, before);
    if (!(flags & kMinimized)) fit(*w);
    // What belongs to it has its place by this one's.
    for (auto& k : wins) if (k->popup() && k->owner == hwnd && k->window) fit(*k);
}

// Near an edge the computer sizes the window: the margins that Windows has for that are beside what is seen.
static SDL_HitTestResult SDLCALL edge(SDL_Window* window, const SDL_Point* p, void*) {
    const SDL_WindowFlags f = SDL_GetWindowFlags(window);
    if (!(f & SDL_WINDOW_RESIZABLE) || f & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) return SDL_HITTEST_NORMAL;
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    constexpr int near = 4, corner = 14;
    const bool left = p->x < near, right = p->x >= w - near, top = p->y < near, bottom = p->y >= h - near;
    if (!left && !right && !top && !bottom) return SDL_HITTEST_NORMAL;
    const bool l = p->x < corner, r = p->x >= w - corner, t = p->y < corner, b = p->y >= h - corner;
    if (t && l) return SDL_HITTEST_RESIZE_TOPLEFT;
    if (t && r) return SDL_HITTEST_RESIZE_TOPRIGHT;
    if (b && l) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    if (b && r) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    return left ? SDL_HITTEST_RESIZE_LEFT : right ? SDL_HITTEST_RESIZE_RIGHT : top ? SDL_HITTEST_RESIZE_TOP : SDL_HITTEST_RESIZE_BOTTOM;
}

void Apart::make(Win& w) {
    Win* o = of(w.owner);
    if (w.popup() && !(o && o->window)) return;  // once that is there: see show
    const SDL_WindowFlags both = SDL_WINDOW_HIDDEN | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_BORDERLESS;
    if (w.popup()) {
        const double by = density(o->window);
        w.set_w = units(w.w, by), w.set_h = units(w.h, by);
        w.window = SDL_CreatePopupWindow(o->window, static_cast<int>(std::lround((w.x - o->x) / by)), static_cast<int>(std::lround((w.y - o->y) / by)), w.set_w, w.set_h,
                                         both | SDL_WINDOW_NOT_FOCUSABLE | (w.flags & kTip ? SDL_WINDOW_TOOLTIP : SDL_WINDOW_POPUP_MENU));
    } else {
        // In its size from the start: without a GPU, SDL goes on drawing for the first one.
        const double by = density(nullptr);
        w.set_w = units(w.w, by), w.set_h = units(w.h, by);
        w.window = SDL_CreateWindow(w.title.c_str(), w.set_w, w.set_h, both | (w.flags & kSizes ? SDL_WINDOW_RESIZABLE : 0));
        if (w.window) {
            SDL_SetWindowPosition(w.window, static_cast<int>(w.x / by), static_cast<int>(w.y / by));  // Wayland has places of its own
            if (o && o->window) SDL_SetWindowParent(w.window, o->window);
            SDL_SetWindowHitTest(w.window, edge, nullptr);
        }
    }
    w.to = w.window ? SDL_CreateRenderer(w.window, nullptr) : nullptr;
    if (!w.to || !to || !w.session.join(*to)) {
        std::fprintf(stderr, "pocketnt-desktop: no window for '%s': %s\n", w.title.c_str(), SDL_GetError());
        return;
    }
    SDL_SetRenderVSync(w.to, 0);  // one that is out of sight would hold up the others
    w.session.send("A show " + std::to_string(w.hwnd));
    w.session.send("g");
    if (!w.popup()) w.session.send("o " + std::to_string(w.hwnd));
}

// Gives it the size that Windows says, and a menu its place.
void Apart::fit(Win& w) {
    const Win* o = w.popup() ? of(w.owner) : nullptr;
    const double by = density(o ? o->window : w.window);
    if (o) SDL_SetWindowPosition(w.window, static_cast<int>(std::lround((w.x - o->x) / by)), static_cast<int>(std::lround((w.y - o->y) / by)));
    if (w.size_at || SDL_GetTicks() < w.settled || w.flags & (kMaximized | kFull)) return;
    const int cw = units(w.w, by), ch = units(w.h, by);
    int ww = 0, wh = 0;
    SDL_GetWindowSize(w.window, &ww, &wh);
    if (ww == cw && wh == ch) return;
    w.set_w = cw, w.set_h = ch;
    SDL_SetWindowSize(w.window, cw, ch);
    w.dirty = true;
}

void Apart::state(Win& w, int before) {
    if (w.popup()) return;
    const int changed = w.flags ^ before;
    const SDL_WindowFlags is = SDL_GetWindowFlags(w.window);
    if (changed & kSizes) SDL_SetWindowResizable(w.window, w.flags & kSizes);
    if (changed & kFull) SDL_SetWindowFullscreen(w.window, w.flags & kFull);
    if (changed & kMinimized) w.flags & kMinimized ? SDL_MinimizeWindow(w.window) : is & SDL_WINDOW_MINIMIZED ? SDL_RestoreWindow(w.window) : true;
    if (w.flags & kMinimized) return;
    if (changed & kMaximized && bool(w.flags & kMaximized) != bool(is & SDL_WINDOW_MAXIMIZED)) w.flags & kMaximized ? SDL_MaximizeWindow(w.window) : SDL_RestoreWindow(w.window);
}

void Apart::show(Win& w) {
    w.shown = true;
    draw(w);
    SDL_ShowWindow(w.window);
    if (!w.popup()) {
        if (w.flags & kMaximized) SDL_MaximizeWindow(w.window);
        if (w.flags & kFull) SDL_SetWindowFullscreen(w.window, true);
        fit(w);  // the density may be another one than was thought
    }
    w.dirty = true;
    if (test) std::printf("window shown %s\n", w.title.c_str()), std::fflush(stdout);
    for (size_t i = 0; i < wins.size(); ++i) {
        Win& k = *wins[i];
        if (!k.popup() || k.owner != w.hwnd) continue;
        if (!k.window) make(k);
        else if (k.drawn && !k.shown) show(k);
    }
}

void Apart::gone(Uint64 hwnd) {
    if (test && of(hwnd)) std::printf("window gone %s\n", of(hwnd)->title.c_str()), std::fflush(stdout);
    // SDL ends a window's menus with it, and here each ends what is its own.
    std::erase_if(wins, [&](auto& w) { return w->popup() && w->owner == hwnd; });
    for (auto& w : wins)
        if (w->owner == hwnd && w->window) SDL_SetWindowParent(w->window, nullptr), w->owner = 0;
    std::erase_if(wins, [&](auto& w) { return w->hwnd == hwnd; });
    if (focus == hwnd) focus = 0;
    if (pulling.hwnd == hwnd) pulling = {};
}

// ---- what the user does ----

void Apart::mouse(Win& w, float x, float y, double dx, double dy) {
    const double by = density(w.window);
    std::string s = "A mouse " + std::to_string(w.hwnd) + " " + std::to_string(static_cast<int>(std::floor(static_cast<double>(x) * by))) + " " +
                    std::to_string(static_cast<int>(std::floor(static_cast<double>(y) * by))) + " " + std::to_string(buttons);
    if (held) {
        moved[0] += dx * by, moved[1] += dy * by;
        const int ix = static_cast<int>(moved[0]), iy = static_cast<int>(moved[1]);
        moved[0] -= ix, moved[1] -= iy;
        s += " " + std::to_string(ix) + " " + std::to_string(iy);
    }
    send(s);
}

void Apart::release() {
    if (!buttons) return;
    buttons = 0;
    Win* w = of_window(SDL_GetWindowID(SDL_GetMouseFocus()));
    if (!w) w = of(focus);
    if (!w && !wins.empty()) w = wins.front().get();
    float x = 0, y = 0;
    SDL_GetMouseState(&x, &y);
    if (w && w->window) mouse(*w, x, y);
}

void Apart::hold(bool now) {
    if (now == held || (now && !front())) return;
    held = now, moved[0] = moved[1] = 0;
    for (auto& w : wins) if (w->window && !w->popup()) SDL_SetWindowRelativeMouseMode(w->window, now && w->hwnd == focus);
}

void Apart::pull(Win& w, int hit) {
    if (!w.window || w.popup() || !(buttons & 1)) return;
    if (test) std::printf("pull %d\n", hit), std::fflush(stdout);
    if (pull::begin(w.window, hit)) return release();
    pulling.hwnd = w.hwnd, pulling.hit = hit;
    SDL_GetGlobalMouseState(&pulling.x, &pulling.y);
    SDL_GetWindowPosition(w.window, &pulling.from.x, &pulling.from.y), SDL_GetWindowSize(w.window, &pulling.from.w, &pulling.from.h);
    SDL_CaptureMouse(true);
}

void Apart::pulled(bool end) {
    Win* w = of(pulling.hwnd);
    if (!w) return;
    float x = 0, y = 0;
    SDL_GetGlobalMouseState(&x, &y);
    const int dx = static_cast<int>(x - pulling.x), dy = static_cast<int>(y - pulling.y), hit = pulling.hit;
    SDL_Rect r = pulling.from;
    if (hit == 2) SDL_SetWindowPosition(w->window, r.x + dx, r.y + dy);
    else {
        const bool left = hit == 10 || hit == 13 || hit == 16, right = hit == 11 || hit == 14 || hit == 17, top = hit >= 12 && hit <= 14, bottom = hit >= 15 && hit <= 17;
        if (left) r.x += dx, r.w -= dx;
        if (right) r.w += dx;
        if (top) r.y += dy, r.h -= dy;
        if (bottom) r.h += dy;
        r.w = std::max(r.w, 120), r.h = std::max(r.h, 40);
        SDL_SetWindowPosition(w->window, r.x, r.y), SDL_SetWindowSize(w->window, r.w, r.h);
    }
    if (end) pulling = {}, SDL_CaptureMouse(false), release();
}

bool Apart::take(const SDL_Event& e) {
    if (e.type == g_event) {
        Win* w = nullptr;
        for (auto& k : wins) if (static_cast<Uint32>(k->session.number) == e.user.windowID) w = k.get();
        if (!w) return false;  // the desktop's, or of one that is gone: that is thrown away there
        if (e.user.code == kFrame) {
            const std::unique_ptr<Picture> p(static_cast<Picture*>(e.user.data1));
            if (w->picture.memory) munmap(w->picture.memory, w->picture.size);
            w->picture = *p;
            if (w->texture) SDL_DestroyTexture(w->texture);
            w->texture = SDL_CreateTexture(w->to, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, p->w, p->h);
            SDL_SetTextureBlendMode(w->texture, SDL_BLENDMODE_NONE);  // the computer blends it
            SDL_SetTextureScaleMode(w->texture, SDL_SCALEMODE_LINEAR);
            w->drawn = false;  // it is empty until the first d
        } else if (e.user.code == kLine) {
            const std::unique_ptr<std::string> s(static_cast<std::string*>(e.user.data1));
            SDL_Rect r;
            int size = 0, n = 0;
            if (std::sscanf(s->c_str(), "d %d %d %d %d", &r.x, &r.y, &r.w, &r.h) == 4) {
                const SDL_Rect all{0, 0, w->picture.w, w->picture.h};
                if (w->texture && SDL_GetRectIntersection(&r, &all, &r))
                    SDL_UpdateTexture(w->texture, &r, w->picture.memory + w->picture.start + r.y * w->picture.stride + r.x * 4, w->picture.stride);
                w->session.send("g");
                w->drawn = w->dirty = true;
                if (const Win* o = of(w->owner); !w->shown && (!w->popup() || (o && o->shown))) show(*w);
            } else if (std::sscanf(s->c_str(), "o %*u %d %n", &size, &n) == 1 && size > 0 && size <= 256 && n && s->size() >= static_cast<size_t>(n) + static_cast<size_t>(size * size) * 8) {
                std::vector<Uint32> px(static_cast<size_t>(size * size));
                for (size_t i = 0; i < px.size(); ++i) px[i] = static_cast<Uint32>(std::strtoul(s->substr(static_cast<size_t>(n) + i * 8, 8).c_str(), nullptr, 16));
                if (SDL_Surface* icon = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_ARGB8888, px.data(), size * 4)) SDL_SetWindowIcon(w->window, icon), SDL_DestroySurface(icon);
            }
        }
        return true;
    }
    if (e.type >= SDL_EVENT_MOUSE_MOTION && e.type <= SDL_EVENT_MOUSE_BUTTON_UP) {
        Win* w = of_window(e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.windowID : e.button.windowID);
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            if (pulling.hwnd) pulled(false);
            else if (w) mouse(*w, e.motion.x, e.motion.y, static_cast<double>(e.motion.xrel), static_cast<double>(e.motion.yrel));
            return true;
        }
        const int b = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 : e.button.button == SDL_BUTTON_MIDDLE ? 4
            : e.button.button == SDL_BUTTON_X1 ? 8 : e.button.button == SDL_BUTTON_X2 ? 16 : 0;
        if (pulling.hwnd && b == 1 && !e.button.down) return pulled(true), true;
        const int now = e.button.down ? buttons | b : buttons & ~b;
        if (!w || now == buttons) return true;
        mouse(*w, e.button.x, e.button.y);  // where it is, before the press: a menu may have opened under it
        buttons = now;
        mouse(*w, e.button.x, e.button.y);
        return true;
    }
    if (e.type < SDL_EVENT_WINDOW_FIRST || e.type > SDL_EVENT_WINDOW_LAST) return false;
    Win* w = of_window(e.window.windowID);
    if (!w) return true;  // the one for the desktop, which is hidden
    const std::string id = std::to_string(w->hwnd);
    switch (e.type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: send("x " + id); break;
        case SDL_EVENT_WINDOW_EXPOSED: w->dirty = true; break;
        case SDL_EVENT_WINDOW_MAXIMIZED: case SDL_EVENT_WINDOW_RESTORED: {
            const bool max = SDL_GetWindowFlags(w->window) & SDL_WINDOW_MAXIMIZED;
            if (!w->popup() && !(w->flags & kMinimized) && max != bool(w->flags & kMaximized)) send("A max " + id + (max ? " 1" : " 0"));
            break;
        }
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: case SDL_EVENT_WINDOW_RESIZED: {
            w->dirty = true;
            int ww = 0, wh = 0;
            SDL_GetWindowSize(w->window, &ww, &wh);
            if (w->popup() || !w->shown || (ww == w->set_w && wh == w->set_h) || w->size_at) break;
            w->size_at = SDL_GetTicks() + 50;
            break;
        }
        case SDL_EVENT_WINDOW_MOVED:
            if (!w->popup() && w->shown && !SDL_strcmp(SDL_GetCurrentVideoDriver(), "x11") && !(w->flags & (kMinimized | kMaximized | kFull))) {
                const double by = density(w->window);
                const int x = static_cast<int>(std::lround(e.window.data1 * by)), y = static_cast<int>(std::lround(e.window.data2 * by));
                if (x != w->x || y != w->y) send("A move " + id + " " + std::to_string(x) + " " + std::to_string(y));
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            if (w->popup()) break;
            focus = w->hwnd, left_at = 0;
            SDL_StartTextInput(w->window);
            send("A focus " + id);
            return false;  // the clipboard is looked at, too
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (focus != w->hwnd) break;
            left_at = SDL_GetTicks() + 200;  // unless another one gets it
            if (held) hold(false);
            return false;
        default: break;
    }
    return true;
}

void Apart::tick() {
    const Uint64 now = SDL_GetTicks();
    if (left_at && now >= left_at) left_at = 0, focus = 0, send("A blur");
    for (auto& w : wins) {
        if (!w->window) continue;
        if (w->size_at && now >= w->size_at) {
            w->size_at = 0, w->settled = now + kSettle;
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(w->window, &pw, &ph), SDL_GetWindowSize(w->window, &w->set_w, &w->set_h);
            send("A size " + std::to_string(w->hwnd) + " " + std::to_string(pw) + " " + std::to_string(ph));
        } else if (w->settled && now >= w->settled && !w->size_at) {
            w->settled = 0;  // a program may have taken another size than the user gave
            if (!(w->flags & kMinimized)) fit(*w);
        }
    }
}

void Apart::raise_any() {
    for (auto& w : wins)
        if (w->window && w->shown && !w->popup()) return void(SDL_RaiseWindow(w->window));
}

void Apart::caret(int x, int y, int w, int h) {
    caret_at = {x, y, w, h};
    Win* f = of(focus);
    if (!f || !f->window) return;
    const double by = density(f->window);
    const SDL_Rect r{static_cast<int>((x - f->x) / by), static_cast<int>((y - f->y) / by), units(w, by), units(h, by)};
    SDL_SetTextInputArea(f->window, &r, 0);
    f->dirty |= !marked.empty();
}
void Apart::mark(const std::string& s) {
    if (marked == s) return;
    marked = s;
    if (Win* f = of(focus)) f->dirty = true;
}

// ---- drawing ----

void Apart::draw() {
    for (auto& w : wins) if (w->dirty && w->shown && w->drawn) draw(*w);
}

void Apart::draw(Win& w) {
    w.dirty = false;
    SDL_SetRenderDrawBlendMode(w.to, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(w.to, 0, 0, 0, 0), SDL_RenderClear(w.to);
    if (w.texture) {
        // Not stretched while Windows does not have the new size yet; only what a fraction of a pixel makes of it.
        int pw = 0, ph = 0;
        SDL_GetRenderOutputSize(w.to, &pw, &ph);
        const auto side = [](int has, int is) { return static_cast<float>(std::abs(has - is) <= 2 ? is : has); };
        const SDL_FRect r{0, 0, side(w.picture.w, pw), side(w.picture.h, ph)};
        SDL_RenderTexture(w.to, w.texture, nullptr, &r);
    }
    if (!marked.empty() && w.hwnd == focus) {
        const float k = std::max(1.0f, SDL_GetWindowDisplayScale(w.window)), size = std::clamp(static_cast<float>(caret_at.h) * 0.85f, 14 * k, 48 * k);
        const float wide = text::draw(nullptr, 0, 0, size, {}, marked);
        const SDL_FRect r{std::max(0.0f, std::min(static_cast<float>(caret_at.x - w.x), static_cast<float>(w.w) - wide)), std::min(static_cast<float>(caret_at.y - w.y), static_cast<float>(w.h) - size), wide + 2 * k, size * 1.25f};
        SDL_SetRenderDrawColor(w.to, 255, 255, 255, 255), SDL_RenderFillRect(w.to, &r);
        text::draw(w.to, r.x, r.y, size, {20, 20, 20, 255}, marked);
        const SDL_FRect under{r.x, r.y + r.h - 2 * k, r.w, k};
        SDL_SetRenderDrawColor(w.to, 20, 20, 20, 255), SDL_RenderFillRect(w.to, &under);
    }
    SDL_RenderPresent(w.to);
}

// ---- tests (scripts/test_linux_app.sh) ----

// at TITLE|verb ...: what the user would do to the window whose title has that in it; "menu" is one without a title.
bool Apart::test_line(const std::string& verb, const std::string& rest) {
    if (verb != "at") return false;
    const size_t bar = rest.find('|');
    const std::string name = rest.substr(0, bar), what = bar == rest.npos ? "" : rest.substr(bar + 1);
    Win* w = nullptr;
    for (auto& k : wins)
        if (k->shown && (name == "menu" ? k->popup() && !(k->flags & kTip) : !k->popup() && k->title.find(name) != std::string::npos)) w = k.get();
    if (!w) return std::printf("at: no %s\n", name.c_str()), true;
    int a = 0, b = 0;
    char file[1024];
    if (std::sscanf(what.c_str(), "save %1023s", file) == 1) {
        SDL_Surface* s = w->picture.memory ? SDL_CreateSurfaceFrom(w->picture.w, w->picture.h, SDL_PIXELFORMAT_ARGB8888, w->picture.memory + w->picture.start, w->picture.stride) : nullptr;
        std::printf("at save %s %d %d\n", s && SDL_SavePNG(s, file) ? "ok" : "failed", w->picture.w, w->picture.h);
        SDL_DestroySurface(s);
    } else if (what == "frame") {  // a line all around, in one colour, and nothing in the corners
        const auto at = [&](int x, int y) { return reinterpret_cast<const Uint32*>(w->picture.memory + w->picture.start + y * w->picture.stride)[x]; };
        const int r = w->picture.w - 1, l = w->picture.h - 1;
        const Uint32 line = w->picture.memory ? at(r / 2, 0) : 0;
        const bool around = line >> 24 == 255 && at(0, l / 2) == line && at(r, l / 2) == line && at(r / 2, l) == line;
        std::printf("at frame %s %08x\n", around && !(at(0, 0) >> 24) && !(at(r, 0) >> 24) && !(at(0, l) >> 24) && !(at(r, l) >> 24) ? "ok" : "failed", line);
    } else if (what == "seen") {  // whether the window shows that, pixel for pixel
        draw(*w), draw(*w);
        SDL_Surface *s = SDL_RenderReadPixels(w->to, nullptr), *v = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888) : nullptr;
        int other = -1;
        if (v && v->w == w->picture.w && v->h == w->picture.h) {
            other = 0;
            for (int y = 0; y < v->h; ++y)
                for (int x = 0; x < v->w; ++x)
                    other += (reinterpret_cast<Uint32*>(static_cast<Uint8*>(v->pixels) + y * v->pitch)[x] ^ reinterpret_cast<Uint32*>(w->picture.memory + w->picture.start + y * w->picture.stride)[x]) << 8 != 0;
        }
        std::printf("at seen %s %d %d, %d others\n", other >= 0 && other < 100 ? "ok" : "failed", v ? v->w : 0, v ? v->h : 0, other);  // the caret may blink
        SDL_DestroySurface(s), SDL_DestroySurface(v);
    } else if (std::sscanf(what.c_str(), "size %d %d", &a, &b) == 2) SDL_SetWindowSize(w->window, a, b);
    else if (std::sscanf(what.c_str(), "click %d %d", &a, &b) == 2 || std::sscanf(what.c_str(), "press %d %d", &a, &b) == 2) {
        if (!w->popup()) focus = w->hwnd, send("A focus " + std::to_string(w->hwnd));
        const double by = density(w->window);
        const float x = static_cast<float>(a / by), y = static_cast<float>(b / by);
        mouse(*w, x, y), buttons = 1, mouse(*w, x, y);
        if (what[0] == 'c') buttons = 0, mouse(*w, x, y);
    } else if (what == "release") buttons = 0, mouse(*w, 0, 0);
    else if (what == "close") send("x " + std::to_string(w->hwnd));
    else if (what == "focus") focus = w->hwnd, send("A focus " + std::to_string(w->hwnd));
    else if (what == "blur") focus = 0, send("A blur");
    else std::printf("at: ? %s\n", what.c_str());
    return true;
}
