#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <functional>

/*
 * ============================================================================
 * TAP TIN: src/network/TcpConnection.h
 * NGUOI PHU TRACH: Do Duy Truong (Chat 1-1 & Dong bo) & Mai Huu Tri (Truyen File)
 *
 * MO TA:
 * Class quan ly mot ket noi TCP truc tiep 1-1 voi mot ban chat:
 * - Gui/nhan tin nhan chat thoi gian thuc.
 * - Gui/nhan file nhi phan theo khoi 64KB tren luong rieng (khong nghen chat).
 * - Boc tach goi tin theo dung chuan framing (AUTH, MSG, FILE, BYE).
 * ============================================================================
 */

class TcpConnection {
public:
    TcpConnection(SOCKET sock, const std::string& peerIp, int peerPort = 0);
    ~TcpConnection();

    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;

    // Khoi dong luong nhan du lieu (receiverLoop)
    void start();

    // Dong ket noi an toan va cho cac luong worker ket thuc
    void close();

    // Gui goi tin bat tay dinh danh AUTH|<myName>|<myTcpPort>|
    bool sendAuth(const std::string& myName, int myTcpPort);

    // Gui tin nhan chat MSG|<length>|<text>
    bool sendMsg(const std::string& text);

    // Gui goi bao ngat ket noi chu dong BYE|
    bool sendBye();

    // Gui file khong lam nghen giao dien (chay tren luong rieng, chunk 64KB)
    void sendFileAsync(const std::string& filePath,
                       std::function<void(int percent)> onProgress,
                       std::function<void(bool success, const std::string& err)> onFinished);

    void setPeerInfo(const std::string& name, int port);
    void setDownloadDir(const std::string& dir);

    bool isConnected() const { return m_connected.load(); }
    std::string getPeerIp() const { return m_peerIp; }
    int getPeerPort() const;
    std::string getPeerName() const;
    std::string getPeerKey() const;

    // Callbacks thong bao su kien len ChatManager / UI
    std::function<void(const std::string& name, int port)> onAuthenticated;
    std::function<void(const std::string& text)> onMessageReceived;
    std::function<void(const std::string& fileName, int percent)> onFileRecvProgress;
    std::function<void(const std::string& fileName, const std::string& savePath)> onFileRecvFinished;
    std::function<void(const std::string& fileName, const std::string& err)> onFileRecvFailed;
    std::function<void()> onDisconnected;

private:
    void receiverLoop();
    void sendFileWorker(std::string filePath,
                        std::function<void(int percent)> onProgress,
                        std::function<void(bool success, const std::string& err)> onFinished);
    bool sendBytes(const std::string& bytes);
    void drainPendingMessagesLocked(SOCKET sock);
    void closeSocket();

    std::atomic<SOCKET> m_sock{INVALID_SOCKET};
    std::string m_peerIp;
    int m_peerPort = 0;
    std::string m_peerName = "Unknown";
    bool m_authenticated = false;
    std::string m_downloadDir = "downloads";

    std::atomic<bool> m_connected{false};
    std::atomic<bool> m_started{false};
    std::atomic<bool> m_closing{false};

    bool m_fileSending = false;
    std::vector<std::string> m_pendingMsgs;

    std::thread m_recvThread;
    std::thread m_fileThread;
    std::mutex m_sendMutex;
    std::mutex m_queueMutex;
    mutable std::mutex m_peerMutex;
    std::mutex m_closeMutex;
    std::mutex m_recvThreadMutex;
    std::mutex m_fileThreadMutex;
};
