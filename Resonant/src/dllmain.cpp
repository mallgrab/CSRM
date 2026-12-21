#include "main.h"
#include <stdlib.h>
#include <string.h>

static HMODULE proxy;

static HMODULE loadXInput()
{
    // A bare filename can resolve back to this DLL.
    wchar_t path[MAX_PATH];
    wchar_t file[] = L"\\xinput1_4.dll";
    uint32_t length = GetSystemDirectoryW(path, _countof(path));

    if (!length || length > _countof(path) - _countof(file))
        return nullptr;

    memcpy(path + length, file, sizeof(file));
    return LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

static INT_PTR WINAPI noController()
{
    return ERROR_DEVICE_NOT_CONNECTED;
}

// Called only on an export's first use, outside our DLL entry point.
extern "C" FARPROC ResolveXInput(uint32_t ordinal)
{
    static HMODULE xinput = loadXInput();

    if (xinput && xinput != proxy)
    {
        FARPROC function = GetProcAddress(xinput, MAKEINTRESOURCEA(ordinal));

        if (function)
            return function;
    }

    return noController;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;

    proxy = instance;

    if (!GetModuleHandleW(L"CONTROLResonant.exe"))
        return TRUE;

    HANDLE worker = CreateThread(nullptr, 0, StartResonant, nullptr, 0, nullptr);

    if (worker)
        CloseHandle(worker);

    return TRUE;
}
