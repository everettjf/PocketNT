// Window stations open by their names, and a program is asked to end by its windows, as taskkill does without /f: it opens the station first.
#include <windows.h>
#include <stdio.h>

static const wchar_t* name_of(HANDLE h) {
    static wchar_t name[64];
    DWORD n;
    return h && GetUserObjectInformationW(h, UOI_NAME, name, sizeof name, &n) ? name : L"none";
}
static void open(const wchar_t* name) {
    SetLastError(0);
    HWINSTA s = OpenWindowStationW(name, FALSE, WINSTA_ENUMDESKTOPS | WINSTA_READATTRIBUTES);
    const DWORD e = s ? 0 : GetLastError();
    printf("%ls: %ls, error %lu", name, name_of(s), e);
    printf(", closes %d\n", s ? CloseWindowStation(s) : -1);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m != WM_CLOSE) return DefWindowProcW(w, m, wp, lp);
    PostQuitMessage(3);
    return 0;
}
// Has a window until somebody closes it, or for 30 seconds.
static int wait(HANDLE ready) {
    WNDCLASSW c = {};
    c.lpfnWndProc = proc, c.lpszClassName = L"stations", c.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&c);
    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"stations", L"stations", WS_POPUP, -500, -500, 50, 50, nullptr, nullptr, c.hInstance, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    SetTimer(w, 1, 30000, nullptr);
    SetEvent(ready);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0; DispatchMessageW(&m))
        if (m.message == WM_TIMER) return 4;
    return 3;
}
static DWORD run(wchar_t* line, PROCESS_INFORMATION& p) {
    STARTUPINFOW s = {sizeof s};
    SECURITY_ATTRIBUTES a = {sizeof a, nullptr, TRUE};
    s.dwFlags = STARTF_USESTDHANDLES;  // what taskkill says is in the system's language
    s.hStdOutput = s.hStdError = CreateFileW(L"NUL", GENERIC_WRITE, 0, &a, OPEN_EXISTING, 0, nullptr);
    return CreateProcessW(nullptr, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &s, &p) ? 0 : GetLastError();
}

int main(int argc, char**) {
    if (argc > 1) return wait(OpenEventW(EVENT_MODIFY_STATE, FALSE, L"stations ready"));
    open(L"WinSta0"), open(L"winsta0"), open(L"nothing");
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, L"stations ready");
    PROCESS_INFORMATION program, kill;
    wchar_t line[300], own[260];
    GetModuleFileNameW(nullptr, own, 260);
    wsprintfW(line, L"\"%s\" wait", own);
    DWORD failed = run(line, program), code = 0, ended = 0;
    printf("a program with a window: error %lu, ready %d\n", failed, WaitForSingleObject(ready, 20000) == WAIT_OBJECT_0);
    fflush(stdout);
    wsprintfW(line, L"taskkill.exe /pid %lu", program.dwProcessId);
    failed = run(line, kill);
    WaitForSingleObject(kill.hProcess, 25000), GetExitCodeProcess(kill.hProcess, &code);
    WaitForSingleObject(program.hProcess, 35000), GetExitCodeProcess(program.hProcess, &ended);
    printf("taskkill: error %lu, says %lu, the program ended with %lu\n", failed, code, ended);
}
