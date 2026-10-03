#include "install.h"

#include <windows.h>

#include <objbase.h>
#include <propsys.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "edge.h"
#include "log.h"

namespace {

// Declared locally so the build does not depend on the propsys import library
// or on which SDK headers happen to be installed.
const CLSID kClsidShellLink = {
    0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const IID kIidShellLinkW = {
    0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const IID kIidPersistFile = {
    0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const IID kIidPropertyStore = {
    0x886D8EEB, 0x8CF2, 0x4446, {0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99}};
const PROPERTYKEY kAppUserModelIdKey = {
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};

constexpr wchar_t kStartMenuShortcutName[] = L"Microsoft Edge (chosen monitor).lnk";
constexpr wchar_t kBackupName[] = L"pinned-shortcut-backup.lnk";
constexpr wchar_t kDataFolder[] = L"\\edge-on-monitor";
constexpr wchar_t kFallbackAppUserModelId[] = L"MSEdge";

// Any of these in the pinned shortcut's target means we are looking at our own
// launcher rather than the original Edge shortcut. The old name is kept so an
// upgrade from an earlier install still recognises itself.
const wchar_t* const kLauncherImageNames[] = {
    L"edge-on-monitor.exe",
    L"edgeprimarywindow.exe",
};

struct ShortcutInfo {
    std::wstring target;
    std::wstring arguments;
    std::wstring workingDirectory;
    std::wstring iconPath;
    int iconIndex = 0;
    std::wstring description;
    std::wstring appUserModelId;
};

std::wstring EnvironmentPath(const wchar_t* variable, const wchar_t* suffix) {
    wchar_t base[MAX_PATH] = {};
    if (GetEnvironmentVariableW(variable, base, ARRAYSIZE(base)) == 0) {
        return std::wstring();
    }
    return std::wstring(base) + suffix;
}

std::wstring LeafOf(const std::wstring& filePath);
bool PointsAtLauncher(const std::wstring& target);
bool ReadShortcut(const std::wstring& path, ShortcutInfo* info);

bool AumidIsEdge(const std::wstring& appUserModelId) {
    return appUserModelId.size() >= 6 && _wcsnicmp(appUserModelId.c_str(), L"MSEdge", 6) == 0;
}

bool IsEdgePin(const std::wstring& path, const ShortcutInfo& info) {
    if (_wcsicmp(LeafOf(path).c_str(), L"Microsoft Edge.lnk") == 0) {
        return true;
    }
    if (_wcsicmp(LeafOf(info.target).c_str(), L"msedge.exe") == 0) {
        return true;
    }
    return AumidIsEdge(info.appUserModelId);
}

int EdgePinScore(const std::wstring& path, const ShortcutInfo& info) {
    if (!IsEdgePin(path, info)) {
        return 0;
    }
    int score = 1;
    if (_wcsicmp(LeafOf(path).c_str(), L"Microsoft Edge.lnk") == 0) {
        score += 4;
    }
    if (_wcsicmp(LeafOf(info.target).c_str(), L"msedge.exe") == 0) {
        score += 2;
    }
    // A reinstall has to find the shortcut we already rewrote.
    if (PointsAtLauncher(info.target)) {
        score += 8;
    }
    if (path.find(L"\\TaskBar\\") != std::wstring::npos) {
        score += 1;
    }
    return score;
}

void ConsiderEdgePin(const std::wstring& path, int* bestScore, std::wstring* bestPath) {
    ShortcutInfo info;
    if (!ReadShortcut(path, &info)) {
        return;
    }
    const int score = EdgePinScore(path, info);
    if (score > *bestScore) {
        *bestScore = score;
        *bestPath = path;
    }
}

void ConsiderLinksIn(const std::wstring& directory, int* bestScore, std::wstring* bestPath) {
    WIN32_FIND_DATAW data = {};
    const HANDLE find = FindFirstFileW((directory + L"\\*.lnk").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        ConsiderEdgePin(directory + L"\\" + data.cFileName, bestScore, bestPath);
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

// Windows 11 keeps a taskbar pin in one of two places. An explicit pin is
// TaskBar\Microsoft Edge.lnk. Pinning the running Edge button instead writes
// ImplicitAppShortcuts\<hash>\Microsoft Edge.lnk and leaves TaskBar empty.
// Both are the shortcut the taskbar actually launches.
std::wstring TaskbarPinPath() {
    const std::wstring root = EnvironmentPath(
        L"APPDATA", L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned");
    if (root.empty()) {
        return std::wstring();
    }

    int bestScore = 0;
    std::wstring bestPath;

    ConsiderLinksIn(root + L"\\TaskBar", &bestScore, &bestPath);

    const std::wstring implicit = root + L"\\ImplicitAppShortcuts";
    WIN32_FIND_DATAW data = {};
    const HANDLE find = FindFirstFileW((implicit + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                continue;
            }
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) {
                continue;
            }
            ConsiderLinksIn(implicit + L"\\" + data.cFileName, &bestScore, &bestPath);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }

    return bestPath;
}

std::wstring StartMenuPath() {
    const std::wstring folder =
        EnvironmentPath(L"APPDATA", L"\\Microsoft\\Windows\\Start Menu\\Programs");
    if (folder.empty()) {
        return std::wstring();
    }
    return folder + L"\\" + kStartMenuShortcutName;
}

std::wstring BackupPath() {
    const std::wstring folder = EnvironmentPath(L"LOCALAPPDATA", kDataFolder);
    if (folder.empty()) {
        return std::wstring();
    }
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder + L"\\" + kBackupName;
}

std::wstring OwnExecutablePath() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return std::wstring(path);
}

std::wstring DirectoryOf(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L'\\');
    return (slash == std::wstring::npos) ? std::wstring() : filePath.substr(0, slash);
}

std::wstring LeafOf(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L'\\');
    return (slash == std::wstring::npos) ? filePath : filePath.substr(slash + 1);
}

bool PointsAtLauncher(const std::wstring& target) {
    const std::wstring leaf = LeafOf(target);
    for (const wchar_t* name : kLauncherImageNames) {
        if (_wcsicmp(leaf.c_str(), name) == 0) {
            return true;
        }
    }
    return false;
}

bool ReadShortcut(const std::wstring& path, ShortcutInfo* info) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(kClsidShellLink, nullptr, CLSCTX_INPROC_SERVER, kIidShellLinkW,
                                reinterpret_cast<void**>(&link)))) {
        return false;
    }

    bool loaded = false;
    IPersistFile* persist = nullptr;
    if (SUCCEEDED(link->QueryInterface(kIidPersistFile, reinterpret_cast<void**>(&persist)))) {
        loaded = SUCCEEDED(persist->Load(path.c_str(), STGM_READ));
        persist->Release();
    }

    if (loaded) {
        wchar_t buffer[MAX_PATH * 2] = {};
        if (SUCCEEDED(link->GetPath(buffer, ARRAYSIZE(buffer), nullptr, SLGP_RAWPATH))) {
            info->target = buffer;
        }
        if (SUCCEEDED(link->GetArguments(buffer, ARRAYSIZE(buffer)))) {
            info->arguments = buffer;
        }
        if (SUCCEEDED(link->GetWorkingDirectory(buffer, ARRAYSIZE(buffer)))) {
            info->workingDirectory = buffer;
        }
        if (SUCCEEDED(link->GetIconLocation(buffer, ARRAYSIZE(buffer), &info->iconIndex))) {
            info->iconPath = buffer;
        }
        if (SUCCEEDED(link->GetDescription(buffer, ARRAYSIZE(buffer)))) {
            info->description = buffer;
        }

        IPropertyStore* properties = nullptr;
        if (SUCCEEDED(
                link->QueryInterface(kIidPropertyStore, reinterpret_cast<void**>(&properties)))) {
            PROPVARIANT value = {};
            PropVariantInit(&value);
            if (SUCCEEDED(properties->GetValue(kAppUserModelIdKey, &value)) &&
                value.vt == VT_LPWSTR && value.pwszVal != nullptr) {
                info->appUserModelId = value.pwszVal;
            }
            PropVariantClear(&value);
            properties->Release();
        }
    }

    link->Release();
    return loaded;
}

bool WriteShortcut(const std::wstring& path, const ShortcutInfo& info) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(kClsidShellLink, nullptr, CLSCTX_INPROC_SERVER, kIidShellLinkW,
                                reinterpret_cast<void**>(&link)))) {
        return false;
    }

    link->SetPath(info.target.c_str());
    link->SetArguments(info.arguments.c_str());
    if (!info.workingDirectory.empty()) {
        link->SetWorkingDirectory(info.workingDirectory.c_str());
    }
    if (!info.iconPath.empty()) {
        link->SetIconLocation(info.iconPath.c_str(), info.iconIndex);
    }
    if (!info.description.empty()) {
        link->SetDescription(info.description.c_str());
    }

    // Without a matching AppUserModelID the taskbar would show the launcher and
    // the Edge windows it spawns as two separate buttons.
    if (!info.appUserModelId.empty()) {
        IPropertyStore* properties = nullptr;
        if (SUCCEEDED(
                link->QueryInterface(kIidPropertyStore, reinterpret_cast<void**>(&properties)))) {
            const size_t bytes = (info.appUserModelId.size() + 1) * sizeof(wchar_t);
            PROPVARIANT value = {};
            PropVariantInit(&value);
            value.vt = VT_LPWSTR;
            value.pwszVal = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
            if (value.pwszVal != nullptr) {
                memcpy(value.pwszVal, info.appUserModelId.c_str(), bytes);
                properties->SetValue(kAppUserModelIdKey, value);
                properties->Commit();
            }
            PropVariantClear(&value);
            properties->Release();
        }
    }

    bool saved = false;
    IPersistFile* persist = nullptr;
    if (SUCCEEDED(link->QueryInterface(kIidPersistFile, reinterpret_cast<void**>(&persist)))) {
        saved = SUCCEEDED(persist->Save(path.c_str(), TRUE));
        persist->Release();
    }

    link->Release();
    return saved;
}

// The taskbar remembers the id the pin was created with. Edge's Default
// windows then publish bare "MSEdge", and that mismatch is a second button.
// Keep a profile hash. If an earlier install collapsed one to bare "MSEdge",
// take it back from the backup.
std::wstring AppIdForShortcut(const ShortcutInfo& original) {
    if (!original.appUserModelId.empty() &&
        _wcsicmp(original.appUserModelId.c_str(), kFallbackAppUserModelId) != 0) {
        return original.appUserModelId;
    }

    ShortcutInfo backup;
    const std::wstring backupPath = BackupPath();
    if (!backupPath.empty() && ReadShortcut(backupPath, &backup) && backup.appUserModelId.size() > 7 &&
        _wcsnicmp(backup.appUserModelId.c_str(), L"MSEdge.", 7) == 0) {
        return backup.appUserModelId;
    }
    if (original.appUserModelId.empty()) {
        return kFallbackAppUserModelId;
    }
    return original.appUserModelId;
}

ShortcutInfo BuildLauncherShortcut(const ShortcutInfo& original,
                                   const std::wstring& launcherArguments) {
    const std::wstring self = OwnExecutablePath();

    // Browser switches carried by the shortcut we are replacing, unless that
    // shortcut was already ours, in which case they are re-read as-is.
    std::wstring browserArguments = original.arguments;
    if (PointsAtLauncher(original.target)) {
        // Strip any --monitor= we put there previously so the new one wins.
        const size_t found = browserArguments.find(L"--monitor=");
        if (found != std::wstring::npos) {
            size_t end = browserArguments.find(L' ', found);
            if (end == std::wstring::npos) {
                end = browserArguments.size();
            }
            browserArguments.erase(found, end - found);
        }
    }

    ShortcutInfo shortcut;
    shortcut.target = self;
    shortcut.workingDirectory = DirectoryOf(self);
    shortcut.description = original.description.empty() ? L"Microsoft Edge" : original.description;
    shortcut.appUserModelId = AppIdForShortcut(original);

    shortcut.arguments = launcherArguments;
    if (!browserArguments.empty()) {
        if (!shortcut.arguments.empty()) {
            shortcut.arguments += L" ";
        }
        shortcut.arguments += browserArguments;
    }

    shortcut.iconPath = original.iconPath;
    shortcut.iconIndex = original.iconIndex;
    if (shortcut.iconPath.empty()) {
        shortcut.iconPath = original.target.empty() ? FindEdgeExecutable() : original.target;
        shortcut.iconIndex = 0;
    }
    return shortcut;
}

// ShellExecute of http(s) / .pdf resolves ProgId MSEdgeHTM / MSEdgePDF. An HKCU
// open command overrides the HKLM Edge one, so Spotify, desktop PDFs, etc. hit
// this launcher too.
bool RegisterProgIdHandler(const wchar_t* progId, const std::wstring& command) {
    std::wstring key = L"Software\\Classes\\";
    key += progId;
    key += L"\\shell\\open\\command";
    const LSTATUS status =
        RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, REG_SZ, command.c_str(),
                        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    if (status != ERROR_SUCCESS) {
        LogF(L"RegSetKeyValueW for %s failed (%ld)", progId, status);
        return false;
    }
    LogF(L"registered %s handler: %s", progId, command.c_str());
    return true;
}

bool RegisterUrlHandler(const std::wstring& launcherArguments) {
    std::wstring command = L"\"" + OwnExecutablePath() + L"\"";
    if (!launcherArguments.empty()) {
        command += L" ";
        command += launcherArguments;
    }
    command += L" \"%1\"";

    const bool httpOk = RegisterProgIdHandler(L"MSEdgeHTM", command);
    const bool pdfOk = RegisterProgIdHandler(L"MSEdgePDF", command);
    return httpOk && pdfOk;
}

void UnregisterUrlHandler() {
    static const wchar_t* const kProgIds[] = {L"MSEdgeHTM", L"MSEdgePDF"};
    for (const wchar_t* progId : kProgIds) {
        std::wstring key = L"Software\\Classes\\";
        key += progId;
        const LSTATUS status = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
        if (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND) {
            LogF(L"unregistered %s handler", progId);
            continue;
        }
        LogF(L"RegDeleteTreeW for %s failed (%ld)", progId, status);
    }
}

}  // namespace

std::wstring TaskbarPinAppUserModelId() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool releaseCom = SUCCEEDED(com);

    std::wstring appId;
    const std::wstring path = TaskbarPinPath();
    if (!path.empty()) {
        ShortcutInfo info;
        if (ReadShortcut(path, &info)) {
            appId = info.appUserModelId;
        }
    }

    if (releaseCom) {
        CoUninitialize();
    }
    return appId;
}

bool InstallOverTaskbarPin(const std::wstring& launcherArguments, std::wstring* message) {
    const std::wstring pinPath = TaskbarPinPath();
    if (pinPath.empty() || GetFileAttributesW(pinPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        *message = L"Edge is not pinned to the taskbar. Pin it first, then run --install again.";
        return false;
    }
    LogF(L"taskbar pin: %s", pinPath.c_str());

    ShortcutInfo original;
    if (!ReadShortcut(pinPath, &original)) {
        *message = L"Could not read the pinned Edge shortcut.";
        return false;
    }

    const std::wstring backup = BackupPath();
    if (backup.empty()) {
        *message = L"Could not determine a backup location; nothing was changed.";
        return false;
    }

    // Re-installing must not overwrite the backup with a shortcut that already
    // points at this launcher, or the original Edge shortcut would be lost.
    const bool haveBackup = GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!haveBackup && !PointsAtLauncher(original.target)) {
        if (!CopyFileW(pinPath.c_str(), backup.c_str(), FALSE)) {
            *message = L"Could not back up the pinned shortcut; nothing was changed.";
            return false;
        }
    }

    const ShortcutInfo replacement = BuildLauncherShortcut(original, launcherArguments);
    if (!WriteShortcut(pinPath, replacement)) {
        if (haveBackup) {
            CopyFileW(backup.c_str(), pinPath.c_str(), FALSE);
        }
        *message = L"Could not write the new shortcut.";
        return false;
    }

    if (!RegisterUrlHandler(replacement.arguments)) {
        *message = L"Pinned shortcut updated, but could not register the URL/PDF handlers.\n"
                   L"External links or desktop PDFs may still open on the wrong monitor.";
        LogF(L"installed pin but shell handlers failed, AUMID=%s, args=%s",
             replacement.appUserModelId.c_str(), replacement.arguments.c_str());
        return false;
    }

    LogF(L"installed over taskbar pin, AUMID=%s, args=%s", replacement.appUserModelId.c_str(),
         replacement.arguments.c_str());

    *message = L"Installed.\n\nOriginal shortcut backed up to:\n" + backup +
               L"\n\nhttp(s) links and PDFs now open through this launcher too.\n"
               L"Explorer has to be restarted for the taskbar to pick this up.";
    return true;
}

bool RestoreTaskbarPin(std::wstring* message) {
    UnregisterUrlHandler();

    const std::wstring pinPath = TaskbarPinPath();
    const std::wstring backup = BackupPath();
    if (pinPath.empty() || backup.empty() ||
        GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) {
        *message = L"No backup found, nothing to restore.";
        return false;
    }

    if (!CopyFileW(backup.c_str(), pinPath.c_str(), FALSE)) {
        *message = L"Could not restore the original shortcut.";
        return false;
    }

    *message = L"Original Edge shortcut restored. Restart Explorer to apply.";
    return true;
}

bool InstallStartMenuShortcut(const std::wstring& launcherArguments, std::wstring* message) {
    const std::wstring target = StartMenuPath();
    if (target.empty()) {
        *message = L"Could not locate the Start Menu folder.";
        return false;
    }

    ShortcutInfo original;
    const std::wstring pinPath = TaskbarPinPath();
    if (!pinPath.empty()) {
        ReadShortcut(pinPath, &original);
    }
    if (original.target.empty()) {
        original.target = FindEdgeExecutable();
    }

    ShortcutInfo shortcut = BuildLauncherShortcut(original, launcherArguments);
    shortcut.description = L"Microsoft Edge (opens on a chosen monitor)";
    if (!WriteShortcut(target, shortcut)) {
        *message = L"Could not write the Start Menu shortcut.";
        return false;
    }

    *message = L"Created:\n" + target +
               L"\n\nRight-click it and choose \"Pin to taskbar\", then unpin the original Edge.";
    return true;
}

void RestartExplorer() {
    wchar_t commandLine[] = L"cmd.exe /c taskkill /f /im explorer.exe & start explorer.exe";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process = {};
    if (CreateProcessW(nullptr, commandLine, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       nullptr, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}
