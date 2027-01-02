#pragma once
// Synthetic standalone app hive used by import and backup regressions.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <sddl.h>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <string>
#include "../../../kernel/src/regf_writer.hpp"
namespace pnt_regf_fixture {
using namespace pnt_regf;
inline int cmp(std::u16string_view a,std::u16string_view b){
    if(a.empty()||b.empty())return a.empty()?(b.empty()?0:-1):1;
    int s=CompareStringOrdinal(reinterpret_cast<const wchar_t*>(a.data()),int(a.size()),reinterpret_cast<const wchar_t*>(b.data()),int(b.size()),TRUE);
    return s==CSTR_EQUAL?0:s==CSTR_LESS_THAN?-1:1;
}
inline std::vector<byte> txt(std::u16string_view s,bool end=true){
    std::vector<byte> v;
    for(auto c:s){v.push_back(byte(c));v.push_back(byte(c>>8));}
    if(end){v.push_back(0);v.push_back(0);}
    return v;
}
inline std::vector<byte> bytes(size_t n){
    std::vector<byte> v(n);
    for(size_t i=0;i<n;++i)v[i]=byte((i*37+17)^(i>>9));
    return v;
}
inline constexpr u64 when=132537600000000000ull;
inline Node make(std::u16string name,const std::vector<byte>& acl,u64 time=when) {
    Node n;n.name=std::move(name);n.security=acl;n.last_write=time;return n;
}
inline Node fixture(){
    PSECURITY_DESCRIPTOR raw=nullptr;ULONG size=0;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:BAD:(A;;KA;;;WD)",SDDL_REVISION_1,&raw,&size))return {};
    std::vector<byte> acl(static_cast<byte*>(raw),static_cast<byte*>(raw)+size);LocalFree(raw);
    Node n=make(u"Root",acl);
    n.klass=u"Backup Class";
    n.values={{u"",REG_DWORD,{42,0,0,0}},{u"OriginalPath",REG_SZ,txt(u"X:\\do-not-rewrite")},
              {u"Binary",REG_BINARY,bytes(100000)}};
    Node child=make(u"Child",acl,when+10000000);
    child.klass=u"\u6a19\u6977";
    child.values={{u"Title",REG_SZ,txt(u"\u7e41\u9ad4\u8cc7\u6599")}};
    n.children.push_back(child);
    Node link=make(u"Link",acl);
    link.link=true;
    link.values={{u"SymbolicLinkValue",REG_LINK,txt(u"\\Registry\\User\\PntSyntheticMissingPath",false)}};
    n.children.push_back(link);
    return n;
}
inline bool write_new(const std::wstring& path,const std::vector<byte>& v){
    HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD seen=0;BOOL ok=WriteFile(h,v.data(),DWORD(v.size()),&seen,nullptr)&&seen==v.size()&&FlushFileBuffers(h);
    CloseHandle(h);return !!ok;
}
inline bool marker_free(const std::wstring& path){
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    std::vector<byte> header(4096);DWORD n=0;
    BOOL ok=ReadFile(h,header.data(),DWORD(header.size()),&n,nullptr)&&n==header.size();
    CloseHandle(h);
    return ok&&!std::memcmp(header.data(),"regf",4)&&std::memcmp(header.data()+0xe00,"PocketNT",8)!=0;
}
inline bool value(HKEY h,const Value& want){
    const auto name=reinterpret_cast<const wchar_t*>(want.name.c_str());
    DWORD t=0,n=0;
    if(RegQueryValueExW(h,name,nullptr,&t,nullptr,&n)||t!=want.type||n!=want.data.size())return false;
    std::vector<byte> actual(n);
    return !RegQueryValueExW(h,name,nullptr,&t,actual.data(),&n)&&actual==want.data;
}
inline bool security(HKEY h,const Node& want){
    DWORD n=0;
    constexpr DWORD what=OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION;
    if(RegGetKeySecurity(h,what,nullptr,&n)!=ERROR_INSUFFICIENT_BUFFER)return false;
    std::vector<byte> got(n);
    if(RegGetKeySecurity(h,what,reinterpret_cast<PSECURITY_DESCRIPTOR>(got.data()),&n))return false;
    // Windows can canonicalize offsets: compare SID and ACE bodies, not packing.
    PSECURITY_DESCRIPTOR a=got.data(),b=const_cast<byte*>(want.security.data());
    PSID oa=nullptr,ob=nullptr,ga=nullptr,gb=nullptr;BOOL unused=FALSE,pa=FALSE,pb=FALSE;
    PACL da=nullptr,db=nullptr;
    if(!GetSecurityDescriptorOwner(a,&oa,&unused)||!GetSecurityDescriptorOwner(b,&ob,&unused)||
       !GetSecurityDescriptorGroup(a,&ga,&unused)||!GetSecurityDescriptorGroup(b,&gb,&unused)||
       !oa||!ob||!ga||!gb||!EqualSid(oa,ob)||!EqualSid(ga,gb)||
       !GetSecurityDescriptorDacl(a,&pa,&da,&unused)||!GetSecurityDescriptorDacl(b,&pb,&db,&unused)||pa!=pb||bool(da)!=bool(db))return false;
    if(!da)return true;
    if(da->AceCount!=db->AceCount)return false;
    for(DWORD i=0;i<da->AceCount;++i){void *x=nullptr,*y=nullptr;
        if(!GetAce(da,i,&x)||!GetAce(db,i,&y))return false;
        auto size=static_cast<ACE_HEADER*>(x)->AceSize;
        if(size!=static_cast<ACE_HEADER*>(y)->AceSize||memcmp(x,y,size))return false;
    }
    return true;
}
inline bool verify(HKEY h,const Node& want){
    if(!h)return false;
    wchar_t cls[256]{};DWORD n=ARRAYSIZE(cls),sub=0,vals=0;FILETIME t{};
    if(RegQueryInfoKeyW(h,cls,&n,nullptr,&sub,nullptr,nullptr,&vals,nullptr,nullptr,nullptr,&t))return false;
    if(n!=want.klass.size()||(n&&memcmp(cls,want.klass.data(),n*2))||
       ((u64(t.dwHighDateTime)<<32)|t.dwLowDateTime)!=want.last_write||
       vals!=want.values.size()||sub!=want.children.size()||!security(h,want))return false;
    for(auto& v:want.values)if(!value(h,v))return false;
    for(auto& c:want.children){
        HKEY child=nullptr;
        LONG e=RegOpenKeyExW(h,reinterpret_cast<const wchar_t*>(c.name.c_str()),c.link?REG_OPTION_OPEN_LINK:0,KEY_READ,&child);
        if(e)return false;
        bool ok=verify(child,c);RegCloseKey(child);if(!ok)return false;
    }
    return true;
}
inline void cleanup(const std::wstring& path){for(auto* s:{L"",L".LOG",L".LOG1",L".LOG2"})DeleteFileW((path+s).c_str());}
} // namespace pnt_regf_fixture
