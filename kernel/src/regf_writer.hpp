#pragma once
// Standalone candidate serializer, intentionally not wired into NtSaveKeyEx.
// REGF 1.5, with real allocated cells and no PocketNT marks or journal copy.
// A producer must gather a coherent snapshot and enforce backup privileges *before*
// handing it to this writer. It does not read the host registry or modify source hives.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pnt_regf {
using byte = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
constexpr u32 nil = 0xffffffffu;
constexpr size_t limit = 64u * 1024u * 1024u;
struct Value {
    std::u16string name;
    u32 type = 0;
    std::vector<byte> data;
};
struct Node {
    std::u16string name, klass;
    u64 last_write = 0;
    std::vector<byte> security; // exact self-relative descriptor, not an invented ACL
    std::vector<Value> values;
    std::vector<Node> children;
    bool link = false;
    bool volatile_key = false;
};
struct Output {
    std::vector<byte> file;
    std::string error;
    explicit operator bool() const { return error.empty() && !file.empty(); }
};
using Compare = int(*)(std::u16string_view, std::u16string_view);
inline u16 le16(const byte* p) { return p[0] | (u16(p[1]) << 8); }
inline u32 le32(const byte* p) { return le16(p) | (u32(le16(p+2)) << 16); }

// Check bounds before copying security bytes. Preserve the descriptor, including
// opaque ACE payloads. Owner/group aliases (same SID offset) are legal.
// This is not an AccessCheck implementation.
inline bool descriptor_bounded(const std::vector<byte>& s) {
    if (s.size() < 20 || s.size() > 1024*1024 || s[0] != 1) return false;
    const u16 ctl = le16(s.data()+2);
    if (!(ctl & 0x8000)) return false;
    for (u32 i : {4u,8u}) {
        const u32 off=le32(s.data()+i);
        if (!off) continue;
        if (off<20 || off%4 || off>s.size() || s.size()-off<8 ||
            s[off]!=1 || s[off+1]>15 || 8u+4u*s[off+1]>s.size()-off) return false;
    }
    for (u32 i : {12u,16u}) {
        const u32 off=le32(s.data()+i);
        // SACL/DACL not present must have zero offset; present with zero is NULL.
        if (!(ctl & (i==12 ? 0x10 : 0x4)) && off) return false;
        if (!off) continue;
        if (off<20 || off%4 || off>s.size() || s.size()-off<8) return false;
        const u16 size=le16(s.data()+off+2), count=le16(s.data()+off+4);
        if (size<8 || size>s.size()-off) return false;
        size_t at=8;
        for (u32 a=0;a<count;++a) {
            if (size-at<4) return false;
            const u16 n=le16(s.data()+off+at+2);
            if (n<8 || n%4 || n>size-at) return false;
            const byte* ace=s.data()+off+at;
            // Only shapes whose SID boundary is understood are exported.
            // Preserve any opaque application bytes after a valid SID.
            size_t sid=8;
            switch(ace[0]) {
                case 0: case 1: case 2: case 3: case 9: case 10:
                case 13: case 14: case 17: case 18: case 19: case 20: case 21:
                    break;
                case 5: case 6: case 7: case 8: case 11: case 12: case 15: case 16: {
                    if(n<12) return false;
                    const u32 flags=le32(ace+8);
                    if(flags&~3u) return false;
                    sid=12+((flags&1)?16:0)+((flags&2)?16:0);
                    break;
                }
                default: return false;
            }
            if(sid>n || n-sid<8 || ace[sid]!=1 || ace[sid+1]>15 ||
               8u+4u*ace[sid+1]>n-sid) return false;
            at+=n;
        }
    }
    return true;
}

class Writer {
public:
    Writer(Compare cmp, u64 at) : compare_(cmp), time_(at), bytes_(4096,0) {}
    Output run(const Node& root) {
        if (!compare_ || root.volatile_key || root.link) return {{}, "unsupported root"};
        const u32 key=node(root,nil,true,0);
        if (key==nil || !error_.empty()) return {{}, error_.empty()?"invalid tree":error_};
        if (security_order_.empty()) return {{}, "missing security"};
        // Every SK has circular links and a true count of the nodes that use it.
        for (size_t i=0;i<security_order_.size();++i) {
            u32 off=security_order_[i];
            c32(off,4,security_order_[(i+1)%security_order_.size()]);
            c32(off,8,security_order_[(i+security_order_.size()-1)%security_order_.size()]);
        }
        finish_bin();
        raw(0,"regf",4);
        put32(4,1); put32(8,1); put64(12,time_);
        put32(20,1); put32(24,5); put32(28,0); put32(32,1);
        put32(36,key); put32(40,u32(bytes_.size()-4096)); put32(44,1);
        // Registry base block XOR checksum; Windows reserves 0 and all-ones.
        u32 sum=0;
        for (size_t at=0;at<508;at+=4) sum^=le32(bytes_.data()+at);
        if (!sum) sum=1; else if (sum==nil) --sum;
        put32(508,sum);
        return {std::move(bytes_),{}};
    }
private:
    Compare compare_;
    u64 time_;
    std::vector<byte> bytes_;
    std::string error_;
    size_t next_=0, end_=0;
    std::map<std::vector<byte>,std::pair<u32,u32>> security_; // exact bytes -> (cell, count)
    std::vector<u32> security_order_;

    u32 fail(const char* why) {
        if (error_.empty()) error_=why;
        return nil;
    }
    void raw(size_t at,const void* data,size_t n) {
        if (n) std::memcpy(bytes_.data()+at,data,n);
    }
    void put16(size_t at,u16 n) {
        bytes_[at]=byte(n); bytes_[at+1]=byte(n>>8);
    }
    void put32(size_t at,u32 n) {
        put16(at,u16(n)); put16(at+2,u16(n>>16));
    }
    void put64(size_t at,u64 n) {
        put32(at,u32(n));put32(at+4,u32(n>>32));
    }
    static size_t payload(u32 off) { return size_t(off)+4096+4; }
    void c16(u32 off,size_t field,u16 n) { put16(payload(off)+field,n); }
    void c32(u32 off,size_t field,u32 n) { put32(payload(off)+field,n); }
    void c64(u32 off,size_t field,u64 n) { put64(payload(off)+field,n); }
    void craw(u32 off,size_t field,const void* p,size_t n) { raw(payload(off)+field,p,n); }
    void text(u32 off,size_t field,std::u16string_view s) {
        for (size_t i=0;i<s.size();++i) c16(off,field+2*i,u16(s[i]));
    }
    void finish_bin() {
        if (end_>next_) put32(next_,u32(end_-next_));
        next_=end_;
    }
    u32 cell(size_t n) {
        if (!error_.empty()) return nil;
        if (n>limit-4096-32-8) return fail("cell too large");
        const size_t need=(n+4+7)&~size_t(7);
        if (!end_ || need>end_-next_) {
            finish_bin();
            const size_t sz=(32+need+4095)&~size_t(4095);
            const size_t start=bytes_.size();
            if (sz>limit-start) return fail("hive too large");
            bytes_.resize(start+sz,0);
            raw(start,"hbin",4);
            put32(start+4,u32(start-4096)); put32(start+8,u32(sz)); put64(start+20,time_);
            next_=start+32; end_=start+sz;
        }
        const size_t at=next_;
        next_+=need;
        put32(at,u32(0u-u32(need)));
        return u32(at-4096);
    }
    u32 security(const std::vector<byte>& s) {
        if (!descriptor_bounded(s)) return fail("missing or invalid security descriptor");
        if (auto it=security_.find(s);it!=security_.end()) {
            auto& [off,count]=it->second;
            if (count==nil) return fail("security refcount overflow");
            c32(off,12,++count);
            return off;
        }
        u32 off=cell(20+s.size());
        if (off==nil) return off;
        craw(off,0,"sk",2); c32(off,12,1);c32(off,16,u32(s.size()));craw(off,20,s.data(),s.size());
        security_.emplace(s,std::make_pair(off,1));
        security_order_.push_back(off);
        return off;
    }
    bool name_ok(std::u16string_view name,size_t max,bool key) {
        if (name.size()>max || (key&&name.empty())) return false;
        return std::find(name.begin(),name.end(),u'\0')==name.end() &&
               (!key || std::find(name.begin(),name.end(),u'\\')==name.end());
    }
    u32 value(const Value& v) {
        if (!name_ok(v.name,16383,false) || v.data.size()>limit/2) return fail("value exceeds supported bounds");
        const u32 off=cell(0x14+v.name.size()*2);
        if (off==nil) return nil;
        craw(off,0,"vk",2);c16(off,2,u16(v.name.size()*2));c32(off,12,v.type);
        text(off,0x14,v.name);
        if (v.data.size()<=4) {
            c32(off,4,u32(v.data.size())|0x80000000u);
            craw(off,8,v.data.data(),v.data.size());
            return off;
        }
        u32 data=nil;
        if (v.data.size()<=16344) {
            data=cell(v.data.size());
            if (data==nil) return nil;
            craw(data,0,v.data.data(),v.data.size());
        } else {
            const size_t count=(v.data.size()+16343)/16344;
            if (count>65535) return fail("too many big-data segments");
            const u32 list=cell(count*4);
            if (list==nil) return nil;
            for (size_t i=0;i<count;++i) {
                const size_t len=std::min<size_t>(16344,v.data.size()-i*16344);
                 // Windows writes every big-data segment as a full-sized cell, even the final one.
                u32 seg=cell(16344);
                if (seg==nil) return nil;
                craw(seg,0,v.data.data()+i*16344,len);
                c32(list,i*4,seg);
            }
            data=cell(8);
            if (data==nil) return nil;
            craw(data,0,"db",2);c16(data,2,u16(count));c32(data,4,list);
        }
        c32(off,4,u32(v.data.size()));c32(off,8,data);
        return off;
    }
    u32 index(const std::vector<u32>& kids) {
        if (kids.empty()) return nil;
        constexpr size_t block=512;
        std::vector<u32> roots;
        for (size_t i=0;i<kids.size();i+=block) {
            const size_t n=std::min(block,kids.size()-i);
            const u32 li=cell(4+n*4);
            if (li==nil) return nil;
            craw(li,0,"li",2);c16(li,2,u16(n));
            for (size_t j=0;j<n;++j) c32(li,4+j*4,kids[i+j]);
            roots.push_back(li);
        }
        if (roots.size()==1) return roots.front();
        if (roots.size()>65535) return fail("too many subkey leaves");
        const u32 ri=cell(4+roots.size()*4);
        if (ri==nil) return nil;
        craw(ri,0,"ri",2);c16(ri,2,u16(roots.size()));
        for (size_t i=0;i<roots.size();++i) c32(ri,4+i*4,roots[i]);
        return ri;
    }
    u32 node(const Node& n,u32 parent,bool root,unsigned depth) {
        if (depth>256 || !name_ok(n.name,255,true) || n.klass.size()>32767 ||
            n.children.size()>1000000 || n.values.size()>1000000) return fail("key exceeds supported bounds");
        if (n.link && (root || !n.children.empty() || n.values.size()!=1 ||
            compare_(n.values[0].name,u"SymbolicLinkValue") || n.values[0].type!=6 ||
            n.values[0].data.empty() || n.values[0].data.size()%2)) return fail("unrepresentable link");
        u32 key=cell(0x4c+n.name.size()*2);
        if (key==nil) return nil;
        craw(key,0,"nk",2);c16(key,2,(root?0x0c:0)|(n.link?0x10:0));c64(key,4,n.last_write);
        c32(key,0x10,parent);c32(key,0x1c,nil);c32(key,0x20,nil);c32(key,0x28,nil);c32(key,0x30,nil);
        c16(key,0x48,u16(n.name.size()*2));text(key,0x4c,n.name);
        u32 sk=security(n.security);
        if (sk==nil) return nil;
        c32(key,0x2c,sk);
        if (!n.klass.empty()) {
            const u32 cl=cell(n.klass.size()*2);
            if (cl==nil) return nil;
            text(cl,0,n.klass);c32(key,0x30,cl);c16(key,0x4a,u16(n.klass.size()*2));
        }
        // Values preserve insertion order. Reject case-insensitive collisions.
        if (!n.values.empty()) {
            std::vector<const Value*> sorted;
            for (const auto& v:n.values) sorted.push_back(&v);
            std::sort(sorted.begin(),sorted.end(),[&](const Value* a,const Value* b){return compare_(a->name,b->name)<0;});
            for (size_t i=1;i<sorted.size();++i)
                if (compare_(sorted[i-1]->name,sorted[i]->name)==0) return fail("duplicate value name");
            const u32 list=cell(n.values.size()*4);
            if (list==nil) return nil;
            u32 largest_name=0,largest_data=0;
            for (size_t i=0;i<n.values.size();++i) {
                const auto& v=n.values[i];
                const u32 vk=value(v);
                if (vk==nil) return nil;
                c32(list,i*4,vk);largest_name=std::max(largest_name,u32(v.name.size()*2));
                largest_data=std::max(largest_data,u32(v.data.size()));
            }
            c32(key,0x24,u32(n.values.size()));c32(key,0x28,list);
            c32(key,0x3c,largest_name);c32(key,0x40,largest_data);
        }
        // RegSaveKey excludes volatile subtrees. Do not follow symbolic links.
        std::vector<const Node*> sorted;
        for (const auto& k:n.children) if (!k.volatile_key) sorted.push_back(&k);
        std::sort(sorted.begin(),sorted.end(),[&](const Node* a,const Node* b){return compare_(a->name,b->name)<0;});
        std::vector<u32> kids;
        u32 largest_name=0,largest_class=0;
        for (size_t i=0;i<sorted.size();++i) {
            const Node& k=*sorted[i];
            if (i&&compare_(sorted[i-1]->name,k.name)==0) return fail("duplicate key name");
            u32 off=node(k,key,false,depth+1);
            if (off==nil) return nil;
            kids.push_back(off);largest_name=std::max(largest_name,u32(k.name.size()*2));
            largest_class=std::max(largest_class,u32(k.klass.size()*2));
        }
        if (!kids.empty()) {
            const u32 idx=index(kids);
            if (idx==nil) return nil;
            c32(key,0x14,u32(kids.size()));c32(key,0x1c,idx);
            c32(key,0x34,largest_name);c32(key,0x38,largest_class);
        }
        return key;
    }
};
inline Output serialize(const Node& root,Compare cmp,u64 time) { return Writer(cmp,time).run(root); }
} // namespace pnt_regf
