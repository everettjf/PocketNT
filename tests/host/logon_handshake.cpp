// Host-only regression for the exact interactive-helper outcome reducer and
// environment. No processes are created or elevated, only synthetic records.
#include "../../kernel/src/win32k/logon_handshake.hpp"
#include <cstdlib>
#include <cstdio>
using namespace pn::win32k;
int main() {
    unsigned pass = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) { std::fprintf(stderr,"FAIL %s\n",name); std::exit(1); }
        ++pass;
    };
    check(accepts_logon_ready(true,true,804,804), "exact helper ready");
    check(!accepts_logon_ready(false,true,804,804), "truncated ready");
    check(!accepts_logon_ready(true,false,804,804), "wrong ready magic");
    check(!accepts_logon_ready(true,true,812,804), "wrong helper TID");
    check(!accepts_logon_ready(true,true,0,0), "empty record");
    auto ok = InteractiveLogonOutcome::succeeded;
    auto failed = InteractiveLogonOutcome::failed;
    check(logon_outcome(true,true,true,0)==ok, "genuine zero exit");
    check(logon_outcome(false,true,true,0)==failed, "no ready or failed resume");
    check(logon_outcome(true,false,true,0)==failed, "missing/truncated/timed-out exit");
    check(logon_outcome(true,true,false,0)==failed, "wrong exit magic");
    check(logon_outcome(true,true,true,0xc000006d)==failed, "real authentication denied");
    check(logon_outcome(true,true,true,0x103)==failed, "nonterminal NT status");
    check(logon_outcome(true,true,true,1)==failed, "nonzero Windows exit");
    auto env=interactive_logon_environment();
    check(env.size()>2 && env.back()==0 && env[env.size()-2]==0, "double-NUL environment");
    check(env.find(u"Path=C:\\Windows\\System32;C:\\Windows")!=env.npos, "fixed system DLL search roots");
    check(env.find(u"C:\\Users\\user")==env.npos, "no ordinary profile path");
    check(env.find(u"USERPROFILE=C:\\Windows\\System32\\config\\systemprofile")!=env.npos, "system profile only");
    std::printf("interactive logon handshake: %u/%u\n",pass,pass);
}
