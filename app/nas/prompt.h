// Load the same MUI strings as the Windows network provider, without running it.
API HANDLE LoadLibraryExW(const W*,HANDLE,DWORD);
API int FreeLibrary(HANDLE);
API int LoadStringW(HANDLE,unsigned,W*,int);
static void networkPrompt(const W *unc,W title[128],W message[512]) {
    HANDLE module=LoadLibraryExW(L"C:\\Windows\\System32\\ntlanman.dll",0,0x22);
    int n=0;
    title[0]=0;
    if (module) {
        LoadStringW(module,15440,title,128);
        n=LoadStringW(module,15441,message,512);
        FreeLibrary(module);
    }
    if (!title[0]) lstrcpyW(title,L"Enter network credentials");
    if (!n) {
        lstrcpyW(message,L"Enter your credentials to connect to: ");
        n=lstrlenW(message);
    }
    if (n<511 && message[n-1]!=' ') message[n++]=' ';
    for (const W *p=unc+2; *p && *p!='\\' && *p!='/' && n<511; ++p) message[n++]=*p;
    message[n]=0;
}
