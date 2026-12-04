#include "protocol/Protocol.h"
#include "network/TcpServer.h"
#include "network/TcpConnection.h"
#include "chat/ChatManager.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            std::cerr << "[FAIL] " << __FUNCTION__ << ":" << __LINE__         \
                      << " - " << (msg) << "\n";                              \
            ++g_failures;                                                     \
            return;                                                           \
        }                                                                     \
    } while (false)

template <typename Predicate>
bool waitFor(Predicate&& pred, int timeoutMs = 5000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return pred();
}

SOCKET connectLoopback(int port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

bool sendRawAll(SOCKET s, const char* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
        const int n = send(s, data + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void testProtocol() {
    const std::string hello = Protocol::buildUdpHello("Truong", 5001, "online");
    CHECK(hello == "HELLO|Truong|5001|online", "buildUdpHello mismatch");

    std::string name, status;
    int port = 0;
    CHECK(Protocol::parseUdpHello(hello, name, port, status), "parseUdpHello failed");
    CHECK(name == "Truong" && port == 5001 && status == "online", "parseUdpHello values mismatch");
    CHECK(!Protocol::parseUdpHello("HELLO|Truong|bad|online", name, port, status), "invalid port accepted");
    CHECK(!Protocol::parseUdpHello("PING|Truong|5001|online", name, port, status), "invalid cmd accepted");

    CHECK(Protocol::buildTcpAuth("Alice", 5002) == "AUTH|Alice|5002|", "buildTcpAuth mismatch");
    CHECK(Protocol::buildTcpMsg("Xin chao|123") == "MSG|12|Xin chao|123", "buildTcpMsg mismatch");
    CHECK(Protocol::buildTcpFileHeader("test.bin", 65536) == "FILE|test.bin|65536|", "buildTcpFileHeader mismatch");
    CHECK(Protocol::buildTcpBye() == "BYE|", "buildTcpBye mismatch");
    std::cout << "[PASS] testProtocol\n";
}

void testTcpServerMultiInstancePortFallback() {
    TcpServer s1;
    TcpServer s2;
    CHECK(s1.start(15100), "s1.start failed");
    CHECK(s2.start(15100), "s2.start failed");
    CHECK(s1.getPort() != s2.getPort(), "s1 and s2 bound to the same port!");
    CHECK(s2.getPort() > s1.getPort(), "s2 did not fall back to next port");
    s2.stop();
    s1.stop();
    CHECK(s1.getPort() == 0 && s2.getPort() == 0, "stop did not reset listening port");
    std::cout << "[PASS] testTcpServerMultiInstancePortFallback\n";
}

void testFramingStickingAndFragmentation() {
    TcpServer server;
    std::mutex mtx;
    std::shared_ptr<TcpConnection> serverConn;
    std::string authName;
    int authPort = 0;
    std::vector<std::string> receivedMsgs;
    std::atomic<bool> disconnected{false};

    server.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        auto conn = std::make_shared<TcpConnection>(sock, ip);
        conn->onAuthenticated = [&](const std::string& n, int p) {
            std::lock_guard<std::mutex> lock(mtx);
            authName = n;
            authPort = p;
        };
        conn->onMessageReceived = [&](const std::string& msg) {
            std::lock_guard<std::mutex> lock(mtx);
            receivedMsgs.push_back(msg);
        };
        conn->onDisconnected = [&]() {
            disconnected.store(true);
        };
        {
            std::lock_guard<std::mutex> lock(mtx);
            serverConn = conn;
        }
        conn->start();
    };

    CHECK(server.start(15200), "server.start failed");
    SOCKET rawClient = connectLoopback(server.getPort());
    CHECK(rawClient != INVALID_SOCKET, "connectLoopback failed");

    // 1. Packet sticking: AUTH + 4 MSG frames in one send()
    const std::string stuckPayload =
        Protocol::buildTcpAuth("PeerTest", 15999) +
        Protocol::buildTcpMsg("msg1") +
        Protocol::buildTcpMsg("") +
        Protocol::buildTcpMsg("Co dau | pipe va UTF-8: Do Duy Truong") +
        Protocol::buildTcpMsg("msg4");
    CHECK(sendRawAll(rawClient, stuckPayload.data(), stuckPayload.size()), "stuck send failed");

    // 2. Packet fragmentation: send a MSG 1-2 bytes at a time
    const std::string fragMsg = Protocol::buildTcpMsg("FragmentedPayload_1234567890");
    for (std::size_t i = 0; i < fragMsg.size(); i += 2) {
        const std::size_t chunk = (i + 2 <= fragMsg.size()) ? 2 : 1;
        CHECK(sendRawAll(rawClient, fragMsg.data() + i, chunk), "frag send failed");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    // 3. Graceful BYE|
    const std::string bye = Protocol::buildTcpBye();
    CHECK(sendRawAll(rawClient, bye.data(), bye.size()), "bye send failed");

    CHECK(waitFor([&]() {
        std::lock_guard<std::mutex> lock(mtx);
        return receivedMsgs.size() == 5 && disconnected.load();
    }), "did not receive all stuck + fragmented messages + BYE");

    {
        std::lock_guard<std::mutex> lock(mtx);
        CHECK(authName == "PeerTest" && authPort == 15999, "AUTH mismatch");
        CHECK(receivedMsgs[0] == "msg1", "msg0 mismatch");
        CHECK(receivedMsgs[1] == "", "empty msg mismatch");
        CHECK(receivedMsgs[2] == "Co dau | pipe va UTF-8: Do Duy Truong", "pipe/UTF-8 msg mismatch");
        CHECK(receivedMsgs[3] == "msg4", "msg3 mismatch");
        CHECK(receivedMsgs[4] == "FragmentedPayload_1234567890", "fragmented msg mismatch");
    }

    closesocket(rawClient);
    if (serverConn) {
        serverConn->close();
    }
    server.stop();
    std::cout << "[PASS] testFramingStickingAndFragmentation\n";
}

void testFileTransferAndConcurrentMessages(const std::filesystem::path& tempRoot) {
    const std::filesystem::path downloadDir = tempRoot / "downloads_test";
    std::error_code ec;
    std::filesystem::remove_all(downloadDir, ec);
    std::filesystem::create_directories(tempRoot, ec);

    // Create a ~1.5 MB binary file containing embedded "MSG|5|hello" and null bytes
    const std::filesystem::path srcFile = tempRoot / "payload_1_5mb.bin";
    const std::size_t fileSize = 1500 * 1024 + 137;
    std::vector<char> expectedBytes(fileSize);
    for (std::size_t i = 0; i < fileSize; ++i) {
        expectedBytes[i] = static_cast<char>((i * 31 + 7) & 0xFF);
    }
    const std::string marker = "MSG|5|hello|FILE|fake|10|";
    std::copy(marker.begin(), marker.end(), expectedBytes.begin() + 70000);

    {
        std::ofstream out(srcFile, std::ios::binary | std::ios::trunc);
        CHECK(out.is_open(), "failed to create test file");
        out.write(expectedBytes.data(), static_cast<std::streamsize>(expectedBytes.size()));
    }

    TcpServer server;
    std::mutex mtx;
    std::shared_ptr<TcpConnection> serverConn;
    std::vector<std::string> serverMsgs;
    std::string recvFileName;
    std::string recvSavePath;
    int lastRecvPct = -1;

    server.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        auto conn = std::make_shared<TcpConnection>(sock, ip);
        conn->setDownloadDir(downloadDir.string());
        conn->onMessageReceived = [&](const std::string& msg) {
            std::lock_guard<std::mutex> lock(mtx);
            serverMsgs.push_back(msg);
        };
        conn->onFileRecvProgress = [&](const std::string&, int pct) {
            std::lock_guard<std::mutex> lock(mtx);
            lastRecvPct = pct;
        };
        conn->onFileRecvFinished = [&](const std::string& fn, const std::string& sp) {
            std::lock_guard<std::mutex> lock(mtx);
            recvFileName = fn;
            recvSavePath = sp;
        };
        {
            std::lock_guard<std::mutex> lock(mtx);
            serverConn = conn;
        }
        conn->start();
    };

    CHECK(server.start(15300), "server.start failed");
    SOCKET clientSock = connectLoopback(server.getPort());
    CHECK(clientSock != INVALID_SOCKET, "connectLoopback failed");

    TcpConnection clientConn(clientSock, "127.0.0.1", server.getPort());
    clientConn.start();

    std::atomic<bool> sendDone{false};
    std::atomic<bool> sendOk{false};
    std::atomic<int> lastSendPct{-1};

    clientConn.sendFileAsync(
        srcFile.string(),
        [&](int pct) { lastSendPct.store(pct); },
        [&](bool ok, const std::string& err) {
            if (!ok) {
                std::cerr << "sendFileAsync err: " << err << "\n";
            }
            sendOk.store(ok);
            sendDone.store(true);
        }
    );

    // Concurrently send 10 messages while file transfer is running
    for (int i = 0; i < 10; ++i) {
        CHECK(clientConn.sendMsg("ConcurrentMsg_" + std::to_string(i)), "concurrent sendMsg failed");
    }

    CHECK(waitFor([&]() { return sendDone.load(); }, 10000), "sendFileAsync timed out");
    CHECK(sendOk.load(), "sendFileAsync failed");
    CHECK(lastSendPct.load() == 100, "send progress did not reach 100");

    CHECK(waitFor([&]() {
        std::lock_guard<std::mutex> lock(mtx);
        return !recvSavePath.empty() && serverMsgs.size() == 10;
    }, 10000), "receiver did not finish file + all 10 concurrent messages");

    {
        std::lock_guard<std::mutex> lock(mtx);
        CHECK(recvFileName == "payload_1_5mb.bin", "received file name mismatch");
        CHECK(lastRecvPct == 100, "recv progress did not reach 100");
        for (int i = 0; i < 10; ++i) {
            CHECK(serverMsgs[i] == "ConcurrentMsg_" + std::to_string(i), "concurrent msg order/content mismatch");
        }
    }

    std::ifstream in(recvSavePath, std::ios::binary);
    CHECK(in.is_open(), "could not open saved file");
    std::vector<char> actualBytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(actualBytes == expectedBytes, "received binary file corrupted!");

    clientConn.close();
    if (serverConn) serverConn->close();
    server.stop();
    std::cout << "[PASS] testFileTransferAndConcurrentMessages\n";
}

void testInterruptedFileDeletesTempAndSanitizesPath(const std::filesystem::path& tempRoot) {
    const std::filesystem::path downloadDir = tempRoot / "downloads_interrupted";
    std::error_code ec;
    std::filesystem::remove_all(downloadDir, ec);

    TcpServer server;
    std::shared_ptr<TcpConnection> serverConn;
    std::mutex mtx;
    std::atomic<bool> recvFailed{false};
    std::string failedFileName;

    server.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        auto conn = std::make_shared<TcpConnection>(sock, ip);
        conn->setDownloadDir(downloadDir.string());
        conn->onFileRecvFailed = [&](const std::string& fn, const std::string&) {
            std::lock_guard<std::mutex> lock(mtx);
            failedFileName = fn;
            recvFailed.store(true);
        };
        {
            std::lock_guard<std::mutex> lock(mtx);
            serverConn = conn;
        }
        conn->start();
    };

    CHECK(server.start(15400), "server.start failed");
    SOCKET rawClient = connectLoopback(server.getPort());
    CHECK(rawClient != INVALID_SOCKET, "connectLoopback failed");

    // Attempt path traversal filename + promise 50000 bytes, send only 100 bytes, then drop
    const std::string header = Protocol::buildTcpFileHeader("../../secret.bin", 50000);
    std::string partial(100, 'A');
    CHECK(sendRawAll(rawClient, header.data(), header.size()), "header send failed");
    CHECK(sendRawAll(rawClient, partial.data(), partial.size()), "partial send failed");
    closesocket(rawClient);

    CHECK(waitFor([&]() { return recvFailed.load(); }), "onFileRecvFailed was not called");
    {
        std::lock_guard<std::mutex> lock(mtx);
        CHECK(failedFileName == "secret.bin", "path traversal was not sanitized");
    }

    int remainingFiles = 0;
    if (std::filesystem::exists(downloadDir)) {
        for (const auto& entry : std::filesystem::directory_iterator(downloadDir)) {
            (void)entry;
            ++remainingFiles;
        }
    }
    CHECK(remainingFiles == 0, "temporary .part file was not deleted after interruption");

    if (serverConn) serverConn->close();
    server.stop();
    std::cout << "[PASS] testInterruptedFileDeletesTempAndSanitizesPath\n";
}

void testChatManagerEndToEnd(const std::filesystem::path& tempRoot) {
    const std::filesystem::path aliceDl = tempRoot / "alice_dl";
    const std::filesystem::path bobDl = tempRoot / "bob_dl";
    std::error_code ec;
    std::filesystem::remove_all(aliceDl, ec);
    std::filesystem::remove_all(bobDl, ec);

    TcpServer aliceServer;
    TcpServer bobServer;
    ChatManager alice;
    ChatManager bob;

    alice.setDownloadDir(aliceDl.string());
    bob.setDownloadDir(bobDl.string());

    aliceServer.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        alice.handleIncomingConnection(sock, ip);
    };
    bobServer.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        bob.handleIncomingConnection(sock, ip);
    };

    CHECK(aliceServer.start(15500), "aliceServer start failed");
    CHECK(bobServer.start(15500), "bobServer start failed");

    alice.setMyInfo("Alice", aliceServer.getPort());
    bob.setMyInfo("Bob", bobServer.getPort());

    const std::string aliceKey = "127.0.0.1:" + std::to_string(aliceServer.getPort());
    const std::string bobKey = "127.0.0.1:" + std::to_string(bobServer.getPort());

    std::atomic<int> bobUnreadNotified{0};
    std::atomic<int> bobMsgCount{0};
    std::atomic<int> aliceMsgCount{0};
    std::string aliceReceivedSavePath;
    std::mutex mtx;

    bob.onUnreadCountChanged = [&](const std::string& key, int count) {
        if (key == aliceKey) {
            bobUnreadNotified.store(count);
        }
    };
    bob.onNewMessageReceived = [&](const std::string&, const ChatMessage&) {
        bobMsgCount.fetch_add(1);
    };
    alice.onNewMessageReceived = [&](const std::string&, const ChatMessage&) {
        aliceMsgCount.fetch_add(1);
    };
    alice.onFileReceived = [&](const std::string&, const std::string&, const std::string& savePath) {
        std::lock_guard<std::mutex> lock(mtx);
        aliceReceivedSavePath = savePath;
    };

    // Alice selects Bob and sends 2 messages while Bob has not selected Alice
    alice.selectPartner(bobKey);
    CHECK(alice.sendMessage("Chao Bob!"), "Alice msg 1 failed");
    CHECK(alice.sendMessage("Kiem tra dem tin chua doc"), "Alice msg 2 failed");

    CHECK(waitFor([&]() { return bobMsgCount.load() == 2; }), "Bob did not receive 2 messages");
    CHECK(bob.getUnreadCount(aliceKey) == 2, "Bob unread count should be 2");
    CHECK(bobUnreadNotified.load() == 2, "Bob unread callback should report 2");

    // Bob selects Alice -> unread resets to 0 and history contains both messages
    bob.selectPartner(aliceKey);
    CHECK(bob.getUnreadCount(aliceKey) == 0, "unread count did not reset on selectPartner");
    CHECK(bobUnreadNotified.load() == 0, "unread callback did not reset to 0");
    auto bobHist = bob.getHistory(aliceKey);
    CHECK(bobHist.size() == 2 && bobHist[0].text == "Chao Bob!" && bobHist[0].sender == "Alice", "Bob history mismatch");

    // Bob replies and sends a file back to Alice
    CHECK(bob.sendMessage("Chao Alice, minh nhan duoc roi!"), "Bob reply failed");
    CHECK(waitFor([&]() { return aliceMsgCount.load() == 1; }), "Alice did not receive Bob reply");

    const std::filesystem::path bobFile = tempRoot / "bob_note.bin";
    const std::string bobFileData(150000, 'Z');
    {
        std::ofstream f(bobFile, std::ios::binary | std::ios::trunc);
        f.write(bobFileData.data(), static_cast<std::streamsize>(bobFileData.size()));
    }

    std::atomic<bool> bobSendDone{false};
    std::atomic<bool> bobSendOk{false};
    bob.sendFile(bobFile.string(), nullptr, [&](bool ok, const std::string&) {
        bobSendOk.store(ok);
        bobSendDone.store(true);
    });

    CHECK(waitFor([&]() { return bobSendDone.load(); }, 10000), "Bob sendFile timed out");
    CHECK(bobSendOk.load(), "Bob sendFile failed");
    CHECK(waitFor([&]() {
        std::lock_guard<std::mutex> lock(mtx);
        return !aliceReceivedSavePath.empty();
    }, 10000), "Alice did not receive Bob's file");

    std::ifstream verifyIn(aliceReceivedSavePath, std::ios::binary);
    std::string verifyData((std::istreambuf_iterator<char>(verifyIn)), std::istreambuf_iterator<char>());
    CHECK(verifyData == bobFileData, "Alice received corrupted file from Bob");

    alice.closeAllConnections();
    bob.closeAllConnections();
    aliceServer.stop();
    bobServer.stop();
    std::cout << "[PASS] testChatManagerEndToEnd\n";
}

void testEmptyDuplicateAndUnicodeFileTransfer(const std::filesystem::path& tempRoot) {
    const std::filesystem::path downloadDir = tempRoot / "unicode_dl";
    std::error_code ec;
    std::filesystem::remove_all(downloadDir, ec);
    std::filesystem::create_directories(tempRoot, ec);

    // UTF-8 Vietnamese filename: "Tài liệu_0.txt"
    const std::string utf8Name = "T\xC3\xA0i li\xE1\xBB\x87u_0.txt";
    const int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8Name.data(), static_cast<int>(utf8Name.size()), nullptr, 0);
    std::wstring wideName(static_cast<std::size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8Name.data(), static_cast<int>(utf8Name.size()), wideName.data(), wideLen);
    const std::filesystem::path emptyFile = tempRoot / wideName;
    {
        std::ofstream f(emptyFile, std::ios::binary | std::ios::trunc);
        CHECK(f.is_open(), "failed to create empty unicode test file");
    }

    const int uLen = WideCharToMultiByte(CP_UTF8, 0, emptyFile.wstring().data(), static_cast<int>(emptyFile.wstring().size()), nullptr, 0, nullptr, nullptr);
    std::string emptyFileUtf8(static_cast<std::size_t>(uLen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, emptyFile.wstring().data(), static_cast<int>(emptyFile.wstring().size()), emptyFileUtf8.data(), uLen, nullptr, nullptr);

    TcpServer server;
    ChatManager sender;
    ChatManager receiver;
    receiver.setDownloadDir(downloadDir.string());
    server.onNewConnection = [&](SOCKET sock, const std::string& ip) {
        receiver.handleIncomingConnection(sock, ip);
    };
    CHECK(server.start(15600), "server start failed");

    sender.setMyInfo("Sender", 15699);
    receiver.setMyInfo("Receiver", server.getPort());
    const std::string receiverKey = "127.0.0.1:" + std::to_string(server.getPort());
    sender.selectPartner(receiverKey);

    std::mutex mtx;
    std::vector<std::string> savedPaths;
    receiver.onFileReceived = [&](const std::string&, const std::string&, const std::string& savePath) {
        std::lock_guard<std::mutex> lock(mtx);
        savedPaths.push_back(savePath);
    };

    for (int run = 0; run < 2; ++run) {
        std::atomic<bool> done{false};
        std::atomic<bool> ok{false};
        sender.sendFile(emptyFileUtf8, nullptr, [&](bool success, const std::string&) {
            ok.store(success);
            done.store(true);
        });
        CHECK(waitFor([&]() { return done.load(); }), "empty unicode file send timed out");
        CHECK(ok.load(), "empty unicode file send failed");
    }

    CHECK(waitFor([&]() {
        std::lock_guard<std::mutex> lock(mtx);
        return savedPaths.size() == 2;
    }), "did not receive both duplicate empty unicode files");

    {
        std::lock_guard<std::mutex> lock(mtx);
        CHECK(savedPaths[0] != savedPaths[1], "duplicate file overwrote first file instead of creating unique name");
    }

    sender.closeAllConnections();
    receiver.closeAllConnections();
    server.stop();
    std::cout << "[PASS] testEmptyDuplicateAndUnicodeFileTransfer\n";
}

} // namespace

int main() {
    WSADATA wsaData{};
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed\n";
        return 1;
    }

    const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "hcmus_lan_chat_tests";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);

    testProtocol();
    testTcpServerMultiInstancePortFallback();
    testFramingStickingAndFragmentation();
    testFileTransferAndConcurrentMessages(tempRoot);
    testInterruptedFileDeletesTempAndSanitizesPath(tempRoot);
    testChatManagerEndToEnd(tempRoot);
    testEmptyDuplicateAndUnicodeFileTransfer(tempRoot);

    std::filesystem::remove_all(tempRoot, ec);
    WSACleanup();

    if (g_failures > 0) {
        std::cerr << "\nTotal failures: " << g_failures << "\n";
        return 1;
    }
    std::cout << "\nALL TESTS PASSED (7/7 suites).\n";
    return 0;
}
