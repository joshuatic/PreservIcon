#pragma once

#include "DesktopIcons.h"

#include <QRect>
#include <QString>
#include <QVector>

struct MonitorSnapshot {
    QString name;
    QRect geometry;
};

struct LayoutMetadata {
    QString created;
    int iconCount = 0;
    QString resolution;
    QString monitorSignature;
    QVector<MonitorSnapshot> monitors;
    bool favorite = false;
};

struct LayoutDocument {
    std::vector<Icon> icons;
    LayoutMetadata meta;
    bool monitorLayoutChanged = false;
};

LayoutDocument CaptureLayoutDocument(const std::vector<Icon>& icons);
void SaveLayout(const LayoutDocument& layout, const QString& path);
LayoutDocument LoadLayout(const QString& path);

QString BuildCurrentMonitorSignature();
QString BuildCurrentResolutionString();

// Optional: import DesktopOK-style INI
LayoutDocument LoadDesktopOK(const QString& path);
