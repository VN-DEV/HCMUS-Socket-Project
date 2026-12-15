#include <QApplication>
#include <winsock2.h>
#include <ws2tcpip.h>
#include "ui/MainWindow.h"
#include "ui/SetupDialog.h"

/*
 * ============================================================================
 * FILE: src/main.cpp
 * NGUOI PHU TRACH: Nguyen Manh Tri
 * 
 * MO TA:
 * Diem khoi dau (Entry Point) cua toan bo ung dung:
 * 1. Khoi dong Windows Sockets 2 (WSAStartup) truoc khi su dung socket.
 * 2. Khoi dong vong lap su kien Qt (QApplication).
 * 3. Hien thi cua so MainWindow.
 * 4. Don dep Winsock (WSACleanup) khi dong chuong trinh.
 * ============================================================================
 */

int main(int argc, char *argv[]) {
    // 1. Khoi dong Winsock tren Windows
    WSADATA wsaData;
    int wsaRes = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (wsaRes != 0) {
        return 1;
    }

    int result = 0;
    {
        // 2. Khoi dong ung dung do hoa Qt (dat trong scope rieng de ~MainWindow dong socket truoc WSACleanup)
        QApplication app(argc, argv);
        app.setApplicationName("HCMUS LAN Chat");

        SetupDialog setupDlg;
        if (setupDlg.exec() != QDialog::Accepted) {
            WSACleanup();
            return 0;
        }

        QString myName = setupDlg.getUserName();
        int myTcpPort = setupDlg.getTcpPort();

        // 3. Hien thi cua so giao dien chinh
        MainWindow window;
        window.setMyProfile(myName, "127.0.0.1", myTcpPort);
        window.show();

        result = app.exec();
    }

    // 4. Giai phong tai nguyen mang Winsock sau khi toan bo socket va luong mang da dung han
    WSACleanup();

    return result;
}

