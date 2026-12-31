/*
 * driver.c: finds out which driver a volume belongs to, see driver.h.
 */

#include <windows.h>
#include <winioctl.h>
#include <string.h>
#include "../sdk/volchk.h"
#include "signature.h"
#include "btrfs.h"
#include "driver.h"

typedef struct _VOLUME_READER {
    HANDLE  Handle;
    ULONGLONG Size;                 /* 0 if it is not known */
} VOLUME_READER;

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

static BOOL ReadPath(HKEY Key, PCWSTR Value, PWSTR Path)
{
    WCHAR Text[MAX_PATH];
    DWORD Type, Length;

    if (!ReadString(Key, Value, Text, MAX_PATH, &Type)) {
        return FALSE;
    }
    if (Type == REG_EXPAND_SZ) {
        Length = ExpandEnvironmentStringsW(Text, Path, MAX_PATH);
        return Length > 1 && Length <= MAX_PATH;
    }
    lstrcpynW(Path, Text, MAX_PATH);
    return Type == REG_SZ && Path[0] != 0;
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
 * Looks for the drivers that fit. Count is their number, it ends with the
 * second one. Two names for the same file are no conflict.
 */
static DWORD FindInView(SIGNATURE_VOLUME *Volume, REGSAM View, PCWSTR Value,
                        BOOL Required, DRIVER Found[2], int *Count)
{
    DRIVER  New;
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
                SignatureValid(Signatures);
        if (Valid && !ReadPath(Key, Value, New.File)) {
            New.File[0] = 0;
            Valid = !Required;
        }
        RegCloseKey(Key);
        if (!Valid) {
            continue;
        }

        New.View = View;
        Match = SignatureMatch(Volume, Signatures);
        if (Match < 0) {
            /* a second driver could fit, so don't use the first one */
            RegCloseKey(List);
            return Volume->Error;
        }
        if (Match && (*Count == 0 ||
                      lstrcmpiW(Found[0].File, New.File) != 0)) {
            Found[(*Count)++] = New;
        }
    }

    RegCloseKey(List);
    return ERROR_SUCCESS;
}

/* only if nothing else fits, others can leave this signature on the volume */
static DWORD FindBtrfs(SIGNATURE_VOLUME *Volume, DRIVER Found[2], int *Count)
{
    int Match = SignatureMatch(Volume, BTRFS_SIGNATURE);

    if (Match < 0) {
        return Volume->Error;
    }
    if (Match) {
        memset(&Found[0], 0, sizeof(Found[0]));
        lstrcpyW(Found[0].Name, BTRFS_NAME);
        Found[0].WinBtrfs = TRUE;
        *Count = 1;
    }
    return ERROR_SUCCESS;
}

DWORD FindDriver(PCWSTR Name, PCWSTR Value, BOOL Required, DRIVER Found[2],
                 int *Count, const char **Foreign)
{
    SIGNATURE_VOLUME        Volume;
    VOLUME_READER           Reader;
    GET_LENGTH_INFORMATION  Length;
    DWORD                   Bytes, rc;

    *Count = 0;
    *Foreign = NULL;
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
            *Foreign = SignatureForeign(&Volume);
        }
        if (rc == ERROR_SUCCESS && *Foreign == NULL) {
            rc = FindInView(&Volume, KEY_WOW64_64KEY, Value, Required, Found,
                            Count);
        }
        if (rc == ERROR_SUCCESS && *Foreign == NULL) {
            rc = FindInView(&Volume, KEY_WOW64_32KEY, Value, Required, Found,
                            Count);
        }
        if (rc == ERROR_SUCCESS && *Foreign == NULL && *Count == 0) {
            rc = FindBtrfs(&Volume, Found, Count);
        }

        /* the driver must be able to lock the volume */
        CloseHandle(Reader.Handle);
    }
    VirtualFree(Volume.Buffer, 0, MEM_RELEASE);

    return rc;
}
