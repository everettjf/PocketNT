// Each window of Windows in one of this desktop's own (--windows). What is said about it is in kernel/src/win32k/apart.cpp.
#pragma once
#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <vector>

#include "session.hpp"

class Apart {
public:
    explicit Apart(bool test);
    ~Apart();

    void begin(const Session& session);      // Windows starts, and this is its display
    void clear();                            // it has ended, with all that it showed
    bool says(const std::string& line);      // the session: whether that was about a window
    bool take(const SDL_Event& e);           // whether nobody else is to have it
    void tick();                             // what is due by now
    void draw();
    void release();                          // no button is down any more
    void caret(int x, int y, int w, int h);  // on Windows' screen
    void mark(const std::string& s);         // text of an input method that is not final yet
    void hold(bool now);                     // a game has the mouse to itself
    void raise_next() { raise_until = SDL_GetTicks() + 3000; }  // the user has asked for a window to come: what comes to the front there does here
    void raise_any();
    bool empty() const { return wins.empty(); }
    SDL_Window* front() const;               // the one with the keyboard, or null
    static std::string screen(int dpi);      // the line that says how large Windows' screen is to be
    bool test_line(const std::string& verb, const std::string& rest);

private:
    struct Win;
    Win* of(Uint64 hwnd) const;
    Win* of_window(SDL_WindowID id) const;
    void send(const std::string& line) const { if (to) to->send(line); }
    void told(Uint64 hwnd, Uint64 owner, const int (&at)[4], int flags, const std::string& title);
    void make(Win& w);
    void fit(Win& w);
    void state(Win& w, int before);
    void show(Win& w);
    void gone(Uint64 hwnd);
    void mouse(Win& w, float x, float y, double dx = 0, double dy = 0);
    void pull(Win& w, int hit);
    void pulled(bool end);
    void draw(Win& w);

    const Session* to = nullptr;
    std::vector<std::unique_ptr<Win>> wins;
    bool test = false, held = false;
    int buttons = 0;
    double moved[2] = {};
    Uint64 focus = 0, left_at = 0, raise_until = 0;
    SDL_Rect caret_at{};
    std::string marked;
    struct { Uint64 hwnd = 0; int hit = 0; float x = 0, y = 0; SDL_Rect from{}; } pulling;  // where nobody else does it: on X11
};
