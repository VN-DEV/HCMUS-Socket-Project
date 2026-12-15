#include "UdpDiscovery.h"
#include "protocol/Protocol.h"
#include <iostream>
#include <algorithm>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace {

constexpr const char* kDiscoveryMulticastGroup = "239.255.42.99";

} // namespace

/*
 * ============================================================================
 * TAP TIN: src/network/UdpDiscovery.cpp
 * NGUOI PHU TRACH: Nguyen Manh Tri
 *
 * MO TA:
 * Phat hien ban be trong mang LAN qua UDP Broadcast tren moi card mang IPv4
 * dang hoat dong ket hop UDP Multicast (239.255.42.99) va unicast fallback.
 * ============================================================================
 */

UdpDiscovery::UdpDiscovery() {}

UdpDiscovery::~UdpDiscovery() {
    stop();
}

void UdpDiscovery::disableUdpConnReset(SOCKET sock) {
    if (sock == INVALID_SOCKET) {
        return;
    }
    BOOL newBehavior = FALSE;
    DWORD bytesReturned = 0;
    WSAIoctl(sock, SIO_UDP_CONNRESET, &newBehavior, sizeof(newBehavior),
             nullptr, 0, &bytesReturned, nullptr, nullptr);
}

std::vector<UdpDiscovery::InterfaceEndpoint> UdpDiscovery::getActiveInterfaces() {
    std::vector<InterfaceEndpoint> result;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) {
        return result;
    }

    INTERFACE_INFO ifList[64]{};
    DWORD bytesReturned = 0;
    if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, ifList, sizeof(ifList),
                 &bytesReturned, nullptr, nullptr) == 0) {
        const int numIf = static_cast<int>(bytesReturned / sizeof(INTERFACE_INFO));
        for (int i = 0; i < numIf; ++i) {
            if (!(ifList[i].iiFlags & IFF_UP)) continue;
            if (ifList[i].iiFlags & IFF_LOOPBACK) continue;

            const auto* pAddr = reinterpret_cast<const sockaddr_in*>(&ifList[i].iiAddress);
            const auto* pMask = reinterpret_cast<const sockaddr_in*>(&ifList[i].iiNetmask);
            const u_long ip = pAddr->sin_addr.s_addr;
            const u_long mask = pMask->sin_addr.s_addr;
            if (ip == 0 || ip == htonl(INADDR_LOOPBACK)) continue;

            const u_long bcast = ip | (~mask);
            in_addr bcastAddr{};
            bcastAddr.s_addr = bcast;

            char ipStr[INET_ADDRSTRLEN]{};
            char bcastStr[INET_ADDRSTRLEN]{};
            if (inet_ntop(AF_INET, &pAddr->sin_addr, ipStr, sizeof(ipStr)) &&
                inet_ntop(AF_INET, &bcastAddr, bcastStr, sizeof(bcastStr))) {
                const std::string localIp(ipStr);
                const std::string broadcastIp(bcastStr);
                if (localIp == "127.0.0.1" || broadcastIp == "127.255.255.255") continue;
                bool exists = false;
                for (const auto& ep : result) {
                    if (ep.localIp == localIp) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    result.push_back({localIp, broadcastIp});
                }
            }
        }
    }
    closesocket(s);
    return result;
}

std::string UdpDiscovery::getLocalLanIp() {
    // Do tim card mang chinh (Wi-Fi/Ethernet) qua bang dinh tuyen Windows (khong gui goi ra ngoai)
    SOCKET probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (probe != INVALID_SOCKET) {
        sockaddr_in remote{};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(53);
        inet_pton(AF_INET, "8.8.8.8", &remote.sin_addr);
        if (connect(probe, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0) {
            sockaddr_in local{};
            int localLen = sizeof(local);
            if (getsockname(probe, reinterpret_cast<sockaddr*>(&local), &localLen) == 0) {
                char ipStr[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &local.sin_addr, ipStr, sizeof(ipStr))) {
                    const std::string resolved(ipStr);
                    if (!resolved.empty() && resolved != "0.0.0.0" && resolved != "127.0.0.1") {
                        closesocket(probe);
                        return resolved;
                    }
                }
            }
        }
        closesocket(probe);
    }

    auto ifs = getActiveInterfaces();
    if (!ifs.empty()) {
        return ifs.front().localIp;
    }
    return "127.0.0.1";
}

std::string UdpDiscovery::getCachedLocalLanIp() const {
    std::lock_guard<std::mutex> lock(m_ifCacheMutex);
    return m_cachedLocalLanIp;
}

void UdpDiscovery::refreshLocalInterfaces() {
    auto ifs = getActiveInterfaces();
    const std::string lanIp = getLocalLanIp();
    std::lock_guard<std::mutex> lock(m_ifCacheMutex);
    m_cachedInterfaces = std::move(ifs);
    m_cachedLocalLanIp = lanIp;
}

void UdpDiscovery::joinMulticastGroups(SOCKET recvSock, const std::vector<InterfaceEndpoint>& ifs) {
    if (recvSock == INVALID_SOCKET) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mcastMutex);
    for (const auto& ep : ifs) {
        if (std::find(m_joinedMulticastIfs.begin(), m_joinedMulticastIfs.end(), ep.localIp) != m_joinedMulticastIfs.end()) {
            continue;
        }
        ip_mreq mreq{};
        if (inet_pton(AF_INET, kDiscoveryMulticastGroup, &mreq.imr_multiaddr) == 1 &&
            inet_pton(AF_INET, ep.localIp.c_str(), &mreq.imr_interface) == 1) {
            if (setsockopt(recvSock, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                           reinterpret_cast<const char*>(&mreq), sizeof(mreq)) == 0) {
                m_joinedMulticastIfs.push_back(ep.localIp);
            }
        }
    }
}

void UdpDiscovery::addUnicastTarget(const std::string& ip) {
    if (ip.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_unicastMutex);
        if (std::find(m_unicastTargets.begin(), m_unicastTargets.end(), ip) == m_unicastTargets.end()) {
            m_unicastTargets.push_back(ip);
        }
    }
    if (m_running.load()) {
        {
            std::lock_guard<std::mutex> cvLock(m_cvMutex);
            m_sendNow.store(true);
        }
        m_cv.notify_all();
    }
}

void UdpDiscovery::setStatus(const std::string& newStatus) {
    {
        std::lock_guard<std::mutex> lock(m_infoMutex);
        m_myStatus = newStatus;
    }
    // Danh thuc luong broadcast de phat ngay lap tuc ma khong chan luong giao dien
    if (m_running.load()) {
        {
            std::lock_guard<std::mutex> cvLock(m_cvMutex);
            m_sendNow.store(true);
        }
        m_cv.notify_all();
    }
}

std::vector<Peer> UdpDiscovery::getOnlinePeers() {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    std::vector<Peer> result;
    for (const auto& pair : m_peers) {
        result.push_back(pair.second);
    }
    return result;
}

bool UdpDiscovery::start(const std::string& myName, int myTcpPort, const std::string& status, int udpPort) {
    if (m_running.load()) {
        stop();
    }

    {
        std::lock_guard<std::mutex> lock(m_infoMutex);
        m_myName = myName;
        m_myTcpPort = myTcpPort;
        m_myStatus = status;
        m_udpPort = udpPort;
    }
    {
        std::lock_guard<std::mutex> lock(m_mcastMutex);
        m_joinedMulticastIfs.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        m_peers.clear();
    }

    refreshLocalInterfaces();

    SOCKET sendSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SOCKET recvSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sendSock == INVALID_SOCKET || recvSock == INVALID_SOCKET) {
        if (sendSock != INVALID_SOCKET) closesocket(sendSock);
        if (recvSock != INVALID_SOCKET) closesocket(recvSock);
        return false;
    }

    disableUdpConnReset(sendSock);
    disableUdpConnReset(recvSock);

    BOOL bOpt = TRUE;
    setsockopt(sendSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bOpt), sizeof(bOpt));
    BOOL rOpt = TRUE;
    setsockopt(recvSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&rOpt), sizeof(rOpt));

    sockaddr_in recvAddr{};
    recvAddr.sin_family = AF_INET;
    recvAddr.sin_port = htons(static_cast<u_short>(udpPort));
    recvAddr.sin_addr.s_addr = INADDR_ANY;
    if (bind(recvSock, reinterpret_cast<sockaddr*>(&recvAddr), sizeof(recvAddr)) == SOCKET_ERROR) {
        closesocket(sendSock);
        closesocket(recvSock);
        return false;
    }

    std::vector<InterfaceEndpoint> initialIfs;
    {
        std::lock_guard<std::mutex> lock(m_ifCacheMutex);
        initialIfs = m_cachedInterfaces;
    }
    joinMulticastGroups(recvSock, initialIfs);

    m_sendSocket.store(sendSock);
    m_recvSocket.store(recvSock);
    m_sendNow.store(false);
    m_running.store(true);

    m_broadcastThread = std::thread(&UdpDiscovery::broadcastLoop, this);
    m_listenThread = std::thread(&UdpDiscovery::listenLoop, this);
    m_timeoutThread = std::thread(&UdpDiscovery::timeoutLoop, this);

    return true;
}

void UdpDiscovery::stop() {
    {
        std::lock_guard<std::mutex> cvLock(m_cvMutex);
        m_running.store(false);
        m_sendNow.store(false);
    }
    m_cv.notify_all();

    // Cho tat ca luong worker thoat han truoc khi closesocket() de tranh STATUS_INVALID_HANDLE
    if (m_broadcastThread.joinable()) m_broadcastThread.join();
    if (m_listenThread.joinable()) m_listenThread.join();
    if (m_timeoutThread.joinable()) m_timeoutThread.join();

    {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        SOCKET s = m_sendSocket.exchange(INVALID_SOCKET);
        if (s != INVALID_SOCKET) {
            closesocket(s);
        }
    }
    {
        SOCKET r = m_recvSocket.exchange(INVALID_SOCKET);
        if (r != INVALID_SOCKET) {
            closesocket(r);
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_mcastMutex);
        m_joinedMulticastIfs.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_unicastMutex);
        m_unicastTargets.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        m_peers.clear();
    }
}

bool UdpDiscovery::isLocalAddress(const std::string& ip) const {
    if (ip == "127.0.0.1" || ip == "localhost") return true;

    std::lock_guard<std::mutex> lock(m_ifCacheMutex);
    for (const auto& ep : m_cachedInterfaces) {
        if (ep.localIp == ip) {
            return true;
        }
    }
    return false;
}

void UdpDiscovery::sendPresencePacket(const std::vector<InterfaceEndpoint>& ifs) {
    std::string myName, myStatus;
    int myTcpPort = 0;
    int udpPort = 9999;
    {
        std::lock_guard<std::mutex> lock(m_infoMutex);
        myName = m_myName;
        myStatus = m_myStatus;
        myTcpPort = m_myTcpPort;
        udpPort = m_udpPort;
    }

    const std::string packet = Protocol::buildUdpHello(myName, myTcpPort, myStatus);

    std::vector<std::string> unicastCopy;
    {
        std::lock_guard<std::mutex> uLock(m_unicastMutex);
        unicastCopy = m_unicastTargets;
    }

    std::lock_guard<std::mutex> sendLock(m_sendMutex);
    if (!m_running.load()) {
        return;
    }

    if (!ifs.empty()) {
        // Gui qua TUNG card mang IPv4 dang hoat dong de tranh Windows dinh tuyen nham vao card ao
        for (const auto& ep : ifs) {
            SOCKET ifSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (ifSock == INVALID_SOCKET) {
                continue;
            }
            disableUdpConnReset(ifSock);
            BOOL bOpt = TRUE;
            setsockopt(ifSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bOpt), sizeof(bOpt));

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_port = 0;
            if (inet_pton(AF_INET, ep.localIp.c_str(), &bindAddr.sin_addr) == 1 &&
                bind(ifSock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == 0) {

                // 1. Global Broadcast tren dung card mang nay (255.255.255.255)
                sockaddr_in globalBcast{};
                globalBcast.sin_family = AF_INET;
                globalBcast.sin_port = htons(static_cast<u_short>(udpPort));
                globalBcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
                sendto(ifSock, packet.c_str(), static_cast<int>(packet.length()), 0,
                       reinterpret_cast<sockaddr*>(&globalBcast), sizeof(globalBcast));

                // 2. Directed Subnet Broadcast cua card mang nay (vi du 192.168.1.255)
                sockaddr_in subnetBcast{};
                subnetBcast.sin_family = AF_INET;
                subnetBcast.sin_port = htons(static_cast<u_short>(udpPort));
                if (inet_pton(AF_INET, ep.broadcastIp.c_str(), &subnetBcast.sin_addr) == 1) {
                    sendto(ifSock, packet.c_str(), static_cast<int>(packet.length()), 0,
                           reinterpret_cast<sockaddr*>(&subnetBcast), sizeof(subnetBcast));
                }

                // 3. UDP Multicast noi bo (239.255.42.99) de vuot qua cac AP chan broadcast
                in_addr mcastIf = bindAddr.sin_addr;
                setsockopt(ifSock, IPPROTO_IP, IP_MULTICAST_IF,
                           reinterpret_cast<const char*>(&mcastIf), sizeof(mcastIf));
                DWORD ttl = 1;
                setsockopt(ifSock, IPPROTO_IP, IP_MULTICAST_TTL,
                           reinterpret_cast<const char*>(&ttl), sizeof(ttl));
                DWORD loop = 1;
                setsockopt(ifSock, IPPROTO_IP, IP_MULTICAST_LOOP,
                           reinterpret_cast<const char*>(&loop), sizeof(loop));

                sockaddr_in mcastAddr{};
                mcastAddr.sin_family = AF_INET;
                mcastAddr.sin_port = htons(static_cast<u_short>(udpPort));
                if (inet_pton(AF_INET, kDiscoveryMulticastGroup, &mcastAddr.sin_addr) == 1) {
                    sendto(ifSock, packet.c_str(), static_cast<int>(packet.length()), 0,
                           reinterpret_cast<sockaddr*>(&mcastAddr), sizeof(mcastAddr));
                }
            }
            closesocket(ifSock);
        }
    }

    // Luon gui kem loopback broadcast (127.255.255.255) de test nhieu cua so tren cung 1 may on dinh
    SOCKET sendSock = m_sendSocket.load();
    if (sendSock != INVALID_SOCKET) {
        sockaddr_in loopBcast{};
        loopBcast.sin_family = AF_INET;
        loopBcast.sin_port = htons(static_cast<u_short>(udpPort));
        if (inet_pton(AF_INET, "127.255.255.255", &loopBcast.sin_addr) == 1) {
            sendto(sendSock, packet.c_str(), static_cast<int>(packet.length()), 0,
                   reinterpret_cast<sockaddr*>(&loopBcast), sizeof(loopBcast));
        }

        // Gui kem unicast HELLO toi cac IP ban be da nhap tay (neu Wi-Fi chan broadcast)
        for (const auto& ip : unicastCopy) {
            sockaddr_in uAddr{};
            uAddr.sin_family = AF_INET;
            uAddr.sin_port = htons(static_cast<u_short>(udpPort));
            if (inet_pton(AF_INET, ip.c_str(), &uAddr.sin_addr) == 1) {
                sendto(sendSock, packet.c_str(), static_cast<int>(packet.length()), 0,
                       reinterpret_cast<sockaddr*>(&uAddr), sizeof(uAddr));
            }
        }
    }
}

void UdpDiscovery::broadcastLoop() {
    while (m_running.load()) {
        refreshLocalInterfaces();
        std::vector<InterfaceEndpoint> ifsCopy;
        {
            std::lock_guard<std::mutex> lock(m_ifCacheMutex);
            ifsCopy = m_cachedInterfaces;
        }
        joinMulticastGroups(m_recvSocket.load(), ifsCopy);
        sendPresencePacket(ifsCopy);

        std::unique_lock<std::mutex> cvLock(m_cvMutex);
        m_cv.wait_for(cvLock, std::chrono::seconds(3), [this]() {
            return !m_running.load() || m_sendNow.load();
        });
        m_sendNow.store(false);
    }
}

void UdpDiscovery::listenLoop() {
    while (m_running.load()) {
        SOCKET recvSock = m_recvSocket.load();
        if (recvSock == INVALID_SOCKET) {
            break;
        }

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(recvSock, &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (!m_running.load()) {
            break;
        }
        if (ready == 0) {
            continue;
        }
        if (ready == SOCKET_ERROR) {
            const int err = WSAGetLastError();
            if (err == WSAEINTR || err == WSAENOTSOCK || err == WSAEINVAL) {
                break;
            }
            continue;
        }

        char buffer[1024];
        sockaddr_in senderAddr{};
        int senderLen = sizeof(senderAddr);

        int bytesRecv = recvfrom(recvSock, buffer, sizeof(buffer) - 1, 0,
                                 reinterpret_cast<sockaddr*>(&senderAddr), &senderLen);
        if (bytesRecv == SOCKET_ERROR) {
            if (!m_running.load()) {
                break;
            }
            const int err = WSAGetLastError();
            if (err == WSAEINTR || err == WSAENOTSOCK || err == WSAEINVAL) {
                break;
            }
            // Bo qua loi tam thoi tren UDP (nhu WSAECONNRESET 10054, WSAEMSGSIZE) de khong chet luong nghe
            continue;
        }
        if (bytesRecv == 0) {
            continue;
        }
        buffer[bytesRecv] = '\0';

        char senderIpBuf[INET_ADDRSTRLEN]{};
        if (!inet_ntop(AF_INET, &(senderAddr.sin_addr), senderIpBuf, sizeof(senderIpBuf))) {
            continue;
        }
        std::string senderIp(senderIpBuf);

        std::string peerName, peerStatus;
        int peerTcpPort = 0;
        if (!Protocol::parseUdpHello(buffer, peerName, peerTcpPort, peerStatus)) {
            continue;
        }

        int myTcpPort = 0;
        {
            std::lock_guard<std::mutex> lock(m_infoMutex);
            myTcpPort = m_myTcpPort;
        }

        const bool fromLocalMachine = isLocalAddress(senderIp);
        // Bo qua neu goi tin den tu chinh may nay VA trung cong TCP cua minh
        if (fromLocalMachine && peerTcpPort == myTcpPort) {
            continue;
        }

        // Neu goi tin den tu mot cua so khac tren cung may (nhieu card ao WSL/VM/VPN),
        // chuan hoa ve 1 IP LAN chinh de khong bi trung lap peer trong danh sach
        if (fromLocalMachine) {
            senderIp = getCachedLocalLanIp();
        }

        {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            Peer peer;
            peer.name = peerName;
            peer.ip = senderIp;
            peer.tcpPort = peerTcpPort;
            peer.status = peerStatus;
            peer.lastSeen = std::chrono::steady_clock::now();
            m_peers[peer.key()] = peer;
        }
    }
}

void UdpDiscovery::timeoutLoop() {
    while (m_running.load()) {
        {
            std::unique_lock<std::mutex> cvLock(m_cvMutex);
            m_cv.wait_for(cvLock, std::chrono::seconds(1), [this]() { return !m_running.load(); });
        }
        if (!m_running.load()) {
            break;
        }
        auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(m_peersMutex);
        for (auto it = m_peers.begin(); it != m_peers.end(); ) {
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - it->second.lastSeen).count();
            if (elapsed >= 10) {
                it = m_peers.erase(it);
            } else {
                ++it;
            }
        }
    }
}
