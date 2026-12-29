// Unit test for the opt-in user-mode SPP store (POCKETNT_LOCAL_SPP=1).
// Loads Windows' own slc.dll so the full slc.dll -> sppc.dll -> pntsppc*.dll forwarder chain is exercised.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdint.h>
#include <string.h>

typedef GUID SLID;
typedef PVOID HSLC;

enum SLIDTYPE {
    SL_ID_APPLICATION = 0,
    SL_ID_PRODUCT_SKU = 1,
    SL_ID_LICENSE_FILE = 2,
    SL_ID_LICENSE = 3
};

enum SLDATATYPE {
    SL_DATA_NONE = REG_NONE,
    SL_DATA_SZ = REG_SZ
};

constexpr HRESULT kRightNotConsumed = static_cast<HRESULT>(0xC004F002);
constexpr HRESULT kLicenseFileNotInstalled = static_cast<HRESULT>(0xC004F011);

typedef HRESULT(WINAPI* PFN_SLOpen)(HSLC*);
typedef HRESULT(WINAPI* PFN_SLClose)(HSLC);
typedef HRESULT(WINAPI* PFN_SLInstallLicense)(HSLC, UINT, const BYTE*, SLID*);
typedef HRESULT(WINAPI* PFN_SLUninstallLicense)(HSLC, const SLID*);
typedef HRESULT(WINAPI* PFN_SLGetSLIDList)(HSLC, SLIDTYPE, const SLID*, SLIDTYPE, UINT*, SLID**);
typedef HRESULT(WINAPI* PFN_SLGetLicenseInformation)(HSLC, const SLID*, PCWSTR, SLDATATYPE*, UINT*, PBYTE*);
typedef HRESULT(WINAPI* PFN_SLGetLicensingStatusInformation)(HSLC, const SLID*, const SLID*, LPCWSTR, UINT*, void**);

static void print(const char* s) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    DWORD len = 0;
    while (s[len]) ++len;
    WriteFile(out, s, len, &written, nullptr);
}

static void print_hex(const char* label, uint32_t v) {
    static const char kHex[] = "0123456789ABCDEF";
    char buf[16];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 8; ++i) buf[2 + i] = kHex[(v >> ((7 - i) * 4)) & 0xF];
    buf[10] = '\r';
    buf[11] = '\n';
    buf[12] = '\0';
    print(label);
    print(buf);
}

static bool guid_eq(const GUID& a, const GUID& b) {
    if (a.Data1 != b.Data1 || a.Data2 != b.Data2 || a.Data3 != b.Data3) return false;
    for (int i = 0; i < 8; ++i) {
        if (a.Data4[i] != b.Data4[i]) return false;
    }
    return true;
}

static bool wstr_eq(const wchar_t* a, const wchar_t* b) {
    while (*a && *b && *a == *b) {
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

static int run_tests() {
    HMODULE slc = LoadLibraryW(L"slc.dll");
    if (!slc) {
        print_hex("FAIL LoadLibraryW(slc.dll) err=", GetLastError());
        return 1;
    }

    auto pSLOpen = reinterpret_cast<PFN_SLOpen>(GetProcAddress(slc, "SLOpen"));
    auto pSLClose = reinterpret_cast<PFN_SLClose>(GetProcAddress(slc, "SLClose"));
    auto pSLInstall = reinterpret_cast<PFN_SLInstallLicense>(GetProcAddress(slc, "SLInstallLicense"));
    auto pSLUninstall = reinterpret_cast<PFN_SLUninstallLicense>(GetProcAddress(slc, "SLUninstallLicense"));
    auto pSLGetSLIDList = reinterpret_cast<PFN_SLGetSLIDList>(GetProcAddress(slc, "SLGetSLIDList"));
    auto pSLGetInfo = reinterpret_cast<PFN_SLGetLicenseInformation>(GetProcAddress(slc, "SLGetLicenseInformation"));
    auto pSLGetStatus = reinterpret_cast<PFN_SLGetLicensingStatusInformation>(
        GetProcAddress(slc, "SLGetLicensingStatusInformation"));

    if (!pSLOpen || !pSLClose || !pSLInstall || !pSLUninstall || !pSLGetSLIDList || !pSLGetInfo || !pSLGetStatus) {
        print("FAIL missing slc.dll export\r\n");
        return 2;
    }

    static const SLID kPubId = {0x11223344, 0x5566, 0x7788, {0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01}};
    static const SLID kPrivId = {0x22334455, 0x6677, 0x8899, {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01, 0x02}};
    static const char kXml[] =
        "<rg:licenseGroup>"
        "<r:license licenseId=\"{11223344-5566-7788-99aa-bbccddeeff01}\">"
        "<tm:infoStr name=\"licenseType\">msft:sl/EUL/TEST/PUBLIC</tm:infoStr>"
        "<tm:infoStr name=\"licenseVersion\">2.0</tm:infoStr>"
        "<tm:infoStr name=\"productDescription\">Synthetic Test License</tm:infoStr>"
        "</r:license>"
        "<r:license licenseId=\"{22334455-6677-8899-aabb-ccddeeff0102}\">"
        "<tm:infoStr name=\"licenseType\">msft:sl/EUL/TEST/PRIVATE</tm:infoStr>"
        "</r:license>"
        "</rg:licenseGroup>";
    const UINT kXmlLen = sizeof(kXml) - 1;

    HSLC h = nullptr;
    HRESULT hr = pSLOpen(&h);
    if (hr != S_OK || !h) {
        print_hex("FAIL SLOpen hr=", static_cast<uint32_t>(hr));
        return 3;
    }
    print("PASS SLOpen\r\n");

    if (pSLInstall(nullptr, kXmlLen, reinterpret_cast<const BYTE*>(kXml), const_cast<SLID*>(&kPubId)) != E_INVALIDARG ||
        pSLInstall(h, 0, reinterpret_cast<const BYTE*>(kXml), const_cast<SLID*>(&kPubId)) != E_INVALIDARG ||
        pSLInstall(h, kXmlLen, nullptr, const_cast<SLID*>(&kPubId)) != E_INVALIDARG ||
        pSLInstall(h, kXmlLen, reinterpret_cast<const BYTE*>(kXml), nullptr) != E_INVALIDARG) {
        print("FAIL SLInstallLicense invalid args\r\n");
        return 4;
    }
    print("PASS SLInstallLicense invalid args\r\n");

    SLID installed{};
    hr = pSLInstall(h, kXmlLen, reinterpret_cast<const BYTE*>(kXml), &installed);
    if (hr != S_OK || !guid_eq(installed, kPubId)) {
        print_hex("FAIL SLInstallLicense hr=", static_cast<uint32_t>(hr));
        return 5;
    }
    print("PASS SLInstallLicense\r\n");

    UINT count = 0;
    SLID* ids = nullptr;
    hr = pSLGetSLIDList(h, SL_ID_LICENSE_FILE, &installed, SL_ID_LICENSE, &count, &ids);
    if (hr != S_OK || count != 2 || !ids || !guid_eq(ids[0], kPubId) || !guid_eq(ids[1], kPrivId)) {
        print_hex("FAIL SLGetSLIDList hr=", static_cast<uint32_t>(hr));
        if (ids) LocalFree(ids);
        return 6;
    }
    LocalFree(ids);
    print("PASS SLGetSLIDList\r\n");

    auto check_info = [&](const SLID& id, const wchar_t* key, const wchar_t* want) -> bool {
        SLDATATYPE dt = SL_DATA_NONE;
        UINT cb = 0;
        PBYTE pb = nullptr;
        HRESULT ihr = pSLGetInfo(h, &id, key, &dt, &cb, &pb);
        bool ok = ihr == S_OK && dt == SL_DATA_SZ && pb && wstr_eq(reinterpret_cast<const wchar_t*>(pb), want);
        if (!ok) print_hex("FAIL SLGetLicenseInformation hr=", static_cast<uint32_t>(ihr));
        if (pb) LocalFree(pb);
        return ok;
    };

    if (!check_info(kPubId, L"LicenseType", L"msft:sl/EUL/TEST/PUBLIC") ||
        !check_info(kPubId, L"Version", L"2.0") ||
        !check_info(kPubId, L"Description", L"Synthetic Test License") ||
        !check_info(kPrivId, L"LicenseType", L"msft:sl/EUL/TEST/PRIVATE")) {
        return 7;
    }
    print("PASS SLGetLicenseInformation\r\n");

    UINT scount = 99;
    void* status = nullptr;
    hr = pSLGetStatus(h, nullptr, nullptr, nullptr, &scount, &status);
    if (hr != kRightNotConsumed || scount != 0 || status != nullptr) {
        print_hex("FAIL SLGetLicensingStatusInformation hr=", static_cast<uint32_t>(hr));
        return 8;
    }
    print("PASS SLGetLicensingStatusInformation returned SL_E_RIGHT_NOT_CONSUMED\r\n");

    hr = pSLUninstall(h, &installed);
    if (hr != S_OK) {
        print_hex("FAIL SLUninstallLicense #1 hr=", static_cast<uint32_t>(hr));
        return 9;
    }
    hr = pSLUninstall(h, &installed);
    if (hr != kLicenseFileNotInstalled) {
        print_hex("FAIL SLUninstallLicense #2 hr=", static_cast<uint32_t>(hr));
        return 10;
    }
    print("PASS SLUninstallLicense\r\n");

    hr = pSLClose(h);
    if (hr != S_OK) {
        print_hex("FAIL SLClose hr=", static_cast<uint32_t>(hr));
        return 11;
    }
    print("PASS spplocal\r\n");
    return 0;
}

int main() {
    return run_tests();
}
