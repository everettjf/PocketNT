// Read the original LSA's interactive logon-session record, not just the
// virtualized process token. No credentials, private SID text, or changes
// to accounts. The first query may start LSASS; retry only until a real
// record becomes available, never until a mismatch disappears.
#include <windows.h>
#include <ntsecapi.h>
#include <cstdio>

struct Identity {
    alignas(TOKEN_USER) BYTE data[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    TOKEN_STATISTICS stats{};
    DWORD session = 0;
    PSID sid() { return reinterpret_cast<TOKEN_USER*>(data)->User.Sid; }
};

static bool read_identity(HANDLE t, Identity& info) {
    DWORD n = 0;
    return GetTokenInformation(t, TokenUser, info.data, sizeof info.data, &n) && IsValidSid(info.sid()) &&
           GetTokenInformation(t, TokenStatistics, &info.stats, sizeof info.stats, &n) &&
           GetTokenInformation(t, TokenSessionId, &info.session, sizeof info.session, &n);
}

static bool same_luid(const LUID& a, const LUID& b) {
    return a.HighPart == b.HighPart && a.LowPart == b.LowPart;
}

int main() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token)) return 1;
    Identity current;
    PSECURITY_LOGON_SESSION_DATA logon = nullptr;
    for (unsigned i = 0; i < 100; ++i) {
        if (!read_identity(token, current)) break;
        auto status = LsaGetLogonSessionData(&current.stats.AuthenticationId, &logon);
        if (status == 0 && logon && logon->Size >= sizeof(SECURITY_LOGON_SESSION_DATA) &&
            logon->Sid && IsValidSid(logon->Sid)) break;
        if (logon) LsaFreeReturnBuffer(logon);
        logon = nullptr;
        Sleep(100);
    }

    DWORD session = 0;
    bool process = ProcessIdToSessionId(GetCurrentProcessId(), &session) && session == current.session &&
                   current.session != 0 && IsValidSid(current.sid()) &&
                   !IsWellKnownSid(current.sid(), WinLocalSystemSid);
    bool user = process && logon && EqualSid(logon->Sid, current.sid()) &&
                same_luid(logon->LogonId, current.stats.AuthenticationId);
    bool logon_session = user && logon->Session == current.session &&
        (logon->LogonType == Interactive || logon->LogonType == RemoteInteractive ||
         logon->LogonType == CachedInteractive);
    if (logon) LsaFreeReturnBuffer(logon);
    HANDLE duplicate = nullptr;
    Identity copy;
    bool dup = process && DuplicateTokenEx(token, TOKEN_QUERY, nullptr, SecurityImpersonation, TokenImpersonation, &duplicate) &&
        read_identity(duplicate, copy) && EqualSid(current.sid(), copy.sid()) &&
        same_luid(current.stats.AuthenticationId, copy.stats.AuthenticationId) &&
        current.session == copy.session;
    if (duplicate) CloseHandle(duplicate);
    CloseHandle(token);
    std::printf("process token session: %d\n", process);
    std::printf("original LSA user: %d\n", user);
    std::printf("original LSA interactive session: %d\n", logon_session);
    std::printf("duplicate retains user and authentication: %d\n", dup);
    return process && user && logon_session && dup ? 0 : 1;
}
