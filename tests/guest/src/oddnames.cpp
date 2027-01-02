// Files in the storage that the apps of a phone share, whose names have characters that Windows writes for those that it cannot have in a name
// (0xF000 above them, as Cygwin does): made, found, renamed in case only, put in the place of another one, and deleted.
#include <windows.h>
#include <stdio.h>

static wchar_t dir[MAX_PATH];

static const wchar_t* in(const wchar_t* name) {
    static wchar_t paths[4][MAX_PATH];
    static int k;
    wchar_t* p = paths[k++ % 4];
    wsprintfW(p, L"%s\\%s", dir, name);
    return p;
}

static void make(const wchar_t* name, char what) {
    HANDLE h = CreateFileW(in(name), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    DWORD n = 0;
    WriteFile(h, &what, 1, &n, nullptr);
    CloseHandle(h);
    printf("made: %lu\n", n);
}

// All files that are there, with what is in them: a character that the console may not have as its number.
static void list() {
    WIN32_FIND_DATAW f;
    HANDLE all = FindFirstFileW(in(L"*"), &f);
    int files = 0;
    do {
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char what = '-';
        DWORD n;
        HANDLE h = CreateFileW(in(f.cFileName), GENERIC_READ, 7, nullptr, OPEN_EXISTING, 0, nullptr);
        ReadFile(h, &what, 1, &n, nullptr);
        CloseHandle(h);
        printf("  ");
        for (const wchar_t* c = f.cFileName; *c; c++) printf(*c < 128 ? "%c" : "<%04x>", *c);
        printf(": %c\n", what);
        files++;
    } while (FindNextFileW(all, &f));
    FindClose(all);
    printf("  %d files\n", files);
}

static void rename(const char* what, const wchar_t* from, const wchar_t* to) {
    const BOOL ok = MoveFileExW(in(from), in(to), MOVEFILE_REPLACE_EXISTING);
    printf("%s: %d, %lu\n", what, ok, ok ? 0 : GetLastError());
    list();
}

int main() {
    const bool phone = GetFileAttributesW(L"Z:\\sdcard\\Download") != INVALID_FILE_ATTRIBUTES;
    wsprintfW(dir, L"%s\\pnt oddnames %lu", phone ? L"Z:\\sdcard\\Download" : L"C:\\t", GetCurrentProcessId());
    printf("a folder: %d\n", CreateDirectoryW(dir, nullptr));
    make(L"a\xF03A" L"b\xF03F.txt", '1');
    list();
    rename("in another case", L"a\xF03A" L"b\xF03F.txt", L"A\xF03A" L"B\xF03F.txt");
    make(L"plain", '2');
    rename("in its place", L"plain", L"A\xF03A" L"B\xF03F.txt");
    rename("to a plain name", L"A\xF03A" L"b\xF03F.txt", L"Plain");
    rename("and back", L"plain", L"c\xF03C\xF03E");
    printf("deleted: %d\n", DeleteFileW(in(L"C\xF03C\xF03E")));
    printf("the folder: %d\n", RemoveDirectoryW(dir));
}
