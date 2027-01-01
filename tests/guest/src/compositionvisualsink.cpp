// Own hidden HWNDs, real Composition sink handles and channel resources.
// Command 22 was observed from CoreIndependentInputSourceController on Windows build 26300.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using CreateSink = LONG (WINAPI *)(const void*, HANDLE*);
using CreateChannel = LONG (WINAPI *)(HANDLE*, size_t*, void**);
using DestroyChannel = LONG (WINAPI *)(HANDLE);
using Batch = LONG (WINAPI *)(HANDLE, DWORD, DWORD*, BYTE*);
static CreateSink create_sink;
static CreateChannel create_channel;
static DestroyChannel destroy_channel;
static Batch process_batch;
static constexpr uint32_t denied=0xc0000022, invalid=0xc0000008, wrong=0xc0000024, busy=0xc0000001, parameter=0xc000000d;
static constexpr uint32_t visual=0xb4, sprite=0xa4, config=0x57;

struct Sink {
    HWND hwnd{};
    HANDLE handle{};
    Sink() {
        hwnd=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,90,50,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        uint64_t desc[0x128/8]{};
        desc[0]=sizeof(desc);
        for (unsigned offset: {0x08u,0x78u,0xb0u}) {desc[offset/8]=2; desc[offset/8+1]=uintptr_t(hwnd);}
        if(hwnd) create_sink(desc,&handle);
    }
    ~Sink(){if(handle)CloseHandle(handle);if(hwnd)DestroyWindow(hwnd);}
};
struct Channel {
    HANDLE handle{};
    size_t size=0x4000;
    void* memory{};
    Channel(){create_channel(&handle,&size,&memory);}
    ~Channel(){close();}
    void close(){if(handle){destroy_channel(handle);handle=nullptr;}}
    bool submit(std::initializer_list<uint32_t> words, uint32_t expected=0, DWORD expected_count=1) {
        if(!handle || !memory || words.size()*4>size) return false;
        std::memcpy(memory, words.begin(), words.size()*4);
        DWORD done=0xaaaaaaaa;BYTE deleted=0xee;
        uint32_t status=process_batch(handle,DWORD(words.size()*4),&done,&deleted);
        if(status!=expected || done!=expected_count || deleted!=0) {
            printf("unexpected batch: op %lu, status %08lx, commands %lu, deleted %u\n",
                (unsigned long)*words.begin(),(unsigned long)status,(unsigned long)done,unsigned(deleted));
            return false;
        }
        return true;
    }
    bool make(uint32_t id,uint32_t kind=sprite){return submit({2,id,kind,0});}
    bool attach(uint32_t id,HANDLE sink,uint32_t expected=0) {
        uint64_t h=uintptr_t(sink);
        return submit({22,id,uint32_t(h),uint32_t(h>>32)},expected);
    }
};
static HANDLE duplicate(HANDLE src,DWORD access) {
    HANDLE copy{};
    if(!DuplicateHandle(GetCurrentProcess(),src,GetCurrentProcess(),&copy,access,FALSE,0))return nullptr;
    return copy;
}
int main() {
    HMODULE mod=LoadLibraryW(L"win32u.dll");
    create_sink=reinterpret_cast<CreateSink>(GetProcAddress(mod,"NtCreateCompositionInputSink"));
    create_channel=reinterpret_cast<CreateChannel>(GetProcAddress(mod,"NtDCompositionCreateChannel"));
    destroy_channel=reinterpret_cast<DestroyChannel>(GetProcAddress(mod,"NtDCompositionDestroyChannel"));
    process_batch=reinterpret_cast<Batch>(GetProcAddress(mod,"NtDCompositionProcessChannelBatchBuffer"));
    if(!create_sink||!create_channel||!destroy_channel||!process_batch)return 1;
    Sink a,b,c;
    Channel one,two;
    if(!a.handle||!b.handle||!c.handle||!one.handle||!two.handle)return 2;
    HANDLE copy=duplicate(a.handle,1);
    if(!copy)return 2;
    bool attach=one.make(1)&&one.make(2,visual)&&two.make(1)&&two.make(2)&&
        one.attach(1,a.handle)&&one.attach(1,a.handle)&&one.attach(1,copy)&&
        one.attach(1,b.handle)&&one.attach(2,a.handle);
    printf("attach, repeat, replace: %d\n",attach);
    bool exclusive=two.attach(1,copy,busy)&&one.attach(1,copy,busy)&&
        one.attach(1,nullptr)&&one.attach(1,nullptr)&&two.attach(1,b.handle)&&two.attach(1,nullptr);
    printf("one visual across channels: %d\n",exclusive);

    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    bool rights=event&&two.make(9,config)&&two.make(10,0xb6)&&two.attach(99,c.handle,denied)&&
        two.attach(9,c.handle,parameter)&&two.attach(10,c.handle,parameter)&&two.attach(2,event,wrong);
    const DWORD rights_to_test[]={0,1,2,3,READ_CONTROL};
    for(DWORD access: rights_to_test) {
        HANDLE limited=duplicate(c.handle,access);
        if(!limited){rights=false;continue;}
        bool accepted=two.attach(2,limited,access&1?0:denied);
        if(access&1) accepted=two.attach(2,nullptr)&&accepted;
        rights=rights&&accepted;
        CloseHandle(limited);
    }
    // Closed handle: do not allocate another native handle before checking.
    HANDLE closed=duplicate(c.handle,1);
    if(closed){CloseHandle(closed);rights=two.attach(2,closed,invalid)&&rights;}
    else rights=false;
    printf("typed handle and per-handle rights: %d\n",rights);
    if(event)CloseHandle(event);

    // Releasing only the child resource's ID must not release the association
    // while the parent still points at that visual.
    bool graph=one.attach(2,nullptr)&&one.make(10,visual)&&one.make(11)&&one.make(12)&&
        one.submit({20,10,11,0,0})&&one.attach(11,a.handle)&&one.submit({4,11})&&
        one.attach(12,a.handle,busy)&&one.submit({23,10,0})&&one.attach(12,a.handle);
    CloseHandle(a.handle);a.handle=nullptr;
    graph=two.attach(1,copy,busy)&&graph;
    printf("retained visual and duplicate lifetime: %d\n",graph);
    one.close();
    bool destroy=two.attach(1,copy)&&two.attach(1,nullptr);
    printf("channel destruction releases binding: %d\n",destroy);

    uint64_t bh=uintptr_t(b.handle);
    bool stop=two.submit({22,1,uint32_t(bh),uint32_t(bh>>32),
                          22,99,uint32_t(bh),uint32_t(bh>>32),
                          22,1,0,0},denied,2)&&two.attach(2,b.handle,busy)&&
        two.attach(1,nullptr)&&two.attach(2,b.handle)&&two.attach(2,nullptr);
    printf("batch stops at failing attachment: %d\n",stop);

    bool closed_window=DestroyWindow(c.hwnd)!=FALSE;
    if(closed_window)c.hwnd=nullptr;
    closed_window=two.attach(2,c.handle)&&two.attach(2,nullptr)&&closed_window;
    printf("sink identity survives HWND close: %d\n",closed_window);
    CloseHandle(copy);
    return attach&&exclusive&&rights&&graph&&destroy&&stop&&closed_window?0:3;
}
