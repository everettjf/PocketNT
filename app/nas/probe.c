// Smoke test for the ARM64 guest. No directory names or credentials in the log.
typedef unsigned long D;
typedef unsigned short W;
typedef unsigned long long U;
#define API __declspec(dllimport)
API D GetDriveTypeW(const W*);
API int GetDiskFreeSpaceExW(const W*,U*,U*,U*);
API D WNetGetConnectionW(const W*,W*,D*);
API void *FindFirstFileW(const W*,void*);
API int FindClose(void*);
API void *GetStdHandle(D);
API int WriteFile(void*,const void*,D,D*,void*);
API void ExitProcess(D);
static char line[256];
static D pos;
static void add(const char *key,U n) {
    while (*key) line[pos++]=*key++;
    char buf[24];
    int i=0;
    do { buf[i++]='0'+n%10; n/=10; } while (n);
    while (i) line[pos++]=buf[--i];
}
void start(void) {
    static W name[768];
    static D data[256];
    D len=768,written;
    U free=0,total=0;
    D type=GetDriveTypeW(L"Z:\\");
    D rc=WNetGetConnectionW(L"Z:",name,&len);
    int ok=GetDiskFreeSpaceExW(L"Z:\\",&free,&total,0);
    void *h=FindFirstFileW(L"Z:\\*", data);
    int found=h!=(void*)-1;
    if (found) FindClose(h);
    add("NAS-PROBE type=",type);
    add(" WNet=",rc);
    add(" sizeOK=",ok);
    add(" total=",total);
    add(" available=",free);
    add(" listing=",found);
    line[pos++]='\n';
    WriteFile(GetStdHandle(-11),line,pos,&written,0);
    ExitProcess(type!=4 || rc || !ok || !total || free>total || !found);
}
