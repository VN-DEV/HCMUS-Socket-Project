#pragma once

#include "network/UdpDiscovery.h"
#include "network/TcpServer.h"
#include "chat/ChatManager.h"

#include <QMainWindow>
#include <QListWidget>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QComboBox>
#include <QLabel>
#include <QProgressBar>
#include <QTimer>
#include <map>
#include <set>
#include <vector>
#include <string>
#include <memory>
#include <atomic>
#include <cstdint>
#include <functional>

/*
 * ============================================================================
 * TAP TIN: src/ui/MainWindow.h
 * NGUOI PHU TRACH: Nguyen Manh Tri (Tich hop backend mang: Do Duy Truong)
 *
 * MO TA:
 * Cua so giao dien chinh ket noi day du UDP Peer Discovery, TCP Server,
 * TcpConnection va ChatManager de nhan tin va truyen file P2P thoi gian thuc.
 * ============================================================================
 */

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Cap nhat thong tin ban than va khoi dong TcpServer + UdpDiscovery
    void setMyProfile(const QString& name, const QString& ip, int port);

    // Them hoac cap nhat mot peer vao danh sach ban be online
    void addOrUpdatePeer(const QString& name, const QString& ip, int port, const QString& status, int unreadCount = 0);

    // Xoa mot peer khoi danh sach khi bi timeout 10s
    void removePeer(const QString& peerKey);

    // Them mot tin nhan vao khung chat theo dang bong bong Messenger
    void appendChatMessage(const QString& sender, const QString& text, const QString& timeStr, bool isMine);

    // Cap nhat tien do truyen nhan file (%)
    void setFileProgress(int percent, const QString& statusText);

    // An thanh tien do truyen file
    void hideFileProgress();

private slots:
    void onSendMessageClicked();
    void onSendFileClicked();
    void onPeerSelected(QListWidgetItem* item);
    void onRefreshPeerList();
    void onStatusChanged(int index);
    void onConnectIpClicked();
    void onLeaveChatClicked();
    void onToggleTheme();
    void onDisconnectClicked();

private:
    void setupUi();
    void setupBackendCallbacks();
    void applyStyleSheet();
    void renderMessageBubble(const QString& sender, const QString& text, const QString& timeStr, bool isMine);
    void renderFileBubble(const QString& sender, const QString& fileName, const QString& filePath, qint64 fileSize, const QString& timeStr, bool isMine);
    void revealFileInFolder(const QString& filePath);
    QString ensureFileAutoDownloaded(const QString& sourcePath, const QString& fileName);
    void appendSystemNotice(const QString& text, bool isError = false);
    void showNotification(const QString& text, bool isAlert = false);
    void updatePeerUnreadBadge(const QString& peerKey, int unreadCount);
    void scrollToBottom();
    void startFileTransferUi(const QString& filePath, const QString& fileName, qint64 fileSize, const QString& targetKey);
    void finishOneFileTransferUi(int hideDelayMs);
    void launchConnectTask(std::function<void()> fn);
    void reapFinishedConnectTasks();
    void joinAllConnectTasks();

    struct ConnectTask {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };

    // Cac thanh phan cot trai (Sidebar)
    QLabel* m_myProfileLabel = nullptr;
    QLabel* m_myEndpointLabel = nullptr;
    QComboBox* m_statusCombo = nullptr;
    QLabel* m_peerCountLabel = nullptr;
    QPushButton* m_connectIpBtn = nullptr;
    QListWidget* m_peerListWidget = nullptr;

    // Cac thanh phan cot phai (Chat Area)
    QLabel* m_partnerHeaderLabel = nullptr;
    QLabel* m_partnerStatusLabel = nullptr;
    QLabel* m_connectedBadge = nullptr;
    QPushButton* m_leaveChatBtn = nullptr;
    QPushButton* m_disconnectBtn = nullptr;
    QPushButton* m_themeBtn = nullptr;
    QLabel* m_notifyBanner = nullptr;
    QTimer* m_notifyTimer = nullptr;

    QScrollArea* m_chatScrollArea = nullptr;
    QWidget* m_scrollContent = nullptr;
    QVBoxLayout* m_messagesLayout = nullptr;

    QProgressBar* m_fileProgressBar = nullptr;
    QLabel* m_fileProgressLabel = nullptr;
    QWidget* m_fileProgressContainer = nullptr;

    QPushButton* m_sendFileBtn = nullptr;
    QLineEdit* m_messageInput = nullptr;
    QPushButton* m_sendBtn = nullptr;
    bool m_isDarkMode = false;

    QString m_currentPeerKey;
    QString m_currentPeerName;
    QString m_myName = "";
    int m_myTcpPort = 0;

    UdpDiscovery m_UdpDiscovery;
    TcpServer m_tcpServer;
    ChatManager m_chatManager;
    QTimer* m_refreshTimer = nullptr;
    QTimer* m_hideProgressTimer = nullptr;
    std::vector<ConnectTask> m_connectTasks;
    std::set<QString> m_manualPeers;
    std::set<QString> m_receivingPeers;
    std::map<QString, QString> m_downloadedFiles;
    QString m_downloadDirPath;
    int m_activeFileTransfers = 0;
    std::size_t m_renderedMsgCount = 0;
    std::atomic<std::uint64_t> m_sessionId{0};
};
