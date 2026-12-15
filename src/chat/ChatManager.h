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
 * Lop trung tam dieu phoi phien (Session Coordinator) cua ung dung:
 * - Quan ly danh sach cac ket noi TCP dang mo voi tung ban chat (ca chieu di va den).
 * - Luu tru lich su tin nhan trong RAM theo tung peer ("IP:Port").
 * - Quan ly so tin nhan chua doc (unread count) khi nhan tin nhan hoac tep tin
 *   tu peer khong phai la nguoi dang mo khung chat hien tai.
 * ============================================================================
 */

class ChatManager {
public:
    ChatManager();
    ~ChatManager();

    ChatManager(const ChatManager&) = delete;
    ChatManager& operator=(const ChatManager&) = delete;

    // Chon ban chat hien tai (khi nguoi dung nhap vao danh sach peer tren giao dien)
    void selectPartner(const std::string& peerKey);
    std::string getCurrentPartnerKey() const;

    // Lay ket noi TCP san co toi peer hoac chu dong mo ket noi moi neu chua co
    std::shared_ptr<TcpConnection> getOrCreateConnection(const std::string& ip, int port);

    // Tiep nhan ket noi TCP den tu TcpServer::onNewConnection
    void handleIncomingConnection(SOCKET clientSock, const std::string& clientIp);

    // Gui tin nhan van ban toi ban chat hien tai
    bool sendMessage(const std::string& text);

    // Gui tep tin bat dong bo toi ban chat hien tai
    void sendFile(const std::string& filePath,
                  std::function<void(int percent)> onProgress,
                  std::function<void(bool success, const std::string& err)> onFinished);

    // Lay lich su tro chuyen voi mot peer theo khoa "IP:Port"
    std::vector<ChatMessage> getHistory(const std::string& peerKey) const;

    // Lay so tin nhan chua doc tu mot peer
    int getUnreadCount(const std::string& peerKey) const;

    // Kiem tra trang thai ket noi TCP voi mot peer
    bool isPeerConnected(const std::string& peerKey) const;

    // Ngat ket noi voi mot peer cu the hoac dong toan bo ket noi
    void disconnectPeer(const std::string& peerKey);
    void closeAllConnections();
    void clearAllData();

    // Thiet lap thong tin ban than va thu muc luu tep tai ve
    void setMyInfo(const std::string& name, int tcpPort);
    void setDownloadDir(const std::string& dir);
    void setPeerDisplayName(const std::string& peerKey, const std::string& name);

    // Cac callback thong bao su kien len tang Giao dien (UI)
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
    std::map<std::string, std::shared_ptr<TcpConnection>> m_connections;     // Khoa: "IP:Port"
    std::vector<std::shared_ptr<TcpConnection>> m_pendingConnections;       // Dang cho goi AUTH dinh danh
    std::vector<std::shared_ptr<TcpConnection>> m_retiredConnections;       // Ket noi song song cu chua dong han
    std::vector<std::weak_ptr<TcpConnection>> m_trackedConnections;         // Theo doi moi ket noi de dong sach khi tat
    std::map<std::string, std::string> m_peerNames;                         // Khoa "IP:Port" -> Ten hien thi
    std::map<std::string, std::vector<ChatMessage>> m_chatHistories;        // Lich su theo "IP:Port"
    std::map<std::string, int> m_unreadCounts;                              // So tin chua doc theo "IP:Port"
};
