#pragma once

#include <windows.h>

#include <string>
#include <vector>

struct Icon {
    std::wstring name;
    std::wstring path;
    int x = 0;
    int y = 0;
    int screen = 0;
};

struct DesktopViewSettings {
    bool autoArrange = false;
    bool alignToGrid = false;
};

struct RestoreReport {
    int requestedCount = 0;
    int desktopCount = 0;
    int matchedByPath = 0;
    int matchedByName = 0;
    int movedCount = 0;
    int unchangedCount = 0;
    bool autoArrangeEnabled = false;
    bool alignToGridEnabled = false;
    std::vector<std::wstring> missingIcons;
};

std::vector<Icon> GetDesktopIcons();
DesktopViewSettings GetDesktopViewSettings();
RestoreReport SetDesktopIcons(const std::vector<Icon>& icons,
                              int passCount = 4,
                              int delayMs = 50);
