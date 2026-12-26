// LMAIC framework
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <process.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <string>
#include <utility>

namespace lmtest {

#ifdef _WIN32
using Socket = SOCKET;
inline constexpr Socket kNoSocket = INVALID_SOCKET;
inline constexpr int kSendFlags = 0;
inline int processId() { return ::_getpid(); }
inline void closeSocket(Socket socket) { ::closesocket(socket); }
inline void stopSocket(Socket socket) {
    ::shutdown(socket, SD_BOTH);
    ::closesocket(socket);
}
// Ends calls that wait on the socket in another thread. Join that thread, then call releaseSocket.
inline void wakeSocket(Socket socket) { stopSocket(socket); }
inline void releaseSocket(Socket) {}
inline void initSockets() {
    WSADATA data;
    static_cast<void>(::WSAStartup(MAKEWORD(2, 2), &data));
}
#else
using Socket = int;
inline constexpr Socket kNoSocket = -1;
inline constexpr int kSendFlags = MSG_NOSIGNAL;
inline int processId() { return static_cast<int>(::getpid()); }
inline void closeSocket(Socket socket) { ::close(socket); }
inline void stopSocket(Socket socket) {
    ::shutdown(socket, SHUT_RDWR);
    ::close(socket);
}
// Ends calls that wait on the socket in another thread. Join that thread, then call releaseSocket.
inline void wakeSocket(Socket socket) { ::shutdown(socket, SHUT_RDWR); }
inline void releaseSocket(Socket socket) { ::close(socket); }
inline void initSockets() {}
#endif

inline std::pair<Socket, Socket> connectedPair() {
    initSockets();
    const Socket listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto* raw = reinterpret_cast<sockaddr*>(&address);
    socklen_t length = sizeof(address);
    ::bind(listener, raw, sizeof(address));
    ::getsockname(listener, raw, &length);
    ::listen(listener, 1);
    const Socket client = ::socket(AF_INET, SOCK_STREAM, 0);
    ::connect(client, raw, sizeof(address));
    const Socket server = ::accept(listener, nullptr, nullptr);
    closeSocket(listener);
    return {client, server};
}

}
// LMAIC framework
