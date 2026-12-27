#include "iso9660.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace pn::optical {

namespace {

u32 read_le32(const u8* p) {
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

u16 read_le16(const u8* p) { return static_cast<u16>(u16(p[0]) | (u16(p[1]) << 8)); }

std::string strip_iso_name(const u8* raw, u8 len) {
    std::string s(reinterpret_cast<const char*>(raw), len);
    // Strip ISO9660 version suffix ";1".
    if (size_t semi = s.find(';'); semi != std::string::npos) s.resize(semi);
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string upper_copy(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}

std::string trim_spaces(const u8* p, size_t n) {
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\0')) --n;
    return std::string(reinterpret_cast<const char*>(p), n);
}

bool parse_dir_entry(const u8* rec, size_t avail, IsoEntry& out, u8& rec_len) {
    if (avail < 34) return false;
    rec_len = rec[0];
    if (rec_len == 0) return false;
    if (rec_len < 34 || rec_len > avail) return false;
    const u8 name_len = rec[32];
    if (33u + name_len > rec_len) return false;
    out.lba = read_le32(rec + 2);
    out.size = read_le32(rec + 10);
    out.is_dir = (rec[25] & 0x02) != 0;
    if (name_len == 1 && (rec[33] == 0x00 || rec[33] == 0x01)) {
        out.name = rec[33] == 0x00 ? "." : "..";
    } else {
        out.name = strip_iso_name(rec + 33, name_len);
    }
    return true;
}

}  // namespace

Iso9660Reader::Iso9660Reader(BlockDevice& dev) : dev_(dev) {}

bool Iso9660Reader::mount() {
    mounted_ = false;
    std::vector<u8> sec(dev_.block_size());
    if (sec.size() < kSectorSize) return false;
    // Primary Volume Descriptor lives at sector 16.
    if (!dev_.read_blocks(16, 1, sec.data())) return false;
    if (sec[0] != 0x01 || std::memcmp(sec.data() + 1, "CD001", 5) != 0 || sec[6] != 0x01) return false;
    const u16 blk = read_le16(sec.data() + 128);
    if (blk < 512 || (blk & (blk - 1)) != 0 || blk > 8192) return false;
    sector_size_ = blk;
    volume_sectors_ = read_le32(sec.data() + 80);
    volume_id_ = trim_spaces(sec.data() + 40, 32);
    u8 root_len = 0;
    if (!parse_dir_entry(sec.data() + 156, 34, root_, root_len) || !root_.is_dir) return false;
    mounted_ = true;
    return true;
}

bool Iso9660Reader::read_dir_record(u32 dir_lba, u32 dir_size, std::vector<IsoEntry>& out) {
    out.clear();
    if (!mounted_ || dir_size == 0 || dir_size > (16u << 20)) return false;
    const u32 num_sectors = (dir_size + sector_size_ - 1) / sector_size_;
    if (volume_sectors_ && (dir_lba >= volume_sectors_ || num_sectors > volume_sectors_ - dir_lba)) return false;
    std::vector<u8> buf(static_cast<size_t>(num_sectors) * sector_size_);
    if (!read_bytes(dev_, u64(dir_lba) * sector_size_, static_cast<u32>(buf.size()), buf.data())) return false;
    // Records do not cross the end of a sector, which may be several logical blocks.
    const size_t sector = std::max(sector_size_, kSectorSize);
    size_t pos = 0;
    while (pos < dir_size) {
        const size_t sec_end = std::min<size_t>(dir_size, ((pos / sector) + 1) * sector);
        if (buf[pos] == 0) {
            pos = sec_end;  // padding to end of sector
            continue;
        }
        IsoEntry e;
        u8 rec_len = 0;
        if (!parse_dir_entry(buf.data() + pos, sec_end - pos, e, rec_len)) return false;
        if (e.name != "." && e.name != "..") out.push_back(std::move(e));
        pos += rec_len;
    }
    return true;
}

bool Iso9660Reader::find_entry(const std::string& path, IsoEntry& out) {
    if (!mounted_) return false;
    IsoEntry cur = root_;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && (path[i] == '/' || path[i] == '\\')) ++i;
        if (i >= path.size()) break;
        size_t j = path.find_first_of("/\\", i);
        const std::string part = upper_copy(path.substr(i, j == std::string::npos ? path.size() - i : j - i));
        i = j == std::string::npos ? path.size() : j + 1;
        if (!cur.is_dir) return false;
        std::vector<IsoEntry> kids;
        if (!read_dir_record(cur.lba, cur.size, kids)) return false;
        bool matched = false;
        for (const IsoEntry& e : kids) {
            if (upper_copy(e.name) == part) {
                cur = e;
                matched = true;
                break;
            }
        }
        if (!matched) return false;
    }
    out = cur;
    return true;
}

bool Iso9660Reader::list_dir(const std::string& path, std::vector<IsoEntry>& out) {
    IsoEntry dir;
    if (!find_entry(path, dir) || !dir.is_dir) return false;
    return read_dir_record(dir.lba, dir.size, out);
}

bool Iso9660Reader::read_file(const IsoEntry& entry, u64 offset, u32 len, void* out, u32& out_read) {
    out_read = 0;
    if (!mounted_ || entry.is_dir || !out) return false;
    if (offset >= entry.size || len == 0) return true;
    const u32 to_read = static_cast<u32>(std::min<u64>(len, entry.size - offset));
    u64 cur_off = offset;
    u32 left = to_read;
    u8* dst = static_cast<u8*>(out);
    std::vector<u8> sec(sector_size_);
    while (left > 0) {
        const u64 lba = u64(entry.lba) + (cur_off / sector_size_);
        const u32 in_sec = static_cast<u32>(cur_off % sector_size_);
        const u32 chunk = std::min<u32>(left, sector_size_ - in_sec);
        if (volume_sectors_ && lba >= volume_sectors_) return false;
        if (!read_bytes(dev_, lba * sector_size_, sector_size_, sec.data())) return false;
        std::memcpy(dst, sec.data() + in_sec, chunk);
        dst += chunk;
        cur_off += chunk;
        left -= chunk;
        out_read += chunk;
    }
    return true;
}

}  // namespace pn::optical
