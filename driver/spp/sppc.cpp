// pntsppc.dll: experimental clean-room user-mode Software Licensing Client (sppc.dll) replacement.
//
// When enabled via POCKETNT_LOCAL_SPP=1 (kernel/src/fs.cpp), Windows' own slc.dll forwards
// license installation and metadata queries here instead of invoking sppsvc.exe (which relies
// on Windows kernel Warbird transitions). Activation status is never forged:
// SLGetLicensingStatusInformation always returns SL_E_RIGHT_NOT_CONSUMED (0xC004F002).
//
// Stored license files live under:
//   <SystemDirectory>\spp\store\2.0\licenses\{UPPERCASE-GUID}.xrm-ms

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <limits.h>
#include <stdint.h>
#include <string.h>

typedef GUID SLID;
typedef PVOID HSLC;

typedef enum _PNT_SLIDTYPE {
    SL_ID_APPLICATION = 0,
    SL_ID_PRODUCT_SKU = 1,
    SL_ID_LICENSE_FILE = 2,
    SL_ID_LICENSE = 3,
    SL_ID_PKEY = 4,
    SL_ID_ALL_LICENSES = 5,
    SL_ID_ALL_LICENSE_FILES = 6,
    SL_ID_STORE_TOKEN = 7,
    SL_ID_LAST = 8
} SLIDTYPE;

typedef enum _PNT_SLDATATYPE {
    SL_DATA_NONE = REG_NONE,
    SL_DATA_SZ = REG_SZ,
    SL_DATA_BINARY = REG_BINARY,
    SL_DATA_DWORD = REG_DWORD
} SLDATATYPE;

namespace {

constexpr HRESULT kRightNotConsumed = static_cast<HRESULT>(0xC004F002);
constexpr HRESULT kLicenseFileNotInstalled = static_cast<HRESULT>(0xC004F011);
constexpr HRESULT kValueNotFound = static_cast<HRESULT>(0xC004F012);
constexpr HRESULT kNotSupported = static_cast<HRESULT>(0xC004F016);
constexpr HRESULT kInvalidLicense = static_cast<HRESULT>(0xC004F01F);

HRESULT hresult_from_last_error() {
    DWORD e = GetLastError();
    return e ? HRESULT_FROM_WIN32(e) : E_FAIL;
}

bool is_ascii_space(BYTE c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

char ascii_tolower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

int hex_digit(BYTE c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_hex_run(const BYTE* s, size_t n, uint32_t* out) {
    uint32_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        int d = hex_digit(s[i]);
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    *out = v;
    return true;
}

// Parses exactly 36 ASCII characters: XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX
bool parse_guid_36(const BYTE* s, GUID* out) {
    if (s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') return false;
    uint32_t d1 = 0, d2 = 0, d3 = 0;
    if (!parse_hex_run(s + 0, 8, &d1)) return false;
    if (!parse_hex_run(s + 9, 4, &d2)) return false;
    if (!parse_hex_run(s + 14, 4, &d3)) return false;
    out->Data1 = d1;
    out->Data2 = static_cast<unsigned short>(d2);
    out->Data3 = static_cast<unsigned short>(d3);

    static const size_t kOffsets[8] = {19, 21, 24, 26, 28, 30, 32, 34};
    for (int i = 0; i < 8; ++i) {
        int hi = hex_digit(s[kOffsets[i]]);
        int lo = hex_digit(s[kOffsets[i] + 1]);
        if (hi < 0 || lo < 0) return false;
        out->Data4[i] = static_cast<unsigned char>((hi << 4) | lo);
    }
    return true;
}

template <typename CharT>
void format_guid_generic(const SLID* id, CharT* out) {
    static const char kHex[] = "0123456789ABCDEF";
    size_t p = 0;
    auto put_byte = [&](unsigned int b) {
        out[p++] = static_cast<CharT>(kHex[(b >> 4) & 0xF]);
        out[p++] = static_cast<CharT>(kHex[b & 0xF]);
    };
    auto put_hex32 = [&](uint32_t v) {
        for (int s = 28; s >= 0; s -= 4)
            out[p++] = static_cast<CharT>(kHex[(v >> s) & 0xF]);
    };
    auto put_hex16 = [&](uint16_t v) {
        for (int s = 12; s >= 0; s -= 4)
            out[p++] = static_cast<CharT>(kHex[(v >> s) & 0xF]);
    };
    out[p++] = static_cast<CharT>('{');
    put_hex32(id->Data1);
    out[p++] = static_cast<CharT>('-');
    put_hex16(id->Data2);
    out[p++] = static_cast<CharT>('-');
    put_hex16(id->Data3);
    out[p++] = static_cast<CharT>('-');
    put_byte(id->Data4[0]);
    put_byte(id->Data4[1]);
    out[p++] = static_cast<CharT>('-');
    for (int i = 2; i < 8; ++i) put_byte(id->Data4[i]);
    out[p++] = static_cast<CharT>('}');
    out[p] = static_cast<CharT>(0);
}

void format_guid_w(const SLID* id, wchar_t out[39]) { format_guid_generic(id, out); }
void format_guid_a(const SLID* id, char out[39]) { format_guid_generic(id, out); }

HRESULT find_license_id(UINT size, const BYTE* blob, UINT* offset, SLID* id) {
    static const char kAttr[] = "licenseId";
    constexpr size_t kAttrLen = sizeof(kAttr) - 1;

    for (UINT i = *offset; i + kAttrLen < size; ++i) {
        if (memcmp(blob + i, kAttr, kAttrLen) != 0) continue;

        UINT j = i + static_cast<UINT>(kAttrLen);
        while (j < size && is_ascii_space(blob[j])) ++j;
        if (j >= size || blob[j++] != '=') continue;
        while (j < size && is_ascii_space(blob[j])) ++j;
        if (j >= size || (blob[j] != '\'' && blob[j] != '"')) continue;

        BYTE quote = blob[j++];
        const BYTE* guid_start = nullptr;
        UINT next_offset = 0;

        if (j < size && blob[j] == '{') {
            if (size - j < 39 || blob[j + 38] != quote) continue;
            guid_start = blob + j + 1;
            next_offset = j + 39;
        } else {
            if (size - j < 37 || blob[j + 36] != quote) continue;
            guid_start = blob + j;
            next_offset = j + 37;
        }

        if (!parse_guid_36(guid_start, id)) return E_INVALIDARG;
        *offset = next_offset;
        return S_OK;
    }

    return kValueNotFound;
}

const BYTE* find_bytes(const BYTE* start, const BYTE* end, const char* needle) {
    size_t nlen = strlen(needle);
    if (nlen > static_cast<size_t>(end - start)) return nullptr;
    const BYTE* limit = end - nlen;
    for (const BYTE* p = start; p <= limit; ++p) {
        if (memcmp(p, needle, nlen) == 0) return p;
    }
    return nullptr;
}

const BYTE* find_bytes_i(const BYTE* start, const BYTE* end, const char* needle) {
    size_t nlen = strlen(needle);
    if (nlen > static_cast<size_t>(end - start)) return nullptr;
    const BYTE* limit = end - nlen;
    for (const BYTE* p = start; p <= limit; ++p) {
        size_t i = 0;
        for (; i < nlen; ++i) {
            if (ascii_tolower(static_cast<char>(p[i])) != ascii_tolower(needle[i])) break;
        }
        if (i == nlen) return p;
    }
    return nullptr;
}

const BYTE* find_license_element(UINT size, const BYTE* blob, const SLID* id, const BYTE** out_end) {
    const BYTE* limit = blob + size;
    const BYTE* start = blob;
    char guid[39];
    format_guid_a(id, guid);

    while ((start = find_bytes(start, limit, "<r:license")) != nullptr) {
        const BYTE* tag_end = find_bytes(start, limit, ">");
        if (!tag_end) break;
        if (find_bytes_i(start, tag_end, guid) != nullptr) {
            const BYTE* close = find_bytes(tag_end + 1, limit, "</r:license>");
            if (!close) return nullptr;
            *out_end = close;
            return tag_end + 1;
        }
        start = tag_end + 1;
    }
    return nullptr;
}

HRESULT find_license_value(UINT size, const BYTE* blob, const SLID* id, const char* field,
                           const BYTE** out_value, UINT* out_size) {
    const BYTE* license_end = nullptr;
    const BYTE* start = find_license_element(size, blob, id, &license_end);
    if (!start) return kValueNotFound;

    char attr[80];
    const char prefix[] = "name=\"";
    size_t plen = sizeof(prefix) - 1;
    size_t flen = strlen(field);
    if (plen + flen + 2 > sizeof(attr)) return E_INVALIDARG;
    memcpy(attr, prefix, plen);
    memcpy(attr + plen, field, flen);
    attr[plen + flen] = '"';
    attr[plen + flen + 1] = '\0';

    start = find_bytes(start, license_end, attr);
    if (!start) return kValueNotFound;
    start = find_bytes(start, license_end, ">");
    if (!start) return kInvalidLicense;
    ++start;
    const BYTE* end = find_bytes(start, license_end, "<");
    if (!end) return kInvalidLicense;

    *out_value = start;
    *out_size = static_cast<UINT>(end - start);
    return S_OK;
}

size_t wlen_of(const wchar_t* s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}

HRESULT append_wstr(wchar_t* dst, size_t cap, const wchar_t* suffix) {
    size_t a = wlen_of(dst);
    size_t b = wlen_of(suffix);
    if (a + b >= cap) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    memcpy(dst + a, suffix, (b + 1) * sizeof(wchar_t));
    return S_OK;
}

HRESULT ensure_subdir(wchar_t* path, size_t cap, const wchar_t* suffix) {
    HRESULT hr = append_wstr(path, cap, suffix);
    if (FAILED(hr)) return hr;
    if (CreateDirectoryW(path, nullptr)) return S_OK;
    DWORD err = GetLastError();
    return (err == ERROR_ALREADY_EXISTS) ? S_OK : HRESULT_FROM_WIN32(err);
}

HRESULT get_license_path(const SLID* id, wchar_t path[MAX_PATH]) {
    UINT len = GetSystemDirectoryW(path, MAX_PATH);
    if (!len) return hresult_from_last_error();
    wchar_t guid[39];
    format_guid_w(id, guid);

    HRESULT hr = append_wstr(path, MAX_PATH, L"\\spp\\store\\2.0\\licenses\\");
    if (FAILED(hr)) return hr;
    hr = append_wstr(path, MAX_PATH, guid);
    if (FAILED(hr)) return hr;
    return append_wstr(path, MAX_PATH, L".xrm-ms");
}

HRESULT read_file_bytes(const wchar_t* path, BYTE** out_blob, UINT* out_size) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return hresult_from_last_error();

    LARGE_INTEGER fsize{};
    if (!GetFileSizeEx(file, &fsize)) {
        HRESULT hr = hresult_from_last_error();
        CloseHandle(file);
        return hr;
    }
    if (fsize.QuadPart <= 0 || fsize.QuadPart > UINT_MAX) {
        CloseHandle(file);
        return kInvalidLicense;
    }

    BYTE* blob = static_cast<BYTE*>(HeapAlloc(GetProcessHeap(), 0, static_cast<SIZE_T>(fsize.LowPart)));
    if (!blob) {
        CloseHandle(file);
        return E_OUTOFMEMORY;
    }

    DWORD read = 0;
    if (!ReadFile(file, blob, fsize.LowPart, &read, nullptr) || read != fsize.LowPart) {
        HRESULT hr = hresult_from_last_error();
        if (SUCCEEDED(hr)) hr = HRESULT_FROM_WIN32(ERROR_READ_FAULT);
        HeapFree(GetProcessHeap(), 0, blob);
        CloseHandle(file);
        return hr;
    }
    CloseHandle(file);

    *out_blob = blob;
    *out_size = read;
    return S_OK;
}

HRESULT store_license_file(UINT size, const BYTE* blob, const SLID* id) {
    wchar_t dir[MAX_PATH];
    UINT len = GetSystemDirectoryW(dir, MAX_PATH);
    if (!len) return hresult_from_last_error();

    HRESULT hr = ensure_subdir(dir, MAX_PATH, L"\\spp");
    if (FAILED(hr)) return hr;
    hr = ensure_subdir(dir, MAX_PATH, L"\\store");
    if (FAILED(hr)) return hr;
    hr = ensure_subdir(dir, MAX_PATH, L"\\2.0");
    if (FAILED(hr)) return hr;
    hr = ensure_subdir(dir, MAX_PATH, L"\\licenses");
    if (FAILED(hr)) return hr;

    wchar_t target[MAX_PATH];
    hr = get_license_path(id, target);
    if (FAILED(hr)) return hr;

    wchar_t tmp[MAX_PATH];
    if (!GetTempFileNameW(dir, L"slc", 0, tmp)) return hresult_from_last_error();

    HANDLE file = CreateFileW(tmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        DeleteFileW(tmp);
        return HRESULT_FROM_WIN32(err);
    }

    DWORD written = 0;
    if (!WriteFile(file, blob, size, &written, nullptr) || written != size || !FlushFileBuffers(file)) {
        DWORD err = GetLastError();
        if (!err) err = ERROR_WRITE_FAULT;
        CloseHandle(file);
        DeleteFileW(tmp);
        return HRESULT_FROM_WIN32(err);
    }
    CloseHandle(file);

    if (!MoveFileExW(tmp, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD err = GetLastError();
        DeleteFileW(tmp);
        return HRESULT_FROM_WIN32(err);
    }
    return S_OK;
}

HRESULT load_license_blob(const SLID* id, BYTE** out_blob, UINT* out_size) {
    wchar_t path[MAX_PATH];
    HRESULT hr = get_license_path(id, path);
    if (FAILED(hr)) return hr;

    hr = read_file_bytes(path, out_blob, out_size);
    if (SUCCEEDED(hr)) {
        const BYTE* end = nullptr;
        if (find_license_element(*out_size, *out_blob, id, &end) != nullptr) return S_OK;
        HeapFree(GetProcessHeap(), 0, *out_blob);
        *out_blob = nullptr;
        *out_size = 0;
    } else if (HRESULT_CODE(hr) != ERROR_FILE_NOT_FOUND && HRESULT_CODE(hr) != ERROR_PATH_NOT_FOUND) {
        return hr;
    }

    wchar_t search[MAX_PATH];
    UINT len = GetSystemDirectoryW(search, MAX_PATH);
    if (!len) return hresult_from_last_error();
    hr = append_wstr(search, MAX_PATH, L"\\spp\\store\\2.0\\licenses\\*.xrm-ms");
    if (FAILED(hr)) return hr;

    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW(search, &fd);
    if (find == INVALID_HANDLE_VALUE) return kValueNotFound;

    size_t base_len = wlen_of(search) - (sizeof("*.xrm-ms") - 1);
    search[base_len] = 0;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        size_t flen = wlen_of(fd.cFileName);
        if (base_len + flen >= MAX_PATH) continue;
        memcpy(search + base_len, fd.cFileName, (flen + 1) * sizeof(wchar_t));
        if (FAILED(read_file_bytes(search, out_blob, out_size))) continue;
        const BYTE* end = nullptr;
        if (find_license_element(*out_size, *out_blob, id, &end) != nullptr) {
            FindClose(find);
            return S_OK;
        }
        HeapFree(GetProcessHeap(), 0, *out_blob);
        *out_blob = nullptr;
        *out_size = 0;
    } while (FindNextFileW(find, &fd));

    FindClose(find);
    return kValueNotFound;
}

bool eq_wstr(const wchar_t* a, const wchar_t* b) {
    while (*a && *b && *a == *b) {
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(hinst);
    return TRUE;
}

extern "C" {

// ---- Implemented user-mode licensing store APIs ----

HRESULT WINAPI PntSLOpen(HSLC* phSLC) {
    if (!phSLC) return E_INVALIDARG;
    *phSLC = reinterpret_cast<HSLC>(static_cast<ULONG_PTR>(0xdeadbeef));
    return S_OK;
}

HRESULT WINAPI PntSLClose(HSLC hSLC) {
    (void)hSLC;
    return S_OK;
}

HRESULT WINAPI PntSLPersistApplicationPolicies(const SLID* pAppId, const SLID* pProductSkuId, DWORD dwFlags) {
    (void)pProductSkuId;
    (void)dwFlags;
    return pAppId ? S_OK : E_INVALIDARG;
}

HRESULT WINAPI PntSLGetLicensingStatusInformation(HSLC hSLC, const SLID* pAppId, const SLID* pProductSkuId,
                                                  LPCWSTR pwszRightName, UINT* pnStatusCount,
                                                  void** ppLicensingStatus) {
    (void)hSLC;
    (void)pAppId;
    (void)pProductSkuId;
    (void)pwszRightName;
    if (pnStatusCount) *pnStatusCount = 0;
    if (ppLicensingStatus) *ppLicensingStatus = nullptr;
    return kRightNotConsumed;
}

HRESULT WINAPI PntSLInstallLicense(HSLC hSLC, UINT cbLicenseBlob, const BYTE* pbLicenseBlob, SLID* pLicenseFileId) {
    if (!hSLC || !cbLicenseBlob || !pbLicenseBlob || !pLicenseFileId) return E_INVALIDARG;

    SLID id{};
    UINT offset = 0;
    HRESULT hr = find_license_id(cbLicenseBlob, pbLicenseBlob, &offset, &id);
    if (hr == kValueNotFound) hr = kInvalidLicense;
    if (SUCCEEDED(hr)) hr = store_license_file(cbLicenseBlob, pbLicenseBlob, &id);
    if (SUCCEEDED(hr)) *pLicenseFileId = id;
    return hr;
}

HRESULT WINAPI PntSLUninstallLicense(HSLC hSLC, const SLID* pLicenseFileId) {
    if (!hSLC || !pLicenseFileId) return E_INVALIDARG;

    wchar_t path[MAX_PATH];
    HRESULT hr = get_license_path(pLicenseFileId, path);
    if (SUCCEEDED(hr) && !DeleteFileW(path)) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            hr = kLicenseFileNotInstalled;
        else
            hr = HRESULT_FROM_WIN32(err);
    }
    return hr;
}

HRESULT WINAPI PntSLGetSLIDList(HSLC hSLC, SLIDTYPE eQueryIdType, const SLID* pQueryId,
                                SLIDTYPE eReturnIdType, UINT* pnReturnIds, SLID** ppReturnIds) {
    if (!hSLC || static_cast<unsigned>(eQueryIdType) >= SL_ID_LAST ||
        static_cast<unsigned>(eReturnIdType) >= SL_ID_LAST || !pnReturnIds || !ppReturnIds) {
        return E_INVALIDARG;
    }
    *pnReturnIds = 0;
    *ppReturnIds = nullptr;

    if (eQueryIdType != SL_ID_LICENSE_FILE || !pQueryId || eReturnIdType != SL_ID_LICENSE) {
        return kNotSupported;
    }

    wchar_t path[MAX_PATH];
    HRESULT hr = get_license_path(pQueryId, path);
    if (FAILED(hr)) return hr;

    BYTE* blob = nullptr;
    UINT blob_size = 0;
    hr = read_file_bytes(path, &blob, &blob_size);
    if (FAILED(hr)) {
        if (HRESULT_CODE(hr) == ERROR_FILE_NOT_FOUND || HRESULT_CODE(hr) == ERROR_PATH_NOT_FOUND)
            hr = kLicenseFileNotInstalled;
        return hr;
    }

    UINT offset = 0;
    UINT count = 0;
    SLID parsed{};
    while (true) {
        hr = find_license_id(blob_size, blob, &offset, &parsed);
        if (hr == kValueNotFound) break;
        if (FAILED(hr)) {
            HeapFree(GetProcessHeap(), 0, blob);
            return hr;
        }
        ++count;
    }

    if (!count) {
        HeapFree(GetProcessHeap(), 0, blob);
        return kValueNotFound;
    }

    SLID* list = static_cast<SLID*>(LocalAlloc(LMEM_FIXED, static_cast<SIZE_T>(count) * sizeof(SLID)));
    if (!list) {
        HeapFree(GetProcessHeap(), 0, blob);
        return E_OUTOFMEMORY;
    }

    offset = 0;
    for (UINT i = 0; i < count; ++i) find_license_id(blob_size, blob, &offset, list + i);
    HeapFree(GetProcessHeap(), 0, blob);

    *pnReturnIds = count;
    *ppReturnIds = list;
    return S_OK;
}

HRESULT WINAPI PntSLGetLicenseInformation(HSLC hSLC, const SLID* pSllId, PCWSTR pwszValueName,
                                          SLDATATYPE* peDataType, UINT* pcbValue, PBYTE* ppbValue) {
    if (!hSLC || !pSllId || !pwszValueName || !pcbValue || !ppbValue) return E_INVALIDARG;
    if (peDataType) *peDataType = SL_DATA_NONE;
    *pcbValue = 0;
    *ppbValue = nullptr;

    const char* field = nullptr;
    const bool want_desc = eq_wstr(pwszValueName, L"Description");
    if (eq_wstr(pwszValueName, L"LicenseType"))
        field = "licenseType";
    else if (eq_wstr(pwszValueName, L"Version"))
        field = "licenseVersion";
    else if (want_desc)
        field = "description";
    else
        return kValueNotFound;

    BYTE* blob = nullptr;
    UINT blob_size = 0;
    HRESULT hr = load_license_blob(pSllId, &blob, &blob_size);
    if (FAILED(hr)) return hr;

    const BYTE* data = nullptr;
    UINT data_size = 0;
    hr = find_license_value(blob_size, blob, pSllId, field, &data, &data_size);
    if (hr == kValueNotFound && want_desc)
        hr = find_license_value(blob_size, blob, pSllId, "productDescription", &data, &data_size);
    if (FAILED(hr)) {
        HeapFree(GetProcessHeap(), 0, blob);
        return hr;
    }

    if (data_size > static_cast<UINT>(INT_MAX)) {
        HeapFree(GetProcessHeap(), 0, blob);
        return kInvalidLicense;
    }

    int wlen = data_size ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                               reinterpret_cast<const char*>(data),
                                               static_cast<int>(data_size), nullptr, 0)
                         : 0;
    if (data_size && wlen <= 0) {
        hr = hresult_from_last_error();
        HeapFree(GetProcessHeap(), 0, blob);
        return hr;
    }

    wchar_t* str = static_cast<wchar_t*>(LocalAlloc(LMEM_FIXED, static_cast<SIZE_T>(wlen + 1) * sizeof(wchar_t)));
    if (!str) {
        HeapFree(GetProcessHeap(), 0, blob);
        return E_OUTOFMEMORY;
    }
    if (wlen > 0) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            reinterpret_cast<const char*>(data),
                            static_cast<int>(data_size), str, wlen);
    }
    str[wlen] = 0;
    HeapFree(GetProcessHeap(), 0, blob);

    if (peDataType) *peDataType = SL_DATA_SZ;
    *pcbValue = static_cast<UINT>(wlen + 1) * sizeof(wchar_t);
    *ppbValue = reinterpret_cast<PBYTE>(str);
    return S_OK;
}

// ---- Unsupported exports (return SL_E_NOT_SUPPORTED without forging success) ----

#define PNT_STUB_RET(name) return kNotSupported

HRESULT WINAPI PntSLCallServer(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5, PVOID a6) { PNT_STUB_RET(SLCallServer); }
HRESULT WINAPI PntSLConsumeRight(HSLC h, const SLID* a, const SLID* p, PCWSTR r, PVOID rev) { PNT_STUB_RET(SLConsumeRight); }
HRESULT WINAPI PntSLDepositMigrationBlob(HANDLE h) { PNT_STUB_RET(SLDepositMigrationBlob); }
HRESULT WINAPI PntSLDepositOfflineConfirmationId(HSLC h, const SLID* s, PCWSTR iid, PCWSTR cid) { PNT_STUB_RET(SLDepositOfflineConfirmationId); }
HRESULT WINAPI PntSLDepositOfflineConfirmationIdEx(HSLC h, const SLID* s, DWORD f, PCWSTR iid, PCWSTR cid) { PNT_STUB_RET(SLDepositOfflineConfirmationIdEx); }
HRESULT WINAPI PntSLDepositStoreToken(HSLC h, UINT cb, const BYTE* pb) { PNT_STUB_RET(SLDepositStoreToken); }
HRESULT WINAPI PntSLFireEvent(HSLC h, PCWSTR e, const SLID* a) { PNT_STUB_RET(SLFireEvent); }
HRESULT WINAPI PntSLGatherMigrationBlob(BOOL b, LPCWSTR p, HANDLE h) { PNT_STUB_RET(SLGatherMigrationBlob); }
HRESULT WINAPI PntSLGatherMigrationBlobEx(DWORD f, LPCWSTR p, HANDLE h) { PNT_STUB_RET(SLGatherMigrationBlobEx); }
HRESULT WINAPI PntSLGenerateOfflineInstallationId(HSLC h, const SLID* s, PWSTR* iid) { PNT_STUB_RET(SLGenerateOfflineInstallationId); }
HRESULT WINAPI PntSLGenerateOfflineInstallationIdEx(HSLC h, const SLID* s, DWORD f, PWSTR* iid) { PNT_STUB_RET(SLGenerateOfflineInstallationIdEx); }
HRESULT WINAPI PntSLGetActiveLicenseInfo(HSLC h, const SLID* s, UINT* n, void** info) { PNT_STUB_RET(SLGetActiveLicenseInfo); }
HRESULT WINAPI PntSLGetApplicationInformation(HSLC h, const SLID* a, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetApplicationInformation); }
HRESULT WINAPI PntSLGetApplicationPolicy(void* c, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetApplicationPolicy); }
HRESULT WINAPI PntSLGetAuthenticationResult(HSLC h, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetAuthenticationResult); }
HRESULT WINAPI PntSLGetEncryptedPIDEx(HSLC h, const SLID* s, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetEncryptedPIDEx); }
HRESULT WINAPI PntSLGetGenuineInformation(const SLID* q, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetGenuineInformation); }
HRESULT WINAPI PntSLGetInstalledProductKeyIds(HSLC h, const SLID* s, UINT* n, SLID** ids) { PNT_STUB_RET(SLGetInstalledProductKeyIds); }
HRESULT WINAPI PntSLGetLicense(HSLC h, const SLID* id, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetLicense); }
HRESULT WINAPI PntSLGetLicenseFileId(HSLC h, UINT cb, const BYTE* pb, SLID* id) { PNT_STUB_RET(SLGetLicenseFileId); }
HRESULT WINAPI PntSLGetPKeyId(HSLC h, PCWSTR alg, PCWSTR key, UINT cb, const BYTE* pb, SLID* id) { PNT_STUB_RET(SLGetPKeyId); }
HRESULT WINAPI PntSLGetPKeyInformation(HSLC h, const SLID* id, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetPKeyInformation); }
HRESULT WINAPI PntSLGetPolicyInformation(HSLC h, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetPolicyInformation); }
HRESULT WINAPI PntSLGetPolicyInformationDWORD(HSLC h, PCWSTR n, DWORD* v) { PNT_STUB_RET(SLGetPolicyInformationDWORD); }
HRESULT WINAPI PntSLGetProductSkuInformation(HSLC h, const SLID* s, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetProductSkuInformation); }
HRESULT WINAPI PntSLGetServiceInformation(HSLC h, PCWSTR n, SLDATATYPE* t, UINT* cb, PBYTE* pb) { PNT_STUB_RET(SLGetServiceInformation); }
HRESULT WINAPI PntSLInstallProofOfPurchase(HSLC h, PCWSTR alg, PCWSTR key, UINT cb, PBYTE pb, SLID* id) { PNT_STUB_RET(SLInstallProofOfPurchase); }
HRESULT WINAPI PntSLInstallProofOfPurchaseEx(HSLC h, const SLID* a, const SLID* s, PCWSTR alg, PCWSTR key, UINT cb, PBYTE pb, SLID* id) { PNT_STUB_RET(SLInstallProofOfPurchaseEx); }
HRESULT WINAPI PntSLIsGenuineLocalEx(const SLID* a, const SLID* s, void* st) { PNT_STUB_RET(SLIsGenuineLocalEx); }
HRESULT WINAPI PntSLLoadApplicationPolicies(const SLID* a, const SLID* s, DWORD f, void** c) { PNT_STUB_RET(SLLoadApplicationPolicies); }
HRESULT WINAPI PntSLPersistRTSPayloadOverride(HSLC h, const SLID* a, const SLID* s, DWORD f, PBYTE pb) { PNT_STUB_RET(SLPersistRTSPayloadOverride); }
HRESULT WINAPI PntSLReArm(HSLC h, const SLID* a, const SLID* s, DWORD f) { PNT_STUB_RET(SLReArm); }
HRESULT WINAPI PntSLRegisterEvent(HSLC h, PCWSTR e, const SLID* a, HANDLE ev) { PNT_STUB_RET(SLRegisterEvent); }
HRESULT WINAPI PntSLRegisterPlugin(HSLC h, PCWSTR p) { PNT_STUB_RET(SLRegisterPlugin); }
HRESULT WINAPI PntSLSetAuthenticationData(HSLC h, UINT cb, const BYTE* pb) { PNT_STUB_RET(SLSetAuthenticationData); }
HRESULT WINAPI PntSLSetCurrentProductKey(HSLC h, const SLID* s, const SLID* k) { PNT_STUB_RET(SLSetCurrentProductKey); }
HRESULT WINAPI PntSLSetGenuineInformation(const SLID* q, PCWSTR n, SLDATATYPE t, UINT cb, const BYTE* pb) { PNT_STUB_RET(SLSetGenuineInformation); }
HRESULT WINAPI PntSLUninstallProofOfPurchase(HSLC h, const SLID* k) { PNT_STUB_RET(SLUninstallProofOfPurchase); }
HRESULT WINAPI PntSLUnloadApplicationPolicies(void* c, DWORD f) { PNT_STUB_RET(SLUnloadApplicationPolicies); }
HRESULT WINAPI PntSLUnregisterEvent(HSLC h, PCWSTR e, const SLID* a, HANDLE ev) { PNT_STUB_RET(SLUnregisterEvent); }
HRESULT WINAPI PntSLUnregisterPlugin(HSLC h, PCWSTR p) { PNT_STUB_RET(SLUnregisterPlugin); }

// Private SLp* exports (ordinals 2..19)
HRESULT WINAPI PntSLpAuthenticateGenuineTicketResponse(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5, PVOID a6) { PNT_STUB_RET(SLpAuthenticateGenuineTicketResponse); }
HRESULT WINAPI PntSLpBeginGenuineTicketTransaction(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpBeginGenuineTicketTransaction); }
HRESULT WINAPI PntSLpClearActivationInProgress(PVOID a1) { PNT_STUB_RET(SLpClearActivationInProgress); }
HRESULT WINAPI PntSLpDepositDownlevelGenuineTicket(PVOID a1, PVOID a2, PVOID a3, PVOID a4) { PNT_STUB_RET(SLpDepositDownlevelGenuineTicket); }
HRESULT WINAPI PntSLpDepositTokenActivationResponse(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpDepositTokenActivationResponse); }
HRESULT WINAPI PntSLpGenerateTokenActivationChallenge(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5, PVOID a6) { PNT_STUB_RET(SLpGenerateTokenActivationChallenge); }
HRESULT WINAPI PntSLpGetGenuineBlob(PVOID a1, PVOID a2, PVOID a3, PVOID a4) { PNT_STUB_RET(SLpGetGenuineBlob); }
HRESULT WINAPI PntSLpGetGenuineLocal(PVOID a1, PVOID a2, PVOID a3) { PNT_STUB_RET(SLpGetGenuineLocal); }
HRESULT WINAPI PntSLpGetLicenseAcquisitionInfo(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpGetLicenseAcquisitionInfo); }
HRESULT WINAPI PntSLpGetMSPidInformation(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpGetMSPidInformation); }
HRESULT WINAPI PntSLpGetMachineUGUID(PVOID a1, PVOID a2) { PNT_STUB_RET(SLpGetMachineUGUID); }
HRESULT WINAPI PntSLpGetTokenActivationGrantInfo(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpGetTokenActivationGrantInfo); }
HRESULT WINAPI PntSLpIAActivateProduct(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5) { PNT_STUB_RET(SLpIAActivateProduct); }
HRESULT WINAPI PntSLpIsCurrentInstalledProductKeyDefaultKey(PVOID a1, PVOID a2, PVOID a3) { PNT_STUB_RET(SLpIsCurrentInstalledProductKeyDefaultKey); }
HRESULT WINAPI PntSLpProcessVMPipeMessage(PVOID a1, PVOID a2, PVOID a3, PVOID a4) { PNT_STUB_RET(SLpProcessVMPipeMessage); }
HRESULT WINAPI PntSLpSetActivationInProgress(PVOID a1) { PNT_STUB_RET(SLpSetActivationInProgress); }
HRESULT WINAPI PntSLpTriggerServiceWorker(PVOID a1, PVOID a2, PVOID a3) { PNT_STUB_RET(SLpTriggerServiceWorker); }
HRESULT WINAPI PntSLpVLActivateProduct(PVOID a1, PVOID a2, PVOID a3, PVOID a4, PVOID a5, PVOID a6) { PNT_STUB_RET(SLpVLActivateProduct); }

}  // extern "C"
