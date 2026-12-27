/*
 * checker.c: stands in for the library of a driver in the tests of uraw.dll.
 * It prints its arguments and returns what the environment variables say.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "../sdk/volchk.h"

static HMODULE Module;

static ULONG Number(const char *Name)
{
    char Value[32];
    return GetEnvironmentVariableA(Name, Value, sizeof(Value)) ?
           strtoul(Value, NULL, 0) : 0;
}

/* not a BOOL, to be able to return anything in the upper bytes */
__declspec(dllexport) ULONG WINAPI ChkdskEx(PVOLCHK_STRING Volume,
    PVOID Message, BOOLEAN Fix, PVOLCHK_OPTIONS Options, PULONG ExitStatus)
{
    WCHAR File[MAX_PATH], Path[MAX_PATH + 16];
    char Text[1024];
    HANDLE Handle;
    DWORD Bytes, rc = 0;

    /* nobody else can have the volume open here */
    if (wcsncmp(Volume->String, L"\\??\\", 4) == 0) {
        _snwprintf(Path, MAX_PATH + 15, L"\\\\.\\%ls", Volume->String + 4);
    } else {
        _snwprintf(Path, MAX_PATH + 15, L"\\\\.\\GLOBALROOT%ls",
                   Volume->String);
    }
    Path[MAX_PATH + 15] = 0;
    Handle = CreateFileW(Path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (Handle == INVALID_HANDLE_VALUE) {
        rc = GetLastError();
    } else {
        CloseHandle(Handle);
    }

    GetModuleFileNameW(Module, File, MAX_PATH);
    _snprintf(Text, sizeof(Text) - 1, "CHECKER %ls fix=%u flags=0x%lX "
              "message=%d status=%lu open=%lu volume=%ls\r\n",
              wcsrchr(File, L'\\') + 1, Fix, Options ? Options->Flags : 0,
              Message != NULL, *ExitStatus, rc, Volume->String);
    Text[sizeof(Text) - 1] = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), Text, (DWORD)strlen(Text),
              &Bytes, NULL);
    SetEnvironmentVariableA("CHECKER_CALLED", Text);

    *ExitStatus = Number("CHECKER_STATUS");
    SetLastError(Number("CHECKER_ERROR"));
    return Number("CHECKER_RESULT");
}

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved)
{
    (void)Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        Module = Instance;
    }
    return TRUE;
}
