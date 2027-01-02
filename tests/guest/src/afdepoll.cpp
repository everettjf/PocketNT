// Exercises AFD's epoll-backed network thread under three cases:
//   1. Closing and rapidly reusing sockets while epoll still watches them.
//   2. Posting overlapped WSARecv requests while the network thread is already waiting.
//   3. Exchanging traffic on one active socket alongside 64 idle WSAEventSelect sockets.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <vector>

static SOCKET make_listener(u_short& port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    listen(s, 128);
    int n = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    port = a.sin_port;
    return s;
}

static bool make_pair(SOCKET listener, u_short port, SOCKET& cli, SOCKET& srv) {
    cli = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (cli == INVALID_SOCKET) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = port;
    if (connect(cli, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        closesocket(cli);
        return false;
    }
    srv = accept(listener, nullptr, nullptr);
    if (srv == INVALID_SOCKET) {
        closesocket(cli);
        return false;
    }
    return true;
}

struct AsyncRecvArgs {
    SOCKET sock;
    HANDLE ready;
    bool ok;
};

static DWORD WINAPI async_recv_thread(LPVOID p) {
    auto* args = static_cast<AsyncRecvArgs*>(p);
    WSAOVERLAPPED ov{};
    ov.hEvent = WSACreateEvent();
    char buf[8]{};
    WSABUF wb{4, buf};
    DWORD got = 0, flags = 0;
    int r = WSARecv(args->sock, &wb, 1, &got, &flags, &ov, nullptr);
    SetEvent(args->ready);
    if (r == SOCKET_ERROR && WSAGetLastError() == WSA_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 5000) == WAIT_OBJECT_0) {
            WSAGetOverlappedResult(args->sock, &ov, &got, FALSE, &flags);
            args->ok = (got == 4 && std::memcmp(buf, "ping", 4) == 0);
        }
    } else if (r == 0) {
        args->ok = (got == 4 && std::memcmp(buf, "ping", 4) == 0);
    }
    WSACloseEvent(ov.hEvent);
    return 0;
}

int main() {
    WSADATA wd{};
    WSAStartup(MAKEWORD(2, 2), &wd);

    u_short port = 0;
    SOCKET listener = make_listener(port);

    // 1. Close and reuse sockets while epoll still watches them.
    int reuse_ok = 0;
    for (int i = 0; i < 32; ++i) {
        SOCKET c1 = INVALID_SOCKET, s1 = INVALID_SOCKET;
        if (!make_pair(listener, port, c1, s1)) break;
        WSAEVENT e1 = WSACreateEvent();
        WSAEventSelect(c1, e1, FD_READ | FD_CLOSE);
        // Close while net_main has c1 registered in epoll.
        closesocket(c1);
        closesocket(s1);
        WSACloseEvent(e1);

        SOCKET c2 = INVALID_SOCKET, s2 = INVALID_SOCKET;
        if (!make_pair(listener, port, c2, s2)) break;
        WSAEVENT e2 = WSACreateEvent();
        WSAEventSelect(c2, e2, FD_READ | FD_CLOSE);
        send(s2, "ok", 2, 0);
        char buf[4]{};
        if (WaitForSingleObject(e2, 5000) == WAIT_OBJECT_0 && recv(c2, buf, 2, 0) == 2 && buf[0] == 'o' && buf[1] == 'k')
            ++reuse_ok;
        closesocket(c2);
        closesocket(s2);
        WSACloseEvent(e2);
    }
    std::printf("close and reuse: %d/32\n", reuse_ok);

    // Keep 64 idle WSAEventSelect sockets registered so net_main stays inside epoll_wait.
    std::vector<SOCKET> idle_c, idle_s;
    std::vector<WSAEVENT> idle_e;
    for (int i = 0; i < 64; ++i) {
        SOCKET c = INVALID_SOCKET, s = INVALID_SOCKET;
        if (!make_pair(listener, port, c, s)) break;
        WSAEVENT e = WSACreateEvent();
        WSAEventSelect(c, e, FD_READ | FD_CLOSE);
        idle_c.push_back(c);
        idle_s.push_back(s);
        idle_e.push_back(e);
    }

    // 2. Add overlapped WSARecv requests while net_main is already waiting in epoll_wait.
    int added_ok = 0;
    SOCKET ac = INVALID_SOCKET, as = INVALID_SOCKET;
    if (make_pair(listener, port, ac, as)) {
        for (int i = 0; i < 8; ++i) {
            HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            AsyncRecvArgs args{ac, ready, false};
            HANDLE th = CreateThread(nullptr, 0, async_recv_thread, &args, 0, nullptr);
            WaitForSingleObject(ready, 5000);
            Sleep(10);
            send(as, "ping", 4, 0);
            WaitForSingleObject(th, 5000);
            if (args.ok) ++added_ok;
            CloseHandle(th);
            CloseHandle(ready);
        }
        closesocket(ac);
        closesocket(as);
    }
    std::printf("added while waiting: %d/8\n", added_ok);

    // 3. Active socket exchanging 200 ping-pong messages alongside 64 idle sockets.
    int active_ok = 0;
    SOCKET pc = INVALID_SOCKET, ps = INVALID_SOCKET;
    if (make_pair(listener, port, pc, ps)) {
        WSAEVENT ec = WSACreateEvent(), es = WSACreateEvent();
        WSAEventSelect(pc, ec, FD_READ | FD_CLOSE);
        WSAEventSelect(ps, es, FD_READ | FD_CLOSE);
        for (int i = 0; i < 200; ++i) {
            char msg[4] = {'p', static_cast<char>(i & 0x7F), 'o', 'k'}, r1[4]{}, r2[4]{};
            WSANETWORKEVENTS ne{};
            send(pc, msg, 4, 0);
            if (WaitForSingleObject(es, 5000) != WAIT_OBJECT_0) break;
            WSAEnumNetworkEvents(ps, es, &ne);
            if (recv(ps, r1, 4, 0) != 4) break;
            send(ps, r1, 4, 0);
            if (WaitForSingleObject(ec, 5000) != WAIT_OBJECT_0) break;
            WSAEnumNetworkEvents(pc, ec, &ne);
            if (recv(pc, r2, 4, 0) != 4 || std::memcmp(msg, r2, 4) != 0) break;
            ++active_ok;
        }
        closesocket(pc);
        closesocket(ps);
        WSACloseEvent(ec);
        WSACloseEvent(es);
    }
    std::printf("active with 64 idle: %d/200\n", active_ok);

    for (size_t i = 0; i < idle_c.size(); ++i) {
        closesocket(idle_c[i]);
        closesocket(idle_s[i]);
        WSACloseEvent(idle_e[i]);
    }
    closesocket(listener);
    WSACleanup();
    return 0;
}
