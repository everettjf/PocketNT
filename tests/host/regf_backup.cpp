// Host test for the self-contained REGF writer and exact cell audit.
// No registry APIs or real source files: all trees and malformed images are synthetic.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../kernel/src/hive_backup_cells.hpp"
#include "../../kernel/src/hive_cell.hpp"
#include "../../kernel/src/regf_writer.hpp"

using namespace pnt_regf;
static unsigned pass=0,fail=0;
static void check(bool ok,const char* name){std::printf("%s: %s\n",ok?"PASS":"FAIL",name);ok?++pass:++fail;}
static void set16(std::vector<byte>& v,size_t i,u16 x){v[i]=byte(x);v[i+1]=byte(x>>8);}
static void set32(std::vector<byte>& v,size_t i,u32 x){set16(v,i,u16(x));set16(v,i+2,u16(x>>16));}
static int cmp(std::u16string_view a,std::u16string_view b){
    const auto fold=[](char16_t c){return c>=u'a'&&c<=u'z'?char16_t(c-32):c;};
    for(size_t i=0;i<std::min(a.size(),b.size());++i)if(fold(a[i])!=fold(b[i]))return fold(a[i])<fold(b[i])?-1:1;
    return a.size()==b.size()?0:a.size()<b.size()?-1:1;
}
static std::vector<byte> sd(){
    std::vector<byte> x(48);
    x[0]=1;set16(x,2,0x8004);set32(x,16,20);
    x[20]=2;set16(x,22,28);set16(x,24,1);
    x[28]=0;set16(x,30,20);set32(x,32,0xf003f);
    x[36]=1;x[37]=1;x[43]=5;set32(x,44,18);
    return x;
}
static bool audited(const std::vector<byte>& image){std::vector<u32> cells;return pn::backup_allocated_cells(image.data(),image.size(),cells);}
int main(){
    Node root;root.name=u"Root";root.last_write=132537600000000000ull;root.security=sd();
    std::vector<byte> large(16345);for(size_t i=0;i<large.size();++i)large[i]=byte(i*7+13);
    root.values={{u"large",3,large},{u"inline",4,{1,2,3,4}}};
    for(unsigned i=0;i<600;++i){
        Node child;child.name=u"Key";
        for(int k=5;k>=0;--k)child.name.push_back(char16_t(u'0'+((i>>k*3)&7)));
        child.security=root.security;child.last_write=root.last_write;
        root.children.push_back(std::move(child));
    }
    root.children.back().security[32]=1; // distinct valid DACL mask
    const auto out=serialize(root,cmp,root.last_write);
    check(bool(out),"write real standalone image with 600 children and segmented data");
    if(!out)return 1;
    const auto& f=out.file;
    std::vector<u32> cells;
    check(pn::backup_allocated_cells(f.data(),f.size(),cells)&&!cells.empty(),"valid hbin layout");
    const u32 nkoff=le32(f.data()+36);
    auto cell=[&](u32 at,u32* n=nullptr){return std::binary_search(cells.begin(),cells.end(),at)?pn::hive_cell(f.data(),f.size(),at,n):nullptr;};
    const byte* nk=cell(nkoff);
    check(nk&&nk[0]=='n'&&nk[1]=='k'&&le32(nk+0x14)==600,"root NK and key count");
    if(!nk)return 2;
    check(!cell(nkoff+8),"interior aligned offset not an allocated cell");
    const auto* index=cell(le32(nk+0x1c));
    check(index&&index[0]=='r'&&index[1]=='i'&&le16(index+2)==2,"large subkey index contains two leaves");
    const byte* vl=cell(le32(nk+0x28));
    const byte* vk=vl?cell(le32(vl)):nullptr;
    const byte* db=vk?cell(le32(vk+8)):nullptr;
    check(db&&db[0]=='d'&&db[1]=='b'&&le16(db+2)==2,"big-data cell and exact count");
    if(db){
        const byte* list=cell(le32(db+4));
        u32 a=0,b=0;const byte* p=list?cell(le32(list),&a):nullptr,*q=list?cell(le32(list+4),&b):nullptr;
        check(p&&q&&a>=16344&&b>=16344&&!memcmp(p,large.data(),16344)&&q[0]==large.back(),"last big-data segment allocated full and data bytes exact");
    }
    const u32 skoff=le32(nk+0x2c);const byte* sk=cell(skoff);
    const byte* next=sk?cell(le32(sk+4)):nullptr;
    check(sk&&next&&sk!=next&&le32(sk+12)==600&&le32(next+12)==1&&le32(next+4)==skoff&&le32(next+8)==skoff,
        "two exact descriptors, circular SK chain and refcounts");
    check(sk&&le32(sk+16)==root.security.size()&&!memcmp(sk+20,root.security.data(),root.security.size()),"source descriptor bytes retained");
    auto bad=f;bad[0]='X';check(!audited(bad),"bad base signature rejected");
    bad=f;set32(bad,8,2);check(!audited(bad),"dirty sequence rejected");
    bad=f;bad[508]^=1;check(!audited(bad),"bad base checksum rejected");
    bad=f;set32(bad,4096+4,8);check(!audited(bad),"wrong bin relative offset rejected");
    bad=f;set32(bad,4096+8,8191);check(!audited(bad),"misaligned bin rejected");
    bad=f;set32(bad,nkoff+4096,0x80000000);check(!audited(bad),"INT32_MIN cell rejected");
    bad=f;set32(bad,nkoff+4096,0);check(!audited(bad),"zero cell rejected");
    bad=f;set32(bad,nkoff+4096,0xffff0000);check(!audited(bad),"cell crossing its bin rejected");
    bad=f;bad.resize(bad.size()-1);check(!audited(bad),"truncated hbin rejected");
    Node n=root;n.security[37]=15;check(!serialize(n,cmp,n.last_write),"truncated ACE SID rejected");
    n=root;n.security[28]=0xff;check(!serialize(n,cmp,n.last_write),"unknown ACE shape fails closed");
    n=root;n.children.push_back(n.children.front());check(!serialize(n,cmp,n.last_write),"case duplicate child rejected");
    n=root;n.values[1].name=u"LARGE";check(!serialize(n,cmp,n.last_write),"case duplicate value rejected");
    std::printf("TOTAL pass=%u fail=%u\n",pass,fail);
    return fail?1:0;
}
