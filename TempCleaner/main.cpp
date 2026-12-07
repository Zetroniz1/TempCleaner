#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <string>
#include <vector>
#include <cwchar>

#pragma comment(lib, "user32.lib")
#pragma comment(linker, \
    "/MANIFESTUAC:\"level='requireAdministrator' uiAccess='false'\"")

struct VolumeSnapshot {
    std::wstring root;
    ULONGLONG freeBefore;
};

std::wstring ExpandPath(const wchar_t* text)
{
    DWORD size = ExpandEnvironmentStringsW(text, nullptr, 0);
    if (!size)
        return {};

    std::wstring result(size, L'\0');
    DWORD written = ExpandEnvironmentStringsW(
        text, result.data(), size
    );

    if (!written || written > size)
        return {};

    result.resize(written - 1);
    return result;
}

// Удаляет содержимое, сохраняя саму папку.
// Символические ссылки и точки повторной обработки не обходит.
void ClearDirectory(const std::wstring& directory)
{
    DWORD attributes = GetFileAttributesW(directory.c_str());

    if (attributes == INVALID_FILE_ATTRIBUTES ||
        !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
    {
        return;
    }

    WIN32_FIND_DATAW entry{};
    HANDLE search = FindFirstFileW(
        (directory + L"\\*").c_str(), &entry
    );

    if (search == INVALID_HANDLE_VALUE)
        return;

    do {
        if (wcscmp(entry.cFileName, L".") == 0 ||
            wcscmp(entry.cFileName, L"..") == 0)
        {
            continue;
        }

        if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            continue;

        const std::wstring path =
            directory + L"\\" + entry.cFileName;

        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ClearDirectory(path);
            RemoveDirectoryW(path.c_str());
        }
        else {
            DeleteFileW(path.c_str());
        }

        // Ошибки удаления намеренно игнорируются:
        // занятые, защищённые и недоступные объекты остаются.
    } while (FindNextFileW(search, &entry));

    FindClose(search);
}

std::vector<VolumeSnapshot> TakeSnapshots(
    const std::vector<std::wstring>& paths)
{
    std::vector<VolumeSnapshot> snapshots;

    for (const auto& path : paths) {
        if (path.empty())
            continue;

        wchar_t root[MAX_PATH]{};

        if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH))
            continue;

        bool alreadyAdded = false;

        for (const auto& snapshot : snapshots) {
            if (_wcsicmp(snapshot.root.c_str(), root) == 0) {
                alreadyAdded = true;
                break;
            }
        }

        if (alreadyAdded)
            continue;

        ULARGE_INTEGER freeBytes{};

        if (GetDiskFreeSpaceExW(
            root, nullptr, nullptr, &freeBytes))
        {
            snapshots.push_back({ root, freeBytes.QuadPart });
        }
    }

    return snapshots;
}

std::wstring RunWSReset()
{
    wchar_t systemDirectory[MAX_PATH]{};
    UINT length = GetSystemDirectoryW(systemDirectory, MAX_PATH);

    if (!length || length >= MAX_PATH)
        return L"";

    const std::wstring executable =
        std::wstring(systemDirectory) + L"\\echo.exe";

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION process{};

    if (!CreateProcessW(
        executable.c_str(),
        nullptr,
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process))
    {
        return L"";
    }

    CloseHandle(process.hThread);

    // Не ждём бесконечно и не завершаем утилиту принудительно.
    DWORD waitResult = WaitForSingleObject(
        process.hProcess, 120000
    );

    std::wstring result;

    if (waitResult == WAIT_OBJECT_0) {
        DWORD exitCode = 0;

        if (GetExitCodeProcess(process.hProcess, &exitCode) &&
            exitCode == 0)
        {
            result = L"";
        }
        else {
            result = L"";
        }
    }
    else if (waitResult == WAIT_TIMEOUT) {
        result =
            L""
            L"";
    }
    else {
        result = L"";
    }

    CloseHandle(process.hProcess);
    return result;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    const std::vector<std::wstring> paths = {
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\Temp"),
        ExpandPath(L"%SystemDrive%\\Windows\\Temp"),
        ExpandPath(L"%SystemDrive%\\Windows\\Prefetch"),
        ExpandPath(L"%SystemDrive%\\Windows\\SoftwareDistribution\\Download"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\AMD\\DxCache"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\AMD\\DxcCache"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\AMD\\OglCache"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\CrashDumps"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\D3DSCache"),
        ExpandPath(L"%USERPROFILE%\\AppData\\Local\\Steam\\htmlcache")
    };

    const auto snapshots = TakeSnapshots(paths);

    for (const auto& path : paths) {
        if (!path.empty())
            ClearDirectory(path);
    }

    const std::wstring resetStatus = RunWSReset();

    long double difference = 0;
    unsigned measuredVolumes = 0;

    for (const auto& snapshot : snapshots) {
        ULARGE_INTEGER freeAfter{};

        if (GetDiskFreeSpaceExW(
            snapshot.root.c_str(),
            nullptr,
            nullptr,
            &freeAfter))
        {
            difference +=
                static_cast<long double>(freeAfter.QuadPart) -
                static_cast<long double>(snapshot.freeBefore);

            ++measuredVolumes;
        }
    }

    std::wstring message;

    if (measuredVolumes != 0) {
        // Отрицательная разница возможна из-за фоновой записи.
        if (difference < 0)
            difference = 0;

        const double megabytes =
            static_cast<double>(difference / (1024.0L * 1024.0L));

        wchar_t text[256]{};
        swprintf_s(
            text,
            L"Освобождено: %.2f МБ.\r\n",
            megabytes
        );

        message = text;
    }
    else {
        message =
            L"Не удалось измерить изменение свободного места."
            L"\r\n\r\n";
    }

    message +=
        L"\r\n\r\n";
    message += resetStatus;

    MessageBoxW(
        nullptr,
        message.c_str(),
        L"",
        MB_OK | MB_ICONINFORMATION
    );

    return 0;
}