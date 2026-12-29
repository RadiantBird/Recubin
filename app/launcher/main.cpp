#include "../include/windows26.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>
#include <shellapi.h>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static constexpr wchar_t ENGINE_EXE[] = L"RecubinEngine.exe";
static constexpr wchar_t FLAG_FILE[] = L"launcher_initialized.flag";

static void reportError(const std::wstring& operation, DWORD error, const fs::path& path = {}) {
    std::wstring message = operation + L" failed (error " + std::to_wstring(error) + L").";
    if (!path.empty()) {
        message += L"\n" + path.wstring();
    }
    OutputDebugStringW((message + L"\n").c_str());
    MessageBoxW(nullptr, message.c_str(), L"Recubin Launcher", MB_OK | MB_ICONERROR);
}

static fs::path resolveLauncherDirectory() {
    std::vector<wchar_t> buffer(32768, L'\0');
    SetLastError(ERROR_SUCCESS);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) {
        reportError(L"GetModuleFileNameW", GetLastError());
        return {};
    }
    if (length >= buffer.size()) {
        reportError(L"GetModuleFileNameW (truncated path)", ERROR_INSUFFICIENT_BUFFER);
        return {};
    }
    return fs::path(std::wstring(buffer.data(), length)).parent_path();
}

// Create a desktop shortcut (.lnk) pointing to RecubinEngine.exe.
static bool createDesktopShortcut(const fs::path& enginePath) {
    const HRESULT initialization = CoInitialize(nullptr);
    if (FAILED(initialization)) {
        reportError(L"CoInitialize", static_cast<DWORD>(initialization));
        return false;
    }

    PWSTR desktopPath = nullptr;
    HRESULT result = SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktopPath);
    if (FAILED(result)) {
        reportError(L"SHGetKnownFolderPath", static_cast<DWORD>(result));
        CoUninitialize();
        return false;
    }

    const fs::path linkPath = fs::path(desktopPath) / (enginePath.stem().wstring() + L".lnk");
    CoTaskMemFree(desktopPath);

    IShellLinkW* link = nullptr;
    result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IShellLinkW, reinterpret_cast<void**>(&link));
    if (FAILED(result)) {
        reportError(L"CoCreateInstance", static_cast<DWORD>(result));
        CoUninitialize();
        return false;
    }

    result = link->SetPath(enginePath.c_str());
    if (FAILED(result)) {
        reportError(L"IShellLinkW::SetPath", static_cast<DWORD>(result), enginePath);
        link->Release();
        CoUninitialize();
        return false;
    }
    result = link->SetWorkingDirectory(enginePath.parent_path().c_str());
    if (FAILED(result)) {
        reportError(L"IShellLinkW::SetWorkingDirectory", static_cast<DWORD>(result), enginePath);
        link->Release();
        CoUninitialize();
        return false;
    }

    IPersistFile* file = nullptr;
    result = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file));
    if (FAILED(result)) {
        reportError(L"QueryInterface(IPersistFile)", static_cast<DWORD>(result));
        link->Release();
        CoUninitialize();
        return false;
    }
    result = file->Save(linkPath.c_str(), TRUE);
    if (FAILED(result)) {
        reportError(L"IPersistFile::Save", static_cast<DWORD>(result), linkPath);
    }
    file->Release();
    link->Release();
    CoUninitialize();
    return SUCCEEDED(result);
}

static bool writeLaunchFlag(const fs::path& flagPath) {
    const HANDLE file = CreateFileW(flagPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS) {
            reportError(L"CreateFileW", error, flagPath);
            return false;
        }
        return true;
    }
    if (!CloseHandle(file)) {
        reportError(L"CloseHandle", GetLastError(), flagPath);
        return false;
    }
    return true;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    const fs::path launcherDirectory = resolveLauncherDirectory();
    if (launcherDirectory.empty()) {
        return 1;
    }

    const fs::path flagPath = launcherDirectory / FLAG_FILE;
    bool initializationSucceeded = true;
    const DWORD attributes = GetFileAttributesW(flagPath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) {
            const int answer = MessageBoxW(nullptr,
                L"デスクトップにショートカットを作成しますか？",
                L"Recubin Launcher", MB_YESNO | MB_ICONQUESTION);
            if (answer == IDYES) {
                if (createDesktopShortcut(launcherDirectory / ENGINE_EXE)) {
                    initializationSucceeded = writeLaunchFlag(flagPath);
                } else {
                    initializationSucceeded = false;
                }
            } else if (answer == IDNO) {
                initializationSucceeded = writeLaunchFlag(flagPath);
            } else {
                reportError(L"MessageBoxW", GetLastError());
                initializationSucceeded = false;
            }
        } else {
            reportError(L"GetFileAttributesW", error, flagPath);
            initializationSucceeded = false;
        }
    } else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        reportError(L"Launch flag is a directory", ERROR_DIRECTORY, flagPath);
        initializationSucceeded = false;
    }

    const fs::path enginePath = launcherDirectory / ENGINE_EXE;
    const std::wstring workingDirectory = launcherDirectory.wstring();
    SHELLEXECUTEINFOW executeInfo = {};
    executeInfo.cbSize = sizeof(executeInfo);
    executeInfo.lpVerb = L"open";
    executeInfo.lpFile = enginePath.c_str();
    executeInfo.lpDirectory = workingDirectory.c_str();
    executeInfo.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&executeInfo)) {
        reportError(L"ShellExecuteExW", GetLastError(), enginePath);
        return 1;
    }
    return initializationSucceeded ? 0 : 1;
}
