// Services that an installer adds with a trigger to start them: the service manager hands it to a broker, which has to be there.
#include <windows.h>

#include <cstdio>

// As in winsvc.h, where mingw leaves them out.
struct Item { DWORD type, size; BYTE* data; };
struct Trigger { DWORD type, action; GUID* kind; DWORD count; Item* items; };
struct Triggers { DWORD count; Trigger* all; BYTE* reserved; };

static SC_HANDLE g_manager;

static void add(const char* what, DWORD type, GUID kind, const wchar_t* text = nullptr) {
    static int n = 0;  // one that is deleted can stay a moment
    wchar_t name[] = L"pnt triggered 0";
    name[14] = wchar_t(L'0' + ++n);
    SC_HANDLE s = CreateServiceW(g_manager, name, name, SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL,
                                 L"C:\\Windows\\System32\\cmd.exe", nullptr, nullptr, nullptr, nullptr, nullptr);
    if (!s) {
        std::printf("%s: no service, %lu\n", what, GetLastError());
        return;
    }
    Item item{SERVICE_TRIGGER_DATA_TYPE_STRING, text ? DWORD(lstrlenW(text) + 1) * 2 : 0, (BYTE*)text};
    Trigger one{type, 1 /*starts it*/, &kind, text ? 1u : 0u, text ? &item : nullptr};
    Triggers all{1, &one, nullptr};
    const DWORD e = ChangeServiceConfig2W(s, SERVICE_CONFIG_TRIGGER_INFO, &all) ? 0 : GetLastError();
    alignas(8) BYTE back[2048]{};
    DWORD need = 0;
    const BOOL got = QueryServiceConfig2W(s, SERVICE_CONFIG_TRIGGER_INFO, back, sizeof back, &need);
    auto* info = reinterpret_cast<Triggers*>(back);
    std::printf("%s: %lu, then it has %lu%s\n", what, e, got ? info->count : 99,
                got && info->count && info->all[0].type == type && IsEqualGUID(*info->all[0].kind, kind) ? ", the same" : "");
    DeleteService(s);
    CloseServiceHandle(s);
}

int main() {
    g_manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!g_manager) return std::printf("no service manager: %lu\n", GetLastError()), 1;
    const GUID rpc{0xbc90d167, 0x9470, 0x4139, {0xa9, 0xba, 0xbe, 0x0b, 0xbb, 0xf5, 0xb7, 0x4d}};
    const GUID arrives{0x4f27f2de, 0x14e2, 0x430b, {0xa5, 0x49, 0x7c, 0xd4, 0x8c, 0xbc, 0x82, 0x45}};
    const GUID port{0xb7569e07, 0x8421, 0x4ee0, {0xad, 0x10, 0x86, 0x91, 0x5a, 0xfd, 0xad, 0x09}};
    const GUID joined{0x1ce20aba, 0x9851, 0x4421, {0x94, 0x30, 0x1d, 0xde, 0xb7, 0x66, 0xe8, 0x09}};
    const GUID policy{0x659fcae6, 0x5bdb, 0x4da9, {0xb1, 0xff, 0xca, 0x2a, 0x17, 0x8d, 0x46, 0xe0}};
    const GUID disk{0x53f56307, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};
    const GUID provider{0x2d1a0b6c, 0x6f0e, 0x4c1b, {0x9a, 0x5d, 0x31, 0x77, 0x0e, 0x54, 0x20, 0xaf}};
    add("an interface that is looked for", SERVICE_TRIGGER_TYPE_NETWORK_ENDPOINT, rpc, L"7b0f1a52-9c0e-4a7e-8f5b-0d2c6c1be911");
    add("an event of a provider", SERVICE_TRIGGER_TYPE_CUSTOM, provider);
    add("a network", SERVICE_TRIGGER_TYPE_IP_ADDRESS_AVAILABILITY, arrives);
    add("a device", SERVICE_TRIGGER_TYPE_DEVICE_INTERFACE_ARRIVAL, disk);
    add("a domain", SERVICE_TRIGGER_TYPE_DOMAIN_JOIN, joined);
    add("a policy", SERVICE_TRIGGER_TYPE_GROUP_POLICY, policy);
    add("a port that is opened", SERVICE_TRIGGER_TYPE_FIREWALL_PORT_EVENT, port, L"47100");
    return 0;
}
