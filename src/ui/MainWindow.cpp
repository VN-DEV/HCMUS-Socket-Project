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
#include <QFile>
#include <QFileInfo>
#include <QScrollBar>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QFontMetrics>
#include <QDesktopServices>
#include <QUrl>
#include <QProcess>
#include <QStandardPaths>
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

QString formatFileSize(qint64 bytes) {
    if (bytes < 1024) {
        return QString("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QString::number(static_cast<double>(bytes) / 1024.0, 'f', 2) + " KB";
    }
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 2) + " MB";
}

enum class FileCategory {
    Image,
    Video,
    Audio,
    Pdf,
    Document,
    Spreadsheet,
    Presentation,
    Archive,
    Other
};

FileCategory classifyFileExt(const QString& extLower) {
    if (extLower == "png" || extLower == "jpg" || extLower == "jpeg" ||
        extLower == "gif" || extLower == "bmp" || extLower == "webp" || extLower == "ico") {
        return FileCategory::Image;
    }
    if (extLower == "mp4" || extLower == "mkv" || extLower == "avi" ||
        extLower == "mov" || extLower == "webm" || extLower == "wmv" ||
        extLower == "flv" || extLower == "m4v") {
        return FileCategory::Video;
    }
    if (extLower == "mp3" || extLower == "wav" || extLower == "flac" ||
        extLower == "aac" || extLower == "ogg" || extLower == "m4a" || extLower == "wma") {
        return FileCategory::Audio;
    }
    if (extLower == "pdf") return FileCategory::Pdf;
    if (extLower == "doc" || extLower == "docx" || extLower == "txt" ||
        extLower == "rtf" || extLower == "md") return FileCategory::Document;
    if (extLower == "xls" || extLower == "xlsx" || extLower == "csv") return FileCategory::Spreadsheet;
    if (extLower == "ppt" || extLower == "pptx") return FileCategory::Presentation;
    if (extLower == "zip" || extLower == "rar" || extLower == "7z" ||
        extLower == "tar" || extLower == "gz") return FileCategory::Archive;
    return FileCategory::Other;
}

class FileTypeIconWidget : public QWidget {
public:
    FileTypeIconWidget(FileCategory category, const QString& extUpper, QWidget* parent = nullptr)
        : QWidget(parent), m_category(category), m_ext(extUpper) {
        setFixedSize(44, 44);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        QColor bg("#64748B");
        switch (m_category) {
            case FileCategory::Video:        bg = QColor("#9B6BFF"); break;
            case FileCategory::Audio:        bg = QColor("#0EA5E9"); break;
            case FileCategory::Image:        bg = QColor("#10B981"); break;
            case FileCategory::Pdf:          bg = QColor("#EF4444"); break;
            case FileCategory::Document:     bg = QColor("#2563EB"); break;
            case FileCategory::Spreadsheet:  bg = QColor("#16A34A"); break;
            case FileCategory::Presentation: bg = QColor("#EA580C"); break;
            case FileCategory::Archive:      bg = QColor("#D97706"); break;
            case FileCategory::Other:        bg = QColor("#64748B"); break;
        }

        // Ve than icon bo goc co nep gap goc phai tren
        const qreal fold = 10.0;
        QPainterPath body;
        body.addRoundedRect(QRectF(2.0, 2.0, width() - 4.0, height() - 4.0), 8.0, 8.0);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawPath(body);

        // Ve tam giac nep gap mo o goc phai tren
        QPainterPath corner;
        corner.moveTo(width() - 2.0 - fold, 2.0);
        corner.lineTo(width() - 2.0, 2.0 + fold);
        corner.lineTo(width() - 2.0 - fold, 2.0 + fold);
        corner.closeSubpath();
        p.setBrush(QColor(255, 255, 255, 70));
        p.drawPath(corner);

        p.setPen(Qt::white);
        if (m_category == FileCategory::Video) {
            // Ve nut Play trang giua icon (giong mau Zalo)
            QPolygonF tri;
            tri << QPointF(17.5, 14.5) << QPointF(17.5, 29.5) << QPointF(30.0, 22.0);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawPolygon(tri);
        } else {
            QString label = m_ext.isEmpty() ? "FILE" : m_ext.left(4);
            QFont f("Segoe UI");
            f.setPixelSize(label.size() >= 4 ? 10 : 11);
            f.setBold(true);
            p.setFont(f);
            p.drawText(rect().adjusted(2, 4, -2, -2), Qt::AlignCenter, label);
        }
    }

private:
    FileCategory m_category;
    QString m_ext;
};

class MediaPreviewButton : public QPushButton {
public:
    MediaPreviewButton(FileCategory category, const QPixmap& pixmap, const QString& extUpper, QWidget* parent = nullptr)
        : QPushButton(parent), m_category(category), m_pixmap(pixmap), m_ext(extUpper) {
        setCursor(Qt::PointingHandCursor);
        setFlat(true);
        setStyleSheet("border: none; background: transparent;");
        if (category == FileCategory::Image && !m_pixmap.isNull()) {
            const QSize scaled = m_pixmap.size().scaled(332, 210, Qt::KeepAspectRatio);
            setFixedSize(qMax(160, scaled.width()), qMax(96, scaled.height()));
        } else if (category == FileCategory::Video) {
            setFixedSize(332, 166);
        } else {
            setFixedSize(332, 62);
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath clip;
        clip.addRoundedRect(r, 10.0, 10.0);
        p.setClipPath(clip);

        if (m_category == FileCategory::Image && !m_pixmap.isNull()) {
            p.fillRect(r, QColor("#0F172A"));
            const QPixmap scaled = m_pixmap.scaled(size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const int x = (width() - scaled.width()) / 2;
            const int y = (height() - scaled.height()) / 2;
            p.drawPixmap(x, y, scaled);
        } else if (m_category == FileCategory::Video) {
            p.fillRect(r, QColor("#101B27"));
            // Vong tron nut Play o giua (giong anh mau)
            const QPointF center = r.center();
            p.setPen(Qt::NoPen);
            p.setBrush(underMouse() ? QColor(120, 134, 152, 220) : QColor(88, 100, 114, 195));
            p.drawEllipse(center, 23.0, 23.0);

            QPolygonF playTri;
            playTri << QPointF(center.x() - 6.0, center.y() - 9.0)
                    << QPointF(center.x() - 6.0, center.y() + 9.0)
                    << QPointF(center.x() + 10.0, center.y());
            p.setBrush(Qt::white);
            p.drawPolygon(playTri);

            // Nhan dinh dang video nho goc phai duoi
            QFont f("Segoe UI");
            f.setPixelSize(10);
            f.setBold(true);
            p.setFont(f);
            const QRectF tagRect(r.right() - 48, r.bottom() - 24, 40, 18);
            p.setBrush(QColor(0, 0, 0, 140));
            p.drawRoundedRect(tagRect, 5.0, 5.0);
            p.setPen(Qt::white);
            p.drawText(tagRect, Qt::AlignCenter, m_ext);
        } else {
            // Audio preview strip
            p.fillRect(r, QColor("#101B27"));
            const QPointF playCenter(32.0, r.center().y());
            p.setPen(Qt::NoPen);
            p.setBrush(underMouse() ? QColor("#38BDF8") : QColor("#0EA5E9"));
            p.drawEllipse(playCenter, 17.0, 17.0);

            QPolygonF playTri;
            playTri << QPointF(playCenter.x() - 4.5, playCenter.y() - 6.5)
                    << QPointF(playCenter.x() - 4.5, playCenter.y() + 6.5)
                    << QPointF(playCenter.x() + 7.5, playCenter.y());
            p.setBrush(Qt::white);
            p.drawPolygon(playTri);

            // Ve cac cot song am thanh
            const int heights[] = {10, 20, 14, 28, 18, 24, 12, 26, 20, 14, 22, 16, 10, 18, 12};
            p.setBrush(QColor("#38BDF8"));
            for (int i = 0; i < 15; ++i) {
                const qreal bx = 64.0 + i * 9.0;
                const qreal bh = heights[i];
                p.drawRoundedRect(QRectF(bx, r.center().y() - bh / 2.0, 4.0, bh), 2.0, 2.0);
            }

            QFont f("Segoe UI");
            f.setPixelSize(11);
            f.setBold(true);
            p.setFont(f);
            p.setPen(QColor("#CBD5E1"));
            p.drawText(QRectF(206.0, 0.0, r.width() - 216.0, r.height()),
                       Qt::AlignVCenter | Qt::AlignRight, "Nhấn để phát " + m_ext);
        }
    }

private:
    FileCategory m_category;
    QPixmap m_pixmap;
    QString m_ext;
};

class ActionIconButton : public QPushButton {
public:
    enum class Kind { Folder, Download };

    ActionIconButton(Kind kind, const QString& tooltip, QWidget* parent = nullptr)
        : QPushButton(parent), m_kind(kind) {
        setObjectName("fileCardActionBtn");
        setFixedSize(30, 30);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tooltip);
        setFlat(true);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
        const bool hovered = underMouse();
        const QColor borderCol = hovered ? QColor("#0084FF") : QColor(148, 163, 184, 120);
        const QColor fillCol = hovered ? QColor(0, 132, 255, 36) : QColor(15, 23, 42, 35);
        const QColor strokeCol = hovered ? QColor("#0084FF") : palette().color(QPalette::WindowText);

        p.setPen(QPen(borderCol, 1.2));
        p.setBrush(fillCol);
        p.drawRoundedRect(r, 6.0, 6.0);

        QPen iconPen(strokeCol, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(iconPen);
        p.setBrush(Qt::NoBrush);

        if (m_kind == Kind::Folder) {
            QPainterPath path;
            path.moveTo(8.0, 11.0);
            path.lineTo(12.5, 11.0);
            path.lineTo(14.5, 13.0);
            path.lineTo(22.0, 13.0);
            path.lineTo(22.0, 21.0);
            path.lineTo(8.0, 21.0);
            path.closeSubpath();
            p.drawPath(path);
        } else {
            // Mui ten tai xuong + khay day
            p.drawLine(QPointF(15.0, 8.5), QPointF(15.0, 17.5));
            p.drawLine(QPointF(11.5, 14.5), QPointF(15.0, 18.0));
            p.drawLine(QPointF(18.5, 14.5), QPointF(15.0, 18.0));
            p.drawLine(QPointF(9.5, 21.0), QPointF(20.5, 21.0));
        }
    }

private:
    Kind m_kind;
};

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
        m_downloadDirPath = curDir.absoluteFilePath("../downloads");
    } else {
        m_downloadDirPath = curDir.absoluteFilePath("downloads");
    }
    QDir().mkpath(m_downloadDirPath);
    m_chatManager.setDownloadDir(m_downloadDirPath.toUtf8().toStdString());

    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, &MainWindow::onRefreshPeerList);
    m_refreshTimer->start(1000);

    m_hideProgressTimer = new QTimer(this);
    m_hideProgressTimer->setSingleShot(true);
    connect(m_hideProgressTimer, &QTimer::timeout, this, [this]() {
        if (m_activeFileTransfers <= 0) {
            hideFileProgress();
        }
    });
}

MainWindow::~MainWindow() {
    m_sessionId.fetch_add(1);
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
    if (m_notifyTimer) {
        m_notifyTimer->stop();
    }
    if (m_hideProgressTimer) {
        m_hideProgressTimer->stop();
    }
    m_UdpDiscovery.stop();
    m_tcpServer.stop();
    m_chatManager.closeAllConnections();
    joinAllConnectTasks();
}

void MainWindow::launchConnectTask(std::function<void()> fn) {
    reapFinishedConnectTasks();
    auto doneFlag = std::make_shared<std::atomic<bool>>(false);
    std::thread worker([task = std::move(fn), doneFlag]() {
        try {
            task();
        } catch (...) {
        }
        doneFlag->store(true);
    });
    m_connectTasks.push_back({std::move(worker), std::move(doneFlag)});
}

void MainWindow::reapFinishedConnectTasks() {
    for (auto it = m_connectTasks.begin(); it != m_connectTasks.end();) {
        if (it->done && it->done->load()) {
            if (it->thread.joinable()) {
                it->thread.join();
            }
            it = m_connectTasks.erase(it);
        } else {
            ++it;
        }
    }
}

void MainWindow::joinAllConnectTasks() {
    for (auto& task : m_connectTasks) {
        if (task.thread.joinable()) {
            task.thread.join();
        }
    }
    m_connectTasks.clear();
}

void MainWindow::finishOneFileTransferUi(int hideDelayMs) {
    if (m_activeFileTransfers > 0) {
        --m_activeFileTransfers;
    }
    if (m_activeFileTransfers <= 0) {
        m_activeFileTransfers = 0;
        if (hideDelayMs <= 0) {
            if (m_hideProgressTimer) m_hideProgressTimer->stop();
            hideFileProgress();
        } else if (m_hideProgressTimer) {
            m_hideProgressTimer->start(hideDelayMs);
        }
    }
}

void MainWindow::setupBackendCallbacks() {
    m_tcpServer.onNewConnection = [this](SOCKET clientSock, const std::string& clientIp) {
        m_chatManager.handleIncomingConnection(clientSock, clientIp);
    };

    QPointer<MainWindow> self(this);

    m_chatManager.onPeerAuthenticated = [this, self](const std::string& peerKey, const std::string& name, int port) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, name, port]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            const QString qKey = QString::fromStdString(peerKey);
            const QString qName = QString::fromUtf8(name.c_str());
            const int colonIdx = qKey.lastIndexOf(':');
            const QString qIp = (colonIdx > 0) ? qKey.left(colonIdx) : qKey;
            const int unread = w->m_chatManager.getUnreadCount(peerKey);

            // Giu nguyen trang thai hien tai (vi du "away") neu peer da ton tai trong danh sach UDP
            QString existingStatus = "online";
            bool alreadyListed = false;
            for (int i = 0; i < w->m_peerListWidget->count(); ++i) {
                QListWidgetItem* item = w->m_peerListWidget->item(i);
                if (item->data(Qt::UserRole).toString() == qKey) {
                    existingStatus = item->data(Qt::UserRole + 2).toString();
                    alreadyListed = true;
                    break;
                }
            }
            if (!alreadyListed) {
                w->m_manualPeers.insert(qKey);
            }

            w->m_UdpDiscovery.addUnicastTarget(qIp.toStdString());
            w->addOrUpdatePeer(qName, qIp, port, existingStatus, unread);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onNewMessageReceived = [this, self](const std::string& peerKey, const ChatMessage& msg) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, msg]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            const QString qKey = QString::fromStdString(peerKey);
            if (qKey == w->m_currentPeerKey) {
                if (msg.isFile) {
                    w->renderFileBubble(
                        QString::fromUtf8(msg.sender.c_str()),
                        QString::fromUtf8(msg.fileName.c_str()),
                        QString::fromUtf8(msg.filePath.c_str()),
                        static_cast<qint64>(msg.fileSize),
                        formatTimePoint(msg.timestamp),
                        msg.isMine
                    );
                } else {
                    w->renderMessageBubble(
                        QString::fromUtf8(msg.sender.c_str()),
                        QString::fromUtf8(msg.text.c_str()),
                        formatTimePoint(msg.timestamp),
                        msg.isMine
                    );
                }
                w->scrollToBottom();
            }
        }, Qt::QueuedConnection);
    };

    m_chatManager.onUnreadCountChanged = [this, self](const std::string& peerKey, int count) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, count]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            w->updatePeerUnreadBadge(QString::fromStdString(peerKey), count);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onNotification = [this, self](const std::string& notice) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, notice]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            w->showNotification(QString::fromUtf8(notice.c_str()), false);
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceiveProgress = [this, self](const std::string& peerKey, const std::string& fileName, int percent) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, fileName, percent]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            const QString qKey = QString::fromStdString(peerKey);
            if (w->m_receivingPeers.insert(qKey).second) {
                ++w->m_activeFileTransfers;
            }
            if (w->m_hideProgressTimer) {
                w->m_hideProgressTimer->stop();
            }
            const QString qName = QString::fromUtf8(fileName.c_str());
            w->setFileProgress(percent, QString("Đang nhận %1 (%2%)...").arg(qName).arg(percent));
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceived = [this, self](const std::string& peerKey, const std::string& fileName, const std::string& savePath) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, fileName, savePath]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            Q_UNUSED(savePath);
            const QString qKey = QString::fromStdString(peerKey);
            const bool tracked = (w->m_receivingPeers.erase(qKey) > 0);
            const QString qName = QString::fromUtf8(fileName.c_str());
            w->setFileProgress(100, QString("Đã nhận %1 vào thư mục downloads/!").arg(qName));
            if (tracked) {
                w->finishOneFileTransferUi(2500);
            } else if (w->m_activeFileTransfers <= 0 && w->m_hideProgressTimer) {
                w->m_hideProgressTimer->start(2500);
            }
        }, Qt::QueuedConnection);
    };

    m_chatManager.onFileReceiveFailed = [this, self](const std::string& peerKey, const std::string& fileName, const std::string& err) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey, fileName, err]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            const QString qKey = QString::fromStdString(peerKey);
            if (w->m_receivingPeers.erase(qKey) > 0) {
                w->finishOneFileTransferUi(0);
            } else if (w->m_activeFileTransfers <= 0) {
                w->hideFileProgress();
            }
            if (qKey == w->m_currentPeerKey) {
                w->appendSystemNotice(
                    QString("Nhận file %1 thất bại: %2")
                        .arg(QString::fromUtf8(fileName.c_str()))
                        .arg(QString::fromUtf8(err.c_str())),
                    true
                );
            }
        }, Qt::QueuedConnection);
    };

    m_chatManager.onPeerDisconnected = [this, self](const std::string& peerKey) {
        const std::uint64_t epoch = m_sessionId.load();
        QMetaObject::invokeMethod(self, [self, epoch, peerKey]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            if (QString::fromStdString(peerKey) == w->m_currentPeerKey) {
                if (w->m_connectedBadge) {
                    w->m_connectedBadge->setText("Đã ngắt TCP");
                }
                w->appendSystemNotice("Kết nối TCP đã đóng (sẽ tự kết nối lại khi gửi tin mới).", false);
            }
        }, Qt::QueuedConnection);
    };
}

void MainWindow::onRefreshPeerList() {
    reapFinishedConnectTasks();

    if (m_myEndpointLabel && m_myTcpPort > 0) {
        const QString localIp = QString::fromStdString(m_UdpDiscovery.getCachedLocalLanIp());
        m_myEndpointLabel->setText(localIp + ":" + QString::number(m_myTcpPort));
    }

    auto peers = m_UdpDiscovery.getOnlinePeers();

    std::set<QString> activeKeys;
    for (const auto& p : peers) {
        const QString key = QString::fromStdString(p.ip) + ":" + QString::number(p.tcpPort);
        activeKeys.insert(key);
        // Peer nay da hoat dong qua UDP nen tuan thu timeout 10s cua UDP
        m_manualPeers.erase(key);
        const QString qName = QString::fromUtf8(p.name.c_str());
        const QString qIp = QString::fromStdString(p.ip);
        const QString qStatus = QString::fromStdString(p.status);
        m_chatManager.setPeerDisplayName(key.toUtf8().toStdString(), p.name);
        const int unread = m_chatManager.getUnreadCount(key.toUtf8().toStdString());
        addOrUpdatePeer(qName, qIp, p.tcpPort, qStatus, unread);
    }

    for (int i = m_peerListWidget->count() - 1; i >= 0; --i) {
        const QString itemKey = m_peerListWidget->item(i)->data(Qt::UserRole).toString();
        const bool isManualConnected =
            (m_manualPeers.count(itemKey) > 0) &&
            m_chatManager.isPeerConnected(itemKey.toUtf8().toStdString());
        if (activeKeys.find(itemKey) == activeKeys.end() && !isManualConnected) {
            m_manualPeers.erase(itemKey);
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
    m_myProfileLabel->setTextFormat(Qt::PlainText);

    m_myEndpointLabel = new QLabel("Port: " + QString::number(m_myTcpPort), userCard);
    m_myEndpointLabel->setObjectName("myProfilePort");
    m_myEndpointLabel->setTextFormat(Qt::PlainText);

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
    m_partnerHeaderLabel->setTextFormat(Qt::PlainText);

    m_partnerStatusLabel = new QLabel("Nhấp vào bạn bè bên trái để bắt đầu nhắn tin hoặc gửi file", chatHeader);
    m_partnerStatusLabel->setObjectName("chatPartnerSubtitle");
    m_partnerStatusLabel->setTextFormat(Qt::PlainText);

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
    m_notifyBanner->setTextFormat(Qt::PlainText);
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
    m_fileProgressLabel->setTextFormat(Qt::PlainText);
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

        #myFileCard {
            background-color: #EBF5FF;
            border: 1px solid #C6E0FF;
            border-radius: 14px;
        }

        #peerFileCard {
            background-color: #F0F2F5;
            border: 1px solid #E4E6EB;
            border-radius: 14px;
        }

        #fileCardName {
            font-size: 13px;
            font-weight: 700;
            color: #050505;
            background: transparent;
        }

        #fileCardMeta {
            font-size: 11.5px;
            color: #556070;
            background: transparent;
        }

        #fileCardTime {
            font-size: 11px;
            color: #65676B;
            background: transparent;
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
    bubble->setTextFormat(Qt::PlainText);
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
    ++m_renderedMsgCount;
}

void MainWindow::revealFileInFolder(const QString& filePath) {
    const QFileInfo fi(filePath);
    if (fi.exists()) {
        const QString nativePath = QDir::toNativeSeparators(fi.absoluteFilePath());
        QProcess::startDetached("explorer.exe", QStringList() << "/select," << nativePath);
    } else {
        const QString fallbackDir = fi.absolutePath().isEmpty() ? m_downloadDirPath : fi.absolutePath();
        QDir().mkpath(fallbackDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(fallbackDir));
    }
}

QString MainWindow::ensureFileAutoDownloaded(const QString& sourcePath, const QString& fileName) {
    auto it = m_downloadedFiles.find(sourcePath);
    if (it != m_downloadedFiles.end() && QFileInfo::exists(it->second)) {
        return it->second;
    }

    QDir dlDir(m_downloadDirPath);
    dlDir.mkpath(".");

    const QFileInfo srcInfo(sourcePath);
    if (!srcInfo.exists()) {
        return sourcePath;
    }

    // Neu tep da nam san trong thu muc downloads/ (duoc TcpConnection luu san)
    const QString srcCanonicalDir = QFileInfo(srcInfo.absolutePath()).canonicalFilePath();
    const QString dlCanonicalDir = QFileInfo(dlDir.absolutePath()).canonicalFilePath();
    if (!srcCanonicalDir.isEmpty() && srcCanonicalDir == dlCanonicalDir) {
        m_downloadedFiles[sourcePath] = srcInfo.absoluteFilePath();
        return srcInfo.absoluteFilePath();
    }

    // Neu tep nam o noi khac thi tu dong sao chep vao thu muc downloads/
    QString targetPath = dlDir.filePath(fileName);
    int counter = 1;
    const QString base = QFileInfo(fileName).completeBaseName();
    const QString ext = QFileInfo(fileName).suffix();
    while (QFileInfo::exists(targetPath)) {
        const QString numbered = ext.isEmpty()
            ? QString("%1 (%2)").arg(base).arg(counter++)
            : QString("%1 (%2).%3").arg(base).arg(counter++).arg(ext);
        targetPath = dlDir.filePath(numbered);
    }

    if (QFile::copy(sourcePath, targetPath)) {
        m_downloadedFiles[sourcePath] = targetPath;
        return targetPath;
    }

    m_downloadedFiles[sourcePath] = srcInfo.absoluteFilePath();
    return srcInfo.absoluteFilePath();
}

void MainWindow::renderFileBubble(const QString& sender,
                                  const QString& fileName,
                                  const QString& filePath,
                                  qint64 fileSize,
                                  const QString& timeStr,
                                  bool isMine) {
    Q_UNUSED(sender);

    const QFileInfo fi(filePath);
    const qint64 actualSize = (fileSize > 0) ? fileSize : (fi.exists() ? fi.size() : 0);
    const QString extLower = QFileInfo(fileName).suffix().toLower();
    const QString extUpper = extLower.isEmpty() ? "FILE" : extLower.toUpper();
    const FileCategory category = classifyFileExt(extLower);

    QWidget* rowWidget = new QWidget(m_scrollContent);
    QHBoxLayout* rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(0, 4, 0, 4);
    rowLayout->setSpacing(8);

    QFrame* card = new QFrame(rowWidget);
    card->setObjectName(isMine ? "myFileCard" : "peerFileCard");
    card->setFixedWidth(356);

    QVBoxLayout* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(12, 12, 12, 10);
    cardLayout->setSpacing(10);

    // 1. Khung xem truoc (hinh anh that / video play box / audio waveform)
    if (category == FileCategory::Image) {
        QPixmap pix;
        if (fi.exists()) {
            pix.load(filePath);
        }
        if (!pix.isNull()) {
            auto* previewBtn = new MediaPreviewButton(FileCategory::Image, pix, extUpper, card);
            previewBtn->setToolTip("Nhấn để mở xem ảnh gốc");
            connect(previewBtn, &QPushButton::clicked, this, [this, filePath, fileName, isMine]() {
                QString openTarget = filePath;
                if (!isMine) {
                    openTarget = ensureFileAutoDownloaded(filePath, fileName);
                }
                if (QFileInfo::exists(openTarget)) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(openTarget));
                }
            });
            cardLayout->addWidget(previewBtn, 0, Qt::AlignHCenter);
        }
    } else if (category == FileCategory::Video || category == FileCategory::Audio) {
        auto* previewBtn = new MediaPreviewButton(category, QPixmap(), extUpper, card);
        previewBtn->setToolTip(category == FileCategory::Video ? "Nhấn để mở phát video" : "Nhấn để phát âm thanh");
        connect(previewBtn, &QPushButton::clicked, this, [this, filePath, fileName, isMine]() {
            QString openTarget = filePath;
            if (!isMine) {
                openTarget = ensureFileAutoDownloaded(filePath, fileName);
            }
            if (QFileInfo::exists(openTarget)) {
                QDesktopServices::openUrl(QUrl::fromLocalFile(openTarget));
            }
        });
        cardLayout->addWidget(previewBtn, 0, Qt::AlignHCenter);
    }

    // 2. Hang thong tin file: Icon loai file + Ten/Dung luong/Kieu/Trang thai + 2 nut thao tac
    QHBoxLayout* infoRow = new QHBoxLayout();
    infoRow->setContentsMargins(0, 0, 0, 0);
    infoRow->setSpacing(10);

    auto* typeIcon = new FileTypeIconWidget(category, extUpper, card);
    infoRow->addWidget(typeIcon, 0, Qt::AlignVCenter);

    QVBoxLayout* textCol = new QVBoxLayout();
    textCol->setContentsMargins(0, 0, 0, 0);
    textCol->setSpacing(4);

    QFont nameFont("Segoe UI");
    nameFont.setPixelSize(13);
    nameFont.setBold(true);
    const QFontMetrics fm(nameFont);
    const QString elidedName = fm.elidedText(fileName, Qt::ElideMiddle, 200);

    QLabel* nameLabel = new QLabel(elidedName, card);
    nameLabel->setObjectName("fileCardName");
    nameLabel->setTextFormat(Qt::PlainText);
    nameLabel->setToolTip(fileName);

    const bool alreadyDownloaded = isMine || (m_downloadedFiles.find(filePath) != m_downloadedFiles.end());
    auto buildMetaText = [actualSize, extUpper, isMine](bool downloaded) {
        const QString statusText = isMine
            ? "Đã gửi"
            : (downloaded ? "Đã tải về máy" : "Chưa tải");
        return QString("%1  •  %2  •  %3").arg(formatFileSize(actualSize), extUpper, statusText);
    };

    QLabel* metaLabel = new QLabel(buildMetaText(alreadyDownloaded), card);
    metaLabel->setObjectName("fileCardMeta");
    metaLabel->setTextFormat(Qt::PlainText);

    textCol->addWidget(nameLabel);
    textCol->addWidget(metaLabel);
    infoRow->addLayout(textCol, 1);

    QHBoxLayout* btnCol = new QHBoxLayout();
    btnCol->setContentsMargins(0, 0, 0, 0);
    btnCol->setSpacing(6);

    auto* folderBtn = new ActionIconButton(
        ActionIconButton::Kind::Folder,
        "Mở thư mục chứa file (tự động tải nếu chưa tải)",
        card);
    auto* downloadBtn = new ActionIconButton(
        ActionIconButton::Kind::Download,
        "Tải xuống tệp tin",
        card);

    btnCol->addWidget(folderBtn, 0, Qt::AlignBottom);
    btnCol->addWidget(downloadBtn, 0, Qt::AlignBottom);
    infoRow->addLayout(btnCol, 0);

    cardLayout->addLayout(infoRow);

    // 3. Dong thoi gian o goc duoi ben trai
    QLabel* timeLabel = new QLabel(timeStr, card);
    timeLabel->setObjectName("fileCardTime");
    timeLabel->setTextFormat(Qt::PlainText);
    cardLayout->addWidget(timeLabel, 0, Qt::AlignLeft);

    // Su kien nut Mo thu muc: neu chua tai thi tu dong tai vao downloads/ roi mo Explorer
    QPointer<QLabel> metaPtr(metaLabel);
    connect(folderBtn, &QPushButton::clicked, this, [this, filePath, fileName, isMine, metaPtr, buildMetaText]() {
        if (!isMine && m_downloadedFiles.find(filePath) == m_downloadedFiles.end()) {
            const QString savedPath = ensureFileAutoDownloaded(filePath, fileName);
            if (metaPtr) {
                metaPtr->setText(buildMetaText(true));
            }
            showNotification(QString("Đã tự động tải %1 và mở thư mục!").arg(fileName), false);
            revealFileInFolder(savedPath);
            return;
        }
        QString targetPath = filePath;
        auto it = m_downloadedFiles.find(filePath);
        if (it != m_downloadedFiles.end() && QFileInfo::exists(it->second)) {
            targetPath = it->second;
        }
        revealFileInFolder(targetPath);
    });

    // Su kien nut Tai xuong: luu tep ve vi tri nguoi dung chon (mac dinh thu muc Downloads/downloads)
    connect(downloadBtn, &QPushButton::clicked, this, [this, filePath, fileName, metaPtr, buildMetaText]() {
        if (!QFileInfo::exists(filePath)) {
            QMessageBox::warning(this, "Không tìm thấy tệp",
                QString("Tệp %1 không còn tồn tại tại đường dẫn cũ.").arg(fileName));
            return;
        }
        QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (defaultDir.isEmpty()) {
            defaultDir = m_downloadDirPath;
        }
        const QString destPath = QFileDialog::getSaveFileName(
            this,
            "Tải xuống tệp tin",
            QDir(defaultDir).filePath(fileName),
            "All Files (*.*)"
        );
        if (destPath.isEmpty()) {
            return;
        }
        const QString srcCanon = QFileInfo(filePath).canonicalFilePath();
        const QString dstCanon = QFileInfo(destPath).canonicalFilePath();
        if (srcCanon.isEmpty() || srcCanon != dstCanon) {
            if (QFileInfo::exists(destPath)) {
                QFile::remove(destPath);
            }
            if (!QFile::copy(filePath, destPath)) {
                QMessageBox::warning(this, "Lỗi tải xuống",
                    QString("Không thể lưu tệp tới:\n%1").arg(destPath));
                return;
            }
        }
        m_downloadedFiles[filePath] = destPath;
        if (metaPtr) {
            metaPtr->setText(buildMetaText(true));
        }
        showNotification(QString("Đã tải xuống %1 thành công!").arg(fileName), false);
    });

    if (isMine) {
        rowLayout->addStretch(1);
        rowLayout->addWidget(card);
    } else {
        rowLayout->addWidget(card);
        rowLayout->addStretch(1);
    }

    m_messagesLayout->insertWidget(m_messagesLayout->count() - 1, rowWidget);
    ++m_renderedMsgCount;
}

void MainWindow::appendSystemNotice(const QString& text, bool isError) {
    QLabel* notice = new QLabel(text, m_scrollContent);
    notice->setObjectName("systemMessageLabel");
    notice->setTextFormat(Qt::PlainText);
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
    m_sessionId.fetch_add(1);
    m_myName = name;

    m_UdpDiscovery.stop();
    m_chatManager.closeAllConnections();
    m_tcpServer.stop();
    joinAllConnectTasks();
    m_manualPeers.clear();
    m_receivingPeers.clear();
    m_downloadedFiles.clear();
    m_activeFileTransfers = 0;

    if (!m_tcpServer.start(port)) {
        m_myTcpPort = 0;
        if (m_myProfileLabel) m_myProfileLabel->setText(name);
        if (m_myEndpointLabel) m_myEndpointLabel->setText("Lỗi mở cổng TCP");
        QMessageBox::critical(this, "Lỗi TCP Server",
            QString("Không thể mở cổng TCP từ %1. Vui lòng bấm Ngắt kết nối và chọn cổng khác!").arg(port));
        return;
    }

    m_myTcpPort = m_tcpServer.getPort();

    const std::string utf8Name = m_myName.toUtf8().toStdString();
    m_chatManager.setMyInfo(utf8Name, m_myTcpPort);

    const std::string statusStr = (m_statusCombo && m_statusCombo->currentIndex() == 1) ? "away" : "online";
    m_UdpDiscovery.start(utf8Name, m_myTcpPort, statusStr);

    const QString localIp = QString::fromStdString(m_UdpDiscovery.getCachedLocalLanIp());
    setWindowTitle(QString("HCMUS P2P LAN Chat & File Sharing - %1 (%2:%3)").arg(name).arg(localIp).arg(m_myTcpPort));
    if (m_myProfileLabel) m_myProfileLabel->setText(name);
    if (m_myEndpointLabel) m_myEndpointLabel->setText(localIp + ":" + QString::number(m_myTcpPort));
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
    showNotification(QString("Đang kết nối TCP tới %1:%2...").arg(ip).arg(port), false);

    const std::uint64_t epoch = m_sessionId.load();
    const std::string ipStd = ip.toStdString();
    QPointer<MainWindow> self(this);

    launchConnectTask([this, self, epoch, ip, ipStd, port]() {
        auto conn = m_chatManager.getOrCreateConnection(ipStd, port);
        const std::string resolvedName = conn ? conn->getPeerName() : "";
        const bool connected = (conn != nullptr);

        QMetaObject::invokeMethod(self, [self, epoch, ip, port, resolvedName, connected]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            if (!connected) {
                QMessageBox::warning(
                    w,
                    "Không thể kết nối",
                    QString("Không thể kết nối TCP tới %1:%2.\n\n"
                            "Nếu 2 máy đang dùng Wi-Fi trường học (chặn kết nối giữa các máy), hãy thử dùng Điểm phát sóng di động (Hotspot) điện thoại và kiểm tra Windows Firewall.")
                        .arg(ip)
                        .arg(port)
                );
                return;
            }

            const QString key = ip + ":" + QString::number(port);
            w->m_manualPeers.insert(key);
            const QString peerName = QString::fromUtf8(resolvedName.c_str());
            const QString displayName = (peerName.isEmpty() || peerName == "Unknown") ? ip : peerName;
            const int unread = w->m_chatManager.getUnreadCount(key.toUtf8().toStdString());
            w->addOrUpdatePeer(displayName, ip, port, "online", unread);
        }, Qt::QueuedConnection);
    });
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
    nameLabel->setTextFormat(Qt::PlainText);
    nameLabel->setFixedHeight(18);

    QLabel* endpointLabel = new QLabel(endpointWithStatus, itemWidget);
    endpointLabel->setObjectName("peerEndpointLabel");
    endpointLabel->setTextFormat(Qt::PlainText);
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
        m_renderedMsgCount = 0;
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

    const QString targetKey = m_currentPeerKey;
    const QString targetName = m_currentPeerName;
    const std::string targetKeyUtf8 = targetKey.toUtf8().toStdString();

    if (m_chatManager.isPeerConnected(targetKeyUtf8)) {
        if (!m_chatManager.sendMessage(text.toUtf8().toStdString())) {
            if (m_connectedBadge) m_connectedBadge->setText("Lỗi kết nối");
            appendSystemNotice("Không thể gửi tin nhắn tới " + targetName + " (lỗi kết nối TCP).", true);
            return;
        }
        if (m_connectedBadge) m_connectedBadge->setText("Đã kết nối");
        const QString now = QDateTime::currentDateTime().toString("hh:mm");
        appendChatMessage(m_myName, text, now, true);
        m_messageInput->clear();
        m_messageInput->setFocus();
        return;
    }

    // Neu ket noi TCP chua mo hoac vua ngat, ket noi lai tren luong nen de tranh do UI 3 giay
    const int colonIdx = targetKey.lastIndexOf(':');
    if (colonIdx <= 0 || colonIdx + 1 >= targetKey.size()) {
        appendSystemNotice("Địa chỉ kết nối không hợp lệ.", true);
        return;
    }

    const std::string targetIp = targetKey.left(colonIdx).toStdString();
    const int targetPort = targetKey.mid(colonIdx + 1).toInt();
    const std::uint64_t epoch = m_sessionId.load();
    if (m_connectedBadge) m_connectedBadge->setText("Đang kết nối...");
    m_messageInput->clear();
    m_messageInput->setFocus();

    QPointer<MainWindow> self(this);
    launchConnectTask([this, self, epoch, targetIp, targetPort, targetKey, targetName, text]() {
        const bool connected = (m_chatManager.getOrCreateConnection(targetIp, targetPort) != nullptr);
        QMetaObject::invokeMethod(self, [self, epoch, targetKey, targetName, text, connected]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            if (!connected) {
                if (w->m_currentPeerKey == targetKey) {
                    if (w->m_connectedBadge) w->m_connectedBadge->setText("Lỗi kết nối");
                    w->appendSystemNotice("Không thể gửi tin nhắn tới " + targetName + " (lỗi kết nối TCP).", true);
                }
                return;
            }
            if (w->m_currentPeerKey != targetKey) {
                return;
            }
            if (!w->m_chatManager.sendMessage(text.toUtf8().toStdString())) {
                if (w->m_connectedBadge) w->m_connectedBadge->setText("Lỗi kết nối");
                w->appendSystemNotice("Không thể gửi tin nhắn tới " + targetName + " (lỗi kết nối TCP).", true);
                return;
            }
            if (w->m_connectedBadge) w->m_connectedBadge->setText("Đã kết nối");
            const QString now = QDateTime::currentDateTime().toString("hh:mm");
            w->appendChatMessage(w->m_myName, text, now, true);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::startFileTransferUi(const QString& filePath, const QString& fileName, qint64 fileSize, const QString& targetKey) {
    ++m_activeFileTransfers;
    if (m_hideProgressTimer) {
        m_hideProgressTimer->stop();
    }
    m_sendFileBtn->setEnabled(false);
    setFileProgress(0, QString("Đang gửi %1 (%2)...").arg(fileName, formatFileSize(fileSize)));

    const std::uint64_t epoch = m_sessionId.load();
    QPointer<MainWindow> self(this);
    m_chatManager.sendFile(
        filePath.toUtf8().toStdString(),
        [self, epoch, fileName](int percent) {
            QMetaObject::invokeMethod(self, [self, epoch, fileName, percent]() {
                MainWindow* w = self.data();
                if (!w || w->m_sessionId.load() != epoch) return;
                if (w->m_hideProgressTimer) w->m_hideProgressTimer->stop();
                w->setFileProgress(percent, QString("Đang gửi %1 (%2%)...").arg(fileName).arg(percent));
            }, Qt::QueuedConnection);
        },
        [self, epoch, filePath, fileName, fileSize, targetKey](bool success, const std::string& err) {
            QMetaObject::invokeMethod(self, [self, epoch, filePath, fileName, fileSize, targetKey, success, err]() {
                MainWindow* w = self.data();
                if (!w || w->m_sessionId.load() != epoch) return;
                w->m_sendFileBtn->setEnabled(!w->m_currentPeerKey.isEmpty());

                if (success) {
                    w->setFileProgress(100, QString("Đã gửi %1 thành công!").arg(fileName));
                    if (w->m_currentPeerKey == targetKey) {
                        const auto hist = w->m_chatManager.getHistory(targetKey.toUtf8().toStdString());
                        if (hist.size() > w->m_renderedMsgCount) {
                            const QString now = QDateTime::currentDateTime().toString("hh:mm");
                            w->renderFileBubble(w->m_myName, fileName, filePath, fileSize, now, true);
                            w->scrollToBottom();
                        }
                    }
                    w->finishOneFileTransferUi(2000);
                } else {
                    w->finishOneFileTransferUi(0);
                    QMessageBox::warning(w, "Lỗi gửi file",
                        QString("Không thể gửi %1: %2")
                            .arg(fileName)
                            .arg(QString::fromUtf8(err.c_str())));
                }
            }, Qt::QueuedConnection);
        }
    );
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
    const std::string targetKeyUtf8 = targetKey.toUtf8().toStdString();

    if (m_chatManager.isPeerConnected(targetKeyUtf8)) {
        startFileTransferUi(filePath, fileName, fileSize, targetKey);
        return;
    }

    const int colonIdx = targetKey.lastIndexOf(':');
    if (colonIdx <= 0 || colonIdx + 1 >= targetKey.size()) {
        QMessageBox::warning(this, "Lỗi gửi file", "Địa chỉ người nhận không hợp lệ.");
        return;
    }

    const std::string targetIp = targetKey.left(colonIdx).toStdString();
    const int targetPort = targetKey.mid(colonIdx + 1).toInt();
    const std::uint64_t epoch = m_sessionId.load();
    m_sendFileBtn->setEnabled(false);
    if (m_connectedBadge) m_connectedBadge->setText("Đang kết nối...");

    QPointer<MainWindow> self(this);
    launchConnectTask([this, self, epoch, targetIp, targetPort, filePath, fileName, fileSize, targetKey]() {
        const bool connected = (m_chatManager.getOrCreateConnection(targetIp, targetPort) != nullptr);
        QMetaObject::invokeMethod(self, [self, epoch, filePath, fileName, fileSize, targetKey, connected]() {
            MainWindow* w = self.data();
            if (!w || w->m_sessionId.load() != epoch) return;
            if (!connected) {
                w->m_sendFileBtn->setEnabled(!w->m_currentPeerKey.isEmpty());
                if (w->m_currentPeerKey == targetKey && w->m_connectedBadge) {
                    w->m_connectedBadge->setText("Lỗi kết nối");
                }
                QMessageBox::warning(w, "Lỗi gửi file",
                    QString("Không thể gửi %1: Không thể kết nối TCP tới người nhận").arg(fileName));
                return;
            }
            if (w->m_currentPeerKey != targetKey) {
                w->m_sendFileBtn->setEnabled(!w->m_currentPeerKey.isEmpty());
                return;
            }
            if (w->m_connectedBadge) w->m_connectedBadge->setText("Đã kết nối");
            w->startFileTransferUi(filePath, fileName, fileSize, targetKey);
        }, Qt::QueuedConnection);
    });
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
    m_renderedMsgCount = 0;

    appendSystemNotice(QString("Đã chọn trò chuyện với %1.").arg(m_currentPeerName), false);

    const auto history = m_chatManager.getHistory(peerKeyUtf8);
    for (const auto& msg : history) {
        if (msg.isFile) {
            renderFileBubble(
                QString::fromUtf8(msg.sender.c_str()),
                QString::fromUtf8(msg.fileName.c_str()),
                QString::fromUtf8(msg.filePath.c_str()),
                static_cast<qint64>(msg.fileSize),
                formatTimePoint(msg.timestamp),
                msg.isMine
            );
        } else {
            renderMessageBubble(
                QString::fromUtf8(msg.sender.c_str()),
                QString::fromUtf8(msg.text.c_str()),
                formatTimePoint(msg.timestamp),
                msg.isMine
            );
        }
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
            const std::uint64_t epoch = m_sessionId.load();
            QPointer<MainWindow> self(this);

            launchConnectTask([this, self, epoch, targetIp, targetPort, targetKey, targetName]() {
                const bool ok = (m_chatManager.getOrCreateConnection(targetIp, targetPort) != nullptr);
                QMetaObject::invokeMethod(self, [self, epoch, targetKey, targetName, ok]() {
                    MainWindow* w = self.data();
                    if (!w || w->m_sessionId.load() != epoch || w->m_currentPeerKey != targetKey) return;
                    if (ok) {
                        if (w->m_connectedBadge) w->m_connectedBadge->setText("Đã kết nối");
                    } else {
                        if (w->m_connectedBadge) w->m_connectedBadge->setText("Lỗi kết nối");
                        w->appendSystemNotice(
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
    m_renderedMsgCount = 0;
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
            #notifyBanner { background-color: #233644; color: #63B3ED; border: 1px solid #2B6CB0; border-radius: 10px; font-size: 12px; font-weight: 600; padding: 0 12px; }
            #themeBtn { background-color: #383A40; color: #DBDEE1; border: none; border-radius: 17px; font-size: 14px; }
            #attachBtn { background-color: #383A40; color: #DBDEE1; border: none; border-radius: 19px; font-size: 20px; font-weight: 600; }
            #messageInput { background-color: #383A40; border: 1.5px solid transparent; border-radius: 21px; padding: 0 16px; color: #FFFFFF; }
            #messageInput:focus { border: 1.5px solid #5865F2; }
            #sendBtn { background-color: #5865F2; color: #FFFFFF; border: none; border-radius: 20px; font-size: 15px; }
            #myBubble { background-color: #5865F2; color: #FFFFFF; border-radius: 18px; padding: 9px 16px; font-size: 14px; }
            #peerBubble { background-color: #383A40; color: #DBDEE1; border-radius: 18px; padding: 9px 16px; font-size: 14px; }
            #myFileCard { background-color: #1F334A; border: 1px solid #2E4868; border-radius: 14px; }
            #peerFileCard { background-color: #2B2D31; border: 1px solid #3F4147; border-radius: 14px; }
            #fileCardName { font-size: 13px; font-weight: 700; color: #FFFFFF; background: transparent; }
            #fileCardMeta { font-size: 11.5px; color: #A0B3C6; background: transparent; }
            #fileCardTime { font-size: 11px; color: #949BA4; background: transparent; }
            #systemMessageLabel { color: #949BA4; font-size: 12px; font-weight: 600; padding: 6px 0; }
        )");
    } else {
        m_themeBtn->setText("🌙");
        applyStyleSheet();
    }
}

void MainWindow::onDisconnectClicked() {
    m_sessionId.fetch_add(1);
    if (m_hideProgressTimer) {
        m_hideProgressTimer->stop();
    }
    m_UdpDiscovery.stop();
    m_chatManager.clearAllData();
    m_tcpServer.stop();
    joinAllConnectTasks();
    m_manualPeers.clear();
    m_receivingPeers.clear();
    m_downloadedFiles.clear();
    m_activeFileTransfers = 0;
    m_renderedMsgCount = 0;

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
