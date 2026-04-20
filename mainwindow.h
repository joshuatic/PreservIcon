#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QSystemTrayIcon>

class QAction;
class QCheckBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class QSpinBox;
class QTimer;
class QCloseEvent;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QListWidget *list = nullptr;
    QLabel *status = nullptr;
    QPushButton *saveBtn = nullptr;
    QPushButton *restoreBtn = nullptr;
    QPushButton *settingsBtn = nullptr;
    QSystemTrayIcon *trayIcon_ = nullptr;
    QMenu *trayMenu_ = nullptr;
    QTimer *autosaveTimer = nullptr;
    QTimer *screenChangeDebounce = nullptr;
    QAction *autosaveAction = nullptr;
    QAction *autoRestoreAction = nullptr;
    QAction *minimizeToTrayAction_ = nullptr;
    QAction *smartToastAction_ = nullptr;
    bool suppressItemRename_ = false;
    bool busy_ = false;
    bool trayCloseHintShown_ = false;
    QString lastRestoredLayoutPath_;

    void restoreSelectedLayout();
    void restoreLayoutFile(const QString& name, const QString& path, bool interactive);
    void saveLayoutAs(const QString& name, bool autosave = false);
    void loadLayoutsIntoList();
    void renameSelectedLayout();
    void moveSelectedLayoutToTrash();
    void restoreLayoutFromTrash();
    void openSettingsDialog();
    void updateAutosaveState();
    void scheduleResolutionAutoRestore();
    void maybeAutoRestoreForCurrentSetup();
    void handleItemRename(QListWidgetItem *item);
    int autosaveMinutesValue() const;
    void setupTrayIcon();
    void showSmartToast(const QString& title,
                        const QString& message,
                        QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information);
    bool startupEnabled() const;
    bool applyStartupRegistration(bool enabled);
    bool minimizeToTrayEnabled() const;
    bool smartToastEnabled() const;
};

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

#endif // MAINWINDOW_H
