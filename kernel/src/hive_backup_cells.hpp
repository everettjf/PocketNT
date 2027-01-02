#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

// A backup cannot silently omit an invalid reference, even if ordinary queries
// have already tolerated it. Audit allocated cell boundaries once per source
// hive; the ordinary lazy registry reader remains unchanged.
namespace pn {
inline uint32_t backup_u32(const uint8_t* p) {
    uint32_t n;
    std::memcpy(&n,p,4);
    return n;
}
inline bool backup_allocated_cells(const uint8_t* b,uint64_t size,std::vector<uint32_t>& out) {
    out.clear();
    if (!b || size<0x2000 || std::memcmp(b,"regf",4)) return false;
    const uint32_t bins=backup_u32(b+40);
    // The backup writer has its own smaller output limit. Bound this audit too.
    if (!bins || (bins&4095) || uint64_t(bins)+4096>size || bins>(256u<<20)) return false;
    if (backup_u32(b+4)!=backup_u32(b+8)) return false; // unapplied source recovery log
    uint32_t checksum=0;
    for(uint32_t at=0;at<508;at+=4)checksum^=backup_u32(b+at);
    if(!checksum)checksum=1;else if(checksum==0xffffffffu)--checksum;
    if(backup_u32(b+508)!=checksum)return false;
    uint64_t bin=4096,end=4096ull+bins;
    while (bin<end) {
        if (end-bin<32 || std::memcmp(b+bin,"hbin",4) || backup_u32(b+bin+4)!=bin-4096) return false;
        const uint32_t span=backup_u32(b+bin+8);
        if (span<4096 || (span&4095) || span>end-bin) return false;
        uint64_t at=bin+32, stop=bin+span;
        while (at<stop) {
            if (stop-at<4) return false;
            const uint32_t raw=backup_u32(b+at);
            if (!raw || raw==0x80000000u) return false;
            const bool used=(raw&0x80000000u)!=0;
            const uint32_t len=used?0u-raw:raw;
            if (len<8 || (len&7) || len>stop-at) return false;
            if (used) {
                if(out.size()>=(8u<<20))return false;
                out.push_back(uint32_t(at-4096));
            }
            at+=len;
        }
        bin=stop;
    }
    return bin==end;
}
} // namespace pn
