// SPDX-License-Identifier: MIT

// network_test.cpp: tests of network.h, on this program's own imports of Windows' sockets and on a made-up exe that
// imports them by number, as games do
//
//   network_test.exe [case ...]

#include <winsock2.h>
#include <ws2tcpip.h>
#include <initializer_list>

#include "../src/network.h"
#include "../src/test.h"
#include "fakes.h"

namespace network = modkit::network;

static HMODULE self() { return GetModuleHandleW(nullptr); }

static int g_told;
static char g_call[32], g_host[256];
static void tell(const char *call, const char *host) {
    g_told++;
    strcpy(g_call, call);
    strcpy(g_host, host ? host : "(none)");
}

// this program as it was before block, whatever ran before, with its sockets started
static void start_over() {
    static void *was[2][network::detail::CALLS];
    static bool kept;
    int dll = 0;
    for (const char *name : network::detail::kLibraries) {
        for (int i = 0; i < network::detail::CALLS; i++) {
            void **slot = modkit::import_slot(self(), name, network::detail::kImports[i].name);
            if (slot && !kept) was[dll][i] = *slot;
            else if (slot) modkit::write_code(slot, &was[dll][i], sizeof(void *));
        }
        dll++;
    }
    if (!kept) {
        WSADATA data;
        CHECK(!WSAStartup(MAKEWORD(2, 2), &data));
    }
    kept = true;
    for (volatile LONG &told : network::detail::told) told = 0;
    for (void *&real : network::detail::real) real = nullptr;
    network::detail::on_refused = nullptr;
    g_told = 0;
}

static sockaddr_in to(const char *ip, uint16_t port) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(ip);
    return a;
}

// a socket of the kind, bound to a port of its own on this computer
static SOCKET bound(int kind, sockaddr_in *at) {
    SOCKET s = socket(AF_INET, kind, 0);
    *at = to("127.0.0.1", 0);
    int n = sizeof *at;
    CHECK(s != INVALID_SOCKET && !bind(s, (sockaddr *)at, n) && !getsockname(s, (sockaddr *)at, &n));
    return s;
}

// the calls to an address, each to one kept for examples, which nothing answers
static void a_connection_is_refused() {
    start_over();
    CHECK(!network::block(self()));
    const sockaddr_in a = to("192.0.2.1", 50031);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(s != INVALID_SOCKET);  // a socket can still be made
    CHECK(connect(s, (const sockaddr *)&a, sizeof a) == SOCKET_ERROR && WSAGetLastError() == WSAENETUNREACH);
    CHECK(WSAConnect(s, (const sockaddr *)&a, sizeof a, nullptr, nullptr, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAENETUNREACH);
    closesocket(s);
}

static void a_datagram_is_refused() {
    start_over();
    CHECK(!network::block(self()));
    const sockaddr_in a = to("192.0.2.1", 50031);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(sendto(s, "x", 1, 0, (const sockaddr *)&a, sizeof a) == SOCKET_ERROR && WSAGetLastError() == WSAENETUNREACH);
    char x = 'x';
    WSABUF b = {1, &x};
    DWORD sent = 0;
    CHECK(WSASendTo(s, &b, 1, &sent, 0, (const sockaddr *)&a, sizeof a, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAENETUNREACH);
    closesocket(s);
}

static void a_lookup_is_refused() {
    start_over();
    CHECK(!network::block(self()));
    addrinfo *found = (addrinfo *)1;
    ADDRINFOW *wide = (ADDRINFOW *)1;
    CHECK(getaddrinfo("example.com", "80", nullptr, &found) == WSAHOST_NOT_FOUND && !found);
    CHECK(GetAddrInfoW(L"example.com", L"80", nullptr, &wide) == WSAHOST_NOT_FOUND && !wide);
    CHECK(!gethostbyname("example.com") && WSAGetLastError() == WSAHOST_NOT_FOUND);
    const uint8_t ip[4] = {192, 0, 2, 1};
    CHECK(!gethostbyaddr((const char *)ip, 4, AF_INET) && WSAGetLastError() == WSAHOST_NOT_FOUND);
}

static void a_connection_on_this_computer_goes_through() {
    start_over();
    CHECK(!network::block(self(), tell));
    sockaddr_in a;
    SOCKET server = bound(SOCK_STREAM, &a), s = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!listen(server, 1));
    CHECK(!connect(s, (const sockaddr *)&a, sizeof a));
    SOCKET got = accept(server, nullptr, nullptr);
    char x = 0;
    CHECK(send(s, "x", 1, 0) == 1 && recv(got, &x, 1, 0) == 1 && x == 'x');
    closesocket(got), closesocket(s), closesocket(server);
    CHECK(!g_told);
}

static void a_datagram_on_this_computer_goes_through() {
    start_over();
    CHECK(!network::block(self(), tell));
    sockaddr_in a, b;
    SOCKET in = bound(SOCK_DGRAM, &a), out = bound(SOCK_DGRAM, &b);
    char x = 0;
    CHECK(sendto(out, "x", 1, 0, (const sockaddr *)&a, sizeof a) == 1 && recv(in, &x, 1, 0) == 1 && x == 'x');
    // with no address, to the one it is connected to
    CHECK(!connect(out, (const sockaddr *)&a, sizeof a));
    CHECK(sendto(out, "y", 1, 0, nullptr, 0) == 1 && recv(in, &x, 1, 0) == 1 && x == 'y');
    closesocket(in), closesocket(out);
    CHECK(!g_told);
}

static void a_lookup_of_this_computer_goes_through() {
    start_over();
    CHECK(!network::block(self(), tell));
    for (const char *name : {"localhost", "LocalHost", "127.0.0.1", (const char *)nullptr}) {
        addrinfo *found = nullptr;
        CHECK(!getaddrinfo(name, "80", nullptr, &found) && found);
        if (found) freeaddrinfo(found);
    }
    ADDRINFOW *wide = nullptr;
    CHECK(!GetAddrInfoW(L"localhost", L"80", nullptr, &wide) && wide);
    if (wide) FreeAddrInfoW(wide);
    CHECK(gethostbyname("localhost") != nullptr);
    CHECK(!g_told);
}

static void only_this_computers_addresses_and_names_stay() {
    using network::detail::stays;
    sockaddr_in a = to("127.0.0.1", 1), b = to("128.0.0.1", 1), c = to("10.0.0.127", 1);
    CHECK(stays(&a, sizeof a) && !stays(&b, sizeof b) && !stays(&c, sizeof c));
    CHECK(!stays(nullptr, 16) && !stays(&a, 4));
    sockaddr_in6 six = {};
    six.sin6_family = AF_INET6;
    CHECK(!stays(&six, sizeof six));  // ::, any address
    six.sin6_addr.s6_addr[15] = 1;
    CHECK(stays(&six, sizeof six) && !stays(&six, 16));
    six.sin6_addr.s6_addr[0] = 0x20;
    CHECK(!stays(&six, sizeof six));
    static const uint8_t mapped[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 127, 0, 0, 1};
    memcpy(&six.sin6_addr, mapped, 16);
    CHECK(stays(&six, sizeof six));
    six.sin6_addr.s6_addr[12] = 128;
    CHECK(!stays(&six, sizeof six));
    CHECK(stays("") && stays("::1") && stays(L"LOCALHOST"));
    CHECK(!stays("localhost.example.com") && !stays("local") && !stays("1270.example.com") && !stays("::12"));
    CHECK(stays("127.0.0.1") && stays(L"127.1") && !stays("127.example.com") && !stays(L"127.0.0.1.example.com"));
}

static void each_call_is_told_once_with_the_host_asked_for() {
    start_over();
    CHECK(!network::block(self(), tell));
    addrinfo *found;
    getaddrinfo("login.example.com", nullptr, nullptr, &found);
    CHECK(g_told == 1 && !strcmp(g_call, "getaddrinfo") && !strcmp(g_host, "login.example.com"));
    getaddrinfo("other.example.com", nullptr, nullptr, &found);
    CHECK(g_told == 1);
    const sockaddr_in a = to("192.0.2.1", 1);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    sendto(s, "x", 1, 0, (const sockaddr *)&a, sizeof a);
    CHECK(g_told == 2 && !strcmp(g_call, "sendto") && !strcmp(g_host, "(none)"));
    closesocket(s);
}

static void a_check_says_whether_each_is_refused_and_tells_nobody() {
    start_over();
    network::Refused r = network::refused(self());
    CHECK(r.calls == network::detail::CALLS && r.refused == 0);
    CHECK(!network::block(self(), tell));
    r = network::refused(self());
    CHECK(r.calls == network::detail::CALLS && r.refused == r.calls);
    CHECK(!g_told);
    // one put back, as by a mod that came later
    void **slot = modkit::import_slot(self(), "ws2_32.dll", "connect");
    CHECK(slot && modkit::write_code(slot, &network::detail::real[network::detail::CONNECT], sizeof(void *)));
    r = network::refused(self());
    CHECK(r.calls == network::detail::CALLS && r.refused == r.calls - 1);
}

// two mods each hold a copy of this header, and one's check goes through the other's stand-ins: the same calls, made
// from outside this copy
static void another_copys_check_is_refused_and_tells_nobody() {
    start_over();
    CHECK(!network::block(self(), tell));
    const sockaddr_in a = to("192.0.2.1", 9);
    CHECK(connect(INVALID_SOCKET, (const sockaddr *)&a, sizeof a) && WSAGetLastError() == WSAENETUNREACH);
    CHECK(sendto(INVALID_SOCKET, "", 0, 0, (const sockaddr *)&a, sizeof a) == SOCKET_ERROR);
    char name[301] = {};
    memset(name, 'x', 300);
    addrinfo *found = nullptr;
    CHECK(getaddrinfo(name, nullptr, nullptr, &found) && !gethostbyname(name) && !gethostbyaddr("", 0, AF_INET));
    CHECK(!g_told);
    CHECK(!gethostbyname("login.example.com") && g_told == 1);  // the game's own first call is still told
}

static void blocking_twice_changes_nothing() {
    start_over();
    CHECK(!network::block(self()) && !network::block(self()));
    addrinfo *found = nullptr;
    CHECK(!getaddrinfo("localhost", "80", nullptr, &found) && found);  // the stand-in doesn't call itself
    if (found) freeaddrinfo(found);
}

// another mod's stand-in for connect: this header's, in a DLL of its own
static int g_others;
static decltype(&connect) g_others_real;
static int WSAAPI others_connect(SOCKET s, const sockaddr *a, int n) {
    g_others++;
    if (network::detail::stays(a, n)) return g_others_real(s, a, n);
    return SetLastError(WSAENETUNREACH), SOCKET_ERROR;
}

static void two_mods_can_both_block() {
    for (const bool other_first : {true, false}) {
        start_over();
        void **slot = modkit::import_slot(self(), "ws2_32.dll", "connect"), *const theirs = (void *)others_connect;
        CHECK(slot != nullptr);
        if (!slot) return;
        const auto come = [&] {
            g_others_real = (decltype(&connect))*slot;
            modkit::write_code(slot, &theirs, sizeof theirs);
        };
        g_others = 0;
        if (other_first) come();
        CHECK(!network::block(self()));
        if (!other_first) come();
        const network::Refused r = network::refused(self());
        CHECK(r.calls == network::detail::CALLS && r.refused == r.calls);
        // what stays on this computer gets through both
        sockaddr_in a;
        SOCKET server = bound(SOCK_STREAM, &a), s = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(!listen(server, 1) && !connect(s, (const sockaddr *)&a, sizeof a) && g_others > 0);
        closesocket(s), closesocket(server);
    }
}

// ---- a made-up exe --------------------------------------------------------------------------------------------------

// this mod's stand-in must not take the other's for Windows' own: the other's leads back to this one
static void blocking_again_over_another_mods_block_still_lets_this_computers_through() {
    start_over();
    void **slot = modkit::import_slot(self(), "ws2_32.dll", "connect"), *const theirs = (void *)others_connect;
    CHECK(slot && !network::block(self()));
    if (!slot) return;
    g_others_real = (decltype(&connect))*slot;
    modkit::write_code(slot, &theirs, sizeof theirs);
    CHECK(!network::block(self()));
    const network::Refused r = network::refused(self());
    CHECK(r.calls == network::detail::CALLS && r.refused == r.calls);
    sockaddr_in a;
    SOCKET server = bound(SOCK_STREAM, &a), s = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!listen(server, 1) && !connect(s, (const sockaddr *)&a, sizeof a));
    closesocket(s), closesocket(server);
}

static void calls_imported_by_number_are_refused() {
    MadeUpExe m("WS2_32.dll", {{"socket", 23}, {"connect", 4}, {"sendto", 20}, {"gethostbyname", 52},
                            {"gethostbyaddr", 51}, {"getaddrinfo", 0}, {"WSAStartup", 115}});
    void *const socket_was = m.slots[0], *const startup_was = m.slots[6];
    CHECK(!network::block(m.base));
    CHECK(m.slots[1] == (void *)network::detail::connect_ && m.slots[2] == (void *)network::detail::send_to);
    CHECK(m.slots[3] == (void *)network::detail::host_by_name && m.slots[4] == (void *)network::detail::host_by_addr);
    CHECK(m.slots[5] == (void *)network::detail::addr_info);
    CHECK(m.slots[0] == socket_was && m.slots[6] == startup_was);
    const network::Refused r = network::refused(m.base);
    CHECK(r.calls == 5 && r.refused == 5);
}

static void a_call_that_leads_nowhere_counts_as_not_refused() {
    MadeUpExe m("ws2_32.dll", {{"connect", 4}, {"sendto", 20}});
    void *const none = nullptr;
    CHECK(modkit::write_code(&m.slots[1], &none, sizeof none));
    const char *wrong = network::block(m.base);
    CHECK(wrong && !strcmp(wrong, "sendto"));
    const network::Refused r = network::refused(m.base);
    CHECK(r.calls == 2 && r.refused == 1);
}

static void calls_through_the_old_library_are_refused() {
    MadeUpExe m("WSOCK32.dll", {{"connect", 4}, {"sendto", 20}});
    CHECK(!network::block(m.base));
    CHECK(m.slots[0] == (void *)network::detail::connect_ && m.slots[1] == (void *)network::detail::send_to);
}

static void a_way_out_that_isnt_covered_is_named() {
    MadeUpExe m("ws2_32.dll", {{"connect", 4}, {"WSAIoctl", 0}});
    const char *wrong = network::block(m.base);
    CHECK(wrong && !strcmp(wrong, "WSAIoctl"));
    CHECK(m.slots[0] == (void *)network::detail::connect_);  // the rest is refused all the same
}

static void an_exe_that_imports_no_way_to_connect_is_said_so() {
    MadeUpExe none("kernel32.dll", {{"Sleep", 0}}), no_connect("ws2_32.dll", {{"getaddrinfo", 0}});
    for (uint8_t *base : {none.base, no_connect.base}) {
        const char *wrong = network::block(base);
        CHECK(wrong && !strcmp(wrong, "ws2_32.dll"));
    }
}

static const modkit::test::Case CASES[] = {
    CASE(a_connection_is_refused),
    CASE(a_datagram_is_refused),
    CASE(a_lookup_is_refused),
    CASE(a_connection_on_this_computer_goes_through),
    CASE(a_datagram_on_this_computer_goes_through),
    CASE(a_lookup_of_this_computer_goes_through),
    CASE(only_this_computers_addresses_and_names_stay),
    CASE(each_call_is_told_once_with_the_host_asked_for),
    CASE(a_check_says_whether_each_is_refused_and_tells_nobody),
    CASE(another_copys_check_is_refused_and_tells_nobody),
    CASE(blocking_twice_changes_nothing),
    CASE(two_mods_can_both_block),
    CASE(blocking_again_over_another_mods_block_still_lets_this_computers_through),
    CASE(calls_imported_by_number_are_refused),
    CASE(a_call_that_leads_nowhere_counts_as_not_refused),
    CASE(calls_through_the_old_library_are_refused),
    CASE(a_way_out_that_isnt_covered_is_named),
    CASE(an_exe_that_imports_no_way_to_connect_is_said_so),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
