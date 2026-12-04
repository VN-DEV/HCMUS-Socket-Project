#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include <atomic>
#include <functional>
#include "models/Peer.h"
#include "models/ChatMessage.h"
#include "network/TcpConnection.h"

/*
 * ============================================================================
 * FILE: src/chat/ChatManager.h
 * NGUOI PHU TRACH: Mai Huu Tri (Bo sung hoan thien: Do Duy Truong)
 *
 * MO TA:
 * Class nay dong vai tro la trung tam dieu phoi (Session Coordinator) cua ung dung:
 * - Quan ly danh sach cac ket noi TCP dang mo voi tung ban chat (ca chieu di va den).
 * - Luu tru lich su tin nhan theo tung peer.
 * - Quan ly so tin nhan chua doc (unread count) khi nhan tin tu peer khong phai
 *   la nguoi dang mo chat hien tai.
 * ============================================================================
 */

class ChatManager {
public:
    ChatManager();
    ~ChatManager();

    ChatManager(const ChatManager&) = delete;
    ChatManager& operator=(const ChatManager&) = delete;

    // Chon ban chat hien tai (khi click vao danh sach peer tren GUI)
    void selectPartner(const std::string& peerKey);
    std::string getCurrentPartnerKey() const;

    // Ket noi toi peer neu chua co ket noi
    TcpConnection* getOrCreateConnection(const std::string& ip, int port);

    // Tiep nhan ket noi TCP den tu TcpServer::onNewConnection
    void handleIncomingConnection(SOCKET clientSock, const std::string& clientIp);

    // Gui tin nhan toi ban chat hien tai
    bool sendMessage(const std::string& text);

    // Gui file toi ban chat hien tai
    void sendFile(const std::string& filePath,
                  std::function<void(int percent)> onProgress,
                  std::function<void(bool success, const std::string& err)> onFinished);

    // Lay lich su chat voi 1 peer
    std::vector<ChatMessage> getHistory(const std::string& peerKey) const;

    // Lay so tin nhan chua doc tu 1 peer
    int getUnreadCount(const std::string& peerKey) const;

    // Kiem tra trang thai ket noi voi peer
    bool isPeerConnected(const std::string& peerKey) const;

    // Ngat ket noi voi 1 peer cu the hoac tat ca
    void disconnectPeer(const std::string& peerKey);
    void closeAllConnections();
    void clearAllData();

    // Thiet lap thong tin cua ban than va thu muc tai file
    void setMyInfo(const std::string& name, int tcpPort);
    void setDownloadDir(const std::string& dir);
    void setPeerDisplayName(const std::string& peerKey, const std::string& name);

    // Callbacks bao len tang Giao dien (UI)
    std::function<void(const std::string& peerKey, const ChatMessage& msg)> onNewMessageReceived;
    std::function<void(const std::string& peerKey, int count)> onUnreadCountChanged;
    std::function<void(const std::string& notice)> onNotification;
    std::function<void(const std::string& peerKey, const std::string& name, int port)> onPeerAuthenticated;
    std::function<void(const std::string& peerKey, const std::string& fileName, int percent)> onFileReceiveProgress;
    std::function<void(const std::string& peerKey, const std::string& fileName, const std::string& savePath)> onFileReceived;
    std::function<void(const std::string& peerKey, const std::string& fileName, const std::string& err)> onFileReceiveFailed;
    std::function<void(const std::string& peerKey)> onPeerDisconnected;

private:
    void attachCallbacks(const std::shared_ptr<TcpConnection>& conn, const std::string& initialPeerKey);
    void removeConnectionInstance(TcpConnection* connPtr, const std::string& knownPeerKey);
    static bool parsePeerKey(const std::string& peerKey, std::string& outIp, int& outPort);
    static SOCKET connectWithTimeout(const std::string& ip, int port, int timeoutMs);

    std::string m_myName = "User";
    int m_myTcpPort = 0;
    std::string m_downloadDir = "downloads";
    std::string m_currentPartnerKey;
    std::atomic<bool> m_shuttingDown{false};

    mutable std::mutex m_chatMutex;
    std::map<std::string, std::shared_ptr<TcpConnection>> m_connections;     // Key: "IP:Port"
    std::vector<std::shared_ptr<TcpConnection>> m_pendingConnections;       // Cho AUTH
    std::vector<std::shared_ptr<TcpConnection>> m_retiredConnections;       // Ket noi song song cu
    std::map<std::string, std::string> m_peerNames;                         // Key -> display name
    std::map<std::string, std::vector<ChatMessage>> m_chatHistories;        // Key: "IP:Port"
    std::map<std::string, int> m_unreadCounts;                              // Key: "IP:Port"
};
