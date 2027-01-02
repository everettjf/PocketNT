// A child window is not linked into its parent's child list until after WM_NCCREATE.
#include <windows.h>
#include <cstdio>

struct ProbeState {
    const char* label = nullptr;
    HWND parent = nullptr;
    HWND child1 = nullptr;
    bool saw_nccreate = false;
    bool nccreate_ok = false;
    bool saw_create = false;
    bool create_ok = false;
};

struct EnumCapture {
    HWND self = nullptr;
    int count = 0;
    HWND list[8]{};
    bool saw_self = false;
};

static const char* window_tag(HWND got, HWND parent, HWND child1, HWND self) {
    if (!got) return "null";
    if (got == parent) return "parent";
    if (got == child1) return "child1";
    if (got == self) return "self";
    return "other";
}

static void dump_self_links(const char* phase, HWND hwnd, const ProbeState* st) {
    std::printf("%s self %s: parent=%s first=%s last=%s next=%s prev=%s owner=%s child=%s\n",
                phase,
                st->label,
                window_tag(GetParent(hwnd), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_HWNDFIRST), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_HWNDLAST), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_HWNDNEXT), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_HWNDPREV), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_OWNER), st->parent, st->child1, hwnd),
                window_tag(GetWindow(hwnd, GW_CHILD), st->parent, st->child1, hwnd));
}

static BOOL CALLBACK enum_child_proc(HWND w, LPARAM lp) {
    auto* cap = reinterpret_cast<EnumCapture*>(lp);
    if (cap->count < 8) cap->list[cap->count] = w;
    ++cap->count;
    if (w == cap->self) cap->saw_self = true;
    return TRUE;
}

static LRESULT CALLBACK child_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* st = reinterpret_cast<ProbeState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->saw_nccreate = true;
        dump_self_links("WM_NCCREATE", hwnd, st);
        EnumCapture cap{hwnd};
        EnumChildWindows(st->parent, enum_child_proc, reinterpret_cast<LPARAM>(&cap));
        bool self_ok = GetParent(hwnd) == st->parent &&
                       GetWindow(hwnd, GW_HWNDFIRST) == st->child1 &&
                       GetWindow(hwnd, GW_HWNDLAST) == st->child1 &&
                       GetWindow(hwnd, GW_HWNDNEXT) == nullptr &&
                       GetWindow(hwnd, GW_HWNDPREV) == nullptr &&
                       GetWindow(hwnd, GW_OWNER) == nullptr &&
                       GetWindow(hwnd, GW_CHILD) == nullptr;
        bool parent_ok = st->child1
                             ? (GetWindow(st->parent, GW_CHILD) == st->child1 &&
                                GetWindow(st->child1, GW_HWNDNEXT) == nullptr &&
                                cap.count == 1 && cap.list[0] == st->child1 && !cap.saw_self)
                             : (GetWindow(st->parent, GW_CHILD) == nullptr && cap.count == 0 && !cap.saw_self);
        st->nccreate_ok = self_ok && parent_ok;
    } else if (msg == WM_CREATE) {
        auto* st = reinterpret_cast<ProbeState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        st->saw_create = true;
        dump_self_links("WM_CREATE", hwnd, st);
        EnumCapture cap{hwnd};
        EnumChildWindows(st->parent, enum_child_proc, reinterpret_cast<LPARAM>(&cap));
        HWND first = st->child1 ? st->child1 : hwnd;
        bool self_ok = GetParent(hwnd) == st->parent &&
                       GetWindow(hwnd, GW_HWNDFIRST) == first &&
                       GetWindow(hwnd, GW_HWNDLAST) == hwnd &&
                       GetWindow(hwnd, GW_HWNDNEXT) == nullptr &&
                       GetWindow(hwnd, GW_HWNDPREV) == st->child1 &&
                       GetWindow(hwnd, GW_OWNER) == nullptr &&
                       GetWindow(hwnd, GW_CHILD) == nullptr;
        bool parent_ok = st->child1
                             ? (GetWindow(st->parent, GW_CHILD) == st->child1 &&
                                GetWindow(st->child1, GW_HWNDNEXT) == hwnd &&
                                cap.count == 2 && cap.list[0] == st->child1 && cap.list[1] == hwnd && cap.saw_self)
                             : (GetWindow(st->parent, GW_CHILD) == hwnd &&
                                cap.count == 1 && cap.list[0] == hwnd && cap.saw_self);
        st->create_ok = self_ok && parent_ok;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK kill_parent_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        HWND temp_parent = reinterpret_cast<HWND>(cs->lpCreateParams);
        DestroyWindow(temp_parent);
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int main() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc0{};
    wc0.lpfnWndProc = DefWindowProcW;
    wc0.hInstance = inst;
    wc0.lpszClassName = L"NcOrderPlain";
    if (!RegisterClassW(&wc0)) return 1;

    WNDCLASSW wc1{};
    wc1.lpfnWndProc = child_proc;
    wc1.hInstance = inst;
    wc1.lpszClassName = L"NcOrderChild";
    if (!RegisterClassW(&wc1)) return 2;

    WNDCLASSW wc2{};
    wc2.lpfnWndProc = kill_parent_proc;
    wc2.hInstance = inst;
    wc2.lpszClassName = L"NcOrderKillParent";
    if (!RegisterClassW(&wc2)) return 3;

    ProbeState st{};
    st.label = "with sibling";
    st.parent = CreateWindowExW(0, L"NcOrderPlain", L"p", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200,
                                nullptr, nullptr, inst, nullptr);
    if (!st.parent) return 4;

    st.child1 = CreateWindowExW(0, L"NcOrderPlain", L"c1", WS_CHILD, 0, 0, 50, 50,
                                st.parent, nullptr, inst, nullptr);
    if (!st.child1 || GetWindow(st.parent, GW_CHILD) != st.child1) {
        DestroyWindow(st.parent);
        return 5;
    }

    HWND child2 = CreateWindowExW(0, L"NcOrderChild", L"c2", WS_CHILD, 50, 0, 50, 50,
                                  st.parent, nullptr, inst, &st);
    int rc = 0;
    if (!child2 || !st.saw_nccreate || !st.nccreate_ok || !st.saw_create || !st.create_ok) rc = 6;
    DestroyWindow(st.parent);
    if (rc) return rc;

    ProbeState only{};
    only.label = "as only child";
    only.parent = CreateWindowExW(0, L"NcOrderPlain", L"p2", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200,
                                  nullptr, nullptr, inst, nullptr);
    if (!only.parent) return 7;
    HWND only_child = CreateWindowExW(0, L"NcOrderChild", L"only", WS_CHILD, 0, 0, 50, 50,
                                      only.parent, nullptr, inst, &only);
    if (!only_child || !only.saw_nccreate || !only.nccreate_ok || !only.saw_create || !only.create_ok) rc = 8;
    DestroyWindow(only.parent);
    if (rc) return rc;

    HWND temp_parent = CreateWindowExW(0, L"NcOrderPlain", L"tp", WS_OVERLAPPEDWINDOW, 0, 0, 120, 120,
                                       nullptr, nullptr, inst, nullptr);
    if (!temp_parent) return 9;
    HWND bad_child = CreateWindowExW(0, L"NcOrderKillParent", L"bc", WS_CHILD, 0, 0, 40, 40,
                                     temp_parent, nullptr, inst, temp_parent);
    if (bad_child != nullptr || IsWindow(temp_parent)) {
        if (bad_child) DestroyWindow(bad_child);
        if (IsWindow(temp_parent)) DestroyWindow(temp_parent);
        return 10;
    }

    std::puts("child link order: deferred until after WM_NCCREATE ok");
    return 0;
}
