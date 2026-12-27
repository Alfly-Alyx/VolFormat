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
 * The 32-bit chkdsk of a 64-bit Windows can't load the libraries of the
 * drivers. The x86 version of this file only says so there.
 */

#include <windows.h>
#include <winioctl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../sdk/volchk.h"
#include "signature.h"

#define NAME_LENGTH         32
#define SIGNATURES_LENGTH   1024

typedef struct _CHECKER {
    WCHAR   Name[NAME_LENGTH];
    WCHAR   Library[MAX_PATH];
} CHECKER;

typedef struct _VOLUME_READER {
    HANDLE  Handle;
    ULONGLONG Size;                 /* 0 if it is not known */
} VOLUME_READER;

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

/*
 * volume
 */

static DWORD OpenVolume(PCWSTR Name, PHANDLE Handle)
{
    WCHAR   Path[MAX_PATH + 32];
    PCWSTR  Prefix;
    size_t  Length;

    /* \\.\ is the same directory as \??\ */
    if (wcsncmp(Name, L"\\??\\", 4) == 0) {
        Prefix = L"\\\\.\\";
        Name += 4;
    } else if (_wcsnicmp(Name, L"\\Device\\", 8) == 0) {
        Prefix = L"\\\\.\\GLOBALROOT";
    } else {
        return ERROR_BAD_PATHNAME;
    }
    Length = wcslen(Name);
    if (Length == 0 || Length >= MAX_PATH) {
        return ERROR_BAD_PATHNAME;
    }
    lstrcpyW(Path, Prefix);
    lstrcatW(Path, Name);

    /* with a backslash at the end this is the root directory */
    Length = wcslen(Path);
    if (Path[Length - 1] == L'\\') {
        Path[Length - 1] = 0;
    }

    *Handle = CreateFileW(Path, GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                          OPEN_EXISTING, 0, NULL);
    return *Handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
}

static unsigned long ReadBlock(void *Context, unsigned long Position,
                               unsigned char *Buffer)
{
    VOLUME_READER   *Reader = (VOLUME_READER *)Context;
    LARGE_INTEGER   Offset;
    DWORD           Bytes = 0, rc;

    memset(Buffer, 0, SIGNATURE_BLOCK);
    if (Reader->Size && Position >= Reader->Size) {
        return ERROR_SUCCESS;
    }

    Offset.QuadPart = Position;
    if (!SetFilePointerEx(Reader->Handle, Offset, NULL, FILE_BEGIN) ||
        !ReadFile(Reader->Handle, Buffer, SIGNATURE_BLOCK, &Bytes, NULL)) {
        rc = GetLastError();
        return rc == ERROR_HANDLE_EOF ? ERROR_SUCCESS :
               rc ? rc : ERROR_READ_FAULT;
    }
    return ERROR_SUCCESS;
}

/*
 * registry
 */

static BOOL ReadString(HKEY Key, PCWSTR Name, PWSTR Value, DWORD Count,
                       PDWORD Type)
{
    DWORD Size = (Count - 1) * sizeof(WCHAR);

    /* the text in the registry can have no zero at the end */
    memset(Value, 0, Count * sizeof(WCHAR));
    return RegQueryValueExW(Key, Name, NULL, Type, (LPBYTE)Value,
                            &Size) == ERROR_SUCCESS;
}

static BOOL ReadLibrary(HKEY Key, PWSTR Library)
{
    WCHAR Text[MAX_PATH];
    DWORD Type, Length;

    if (!ReadString(Key, L"Library", Text, MAX_PATH, &Type)) {
        return FALSE;
    }
    if (Type == REG_EXPAND_SZ) {
        Length = ExpandEnvironmentStringsW(Text, Library, MAX_PATH);
        return Length > 1 && Length <= MAX_PATH;
    }
    lstrcpynW(Library, Text, MAX_PATH);
    return Type == REG_SZ && Library[0] != 0;
}

/* the first one with a name wins, like for the list of VolFormat */
static BOOL InOtherView(PCWSTR Name)
{
    HKEY List, Key;
    BOOL Found = FALSE;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VOLCHK_KEY, 0,
                      KEY_READ | KEY_WOW64_64KEY, &List) == ERROR_SUCCESS) {
        if (RegOpenKeyExW(List, Name, 0, KEY_READ | KEY_WOW64_64KEY,
                          &Key) == ERROR_SUCCESS) {
            RegCloseKey(Key);
            Found = TRUE;
        }
        RegCloseKey(List);
    }
    return Found;
}

/*
 * Looks for the libraries that fit. Count is their number, it ends with the
 * second one. Two names for the same library are no conflict.
 */
static DWORD FindCheckers(SIGNATURE_VOLUME *Volume, REGSAM View,
                          CHECKER Found[2], int *Count)
{
    CHECKER New;
    WCHAR   Signatures[SIGNATURES_LENGTH];
    HKEY    List, Key;
    DWORD   Index, Length, Type;
    LONG    rc;
    BOOL    Valid;
    int     Match;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VOLCHK_KEY, 0, KEY_READ | View,
                      &List)) {
        return ERROR_SUCCESS;
    }

    for (Index = 0; *Count < 2; Index++) {
        memset(&New, 0, sizeof(New));
        Length = NAME_LENGTH;
        rc = RegEnumKeyExW(List, Index, New.Name, &Length,
                           NULL, NULL, NULL, NULL);
        if (rc == ERROR_MORE_DATA) {
            continue;
        }
        if (rc) {
            break;
        }
        if (View == KEY_WOW64_32KEY && InOtherView(New.Name)) {
            continue;
        }
        if (RegOpenKeyExW(List, New.Name, 0, KEY_READ | View, &Key)) {
            continue;
        }
        Valid = ReadString(Key, L"Signatures", Signatures, SIGNATURES_LENGTH,
                           &Type) && Type == REG_SZ &&
                SignatureValid(Signatures) && ReadLibrary(Key, New.Library);
        RegCloseKey(Key);
        if (!Valid) {
            continue;
        }

        Match = SignatureMatch(Volume, Signatures);
        if (Match < 0) {
            /* a second library could fit, so don't call the first one */
            RegCloseKey(List);
            return Volume->Error;
        }
        if (Match && (*Count == 0 ||
                      lstrcmpiW(Found[0].Library, New.Library) != 0)) {
            Found[(*Count)++] = New;
        }
    }

    RegCloseKey(List);
    return ERROR_SUCCESS;
}

/* sets Checker, or prints the reason and returns an error code */
static DWORD Recognize(PCWSTR Name, CHECKER *Checker)
{
    SIGNATURE_VOLUME        Volume;
    VOLUME_READER           Reader;
    GET_LENGTH_INFORMATION  Length;
    CHECKER                 Found[2];
    const char              *Foreign = NULL;
    DWORD                   Bytes, rc;
    int                     Count = 0;

    memset(&Volume, 0, sizeof(Volume));
    memset(&Reader, 0, sizeof(Reader));

    Volume.Read = ReadBlock;
    Volume.Context = &Reader;
    Volume.Buffer = (unsigned char *)VirtualAlloc(NULL, SIGNATURE_BLOCK,
                                                  MEM_COMMIT, PAGE_READWRITE);
    if (Volume.Buffer == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    rc = OpenVolume(Name, &Reader.Handle);
    if (rc == ERROR_SUCCESS) {
        if (DeviceIoControl(Reader.Handle, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0,
                            &Length, sizeof(Length), &Bytes, NULL)) {
            Reader.Size = (ULONGLONG)Length.Length.QuadPart;
        }

        /* before anything else, the first block must be readable */
        rc = ReadBlock(&Reader, 0, Volume.Buffer);
        if (rc == ERROR_SUCCESS) {
            Volume.Valid = 1;
            Foreign = SignatureForeign(&Volume);
        }
        if (rc == ERROR_SUCCESS && Foreign == NULL) {
            rc = FindCheckers(&Volume, KEY_WOW64_64KEY, Found, &Count);
        }
        if (rc == ERROR_SUCCESS && Foreign == NULL) {
            rc = FindCheckers(&Volume, KEY_WOW64_32KEY, Found, &Count);
        }

        /* the library must be able to lock the volume */
        CloseHandle(Reader.Handle);
    }
    VirtualFree(Volume.Buffer, 0, MEM_RELEASE);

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

static DWORD LoadChecker(const CHECKER *Checker, HMODULE *Module,
                         VOLCHK_FUNCTION *Function)
{
    WCHAR Letter = Checker->Library[0];
    DWORD rc;

    /* only a full path on a drive, so that it is clear which file is loaded */
    if (!((Letter >= L'A' && Letter <= L'Z') ||
          (Letter >= L'a' && Letter <= L'z')) ||
        Checker->Library[1] != L':' || Checker->Library[2] != L'\\') {
        Print(L"The path of the library for %ls is not valid:\r\n%ls\r\n",
              Checker->Name, Checker->Library);
        return ERROR_BAD_PATHNAME;
    }

    *Module = LoadLibraryExW(Checker->Library, NULL,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                             LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (*Module == NULL) {
        rc = GetLastError();
        Print(L"The library for %ls could not be loaded (error %lu)%ls:\r\n"
              L"%ls\r\n", Checker->Name, rc, rc == ERROR_BAD_EXE_FORMAT ?
              L", it is for another type of processor" : L"",
              Checker->Library);
        return rc ? rc : ERROR_MOD_NOT_FOUND;
    }
    *Function = (VOLCHK_FUNCTION)(void *)GetProcAddress(*Module, "ChkdskEx");
    if (*Function == NULL) {
        Print(L"The library for %ls can't check a volume:\r\n%ls\r\n",
              Checker->Name, Checker->Library);
        FreeLibrary(*Module);
        return ERROR_PROC_NOT_FOUND;
    }
    return ERROR_SUCCESS;
}

BOOL WINAPI ChkdskEx(PVOLCHK_STRING Volume, PVOID Message, BOOLEAN Fix,
                     PVOLCHK_OPTIONS Options, PULONG ExitStatus)
{
    VOLCHK_FUNCTION Function = NULL;
    CHECKER         Checker;
    HMODULE         Module = NULL;
    ULONG           Status;
    BOOL            Wow64 = FALSE, Result;
    DWORD           rc;

    if (ExitStatus == NULL) {
        ExitStatus = &Status;
    }
    *ExitStatus = VOLCHK_FAILED;

    if (IsWow64Process(GetCurrentProcess(), &Wow64) && Wow64) {
        Print(L"The 32-bit chkdsk can't check this file system. Use the "
              L"64-bit one,\r\nfrom a 64-bit command prompt.\r\n");
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (Volume == NULL || Volume->String == NULL) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    rc = Recognize(Volume->String, &Checker);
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
    SetLastError(rc);

    return Result;
}
