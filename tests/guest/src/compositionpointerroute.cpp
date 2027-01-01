// PocketNT guest-only input routing regression. Do not run on the Windows
// developer desktop: this drives ordinary mouse input in our isolated guest.
// The channels, target, visual and sink descriptors are real observed
// 26300 DComp operations. No WM_POINTER or private XAML message is posted.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using CreateSink=LONG(WINAPI*)(const void*,HANDLE*);
using CreateTarget=BOOL(WINAPI*)(HWND,BOOL,HANDLE*);
using Enable=BOOL(WINAPI*)(HWND,BOOL);
using CreateChannel=LONG(WINAPI*)(HANDLE*,size_t*,void**);
using Batch=LONG(WINAPI*)(HANDLE,DWORD,DWORD*,BYTE*);
using Commit=LONG(WINAPI*)(HANDLE,DWORD*,DWORD*,DWORD,DWORD,DWORD);
using DestroyChannel=LONG(WINAPI*)(HANDLE);
using Transform=BOOL(WINAPI*)(UINT32,UINT32,INPUT_TRANSFORM*);
static CreateSink create_sink; static CreateTarget create_target; static Enable enable;
static CreateChannel create_channel; static Batch batch; static Commit commit;
static DestroyChannel destroy_channel; static Transform transform;
static HWND host{},a{},b{};
static HWND expected{};
static POINT screen_click{};
static POINT transform_origin{};
static int downs,ups,ordinary;
static bool samples,matrices;
static LRESULT CALLBACK wndproc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    if(m==WM_POINTERDOWN||m==WM_POINTERUP) {
        if (m==WM_POINTERDOWN) ++downs; else ++ups;
        POINTER_INFO pi{};
        UINT id=GET_POINTERID_WPARAM(wp);
        samples=samples && w==expected && GetPointerInfo(id,&pi) &&
                pi.pointerType==PT_MOUSE && pi.hwndTarget==expected &&
                pi.ptPixelLocation.x==screen_click.x && pi.ptPixelLocation.y==screen_click.y;
        UINT32 n=2;
        POINTER_INFO infos[2]{};
        samples=samples && GetPointerInfoHistory(id,&n,infos) && n==1 &&
                infos[0].hwndTarget==expected && infos[0].ptPixelLocation.x==screen_click.x;
        INPUT_TRANSFORM t{};
        float f[16]{};
        bool transformed=transform(id,1,&t)!=FALSE;
        std::memcpy(f,&t,sizeof f);
        matrices=matrices && transformed && f[0]==1 && f[5]==1 && f[10]==1 && f[15]==1 &&
                 f[12]==float(transform_origin.x) && f[13]==float(transform_origin.y);
        return 0;
    }
    if(w==host && (m==WM_LBUTTONDOWN || m==WM_LBUTTONDBLCLK)) ++ordinary;
    return DefWindowProcW(w,m,wp,lp);
}
struct Channel {
    HANDLE h{}; size_t capacity=0x4000; void* mem{};
    Channel(){create_channel(&h,&capacity,&mem);}
    ~Channel(){if(h)destroy_channel(h);}
    bool put(std::initializer_list<uint32_t> v) {
        DWORD done{}; BYTE deleted{};
        if(!h||!mem||v.size()*4>capacity)return false;
        std::memcpy(mem,v.begin(),v.size()*4);
        return batch(h,DWORD(v.size()*4),&done,&deleted)==0 && done==1;
    }
    bool make(uint32_t id){return put({2,id,0xb4,0});}
    bool bind_target(uint32_t id,HANDLE x){auto y=uintptr_t(x);return put({3,id,uint32_t(y),uint32_t(y>>32),0xb4,0});}
    bool bind_root(uint32_t id,uint32_t root){return put({16,id,52,root});}
    bool add(uint32_t parent,uint32_t child){return put({20,parent,child,0,0});}
    bool vec(uint32_t id,uint32_t prop,float x,float y) {
        uint32_t p,q;std::memcpy(&p,&x,4);std::memcpy(&q,&y,4);
        return put({15,id,prop,8,p,q});
    }
    bool attach(uint32_t id,HANDLE sink){auto y=uintptr_t(sink);return put({22,id,uint32_t(y),uint32_t(y>>32)});}
    bool visible(uint32_t id,bool on){return put({11,id,37,16,on?0u:1u,0});}
    bool publish(){DWORD x{},y{};return h&&commit(h,&x,&y,0,0,0)==0;}
};
static HANDLE sink(HWND w) {
    uint64_t d[0x128/8]{};
    d[0]=sizeof d;
    for(unsigned at:{0x08u,0x78u,0xb0u}){d[at/8]=2;d[at/8+1]=uintptr_t(w);}
    HANDLE h{};
    return create_sink(d,&h)==0?h:nullptr;
}
static void pump() {
    MSG m;
    while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
}
static bool click(HWND target,int x,int y,int ox,int oy) {
    expected=target;screen_click={x,y};transform_origin={ox,oy};
    ClientToScreen(host,&screen_click);ClientToScreen(host,&transform_origin);
    if(!SetCursorPos(screen_click.x,screen_click.y)||WindowFromPoint(screen_click)!=host) return false;
    pump();
    downs=ups=ordinary=0;samples=matrices=true;
    INPUT in[2]{};in[0].type=in[1].type=INPUT_MOUSE;
    in[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;in[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
    if(SendInput(2,in,sizeof(INPUT))!=2)return false;
    DWORD start=GetTickCount();
    do{pump();Sleep(1);}while(GetTickCount()-start<350);
    bool pass=target?(downs==1&&ups==1&&ordinary==0&&samples&&matrices):(downs==0&&ups==0&&ordinary==1);
    if(!pass)printf("diagnostic down=%d up=%d ordinary=%d samples=%d transforms=%d\n",downs,ups,ordinary,samples,matrices);
    return pass;
}
// Resolve a genuine queued press with PM_NOREMOVE, detach before removal,
// and prove that the already-resolved input does not become a stale frame.
// All operations take place inside the isolated Android guest.
static bool detach_while_peeked(Channel& ch, HANDLE ha) {
    expected=a;screen_click={50,50};ClientToScreen(host,&screen_click);
    if(!SetCursorPos(screen_click.x,screen_click.y)||WindowFromPoint(screen_click)!=host)return false;
    pump();
    downs=ups=ordinary=0;samples=matrices=true;
    INPUT in[2]{};in[0].type=in[1].type=INPUT_MOUSE;
    in[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;in[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
    if(SendInput(2,in,sizeof(INPUT))!=2)return false;
    MSG peek{};
    DWORD start=GetTickCount();
    while(!PeekMessageW(&peek,a,WM_POINTERDOWN,WM_POINTERDOWN,PM_NOREMOVE)) {
        if(GetTickCount()-start>=1000)return false;
        Sleep(1);
    }
    if(peek.hwnd!=a||peek.message!=WM_POINTERDOWN||downs||ups)return false;
    if(!ch.attach(2,nullptr)||!ch.publish())return false;
    MSG removed{};
    bool stale_available=PeekMessageW(&removed,a,WM_POINTERDOWN,WM_POINTERUP,PM_REMOVE)!=FALSE;
    if(stale_available)DispatchMessageW(&removed);
    pump();
    POINTER_INFO pi{};
    SetLastError(0);
    bool no_sample=!GetPointerInfo(GET_POINTERID_WPARAM(peek.wParam),&pi) &&
        GetLastError()==ERROR_INVALID_PARAMETER;
    bool safe=!stale_available && !downs && !ups && no_sample;
    // Another live association can work afterwards; the original input was
    // discarded, not kept for delivery after rebinding.
    bool restored=ch.attach(2,ha)&&ch.publish()&&click(a,50,50,20,20);
    return safe&&restored;
}
int main(){
    HMODULE mod=LoadLibraryW(L"win32u.dll");
#define GET(v,api) v=reinterpret_cast<decltype(v)>(GetProcAddress(mod,api));if(!v)return 1
    GET(create_sink,"NtCreateCompositionInputSink");
    GET(create_target,"NtUserCreateDCompositionHwndTarget");
    GET(enable,"NtUserEnableMouseInPointerForWindow");
    GET(create_channel,"NtDCompositionCreateChannel");
    GET(batch,"NtDCompositionProcessChannelBatchBuffer");
    GET(commit,"NtDCompositionCommitChannel");
    GET(destroy_channel,"NtDCompositionDestroyChannel");
#undef GET
    transform=reinterpret_cast<Transform>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetPointerInputTransform"));
    if(!transform)return 1;
    WNDCLASSW c{};c.lpfnWndProc=wndproc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"CompositionInputFixture";
    if(!RegisterClassW(&c))return 2;
    host=CreateWindowW(c.lpszClassName,L"Input test",WS_OVERLAPPEDWINDOW|WS_VISIBLE,30,30,380,250,nullptr,nullptr,c.hInstance,nullptr);
    a=CreateWindowW(c.lpszClassName,L"",WS_CHILD|WS_VISIBLE,0,0,0,0,host,nullptr,c.hInstance,nullptr);
    b=CreateWindowW(c.lpszClassName,L"",WS_CHILD|WS_VISIBLE,0,0,0,0,host,nullptr,c.hInstance,nullptr);
    if(!host||!a||!b||!enable(a,TRUE)||!enable(b,TRUE))return 3;
    HANDLE ha=sink(a),hb=sink(b),ht{};
    Channel ch;
    if(!ha||!hb||!create_target(host,FALSE,&ht)||!ht||
        !ch.make(1)||!ch.make(2)||!ch.make(3)||!ch.bind_target(10,ht)||!ch.bind_root(10,1)||
        !ch.vec(1,31,1,1)||!ch.vec(2,29,90,80)||!ch.vec(2,28,20,20)||
        !ch.vec(3,29,90,80)||!ch.vec(3,28,140,20)||!ch.add(1,2)||!ch.add(1,3)||
        !ch.attach(2,ha)||!ch.attach(3,hb)||!ch.publish())return 4;
    CloseHandle(ht);
    SetForegroundWindow(host);pump();
    bool first=click(a,50,50,20,20)&&click(b,170,50,140,20);
    printf("two committed visual consumers: %d\n",first);
    bool outside=click(nullptr,290,115,0,0);
    printf("outside remains ordinary HWND input: %d\n",outside);
    bool stale_peek=detach_while_peeked(ch,ha);
    printf("peeked input rejected after detach: %d\n",stale_peek);
    bool hidden=ch.visible(2,false)&&ch.publish()&&click(nullptr,50,50,0,0)&&click(b,170,50,140,20);
    printf("hit test disabled affects only bound visual: %d\n",hidden);
    bool detach=ch.attach(3,nullptr)&&ch.publish()&&click(nullptr,170,50,0,0);
    printf("detached sink no longer receives frames: %d\n",detach);
    DestroyWindow(a);
    bool stale=ch.visible(2,true)&&ch.publish()&&click(nullptr,50,50,0,0);
    printf("destroyed sink HWND rejected: %d\n",stale);
    CloseHandle(ha);CloseHandle(hb);DestroyWindow(host);
    return first&&outside&&stale_peek&&hidden&&detach&&stale?0:5;
}
