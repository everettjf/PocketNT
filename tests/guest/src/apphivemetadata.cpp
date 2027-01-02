// Verifies actual app-hive import, independent of NtSaveKeyEx.
#include "regf_fixture.hpp"
using namespace pnt_regf_fixture;
static unsigned passes=0,failures=0;
static void expect(bool ok,const char* name){std::printf("%s: %d\n",name,ok);ok?++passes:++failures;}
static bool same_as_root_security(HKEY root,HKEY child){
    DWORD n=0;
    constexpr DWORD what=OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION;
    if(RegGetKeySecurity(root,what,nullptr,&n)!=ERROR_INSUFFICIENT_BUFFER)return false;
    Node descriptor;descriptor.security.resize(n);
    if(RegGetKeySecurity(root,what,reinterpret_cast<PSECURITY_DESCRIPTOR>(descriptor.security.data()),&n))return false;
    return security(child,descriptor);
}
int wmain(int argc,wchar_t** argv){
    if(argc==3&&!wcscmp(argv[1],L"--replay")){
        HKEY k=nullptr;LONG e=RegLoadAppKeyW(argv[2],&k,KEY_READ,0,0);
        bool ok=!e&&verify(k,fixture());if(k)RegCloseKey(k);
        return ok?0:30;
    }
    if(argc!=2)return 2;
    wchar_t dir[MAX_PATH];
    if(swprintf(dir,MAX_PATH,L"%ls\\pnt-apphive-metadata-%lu-%llu",argv[1],GetCurrentProcessId(),GetTickCount64())<0||
       !CreateDirectoryW(dir,nullptr))return 3;
    const std::wstring parent(dir),src=parent+L"\\source.dat",fresh=parent+L"\\fresh.dat";
    const Node expected=fixture();
    const auto data=serialize(expected,cmp,when);
    if(!data||!write_new(src,data.file))return 4;
    HKEY root=nullptr;
    LONG e=RegLoadAppKeyW(src.c_str(),&root,KEY_ALL_ACCESS,0,0);
    expect(!e&&verify(root,expected),"import raw type/data/class/time/security and link");

    wchar_t exe[MAX_PATH];GetModuleFileNameW(nullptr,exe,ARRAYSIZE(exe));
    std::wstring line=L"\""+std::wstring(exe)+L"\" --replay \""+src+L"\"";
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    bool replay=false;
    if(CreateProcessW(nullptr,line.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)){
        DWORD exit=99;WaitForSingleObject(pi.hProcess,15000);GetExitCodeProcess(pi.hProcess,&exit);
        replay=exit==0;CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    }
    expect(replay,"cross-process import metadata replay");
    if(root)RegCloseKey(root);
    root=nullptr;
    e=RegLoadAppKeyW(fresh.c_str(),&root,KEY_ALL_ACCESS,0,0);
    HKEY child=nullptr;
    wchar_t klass[]=L"FreshClass";
    if(!e)e=RegCreateKeyExW(root,L"Created",0,klass,0,KEY_ALL_ACCESS,nullptr,&child,nullptr);
    const wchar_t text[]=L"X:\\literal";
    if(!e)e=RegSetValueExW(child,L"Path",0,REG_SZ,reinterpret_cast<const BYTE*>(text),sizeof text);
    expect(!e&&root&&child&&same_as_root_security(root,child),"new app hive assigns persistent creation descriptor");
    if(child)RegCloseKey(child);if(root)RegCloseKey(root);root=nullptr;child=nullptr;
    e=RegLoadAppKeyW(fresh.c_str(),&root,KEY_READ,0,0);
    if(!e)e=RegOpenKeyExW(root,L"Created",0,KEY_READ,&child);
    wchar_t out[100]{};DWORD size=sizeof out;
    if(!e)e=RegGetValueW(child,nullptr,L"Path",RRF_RT_REG_SZ,nullptr,out,&size);
    expect(!e&&!wcscmp(out,text)&&same_as_root_security(root,child),"fresh hive data and uniform descriptor persist");
    if(child)RegCloseKey(child);if(root)RegCloseKey(root);
    cleanup(src);cleanup(fresh);
    expect(RemoveDirectoryW(dir)!=FALSE,"remove synthetic fixture files only");
    std::printf("TOTAL pass=%u fail=%u\n",passes,failures);
    return failures?1:0;
}
