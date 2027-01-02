// A name and password that a program gives to Windows to keep: for the session, on this computer, and for the user everywhere.
#include <windows.h>
#include <wincred.h>
#include <cstdio>
#include <cstring>

int main() {
    DWORD most[CRED_TYPE_MAXIMUM]{};
    const BOOL types = CredGetSessionTypes(CRED_TYPE_MAXIMUM, most);
    printf("how long the session keeps them: %d, %lu\n", types, most[CRED_TYPE_GENERIC]);
    wchar_t name[] = L"PocketNT's test", user[] = L"somebody";
    char secret[] = "a secret";
    for (DWORD persist = CRED_PERSIST_SESSION; persist <= CRED_PERSIST_ENTERPRISE; ++persist) {
        CREDENTIALW c{}, *back = nullptr;
        c.Type = CRED_TYPE_GENERIC;
        c.TargetName = name;
        c.UserName = user;
        c.CredentialBlob = reinterpret_cast<BYTE *>(secret);
        c.CredentialBlobSize = sizeof secret;
        c.Persist = persist;
        const BOOL kept = CredWriteW(&c, 0);
        printf("%lu: kept %d (%lu)", persist, kept, kept ? 0 : GetLastError());
        const BOOL there = CredReadW(name, CRED_TYPE_GENERIC, 0, &back);
        printf(", there %d, the same %d, for %lu", there, there && back->CredentialBlobSize == sizeof secret && !memcmp(back->CredentialBlob, secret, sizeof secret), there ? back->Persist : 0);
        if (back) CredFree(back);
        printf(", removed %d\n", CredDeleteW(name, CRED_TYPE_GENERIC, 0));
    }
}
