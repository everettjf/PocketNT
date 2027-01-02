#include "pull.hpp"

#include <dlfcn.h>

#include <cstdint>
#include <cstring>

// Nothing of Wayland is linked, as for SDL: what is needed of its library is found when this runs, and declared here.
struct wl_proxy;
struct wl_display;
struct wl_event_queue;
struct wl_interface { const char* name; };  // only the beginning

namespace pull {
namespace {

struct {
    wl_event_queue* (*create_queue)(wl_display*);
    void* (*create_wrapper)(void*);
    void (*wrapper_destroy)(void*);
    void (*set_queue)(wl_proxy*, wl_event_queue*);
    wl_proxy* (*marshal)(wl_proxy*, uint32_t opcode, const wl_interface*, uint32_t version, uint32_t flags, ...);
    int (*add_listener)(wl_proxy*, void (**)(void), void*);
    int (*roundtrip)(wl_display*, wl_event_queue*);
    int (*dispatch)(wl_display*, wl_event_queue*);
    int (*flush)(wl_display*);
    uint32_t (*version)(wl_proxy*);
    const wl_interface *registry, *seat, *pointer;
} g;

wl_display* g_display;
wl_event_queue* g_queue;  // its own: SDL has the other one
wl_proxy *g_registry, *g_seat, *g_pointer;
uint32_t g_serial;        // of the last press

using Any = void (*)(void);

void pressed(void*, wl_proxy*, uint32_t serial, uint32_t, uint32_t, uint32_t state) {
    if (state) g_serial = serial;
}
void entered(void*, wl_proxy*, uint32_t, void*, int32_t, int32_t) {}
void left(void*, wl_proxy*, uint32_t, void*) {}
void moved(void*, wl_proxy*, uint32_t, int32_t, int32_t) {}
void turned(void*, wl_proxy*, uint32_t, uint32_t, int32_t) {}
Any g_pointer_events[] = {reinterpret_cast<Any>(entered), reinterpret_cast<Any>(left), reinterpret_cast<Any>(moved), reinterpret_cast<Any>(pressed), reinterpret_cast<Any>(turned)};

void can(void*, wl_proxy* seat, uint32_t what) {
    if (!(what & 1) || g_pointer) return;  // wl_seat.get_pointer, which ends the connection where there is none
    g_pointer = g.marshal(seat, 0, g.pointer, g.version(seat), 0, nullptr);
    if (g_pointer) g.add_listener(g_pointer, g_pointer_events, nullptr);
}
Any g_seat_events[] = {reinterpret_cast<Any>(can)};

void there_is(void*, wl_proxy* registry, uint32_t name, const char* interface, uint32_t) {
    if (g_seat || std::strcmp(interface, "wl_seat") != 0) return;
    g_seat = g.marshal(registry, 0, g.seat, 1, 0, name, g.seat->name, 1u, nullptr);  // wl_registry.bind
    if (g_seat) g.add_listener(g_seat, g_seat_events, nullptr);
}
void gone(void*, wl_proxy*, uint32_t) {}
Any g_registry_events[] = {reinterpret_cast<Any>(there_is), reinterpret_cast<Any>(gone)};

template <class T> bool find(void* lib, const char* name, T& to) { return (to = reinterpret_cast<T>(dlsym(lib, name))) != nullptr; }

}  // namespace

void start() {
    auto* display = static_cast<wl_display*>(SDL_GetPointerProperty(SDL_GetGlobalProperties(), SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, nullptr));
    void* lib = display ? dlopen("libwayland-client.so.0", RTLD_NOW) : nullptr;
    if (!lib || !find(lib, "wl_display_create_queue", g.create_queue) || !find(lib, "wl_proxy_create_wrapper", g.create_wrapper) ||
        !find(lib, "wl_proxy_wrapper_destroy", g.wrapper_destroy) || !find(lib, "wl_proxy_set_queue", g.set_queue) || !find(lib, "wl_proxy_marshal_flags", g.marshal) ||
        !find(lib, "wl_proxy_add_listener", g.add_listener) || !find(lib, "wl_display_roundtrip_queue", g.roundtrip) ||
        !find(lib, "wl_display_dispatch_queue_pending", g.dispatch) || !find(lib, "wl_display_flush", g.flush) || !find(lib, "wl_proxy_get_version", g.version) ||
        !find(lib, "wl_registry_interface", g.registry) || !find(lib, "wl_seat_interface", g.seat) || !find(lib, "wl_pointer_interface", g.pointer)) return;
    g_queue = g.create_queue(display);
    auto* mine = static_cast<wl_proxy*>(g.create_wrapper(display));
    if (!g_queue || !mine) return;
    g.set_queue(mine, g_queue);
    g_registry = g.marshal(mine, 1, g.registry, 1, 0, nullptr);  // wl_display.get_registry
    g.wrapper_destroy(mine);
    if (!g_registry) return;
    g.add_listener(g_registry, g_registry_events, nullptr);
    g_display = display;
    for (int i = 0; i < 3; ++i) g.roundtrip(display, g_queue);
}

bool begin(SDL_Window* window, int hit) {
    auto* top = static_cast<wl_proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER, nullptr));
    if (!g_display || !top) return false;
    g.dispatch(g_display, g_queue);
    if (!g_seat || !g_serial) return true;
    static constexpr uint32_t kEdges[] = {4, 8, 1, 5, 9, 2, 6, 10};  // xdg_toplevel's for HTLEFT to HTBOTTOMRIGHT
    if (hit == 2) g.marshal(top, 5, nullptr, g.version(top), 0, g_seat, g_serial);
    else if (hit >= 10 && hit <= 17) g.marshal(top, 6, nullptr, g.version(top), 0, g_seat, g_serial, kEdges[hit - 10]);
    g.flush(g_display);
    g_serial = 0;  // it is used up
    return true;
}

}  // namespace pull
