#include "TcpServer.h"
#include <iostream>
#include <algorithm>
#include <exception>
#include <system_error>

/*
 * ============================================================================
 * TẬP TIN: src/network/TcpServer.cpp
 * NGƯỜI PHỤ TRÁCH: Đỗ Duy Trường
 * 
 * HƯỚNG DẪN HIỆN THỰC CHI TIẾT:
 * 
 * 1. Hàm start(preferredPort):
 *    - Tạo socket TCP: m_serverSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP).
 *    - Bật cờ SO_EXCLUSIVEADDRUSE bằng setsockopt() trên Windows.
 *    - Vòng lặp thử bind từ preferredPort đến preferredPort + 50 (hỗ trợ test nhiều instance).
 *    - Gọi listen(m_serverSock, SOMAXCONN).
 *    - Đặt m_running = true và bật luồng: m_acceptThread = std::thread(&TcpServer::acceptLoop, this).
 * 
 * 2. Hàm stop():
 *    - Đặt m_running = false.
 *    - Chờ luồng kết thúc (join) nếu joinable trước khi đóng socket để tránh race với select()/accept().
 *    - closesocket(m_serverSock).
 * 
 * 3. Hàm acceptLoop():
 *    - Vòng lặp while(m_running):
 *      + Gọi accept(m_serverSock, (sockaddr*)&clientAddr, &addrLen).
 *      + Lấy địa chỉ IP client bằng inet_ntop().
 *      + Nếu onNewConnection != nullptr, gọi onNewConnection(clientSock, clientIp).
 * ============================================================================
 */

namespace {

constexpr int kPortSearchRange = 50;

} // namespace

TcpServer::TcpServer() = default;

TcpServer::~TcpServer() {
    stop();
}

bool TcpServer::start(int preferredPort) {
    std::lock_guard<std::mutex> lock(m_lifecycleMutex);
    if (m_running.load()) {
        return true;
    }

    if (m_acceptThread.joinable()) {
        if (m_acceptThread.get_id() == std::this_thread::get_id()) {
            std::cerr << "TcpServer::start cannot restart from its accept callback\n";
            return false;
        }
        m_acceptThread.join();
    }

    if (preferredPort < 1 || preferredPort > 65535) {
        std::cerr << "TcpServer::start received an invalid TCP port\n";
        return false;
    }

    const int lastPort = (std::min)(65535, preferredPort + kPortSearchRange);
    for (int port = preferredPort; port <= lastPort; ++port) {
        SOCKET serverSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (serverSock == INVALID_SOCKET) {
            std::cerr << "TcpServer::start socket failed: " << WSAGetLastError() << '\n';
            return false;
        }

        // Tren Windows Winsock2, SO_REUSEADDR cho phep hai socket cung bind vao
        // mot cong dang lang nghe. Dung SO_EXCLUSIVEADDRUSE de dam bao neu cong
        // dang ban, bind() se bao loi va tu dong thu cong tiep theo (5001, 5002...).
        BOOL exclusiveAddress = TRUE;
        if (setsockopt(serverSock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusiveAddress),
                       sizeof(exclusiveAddress)) == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            closesocket(serverSock);
            std::cerr << "TcpServer::start setsockopt failed: " << error << '\n';
            return false;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<u_short>(port));
        address.sin_addr.s_addr = htonl(INADDR_ANY);

        if (bind(serverSock, reinterpret_cast<sockaddr*>(&address),
                 sizeof(address)) == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            closesocket(serverSock);
            if (error == WSAEADDRINUSE || error == WSAEACCES) {
                continue;
            }
            std::cerr << "TcpServer::start bind failed: " << error << '\n';
            return false;
        }

        if (listen(serverSock, SOMAXCONN) == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            closesocket(serverSock);
            std::cerr << "TcpServer::start listen failed: " << error << '\n';
            return false;
        }

        sockaddr_in boundAddress{};
        int addressLength = sizeof(boundAddress);
        if (getsockname(serverSock, reinterpret_cast<sockaddr*>(&boundAddress),
                        &addressLength) == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            closesocket(serverSock);
            std::cerr << "TcpServer::start getsockname failed: " << error << '\n';
            return false;
        }

        m_serverSock.store(serverSock);
        m_listeningPort.store(ntohs(boundAddress.sin_port));
        m_running.store(true);
        try {
            m_acceptThread = std::thread(&TcpServer::acceptLoop, this);
        } catch (const std::system_error& error) {
            m_running.store(false);
            m_serverSock.store(INVALID_SOCKET);
            m_listeningPort.store(0);
            closesocket(serverSock);
            std::cerr << "TcpServer::start could not create accept thread: "
                      << error.what() << '\n';
            return false;
        }
        return true;
    }

    m_listeningPort.store(0);
    std::cerr << "TcpServer::start could not bind a port in range "
              << preferredPort << '-' << lastPort << '\n';
    return false;
}

void TcpServer::stop() {
    std::lock_guard<std::mutex> lock(m_lifecycleMutex);
    m_running.store(false);

    if (m_acceptThread.joinable()) {
        if (m_acceptThread.get_id() == std::this_thread::get_id()) {
            m_acceptThread.detach();
        } else {
            m_acceptThread.join();
        }
    }

    const SOCKET serverSock = m_serverSock.exchange(INVALID_SOCKET);
    if (serverSock != INVALID_SOCKET) {
        closesocket(serverSock);
    }
    m_listeningPort.store(0);
}

void TcpServer::acceptLoop() {
    while (m_running.load()) {
        const SOCKET serverSock = m_serverSock.load();
        if (serverSock == INVALID_SOCKET) {
            break;
        }

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(serverSock, &readSet);

        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 100000;

        const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
        if (!m_running.load()) {
            break;
        }
        if (ready == 0) {
            continue;
        }
        if (ready == SOCKET_ERROR) {
            if (m_running.load()) {
                std::cerr << "TcpServer::acceptLoop select failed: "
                          << WSAGetLastError() << '\n';
            }
            break;
        }

        sockaddr_in clientAddress{};
        int addressLength = sizeof(clientAddress);
        const SOCKET clientSock = accept(
            serverSock, reinterpret_cast<sockaddr*>(&clientAddress), &addressLength);
        if (clientSock == INVALID_SOCKET) {
            if (m_running.load()) {
                std::cerr << "TcpServer::acceptLoop accept failed: "
                          << WSAGetLastError() << '\n';
            }
            continue;
        }

        char ipBuffer[INET_ADDRSTRLEN]{};
        const char* ip = inet_ntop(AF_INET, &clientAddress.sin_addr,
                                   ipBuffer, sizeof(ipBuffer));
        if (ip == nullptr) {
            const int error = WSAGetLastError();
            closesocket(clientSock);
            std::cerr << "TcpServer::acceptLoop inet_ntop failed: "
                      << error << '\n';
            continue;
        }

        if (!onNewConnection) {
            closesocket(clientSock);
            continue;
        }

        try {
            onNewConnection(clientSock, ipBuffer);
        } catch (const std::exception& error) {
            closesocket(clientSock);
            std::cerr << "TcpServer connection callback failed: "
                      << error.what() << '\n';
        } catch (...) {
            closesocket(clientSock);
            std::cerr << "TcpServer connection callback failed with an unknown error\n";
        }
    }

    if (m_running.exchange(false)) {
        const SOCKET serverSock = m_serverSock.exchange(INVALID_SOCKET);
        if (serverSock != INVALID_SOCKET) {
            closesocket(serverSock);
        }
        m_listeningPort.store(0);
    }
}
