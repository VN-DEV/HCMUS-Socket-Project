#include "ChatManager.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>

/*
 * ============================================================================
 * FILE: src/chat/ChatManager.cpp
 * NGUOI PHU TRACH: Mai Huu Tri (Bo sung hoan thien: Do Duy Truong)
 *
 * MO TA:
 * Hien thuc dieu phoi phien tro chuyen 1-1 qua TCP, luu lich su tin nhan,
 * quan ly bo dem tin chua doc (unread count) va truyen/nhan tep tin qua
 * TcpConnection dam bao an toan da luong.
 * ============================================================================
 */

namespace {

constexpr int kConnectTimeoutMs = 3000;

// Tach ten tep tin (UTF-8) tu duong dan day du de luu vao lich su chat
std::string extractBaseNameUtf8(const std::string& filePath) {
    const std::size_t pos = filePath.find_last_of("/\\");
    return (pos == std::string::npos) ? filePath : filePath.substr(pos + 1);
}

} // namespace

ChatManager::ChatManager() = default;

ChatManager::~ChatManager() {
    closeAllConnections();
}

void ChatManager::setMyInfo(const std::string& name, int tcpPort) {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    m_myName = name;
    m_myTcpPort = tcpPort;
    m_shuttingDown.store(false);
}

void ChatManager::setDownloadDir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    if (!dir.empty()) {
        m_downloadDir = dir;
    }
}

void ChatManager::setPeerDisplayName(const std::string& peerKey, const std::string& name) {
    if (peerKey.empty() || name.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_chatMutex);
    m_peerNames[peerKey] = name;
}

std::string ChatManager::getCurrentPartnerKey() const {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    return m_currentPartnerKey;
}

// Chuyen doi tac dang tro chuyen hien tai va dat lai so tin chua doc ve 0
void ChatManager::selectPartner(const std::string& peerKey) {
    std::function<void(const std::string&, int)> unreadCb;
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        m_currentPartnerKey = peerKey;
        if (!peerKey.empty()) {
            m_unreadCounts[peerKey] = 0;
            unreadCb = onUnreadCountChanged;
        }
    }
    if (unreadCb && !peerKey.empty()) {
        unreadCb(peerKey, 0);
    }
}

bool ChatManager::parsePeerKey(const std::string& peerKey, std::string& outIp, int& outPort) {
    const std::size_t colonPos = peerKey.rfind(':');
    if (colonPos == std::string::npos || colonPos == 0 || colonPos + 1 >= peerKey.size()) {
        return false;
    }
    outIp = peerKey.substr(0, colonPos);
    const std::string portStr = peerKey.substr(colonPos + 1);
    for (char ch : portStr) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            return false;
        }
    }
    try {
        outPort = std::stoi(portStr);
    } catch (...) {
        return false;
    }
    return outPort > 0 && outPort <= 65535;
}

// Mo ket noi TCP khong chan (non-blocking) kem gioi han thoi gian timeoutMs roi khoi phuc che do blocking
SOCKET ChatManager::connectWithTimeout(const std::string& ip, int port, int timeoutMs) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        return INVALID_SOCKET;
    }

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        return INVALID_SOCKET;
    }

    u_long nonBlocking = 1;
    if (ioctlsocket(sock, FIONBIO, &nonBlocking) == SOCKET_ERROR) {
        closesocket(sock);
        return INVALID_SOCKET;
    }

    const int connRes = connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (connRes == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            closesocket(sock);
            return INVALID_SOCKET;
        }

        fd_set writeSet;
        fd_set exceptSet;
        FD_ZERO(&writeSet);
        FD_ZERO(&exceptSet);
        FD_SET(sock, &writeSet);
        FD_SET(sock, &exceptSet);

        timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;

        const int ready = select(0, nullptr, &writeSet, &exceptSet, &tv);
        if (ready <= 0 || FD_ISSET(sock, &exceptSet) || !FD_ISSET(sock, &writeSet)) {
            closesocket(sock);
            return INVALID_SOCKET;
        }

        int soError = 0;
        int optLen = sizeof(soError);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &optLen) == SOCKET_ERROR ||
            soError != 0) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
    }

    u_long blocking = 0;
    if (ioctlsocket(sock, FIONBIO, &blocking) == SOCKET_ERROR) {
        closesocket(sock);
        return INVALID_SOCKET;
    }

    return sock;
}

// Gan toan bo callback su kien tu TcpConnection len ChatManager va tang giao dien
void ChatManager::attachCallbacks(const std::shared_ptr<TcpConnection>& conn, const std::string& initialPeerKey) {
    auto sharedPeerKey = std::make_shared<std::string>(initialPeerKey);
    std::weak_ptr<TcpConnection> weakConn = conn;
    TcpConnection* rawConn = conn.get();

    conn->onAuthenticated = [this, weakConn, sharedPeerKey](const std::string& name, int port) {
        if (m_shuttingDown.load()) {
            return;
        }
        auto locked = weakConn.lock();
        if (!locked) {
            return;
        }

        const std::string authKey = locked->getPeerIp() + ":" + std::to_string(port);

        std::function<void(const std::string&, const std::string&, int)> authCb;
        std::shared_ptr<TcpConnection> deadReplacedConn;
        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            *sharedPeerKey = authKey;
            m_peerNames[authKey] = name;

            auto pendIt = std::find(m_pendingConnections.begin(), m_pendingConnections.end(), locked);
            if (pendIt != m_pendingConnections.end()) {
                m_pendingConnections.erase(pendIt);
            }

            auto existingIt = m_connections.find(authKey);
            if (existingIt == m_connections.end() || !existingIt->second || !existingIt->second->isConnected()) {
                if (existingIt != m_connections.end() && existingIt->second && existingIt->second != locked) {
                    deadReplacedConn = existingIt->second;
                }
                m_connections[authKey] = locked;
            } else if (existingIt->second != locked) {
                // Da co ket noi khac toi cung peerKey; giu ket noi nay trong danh sach phu de tiep tuc nhan du lieu neu con
                m_retiredConnections.push_back(locked);
            }

            authCb = onPeerAuthenticated;
        }

        if (deadReplacedConn) {
            deadReplacedConn->close();
        }

        if (authCb) {
            authCb(authKey, name, port);
        }
    };

    conn->onMessageReceived = [this, weakConn, sharedPeerKey](const std::string& text) {
        if (m_shuttingDown.load()) {
            return;
        }
        auto locked = weakConn.lock();
        if (!locked) {
            return;
        }

        ChatMessage msg;
        std::string peerKey;
        bool shouldNotifyUnread = false;
        int unreadCount = 0;
        std::function<void(const std::string&, const ChatMessage&)> msgCb;
        std::function<void(const std::string&, int)> unreadCb;
        std::function<void(const std::string&)> noticeCb;

        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            peerKey = *sharedPeerKey;
            if (peerKey.empty()) {
                peerKey = locked->getPeerKey();
            }
            std::string senderName = locked->getPeerName();
            auto nameIt = m_peerNames.find(peerKey);
            if (nameIt != m_peerNames.end() && !nameIt->second.empty()) {
                senderName = nameIt->second;
            }
            msg = ChatMessage(senderName, text, false);
            m_chatHistories[peerKey].push_back(msg);

            if (peerKey != m_currentPartnerKey) {
                unreadCount = ++m_unreadCounts[peerKey];
                shouldNotifyUnread = true;
                unreadCb = onUnreadCountChanged;
                noticeCb = onNotification;
            }
            msgCb = onNewMessageReceived;
        }

        if (shouldNotifyUnread && unreadCb) {
            unreadCb(peerKey, unreadCount);
        }
        if (shouldNotifyUnread && noticeCb) {
            noticeCb("Tin nhắn mới từ " + msg.sender);
        }
        if (msgCb) {
            msgCb(peerKey, msg);
        }
    };

    conn->onFileRecvProgress = [this, weakConn, sharedPeerKey](const std::string& fileName, int percent) {
        if (m_shuttingDown.load()) {
            return;
        }
        auto locked = weakConn.lock();
        if (!locked) {
            return;
        }
        std::string peerKey;
        std::function<void(const std::string&, const std::string&, int)> cb;
        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            peerKey = *sharedPeerKey;
            if (peerKey.empty()) {
                peerKey = locked->getPeerKey();
            }
            cb = onFileReceiveProgress;
        }
        if (cb) {
            cb(peerKey, fileName, percent);
        }
    };

    conn->onFileRecvFinished = [this, weakConn, sharedPeerKey](const std::string& fileName, const std::string& savePath) {
        if (m_shuttingDown.load()) {
            return;
        }
        auto locked = weakConn.lock();
        if (!locked) {
            return;
        }
        std::string peerKey;
        ChatMessage fileMsg;
        bool shouldNotifyUnread = false;
        int unreadCount = 0;
        std::function<void(const std::string&, const ChatMessage&)> msgCb;
        std::function<void(const std::string&, int)> unreadCb;
        std::function<void(const std::string&)> noticeCb;
        std::function<void(const std::string&, const std::string&, const std::string&)> recvCb;

        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            peerKey = *sharedPeerKey;
            if (peerKey.empty()) {
                peerKey = locked->getPeerKey();
            }
            std::string senderName = locked->getPeerName();
            auto nameIt = m_peerNames.find(peerKey);
            if (nameIt != m_peerNames.end() && !nameIt->second.empty()) {
                senderName = nameIt->second;
            }
            fileMsg = ChatMessage(senderName, "[Đã nhận file] " + fileName + " (Lưu tại: " + savePath + ")", false);
            fileMsg.isFile = true;
            fileMsg.fileName = fileName;
            fileMsg.filePath = savePath;
            m_chatHistories[peerKey].push_back(fileMsg);

            if (peerKey != m_currentPartnerKey) {
                unreadCount = ++m_unreadCounts[peerKey];
                shouldNotifyUnread = true;
                unreadCb = onUnreadCountChanged;
                noticeCb = onNotification;
            }
            msgCb = onNewMessageReceived;
            recvCb = onFileReceived;
        }

        if (shouldNotifyUnread && unreadCb) {
            unreadCb(peerKey, unreadCount);
        }
        if (shouldNotifyUnread && noticeCb) {
            noticeCb("Đã nhận file từ " + fileMsg.sender + ": " + fileName);
        }
        if (recvCb) {
            recvCb(peerKey, fileName, savePath);
        }
        if (msgCb) {
            msgCb(peerKey, fileMsg);
        }
    };

    conn->onFileRecvFailed = [this, weakConn, sharedPeerKey](const std::string& fileName, const std::string& err) {
        if (m_shuttingDown.load()) {
            return;
        }
        auto locked = weakConn.lock();
        if (!locked) {
            return;
        }
        std::string peerKey;
        std::function<void(const std::string&, const std::string&, const std::string&)> cb;
        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            peerKey = *sharedPeerKey;
            if (peerKey.empty()) {
                peerKey = locked->getPeerKey();
            }
            cb = onFileReceiveFailed;
        }
        if (cb) {
            cb(peerKey, fileName, err);
        }
    };

    conn->onDisconnected = [this, rawConn, sharedPeerKey]() {
        if (m_shuttingDown.load()) {
            return;
        }
        std::string peerKey;
        {
            std::lock_guard<std::mutex> lock(m_chatMutex);
            peerKey = *sharedPeerKey;
        }
        removeConnectionInstance(rawConn, peerKey);
    };
}

void ChatManager::removeConnectionInstance(TcpConnection* connPtr, const std::string& knownPeerKey) {
    bool notifyDisconnect = false;
    std::string targetKey = knownPeerKey;
    std::function<void(const std::string&)> discCb;
    std::vector<std::shared_ptr<TcpConnection>> removedConns;

    {
        std::lock_guard<std::mutex> lock(m_chatMutex);

        for (auto it = m_pendingConnections.begin(); it != m_pendingConnections.end();) {
            if (it->get() == connPtr) {
                removedConns.push_back(std::move(*it));
                it = m_pendingConnections.erase(it);
            } else {
                ++it;
            }
        }

        for (auto it = m_retiredConnections.begin(); it != m_retiredConnections.end();) {
            if (it->get() == connPtr) {
                removedConns.push_back(std::move(*it));
                it = m_retiredConnections.erase(it);
            } else {
                ++it;
            }
        }

        if (!targetKey.empty()) {
            auto mapIt = m_connections.find(targetKey);
            if (mapIt != m_connections.end() && mapIt->second.get() == connPtr) {
                removedConns.push_back(std::move(mapIt->second));
                m_connections.erase(mapIt);
                notifyDisconnect = true;
            }
        } else {
            for (auto it = m_connections.begin(); it != m_connections.end(); ++it) {
                if (it->second.get() == connPtr) {
                    targetKey = it->first;
                    removedConns.push_back(std::move(it->second));
                    m_connections.erase(it);
                    notifyDisconnect = true;
                    break;
                }
            }
        }

        if (notifyDisconnect) {
            discCb = onPeerDisconnected;
        }
    }

    // Giai phong shared_ptr ngoai m_chatMutex de tranh deadlock neu ~TcpConnection() goi join() luong worker
    removedConns.clear();

    if (notifyDisconnect && discCb && !targetKey.empty()) {
        discCb(targetKey);
    }
}

void ChatManager::handleIncomingConnection(SOCKET clientSock, const std::string& clientIp) {
    if (clientSock == INVALID_SOCKET) {
        return;
    }
    if (m_shuttingDown.load()) {
        closesocket(clientSock);
        return;
    }

    std::string myName;
    int myPort = 0;
    std::string downloadDir;
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        myName = m_myName;
        myPort = m_myTcpPort;
        downloadDir = m_downloadDir;
    }

    auto conn = std::make_shared<TcpConnection>(clientSock, clientIp);
    conn->setDownloadDir(downloadDir);
    attachCallbacks(conn, "");

    // Gui AUTH truoc khi bat dau vong nhan de dam bao AUTH luon di truoc moi phan hoi
    if (!conn->sendAuth(myName, myPort)) {
        conn->close();
        return;
    }

    bool shouldClose = false;
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        if (m_shuttingDown.load()) {
            shouldClose = true;
        } else {
            m_pendingConnections.push_back(conn);
            m_trackedConnections.erase(
                std::remove_if(m_trackedConnections.begin(), m_trackedConnections.end(),
                               [](const std::weak_ptr<TcpConnection>& wp) { return wp.expired(); }),
                m_trackedConnections.end());
            m_trackedConnections.push_back(conn);
        }
    }

    if (shouldClose) {
        conn->close();
        return;
    }

    conn->start();
}

std::shared_ptr<TcpConnection> ChatManager::getOrCreateConnection(const std::string& ip, int port) {
    if (ip.empty() || port <= 0 || port > 65535 || m_shuttingDown.load()) {
        return nullptr;
    }

    const std::string peerKey = ip + ":" + std::to_string(port);
    std::string myName;
    int myPort = 0;
    std::string downloadDir;

    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        auto it = m_connections.find(peerKey);
        if (it != m_connections.end() && it->second && it->second->isConnected()) {
            return it->second;
        }
        myName = m_myName;
        myPort = m_myTcpPort;
        downloadDir = m_downloadDir;
    }

    const SOCKET sock = connectWithTimeout(ip, port, kConnectTimeoutMs);
    if (sock == INVALID_SOCKET) {
        return nullptr;
    }

    auto newConn = std::make_shared<TcpConnection>(sock, ip, port);
    newConn->setDownloadDir(downloadDir);
    attachCallbacks(newConn, peerKey);

    // Gui AUTH truoc khi dua vao m_connections de khong bao gio bi sendMessage() vuot mat AUTH
    if (!newConn->sendAuth(myName, myPort)) {
        newConn->close();
        return nullptr;
    }

    std::shared_ptr<TcpConnection> activeConn;
    std::shared_ptr<TcpConnection> deadReplacedConn;
    bool needCloseNew = false;
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        if (m_shuttingDown.load()) {
            needCloseNew = true;
        } else {
            auto it = m_connections.find(peerKey);
            if (it != m_connections.end() && it->second && it->second->isConnected()) {
                activeConn = it->second;
                needCloseNew = true;
            } else {
                if (it != m_connections.end() && it->second) {
                    deadReplacedConn = it->second;
                }
                m_connections[peerKey] = newConn;
                m_trackedConnections.erase(
                    std::remove_if(m_trackedConnections.begin(), m_trackedConnections.end(),
                                   [](const std::weak_ptr<TcpConnection>& wp) { return wp.expired(); }),
                    m_trackedConnections.end());
                m_trackedConnections.push_back(newConn);
                activeConn = newConn;
            }
        }
    }

    if (deadReplacedConn) {
        deadReplacedConn->close();
    }

    if (needCloseNew) {
        newConn->close();
        return activeConn;
    }

    newConn->start();
    return newConn;
}

bool ChatManager::sendMessage(const std::string& text) {
    std::string partnerKey;
    std::string myName;
    std::shared_ptr<TcpConnection> conn;

    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        partnerKey = m_currentPartnerKey;
        myName = m_myName;
        auto it = m_connections.find(partnerKey);
        if (it != m_connections.end() && it->second && it->second->isConnected()) {
            conn = it->second;
        }
    }

    if (partnerKey.empty()) {
        return false;
    }

    if (!conn) {
        std::string ip;
        int port = 0;
        if (!parsePeerKey(partnerKey, ip, port)) {
            return false;
        }
        conn = getOrCreateConnection(ip, port);
        if (!conn || !conn->isConnected()) {
            return false;
        }
    }

    if (!conn->sendMsg(text)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        m_chatHistories[partnerKey].emplace_back(myName, text, true);
    }
    return true;
}

void ChatManager::sendFile(const std::string& filePath,
                           std::function<void(int percent)> onProgress,
                           std::function<void(bool success, const std::string& err)> onFinished) {
    std::string partnerKey;
    std::string myName;
    std::shared_ptr<TcpConnection> conn;

    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        partnerKey = m_currentPartnerKey;
        myName = m_myName;
        auto it = m_connections.find(partnerKey);
        if (it != m_connections.end() && it->second && it->second->isConnected()) {
            conn = it->second;
        }
    }

    if (partnerKey.empty()) {
        if (onFinished) {
            onFinished(false, "Chưa chọn người nhận");
        }
        return;
    }

    if (!conn) {
        std::string ip;
        int port = 0;
        if (!parsePeerKey(partnerKey, ip, port)) {
            if (onFinished) {
                onFinished(false, "Không thể kết nối TCP tới người nhận");
            }
            return;
        }
        conn = getOrCreateConnection(ip, port);
        if (!conn || !conn->isConnected()) {
            if (onFinished) {
                onFinished(false, "Không thể kết nối TCP tới người nhận");
            }
            return;
        }
    }

    if (!conn) {
        if (onFinished) {
            onFinished(false, "Mất kết nối với người nhận");
        }
        return;
    }

    const std::string fileName = extractBaseNameUtf8(filePath);
    conn->sendFileAsync(
        filePath,
        std::move(onProgress),
        [this, conn, partnerKey, myName, fileName, filePath, onFinished](bool success, const std::string& err) {
            if (success && !m_shuttingDown.load()) {
                std::lock_guard<std::mutex> lock(m_chatMutex);
                ChatMessage sentFileMsg(myName, "[File đính kèm] " + fileName, true);
                sentFileMsg.isFile = true;
                sentFileMsg.fileName = fileName;
                sentFileMsg.filePath = filePath;
                m_chatHistories[partnerKey].push_back(std::move(sentFileMsg));
            }
            if (onFinished) {
                onFinished(success, err);
            }
        });
}

std::vector<ChatMessage> ChatManager::getHistory(const std::string& peerKey) const {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    auto it = m_chatHistories.find(peerKey);
    if (it != m_chatHistories.end()) {
        return it->second;
    }
    return {};
}

int ChatManager::getUnreadCount(const std::string& peerKey) const {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    auto it = m_unreadCounts.find(peerKey);
    if (it != m_unreadCounts.end()) {
        return it->second;
    }
    return 0;
}

bool ChatManager::isPeerConnected(const std::string& peerKey) const {
    std::lock_guard<std::mutex> lock(m_chatMutex);
    auto it = m_connections.find(peerKey);
    return it != m_connections.end() && it->second && it->second->isConnected();
}

// Ngat ket noi TCP voi peer chi dinh (bao gom ca ket noi song song cu neu co trong m_retiredConnections)
void ChatManager::disconnectPeer(const std::string& peerKey) {
    std::vector<std::shared_ptr<TcpConnection>> toClose;
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        auto it = m_connections.find(peerKey);
        if (it != m_connections.end()) {
            if (it->second) {
                toClose.push_back(it->second);
            }
            m_connections.erase(it);
        }

        for (auto retIt = m_retiredConnections.begin(); retIt != m_retiredConnections.end();) {
            if (*retIt && (*retIt)->getPeerKey() == peerKey) {
                toClose.push_back(std::move(*retIt));
                retIt = m_retiredConnections.erase(retIt);
            } else {
                ++retIt;
            }
        }
    }
    for (auto& conn : toClose) {
        conn->sendBye();
        conn->close();
    }
}

void ChatManager::closeAllConnections() {
    m_shuttingDown.store(true);
    std::vector<std::shared_ptr<TcpConnection>> toClose;
    auto addUnique = [&toClose](const std::shared_ptr<TcpConnection>& conn) {
        if (conn && std::find(toClose.begin(), toClose.end(), conn) == toClose.end()) {
            toClose.push_back(conn);
        }
    };
    {
        std::lock_guard<std::mutex> lock(m_chatMutex);
        for (auto& pair : m_connections) {
            addUnique(pair.second);
        }
        for (auto& conn : m_pendingConnections) {
            addUnique(conn);
        }
        for (auto& conn : m_retiredConnections) {
            addUnique(conn);
        }
        for (auto& wp : m_trackedConnections) {
            addUnique(wp.lock());
        }
        m_connections.clear();
        m_pendingConnections.clear();
        m_retiredConnections.clear();
        m_trackedConnections.clear();
    }

    for (auto& conn : toClose) {
        conn->sendBye();
        conn->close();
    }
}

void ChatManager::clearAllData() {
    closeAllConnections();
    std::lock_guard<std::mutex> lock(m_chatMutex);
    m_currentPartnerKey.clear();
    m_peerNames.clear();
    m_chatHistories.clear();
    m_unreadCounts.clear();
}
