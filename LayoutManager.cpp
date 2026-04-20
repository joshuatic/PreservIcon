#include "LayoutManager.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QScreen>
#include <QSettings>
#include <QStringList>

#include <cstdlib>
#include <limits>
#include <utility>

namespace {

QVector<MonitorSnapshot> CaptureCurrentMonitors()
{
    QVector<MonitorSnapshot> monitors;
    const auto screens = QGuiApplication::screens();
    monitors.reserve(screens.size());

    for (QScreen* screen : screens) {
        monitors.push_back(MonitorSnapshot{ screen->name(), screen->geometry() });
    }

    return monitors;
}

QString BuildMonitorSignature(const QVector<MonitorSnapshot>& monitors)
{
    QStringList entries;
    entries.reserve(monitors.size());

    for (const MonitorSnapshot& monitor : monitors) {
        entries.push_back(QString("%1@%2,%3,%4,%5")
                              .arg(monitor.name)
                              .arg(monitor.geometry.x())
                              .arg(monitor.geometry.y())
                              .arg(monitor.geometry.width())
                              .arg(monitor.geometry.height()));
    }

    return entries.join("|");
}

int FindScreenIndexForPoint(const QVector<MonitorSnapshot>& monitors, int x, int y)
{
    for (int i = 0; i < monitors.size(); ++i) {
        if (monitors[i].geometry.contains(x, y)) {
            return i;
        }
    }

    return monitors.isEmpty() ? -1 : 0;
}

QPoint RelativePointForMonitor(const QRect& geometry, int x, int y)
{
    return QPoint(x - geometry.x(), y - geometry.y());
}

int ScoreMonitorMatch(const MonitorSnapshot& saved, const MonitorSnapshot& current)
{
    int score = 0;
    if (saved.name == current.name) {
        score += 1000;
    }

    if (saved.geometry.size() == current.geometry.size()) {
        score += 250;
    }

    score -= std::abs(saved.geometry.x() - current.geometry.x());
    score -= std::abs(saved.geometry.y() - current.geometry.y());
    score -= std::abs(saved.geometry.width() - current.geometry.width());
    score -= std::abs(saved.geometry.height() - current.geometry.height());
    return score;
}

int FindBestMonitorMatch(const QVector<MonitorSnapshot>& savedMonitors,
                         const QVector<MonitorSnapshot>& currentMonitors,
                         int savedIndex)
{
    if (currentMonitors.isEmpty()) {
        return -1;
    }

    if (savedIndex >= 0 && savedIndex < currentMonitors.size() &&
        savedIndex < savedMonitors.size() &&
        savedMonitors[savedIndex].name == currentMonitors[savedIndex].name) {
        return savedIndex;
    }

    if (savedIndex < 0 || savedIndex >= savedMonitors.size()) {
        return 0;
    }

    int bestIndex = 0;
    int bestScore = std::numeric_limits<int>::min();
    for (int i = 0; i < currentMonitors.size(); ++i) {
        const int score = ScoreMonitorMatch(savedMonitors[savedIndex], currentMonitors[i]);
        if (score > bestScore) {
            bestScore = score;
            bestIndex = i;
        }
    }

    return bestIndex;
}

LayoutDocument LoadLegacyLayout(QSettings& settings)
{
    LayoutDocument layout;
    layout.meta.created = settings.value("Meta/created").toString();
    layout.meta.iconCount = settings.value("Meta/count").toInt();
    layout.meta.resolution = settings.value("Meta/resolution").toString();
    layout.meta.monitorSignature = settings.value("Meta/monitorSignature").toString();

    settings.beginGroup("Layout");
    const QStringList keys = settings.allKeys();
    for (const QString& key : keys) {
        const QString value = settings.value(key).toString();
        const QStringList parts = value.split(",");
        if (parts.size() < 2) {
            continue;
        }

        QString clean = key;
        const int suffixIndex = clean.lastIndexOf('_');
        if (suffixIndex != -1) {
            clean = clean.left(suffixIndex);
        }

        Icon icon;
        icon.name = clean.toStdWString();
        icon.path = L"";
        icon.x = parts[0].toInt();
        icon.y = parts[1].toInt();
        icon.screen = (parts.size() >= 3) ? parts[2].toInt() : 0;
        layout.icons.push_back(icon);
    }
    settings.endGroup();

    return layout;
}

void AdjustLayoutToCurrentMonitors(LayoutDocument& layout)
{
    const QVector<MonitorSnapshot> currentMonitors = CaptureCurrentMonitors();
    const QVector<MonitorSnapshot>& savedMonitors = layout.meta.monitors;

    // A saved layout stores icon coordinates relative to the monitor it was captured on.
    // When the monitor arrangement changes, map each saved monitor to the closest current
    // monitor and translate the icon coordinates back into the current desktop space.
    layout.monitorLayoutChanged =
        !layout.meta.monitorSignature.isEmpty() &&
        layout.meta.monitorSignature != BuildMonitorSignature(currentMonitors);

    for (Icon& icon : layout.icons) {
        const int currentMonitorIndex = FindBestMonitorMatch(savedMonitors, currentMonitors, icon.screen);
        if (currentMonitorIndex < 0 || currentMonitorIndex >= currentMonitors.size()) {
            continue;
        }

        const QRect geometry = currentMonitors[currentMonitorIndex].geometry;
        icon.x += geometry.x();
        icon.y += geometry.y();
        icon.screen = currentMonitorIndex;
    }
}

} // namespace

LayoutDocument CaptureLayoutDocument(const std::vector<Icon>& icons)
{
    LayoutDocument layout;
    layout.icons = icons;
    layout.meta.created = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    layout.meta.iconCount = static_cast<int>(icons.size());
    layout.meta.resolution = BuildCurrentResolutionString();
    layout.meta.monitors = CaptureCurrentMonitors();
    layout.meta.monitorSignature = BuildMonitorSignature(layout.meta.monitors);

    for (Icon& icon : layout.icons) {
        const int screenIndex = FindScreenIndexForPoint(layout.meta.monitors, icon.x, icon.y);
        if (screenIndex >= 0 && screenIndex < layout.meta.monitors.size()) {
            const QPoint relative = RelativePointForMonitor(layout.meta.monitors[screenIndex].geometry,
                                                            icon.x,
                                                            icon.y);
            icon.x = relative.x();
            icon.y = relative.y();
            icon.screen = screenIndex;
        }
    }

    return layout;
}

void SaveLayout(const LayoutDocument& layout, const QString& path)
{
    QSettings settings(path, QSettings::IniFormat);
    settings.clear();

    settings.beginGroup("Meta");
    settings.setValue("formatVersion", 2);
    settings.setValue("created", layout.meta.created);
    settings.setValue("count", layout.meta.iconCount);
    settings.setValue("resolution", layout.meta.resolution);
    settings.setValue("monitorSignature", layout.meta.monitorSignature);
    settings.setValue("favorite", layout.meta.favorite);
    settings.endGroup();

    settings.beginWriteArray("Monitors");
    for (int i = 0; i < layout.meta.monitors.size(); ++i) {
        settings.setArrayIndex(i);
        settings.setValue("name", layout.meta.monitors[i].name);
        settings.setValue("x", layout.meta.monitors[i].geometry.x());
        settings.setValue("y", layout.meta.monitors[i].geometry.y());
        settings.setValue("width", layout.meta.monitors[i].geometry.width());
        settings.setValue("height", layout.meta.monitors[i].geometry.height());
    }
    settings.endArray();

    settings.beginWriteArray("Icons");
    for (int i = 0; i < static_cast<int>(layout.icons.size()); ++i) {
        settings.setArrayIndex(i);
        settings.setValue("name", QString::fromStdWString(layout.icons[i].name));
        settings.setValue("path", QString::fromStdWString(layout.icons[i].path));
        settings.setValue("x", layout.icons[i].x);
        settings.setValue("y", layout.icons[i].y);
        settings.setValue("screen", layout.icons[i].screen);
    }
    settings.endArray();
    settings.sync();
}

LayoutDocument LoadLayout(const QString& path)
{
    QSettings settings(path, QSettings::IniFormat);

    LayoutDocument layout;
    layout.meta.created = settings.value("Meta/created").toString();
    layout.meta.iconCount = settings.value("Meta/count").toInt();
    layout.meta.resolution = settings.value("Meta/resolution").toString();
    layout.meta.monitorSignature = settings.value("Meta/monitorSignature").toString();
    layout.meta.favorite = settings.value("Meta/favorite", false).toBool();

    const int monitorCount = settings.beginReadArray("Monitors");
    for (int i = 0; i < monitorCount; ++i) {
        settings.setArrayIndex(i);
        MonitorSnapshot monitor;
        monitor.name = settings.value("name").toString();
        monitor.geometry = QRect(settings.value("x").toInt(),
                                 settings.value("y").toInt(),
                                 settings.value("width").toInt(),
                                 settings.value("height").toInt());
        layout.meta.monitors.push_back(monitor);
    }
    settings.endArray();

    const int iconCount = settings.beginReadArray("Icons");
    if (iconCount > 0) {
        layout.icons.reserve(iconCount);
        for (int i = 0; i < iconCount; ++i) {
            settings.setArrayIndex(i);
            Icon icon;
            icon.name = settings.value("name").toString().toStdWString();
            icon.path = settings.value("path").toString().toStdWString();
            icon.x = settings.value("x").toInt();
            icon.y = settings.value("y").toInt();
            icon.screen = settings.value("screen").toInt();
            layout.icons.push_back(icon);
        }
        settings.endArray();
    } else {
        // Preserve backward compatibility with the original INI shape so older saved
        // layouts continue to restore after upgrading the app.
        settings.endArray();
        LayoutDocument legacyLayout = LoadLegacyLayout(settings);
        if (!layout.meta.created.isEmpty()) {
            legacyLayout.meta.created = layout.meta.created;
        }
        if (!layout.meta.resolution.isEmpty()) {
            legacyLayout.meta.resolution = layout.meta.resolution;
        }
        if (!layout.meta.monitorSignature.isEmpty()) {
            legacyLayout.meta.monitorSignature = layout.meta.monitorSignature;
        }
        legacyLayout.meta.favorite = layout.meta.favorite;
        layout = std::move(legacyLayout);
    }

    if (layout.meta.monitors.isEmpty()) {
        layout.meta.monitors = CaptureCurrentMonitors();
        layout.meta.monitorSignature = BuildMonitorSignature(layout.meta.monitors);
    }

    AdjustLayoutToCurrentMonitors(layout);
    layout.meta.iconCount = static_cast<int>(layout.icons.size());
    return layout;
}

QString BuildCurrentMonitorSignature()
{
    return BuildMonitorSignature(CaptureCurrentMonitors());
}

QString BuildCurrentResolutionString()
{
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!primaryScreen) {
        return "unknown";
    }

    const QSize size = primaryScreen->size();
    return QString("%1x%2").arg(size.width()).arg(size.height());
}

LayoutDocument LoadDesktopOK(const QString& path)
{
    LayoutDocument layout;
    layout.meta.created = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    layout.meta.resolution = BuildCurrentResolutionString();
    layout.meta.monitors = CaptureCurrentMonitors();
    layout.meta.monitorSignature = BuildMonitorSignature(layout.meta.monitors);

    QSettings settings(path, QSettings::IniFormat);
    const QStringList groups = settings.childGroups();
    if (groups.isEmpty()) {
        return layout;
    }

    settings.beginGroup(groups[0]);
    const QStringList keys = settings.allKeys();
    for (const QString& key : keys) {
        const QStringList parts = settings.value(key).toString().split(",");
        if (parts.size() != 2) {
            continue;
        }

        Icon icon;
        icon.name = key.toStdWString();
        icon.path = L"";
        icon.x = parts[0].toInt();
        icon.y = parts[1].toInt();
        icon.screen = 0;
        layout.icons.push_back(icon);
    }
    settings.endGroup();

    layout.meta.iconCount = static_cast<int>(layout.icons.size());
    return layout;
}
