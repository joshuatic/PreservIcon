#include "DesktopIcons.h"

#include <exdisp.h>
#include <objbase.h>
#include <servprov.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cwctype>
#include <unordered_map>
#include <utility>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

class ScopedComInit {
public:
    ScopedComInit()
        : hr_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }

    ~ScopedComInit()
    {
        if (SUCCEEDED(hr_)) {
            CoUninitialize();
        }
    }

    HRESULT result() const
    {
        return hr_;
    }

private:
    HRESULT hr_;
};

template <typename T>
class ComPtr {
public:
    ComPtr() = default;

    ~ComPtr()
    {
        reset();
    }

    T** put()
    {
        reset();
        return &ptr_;
    }

    T* get() const
    {
        return ptr_;
    }

    T* operator->() const
    {
        return ptr_;
    }

    operator bool() const
    {
        return ptr_ != nullptr;
    }

private:
    void reset()
    {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T* ptr_ = nullptr;
};

struct DesktopItemRecord {
    PITEMID_CHILD child = nullptr;
    std::wstring name;
    std::wstring path;
    POINT position{};
};

std::wstring NormalizeForLookup(const std::wstring& value)
{
    std::wstring normalized = value;
    std::transform(normalized.begin(),
                   normalized.end(),
                   normalized.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return normalized;
}

bool GetDesktopFolderView(ComPtr<IFolderView>& folderView, ComPtr<IFolderView2>& folderView2)
{
    // Ask Explorer for the live desktop folder view instead of sending raw list-view
    // messages across processes. This gives us stable access to desktop item identity,
    // position queries, and folder flags such as Auto Arrange.
    ComPtr<IShellWindows> shellWindows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows,
                                nullptr,
                                CLSCTX_ALL,
                                IID_PPV_ARGS(shellWindows.put())))) {
        return false;
    }

    VARIANT empty;
    VariantInit(&empty);

    long hwnd = 0;
    ComPtr<IDispatch> dispatch;
    const HRESULT findWindowHr = shellWindows->FindWindowSW(
        &empty,
        &empty,
        SWC_DESKTOP,
        &hwnd,
        SWFO_NEEDDISPATCH,
        dispatch.put());

    VariantClear(&empty);

    if (FAILED(findWindowHr) || !dispatch) {
        return false;
    }

    ComPtr<IServiceProvider> serviceProvider;
    if (FAILED(dispatch->QueryInterface(IID_PPV_ARGS(serviceProvider.put())))) {
        return false;
    }

    ComPtr<IShellBrowser> shellBrowser;
    if (FAILED(serviceProvider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(shellBrowser.put())))) {
        return false;
    }

    ComPtr<IShellView> shellView;
    if (FAILED(shellBrowser->QueryActiveShellView(shellView.put()))) {
        return false;
    }

    if (FAILED(shellView->QueryInterface(IID_PPV_ARGS(folderView.put())))) {
        return false;
    }

    shellView->QueryInterface(IID_PPV_ARGS(folderView2.put()));
    return true;
}

std::wstring GetShellDisplayName(IShellFolder* shellFolder, PCUITEMID_CHILD child, SHGDNF flags)
{
    STRRET strret{};
    if (FAILED(shellFolder->GetDisplayNameOf(child, flags, &strret))) {
        return L"";
    }

    wchar_t buffer[2048];
    if (FAILED(StrRetToBufW(&strret, child, buffer, ARRAYSIZE(buffer)))) {
        return L"";
    }

    return buffer;
}

DesktopViewSettings QueryDesktopViewSettings(IFolderView2* folderView2)
{
    DesktopViewSettings settings;
    if (!folderView2) {
        return settings;
    }

    DWORD flags = 0;
    if (SUCCEEDED(folderView2->GetCurrentFolderFlags(&flags))) {
        settings.autoArrange = (flags & FWF_AUTOARRANGE) != 0;
        settings.alignToGrid = (flags & FWF_SNAPTOGRID) != 0;
    }

    return settings;
}

std::vector<DesktopItemRecord> EnumerateDesktopItems(IFolderView* folderView, IShellFolder* shellFolder)
{
    std::vector<DesktopItemRecord> items;

    int count = 0;
    if (FAILED(folderView->ItemCount(SVGIO_ALLVIEW, &count)) || count <= 0) {
        return items;
    }

    items.reserve(count);
    for (int i = 0; i < count; ++i) {
        DesktopItemRecord record;
        if (FAILED(folderView->Item(i, &record.child)) || record.child == nullptr) {
            continue;
        }

        if (FAILED(folderView->GetItemPosition(record.child, &record.position))) {
            CoTaskMemFree(record.child);
            record.child = nullptr;
            continue;
        }

        record.name = GetShellDisplayName(shellFolder, record.child, SHGDN_NORMAL);
        // SHGDN_FORPARSING gives us a path-like identity that survives duplicate labels
        // much better than display names alone.
        record.path = GetShellDisplayName(shellFolder, record.child, SHGDN_FORPARSING);
        items.push_back(record);
    }

    return items;
}

void FreeDesktopItems(std::vector<DesktopItemRecord>& items)
{
    for (DesktopItemRecord& item : items) {
        if (item.child) {
            CoTaskMemFree(item.child);
            item.child = nullptr;
        }
    }
}

} // namespace

std::vector<Icon> GetDesktopIcons()
{
    std::vector<Icon> icons;

    const ScopedComInit comInit;
    if (FAILED(comInit.result()) && comInit.result() != RPC_E_CHANGED_MODE) {
        return icons;
    }

    ComPtr<IFolderView> folderView;
    ComPtr<IFolderView2> folderView2;
    if (!GetDesktopFolderView(folderView, folderView2)) {
        return icons;
    }

    ComPtr<IShellFolder> shellFolder;
    if (FAILED(folderView->GetFolder(IID_PPV_ARGS(shellFolder.put())))) {
        return icons;
    }

    std::vector<DesktopItemRecord> items = EnumerateDesktopItems(folderView.get(), shellFolder.get());
    icons.reserve(items.size());

    for (const DesktopItemRecord& item : items) {
        Icon icon;
        icon.name = item.name;
        icon.path = item.path;
        icon.x = item.position.x;
        icon.y = item.position.y;
        icons.push_back(icon);
    }

    FreeDesktopItems(items);
    return icons;
}

DesktopViewSettings GetDesktopViewSettings()
{
    const ScopedComInit comInit;
    if (FAILED(comInit.result()) && comInit.result() != RPC_E_CHANGED_MODE) {
        return {};
    }

    ComPtr<IFolderView> folderView;
    ComPtr<IFolderView2> folderView2;
    if (!GetDesktopFolderView(folderView, folderView2)) {
        return {};
    }

    return QueryDesktopViewSettings(folderView2.get());
}

RestoreReport SetDesktopIcons(const std::vector<Icon>& icons, int passCount, int delayMs)
{
    RestoreReport report;
    report.requestedCount = static_cast<int>(icons.size());

    if (icons.empty()) {
        return report;
    }

    const ScopedComInit comInit;
    if (FAILED(comInit.result()) && comInit.result() != RPC_E_CHANGED_MODE) {
        return report;
    }

    ComPtr<IFolderView> folderView;
    ComPtr<IFolderView2> folderView2;
    if (!GetDesktopFolderView(folderView, folderView2)) {
        return report;
    }

    const DesktopViewSettings viewSettings = QueryDesktopViewSettings(folderView2.get());
    report.autoArrangeEnabled = viewSettings.autoArrange;
    report.alignToGridEnabled = viewSettings.alignToGrid;
    if (report.autoArrangeEnabled) {
        return report;
    }

    ComPtr<IShellFolder> shellFolder;
    if (FAILED(folderView->GetFolder(IID_PPV_ARGS(shellFolder.put())))) {
        return report;
    }

    std::vector<DesktopItemRecord> currentItems = EnumerateDesktopItems(folderView.get(), shellFolder.get());
    report.desktopCount = static_cast<int>(currentItems.size());

    std::unordered_map<std::wstring, size_t> currentByPath;
    std::unordered_map<std::wstring, std::vector<size_t>> currentByName;
    currentByPath.reserve(currentItems.size());
    currentByName.reserve(currentItems.size());

    for (size_t i = 0; i < currentItems.size(); ++i) {
        if (!currentItems[i].path.empty()) {
            currentByPath.emplace(NormalizeForLookup(currentItems[i].path), i);
        }
        currentByName[NormalizeForLookup(currentItems[i].name)].push_back(i);
    }

    std::vector<bool> currentItemUsed(currentItems.size(), false);
    std::vector<PCUITEMID_CHILD> itemIds;
    std::vector<POINT> points;
    itemIds.reserve(icons.size());
    points.reserve(icons.size());

    for (const Icon& desired : icons) {
        size_t matchIndex = currentItems.size();
        const std::wstring normalizedPath = NormalizeForLookup(desired.path);
        if (!normalizedPath.empty()) {
            const auto pathIt = currentByPath.find(normalizedPath);
            if (pathIt != currentByPath.end() && !currentItemUsed[pathIt->second]) {
                matchIndex = pathIt->second;
                currentItemUsed[matchIndex] = true;
                ++report.matchedByPath;
            }
        }

        // Fall back to display-name matching when a stored parsing path is unavailable or
        // no longer resolves cleanly, such as renamed shortcuts or imported legacy layouts.
        if (matchIndex == currentItems.size()) {
            const std::wstring normalizedName = NormalizeForLookup(desired.name);
            const auto nameIt = currentByName.find(normalizedName);
            if (nameIt != currentByName.end()) {
                for (size_t candidate : nameIt->second) {
                    if (!currentItemUsed[candidate]) {
                        matchIndex = candidate;
                        currentItemUsed[matchIndex] = true;
                        ++report.matchedByName;
                        break;
                    }
                }
            }
        }

        if (matchIndex == currentItems.size()) {
            report.missingIcons.push_back(desired.name);
            continue;
        }

        const DesktopItemRecord& current = currentItems[matchIndex];
        if (current.position.x == desired.x && current.position.y == desired.y) {
            ++report.unchangedCount;
            continue;
        }

        POINT point{};
        point.x = desired.x;
        point.y = desired.y;

        itemIds.push_back(current.child);
        points.push_back(point);
    }

    report.movedCount = static_cast<int>(itemIds.size());

    if (!itemIds.empty()) {
        const int safePassCount = std::clamp(passCount, 1, 5);
        const int safeDelayMs = std::clamp(delayMs, 30, 80);

        // Explorer can reflow desktop items while a restore is in progress, so apply the
        // same target positions a few times with short delays to improve final stability.
        for (int pass = 0; pass < safePassCount; ++pass) {
            folderView->SelectAndPositionItems(static_cast<UINT>(itemIds.size()),
                                               itemIds.data(),
                                               points.data(),
                                               SVSI_POSITIONITEM);
            if (pass + 1 < safePassCount) {
                Sleep(safeDelayMs);
            }
        }
    }

    FreeDesktopItems(currentItems);
    return report;
}
