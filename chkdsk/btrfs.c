/*
 * btrfs.c: uses the driver WinBtrfs, see btrfs.h.
 */

#include <windows.h>
#include <winioctl.h>
#include <stddef.h>
#include <string.h>
#include "btrfs.h"

/* from btrfsioctl.h of WinBtrfs, a file without copyright */
#define BTRFS_CODE(Number)  CTL_CODE(FILE_DEVICE_UNKNOWN, Number, \
                                     METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define FSCTL_BTRFS_START_BALANCE   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x830, \
                                             METHOD_IN_DIRECT, FILE_ANY_ACCESS)
#define FSCTL_BTRFS_QUERY_BALANCE   BTRFS_CODE(0x831)
#define FSCTL_BTRFS_GET_UUID        BTRFS_CODE(0x838)
#define FSCTL_BTRFS_START_SCRUB     BTRFS_CODE(0x839)
#define FSCTL_BTRFS_QUERY_SCRUB     BTRFS_CODE(0x83A)
#define FSCTL_BTRFS_STOP_SCRUB      BTRFS_CODE(0x83D)

typedef struct _SCRUB_ERROR {
    ULONG       NextEntry;
    ULONGLONG   Address;
    ULONGLONG   Device;
    BOOL        Recovered;
    BOOL        IsMetadata;
    BOOL        Parity;
    ULONGLONG   Subvolume;          /* these are only for data */
    ULONGLONG   Offset;
    USHORT      NameLength;         /* in bytes */
    WCHAR       Name[1];
} SCRUB_ERROR;

typedef struct _SCRUB_STATUS {
    ULONG           Status;         /* 0: stopped */
    LARGE_INTEGER   StartTime;
    LARGE_INTEGER   FinishTime;
    ULONGLONG       ChunksLeft;
    ULONGLONG       TotalChunks;
    ULONGLONG       Bytes;
    ULONGLONG       Duration;
    LONG            Error;          /* NTSTATUS */
    ULONG           ErrorCount;
    SCRUB_ERROR     Errors;
} SCRUB_STATUS;

#define BALANCE_ENABLED     0x001
#define BALANCE_USAGE       0x080

typedef struct _BALANCE_OPTIONS {
    ULONGLONG   Flags;
    ULONGLONG   Unused[8];
    USHORT      Stripes[2];
    BYTE        UsageStart;         /* percent */
    BYTE        UsageEnd;
    ULONGLONG   Convert;
} BALANCE_OPTIONS;

typedef struct _BALANCE_STATUS {
    ULONG           Status;         /* 0: stopped, 8: error */
    ULONGLONG       ChunksLeft;
    ULONGLONG       TotalChunks;
    LONG            Error;
    BALANCE_OPTIONS Options[3];
} BALANCE_STATUS;

#define BALANCE_ERROR       8

#define SCRUB_BUFFER        0x10000
#define SCRUB_BUFFER_MAX    0x4000000

/* the same as in ntifs.h */
typedef struct _SECTOR_INFORMATION {
    ULONG   Sizes[4];
    ULONG   Flags;
    ULONG   Offsets[2];
} SECTOR_INFORMATION;

#define SECTOR_INFORMATION_CLASS    11
#define SECTOR_TRIM_ENABLED         0x8

typedef LONG (NTAPI *QUERY_VOLUME)(HANDLE Handle, PVOID Iosb, PVOID Data,
                                   ULONG Length, int Class);
typedef LONG (NTAPI *FS_CONTROL)(HANDLE Handle, HANDLE Event, PVOID ApcRoutine,
                                 PVOID ApcContext, PVOID Iosb, ULONG Code,
                                 PVOID In, ULONG InSize, PVOID Out,
                                 ULONG OutSize);
typedef ULONG (NTAPI *CONVERT_STATUS)(LONG Status);

static FARPROC NtFunction(const char *Name)
{
    return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), Name);
}

static DWORD ConvertStatus(LONG Status)
{
    CONVERT_STATUS Convert = (CONVERT_STATUS)(void *)
                             NtFunction("RtlNtStatusToDosError");

    return Status >= 0 ? ERROR_SUCCESS :
           Convert ? Convert(Status) : ERROR_GEN_FAILURE;
}

/* DeviceIoControl only sends codes with another device type to a filesystem */
static DWORD Control(HANDLE Handle, DWORD Code, PVOID In, DWORD InSize,
                     PVOID Out, DWORD OutSize)
{
    FS_CONTROL  Function = (FS_CONTROL)(void *)NtFunction("NtFsControlFile");
    ULONG_PTR   Iosb[2];

    return Function ? ConvertStatus(Function(Handle, NULL, NULL, NULL, Iosb,
                                             Code, In, InSize, Out, OutSize)) :
           ERROR_PROC_NOT_FOUND;
}

/* the driver asks for this, administrators have it but it is not enabled */
static void EnablePrivilege(void)
{
    TOKEN_PRIVILEGES    New;
    HANDLE              Token;

    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &Token)) {
        return;
    }
    New.PrivilegeCount = 1;
    New.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(NULL, L"SeManageVolumePrivilege",
                              &New.Privileges[0].Luid)) {
        AdjustTokenPrivileges(Token, FALSE, &New, 0, NULL, NULL);
    }
    CloseHandle(Token);
}

DWORD BtrfsOpen(PCWSTR Name, PHANDLE Handle)
{
    WCHAR   Path[MAX_PATH + 32];
    PCWSTR  Prefix;
    BYTE    Uuid[16];
    size_t  Length;

    if (wcsncmp(Name, L"\\??\\", 4) == 0) {
        Prefix = L"\\\\.\\";
        Name += 4;
    } else {
        Prefix = L"\\\\.\\GLOBALROOT";
    }
    Length = wcslen(Name);
    if (Length == 0 || Length >= MAX_PATH) {
        return ERROR_BAD_PATHNAME;
    }
    lstrcpyW(Path, Prefix);
    lstrcatW(Path, Name);
    if (Name[Length - 1] != L'\\') {
        lstrcatW(Path, L"\\");
    }

    /* the root directory */
    *Handle = CreateFileW(Path, FILE_READ_ATTRIBUTES,
                          FILE_SHARE_READ | FILE_SHARE_WRITE |
                          FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                          FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (*Handle == INVALID_HANDLE_VALUE) {
        return GetLastError();
    }
    /* the name of the filesystem is not always right, see src/btrfs.c */
    if (Control(*Handle, FSCTL_BTRFS_GET_UUID, NULL, 0, Uuid, sizeof(Uuid))) {
        CloseHandle(*Handle);
        *Handle = INVALID_HANDLE_VALUE;
        return ERROR_UNRECOGNIZED_VOLUME;
    }
    EnablePrivilege();
    return ERROR_SUCCESS;
}

/* counts the errors, and reports the files that are damaged */
static void ReadErrors(const SCRUB_STATUS *Status, DWORD Size,
                       BTRFS_CALLBACK Callback, BTRFS_RESULT *Result)
{
    const BYTE  *p = (const BYTE *)&Status->Errors;
    const BYTE  *End = (const BYTE *)Status + Size;
    WCHAR       Name[MAX_PATH];
    ULONG       i, Known = 0, Length;

    for (i = 0; i < Status->ErrorCount; i++) {
        const SCRUB_ERROR *Error = (const SCRUB_ERROR *)p;

        if (p + offsetof(SCRUB_ERROR, Name) > End) {
            break;
        }
        Known++;
        if (Error->Recovered) {
            Result->Corrected++;
        } else {
            Result->Left++;
            Length = Error->NameLength / sizeof(WCHAR);
            if (!Error->IsMetadata && Length &&
                (const BYTE *)Error->Name + Error->NameLength <= End) {
                if (Length >= ARRAYSIZE(Name)) {
                    Length = ARRAYSIZE(Name) - 1;
                }
                memcpy(Name, Error->Name, Length * sizeof(WCHAR));
                Name[Length] = 0;
                Callback(100, Name);
            }
        }
        if (Error->NextEntry == 0) {
            break;
        }
        p += Error->NextEntry;
    }
    /* what is not known must not look corrected */
    Result->Left += Status->ErrorCount - Known;
}

DWORD BtrfsScrub(HANDLE Handle, BTRFS_CALLBACK Callback, BTRFS_RESULT *Result)
{
    SCRUB_STATUS    *Status;
    LARGE_INTEGER   Before;
    DWORD           Size = SCRUB_BUFFER, rc;
    BOOL            Cancelled = FALSE;
    ULONG           Percent;

    memset(Result, 0, sizeof(*Result));
    Status = (SCRUB_STATUS *)VirtualAlloc(NULL, SCRUB_BUFFER_MAX, MEM_RESERVE,
                                          PAGE_READWRITE);
    if (Status == NULL ||
        VirtualAlloc(Status, Size, MEM_COMMIT, PAGE_READWRITE) == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    /* the result of the last one stays until the new one has started */
    rc = Control(Handle, FSCTL_BTRFS_QUERY_SCRUB, NULL, 0, Status, Size);
    Before = Status->StartTime;
    if (rc == ERROR_SUCCESS || rc == ERROR_MORE_DATA) {
        rc = Control(Handle, FSCTL_BTRFS_START_SCRUB, NULL, 0, NULL, 0);
    }

    while (rc == ERROR_SUCCESS) {
        Sleep(200);
        rc = Control(Handle, FSCTL_BTRFS_QUERY_SCRUB, NULL, 0, Status, Size);
        if (rc == ERROR_MORE_DATA) {
            /* there are more errors than fit, only important at the end */
            rc = ERROR_SUCCESS;
            if (Size < SCRUB_BUFFER_MAX) {
                Size *= 2;
                if (VirtualAlloc(Status, Size, MEM_COMMIT,
                                 PAGE_READWRITE) == NULL) {
                    rc = ERROR_NOT_ENOUGH_MEMORY;
                }
                continue;
            }
        }
        if (rc) {
            break;
        }
        if (Status->Error < 0) {
            rc = ConvertStatus(Status->Error);
            break;
        }
        if (Status->StartTime.QuadPart == Before.QuadPart) {
            continue;
        }
        if (Status->Status == 0 &&
            (Status->FinishTime.QuadPart || Status->TotalChunks == 0)) {
            break;
        }
        Percent = Status->TotalChunks == 0 ? 0 :
                  (ULONG)((Status->TotalChunks - Status->ChunksLeft) * 100 /
                          Status->TotalChunks);
        if (!Cancelled && !Callback(Percent, NULL)) {
            Cancelled = TRUE;
            Control(Handle, FSCTL_BTRFS_STOP_SCRUB, NULL, 0, NULL, 0);
        }
    }

    if (rc == ERROR_SUCCESS) {
        Result->Bytes = Status->Bytes;
        ReadErrors(Status, Size, Callback, Result);
        if (Cancelled || Status->ChunksLeft) {
            rc = ERROR_CANCELLED;
        }
    }
    VirtualFree(Status, 0, MEM_RELEASE);
    return rc;
}

BOOL BtrfsHasTrim(HANDLE Handle)
{
    QUERY_VOLUME        Query = (QUERY_VOLUME)(void *)
                                NtFunction("NtQueryVolumeInformationFile");
    SECTOR_INFORMATION  Information;
    ULONG_PTR           Iosb[2];

    memset(&Information, 0, sizeof(Information));
    return Query && Query(Handle, Iosb, &Information, sizeof(Information),
                          SECTOR_INFORMATION_CLASS) >= 0 &&
           (Information.Flags & SECTOR_TRIM_ENABLED);
}

DWORD BtrfsTrim(HANDLE Handle)
{
    BALANCE_OPTIONS Options[3];
    BALANCE_STATUS  Status;
    DWORD           rc;

    /* only the block groups for data that are completely empty */
    memset(Options, 0, sizeof(Options));
    Options[0].Flags = BALANCE_ENABLED | BALANCE_USAGE;

    /* the driver trims at the end of each balance */
    rc = Control(Handle, FSCTL_BTRFS_START_BALANCE, Options, sizeof(Options),
                 NULL, 0);
    while (rc == ERROR_SUCCESS) {
        Sleep(200);
        rc = Control(Handle, FSCTL_BTRFS_QUERY_BALANCE, NULL, 0, &Status,
                     sizeof(Status));
        if (rc == ERROR_SUCCESS && (Status.Status & BALANCE_ERROR)) {
            rc = ConvertStatus(Status.Error);
            if (rc == ERROR_SUCCESS) {
                rc = ERROR_GEN_FAILURE;
            }
        } else if (rc == ERROR_SUCCESS && Status.Status == 0) {
            break;
        }
    }
    return rc;
}
