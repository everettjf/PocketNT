// ARM64 Windows network provider for the PocketNT SMB session.
typedef unsigned long DWORD;
typedef unsigned short W;
typedef void *HANDLE;
typedef struct { DWORD scope,type,display,usage; W *local,*remote,*comment,*provider; } Resource;
#define API __declspec(dllimport)
#define NP __declspec(dllexport) DWORD
API HANDLE CreateFileW(const W*,DWORD,DWORD,void*,DWORD,DWORD,HANDLE);
API int DeviceIoControl(HANDLE,DWORD,void*,DWORD,void*,DWORD,DWORD*,void*);
API int CloseHandle(HANDLE);
API void *LocalAlloc(DWORD,unsigned long long);
API void *LocalFree(void*);
API int lstrlenW(const W*);
API W *lstrcpyW(W*,const W*);
API void SHChangeNotify(long,unsigned int,const void*,const void*);
typedef struct {DWORD size; HANDLE owner; const W *message,*title; HANDLE bitmap;} Info;
API DWORD CredUIPromptForCredentialsW(Info*,const W*,void*,DWORD,W*,DWORD,W*,DWORD,int*,DWORD);
API DWORD CredUIPromptForWindowsCredentialsW(Info*,DWORD,DWORD*,void*,DWORD,void**,DWORD*,int*,DWORD);
API int CredUnPackAuthenticationBufferW(DWORD,void*,DWORD,W*,DWORD*,W*,DWORD*,W*,DWORD*);
API void CoTaskMemFree(void*);
API DWORD GetLastError(void);
API DWORD GetFileAttributesW(const W*);
#include "prompt.h"

NP NPGetCaps(DWORD cap) {
    switch (cap) {
    case 1: return 0x50001;
    case 2: return 0x20000; // WNNC_NET_SMB
    case 3: return 0x10000;
    case 6: return 15; // add, cancel, get, add3
    case 12: return 1;
    default: return 0;
    }
}

static DWORD call(DWORD code, W *input, DWORD size, W *output, DWORD capacity) {
    HANDLE h = CreateFileW(L"\\\\.\\PntAndroid",0xc0000000,3,0,3,0,0);
    if (h == (HANDLE)-1) return 1222;
    DWORD bytes = 0;
    int ok = DeviceIoControl(h,code,input,size,output,capacity,&bytes,0);
    CloseHandle(h);
    return ok && bytes >= 4 ? *(DWORD*)output : 1222;
}

NP NPGetConnection(W *name,W *remote,DWORD *len) {
    if (!name || !len || !name[0] || name[1] != ':') return 2250;
    W result[768];
    DWORD rc = call(0x222004,name,4,result,sizeof result);
    if (rc) return rc;
    DWORD need = lstrlenW(result+2)+1;
    if (!remote || *len < need) { *len = need; return 234; }
    lstrcpyW(remote,result+2);
    return 0;
}
static void notify(W *name,long event) {
    W root[] = {name[0],':','\\',0};
    SHChangeNotify(event,5,root,0);
}
NP NPCancelConnection(W *name,int force) {
    (void)force;
    if (!name || !name[0] || name[1] != ':') return 2250;
    DWORD result;
    DWORD rc = call(0x22200c,name,4,(W*)&result,4);
    if (!rc) notify(name,0x80);
    return rc;
}
static DWORD connectShare(Resource *r,W *pass,W *user) {
    const W *args[] = {r->local,r->remote,user,pass};
    W *buf = LocalAlloc(0x40,8192);
    if (!buf) return 8;
    DWORD used = 0, rc = 87, result;
    for (int k=0;k<4;k++) {
        DWORD n = lstrlenW(args[k])+1;
        if (n > 4096-used) goto end;
        lstrcpyW(buf+used,args[k]);
        used += n;
    }
    rc = call(0x222008,buf,used*2,(W*)&result,4);
end:
    for (DWORD i=0;i<used;i++) ((volatile W*)buf)[i]=0;
    LocalFree(buf);
    if (!rc) notify(r->local,0x100);
    return rc;
}
NP NPAddConnection3(HANDLE owner,Resource *r,W *pass,W *user,DWORD flags) {
    if (!r || !r->remote || r->remote[0]!='\\' || r->remote[1]!='\\') return 67;
    if (!r->local || !r->local[0] || r->local[1]!=':' || r->local[2]) return 1200;
    if ((r->local[0]&~32) < 'F' || (r->local[0]&~32) > 'Z') return 1200;
    if (flags & 0x400) return 1222; // no deferred credential replay
    if (user && *user && pass && *pass) return connectShare(r,pass,user);
    W title[128],message[512];
    networkPrompt(r->remote,title,message);
    Info ui = {sizeof(Info),owner,message,title,0};
    W login[514], password[257];
    login[0]=password[0]=0;
    if (user && lstrlenW(user)<514) lstrcpyW(login,user);
    int save=0;
    DWORD rc=120;
    if (GetFileAttributesW(L"C:\\Windows\\SystemApps\\Microsoft.UI.Xaml.CBS_8wekyb3d8bbwe\\Microsoft.UI.Xaml.dll") != (DWORD)-1) {
        DWORD auth=0, length=0;
        void *answer=0;
        rc=CredUIPromptForWindowsCredentialsW(&ui,0,&auth,0,0,&answer,&length,&save,1);
        if (!rc) {
            W domain[256];
            DWORD n=514,d=256,p=257;
            if (!CredUnPackAuthenticationBufferW(0,answer,length,login,&n,domain,&d,password,&p)) rc=GetLastError();
        }
        if (answer) {
            for (DWORD i=0;i<length;i++) ((volatile unsigned char*)answer)[i]=0;
            CoTaskMemFree(answer);
        }
    }
    // On Windows installations without the XAML framework, use classic
    // CredUI. Cancellation in either dialog must stop the operation.
    if (rc && rc!=1223)
        rc=CredUIPromptForCredentialsW(&ui,r->remote,0,0,login,514,password,257,&save,0x40082);
    if (!rc) rc=connectShare(r,password,login);
    for (int i=0;i<257;i++) ((volatile W*)password)[i]=0;
    return rc;
}
NP NPAddConnection(Resource *r,W *pass,W *user) { return NPAddConnection3(0,r,pass,user,0); }
