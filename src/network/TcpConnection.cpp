#include "TcpConnection.h"
#include "protocol/Protocol.h"
#include <mstcpip.h>
#include <iostream>
#include <fstream>
#include <vector>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <system_error>

/*
 * ============================================================================
 * TAP TIN: src/network/TcpConnection.cpp
 * NGUOI PHU TRACH: Do Duy Truong (Chat 1-1 & Dong bo) & Mai Huu Tri (Truyen File)
 *
 * MO TA:
 * Hien thuc ket noi TCP 1-1 theo framing chuan (AUTH, MSG, FILE, BYE):
 * - Doc chinh xac du byte chong dinh/cat goi (Packet Sticking / Fragmentation).
 * - Truyen va nhan tep tin nhi phan theo khoi 64 KB tren luong rieng,
 *   luu tep tam .part va tu dong xoa neu ket noi bi ngat giua chung.
 * - Xep hang tin nhan gui trong luc dang truyen file de khong lam hong luong byte.
 * ============================================================================
 */

namespace {

constexpr std::size_t kMaxHeaderFieldSize = 4096;
constexpr std::uint64_t kMaxMessageSize = 16 * 1024 * 1024;
constexpr std::size_t kFileChunkSize = 64 * 1024;

// Cho phep recv() kiem tra co dong/ngat ket noi dinh ky 100ms de tranh dong handle khi thread dang chan
int receiveChunkInterruptible(SOCKET sock,
                              char* buffer,
                              int maxLen,
                              const std::atomic<bool>& connected,
                              const std::atomic<bool>& closing) {
    while (connected.load() && !closing.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(sock, &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 100000;

        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (!connected.load() || closing.load()) {
            return -1;
        }
        if (ready == 0) {
            continue;
        }
        if (ready == SOCKET_ERROR) {
            return -1;
        }
        return recv(sock, buffer, maxLen, 0);
    }
    return -1;
}

// Lap recv() cho den khi nhan du chinh xac size byte tu socket TCP
bool receiveExact(SOCKET sock,
                  char* buffer,
                  std::size_t size,
                  const std::atomic<bool>& connected,
                  const std::atomic<bool>& closing) {
    std::size_t received = 0;
    while (received < size) {
        const int amount = static_cast<int>(std::min<std::size_t>(
            size - received, static_cast<std::size_t>((std::numeric_limits<int>::max)())));
        const int result = receiveChunkInterruptible(sock, buffer + received, amount, connected, closing);
        if (result <= 0) {
            return false;
        }
        received += static_cast<std::size_t>(result);
    }
    return true;
}

bool receiveField(SOCKET sock,
                  std::string& field,
                  std::size_t maxSize,
                  const std::atomic<bool>& connected,
                  const std::atomic<bool>& closing) {
    field.clear();
    while (true) {
        char byte = '\0';
        if (!receiveExact(sock, &byte, 1, connected, closing)) {
            return false;
        }
        if (byte == '|') {
            return true;
        }
        if (field.size() == maxSize) {
            return false;
        }
        field.push_back(byte);
    }
}

void enableTcpKeepAlive(SOCKET sock) {
    if (sock == INVALID_SOCKET) {
        return;
    }
    BOOL keepAlive = TRUE;
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE,
               reinterpret_cast<const char*>(&keepAlive), sizeof(keepAlive));

    tcp_keepalive ka{};
    ka.onoff = 1;
    ka.keepalivetime = 5000;     // 5 giay khong hoat dong thi bat dau do
    ka.keepaliveinterval = 1000; // Moi 1 giay gui 1 goi keep-alive probe
    DWORD bytesReturned = 0;
    WSAIoctl(sock, SIO_KEEPALIVE_VALS, &ka, sizeof(ka),
             nullptr, 0, &bytesReturned, nullptr, nullptr);
}

bool isWindowsReservedDeviceName(const std::string& fileName) {
    const std::size_t dotPos = fileName.find('.');
    std::string stem = (dotPos == std::string::npos) ? fileName : fileName.substr(0, dotPos);
    for (char& ch : stem) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") {
        return true;
    }
    if (stem.size() == 4 &&
        (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
        stem[3] >= '1' && stem[3] <= '9') {
        return true;
    }
    return false;
}

bool parseUnsigned(const std::string& text, std::uint64_t& value) {
    if (text.empty()) {
        return false;
    }
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto result = std::from_chars(begin, end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

bool sendAllRaw(SOCKET sock, const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
        const int amount = static_cast<int>(std::min<std::size_t>(
            size - sent, static_cast<std::size_t>((std::numeric_limits<int>::max)())));
        const int result = send(sock, data + sent, amount, 0);
        if (result == SOCKET_ERROR || result == 0) {
            return false;
        }
        sent += static_cast<std::size_t>(result);
    }
    return true;
}

bool sendAll(SOCKET sock, const std::string& bytes) {
    return sendAllRaw(sock, bytes.data(), bytes.size());
}

std::filesystem::path utf8ToPath(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (wideLen <= 0) {
        return std::filesystem::path(utf8);
    }
    std::wstring wide(static_cast<std::size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wideLen);
    return std::filesystem::path(wide);
}

std::string pathToUtf8(const std::filesystem::path& p) {
    const std::wstring wide = p.wstring();
    if (wide.empty()) {
        return {};
    }
    const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) {
        return p.string();
    }
    std::string utf8(static_cast<std::size_t>(utf8Len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), utf8Len, nullptr, nullptr);
    return utf8;
}

// Chuan hoa ten tep tin: loai bo duong dan cha (chong path traversal) va ky tu cam tren Windows
std::string sanitizeFileName(const std::string& rawName) {
    const std::size_t pos = rawName.find_last_of("/\\");
    std::string name = (pos == std::string::npos) ? rawName : rawName.substr(pos + 1);
    for (char& ch : name) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 32 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
            ch = '_';
        }
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        if (name == "." || name == "..") {
            name.clear();
            break;
        }
        name.pop_back();
    }
    if (name.empty() || name == "." || name == "..") {
        return "received_file";
    }
    if (isWindowsReservedDeviceName(name)) {
        name = "_" + name;
    }
    return name;
}

// Tao duong dan luu tep khong trung lap; neu da ton tai thi tu them hau to (1), (2)...
std::filesystem::path buildUniqueTargetPath(const std::filesystem::path& dir,
                                            const std::string& fileName,
                                            const std::string& extraSuffix = "") {
    const std::filesystem::path baseName = utf8ToPath(fileName);
    const std::filesystem::path stem = baseName.stem();
    const std::filesystem::path ext = baseName.extension();

    std::filesystem::path candidate = dir / utf8ToPath(fileName + extraSuffix);
    std::error_code ec;
    int counter = 1;
    while (std::filesystem::exists(candidate, ec)) {
        const std::string numbered = pathToUtf8(stem) + " (" + std::to_string(counter++) + ")" + pathToUtf8(ext) + extraSuffix;
        candidate = dir / utf8ToPath(numbered);
    }
    return candidate;
}

} // namespace

TcpConnection::TcpConnection(SOCKET sock, const std::string& peerIp, int peerPort)
    : m_sock(sock), m_peerIp(peerIp), m_peerPort(peerPort) {
    if (sock != INVALID_SOCKET) {
        enableTcpKeepAlive(sock);
    }
    m_connected.store(sock != INVALID_SOCKET);
}

TcpConnection::~TcpConnection() {
    close();
}

void TcpConnection::start() {
    if (m_sock.load() == INVALID_SOCKET || !m_connected.load() || m_closing.load()) {
        return;
    }
    bool expected = false;
    if (!m_started.compare_exchange_strong(expected, true)) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_recvThreadMutex);
    try {
        m_recvThread = std::thread(&TcpConnection::receiverLoop, this);
    } catch (const std::system_error& error) {
        m_started.store(false);
        std::cerr << "TcpConnection::start could not create receiver thread: "
                  << error.what() << '\n';
        m_connected.store(false);
        shutdownSocket();
    }
}

void TcpConnection::close() {
    m_closing.store(true);
    m_connected.store(false);
    shutdownSocket();

    {
        std::lock_guard<std::mutex> lock(m_recvThreadMutex);
        if (m_recvThread.joinable()) {
            if (std::this_thread::get_id() == m_recvThread.get_id()) {
                m_recvThread.detach();
            } else {
                m_recvThread.join();
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_fileThreadMutex);
        if (m_fileThread.joinable()) {
            if (std::this_thread::get_id() == m_fileThread.get_id()) {
                m_fileThread.detach();
            } else {
                m_fileThread.join();
            }
        }
    }

    {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        closeSocket();
    }
}

bool TcpConnection::sendAuth(const std::string& myName, int myTcpPort) {
    if (myName.empty() || myName.find('|') != std::string::npos ||
        myTcpPort < 1 || myTcpPort > 65535) {
        std::cerr << "TcpConnection::sendAuth received invalid peer identity\n";
        return false;
    }
    return sendBytes(Protocol::buildTcpAuth(myName, myTcpPort));
}

bool TcpConnection::sendMsg(const std::string& text) {
    if (text.size() > kMaxMessageSize) {
        std::cerr << "TcpConnection::sendMsg rejected a message larger than 16 MiB\n";
        return false;
    }
    if (!m_connected.load() || m_closing.load()) {
        return false;
    }

    const std::string frame = Protocol::buildTcpMsg(text);

    std::unique_lock<std::mutex> sendLock(m_sendMutex, std::try_to_lock);
    if (!sendLock.owns_lock()) {
        {
            std::lock_guard<std::mutex> qLock(m_queueMutex);
            if (m_fileSending) {
                if (!m_connected.load() || m_closing.load()) {
                    return false;
                }
                m_pendingMsgs.push_back(frame);
                return true;
            }
        }
        sendLock.lock();
    }

    const SOCKET sock = m_sock.load();
    if (!m_connected.load() || m_closing.load() || sock == INVALID_SOCKET) {
        return false;
    }
    if (!sendAll(sock, frame)) {
        std::cerr << "TcpConnection::sendMsg failed: " << WSAGetLastError() << '\n';
        m_connected.store(false);
        sendLock.unlock();
        shutdownSocket();
        return false;
    }
    return true;
}

bool TcpConnection::sendBye() {
    if (!m_connected.load() || m_closing.load()) {
        return false;
    }
    std::unique_lock<std::mutex> sendLock(m_sendMutex, std::try_to_lock);
    if (!sendLock.owns_lock()) {
        return false;
    }
    const SOCKET sock = m_sock.load();
    if (!m_connected.load() || sock == INVALID_SOCKET) {
        return false;
    }
    return sendAll(sock, Protocol::buildTcpBye());
}

void TcpConnection::setPeerInfo(const std::string& name, int port) {
    std::lock_guard<std::mutex> lock(m_peerMutex);
    if (!name.empty()) {
        m_peerName = name;
    }
    if (port > 0 && port <= 65535) {
        m_peerPort = port;
    }
}

void TcpConnection::setDownloadDir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(m_peerMutex);
    if (!dir.empty()) {
        m_downloadDir = dir;
    }
}

int TcpConnection::getPeerPort() const {
    std::lock_guard<std::mutex> lock(m_peerMutex);
    return m_peerPort;
}

std::string TcpConnection::getPeerName() const {
    std::lock_guard<std::mutex> lock(m_peerMutex);
    return m_peerName;
}

std::string TcpConnection::getPeerKey() const {
    std::lock_guard<std::mutex> lock(m_peerMutex);
    return m_peerIp + ":" + std::to_string(m_peerPort);
}

bool TcpConnection::sendBytes(const std::string& bytes) {
    bool success = false;
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        const SOCKET sock = m_sock.load();
        if (m_connected.load() && !m_closing.load() && sock != INVALID_SOCKET) {
            success = sendAll(sock, bytes);
            if (!success) {
                std::cerr << "TcpConnection send failed: " << WSAGetLastError() << '\n';
            }
        } else {
            std::cerr << "TcpConnection cannot send because the connection is closed\n";
        }
    }
    if (!success) {
        m_connected.store(false);
        shutdownSocket();
    }
    return success;
}

// Xa toan bo tin nhan dang cho trong m_pendingMsgs sau khi luong gui tep ket thuc
void TcpConnection::drainPendingMessagesLocked(SOCKET sock) {
    while (true) {
        std::vector<std::string> pending;
        {
            std::lock_guard<std::mutex> qLock(m_queueMutex);
            if (m_pendingMsgs.empty()) {
                m_fileSending = false;
                break;
            }
            pending.swap(m_pendingMsgs);
        }
        for (const auto& frame : pending) {
            if (!m_connected.load() || m_closing.load() || sock == INVALID_SOCKET ||
                !sendAll(sock, frame)) {
                std::lock_guard<std::mutex> qLock(m_queueMutex);
                m_pendingMsgs.clear();
                m_fileSending = false;
                return;
            }
        }
    }
}

void TcpConnection::shutdownSocket() {
    std::lock_guard<std::mutex> closeLock(m_closeMutex);
    const SOCKET sock = m_sock.load();
    if (sock == INVALID_SOCKET) {
        return;
    }
    shutdown(sock, SD_BOTH);
}

void TcpConnection::closeSocket() {
    std::lock_guard<std::mutex> closeLock(m_closeMutex);
    const SOCKET sock = m_sock.exchange(INVALID_SOCKET);
    if (sock == INVALID_SOCKET) {
        return;
    }
    shutdown(sock, SD_BOTH);
    closesocket(sock);
}

// Khoi tao luong nen gui tep tin; chi cho phep mot luot gui tep tai mot thoi diem tren ket noi nay
void TcpConnection::sendFileAsync(const std::string& filePath,
                                  std::function<void(int percent)> onProgress,
                                  std::function<void(bool success, const std::string& err)> onFinished) {
    if (!m_connected.load() || m_closing.load()) {
        if (onFinished) {
            onFinished(false, "Kết nối TCP đã đóng");
        }
        return;
    }

    std::lock_guard<std::mutex> threadLock(m_fileThreadMutex);
    {
        std::lock_guard<std::mutex> qLock(m_queueMutex);
        if (m_fileSending) {
            if (onFinished) {
                onFinished(false, "Đang gửi một tập tin khác trên kết nối này");
            }
            return;
        }
        m_fileSending = true;
    }

    if (m_fileThread.joinable()) {
        if (std::this_thread::get_id() == m_fileThread.get_id()) {
            m_fileThread.detach();
        } else {
            m_fileThread.join();
        }
    }

    try {
        m_fileThread = std::thread(&TcpConnection::sendFileWorker, this, filePath, onProgress, onFinished);
    } catch (const std::system_error& error) {
        {
            std::lock_guard<std::mutex> qLock(m_queueMutex);
            m_fileSending = false;
        }
        if (onFinished) {
            onFinished(false, std::string("Không thể tạo luồng gửi file: ") + error.what());
        }
    }
}

// Luong worker doc tung khoi 64 KB tu o dia, gui header FILE va du lieu nhi phan qua socket TCP
void TcpConnection::sendFileWorker(std::string filePath,
                                   std::function<void(int percent)> onProgress,
                                   std::function<void(bool success, const std::string& err)> onFinished) {
    auto finishWithError = [&](const std::string& err) {
        std::size_t droppedMsgs = 0;
        {
            std::lock_guard<std::mutex> qLock(m_queueMutex);
            m_fileSending = false;
            droppedMsgs = m_pendingMsgs.size();
            m_pendingMsgs.clear();
        }
        std::string fullErr = err;
        if (droppedMsgs > 0) {
            fullErr += " (lưu ý: " + std::to_string(droppedMsgs) +
                       " tin nhắn gửi trong lúc truyền file chưa thể chuyển đi do mất kết nối)";
        }
        if (onFinished) {
            onFinished(false, fullErr);
        }
    };

    const std::filesystem::path srcPath = utf8ToPath(filePath);
    std::error_code ec;
    if (!std::filesystem::exists(srcPath, ec) || !std::filesystem::is_regular_file(srcPath, ec)) {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        drainPendingMessagesLocked(m_sock.load());
        if (onFinished) {
            onFinished(false, "Không tìm thấy tệp tin hợp lệ");
        }
        return;
    }

    const std::uint64_t fileSize = static_cast<std::uint64_t>(std::filesystem::file_size(srcPath, ec));
    if (ec) {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        drainPendingMessagesLocked(m_sock.load());
        if (onFinished) {
            onFinished(false, "Không đọc được kích thước tệp tin");
        }
        return;
    }

    std::ifstream inFile(srcPath, std::ios::binary);
    if (!inFile.is_open()) {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        drainPendingMessagesLocked(m_sock.load());
        if (onFinished) {
            onFinished(false, "Không mở được tệp tin để đọc");
        }
        return;
    }

    const std::string safeFileName = sanitizeFileName(pathToUtf8(srcPath.filename()));
    const std::string header = Protocol::buildTcpFileHeader(safeFileName, fileSize);

    bool transferOk = false;
    std::string errorDetail;

    {
        std::lock_guard<std::mutex> sendLock(m_sendMutex);
        const SOCKET sock = m_sock.load();
        if (!m_connected.load() || m_closing.load() || sock == INVALID_SOCKET) {
            errorDetail = "Kết nối đã bị ngắt trước khi gửi file";
        } else if (!sendAll(sock, header)) {
            errorDetail = "Lỗi gửi header tập tin qua socket";
            m_connected.store(false);
        } else {
            if (onProgress) {
                onProgress(0);
            }

            if (fileSize == 0) {
                transferOk = true;
                if (onProgress) {
                    onProgress(100);
                }
            } else {
                std::vector<char> buffer(kFileChunkSize);
                std::uint64_t sentBytes = 0;
                int lastPercent = 0;
                transferOk = true;

                while (sentBytes < fileSize) {
                    if (!m_connected.load() || m_closing.load()) {
                        transferOk = false;
                        errorDetail = "Kết nối bị ngắt trong quá trình gửi file";
                        break;
                    }

                    const std::size_t toRead = static_cast<std::size_t>(
                        std::min<std::uint64_t>(kFileChunkSize, fileSize - sentBytes));
                    inFile.read(buffer.data(), static_cast<std::streamsize>(toRead));
                    const std::streamsize bytesRead = inFile.gcount();
                    if (bytesRead <= 0) {
                        transferOk = false;
                        errorDetail = "Lỗi đọc dữ liệu từ ổ đĩa";
                        // Da gui header FILE nhung loi doc giua chung nen phai dong socket tranh lech framing
                        m_connected.store(false);
                        break;
                    }

                    if (!sendAllRaw(sock, buffer.data(), static_cast<std::size_t>(bytesRead))) {
                        transferOk = false;
                        errorDetail = "Lỗi gửi dữ liệu file qua socket";
                        m_connected.store(false);
                        break;
                    }

                    sentBytes += static_cast<std::uint64_t>(bytesRead);
                    const int percent = static_cast<int>((sentBytes * 100ULL) / fileSize);
                    if (percent != lastPercent) {
                        lastPercent = percent;
                        if (onProgress) {
                            onProgress(percent);
                        }
                    }
                }
            }
        }

        if (transferOk) {
            drainPendingMessagesLocked(sock);
        }
    }

    if (!transferOk) {
        shutdownSocket();
        finishWithError(errorDetail);
        return;
    }

    if (onFinished) {
        onFinished(true, "");
    }
}

void TcpConnection::receiverLoop() {
    std::string errorMessage;

    while (m_connected.load() && !m_closing.load()) {
        const SOCKET sock = m_sock.load();
        if (sock == INVALID_SOCKET) {
            break;
        }

        std::string command;
        if (!receiveField(sock, command, 16, m_connected, m_closing)) {
            break;
        }

        if (command == "AUTH") {
            std::string peerName;
            std::string portText;
            std::uint64_t peerPort = 0;
            if (!receiveField(sock, peerName, kMaxHeaderFieldSize, m_connected, m_closing) ||
                !receiveField(sock, portText, 5, m_connected, m_closing) ||
                peerName.empty() || !parseUnsigned(portText, peerPort) ||
                peerPort == 0 || peerPort > 65535) {
                errorMessage = "TcpConnection received an invalid AUTH frame";
                break;
            }

            std::function<void(const std::string&, int)> callback;
            {
                std::lock_guard<std::mutex> lock(m_peerMutex);
                if (m_authenticated) {
                    errorMessage = "TcpConnection received duplicate AUTH";
                    break;
                }
                m_authenticated = true;
                m_peerName = peerName;
                m_peerPort = static_cast<int>(peerPort);
                callback = onAuthenticated;
            }
            if (callback) {
                callback(peerName, static_cast<int>(peerPort));
            }
            continue;
        }

        if (command == "MSG") {
            std::string lengthText;
            std::uint64_t messageSize = 0;
            if (!receiveField(sock, lengthText, 20, m_connected, m_closing) ||
                !parseUnsigned(lengthText, messageSize) ||
                messageSize > kMaxMessageSize) {
                errorMessage = "TcpConnection received an invalid MSG length";
                break;
            }

            std::string message(static_cast<std::size_t>(messageSize), '\0');
            if (messageSize > 0 &&
                !receiveExact(sock, message.data(), static_cast<std::size_t>(messageSize), m_connected, m_closing)) {
                break;
            }

            const auto callback = onMessageReceived;
            if (callback) {
                callback(message);
            }
            continue;
        }

        if (command == "FILE") {
            std::string rawFileName;
            std::string sizeText;
            std::uint64_t fileSize = 0;
            if (!receiveField(sock, rawFileName, kMaxHeaderFieldSize, m_connected, m_closing) ||
                !receiveField(sock, sizeText, 32, m_connected, m_closing) ||
                rawFileName.empty() || !parseUnsigned(sizeText, fileSize)) {
                errorMessage = "TcpConnection received an invalid FILE header";
                break;
            }

            const std::string safeFileName = sanitizeFileName(rawFileName);
            std::string downloadDirStr;
            {
                std::lock_guard<std::mutex> lock(m_peerMutex);
                downloadDirStr = m_downloadDir;
            }

            const std::filesystem::path downloadDir = utf8ToPath(downloadDirStr);
            std::error_code ec;
            std::filesystem::create_directories(downloadDir, ec);
            if (ec) {
                errorMessage = "TcpConnection could not create downloads directory";
                const auto failCb = onFileRecvFailed;
                if (failCb) {
                    failCb(safeFileName, errorMessage);
                }
                break;
            }

            // Ghi vao tep tam .part truoc; chi doi sang ten dich khi nhan du 100% dung luong
            const std::filesystem::path partPath = buildUniqueTargetPath(downloadDir, safeFileName, ".part");
            std::ofstream outFile(partPath, std::ios::binary | std::ios::trunc);
            if (!outFile.is_open()) {
                errorMessage = "TcpConnection could not open temporary file for writing";
                const auto failCb = onFileRecvFailed;
                if (failCb) {
                    failCb(safeFileName, errorMessage);
                }
                break;
            }

            const auto progressCb = onFileRecvProgress;
            if (progressCb) {
                progressCb(safeFileName, 0);
            }

            bool recvOk = true;
            std::uint64_t receivedBytes = 0;
            int lastPercent = 0;
            if (fileSize > 0) {
                std::vector<char> buffer(kFileChunkSize);
                while (receivedBytes < fileSize) {
                    if (!m_connected.load() || m_closing.load()) {
                        recvOk = false;
                        break;
                    }
                    const int toRead = static_cast<int>(
                        std::min<std::uint64_t>(kFileChunkSize, fileSize - receivedBytes));
                    const int bytesRead = receiveChunkInterruptible(
                        sock, buffer.data(), toRead, m_connected, m_closing);
                    if (bytesRead <= 0) {
                        recvOk = false;
                        break;
                    }
                    outFile.write(buffer.data(), bytesRead);
                    if (!outFile.good()) {
                        recvOk = false;
                        errorMessage = "TcpConnection failed writing received file to disk";
                        break;
                    }
                    receivedBytes += static_cast<std::uint64_t>(bytesRead);
                    const int percent = static_cast<int>((receivedBytes * 100ULL) / fileSize);
                    if (percent != lastPercent) {
                        lastPercent = percent;
                        if (progressCb) {
                            progressCb(safeFileName, percent);
                        }
                    }
                }
            } else {
                if (progressCb) {
                    progressCb(safeFileName, 100);
                }
            }

            outFile.flush();
            if (!outFile.good()) {
                recvOk = false;
                if (errorMessage.empty()) {
                    errorMessage = "TcpConnection failed flushing received file to disk";
                }
            }
            outFile.close();
            if (outFile.fail()) {
                recvOk = false;
                if (errorMessage.empty()) {
                    errorMessage = "TcpConnection failed closing received file";
                }
            }

            if (!recvOk || receivedBytes != fileSize) {
                std::filesystem::remove(partPath, ec);
                const auto failCb = onFileRecvFailed;
                if (failCb) {
                    failCb(safeFileName, errorMessage.empty() ? "Quá trình nhận file bị gián đoạn" : errorMessage);
                }
                break;
            }

            const std::filesystem::path finalPath = buildUniqueTargetPath(downloadDir, safeFileName);
            std::filesystem::rename(partPath, finalPath, ec);
            if (ec) {
                std::filesystem::remove(partPath, ec);
                errorMessage = "TcpConnection could not finalize downloaded file";
                const auto failCb = onFileRecvFailed;
                if (failCb) {
                    failCb(safeFileName, errorMessage);
                }
                break;
            }

            const auto finishedCb = onFileRecvFinished;
            if (finishedCb) {
                finishedCb(safeFileName, pathToUtf8(finalPath));
            }
            continue;
        }

        if (command == "BYE") {
            break;
        }

        errorMessage = "TcpConnection received an unknown frame type: " + command;
        break;
    }

    if (!errorMessage.empty()) {
        std::cerr << errorMessage << '\n';
    }

    const bool wasClosing = m_closing.load();
    const bool shouldNotify = m_connected.exchange(false) && !wasClosing;
    shutdownSocket();
    if (shouldNotify) {
        const auto callback = onDisconnected;
        if (callback) {
            callback();
        }
    }
}
