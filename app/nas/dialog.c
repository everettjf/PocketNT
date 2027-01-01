// Interactive ARM64 guest regression test. Never connects to a server.
// Use test data only. The only result displayed is the return status.
typedef unsigned long DWORD;
typedef unsigned short W;
typedef void* H;
typedef struct {DWORD size; H owner; W* message; W* title; H bitmap;} Info;
#define API __declspec(dllimport)
API H CreateWindowExW(DWORD,W*,W*,DWORD,int,int,int,int,H,H,H,H);
API int SetWindowTextW(H,W*);
API void Sleep(DWORD);
API void ExitProcess(DWORD);
API void CoTaskMemFree(H);
API DWORD CredUIPromptForWindowsCredentialsW(Info*,DWORD,DWORD*,H,DWORD,H*,DWORD*,int*,DWORD);
API int CredUnPackAuthenticationBufferW(DWORD,H,DWORD,W*,DWORD*,W*,DWORD*,W*,DWORD*);
typedef H HANDLE;
API int lstrlenW(const W*);
API W *lstrcpyW(W*,const W*);
#include "prompt.h"

void start(void) {
    H owner=CreateWindowExW(0,L"STATIC",L"Offline test - use dummy input only",0x10cf0001,100,65,820,530,0,0,0,0);
    if(!owner) ExitProcess(42);
    W title[128],message[512];
    networkPrompt(L"\\\\192.0.2.1\\lab",title,message);
    Info ui={sizeof(Info),owner,message,title,0};
    int save=0;
    DWORD auth=0,size=0; H ptr=0;
    DWORD rc=CredUIPromptForWindowsCredentialsW(&ui,0,&auth,0,0,&ptr,&size,&save,1);
    // Cancel the first prompt. The second may be cancelled or submitted.
    if(rc==1223) rc=CredUIPromptForWindowsCredentialsW(&ui,0,&auth,0,0,&ptr,&size,&save,1);
    else if(!rc) rc=13;
    if(!rc) {
        static W user[514],domain[256],pass[257];
        DWORD u=514,d=256,p=257;
        if(!CredUnPackAuthenticationBufferW(0,ptr,size,user,&u,domain,&d,pass,&p)||!user[0]||!pass[0]) rc=13;
        for(int i=0;i<257;i++) ((volatile W*)pass)[i]=0;
    }
    if(ptr){for(DWORD i=0;i<size;i++) ((volatile char*)ptr)[i]=0; CoTaskMemFree(ptr);}
    SetWindowTextW(owner,rc==1223?L"TEST - cancelled (1223)":rc?L"TEST - failed":L"TEST - unpack succeeded (0)");
    Sleep(3500);
    ExitProcess(rc);
}
