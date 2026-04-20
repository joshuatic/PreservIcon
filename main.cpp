#include "mainwindow.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QSystemTrayIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    app.setWindowIcon(QIcon(":/app/icon.ico"));

    const QStringList iconCandidates = {
        QDir::current().absoluteFilePath("icon.ico"),
        QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("icon.ico"),
        QFileInfo(QCoreApplication::applicationDirPath()).dir().absoluteFilePath("icon.ico")
    };

    for (const QString& candidate : iconCandidates) {
        if (QFile::exists(candidate)) {
            app.setWindowIcon(QIcon(candidate));
            break;
        }
    }

    MainWindow w;
    const bool startupLaunch = QCoreApplication::arguments().contains("--startup");
    if (!startupLaunch || !QSystemTrayIcon::isSystemTrayAvailable()) {
        w.show();
    }

    return app.exec();
}
