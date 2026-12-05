#include "MainWindow.h"
#include "SetupDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QScrollBar>
#include <QPainter>
#include <QMetaObject>
#include <QPointer>
#include <chrono>
#include <set>

/*
 * ============================================================================
 * TAP TIN: src/ui/MainWindow.cpp
 * NGUOI PHU TRACH: Nguyen Manh Tri (Tich hop backend mang: Do Duy Truong)
 *
 * MO TA:
 * Giao dien do hoa Qt6 tich hop day du UDP Peer Discovery, TcpServer,
 * TcpConnection va ChatManager de nhan tin va chia se tap tin P2P qua LAN.
 * ============================================================================
 */

namespace {

QString formatTimePoint(const std::chrono::system_clock::time_point& tp) {
    const qint64 ms = static_cast<qint64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()).count());
    return QDateTime::fromMSecsSinceEpoch(ms).toString("hh:mm");
}

class CircleBadgeLabel : public QLabel {
public:
    explicit CircleBadgeLabel(const QString& text, QWidget* parent = nullptr)
        : QLabel(text, parent) {
        setAlignment(Qt::AlignCenter);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#E02424"));
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (width() == height()) {
            p.drawEllipse(r);
        } else {
            const qreal radius = r.height() / 2.0;
            p.drawRoundedRect(r, radius, radius);
        }
        p.setPen(Qt::white);
        QFont f("Segoe UI");
        f.setPixelSize(11);
        f.setBold(true);
        p.setFont(f);
        p.drawText(rect(), Qt::AlignCenter, text());
    }
};

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    setWindowTitle("HCMUS LAN Chat & File Sharing (CSC10008)");
    resize(1060, 720);
    setMinimumSize(850, 560);

    setupUi();
    setupBackendCallbacks();
    applyStyleSheet();

    // Dam bao file tai ve luon luu vao thu muc downloads/ goc ngay ca khi chay qua runtime/
    QDir curDir = QDir::current();
    if (curDir.dirName().compare("runtime", Qt::CaseInsensitive) == 0 &&
        QFileInfo::exists(curDir.filePath("../lan_chat.exe"))) {
        m_chatManager.setDownloadDir(curDir.absoluteFilePath("../downloads").toUtf8().toStdString());
    } else {
        m_chatManager.setDownloadDir(curDir.absoluteFilePath("downloads").toUtf8().toStdString());
    }

    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, &MainWindow::onRefreshPeerList);
    m_refreshTimer->start(1000);
}

MainWindow::~MainWindow() {
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
    if (m_notifyTimer) {
        m_notifyTimer->stop();
    }
    m_UdpDiscovery.stop();
    m_tcpServer.stop();
    m_chatManager.closeAllConnections();
    for (auto& t : m_connectThreads) {
        if (t.joinable()) {
            t.join();
        }
    }
    m_connectThreads.clear();
}

void MainWindow::setupBackendCallbacks() {
    m_tcpServer.onNewConnection = [this](SOCKET clientSock, const std::string& clientIp) {
        m_chatManager.handleIncomingConnection(clientSock, clientIp);
    };

    QPointer<MainWindow> self(this);

    m_chatManager.onPeerAuthenticated = [self](const std::string& peerKey, const std::string& name, int port) {
        QMetaObject::invokeMethod(self, [self, peerKey, name, port]() {
            if (!self) return;
            const QString qKey = QString::fromStdString(peerKey);
            const QString qName = QString::fromUtf8(name.c_str());
            const int colonIdx = qKey.lastIndexOf(':');
            const QString qIp = (colonIdx > 0) ? qKey.left(colonIdx) : qKey;
            const int unread = self->m_chatManager.getUnreadCount(peerKey);
            self->m_UdpDiscovery.addUnicastTarget(qIp.toStdString());
            self->addOrUpdatePeer(qName, qIp, port, "online", unread);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onNewMessageReceived = [self](const std::string& peerKey, const ChatMessage& msg) {
        QMetaObject::invokeMethod(self, [self, peerKey, msg]() {
            if (!self) return;
            const QString qKey = QString::fromStdString(peerKey);
            if (qKey == self->m_currentPeerKey) {
                self->renderMessageBubble(
                    QString::fromUtf8(msg.sender.c_str()),
                    QString::fromUtf8(msg.text.c_str()),
                    formatTimePoint(msg.timestamp),
                    msg.isMine
                );
                self->scrollToBottom();
            }
        }, Qt::QueuedConnection);
    };

    m_chatManager.onUnreadCountChanged = [self](const std::string& peerKey, int count) {
        QMetaObject::invokeMethod(self, [self, peerKey, count]() {
            if (!self) return;
            self->updatePeerUnreadBadge(QString::fromStdString(peerKey), count);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onNotification = [self](const std::string& notice) {
        QMetaObject::invokeMethod(self, [self, notice]() {
            if (!self) return;
            self->showNotification(QString::fromUtf8(notice.c_str()), false);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceiveProgress = [self](const std::string& peerKey, const std::string& fileName, int percent) {
        QMetaObject::invokeMethod(self, [self, peerKey, fileName, percent]() {
            if (!self) return;
            Q_UNUSED(peerKey);
            const QString qName = QString::fromUtf8(fileName.c_str());
            self->setFileProgress(percent, QString("Đang nhận %1 (%2%)...").arg(qName).arg(percent));
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceived = [self](const std::string& peerKey, const std::string& fileName, const std::string& savePath) {
        QMetaObject::invokeMethod(self, [self, peerKey, fileName, savePath]() {
            if (!self) return;
            Q_UNUSED(peerKey);
            Q_UNUSED(savePath);
            const QString qName = QString::fromUtf8(fileName.c_str());
            self->setFileProgress(100, QString("Đã nhận %1 vào thư mục downloads/!").arg(qName));
            QTimer::singleShot(2500, self, &MainWindow::hideFileProgress);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceiveFailed = [self](const std::string& peerKey, const std::string& fileName, const std::string& err) {
        QMetaObject::invokeMethod(self, [self, peerKey, fileName, err]() {
            if (!self) return;
            self->hideFileProgress();
            if (QString::fromStdString(peerKey) == self->m_currentPeerKey) {
                self->appendSystemNotice(
                    QString("Nhận file %1 thất bại: %2")
                        .arg(QString::fromUtf8(fileName.c_str()))
                        .arg(QString::fromUtf8(err.c_str())),
                    true
                );
            }
        }, Qt::QueuedConnection);
    };

    m_chatManager.onPeerDisconnected = [self](const std::string& peerKey) {
        QMetaObject::invokeMethod(self, [self, peerKey]() {
            if (!self) return;
            if (QString::fromStdString(peerKey) == self->m_currentPeerKey) {
                if (self->m_connectedBadge) {
                    self->m_connectedBadge->setText("Đã ngắt TCP");
                }
                self->appendSystemNotice("Kết nối TCP đã đóng (sẽ tự kết nối lại khi gửi tin mới).", false);
            }
        }, Qt::QueuedConnection);
    };
}

void MainWindow::onRefreshPeerList() {
    if (m_myEndpointLabel && m_myTcpPort > 0) {
        const QString localIp = QString::fromStdString(UdpDiscovery::getLocalLanIp());
        m_myEndpointLabel->setText(localIp + ":" + QString::number(m_myTcpPort));
    }

    auto peers = m_UdpDiscovery.getOnlinePeers();

    std::set<QString> activeKeys;
    for (const auto& p : peers) {
        const QString key = QString::fromStdString(p.ip) + ":" + QString::number(p.tcpPort);
        activeKeys.insert(key);
        const QString qName = QString::fromUtf8(p.name.c_str());
        const QString qIp = QString::fromStdString(p.ip);
        const QString qStatus = QString::fromStdString(p.status);
        m_chatManager.setPeerDisplayName(key.toUtf8().toStdString(), p.name);
        const int unread = m_chatManager.getUnreadCount(key.toUtf8().toStdString());
        addOrUpdatePeer(qName, qIp, p.tcpPort, qStatus, unread);
    }

    for (int i = m_peerListWidget->count() - 1; i >= 0; --i) {
        const QString itemKey = m_peerListWidget->item(i)->data(Qt::UserRole).toString();
        if (activeKeys.find(itemKey) == activeKeys.end() &&
            !m_chatManager.isPeerConnected(itemKey.toUtf8().toStdString())) {
            removePeer(itemKey);
        }
    }
}

void MainWindow::setupUi() {
    QWidget* centralWidget = new QWidget(this);
    centralWidget->setObjectName("centralWidget");
    setCentralWidget(centralWidget);

    QHBoxLayout* rootLayout = new QHBoxLayout(centralWidget);
    rootLayout->setContentsMargins(16, 16, 16, 16);
    rootLayout->setSpacing(14);

    // ========================================================================
    // 1. COT TRAI (SIDEBAR)
    // ========================================================================
    QWidget* leftPanel = new QWidget(this);
    leftPanel->setObjectName("leftPanel");
    leftPanel->setFixedWidth(290);
    QVBoxLayout* leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(12);

    QFrame* userCard = new QFrame(leftPanel);
    userCard->setObjectName("userCard");
    QVBoxLayout* userCardLayout = new QVBoxLayout(userCard);
    userCardLayout->setContentsMargins(14, 12, 14, 12);
    userCardLayout->setSpacing(10);

    QHBoxLayout* userRow1 = new QHBoxLayout();
    m_myProfileLabel = new QLabel(m_myName, userCard);
    m_myProfileLabel->setObjectName("myProfileName");

    m_myEndpointLabel = new QLabel("Port: " + QString::number(m_myTcpPort), userCard);
    m_myEndpointLabel->setObjectName("myProfilePort");

    userRow1->addWidget(m_myProfileLabel);
    userRow1->addStretch(1);
    userRow1->addWidget(m_myEndpointLabel);
    userCardLayout->addLayout(userRow1);

    QHBoxLayout* userRow2 = new QHBoxLayout();
    QLabel* statusLabel = new QLabel("Trạng thái:", userCard);
    statusLabel->setObjectName("statusTitle");

    m_statusCombo = new QComboBox(userCard);
    m_statusCombo->setObjectName("statusCombo");
    m_statusCombo->addItem("Trực tuyến");
    m_statusCombo->addItem("Bận");

    userRow2->addWidget(statusLabel);
    userRow2->addSpacing(8);
    userRow2->addWidget(m_statusCombo, 1);
    userCardLayout->addLayout(userRow2);

    leftLayout->addWidget(userCard);

    QHBoxLayout* peerHeaderRow = new QHBoxLayout();
    peerHeaderRow->setContentsMargins(0, 0, 0, 0);
    m_peerCountLabel = new QLabel("Bạn bè trong mạng LAN  <font color='#0084FF'><b>(0)</b></font>", leftPanel);
    m_peerCountLabel->setObjectName("peerCountLabel");

    m_connectIpBtn = new QPushButton("+ IP", leftPanel);
    m_connectIpBtn->setObjectName("connectIpBtn");
    m_connectIpBtn->setToolTip("Kết nối trực tiếp theo IP:Port nếu Wi-Fi chặn broadcast");
    m_connectIpBtn->setFixedHeight(24);
    m_connectIpBtn->setCursor(Qt::PointingHandCursor);

    peerHeaderRow->addWidget(m_peerCountLabel);
    peerHeaderRow->addStretch(1);
    peerHeaderRow->addWidget(m_connectIpBtn);
    leftLayout->addLayout(peerHeaderRow);

    m_peerListWidget = new QListWidget(leftPanel);
    m_peerListWidget->setObjectName("peerListWidget");
    leftLayout->addWidget(m_peerListWidget, 1);

    rootLayout->addWidget(leftPanel);

    // ========================================================================
    // 2. COT PHAI (CHAT AREA)
    // ========================================================================
    QWidget* rightPanel = new QWidget(this);
    rightPanel->setObjectName("rightPanel");
    QVBoxLayout* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(10);

    QFrame* chatHeader = new QFrame(rightPanel);
    chatHeader->setObjectName("chatHeaderCard");
    chatHeader->setFixedHeight(66);
    QHBoxLayout* headerLayout = new QHBoxLayout(chatHeader);
    headerLayout->setContentsMargins(18, 10, 18, 10);

    QVBoxLayout* titleLayout = new QVBoxLayout();
    titleLayout->setSpacing(6);
    m_partnerHeaderLabel = new QLabel("Chưa chọn người nhận", chatHeader);
    m_partnerHeaderLabel->setObjectName("chatPartnerTitle");

    m_partnerStatusLabel = new QLabel("Nhấp vào bạn bè bên trái để bắt đầu nhắn tin hoặc gửi file", chatHeader);
    m_partnerStatusLabel->setObjectName("chatPartnerSubtitle");

    titleLayout->addWidget(m_partnerHeaderLabel);
    titleLayout->addWidget(m_partnerStatusLabel);
    headerLayout->addLayout(titleLayout);
    headerLayout->addStretch(1);

    m_connectedBadge = new QLabel("Đã kết nối", chatHeader);
    m_connectedBadge->setObjectName("connectedBadge");
    m_connectedBadge->setVisible(false);
    m_connectedBadge->setAlignment(Qt::AlignCenter);
    m_connectedBadge->setFixedHeight(34);
    headerLayout->addWidget(m_connectedBadge);
    headerLayout->addSpacing(8);

    m_leaveChatBtn = new QPushButton("Rời chat", chatHeader);
    m_leaveChatBtn->setObjectName("leaveChatBtn");
    m_leaveChatBtn->setCursor(Qt::PointingHandCursor);
    m_leaveChatBtn->setFixedHeight(34);
    m_leaveChatBtn->setVisible(false);
    headerLayout->addWidget(m_leaveChatBtn);
    headerLayout->addSpacing(8);

    m_disconnectBtn = new QPushButton("Ngắt kết nối", chatHeader);
    m_disconnectBtn->setObjectName("disconnectBtn");
    m_disconnectBtn->setCursor(Qt::PointingHandCursor);
    m_disconnectBtn->setFixedHeight(34);
    headerLayout->addWidget(m_disconnectBtn);
    headerLayout->addSpacing(8);

    m_themeBtn = new QPushButton("🌙", chatHeader);
    m_themeBtn->setObjectName("themeBtn");
    m_themeBtn->setFixedSize(34, 34);
    m_themeBtn->setCursor(Qt::PointingHandCursor);
    headerLayout->addWidget(m_themeBtn);

    rightLayout->addWidget(chatHeader);

    m_notifyBanner = new QLabel("", rightPanel);
    m_notifyBanner->setObjectName("notifyBanner");
    m_notifyBanner->setAlignment(Qt::AlignCenter);
    m_notifyBanner->setFixedHeight(30);
    m_notifyBanner->setVisible(false);
    rightLayout->addWidget(m_notifyBanner);

    m_notifyTimer = new QTimer(this);
    m_notifyTimer->setSingleShot(true);
    connect(m_notifyTimer, &QTimer::timeout, this, [this]() {
        if (m_notifyBanner) m_notifyBanner->setVisible(false);
    });

    m_chatScrollArea = new QScrollArea(rightPanel);
    m_chatScrollArea->setObjectName("chatScrollArea");
    m_chatScrollArea->setWidgetResizable(true);
    m_chatScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_scrollContent = new QWidget();
    m_scrollContent->setObjectName("chatScrollContent");
    m_messagesLayout = new QVBoxLayout(m_scrollContent);
    m_messagesLayout->setContentsMargins(20, 16, 20, 16);
    m_messagesLayout->setSpacing(8);
    m_messagesLayout->addStretch(1);

    m_chatScrollArea->setWidget(m_scrollContent);
    rightLayout->addWidget(m_chatScrollArea, 1);

    m_fileProgressContainer = new QWidget(rightPanel);
    m_fileProgressContainer->setObjectName("fileEmbed");
    QVBoxLayout* progressLayout = new QVBoxLayout(m_fileProgressContainer);
    progressLayout->setContentsMargins(14, 8, 14, 8);
    m_fileProgressLabel = new QLabel("Đang gửi file...", m_fileProgressContainer);
    m_fileProgressBar = new QProgressBar(m_fileProgressContainer);
    m_fileProgressBar->setRange(0, 100);
    m_fileProgressBar->setFixedHeight(12);
    m_fileProgressBar->setTextVisible(false);
    progressLayout->addWidget(m_fileProgressLabel);
    progressLayout->addWidget(m_fileProgressBar);
    m_fileProgressContainer->setVisible(false);
    rightLayout->addWidget(m_fileProgressContainer);

    QHBoxLayout* inputLayout = new QHBoxLayout();
    inputLayout->setSpacing(10);

    m_sendFileBtn = new QPushButton("+", rightPanel);
    m_sendFileBtn->setObjectName("attachBtn");
    m_sendFileBtn->setFixedSize(38, 38);
    m_sendFileBtn->setCursor(Qt::PointingHandCursor);
    m_sendFileBtn->setEnabled(false);

    m_messageInput = new QLineEdit(rightPanel);
    m_messageInput->setObjectName("messageInput");
    m_messageInput->setPlaceholderText("Nhấp vào bạn bè bên trái để bắt đầu chat...");
    m_messageInput->setFixedHeight(42);
    m_messageInput->setEnabled(false);

    m_sendBtn = new QPushButton("➤", rightPanel);
    m_sendBtn->setObjectName("sendBtn");
    m_sendBtn->setFixedSize(40, 40);
    m_sendBtn->setCursor(Qt::PointingHandCursor);
    m_sendBtn->setEnabled(false);

    inputLayout->addWidget(m_sendFileBtn);
    inputLayout->addWidget(m_messageInput, 1);
    inputLayout->addWidget(m_sendBtn);

    rightLayout->addLayout(inputLayout);
    rootLayout->addWidget(rightPanel, 1);

    connect(m_themeBtn, &QPushButton::clicked, this, &MainWindow::onToggleTheme);
    connect(m_sendBtn, &QPushButton::clicked, this, &MainWindow::onSendMessageClicked);
    connect(m_messageInput, &QLineEdit::returnPressed, this, &MainWindow::onSendMessageClicked);
    connect(m_sendFileBtn, &QPushButton::clicked, this, &MainWindow::onSendFileClicked);
    connect(m_peerListWidget, &QListWidget::itemClicked, this, &MainWindow::onPeerSelected);
    connect(m_leaveChatBtn, &QPushButton::clicked, this, &MainWindow::onLeaveChatClicked);
    connect(m_disconnectBtn, &QPushButton::clicked, this, &MainWindow::onDisconnectClicked);
    connect(m_connectIpBtn, &QPushButton::clicked, this, &MainWindow::onConnectIpClicked);
    connect(m_statusCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onStatusChanged);
}

void MainWindow::applyStyleSheet() {
    QString qss = R"(
        QWidget {
            font-family: 'Segoe UI', Arial, sans-serif;
            color: #050505;
        }

        #centralWidget {
            background-color: #F0F2F5;
        }

        #userCard {
            background-color: #FFFFFF;
            border: 1px solid #E4E6EB;
            border-radius: 14px;
        }

        #myProfileName {
            font-size: 16px;
            font-weight: 800;
            color: #0084FF;
        }

        #myProfilePort {
            font-size: 12px;
            font-weight: 600;
            color: #65676B;
        }

        #statusTitle {
            font-size: 13px;
            color: #65676B;
            font-weight: 500;
        }

        #statusCombo {
            background-color: #FFFFFF;
            border: 1px solid #CCD0D5;
            border-radius: 8px;
            padding: 4px 8px;
            font-size: 12.5px;
            font-weight: 600;
            color: #050505;
        }

        #peerCountLabel {
            font-size: 13px;
            font-weight: 700;
            color: #050505;
            padding-left: 2px;
        }

        #connectIpBtn {
            background-color: #EBF5FF;
            color: #0084FF;
            border: 1px solid #90CDF4;
            border-radius: 10px;
            padding: 2px 10px;
            font-size: 11.5px;
            font-weight: 700;
        }

        #connectIpBtn:hover {
            background-color: #D6EBFF;
        }

        #peerListWidget {
            background-color: #FFFFFF;
            border: 1px solid #E4E6EB;
            border-radius: 14px;
            padding: 6px;
            outline: none;
        }

        #peerListWidget::item {
            border-radius: 10px;
            padding: 8px 10px;
            margin-bottom: 4px;
        }

        #peerListWidget::item:hover {
            background-color: #F2F4F7;
        }

        #peerListWidget::item:selected {
            background-color: #EBF5FF;
            border: 1px solid #90CDF4;
        }

        #peerNameLabel {
            font-weight: 700;
            font-size: 13.5px;
            color: #050505;
            background: transparent;
        }

        #peerEndpointLabel {
            font-size: 11.5px;
            color: #65676B;
            background: transparent;
        }

        #unreadBadge {
            background-color: #E02424;
            color: #FFFFFF;
            border-radius: 11px;
            padding: 0px;
            font-size: 11px;
            font-weight: 700;
        }

        #chatHeaderCard {
            background-color: #FFFFFF;
            border: 1px solid #E4E6EB;
            border-radius: 14px;
        }

        #chatPartnerTitle {
            font-size: 16px;
            font-weight: 700;
            color: #050505;
        }

        #chatPartnerSubtitle {
            font-size: 12px;
            color: #65676B;
        }

        #connectedBadge {
            background-color: #EBF5FF;
            color: #0084FF;
            border-radius: 12px;
            padding: 4px 12px;
            font-size: 12px;
            font-weight: 700;
        }

        #leaveChatBtn {
            background-color: #F0F2F5;
            color: #050505;
            border: 1px solid #CCD0D5;
            border-radius: 14px;
            padding: 6px 12px;
            font-size: 12px;
            font-weight: 600;
        }

        #leaveChatBtn:hover {
            background-color: #E4E6EB;
        }

        #notifyBanner {
            background-color: #EBF5FF;
            color: #0066CC;
            border: 1px solid #BEE3F8;
            border-radius: 10px;
            font-size: 12px;
            font-weight: 600;
            padding: 0 12px;
        }

        #disconnectBtn {
            background-color: #FDE8E8;
            color: #E02424;
            border: none;
            border-radius: 14px;
            padding: 6px 14px;
            font-size: 12px;
            font-weight: 700;
        }

        #disconnectBtn:hover {
            background-color: #FBD5D5;
        }

        #themeBtn {
            background-color: #F0F2F5;
            border: none;
            border-radius: 17px;
            font-size: 14px;
        }

        #themeBtn:hover {
            background-color: #E4E6EB;
        }

        #chatScrollArea {
            background-color: #FFFFFF;
            border: 1px solid #E4E6EB;
            border-radius: 16px;
        }

        #chatScrollContent {
            background-color: #FFFFFF;
        }

        #myBubble {
            background-color: #0084FF;
            color: #FFFFFF;
            border-radius: 18px;
            padding: 9px 16px;
            font-size: 14px;
            font-weight: 500;
        }

        #peerBubble {
            background-color: #E4E6EB;
            color: #050505;
            border-radius: 18px;
            padding: 9px 16px;
            font-size: 14px;
            font-weight: 500;
        }

        #systemMessageLabel {
            color: #65676B;
            font-size: 12px;
            font-weight: 600;
            padding: 6px 0;
        }

        #fileEmbed {
            background-color: #FFFFFF;
            border: 1px solid #E4E6EB;
            border-radius: 10px;
        }

        #attachBtn {
            background-color: #F0F2F5;
            color: #65676B;
            border: none;
            border-radius: 19px;
            font-size: 20px;
            font-weight: 600;
        }

        #attachBtn:hover {
            background-color: #E4E6EB;
        }

        #messageInput {
            background-color: #F0F2F5;
            border: 1.5px solid transparent;
            border-radius: 21px;
            padding: 0 16px;
            font-size: 13.5px;
            color: #050505;
        }

        #messageInput:focus {
            background-color: #FFFFFF;
            border: 1.5px solid #0084FF;
        }

        #sendBtn {
            background-color: #0084FF;
            color: #FFFFFF;
            border: none;
            border-radius: 20px;
            font-size: 15px;
            font-weight: bold;
        }

        #sendBtn:hover {
            background-color: #0073E6;
        }
    )";
    setStyleSheet(qss);
}

void MainWindow::renderMessageBubble(const QString& sender, const QString& text, const QString& timeStr, bool isMine) {
    Q_UNUSED(sender);
    QWidget* rowWidget = new QWidget(m_scrollContent);
    QHBoxLayout* rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(0, 2, 0, 2);
    rowLayout->setSpacing(8);

    QLabel* bubble = new QLabel(text, rowWidget);
    bubble->setWordWrap(true);
    bubble->setMaximumWidth(480);
    bubble->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bubble->setAttribute(Qt::WA_StyledBackground, true);
    bubble->setToolTip(timeStr);

    if (isMine) {
        rowLayout->addStretch(1);
        bubble->setObjectName("myBubble");
        rowLayout->addWidget(bubble);
    } else {
        bubble->setObjectName("peerBubble");
        rowLayout->addWidget(bubble);
        rowLayout->addStretch(1);
    }

    m_messagesLayout->insertWidget(m_messagesLayout->count() - 1, rowWidget);
}

void MainWindow::appendSystemNotice(const QString& text, bool isError) {
    QLabel* notice = new QLabel(text, m_scrollContent);
    notice->setObjectName("systemMessageLabel");
    notice->setAlignment(Qt::AlignCenter);
    if (isError) {
        notice->setStyleSheet("color: #E02424; font-weight: 600; font-size: 12px; padding: 6px 0;");
    }
    m_messagesLayout->insertWidget(m_messagesLayout->count() - 1, notice);
    scrollToBottom();
}

void MainWindow::showNotification(const QString& text, bool isAlert) {
    if (!m_notifyBanner) return;
    m_notifyBanner->setText(text);
    if (isAlert) {
        m_notifyBanner->setStyleSheet(
            "background-color: #FDE8E8; color: #C81E1E; border: 1px solid #F8B4B4;"
            "border-radius: 10px; font-size: 12px; font-weight: 600; padding: 0 12px;");
    } else if (m_isDarkMode) {
        m_notifyBanner->setStyleSheet(
            "background-color: #233644; color: #63B3ED; border: 1px solid #2B6CB0;"
            "border-radius: 10px; font-size: 12px; font-weight: 600; padding: 0 12px;");
    } else {
        m_notifyBanner->setStyleSheet("");
    }
    m_notifyBanner->setVisible(true);
    if (m_notifyTimer) {
        m_notifyTimer->start(4500);
    }
}

void MainWindow::scrollToBottom() {
    QTimer::singleShot(40, this, [this]() {
        if (m_chatScrollArea && m_chatScrollArea->verticalScrollBar()) {
            m_chatScrollArea->verticalScrollBar()->setValue(m_chatScrollArea->verticalScrollBar()->maximum());
        }
    });
}

void MainWindow::setMyProfile(const QString& name, const QString& ip, int port) {
    Q_UNUSED(ip);
    m_myName = name;

    m_UdpDiscovery.stop();
    m_chatManager.closeAllConnections();
    m_tcpServer.stop();

    if (!m_tcpServer.start(port)) {
        QMessageBox::critical(this, "Lỗi TCP Server",
            QString("Không thể mở cổng TCP từ %1. Vui lòng thử cổng khác!").arg(port));
        m_myTcpPort = port;
    } else {
        m_myTcpPort = m_tcpServer.getPort();
    }

    const QString localIp = QString::fromStdString(UdpDiscovery::getLocalLanIp());
    setWindowTitle(QString("HCMUS P2P LAN Chat & File Sharing - %1 (%2:%3)").arg(name).arg(localIp).arg(m_myTcpPort));
    if (m_myProfileLabel) m_myProfileLabel->setText(name);
    if (m_myEndpointLabel) m_myEndpointLabel->setText(localIp + ":" + QString::number(m_myTcpPort));

    const std::string utf8Name = m_myName.toUtf8().toStdString();
    m_chatManager.setMyInfo(utf8Name, m_myTcpPort);

    const std::string statusStr = (m_statusCombo && m_statusCombo->currentIndex() == 1) ? "away" : "online";
    m_UdpDiscovery.start(utf8Name, m_myTcpPort, statusStr);
}

void MainWindow::onStatusChanged(int index) {
    const std::string status = (index == 1) ? "away" : "online";
    m_UdpDiscovery.setStatus(status);
}

void MainWindow::onConnectIpClicked() {
    bool ok = false;
    const QString input = QInputDialog::getText(
        this,
        "Kết nối trực tiếp qua IP",
        "Nhập địa chỉ IP:Port của máy bạn bè (ví dụ 10.232.6.68:5001):",
        QLineEdit::Normal,
        "",
        &ok
    ).trimmed();

    if (!ok || input.isEmpty()) {
        return;
    }

    const int colonIdx = input.lastIndexOf(':');
    if (colonIdx <= 0 || colonIdx + 1 >= input.size()) {
        QMessageBox::warning(this, "Định dạng không hợp lệ", "Vui lòng nhập đúng định dạng IP:Port (ví dụ: 192.168.1.15:5001).");
        return;
    }

    const QString ip = input.left(colonIdx).trimmed();
    bool portOk = false;
    const int port = input.mid(colonIdx + 1).trimmed().toInt(&portOk);
    if (!portOk || port < 1 || port > 65535) {
        QMessageBox::warning(this, "Cổng không hợp lệ", "Cổng TCP phải nằm trong khoảng 1 đến 65535.");
        return;
    }

    m_UdpDiscovery.addUnicastTarget(ip.toStdString());

    TcpConnection* conn = m_chatManager.getOrCreateConnection(ip.toStdString(), port);
    if (!conn) {
        QMessageBox::warning(
            this,
            "Không thể kết nối",
            QString("Không thể kết nối TCP tới %1:%2.\n\n"
                    "Nếu 2 máy đang dùng Wi-Fi trường học (chặn kết nối giữa các máy), hãy thử dùng Điểm phát sóng di động (Hotspot) điện thoại và kiểm tra Windows Firewall.")
                .arg(ip)
                .arg(port)
        );
        return;
    }

    const QString peerName = QString::fromUtf8(conn->getPeerName().c_str());
    const QString displayName = (peerName.isEmpty() || peerName == "Unknown") ? ip : peerName;
    addOrUpdatePeer(displayName, ip, port, "online", 0);
}

void MainWindow::addOrUpdatePeer(const QString& name, const QString& ip, int port, const QString& status, int unreadCount) {
    const QString key = ip + ":" + QString::number(port);
    const QString dotColor = (status == "away") ? "#F0B232" : "#23A55A";
    const QString statusText = (status == "away") ? "Bận" : "Trực tuyến";
    const QString endpointWithStatus = key + " • " + statusText;

    for (int i = 0; i < m_peerListWidget->count(); ++i) {
        QListWidgetItem* item = m_peerListWidget->item(i);
        if (item->data(Qt::UserRole).toString() == key) {
            item->setData(Qt::UserRole + 1, name);
            item->setData(Qt::UserRole + 2, status);
            if (QWidget* w = m_peerListWidget->itemWidget(item)) {
                if (auto* dot = w->findChild<QLabel*>("peerDotLabel")) {
                    dot->setStyleSheet(QString("color: %1; font-size: 14px; background: transparent;").arg(dotColor));
                }
                if (auto* nameLbl = w->findChild<QLabel*>("peerNameLabel")) {
                    nameLbl->setText(name);
                }
                if (auto* epLbl = w->findChild<QLabel*>("peerEndpointLabel")) {
                    epLbl->setText(endpointWithStatus);
                }
                if (auto* badge = w->findChild<QLabel*>("unreadBadge")) {
                    badge->setText(unreadCount > 99 ? "99+" : QString::number(unreadCount));
                    badge->setFixedSize(unreadCount > 99 ? 28 : 22, 22);
                    badge->setVisible(unreadCount > 0);
                }
            }
            if (key == m_currentPeerKey) {
                m_currentPeerName = name;
                m_partnerHeaderLabel->setText("Trò chuyện cùng " + m_currentPeerName);
                m_partnerStatusLabel->setText(m_currentPeerKey + " • " + statusText);
            }
            return;
        }
    }

    QListWidgetItem* newItem = new QListWidgetItem(m_peerListWidget);
    newItem->setData(Qt::UserRole, key);
    newItem->setData(Qt::UserRole + 1, name);
    newItem->setData(Qt::UserRole + 2, status);
    newItem->setSizeHint(QSize(260, 56));

    QWidget* itemWidget = new QWidget();
    itemWidget->setObjectName("peerItemWidget");
    itemWidget->setStyleSheet("#peerItemWidget { background: transparent; }");
    QHBoxLayout* itemLayout = new QHBoxLayout(itemWidget);
    itemLayout->setContentsMargins(8, 4, 8, 4);
    itemLayout->setSpacing(10);

    QLabel* dot = new QLabel("●", itemWidget);
    dot->setObjectName("peerDotLabel");
    dot->setStyleSheet(QString("color: %1; font-size: 14px; background: transparent;").arg(dotColor));
    itemLayout->addWidget(dot);

    QVBoxLayout* textLayout = new QVBoxLayout();
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(4);

    QLabel* nameLabel = new QLabel(name, itemWidget);
    nameLabel->setObjectName("peerNameLabel");
    nameLabel->setFixedHeight(18);

    QLabel* endpointLabel = new QLabel(endpointWithStatus, itemWidget);
    endpointLabel->setObjectName("peerEndpointLabel");
    endpointLabel->setFixedHeight(16);

    textLayout->addWidget(nameLabel);
    textLayout->addWidget(endpointLabel);
    itemLayout->addLayout(textLayout, 1);

    QLabel* unreadBadge = new CircleBadgeLabel(unreadCount > 99 ? "99+" : QString::number(unreadCount), itemWidget);
    unreadBadge->setObjectName("unreadBadge");
    unreadBadge->setFixedSize(unreadCount > 99 ? 28 : 22, 22);
    unreadBadge->setVisible(unreadCount > 0);
    itemLayout->addWidget(unreadBadge, 0, Qt::AlignVCenter);

    m_peerListWidget->setItemWidget(newItem, itemWidget);

    if (m_peerCountLabel) {
        m_peerCountLabel->setText(QString("Bạn bè trong mạng LAN  <font color='#0084FF'><b>(%1)</b></font>").arg(m_peerListWidget->count()));
    }

    showNotification(QString("%1 (%2) vừa trực tuyến.").arg(name, key), false);
}

void MainWindow::updatePeerUnreadBadge(const QString& peerKey, int unreadCount) {
    for (int i = 0; i < m_peerListWidget->count(); ++i) {
        QListWidgetItem* item = m_peerListWidget->item(i);
        if (item->data(Qt::UserRole).toString() == peerKey) {
            if (QWidget* w = m_peerListWidget->itemWidget(item)) {
                if (auto* badge = w->findChild<QLabel*>("unreadBadge")) {
                    badge->setText(unreadCount > 99 ? "99+" : QString::number(unreadCount));
                    badge->setFixedSize(unreadCount > 99 ? 28 : 22, 22);
                    badge->setVisible(unreadCount > 0);
                }
            }
            break;
        }
    }
}

void MainWindow::removePeer(const QString& peerKey) {
    QString removedName = peerKey;
    bool found = false;
    for (int i = 0; i < m_peerListWidget->count(); ++i) {
        QListWidgetItem* item = m_peerListWidget->item(i);
        if (item->data(Qt::UserRole).toString() == peerKey) {
            removedName = item->data(Qt::UserRole + 1).toString();
            delete m_peerListWidget->takeItem(i);
            found = true;
            break;
        }
    }
    if (m_peerCountLabel) {
        m_peerCountLabel->setText(QString("Bạn bè trong mạng LAN  <font color='#0084FF'><b>(%1)</b></font>").arg(m_peerListWidget->count()));
    }

    m_chatManager.disconnectPeer(peerKey.toUtf8().toStdString());

    if (found) {
        showNotification(QString("%1 (%2) đã ngoại tuyến.").arg(removedName, peerKey), true);
    }

    if (peerKey == m_currentPeerKey) {
        m_currentPeerKey.clear();
        m_currentPeerName.clear();
        m_chatManager.selectPartner("");

        m_partnerHeaderLabel->setText("Chưa chọn người nhận");
        m_partnerStatusLabel->setText("Người bạn này đã ngắt kết nối");
        if (m_connectedBadge) {
            m_connectedBadge->setVisible(false);
        }
        if (m_leaveChatBtn) {
            m_leaveChatBtn->setVisible(false);
        }

        m_messageInput->setEnabled(false);
        m_messageInput->setPlaceholderText("Người bạn này đã thoát. Hãy chọn bạn khác...");
        m_sendBtn->setEnabled(false);
        m_sendFileBtn->setEnabled(false);

        appendSystemNotice("Người bạn này đã ngắt kết nối khỏi phòng chat.", true);
    }
}

void MainWindow::appendChatMessage(const QString& sender, const QString& text, const QString& timeStr, bool isMine) {
    renderMessageBubble(sender, text, timeStr, isMine);
    scrollToBottom();
}

void MainWindow::setFileProgress(int percent, const QString& statusText) {
    if (m_fileProgressContainer) m_fileProgressContainer->setVisible(true);
    if (m_fileProgressLabel) m_fileProgressLabel->setText(statusText);
    if (m_fileProgressBar) m_fileProgressBar->setValue(percent);
}

void MainWindow::hideFileProgress() {
    if (m_fileProgressContainer) {
        m_fileProgressContainer->setVisible(false);
    }
}

void MainWindow::onSendMessageClicked() {
    if (m_currentPeerKey.isEmpty()) return;

    const QString text = m_messageInput->text().trimmed();
    if (text.isEmpty()) return;

    if (!m_chatManager.sendMessage(text.toUtf8().toStdString())) {
        if (m_connectedBadge) m_connectedBadge->setText("Lỗi kết nối");
        appendSystemNotice("Không thể gửi tin nhắn tới " + m_currentPeerName + " (lỗi kết nối TCP).", true);
        return;
    }

    if (m_connectedBadge) m_connectedBadge->setText("Đã kết nối");

    const QString now = QDateTime::currentDateTime().toString("hh:mm");
    appendChatMessage(m_myName, text, now, true);
    m_messageInput->clear();
    m_messageInput->setFocus();
}

void MainWindow::onSendFileClicked() {
    if (m_currentPeerKey.isEmpty()) return;

    const QString filePath = QFileDialog::getOpenFileName(
        this,
        "Chọn tệp tin để gửi",
        "",
        "All Files (*.*)"
    );

    if (filePath.isEmpty()) return;

    const QFileInfo info(filePath);
    const QString fileName = info.fileName();
    const qint64 fileSize = info.size();
    const QString targetKey = m_currentPeerKey;

    m_sendFileBtn->setEnabled(false);
    setFileProgress(0, QString("Đang gửi %1 (%2 KB)...").arg(fileName).arg(fileSize / 1024));

    QPointer<MainWindow> self(this);
    m_chatManager.sendFile(
        filePath.toUtf8().toStdString(),
        [self, fileName](int percent) {
            QMetaObject::invokeMethod(self, [self, fileName, percent]() {
                if (!self) return;
                self->setFileProgress(percent, QString("Đang gửi %1 (%2%)...").arg(fileName).arg(percent));
            }, Qt::QueuedConnection);
        },
        [self, fileName, targetKey](bool success, const std::string& err) {
            QMetaObject::invokeMethod(self, [self, fileName, targetKey, success, err]() {
                if (!self) return;
                self->m_sendFileBtn->setEnabled(!self->m_currentPeerKey.isEmpty());

                if (success) {
                    self->setFileProgress(100, QString("Đã gửi %1 thành công!").arg(fileName));
                    if (self->m_currentPeerKey == targetKey) {
                        const QString now = QDateTime::currentDateTime().toString("hh:mm");
                        self->appendChatMessage(self->m_myName, QString("[File đính kèm] %1").arg(fileName), now, true);
                    }
                    QTimer::singleShot(2000, self, &MainWindow::hideFileProgress);
                } else {
                    self->hideFileProgress();
                    QMessageBox::warning(self, "Lỗi gửi file",
                        QString("Không thể gửi %1: %2")
                            .arg(fileName)
                            .arg(QString::fromUtf8(err.c_str())));
                }
            }, Qt::QueuedConnection);
        }
    );
}

void MainWindow::onPeerSelected(QListWidgetItem* item) {
    if (!item) return;

    m_currentPeerKey = item->data(Qt::UserRole).toString();
    m_currentPeerName = item->data(Qt::UserRole + 1).toString();
    const QString status = item->data(Qt::UserRole + 2).toString();

    const std::string peerKeyUtf8 = m_currentPeerKey.toUtf8().toStdString();
    m_chatManager.setPeerDisplayName(peerKeyUtf8, m_currentPeerName.toUtf8().toStdString());
    m_chatManager.selectPartner(peerKeyUtf8);
    updatePeerUnreadBadge(m_currentPeerKey, 0);

    const QString statusText = (status == "away") ? "Bận" : "Trực tuyến";
    m_partnerHeaderLabel->setText("Trò chuyện cùng " + m_currentPeerName);
    m_partnerStatusLabel->setText(m_currentPeerKey + " • " + statusText);
    if (m_connectedBadge) {
        m_connectedBadge->setVisible(true);
        m_connectedBadge->setText(m_chatManager.isPeerConnected(peerKeyUtf8) ? "Đã kết nối" : "Đang kết nối...");
    }
    if (m_leaveChatBtn) {
        m_leaveChatBtn->setVisible(true);
    }

    while (m_messagesLayout->count() > 1) {
        QLayoutItem* layoutItem = m_messagesLayout->takeAt(0);
        if (layoutItem->widget()) {
            delete layoutItem->widget();
        }
        delete layoutItem;
    }

    appendSystemNotice(QString("Đã chọn trò chuyện với %1.").arg(m_currentPeerName), false);

    const auto history = m_chatManager.getHistory(peerKeyUtf8);
    for (const auto& msg : history) {
        renderMessageBubble(
            QString::fromUtf8(msg.sender.c_str()),
            QString::fromUtf8(msg.text.c_str()),
            formatTimePoint(msg.timestamp),
            msg.isMine
        );
    }
    scrollToBottom();

    m_messageInput->setEnabled(true);
    m_messageInput->setPlaceholderText("Nhập tin nhắn... (Nhấn Enter để gửi)");
    m_messageInput->setFocus();
    m_sendBtn->setEnabled(true);
    m_sendFileBtn->setEnabled(true);

    // Chu dong mo ket noi TCP ngay khi chon ban chat (chay luong nen de khong do UI)
    if (!m_chatManager.isPeerConnected(peerKeyUtf8)) {
        const int colonIdx = m_currentPeerKey.lastIndexOf(':');
        if (colonIdx > 0 && colonIdx + 1 < m_currentPeerKey.size()) {
            const std::string targetIp = m_currentPeerKey.left(colonIdx).toStdString();
            const int targetPort = m_currentPeerKey.mid(colonIdx + 1).toInt();
            const QString targetKey = m_currentPeerKey;
            const QString targetName = m_currentPeerName;
            QPointer<MainWindow> self(this);

            m_connectThreads.emplace_back([this, self, targetIp, targetPort, targetKey, targetName]() {
                const bool ok = (m_chatManager.getOrCreateConnection(targetIp, targetPort) != nullptr);
                QMetaObject::invokeMethod(self, [self, targetKey, targetName, ok]() {
                    if (!self || self->m_currentPeerKey != targetKey) return;
                    if (ok) {
                        if (self->m_connectedBadge) self->m_connectedBadge->setText("Đã kết nối");
                    } else {
                        if (self->m_connectedBadge) self->m_connectedBadge->setText("Lỗi kết nối");
                        self->appendSystemNotice(
                            QString("Không thể mở kết nối TCP tới %1 (%2). Người này có thể đã offline hoặc bị chặn Firewall.")
                                .arg(targetName, targetKey),
                            true
                        );
                    }
                }, Qt::QueuedConnection);
            });
        }
    }
}

void MainWindow::onLeaveChatClicked() {
    if (m_currentPeerKey.isEmpty()) return;

    const QString leftName = m_currentPeerName;
    m_chatManager.disconnectPeer(m_currentPeerKey.toUtf8().toStdString());
    m_chatManager.selectPartner("");

    m_currentPeerKey.clear();
    m_currentPeerName.clear();
    m_peerListWidget->clearSelection();

    m_partnerHeaderLabel->setText("Chưa chọn người nhận");
    m_partnerStatusLabel->setText("Nhấp vào bạn bè bên trái để bắt đầu nhắn tin hoặc gửi file");
    if (m_connectedBadge) m_connectedBadge->setVisible(false);
    if (m_leaveChatBtn) m_leaveChatBtn->setVisible(false);

    m_messageInput->clear();
    m_messageInput->setEnabled(false);
    m_messageInput->setPlaceholderText("Nhấp vào bạn bè bên trái để bắt đầu chat...");
    m_sendBtn->setEnabled(false);
    m_sendFileBtn->setEnabled(false);

    while (m_messagesLayout->count() > 1) {
        QLayoutItem* layoutItem = m_messagesLayout->takeAt(0);
        if (layoutItem->widget()) {
            delete layoutItem->widget();
        }
        delete layoutItem;
    }

    showNotification(QString("Đã đóng phiên trò chuyện với %1.").arg(leftName), false);
}

void MainWindow::onToggleTheme() {
    m_isDarkMode = !m_isDarkMode;

    if (m_isDarkMode) {
        m_themeBtn->setText("☀️");
        setStyleSheet(R"(
            QWidget { font-family: 'Segoe UI', Arial, sans-serif; color: #DBDEE1; }
            #centralWidget { background-color: #1E1F22; }
            #userCard, #chatHeaderCard, #chatScrollArea, #chatScrollContent, #peerListWidget, #fileEmbed {
                background-color: #2B2D31; border: 1px solid #1F2023; border-radius: 14px;
            }
            #myProfileName { font-size: 16px; font-weight: 800; color: #5865F2; }
            #myProfilePort, #statusTitle, #chatPartnerSubtitle { font-size: 12px; color: #949BA4; }
            #statusCombo { background-color: #313338; border: 1px solid #1F2023; border-radius: 8px; color: #DBDEE1; padding: 4px 8px; }
            #peerCountLabel { font-size: 13px; font-weight: 700; color: #DBDEE1; }
            #connectIpBtn { background-color: #233644; color: #0084FF; border: 1px solid #0084FF; border-radius: 10px; padding: 2px 10px; font-size: 11.5px; font-weight: 700; }
            #peerListWidget::item { border-radius: 10px; padding: 8px 10px; margin-bottom: 4px; }
            #peerListWidget::item:hover { background-color: #35373C; }
            #peerListWidget::item:selected { background-color: #404249; border: 1px solid #5865F2; }
            #peerNameLabel { font-weight: 700; font-size: 13.5px; color: #FFFFFF; background: transparent; }
            #peerEndpointLabel { font-size: 11.5px; color: #949BA4; background: transparent; }
            #unreadBadge { background-color: #E02424; color: #FFFFFF; border-radius: 11px; padding: 0px; font-size: 11px; font-weight: 700; }
            #chatPartnerTitle { font-size: 16px; font-weight: 700; color: #FFFFFF; }
            #connectedBadge { background-color: #233644; color: #0084FF; border-radius: 12px; padding: 4px 12px; font-weight: 700; }
            #leaveChatBtn { background-color: #383A40; color: #DBDEE1; border: 1px solid #4E5058; border-radius: 14px; padding: 6px 12px; font-weight: 600; }
            #disconnectBtn { background-color: #3C2224; color: #F23F43; border: none; border-radius: 14px; padding: 6px 14px; font-weight: 700; }
            #themeBtn, #attachBtn { background-color: #383A40; color: #DBDEE1; border: none; border-radius: 17px; }
            #messageInput { background-color: #383A40; border: 1.5px solid transparent; border-radius: 21px; padding: 0 16px; color: #FFFFFF; }
            #messageInput:focus { border: 1.5px solid #5865F2; }
            #sendBtn { background-color: #5865F2; color: #FFFFFF; border: none; border-radius: 20px; font-size: 15px; }
            #myBubble { background-color: #5865F2; color: #FFFFFF; border-radius: 18px; padding: 9px 16px; font-size: 14px; }
            #peerBubble { background-color: #383A40; color: #DBDEE1; border-radius: 18px; padding: 9px 16px; font-size: 14px; }
            #systemMessageLabel { color: #949BA4; font-size: 12px; font-weight: 600; padding: 6px 0; }
        )");
    } else {
        m_themeBtn->setText("🌙");
        applyStyleSheet();
    }
}

void MainWindow::onDisconnectClicked() {
    m_UdpDiscovery.stop();
    m_chatManager.clearAllData();
    m_tcpServer.stop();

    m_currentPeerKey.clear();
    m_currentPeerName.clear();
    m_partnerHeaderLabel->setText("Chưa chọn người nhận");
    m_partnerStatusLabel->setText("Nhấp vào bạn bè bên trái để bắt đầu nhắn tin hoặc gửi file");
    if (m_connectedBadge) {
        m_connectedBadge->setVisible(false);
    }
    if (m_leaveChatBtn) {
        m_leaveChatBtn->setVisible(false);
    }
    if (m_notifyBanner) {
        m_notifyBanner->setVisible(false);
    }

    m_messageInput->clear();
    m_messageInput->setEnabled(false);
    m_messageInput->setPlaceholderText("Nhấp vào bạn bè bên trái để bắt đầu chat...");
    m_sendBtn->setEnabled(false);
    m_sendFileBtn->setEnabled(false);
    hideFileProgress();

    while (m_messagesLayout->count() > 1) {
        QLayoutItem* layoutItem = m_messagesLayout->takeAt(0);
        if (layoutItem->widget()) {
            delete layoutItem->widget();
        }
        delete layoutItem;
    }

    m_peerListWidget->clear();
    if (m_peerCountLabel) {
        m_peerCountLabel->setText("Bạn bè trong mạng LAN  <font color='#0084FF'><b>(0)</b></font>");
    }

    this->hide();

    SetupDialog setupDlg;
    if (setupDlg.exec() == QDialog::Accepted) {
        const QString newName = setupDlg.getUserName();
        const int newPort = setupDlg.getTcpPort();
        setMyProfile(newName, "127.0.0.1", newPort);
        this->show();
    } else {
        this->close();
    }
}
