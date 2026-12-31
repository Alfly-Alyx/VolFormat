/*
 * btrfs.c: formatting of a Windows volume as Btrfs.
 *
 * This only works with WinBtrfs, a driver that others have made and that
 * doesn't know VolFormat: https://github.com/maharmstone/btrfs. The filesystem
 * is created by its library ubtrfs.dll, in the same way as its own program
 * mkbtrfs.exe does it. Nothing of WinBtrfs is included here.
 */

#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>
#include "../sdk/volume.h"
#include "btrfs.h"

#ifndef FILE_OPEN
#define FILE_OPEN               0x00000001
#endif

#define MB                      (1024 * 1024)

/* mkfs.btrfs of Linux needs a little less */
#define MINIMUM_SIZE            (128ULL * MB)
#define FORMAT_RETRIES          5
#define SUPERBLOCK              0x10000
#define SUPERBLOCK_SIZE         4096
#define LABEL_BYTES             255

/* the volumes of WinBtrfs are devices of their own, on top of the partition */
#define BTRFS_DEVICE            L"\\Device\\Btrfs{"

#define FSCTL_BTRFS_GET_UUID    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x838, \
                                         METHOD_OUT_DIRECT, FILE_ANY_ACCESS)

/*
 * In ntdll.lib, but not in the headers. DeviceIoControl can't be used, it only
 * sends codes with another device type to a filesystem.
 */
NTSTATUS NTAPI NtFsControlFile(HANDLE Handle, HANDLE Event, PVOID ApcRoutine,
                               PVOID ApcContext, PIO_STATUS_BLOCK Iosb,
                               ULONG Code, PVOID In, ULONG InSize, PVOID Out,
                               ULONG OutSize);

/* the features that mkbtrfs.exe and Linux use, all since Linux 4.5 */
#define INCOMPAT_EXTENDED_IREF  0x040
#define INCOMPAT_SKINNY         0x100
#define INCOMPAT_NO_HOLES       0x200
#define COMPAT_RO_FREE_SPACE    0x001
#define COMPAT_RO_FREE_VALID    0x002

/* the parameters of the function that format.com calls, not documented */
typedef struct _FORMAT_STRING {
    PVOID   Table;
    PVOID   Unknown;
    PWSTR   String;
} FORMAT_STRING;

typedef struct _FORMAT_OPTIONS {
    USHORT          Unknown[2];
    ULONG           Flags;
    FORMAT_STRING   *Label;
} FORMAT_OPTIONS;

typedef BOOL (WINAPI *FORMAT_FUNCTION)(FORMAT_STRING *Volume, PVOID Message,
                                       FORMAT_OPTIONS *Options,
                                       ULONG Unknown);
typedef void (WINAPI *FLAGS_FUNCTION)(ULONGLONG Flags);

/*
 * driver
 */

static BOOL LibraryPath(PWSTR Path)
{
    if (!GetSystemDirectoryW(Path, MAX_PATH - 16)) {
        return FALSE;
    }
    lstrcatW(Path, L"\\ubtrfs.dll");
    return TRUE;
}

BOOL BtrfsAvailable(void)
{
    static WCHAR        Name[] = L"\\Btrfs";
    WCHAR               Path[MAX_PATH];
    UNICODE_STRING      Device;
    OBJECT_ATTRIBUTES   Attributes;
    IO_STATUS_BLOCK     Iosb;
    HANDLE              Handle;

    if (!LibraryPath(Path) ||
        GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES) {
        return FALSE;
    }

    /* the driver has this device while it is running */
    Device.Buffer = Name;
    Device.Length = sizeof(Name) - sizeof(WCHAR);
    Device.MaximumLength = sizeof(Name);
    InitializeObjectAttributes(&Attributes, &Device, OBJ_CASE_INSENSITIVE,
                               NULL, NULL);
    if (!NT_SUCCESS(NtCreateFile(&Handle, SYNCHRONIZE | FILE_READ_ATTRIBUTES,
                                 &Attributes, &Iosb, NULL, 0,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 FILE_OPEN, 0, NULL, 0))) {
        return FALSE;
    }
    NtClose(Handle);
    return TRUE;
}

/*
 * WinBtrfs tells some programs that the name of the filesystem is NTFS, so ask
 * for something that only this driver has.
 */
BOOL BtrfsIsMounted(PCWSTR Root)
{
    IO_STATUS_BLOCK Iosb;
    HANDLE          Handle;
    BYTE            Uuid[16];
    BOOL            Mounted;

    Handle = CreateFileW(Root, FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                         NULL);
    if (Handle == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    Mounted = NT_SUCCESS(NtFsControlFile(Handle, NULL, NULL, NULL, &Iosb,
                                         FSCTL_BTRFS_GET_UUID, NULL, 0,
                                         Uuid, sizeof(Uuid)));
    CloseHandle(Handle);
    return Mounted;
}

BOOL BtrfsIsDevice(PCWSTR Device)
{
    return wcsncmp(Device, BTRFS_DEVICE, ARRAYSIZE(BTRFS_DEVICE) - 1) == 0;
}

DWORD BtrfsRemove(PVOLUME Volume)
{
    LARGE_INTEGER   Position;
    UCHAR           Zeros[SUPERBLOCK_SIZE];
    DWORD           Bytes;

    if (Volume->Size < SUPERBLOCK + SUPERBLOCK_SIZE ||
        SUPERBLOCK_SIZE % Volume->SectorSize) {
        return ERROR_SUCCESS;
    }
    Position.QuadPart = SUPERBLOCK;
    if (!SetFilePointerEx(Volume->Handle, Position, NULL, FILE_BEGIN) ||
        !ReadFile(Volume->Handle, Volume->Buffer, SUPERBLOCK_SIZE, &Bytes,
                  NULL) ||
        Bytes != SUPERBLOCK_SIZE ||
        memcmp(Volume->Buffer + 64, "_BHRfS_M", 8) != 0) {
        return ERROR_SUCCESS;
    }
    memset(Zeros, 0, sizeof(Zeros));
    return VolumeWrite(Volume, SUPERBLOCK, Zeros, sizeof(Zeros));
}

/*
 * drive letter
 *
 * WinBtrfs takes the letter from the partition and creates a new device for
 * the filesystem. Windows then gives it any free letter.
 */

static BOOL PartitionNumber(PCWSTR Device, STORAGE_DEVICE_NUMBER *Number)
{
    WCHAR   Path[MAX_PATH + 32];
    HANDLE  Handle;
    DWORD   Bytes;
    BOOL    Result;

    swprintf(Path, ARRAYSIZE(Path), L"\\\\?\\GLOBALROOT%ls", Device);
    Handle = CreateFileW(Path, FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_EXISTING, 0, NULL);
    if (Handle == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    Result = DeviceIoControl(Handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0,
                             Number, sizeof(*Number), &Bytes, NULL);
    CloseHandle(Handle);
    return Result;
}

/* the name \\?\Volume{...}\ of the new filesystem on the partition */
static BOOL FindNewVolume(const STORAGE_DEVICE_NUMBER *Number, PWSTR Volume,
                          DWORD Count)
{
    STORAGE_DEVICE_NUMBER   Other;
    WCHAR                   Device[MAX_PATH];
    HANDLE                  Search;
    BOOL                    Found = FALSE;
    size_t                  End;

    Search = FindFirstVolumeW(Volume, Count);
    if (Search == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    do {
        /* without \\?\ and the last backslash */
        End = wcslen(Volume) - 1;
        Volume[End] = 0;
        Found = QueryDosDeviceW(Volume + 4, Device, ARRAYSIZE(Device)) &&
                BtrfsIsDevice(Device) &&
                PartitionNumber(Device, &Other) &&
                Other.DeviceType == Number->DeviceType &&
                Other.DeviceNumber == Number->DeviceNumber &&
                Other.PartitionNumber == Number->PartitionNumber;
        Volume[End] = L'\\';
    } while (!Found && FindNextVolumeW(Search, Volume, Count));
    FindVolumeClose(Search);

    return Found;
}

static void RestoreLetter(WCHAR Letter, const STORAGE_DEVICE_NUMBER *Number)
{
    WCHAR   Volume[64], Names[256], Root[] = L"X:\\", Drive[] = L"X:";
    WCHAR   Device[MAX_PATH];
    DWORD   Length;
    PWSTR   p;
    int     i;

    Root[0] = Drive[0] = Letter;

    /* the driver creates the device in the background */
    for (i = 0; i < 50; i++) {
        if (FindNewVolume(Number, Volume, ARRAYSIZE(Volume))) {
            break;
        }
        Sleep(200);
    }
    if (i == 50) {
        return;
    }

    /* Windows gives it a letter a moment later */
    for (i = 0; i < 15; i++) {
        Names[0] = 0;
        if (GetVolumePathNamesForVolumeNameW(Volume, Names, ARRAYSIZE(Names),
                                             &Length) && Names[0]) {
            break;
        }
        Sleep(200);
    }
    for (p = Names; *p; p += wcslen(p) + 1) {
        if (lstrcmpiW(p, Root) == 0) {
            return;
        }
    }

    /* not if another volume has got the letter in the meantime */
    if (QueryDosDeviceW(Drive, Device, ARRAYSIZE(Device))) {
        return;
    }
    if (Names[0] && Names[1] == L':' && Names[3] == 0) {
        DeleteVolumeMountPointW(Names);
    }
    SetVolumeMountPointW(Root, Volume);
}

/* the drive letter of a device, or 0 */
static WCHAR FindLetter(PCWSTR Name)
{
    WCHAR   Drive[] = L"A:", Device[MAX_PATH];

    for (; Drive[0] <= L'Z'; Drive[0]++) {
        if (QueryDosDeviceW(Drive, Device, ARRAYSIZE(Device)) &&
            lstrcmpiW(Device, Name) == 0) {
            return Drive[0];
        }
    }
    return 0;
}

/*
 * format
 */

static DWORD CheckLabel(PCWSTR Label)
{
    PCWSTR p;

    for (p = Label; *p; p++) {
        if (*p < L' ' || *p == L'/' || *p == L'\\') {
            return ERROR_INVALID_NAME;
        }
    }
    /* with the zero at the end */
    if (WideCharToMultiByte(CP_UTF8, 0, Label, -1, NULL, 0, NULL, NULL) >
        LABEL_BYTES + 1) {
        return ERROR_LABEL_TOO_LONG;
    }
    return ERROR_SUCCESS;
}

/* overwrites the volume, WinBtrfs itself only does a quick format */
static DWORD ClearVolume(const VOLFMT_REQUEST *Request, PVOLUME Volume)
{
    ULONGLONG   Offset, Size;
    PVOID       Zeros;
    ULONG       Length;
    DWORD       rc = ERROR_SUCCESS;

    Zeros = VirtualAlloc(NULL, MB, MEM_COMMIT, PAGE_READWRITE);
    if (Zeros == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    Size = Volume->Size - Volume->Size % Volume->SectorSize;
    for (Offset = 0; Offset < Size && rc == ERROR_SUCCESS; Offset += Length) {
        if (!Request->Progress(Request->Context,
                               (ULONG)(Offset * 99 / Size))) {
            rc = ERROR_CANCELLED;
            break;
        }
        Length = Size - Offset < MB ? (ULONG)(Size - Offset) : MB;
        rc = VolumeWrite(Volume, Offset, Zeros, Length);
    }
    VirtualFree(Zeros, 0, MEM_RELEASE);

    if (rc == ERROR_SUCCESS) {
        rc = VolumeFlush(Volume);
    }
    /* this code is only for a volume that has not been changed */
    return rc == ERROR_ACCESS_DENIED ? ERROR_WRITE_FAULT : rc;
}

static DWORD CreateFileSystem(PCWSTR Name, PCWSTR LabelText)
{
    WCHAR           Path[MAX_PATH];
    FORMAT_STRING   Volume, Label;
    FORMAT_OPTIONS  Options;
    FORMAT_FUNCTION Format;
    FLAGS_FUNCTION  SetFlags;
    HMODULE         Module;
    DWORD           rc;

    if (!LibraryPath(Path)) {
        return GetLastError();
    }
    Module = LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (Module == NULL) {
        return GetLastError();
    }

    /* old versions don't have these, and use their own defaults */
    SetFlags = (FLAGS_FUNCTION)(void *)GetProcAddress(Module,
                                                      "SetIncompatFlags");
    if (SetFlags) {
        SetFlags(INCOMPAT_EXTENDED_IREF | INCOMPAT_SKINNY | INCOMPAT_NO_HOLES);
    }
    SetFlags = (FLAGS_FUNCTION)(void *)GetProcAddress(Module,
                                                      "SetCompatROFlags");
    if (SetFlags) {
        SetFlags(COMPAT_RO_FREE_SPACE | COMPAT_RO_FREE_VALID);
    }

    Format = (FORMAT_FUNCTION)(void *)GetProcAddress(Module, "FormatEx");
    if (Format) {
        memset(&Volume, 0, sizeof(Volume));
        memset(&Label, 0, sizeof(Label));
        memset(&Options, 0, sizeof(Options));
        Volume.String = (PWSTR)Name;
        Label.String = (PWSTR)LabelText;
        if (LabelText[0]) {
            Options.Label = &Label;
        }
        rc = Format(&Volume, NULL, &Options, 0) ? ERROR_SUCCESS :
             ERROR_GEN_FAILURE;
    } else {
        rc = ERROR_PROC_NOT_FOUND;
    }
    FreeLibrary(Module);

    return rc;
}

DWORD WINAPI BtrfsFormatVolume(const VOLFMT_REQUEST *Request)
{
    STORAGE_DEVICE_NUMBER   Number;
    VOLUME                  Volume;
    WCHAR                   Letter, Name[64];
    BOOL                    HasNumber;
    DWORD                   rc;
    int                     i;

    rc = CheckLabel(Request->Label);
    if (rc) {
        return rc;
    }
    HasNumber = PartitionNumber(Request->Volume, &Number);
    Letter = FindLetter(Request->Volume);

    /* the window doesn't offer it, see btrfs.h */
    if (BtrfsIsDevice(Request->Volume)) {
        return ERROR_BUSY;
    }

    /*
     * ubtrfs.dll doesn't tell if the volume is in use. Find out here, this
     * also closes the open files with VOLFMT_FORCE.
     */
    rc = VolumeAcquire(Request, &Volume);
    if (rc) {
        return rc;
    }
    if (Volume.Size < MINIMUM_SIZE) {
        rc = ERROR_DISK_FULL;
    } else if (!(Request->Flags & VOLFMT_QUICK)) {
        rc = ClearVolume(Request, &Volume);
    }
    VolumeRelease(Request, &Volume);

    if (rc == ERROR_SUCCESS) {
        /*
         * Something can open the old volume again just before ubtrfs.dll does,
         * for example an antivirus. Nothing is written then.
         */
        for (i = 0; ; i++) {
            rc = CreateFileSystem(Request->Volume, Request->Label);
            if (rc != ERROR_GEN_FAILURE || i == FORMAT_RETRIES || !HasNumber) {
                break;
            }
            Sleep(500);
            /* not below a filesystem that is mounted */
            if (FindNewVolume(&Number, Name, ARRAYSIZE(Name))) {
                break;
            }
        }
    }
    if (rc == ERROR_SUCCESS) {
        if (Letter && HasNumber) {
            RestoreLetter(Letter, &Number);
        }
        Request->Progress(Request->Context, 100);
    }
    return rc;
}
