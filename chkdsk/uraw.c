/*
 * uraw.c: lets chkdsk.exe check the filesystems of all drivers.
 *
 * chkdsk doesn't ask a driver for the name of its filesystem. It only knows
 * those from Microsoft, calls all others RAW and loads uraw.dll from the
 * system directory. Windows has no such file. This one finds out which
 * filesystem is on the volume and calls ChkdskEx in the library of its driver,
 * see volchk.h. It never writes to a volume itself, and calls nothing unless
 * exactly one library fits.
 *
 * Btrfs has no such library. Its driver WinBtrfs checks the volume itself, see
 * btrfs.h.
 *
 * The x86 version is only for a 32-bit Windows. It must not be installed for
 * the 32-bit chkdsk of a 64-bit one, which can't load the libraries of the
 * drivers. Without it that chkdsk says that it is not available.
 */

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../sdk/volchk.h"
#include "driver.h"
#include "btrfs.h"

/* not with the message object of chkdsk, its functions are not documented */
static void Print(PCWSTR Format, ...)
{
    HANDLE  Handle = GetStdHandle(STD_OUTPUT_HANDLE);
    WCHAR   Text[1024];
    char    Bytes[3 * 1024];
    va_list List;
    DWORD   Written;
    int     Length;

    if (Handle == NULL || Handle == INVALID_HANDLE_VALUE) {
        return;
    }
    va_start(List, Format);
    _vsnwprintf(Text, ARRAYSIZE(Text) - 1, Format, List);
    va_end(List);
    Text[ARRAYSIZE(Text) - 1] = 0;

    Length = WideCharToMultiByte(GetConsoleOutputCP(), 0, Text, -1, Bytes,
                                 sizeof(Bytes), NULL, NULL);
    if (Length == 0) {
        /* no console */
        Length = WideCharToMultiByte(CP_OEMCP, 0, Text, -1, Bytes,
                                     sizeof(Bytes), NULL, NULL);
    }
    if (Length > 1) {
        WriteFile(Handle, Bytes, (DWORD)Length - 1, &Written, NULL);
    }
}

/* sets Checker, or prints the reason and returns an error code */
static DWORD Recognize(PCWSTR Name, DRIVER *Checker)
{
    DRIVER      Found[2];
    const char  *Foreign;
    int         Count;
    DWORD       rc;

    rc = FindDriver(Name, L"Library", TRUE, Found, &Count, &Foreign);
    if (rc) {
        Print(L"The volume could not be read (error %lu).\r\n", rc);
        return rc;
    }
    if (Foreign) {
        Print(L"This volume belongs to %hs, nothing was checked.\r\n", Foreign);
        return ERROR_UNRECOGNIZED_VOLUME;
    }
    if (Count == 0) {
        Print(L"No installed driver can check the file system of this volume."
              L"\r\n");
        return ERROR_UNRECOGNIZED_VOLUME;
    }
    if (Count > 1) {
        Print(L"This volume looks like %ls and like %ls, one of them can be "
              L"the rest of an\r\nold file system. Nothing was checked. Use "
              L"the tool of the right driver.\r\n",
              Found[0].Name, Found[1].Name);
        return ERROR_UNRECOGNIZED_VOLUME;
    }
    *Checker = Found[0];
    return ERROR_SUCCESS;
}

/*
 * library
 */

static DWORD LoadChecker(const DRIVER *Checker, HMODULE *Module,
                         VOLCHK_FUNCTION *Function)
{
    WCHAR Letter = Checker->File[0];
    DWORD rc;

    /* only a full path on a drive, so that it is clear which file is loaded */
    if (!((Letter >= L'A' && Letter <= L'Z') ||
          (Letter >= L'a' && Letter <= L'z')) ||
        Checker->File[1] != L':' || Checker->File[2] != L'\\') {
        Print(L"The path of the library for %ls is not valid:\r\n%ls\r\n",
              Checker->Name, Checker->File);
        return ERROR_BAD_PATHNAME;
    }

    *Module = LoadLibraryExW(Checker->File, NULL,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                             LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (*Module == NULL) {
        rc = GetLastError();
        Print(L"The library for %ls could not be loaded (error %lu)%ls:\r\n"
              L"%ls\r\n", Checker->Name, rc, rc == ERROR_BAD_EXE_FORMAT ?
              L", it is for another type of processor" : L"",
              Checker->File);
        return rc ? rc : ERROR_MOD_NOT_FOUND;
    }
    *Function = (VOLCHK_FUNCTION)(void *)GetProcAddress(*Module, "ChkdskEx");
    if (*Function == NULL) {
        Print(L"The library for %ls can't check a volume:\r\n%ls\r\n",
              Checker->Name, Checker->File);
        FreeLibrary(*Module);
        return ERROR_PROC_NOT_FOUND;
    }
    return ERROR_SUCCESS;
}

/*
 * Btrfs
 */

#define MAXIMUM_FILES   100         /* that are shown */

static volatile LONG    Stopped;
static ULONG            LastPercent;
static ULONG            FileCount;

static BOOL WINAPI OnControl(DWORD Type)
{
    /* the driver would go on alone, so stop it and wait */
    if (Type == CTRL_C_EVENT || Type == CTRL_BREAK_EVENT) {
        InterlockedExchange(&Stopped, TRUE);
        return TRUE;
    }
    return FALSE;
}

static BOOL OnBtrfs(ULONG Percent, PCWSTR File)
{
    if (File) {
        if (FileCount++ < MAXIMUM_FILES) {
            Print(L"Damaged file: %ls\r\n", File);
        } else if (FileCount == MAXIMUM_FILES + 1) {
            Print(L"There are more damaged files.\r\n");
        }
    } else if (Percent >= LastPercent + 10) {
        LastPercent = Percent - Percent % 10;
        Print(L"%lu percent completed.\r\n", LastPercent);
    }
    return !Stopped;
}

/* sets ExitStatus only if the volume has been checked */
static DWORD CheckBtrfs(PCWSTR Name, BOOLEAN Fix, PULONG ExitStatus)
{
    BTRFS_RESULT    Result;
    HANDLE          Handle;
    DWORD           rc;

    rc = BtrfsOpen(Name, &Handle);
    if (rc) {
        Print(L"The file system is Btrfs. It can only be checked when the "
              L"driver WinBtrfs is\r\ninstalled and has mounted the volume. "
              L"Nothing was checked.\r\n");
        return rc;
    }
    if (!Fix) {
        CloseHandle(Handle);
        Print(L"The driver WinBtrfs can't check a volume without correcting "
              L"it. Nothing was\r\nchecked. Use the option /F, the volume can "
              L"stay in use.\r\n");
        return ERROR_NOT_SUPPORTED;
    }

    Print(L"The driver WinBtrfs compares all files and the file system with "
          L"their checksums.\r\nErrors are corrected if there is a second "
          L"copy.\r\n");
    Stopped = FALSE;
    LastPercent = FileCount = 0;
    SetConsoleCtrlHandler(OnControl, TRUE);
    rc = BtrfsScrub(Handle, OnBtrfs, &Result);
    SetConsoleCtrlHandler(OnControl, FALSE);
    CloseHandle(Handle);

    if (rc == ERROR_CANCELLED) {
        Print(L"The check was stopped before the end.\r\n");
    } else if (rc == ERROR_WRITE_PROTECT) {
        Print(L"The volume is read-only, WinBtrfs can't check it.\r\n");
    } else if (rc == ERROR_NOT_READY) {
        Print(L"WinBtrfs is already checking or changing this volume. Try "
              L"again later.\r\n");
    } else if (rc) {
        Print(L"WinBtrfs could not check the volume (error %lu).\r\n", rc);
    }
    if (rc) {
        return rc;
    }

    Print(L"%llu MB checked, %lu errors corrected, %lu errors left.\r\n",
          Result.Bytes >> 20, Result.Corrected, Result.Left);
    if (Result.Left) {
        Print(L"There is no good copy of what is left. Restore the damaged "
              L"files from a backup.\r\n");
    }
    *ExitStatus = Result.Left ? VOLCHK_FAILED :
                  Result.Corrected ? VOLCHK_FIXED : VOLCHK_CLEAN;
    return ERROR_SUCCESS;
}

BOOL WINAPI ChkdskEx(PVOLCHK_STRING Volume, PVOID Message, BOOLEAN Fix,
                     PVOLCHK_OPTIONS Options, PULONG ExitStatus)
{
    VOLCHK_FUNCTION Function = NULL;
    DRIVER         Checker;
    HMODULE         Module = NULL;
    ULONG           Status;
    BOOL            Result;
    DWORD           rc;

    if (ExitStatus == NULL) {
        ExitStatus = &Status;
    }
    *ExitStatus = VOLCHK_FAILED;

    if (Volume == NULL || Volume->String == NULL) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    rc = Recognize(Volume->String, &Checker);
    if (rc == ERROR_SUCCESS && Checker.WinBtrfs) {
        rc = CheckBtrfs(Volume->String, Fix, ExitStatus);
        SetLastError(rc);
        return rc == ERROR_SUCCESS;
    }
    if (rc == ERROR_SUCCESS) {
        rc = LoadChecker(&Checker, &Module, &Function);
    }
    if (rc) {
        SetLastError(rc);
        return FALSE;
    }

    /*
     * The same arguments, what is behind them is only partly known. Some
     * libraries return a BOOLEAN, the other bytes are then undefined.
     */
    SetLastError(ERROR_SUCCESS);
    Result = (BYTE)Function(Volume, Message, Fix, Options, ExitStatus) != 0;
    rc = GetLastError();
    FreeLibrary(Module);

    /* chkdsk only looks at the status, a failure must not look like success */
    if (!Result || *ExitStatus > VOLCHK_FAILED) {
        *ExitStatus = VOLCHK_FAILED;
    }
    SetLastError(rc);

    return Result;
}
