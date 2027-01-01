// SPDX-License-Identifier: MIT

// network.h: a game kept off the network, as if the computer's cable were out
//
// a game that reaches the network itself calls Windows' sockets through its exe's import table. block() points the
// calls that reach out (a connection, a datagram to an address, a name looked up) at stand-ins that fail the way they
// do with no network, so the game takes the path it has for that. everything else is left as it is: the sockets start
// and can be made, which a game may count on as it quits, and what stays on this computer goes through. the table is
// plain data, so none of the game's code changes.
//
// only the exe's own calls are refused. Steam, an overlay or another mod's DLL calls through a table of its own and
// keeps its network. two mods may both block the same game, in either order.
//
// the stand-ins call nothing in the sockets library unless the call stays on this computer, so block() can run in a
// DLL's entry point, and a mod that uses it doesn't link ws2_32.

#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "patch.h"

namespace modkit::network {

namespace detail {
// winsock2.h can't follow a windows.h that isn't lean, so the few types and numbers needed are here
using Socket = uintptr_t;
inline constexpr int kIp4 = 2, kIp6 = 23;       ///< AF_INET and AF_INET6
inline constexpr DWORD kUnreachable = 10051;    ///< WSAENETUNREACH: no route to the network
inline constexpr DWORD kHostNotFound = 11001;   ///< WSAHOST_NOT_FOUND: what a lookup gives with no network
/// what a stand-in gives for a lookup that can't be one (refused() makes them), which Windows never gives: an error
/// number with the bit set that Windows leaves to programs
inline constexpr DWORD kCheck = 0x20006d6b;
inline constexpr Socket kNoSocket = ~(Socket)0;  ///< INVALID_SOCKET, which refused() tries a connection with

enum Call { CONNECT, WSA_CONNECT, SEND_TO, WSA_SEND_TO, ADDR_INFO, ADDR_INFO_W, HOST_BY_NAME, HOST_BY_ADDR, CALLS };

inline void *real[CALLS];                                 ///< each call as the exe had it
inline volatile LONG told[CALLS];                         ///< the exe has been refused it, and on_refused told
inline void (*on_refused)(const char *, const char *);    ///< what block was given to call

inline void note(Call call, const char *host);

/// an address on this computer: 127.x.x.x, ::1, or the first written as the second's kind
inline bool stays(const void *address, int size) {
    const auto *a = (const uint8_t *)address;
    uint16_t family;
    if (!a || size < 8) return false;
    memcpy(&family, a, sizeof family);
    if (family == kIp4) return a[4] == 127;
    static constexpr uint8_t here[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    static constexpr uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (family != kIp6 || size < 24) return false;
    return !memcmp(a + 8, here, 16) || (!memcmp(a + 8, mapped, 12) && a[20] == 127);
}

/// a name that is this computer: none given, localhost, or a loopback address in figures
template <class Char>
inline bool stays(const Char *host) {
    const auto figures = [host] {
        for (size_t i = 0; host[i]; i++)
            if ((host[i] < '0' || host[i] > '9') && host[i] != '.') return false;
        return true;
    };
    const auto is = [host](const char *text, bool whole) {
        size_t i = 0;
        for (; text[i]; i++)
            if ((host[i] | (host[i] >= 'A' && host[i] <= 'Z' ? 0x20 : 0)) != text[i]) return false;
        return !whole || !host[i];
    };
    return !host || !host[0] || is("localhost", true) || (is("127.", false) && figures()) || is("::1", true);
}

// what refused() tries is told apart by what it asks, not by who asks: another mod's copy of this header may be the one
// asking, and no game can mean anything by a connection with no socket or a name too long to be one

/// refuse a connection or a datagram
inline int refuse(Call call, Socket s) {
    if (s != kNoSocket) note(call, nullptr);
    return SetLastError(kUnreachable), -1;
}

/// refuse a name looked up: one of more than 255 characters isn't a name
/// @param text the name as it is told
template <class Char>
inline void refuse_name(Call call, const Char *host, const char *text) {
    size_t n = 0;
    while (n < 256 && host[n]) n++;
    if (n < 256) note(call, text);
    SetLastError(n < 256 ? kHostNotFound : kCheck);
}

inline int WINAPI connect_(Socket s, const void *to, int size) {
    if (stays(to, size)) return ((decltype(&connect_))real[CONNECT])(s, to, size);
    return refuse(CONNECT, s);
}

inline int WINAPI wsa_connect(Socket s, const void *to, int size, void *in, void *out, void *q, void *g) {
    if (stays(to, size)) return ((decltype(&wsa_connect))real[WSA_CONNECT])(s, to, size, in, out, q, g);
    return refuse(WSA_CONNECT, s);
}

// with no address, a datagram goes where its socket is connected to, which connect_ has passed
inline int WINAPI send_to(Socket s, const char *data, int n, int flags, const void *to, int size) {
    if (!to || stays(to, size)) return ((decltype(&send_to))real[SEND_TO])(s, data, n, flags, to, size);
    return refuse(SEND_TO, s);
}

inline int WINAPI wsa_send_to(Socket s, void *data, DWORD n, DWORD *sent, DWORD flags, const void *to, int size,
                              void *overlapped, void *done) {
    if (!to || stays(to, size))
        return ((decltype(&wsa_send_to))real[WSA_SEND_TO])(s, data, n, sent, flags, to, size, overlapped, done);
    return refuse(WSA_SEND_TO, s);
}

inline int WINAPI addr_info(const char *host, const char *service, const void *hints, void **found) {
    if (stays(host)) return ((decltype(&addr_info))real[ADDR_INFO])(host, service, hints, found);
    if (found) *found = nullptr;
    return refuse_name(ADDR_INFO, host, host), (int)kHostNotFound;
}

inline int WINAPI addr_info_w(const wchar_t *host, const wchar_t *service, const void *hints, void **found) {
    if (stays(host)) return ((decltype(&addr_info_w))real[ADDR_INFO_W])(host, service, hints, found);
    char text[256];
    const bool fits = WideCharToMultiByte(CP_UTF8, 0, host, -1, text, sizeof text, nullptr, nullptr) > 0;
    if (found) *found = nullptr;
    return refuse_name(ADDR_INFO_W, host, fits ? text : nullptr), (int)kHostNotFound;
}

inline void *WINAPI host_by_name(const char *host) {
    if (stays(host)) return ((decltype(&host_by_name))real[HOST_BY_NAME])(host);
    return refuse_name(HOST_BY_NAME, host, host), nullptr;
}

inline void *WINAPI host_by_addr(const char *, int size, int) {
    if (size) note(HOST_BY_ADDR, nullptr);
    return SetLastError(size ? kHostNotFound : kCheck), nullptr;
}

/// a call to refuse: its name, and its number in ws2_32.dll and wsock32.dll, or 0 if it has no fixed one
struct Import {
    const char *name;
    uint16_t ordinal;
};
inline constexpr Import kImports[CALLS] = {{"connect", 4},      {"WSAConnect", 0},   {"sendto", 20},
                                           {"WSASendTo", 0},    {"getaddrinfo", 0},  {"GetAddrInfoW", 0},
                                           {"gethostbyname", 52}, {"gethostbyaddr", 51}};

inline void *stand_in(Call call) {
    switch (call) {
        case CONNECT: return (void *)connect_;
        case WSA_CONNECT: return (void *)wsa_connect;
        case SEND_TO: return (void *)send_to;
        case WSA_SEND_TO: return (void *)wsa_send_to;
        case ADDR_INFO: return (void *)addr_info;
        case ADDR_INFO_W: return (void *)addr_info_w;
        case HOST_BY_NAME: return (void *)host_by_name;
        default: return (void *)host_by_addr;
    }
}

/// other ways out that no stand-in covers, WSAIoctl for the ConnectEx it hands out
inline constexpr const char *kOthers[] = {"WSAIoctl",          "WSASendMsg",         "WSAConnectByNameA",
                                          "WSAConnectByNameW", "WSAConnectByList",   "GetAddrInfoExA",
                                          "GetAddrInfoExW",    "WSALookupServiceBeginA", "WSALookupServiceBeginW"};

inline constexpr const char *kLibraries[] = {"ws2_32.dll", "wsock32.dll"};

inline void note(Call call, const char *host) {
    if (!InterlockedExchange(&told[call], 1) && on_refused) on_refused(kImports[call].name, host);
}

/// run take(slot, call) for each import there is to refuse
template <class F>
inline void each_slot(void *base, F take) {
    for (const char *dll : kLibraries)
        for (int i = 0; i < CALLS; i++)
            if (void **slot = import_slot(base, dll, kImports[i].name, kImports[i].ordinal)) take(slot, (Call)i);
}
}  // namespace detail

/// refuse the exe's own calls that reach the network. it has to run before the game connects: calls made before it are
/// the game's own, and so is a connection already open. calling it again changes nothing.
/// @param base the exe in memory
/// @param on_refused called for the first of each call that is refused, on the game's thread, with the call's name and,
/// for a lookup, the host asked for (or nullptr)
/// @return nullptr if every way out the exe imports is refused, or what stopped that: the name of a call, or
/// "ws2_32.dll" if the exe imports no way to connect from it. what could be refused is, either way
inline const char *block(void *base, void (*on_refused)(const char *call, const char *host) = nullptr) {
    const char *wrong = nullptr;
    bool connects = false;
    detail::on_refused = on_refused;
    detail::each_slot(base, [&](void **slot, detail::Call i) {
        void *const ours = detail::stand_in(i);
        if (i == detail::CONNECT) connects = true;
        if (*slot == ours) return;
        if (!detail::real[i]) detail::real[i] = *slot;  // later, what is there may lead back here
        if (!*slot || !write_code(slot, &ours, sizeof ours)) wrong = detail::kImports[i].name;
    });
    for (const char *dll : detail::kLibraries)
        for (const char *name : detail::kOthers)
            if (import_slot(base, dll, name)) wrong = name;
    return wrong ? wrong : connects ? nullptr : "ws2_32.dll";
}

/// what refused() found
struct Refused {
    int calls = 0;    ///< the ways out the exe imports that a stand-in covers
    int refused = 0;  ///< how many of them are refused, by this mod or another
};

/// try each way out through the exe's own pointers, to see that it is refused. nothing is sent, block() or not: the
/// calls get no socket, or a name too long to look up. not for an entry point, since Windows' own may answer.
/// @param base the exe in memory
inline Refused refused(void *base) {
    Refused r;
    char name[301];
    wchar_t wide[301];
    for (int i = 0; i < 300; i++) name[i] = 'x', wide[i] = L'x';
    name[300] = 0, wide[300] = 0;
    const uint8_t out[16] = {detail::kIp4, 0, 0, 9, 192, 0, 2, 1};  // 192.0.2.1, an address kept for examples
    constexpr detail::Socket none = detail::kNoSocket;
    detail::each_slot(base, [&](void **slot, detail::Call i) {
        using namespace detail;
        r.calls++;
        if (!*slot) return;
        void *found = nullptr;
        DWORD want = kCheck, sent = 0;
        SetLastError(0);
        switch (i) {
            case CONNECT: want = kUnreachable, ((decltype(&connect_))*slot)(none, out, sizeof out); break;
            case WSA_CONNECT:
                want = kUnreachable;
                ((decltype(&wsa_connect))*slot)(none, out, sizeof out, nullptr, nullptr, nullptr, nullptr);
                break;
            case SEND_TO: want = kUnreachable, ((decltype(&send_to))*slot)(none, "", 0, 0, out, sizeof out); break;
            case WSA_SEND_TO:
                want = kUnreachable;
                ((decltype(&wsa_send_to))*slot)(none, nullptr, 0, &sent, 0, out, sizeof out, nullptr, nullptr);
                break;
            case ADDR_INFO: ((decltype(&addr_info))*slot)(name, nullptr, nullptr, &found); break;
            case ADDR_INFO_W: ((decltype(&addr_info_w))*slot)(wide, nullptr, nullptr, &found); break;
            case HOST_BY_NAME: ((decltype(&host_by_name))*slot)(name); break;
            default: ((decltype(&host_by_addr))*slot)((const char *)out + 4, 0, kIp4); break;
        }
        r.refused += GetLastError() == want;
    });
    return r;
}

}  // namespace modkit::network
