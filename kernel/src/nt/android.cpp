#include "android.hpp"
#include "../log.hpp"
#include "disc.hpp"

#include <algorithm>
#include <string>

#include "../fs.hpp"
#include "../log.hpp"
#include "../win32k/host.hpp"

namespace pn {

NTSTATUS nas_ioctl(u32 code, u64 in, u32 len, u64 out, u32 capacity, u64& info) {
    if (!in || !out || len < 4 || len > 8192 || (len & 1) || capacity < 4) return st::INVALID_PARAMETER;
    const auto* name = gp<char16_t>(in);
    const char16_t letter = name[0] & ~32;
    auto result = [&](u32 error) {
        *gp<u32>(out) = error;
        info = 4;
        return st::SUCCESS;
    };
    if (letter < 'F' || letter > 'Z' || name[1] != ':') return result(code == 0x222008 ? 1200 : 2250);
    const auto mapping = nas_mapping();
    if (code == 0x222004) {
        if (mapping.empty() || mapping.front() != letter) return result(2250);
        const auto unc = widen(mapping.substr(2));
        size_t n = (unc.size()+1)*2;
        if (capacity < n+4) return result(234);
        memcpy(gp<void>(out+4),unc.c_str(),n);
        *gp<u32>(out) = 0;
        info = n+4;
        return st::SUCCESS;
    }
    if (code == 0x22200c) {
        if (mapping.empty() || mapping.front() != letter) return result(2250);
        len = 4;
    } else if (code == 0x222008) {
        if (!mapping.empty()) return result(85);
        if (len < 16) return result(87);
    } else return st::INVALID_DEVICE_REQUEST;
    const char* control = getenv("POCKETNT_NAS_CONTROL");
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (!control || strlen(control)+1 > sizeof addr.sun_path) return result(1222);
    memcpy(addr.sun_path+1,control,strlen(control));
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return result(1222);
    struct Close { int fd; ~Close(){ close(fd); } } guard{fd};
    struct ucred peer{};
    socklen_t size = sizeof peer;
    timeval timeout{60,0};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
    if (connect(fd,reinterpret_cast<sockaddr*>(&addr),offsetof(sockaddr_un,sun_path)+1+strlen(control)) ||
        getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&size) || peer.uid != getuid()) return result(1222);
    u32 reply = 1222;
    if (send(fd,&len,4,MSG_NOSIGNAL)!=4 || send(fd,name,len,MSG_NOSIGNAL)!=len ||
        recv(fd,&reply,4,MSG_WAITALL)!=4) return result(1222);
    PN_INFO("[nas] %s %c: result %u",code==0x222008?"map":"disconnect",int(letter),reply);
    return result(reply);
}

NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len) {
    if (code != 0x222000) return st::INVALID_DEVICE_REQUEST;
    const std::u16string text(gp<char16_t>(in), in_len / 2);
    const size_t tab = text.find(u'\t');
    if (tab == std::u16string::npos) return st::INVALID_PARAMETER;
    const std::u16string verb = text.substr(0, tab);
    std::string what = narrow(text.substr(tab + 1));
    if (verb == u"menu") return win32k::tell_display("menu ") ? st::SUCCESS : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    if (verb == u"taskbar") {  // where its button for the app's menu is, a number
        if (what.empty() || what.size() > 4 || !std::all_of(what.begin(), what.end(), [](char c) { return c >= '0' && c <= '9'; })) return st::INVALID_PARAMETER;
        return win32k::tell_display("taskbar " + what) ? st::SUCCESS : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }
    if (verb == u"eject") return disc_eject();
    if (verb != u"open" && verb != u"share" && verb != u"mount") return st::INVALID_PARAMETER;
    if (what.compare(0, 7, "http://") != 0 && what.compare(0, 8, "https://") != 0 && what.compare(0, 7, "mailto:") != 0) {
        ResolvedPath rp;
        const NTSTATUS s = resolve_nt_path(dos_to_nt(text.substr(tab + 1)), rp);
        if (verb == u"mount" && (!nt_success(s) || !rp.exists))
            PN_INFO("[disc] mount '%s': status %08x, exists %d, host '%s'", what.c_str(), s, rp.exists, rp.host.c_str());
        if (!nt_success(s)) return s;
        if (!rp.exists) return st::OBJECT_NAME_NOT_FOUND;
        what = rp.host;
        if (verb == u"mount") return disc_mount(what);
    }
    if (std::any_of(what.begin(), what.end(), [](char c) { return c == '\n'; })) return st::INVALID_PARAMETER;
    return win32k::tell_display(narrow(verb) + " " + what) ? st::SUCCESS : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
}

}  // namespace pn
