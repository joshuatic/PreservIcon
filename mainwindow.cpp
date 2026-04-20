#include "mainwindow.h"

#include "DesktopIcons.h"
#include "LayoutManager.h"

#include <QtConcurrent/QtConcurrent>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace {

QString LayoutRootFolder()
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(path);
    return path;
}

QString TrashFolder()
{
    const QString path = LayoutRootFolder() + "/.trash";
    QDir().mkpath(path);
    return path;
}

QString CleanLayoutName(QString name)
{
    static const QString forbidden = "\\/:*?\"<>|";
    for (QChar ch : forbidden) {
        name.replace(ch, '_');
    }

    return name.trimmed();
}

QString LayoutPathForName(const QString& name)
{
    return LayoutRootFolder() + "/" + CleanLayoutName(name) + ".ini";
}

QString UniqueFilePath(const QString& folder, const QString& baseName)
{
    QString candidate = folder + "/" + baseName + ".ini";
    if (!QFile::exists(candidate)) {
        return candidate;
    }

    int suffix = 2;
    while (true) {
        candidate = folder + "/" + baseName + " (" + QString::number(suffix) + ").ini";
        if (!QFile::exists(candidate)) {
            return candidate;
        }
        ++suffix;
    }
}

std::wstring NormalizeLookup(const std::wstring& value)
{
    std::wstring normalized = value;
    std::transform(normalized.begin(),
                   normalized.end(),
                   normalized.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return normalized;
}

QSettings AppSettings()
{
    return QSettings("PreservIcon", "PreservIcon");
}

bool IsDarkThemePreferred()
{
#ifdef Q_OS_WIN
    QSettings personalizeSettings(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        QSettings::NativeFormat);
    const QVariant appsUseLightTheme = personalizeSettings.value("AppsUseLightTheme");
    if (appsUseLightTheme.isValid()) {
        return appsUseLightTheme.toInt() == 0;
    }
#endif

    return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

QIcon LoadSettingsIcon()
{
    const QDir currentDir = QDir::current();
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QDir appParent = QFileInfo(QCoreApplication::applicationDirPath()).dir();
    const QDir appGrandParent = QFileInfo(appParent.absolutePath()).dir();
    const bool darkMode = IsDarkThemePreferred();

    const QStringList preferredNames = darkMode
        ? QStringList{ "dark_settings.svg", "dark_settings.png", "settings.svg", "settings.png" }
        : QStringList{ "light_settings.svg", "light_settings.png", "settings.svg", "settings.png" };

    QStringList candidates;
    const QList<QDir> roots = { currentDir, appDir, appParent, appGrandParent };
    for (const QDir& root : roots) {
        for (const QString& name : preferredNames) {
            candidates.push_back(root.absoluteFilePath(name));
        }
    }

    for (const QString& candidate : candidates) {
        if (QFile::exists(candidate)) {
            return QIcon(candidate);
        }
    }

    return QIcon();
}

QIcon LoadAppIcon()
{
    const QIcon resourceIcon(":/app/icon.ico");
    if (!resourceIcon.isNull()) {
        return resourceIcon;
    }

    const QDir currentDir = QDir::current();
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QDir appParent = QFileInfo(QCoreApplication::applicationDirPath()).dir();

    const QStringList candidates = {
        currentDir.absoluteFilePath("icon.ico"),
        appDir.absoluteFilePath("icon.ico"),
        appParent.absoluteFilePath("icon.ico")
    };

    for (const QString& candidate : candidates) {
        if (QFile::exists(candidate)) {
            return QIcon(candidate);
        }
    }

    return QIcon();
}

QString BuildLayoutSummary(const LayoutDocument& layout)
{
    QString summary = QString("%1 icons | %2 | %3 monitors")
                          .arg(layout.meta.iconCount)
                          .arg(layout.meta.resolution.isEmpty() ? "Unknown resolution" : layout.meta.resolution)
                          .arg(layout.meta.monitors.size());

    if (layout.monitorLayoutChanged) {
        summary += " | adapted to current monitor setup";
    }

    return summary;
}

struct RestoreValidationResult {
    QString name;
    QString path;
    LayoutDocument layout;
    DesktopViewSettings viewSettings;
    int currentCount = 0;
    QStringList missingIcons;
    QString error;
};

struct RestoreApplyResult {
    QString name;
    QString path;
    LayoutDocument layout;
    RestoreReport report;
    QString error;
};

struct SaveJobResult {
    QString name;
    QString path;
    LayoutDocument layout;
    bool autosave = false;
    QString error;
};

RestoreValidationResult ValidateRestoreRequest(const QString& name, const QString& path)
{
    RestoreValidationResult result;
    result.name = name;
    result.path = path;
    result.layout = LoadLayout(path);

    if (result.layout.icons.empty()) {
        result.error = "The selected layout is empty or unreadable.";
        return result;
    }

    const std::vector<Icon> currentIcons = GetDesktopIcons();
    result.currentCount = static_cast<int>(currentIcons.size());
    result.viewSettings = GetDesktopViewSettings();

    std::unordered_map<std::wstring, int> currentByPath;
    std::unordered_map<std::wstring, int> currentByName;
    currentByPath.reserve(currentIcons.size());
    currentByName.reserve(currentIcons.size());

    for (const Icon& icon : currentIcons) {
        if (!icon.path.empty()) {
            ++currentByPath[NormalizeLookup(icon.path)];
        }
        ++currentByName[NormalizeLookup(icon.name)];
    }

    for (const Icon& icon : result.layout.icons) {
        bool matched = false;

        if (!icon.path.empty()) {
            const auto pathIt = currentByPath.find(NormalizeLookup(icon.path));
            if (pathIt != currentByPath.end() && pathIt->second > 0) {
                --pathIt->second;
                matched = true;
            }
        }

        if (!matched) {
            const auto nameIt = currentByName.find(NormalizeLookup(icon.name));
            if (nameIt != currentByName.end() && nameIt->second > 0) {
                --nameIt->second;
                matched = true;
            }
        }

        // Keep the warning list human-sized even for very incomplete restores.
        if (!matched && result.missingIcons.size() < 10) {
            result.missingIcons.push_back(QString::fromStdWString(icon.name));
        }
    }

    return result;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    QSettings settings = AppSettings();
    lastRestoredLayoutPath_ = settings.value("lastRestoredLayout").toString();

    QWidget *central = new QWidget(this);
    setCentralWidget(central);

    QVBoxLayout *mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(20, 20, 20, 20);
    mainLayout->setSpacing(15);

    QMenuBar *menu = menuBar();
    QMenu *fileMenu = menu->addMenu("File");
    QMenu *layoutMenu = menu->addMenu("Layout");
    QMenu *helpMenu = menu->addMenu("Help");

    QAction *saveAction = fileMenu->addAction("Save Layout");
    QAction *restoreAction = fileMenu->addAction("Restore Layout");
    QAction *openFolderAction = fileMenu->addAction("Open Save Location");
    QAction *openTrashAction = fileMenu->addAction("Open Trash");
    fileMenu->addSeparator();
    QAction *exitAction = fileMenu->addAction("Exit");

    QAction *renameAction = layoutMenu->addAction("Rename Layout");
    renameAction->setShortcut(QKeySequence(Qt::Key_F2));
    QAction *trashAction = layoutMenu->addAction("Move To Trash");
    QAction *restoreTrashAction = layoutMenu->addAction("Restore From Trash");

    autosaveAction = new QAction("Enable Autosave", this);
    autosaveAction->setCheckable(true);
    autosaveAction->setChecked(settings.value("autosave/enabled", true).toBool());

    autoRestoreAction = new QAction("Auto Restore For Matching Setup", this);
    autoRestoreAction->setCheckable(true);
    autoRestoreAction->setChecked(settings.value("restore/auto", true).toBool());

    QAction *aboutAction = helpMenu->addAction("About");

    QHBoxLayout *buttonLayout = new QHBoxLayout();

    saveBtn = new QPushButton("Save");
    restoreBtn = new QPushButton("Restore");
    settingsBtn = new QPushButton();

    const QIcon settingsIcon = LoadSettingsIcon();
    if (!settingsIcon.isNull()) {
        settingsBtn->setIcon(settingsIcon);
        settingsBtn->setIconSize(QSize(20, 20));
    } else {
        settingsBtn->setText("...");
    }

    saveBtn->setMinimumHeight(40);
    restoreBtn->setMinimumHeight(40);
    settingsBtn->setMinimumHeight(40);
    settingsBtn->setMinimumWidth(44);
    settingsBtn->setToolTip("Settings");

    buttonLayout->addWidget(saveBtn);
    buttonLayout->addWidget(restoreBtn);
    buttonLayout->addStretch();
    buttonLayout->addWidget(settingsBtn);

    list = new QListWidget();
    list->setMinimumHeight(150);
    list->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);

    QFrame *statusFrame = new QFrame();
    statusFrame->setFrameShape(QFrame::NoFrame);
    statusFrame->setStyleSheet("background-color: palette(window);");
    QHBoxLayout *statusLayout = new QHBoxLayout(statusFrame);
    statusLayout->setContentsMargins(0, 6, 0, 0);

    status = new QLabel("Ready");
    status->setAlignment(Qt::AlignCenter);
    status->setWordWrap(true);
    statusLayout->addWidget(status);

    mainLayout->addLayout(buttonLayout);
    mainLayout->addWidget(list);
    mainLayout->addWidget(statusFrame);

    setWindowTitle("PreservIcon");
    setFixedSize(500, 278);
    const QIcon appIcon = LoadAppIcon();
    if (!appIcon.isNull()) {
        setWindowIcon(appIcon);
    }

    autosaveTimer = new QTimer(this);
    autosaveTimer->setSingleShot(false);

    screenChangeDebounce = new QTimer(this);
    screenChangeDebounce->setSingleShot(true);
    screenChangeDebounce->setInterval(1500);

    connect(exitAction, &QAction::triggered, this, &QWidget::close);
    connect(openFolderAction, &QAction::triggered, this, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(LayoutRootFolder()));
    });
    connect(openTrashAction, &QAction::triggered, this, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(TrashFolder()));
    });
    connect(saveAction, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this,
                                                   "Save Layout",
                                                   "Enter layout name:",
                                                   QLineEdit::Normal,
                                                   "",
                                                   &ok);
        if (ok) {
            saveLayoutAs(name, false);
        }
    });
    connect(restoreAction, &QAction::triggered, this, &MainWindow::restoreSelectedLayout);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this,
                                                   "Save Layout",
                                                   "Enter layout name:",
                                                   QLineEdit::Normal,
                                                   "",
                                                   &ok);
        if (ok) {
            saveLayoutAs(name, false);
        }
    });
    connect(restoreBtn, &QPushButton::clicked, this, &MainWindow::restoreSelectedLayout);
    connect(settingsBtn, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    connect(renameAction, &QAction::triggered, this, &MainWindow::renameSelectedLayout);
    connect(trashAction, &QAction::triggered, this, &MainWindow::moveSelectedLayoutToTrash);
    connect(restoreTrashAction, &QAction::triggered, this, &MainWindow::restoreLayoutFromTrash);
    connect(aboutAction, &QAction::triggered, this, [this]() {
        QMessageBox::information(this,
                                 "PreservIcon",
                                 "PreservIcon\nDesktop layout manager\nVersion 1.0.0");
    });

    connect(list, &QListWidget::itemDoubleClicked, this, [this]() {
        restoreSelectedLayout();
    });
    connect(list, &QListWidget::itemChanged, this, &MainWindow::handleItemRename);
    connect(list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current) {
        if (!current) {
            status->setText("Ready");
            return;
        }

        const QString path = LayoutPathForName(current->text());
        if (!QFile::exists(path)) {
            status->setText("Layout file not found.");
            return;
        }

        const LayoutDocument layout = LoadLayout(path);
        status->setText(current->text() + " | " + BuildLayoutSummary(layout));
    });

    connect(autosaveAction, &QAction::toggled, this, &MainWindow::updateAutosaveState);
    connect(autoRestoreAction, &QAction::toggled, this, [this]() {
        QSettings settings = AppSettings();
        settings.setValue("restore/auto", autoRestoreAction->isChecked());
    });
    connect(autosaveTimer, &QTimer::timeout, this, [this]() {
        if (!busy_ && autosaveAction->isChecked()) {
            saveLayoutAs("Autosave", true);
        }
    });
    connect(screenChangeDebounce, &QTimer::timeout, this, &MainWindow::maybeAutoRestoreForCurrentSetup);

    QApplication *app = qobject_cast<QApplication*>(QCoreApplication::instance());
    connect(app, &QGuiApplication::screenAdded, this, [this](QScreen *screen) {
        connect(screen, &QScreen::geometryChanged, this, [this]() {
            scheduleResolutionAutoRestore();
        });
        scheduleResolutionAutoRestore();
    });
    connect(app, &QGuiApplication::screenRemoved, this, [this](QScreen *) {
        scheduleResolutionAutoRestore();
    });
    for (QScreen *screen : QGuiApplication::screens()) {
        connect(screen, &QScreen::geometryChanged, this, [this]() {
            scheduleResolutionAutoRestore();
        });
    }

    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QListWidgetItem *item = list->itemAt(pos);
        if (!item) {
            return;
        }

        QMenu menu(this);
        QAction *restoreItemAction = menu.addAction("Restore");
        QAction *renameItemAction = menu.addAction("Rename");
        QAction *trashItemAction = menu.addAction("Move To Trash");
        QAction *openItemFolderAction = menu.addAction("Open Save Location");

        QAction *chosen = menu.exec(list->viewport()->mapToGlobal(pos));
        if (chosen == restoreItemAction) {
            restoreSelectedLayout();
        } else if (chosen == renameItemAction) {
            renameSelectedLayout();
        } else if (chosen == trashItemAction) {
            moveSelectedLayoutToTrash();
        } else if (chosen == openItemFolderAction) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(LayoutRootFolder()));
        }
    });

    setupTrayIcon();
    loadLayoutsIntoList();
    updateAutosaveState();
    scheduleResolutionAutoRestore();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    QSettings settings = AppSettings();
    settings.setValue("lastRestoredLayout", lastRestoredLayoutPath_);

    if (trayIcon_ && trayIcon_->isVisible() && minimizeToTrayEnabled()) {
        // Closing hides the window but intentionally keeps background features alive
        // until the user exits from the tray menu.
        hide();
        event->ignore();
        if (!trayCloseHintShown_) {
            trayCloseHintShown_ = true;
            showSmartToast("PreservIcon",
                           "Still running in the system tray. Use the tray icon to reopen or quit.",
                           QSystemTrayIcon::Information);
        }
        return;
    }

    if (autosaveAction && autosaveAction->isChecked() && !busy_) {
        const std::vector<Icon> icons = GetDesktopIcons();
        SaveLayout(CaptureLayoutDocument(icons), LayoutPathForName("Shutdown Backup"));
    }

    QMainWindow::closeEvent(event);
}

void MainWindow::loadLayoutsIntoList()
{
    suppressItemRename_ = true;
    list->clear();

    QDir dir(LayoutRootFolder());
    const QStringList files = dir.entryList(QStringList() << "*.ini",
                                            QDir::Files,
                                            QDir::Name | QDir::IgnoreCase);

    for (const QString& file : std::as_const(files)) {
        const QString baseName = QFileInfo(file).completeBaseName();
        QListWidgetItem *item = new QListWidgetItem(baseName);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        item->setData(Qt::UserRole, baseName);

        const LayoutDocument layout = LoadLayout(dir.filePath(file));
        item->setToolTip(BuildLayoutSummary(layout));
        list->addItem(item);
    }

    suppressItemRename_ = false;
}

void MainWindow::restoreSelectedLayout()
{
    QListWidgetItem *item = list->currentItem();
    if (!item) {
        status->setText("No layout selected.");
        return;
    }

    restoreLayoutFile(item->text(), LayoutPathForName(item->text()), true);
}

void MainWindow::restoreLayoutFile(const QString& name, const QString& path, bool interactive)
{
    if (busy_) {
        status->setText("Please wait for the current operation to finish.");
        return;
    }

    if (!QFile::exists(path)) {
        status->setText("Layout not found.");
        return;
    }

    busy_ = true;
    status->setText("Validating: " + name + "...");

    QFutureWatcher<RestoreValidationResult> *validationWatcher =
        new QFutureWatcher<RestoreValidationResult>(this);
    connect(validationWatcher,
            &QFutureWatcher<RestoreValidationResult>::finished,
            validationWatcher,
            &QObject::deleteLater);
    connect(validationWatcher, &QFutureWatcher<RestoreValidationResult>::finished, this,
            [this, validationWatcher, interactive]() {
        const RestoreValidationResult validation = validationWatcher->result();

        if (!validation.error.isEmpty()) {
            busy_ = false;
            status->setText(validation.error);
            return;
        }

        if (validation.viewSettings.autoArrange) {
            busy_ = false;
            status->setText("Auto Arrange is enabled. Disable it in Explorer first.");
            if (interactive) {
                QMessageBox::warning(this,
                                     "Auto Arrange Enabled",
                                     "Windows desktop Auto Arrange is enabled.\n\n"
                                     "Disable Auto Arrange in the desktop View menu before restoring layouts.");
            }
            return;
        }

        if (interactive) {
            QStringList warnings;
            if (validation.viewSettings.alignToGrid) {
                warnings.push_back("Align to grid is enabled. Icons may snap slightly after restore.");
            }
            if (validation.currentCount != validation.layout.meta.iconCount) {
                warnings.push_back(QString("Current desktop has %1 icons, but the layout expects %2.")
                                       .arg(validation.currentCount)
                                       .arg(validation.layout.meta.iconCount));
            }
            if (!validation.missingIcons.isEmpty()) {
                warnings.push_back("Missing icons: " + validation.missingIcons.join(", "));
            }
            if (validation.layout.monitorLayoutChanged) {
                warnings.push_back("Monitor configuration changed since save. Positions will be adapted.");
            }

            if (!warnings.isEmpty()) {
                // Surface restore risks before moving anything so the user can choose
                // whether a partial restore is still worth applying.
                const auto choice = QMessageBox::warning(this,
                                                         "Restore Warnings",
                                                         warnings.join("\n\n") + "\n\nContinue with a partial restore?",
                                                         QMessageBox::Yes | QMessageBox::No,
                                                         QMessageBox::No);
                if (choice != QMessageBox::Yes) {
                    busy_ = false;
                    status->setText("Restore canceled.");
                    return;
                }
            }
        }

        status->setText("Restoring: " + validation.name + "...");

        QFutureWatcher<RestoreApplyResult> *applyWatcher =
            new QFutureWatcher<RestoreApplyResult>(this);
        connect(applyWatcher,
                &QFutureWatcher<RestoreApplyResult>::finished,
                applyWatcher,
                &QObject::deleteLater);
        connect(applyWatcher, &QFutureWatcher<RestoreApplyResult>::finished, this,
                [this, applyWatcher]() {
            const RestoreApplyResult result = applyWatcher->result();
            busy_ = false;

            if (!result.error.isEmpty()) {
                status->setText(result.error);
                return;
            }

            if (result.report.autoArrangeEnabled) {
                status->setText("Restore blocked because Auto Arrange is enabled.");
                return;
            }

            lastRestoredLayoutPath_ = result.path;
            QSettings settings = AppSettings();
            settings.setValue("lastRestoredLayout", lastRestoredLayoutPath_);

            QString message = QString("Restored %1 | moved %2 | unchanged %3")
                                  .arg(result.name)
                                  .arg(result.report.movedCount)
                                  .arg(result.report.unchangedCount);

            if (!result.report.missingIcons.empty()) {
                message += QString(" | missing %1").arg(result.report.missingIcons.size());
            }

            status->setText(message);
            showSmartToast("Layout Restored", message, QSystemTrayIcon::Information);
            loadLayoutsIntoList();
        });

        applyWatcher->setFuture(QtConcurrent::run([validation]() {
            RestoreApplyResult result;
            result.name = validation.name;
            result.path = validation.path;
            result.layout = validation.layout;
            result.report = SetDesktopIcons(validation.layout.icons, 4, 50);
            return result;
        }));
    });

    validationWatcher->setFuture(QtConcurrent::run([name, path]() {
        return ValidateRestoreRequest(name, path);
    }));
}

void MainWindow::saveLayoutAs(const QString& name, bool autosave)
{
    const QString cleanName = CleanLayoutName(name);
    if (cleanName.isEmpty()) {
        status->setText("Layout name cannot be empty.");
        return;
    }

    if (busy_) {
        status->setText("Please wait for the current operation to finish.");
        return;
    }

    busy_ = true;
    status->setText((autosave ? "Autosaving " : "Saving ") + cleanName + "...");

    QFutureWatcher<SaveJobResult> *watcher = new QFutureWatcher<SaveJobResult>(this);
    connect(watcher, &QFutureWatcher<SaveJobResult>::finished, watcher, &QObject::deleteLater);
    connect(watcher, &QFutureWatcher<SaveJobResult>::finished, this, [this, watcher]() {
        const SaveJobResult result = watcher->result();
        busy_ = false;

        if (!result.error.isEmpty()) {
            status->setText(result.error);
            return;
        }

        loadLayoutsIntoList();
        QList<QListWidgetItem*> items = list->findItems(result.name, Qt::MatchExactly);
        if (!items.isEmpty()) {
            list->setCurrentItem(items.first());
        }

        status->setText((result.autosave ? "Autosaved: " : "Saved: ") + result.name);
        if (result.autosave) {
            showSmartToast("Autosaved Layout",
                           result.name + " captured in the background.",
                           QSystemTrayIcon::Information);
        } else {
            showSmartToast("Layout Saved",
                           result.name + " is ready to restore.",
                           QSystemTrayIcon::Information);
        }
    });

    // Capture and persist layouts off the UI thread so Explorer enumeration and disk I/O
    // never freeze the window.
    watcher->setFuture(QtConcurrent::run([cleanName, autosave]() {
        SaveJobResult result;
        result.name = cleanName;
        result.path = LayoutPathForName(cleanName);
        result.autosave = autosave;

        const std::vector<Icon> icons = GetDesktopIcons();
        if (icons.empty()) {
            result.error = "No desktop icons were captured.";
            return result;
        }

        result.layout = CaptureLayoutDocument(icons);
        SaveLayout(result.layout, result.path);
        return result;
    }));
}

void MainWindow::renameSelectedLayout()
{
    QListWidgetItem *item = list->currentItem();
    if (!item) {
        status->setText("No layout selected.");
        return;
    }

    list->editItem(item);
}

void MainWindow::moveSelectedLayoutToTrash()
{
    QListWidgetItem *item = list->currentItem();
    if (!item) {
        status->setText("No layout selected.");
        return;
    }

    const QString oldName = item->data(Qt::UserRole).toString();
    const QString sourcePath = LayoutPathForName(oldName);
    const QString targetPath = UniqueFilePath(TrashFolder(), oldName);

    if (!QFile::rename(sourcePath, targetPath)) {
        status->setText("Could not move layout to trash.");
        return;
    }

    delete list->takeItem(list->row(item));
    status->setText("Moved to trash: " + oldName);
}

void MainWindow::restoreLayoutFromTrash()
{
    QDir dir(TrashFolder());
    const QStringList files = dir.entryList(QStringList() << "*.ini",
                                            QDir::Files,
                                            QDir::Name | QDir::IgnoreCase);
    if (files.isEmpty()) {
        QMessageBox::information(this, "Trash", "Trash is empty.");
        return;
    }

    bool ok = false;
    const QString selection = QInputDialog::getItem(this,
                                                    "Restore From Trash",
                                                    "Choose a layout:",
                                                    files,
                                                    0,
                                                    false,
                                                    &ok);
    if (!ok || selection.isEmpty()) {
        return;
    }

    const QString baseName = QFileInfo(selection).completeBaseName();
    const QString sourcePath = TrashFolder() + "/" + selection;
    const QString targetPath = UniqueFilePath(LayoutRootFolder(), baseName);

    if (!QFile::rename(sourcePath, targetPath)) {
        QMessageBox::warning(this, "Restore Failed", "Could not restore the layout from trash.");
        return;
    }

    loadLayoutsIntoList();
    status->setText("Restored from trash: " + QFileInfo(targetPath).completeBaseName());
}

void MainWindow::openSettingsDialog()
{
    QSettings settings = AppSettings();

    QDialog dialog(this);
    dialog.setWindowTitle("Settings");
    dialog.setModal(true);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QFormLayout *formLayout = new QFormLayout();

    QCheckBox *autosaveCheck = new QCheckBox("Enable autosave");
    autosaveCheck->setChecked(autosaveAction->isChecked());

    QSpinBox *autosaveMinutesSpin = new QSpinBox();
    autosaveMinutesSpin->setRange(1, 120);
    autosaveMinutesSpin->setValue(autosaveMinutesValue());
    autosaveMinutesSpin->setSuffix(" min");

    QCheckBox *autoRestoreCheck = new QCheckBox("Auto restore matching layout on screen change");
    autoRestoreCheck->setChecked(autoRestoreAction->isChecked());

    QCheckBox *startupCheck = new QCheckBox("Launch PreservIcon when I sign in");
    startupCheck->setChecked(startupEnabled());

    QCheckBox *minimizeToTrayCheck = new QCheckBox("Keep running in the system tray when closing");
    minimizeToTrayCheck->setChecked(minimizeToTrayEnabled());

    QCheckBox *smartToastCheck = new QCheckBox("Show smart tray toasts for saves and restores");
    smartToastCheck->setChecked(smartToastEnabled());

    QLabel *info = new QLabel(
        "Changes here control background behavior.\n"
        "Restore reliability still uses validation, multi-pass restore, and monitor adaptation.");
    info->setWordWrap(true);

    formLayout->addRow(autosaveCheck);
    formLayout->addRow("Autosave interval", autosaveMinutesSpin);
    formLayout->addRow(autoRestoreCheck);
    formLayout->addRow(startupCheck);
    formLayout->addRow(minimizeToTrayCheck);
    formLayout->addRow(smartToastCheck);

    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);

    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    layout->addLayout(formLayout);
    layout->addWidget(info);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    settings.setValue("autosave/enabled", autosaveCheck->isChecked());
    settings.setValue("autosave/minutes", autosaveMinutesSpin->value());
    settings.setValue("restore/auto", autoRestoreCheck->isChecked());

    if (!applyStartupRegistration(startupCheck->isChecked())) {
        QMessageBox::warning(this,
                             "Startup Setting",
                             "Could not update the Windows startup registration.");
    }
    settings.setValue("startup/enabled", startupCheck->isChecked());

    settings.setValue("tray/minimizeOnClose", minimizeToTrayCheck->isChecked());
    settings.setValue("tray/smartToast", smartToastCheck->isChecked());

    autosaveAction->setChecked(autosaveCheck->isChecked());
    autoRestoreAction->setChecked(autoRestoreCheck->isChecked());
    if (minimizeToTrayAction_) {
        minimizeToTrayAction_->setChecked(minimizeToTrayCheck->isChecked());
    }
    if (smartToastAction_) {
        smartToastAction_->setChecked(smartToastCheck->isChecked());
    }
    updateAutosaveState();

    status->setText("Settings updated.");
}

void MainWindow::updateAutosaveState()
{
    QSettings settings = AppSettings();
    settings.setValue("autosave/enabled", autosaveAction->isChecked());
    settings.setValue("autosave/minutes", autosaveMinutesValue());

    if (autosaveAction->isChecked()) {
        autosaveTimer->start(autosaveMinutesValue() * 60 * 1000);
    } else {
        autosaveTimer->stop();
    }
}

void MainWindow::scheduleResolutionAutoRestore()
{
    if (autoRestoreAction && autoRestoreAction->isChecked()) {
        screenChangeDebounce->start();
    }
}

void MainWindow::maybeAutoRestoreForCurrentSetup()
{
    if (!autoRestoreAction->isChecked() || busy_) {
        return;
    }

    const QString currentMonitorSignature = BuildCurrentMonitorSignature();
    const QString currentResolution = BuildCurrentResolutionString();

    QDir dir(LayoutRootFolder());
    const QStringList files = dir.entryList(QStringList() << "*.ini", QDir::Files, QDir::Time);

    int bestScore = -1;
    QString bestPath;

    for (const QString& file : std::as_const(files)) {
        const QString path = dir.filePath(file);
        const LayoutDocument layout = LoadLayout(path);

        int score = 0;
        if (path == lastRestoredLayoutPath_) {
            score += 500;
        }
        if (layout.meta.monitorSignature == currentMonitorSignature) {
            score += 1000;
        }
        if (layout.meta.resolution == currentResolution) {
            score += 250;
        }
        if (layout.meta.favorite) {
            score += 50;
        }

        if (score > bestScore) {
            bestScore = score;
            bestPath = path;
        }
    }

    if (bestScore <= 0 || bestPath.isEmpty()) {
        return;
    }

    QList<QListWidgetItem*> items =
        list->findItems(QFileInfo(bestPath).completeBaseName(), Qt::MatchExactly);
    if (!items.isEmpty()) {
        list->setCurrentItem(items.first());
    }

    restoreLayoutFile(QFileInfo(bestPath).completeBaseName(), bestPath, false);
}

void MainWindow::handleItemRename(QListWidgetItem *item)
{
    if (suppressItemRename_ || !item) {
        return;
    }

    const QString oldName = item->data(Qt::UserRole).toString();
    const QString newName = CleanLayoutName(item->text());

    if (oldName.isEmpty()) {
        item->setData(Qt::UserRole, newName);
        return;
    }

    if (newName.isEmpty()) {
        suppressItemRename_ = true;
        item->setText(oldName);
        suppressItemRename_ = false;
        status->setText("Layout name cannot be empty.");
        return;
    }

    if (newName == oldName) {
        suppressItemRename_ = true;
        item->setText(newName);
        suppressItemRename_ = false;
        return;
    }

    const QString oldPath = LayoutPathForName(oldName);
    const QString newPath = LayoutPathForName(newName);
    if (QFile::exists(newPath)) {
        suppressItemRename_ = true;
        item->setText(oldName);
        suppressItemRename_ = false;
        status->setText("A layout with that name already exists.");
        return;
    }

    if (!QFile::rename(oldPath, newPath)) {
        suppressItemRename_ = true;
        item->setText(oldName);
        suppressItemRename_ = false;
        status->setText("Could not rename the layout.");
        return;
    }

    if (lastRestoredLayoutPath_ == oldPath) {
        lastRestoredLayoutPath_ = newPath;
    }

    item->setData(Qt::UserRole, newName);
    suppressItemRename_ = true;
    item->setText(newName);
    suppressItemRename_ = false;
    status->setText("Renamed layout to " + newName);
}

int MainWindow::autosaveMinutesValue() const
{
    QSettings settings = AppSettings();
    return settings.value("autosave/minutes", 5).toInt();
}

bool MainWindow::startupEnabled() const
{
    QSettings settings = AppSettings();
    return settings.value("startup/enabled", false).toBool();
}

bool MainWindow::applyStartupRegistration(bool enabled)
{
#ifdef Q_OS_WIN
    QSettings runKey(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        QSettings::NativeFormat);

    const QString appPath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString command = QString("\"%1\" --startup").arg(appPath);

    if (enabled) {
        runKey.setValue("PreservIcon", command);
    } else {
        runKey.remove("PreservIcon");
    }

    runKey.sync();
    return runKey.status() == QSettings::NoError;
#else
    Q_UNUSED(enabled);
    return false;
#endif
}

bool MainWindow::minimizeToTrayEnabled() const
{
    QSettings settings = AppSettings();
    return settings.value("tray/minimizeOnClose", true).toBool();
}

bool MainWindow::smartToastEnabled() const
{
    QSettings settings = AppSettings();
    return settings.value("tray/smartToast", true).toBool();
}

void MainWindow::showSmartToast(const QString& title,
                                const QString& message,
                                QSystemTrayIcon::MessageIcon icon)
{
    if (!trayIcon_ || !QSystemTrayIcon::isSystemTrayAvailable() || !smartToastEnabled()) {
        return;
    }

    trayIcon_->showMessage(title, message, icon, 3500);
}

void MainWindow::setupTrayIcon()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    // Keep the tray menu focused on high-frequency actions so it works as a quick-control
    // surface rather than a second copy of the full menu bar.
    trayMenu_ = new QMenu(this);

    QAction *showAction = trayMenu_->addAction("Show PreservIcon");
    QAction *saveAction = trayMenu_->addAction("Save Layout");
    QAction *restoreAction = trayMenu_->addAction("Restore Selected");
    trayMenu_->addSeparator();
    minimizeToTrayAction_ = trayMenu_->addAction("Minimize To Tray");
    minimizeToTrayAction_->setCheckable(true);
    minimizeToTrayAction_->setChecked(minimizeToTrayEnabled());
    smartToastAction_ = trayMenu_->addAction("Smart Toasts");
    smartToastAction_->setCheckable(true);
    smartToastAction_->setChecked(smartToastEnabled());
    trayMenu_->addSeparator();
    QAction *quitAction = trayMenu_->addAction("Quit");

    trayIcon_ = new QSystemTrayIcon(this);
    QIcon trayIcon = LoadAppIcon();
    if (trayIcon.isNull()) {
        trayIcon = LoadSettingsIcon();
    }
    if (trayIcon.isNull()) {
        trayIcon = style()->standardIcon(QStyle::SP_ComputerIcon);
    }
    trayIcon_->setIcon(trayIcon);
    trayIcon_->setToolTip("PreservIcon");
    trayIcon_->setContextMenu(trayMenu_);
    trayIcon_->show();

    connect(showAction, &QAction::triggered, this, [this]() {
        showNormal();
        raise();
        activateWindow();
    });
    connect(saveAction, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this,
                                                   "Save Layout",
                                                   "Enter layout name:",
                                                   QLineEdit::Normal,
                                                   "",
                                                   &ok);
        if (ok) {
            saveLayoutAs(name, false);
        }
    });
    connect(restoreAction, &QAction::triggered, this, &MainWindow::restoreSelectedLayout);
    connect(minimizeToTrayAction_, &QAction::toggled, this, [](bool checked) {
        QSettings settings = AppSettings();
        settings.setValue("tray/minimizeOnClose", checked);
    });
    connect(smartToastAction_, &QAction::toggled, this, [](bool checked) {
        QSettings settings = AppSettings();
        settings.setValue("tray/smartToast", checked);
    });
    connect(quitAction, &QAction::triggered, this, [this]() {
        if (trayIcon_) {
            trayIcon_->hide();
        }
        QCoreApplication::quit();
    });
    connect(trayIcon_, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            showNormal();
            raise();
            activateWindow();
        }
    });
}
