/*
 * VolFormat.c: formats a volume with any filesystem that is installed.
 *
 * Windows has a fixed list of filesystems in its own format dialog. This
 * program has NTFS, exFAT, FAT32, FAT and UDF without the restrictions of that
 * dialog, ReFS where Windows can create it, Btrfs if WinBtrfs is installed, and
 * the filesystems that drivers have added to the registry, see sdk/volfmt.h.
 *
 * Usage: VolFormat [X: | \Device\...]
 */

#include <windows.h>
#include <windowsx.h>
#include <winioctl.h>
#include <commctrl.h>
#include <shlobj.h>
#include <slpublic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "../sdk/volume.h"
#include "btrfs.h"
#include "fat32.h"
#include "resource.h"

#define MAX_FILESYSTEMS     32
#define MAX_BLOCK_SIZES     20
#define NAME_LENGTH         32
#define TIP_LENGTH          400
#define TIP_TIMER           1

#define WM_FORMAT_PROGRESS  (WM_APP + 1)
#define WM_FORMAT_DONE      (WM_APP + 2)

typedef struct _FILESYSTEM {
    WCHAR   Name[NAME_LENGTH];
    WCHAR   Library[MAX_PATH];      /* empty: use FormatEx in fmifs.dll */
    VOLFMT_FUNCTION Function;       /* not NULL: part of this program */
    ULONG   BlockSizes[MAX_BLOCK_SIZES + 1];    /* ends with 0 */
    ULONG   LabelMax;
    WCHAR   Description[TIP_LENGTH];    /* of the driver, empty: see Tips */
} FILESYSTEM;

#define KB  1024
#define MB  (1024 * 1024)

/*
 * Windows itself creates NTFS and exFAT without a limit on the size, only its
 * dialog doesn't show all cluster sizes. FAT32 is our own.
 *
 * FAT is FAT16, or FAT12 on volumes under 16 MB. Clusters over 64 KB are only
 * possible on disks with sectors over 512 bytes. The blocks of UDF always have
 * the size of a sector.
 */
static const FILESYSTEM OwnFileSystems[] = {
    {L"NTFS", L"", NULL,
        {512, 1 * KB, 2 * KB, 4 * KB, 8 * KB, 16 * KB, 32 * KB, 64 * KB,
         128 * KB, 256 * KB, 512 * KB, 1 * MB, 2 * MB, 0}, 32, L""},
    {L"exFAT", L"", NULL,
        {512, 1 * KB, 2 * KB, 4 * KB, 8 * KB, 16 * KB, 32 * KB, 64 * KB,
         128 * KB, 256 * KB, 512 * KB, 1 * MB, 2 * MB, 4 * MB, 8 * MB,
         16 * MB, 32 * MB, 0}, 11, L""},
    {L"FAT32", L"", Fat32FormatVolume,
        {512, 1 * KB, 2 * KB, 4 * KB, 8 * KB, 16 * KB, 32 * KB, 64 * KB, 0},
        11, L""},
    {L"FAT", L"", NULL,
        {512, 1 * KB, 2 * KB, 4 * KB, 8 * KB, 16 * KB, 32 * KB, 64 * KB,
         128 * KB, 256 * KB, 0}, 11, L""},
    {L"UDF", L"", NULL, {0}, 32, L""}
};

/* what Microsoft documents for FAT, a volume with more would be FAT32 */
#define FAT_MAX_CLUSTERS    65526u

/*
 * Created by the format command of Windows. Its function in fmifs.dll fails
 * for ReFS in Windows 11 and Server 2025, but not always.
 */
static const FILESYSTEM ReFS =
    {L"ReFS", L"", NULL, {4 * KB, 64 * KB, 0}, 32, L""};

/* the driver doesn't know VolFormat, so it adds nothing to the registry */
static const FILESYSTEM Btrfs =
    {L"Btrfs", L"", BtrfsFormatVolume, {0}, 255, L""};

/*
 * What the list explains about a filesystem, also about those that drivers
 * add. A driver can replace the text with its own in the registry.
 */
static const struct {
    PCWSTR  Name;
    UINT    Id;
} Tips[] = {
    {L"NTFS",                   IDS_TIP_NTFS},
    {L"exFAT",                  IDS_TIP_EXFAT},
    {L"FAT32",                  IDS_TIP_FAT32},
    {L"FAT",                    IDS_TIP_FAT},
    {L"UDF",                    IDS_TIP_UDF},
    {L"ReFS",                   IDS_TIP_REFS},
    {L"Btrfs",                  IDS_TIP_BTRFS},
    {L"ext2",                   IDS_TIP_EXT2},
    {L"ext3",                   IDS_TIP_EXT3},
    {L"ext4",                   IDS_TIP_EXT4},
    {L"XFS",                    IDS_TIP_XFS},
    {L"ReiserFS",               IDS_TIP_REISERFS},
    {L"FATX",                   IDS_TIP_FATX},
    {L"XTAF",                   IDS_TIP_XTAF},
    {L"APFS",                   IDS_TIP_APFS},
    {L"APFS case-sensitive",    IDS_TIP_APFS_CASE},
    {L"HFS+",                   IDS_TIP_HFSPLUS},
    {L"HFS+ journaled",         IDS_TIP_HFSPLUS_JOURNAL},
    {L"HFSX",                   IDS_TIP_HFSX},
    {L"HFSX journaled",         IDS_TIP_HFSX_JOURNAL},
    {L"HFS",                    IDS_TIP_HFS}
};

static FILESYSTEM   FileSystems[MAX_FILESYSTEMS];
static int          FileSystemCount;

/* a volume without a drive letter, from the command line */
static WCHAR        DevicePath[MAX_PATH];
static WCHAR        FirstLetter;

/* the running format */
static HWND         Dialog;
static HANDLE       Thread;
static volatile LONG Cancelled;
static const FILESYSTEM *FileSystem;
static VOLFMT_REQUEST Request;
static WCHAR        Volume[MAX_PATH];      /* NT path of the device */
static WCHAR        VolumeLetter;          /* 0 without a drive letter */
static WCHAR        Label[256];

/* open from before the confirmation until the format has ended */
static HANDLE       Target = INVALID_HANDLE_VALUE;
static DWORD        TargetMedia;
static DWORD        TargetMediaError;

/* the explanation of a filesystem in the open list */
static HWND         Tip;
static int          TipItem = -1;           /* the item under the cursor */
static BOOL         TipVisible;

/*
 * A text in the language of Windows, or in English, see the directory lang.
 * Only for the thread of the window. The last 8 texts stay valid.
 */
static PCWSTR Str(UINT Id)
{
    static WCHAR    Texts[8][512];
    static int      Next;
    PWSTR           Text = Texts[Next];

    Next = (Next + 1) % ARRAYSIZE(Texts);
    if (!LoadStringW(GetModuleHandleW(NULL), Id, Text, ARRAYSIZE(Texts[0]))) {
        Text[0] = 0;
    }
    return Text;
}

/*
 * list of filesystems
 */

static void AddFileSystem(const FILESYSTEM *New)
{
    int i;

    for (i = 0; i < FileSystemCount; i++) {
        if (lstrcmpiW(FileSystems[i].Name, New->Name) == 0) {
            return;
        }
    }
    if (FileSystemCount < MAX_FILESYSTEMS) {
        FileSystems[FileSystemCount++] = *New;
    }
}

static BOOL ReadString(HKEY Key, PCWSTR Name, PWSTR Value, DWORD Count)
{
    WCHAR Text[MAX_PATH];
    DWORD Type, Size = sizeof(Text) - sizeof(WCHAR);

    memset(Text, 0, sizeof(Text));
    if (RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE)Text, &Size) ||
        (Type != REG_SZ && Type != REG_EXPAND_SZ)) {
        return FALSE;
    }
    if (Type == REG_EXPAND_SZ) {
        Size = ExpandEnvironmentStringsW(Text, Value, Count);
        return Size != 0 && Size <= Count;
    }
    lstrcpynW(Value, Text, Count);
    return TRUE;
}

/* the text of the driver, if it has one in the language of Windows or at all */
static void ReadDescription(HKEY Key, PWSTR Text, DWORD Count)
{
    WCHAR Name[32] = L"Description-", Languages[256], *End;
    ULONG Number, Length = ARRAYSIZE(Languages);
    DWORD Size = Count * sizeof(WCHAR);

    /* the first one is the language of the window, like "fr-FR" */
    if (GetThreadPreferredUILanguages(MUI_LANGUAGE_NAME |
                                      MUI_MERGE_USER_FALLBACK, &Number,
                                      Languages, &Length) && Number) {
        End = wcschr(Languages, L'-');
        if (End) {
            *End = 0;
        }
        lstrcpynW(Name + wcslen(Name), Languages, 16);
        if (RegGetValueW(Key, NULL, Name, RRF_RT_REG_SZ, NULL,
                         Text, &Size) == ERROR_SUCCESS) {
            return;
        }
    }
    Size = Count * sizeof(WCHAR);
    if (RegGetValueW(Key, NULL, L"Description", RRF_RT_REG_SZ, NULL,
                     Text, &Size) != ERROR_SUCCESS) {
        Text[0] = 0;
    }
}

static void ReadFileSystems(REGSAM View)
{
    FILESYSTEM  New;
    HKEY        List, Key;
    WCHAR       Sizes[MAX_PATH], *p, *End;
    DWORD       Index, Length, Type, Size;
    int         n;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VOLFMT_KEY, 0,
                      KEY_READ | View, &List)) {
        return;
    }

    for (Index = 0; ; Index++) {

        LONG rc;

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
        if (RegOpenKeyExW(List, New.Name, 0, KEY_READ | View, &Key)) {
            continue;
        }

        if (!ReadString(Key, L"Library", New.Library, MAX_PATH)) {
            New.Library[0] = 0;
        }
        if (ReadString(Key, L"BlockSizes", Sizes, MAX_PATH)) {
            for (p = Sizes, n = 0; n < MAX_BLOCK_SIZES; n++, p = End) {
                New.BlockSizes[n] = wcstoul(p, &End, 10);
                if (New.BlockSizes[n] == 0) {
                    break;
                }
            }
            New.BlockSizes[MAX_BLOCK_SIZES] = 0;
        }
        Size = sizeof(New.LabelMax);
        if (RegQueryValueExW(Key, L"LabelMax", NULL, &Type,
                             (LPBYTE)&New.LabelMax, &Size) ||
            Type != REG_DWORD || New.LabelMax == 0) {
            New.LabelMax = 32;
        }
        ReadDescription(Key, New.Description, TIP_LENGTH);
        RegCloseKey(Key);

        AddFileSystem(&New);
    }

    RegCloseKey(List);
}

/* only some editions of Windows can create ReFS, the license says which */
static BOOL WindowsHasReFS(void)
{
    DWORD Enabled = 0;

    return SUCCEEDED(SLGetWindowsInformationDWORD(L"FileSystems-ReFs-Enabled",
                                                  &Enabled)) && Enabled;
}

static void LoadFileSystems(void)
{
    int i;

    /* the first one with a name wins, so ours can't be replaced */
    for (i = 0; i < (int)ARRAYSIZE(OwnFileSystems); i++) {
        AddFileSystem(&OwnFileSystems[i]);
    }
    if (WindowsHasReFS()) {
        AddFileSystem(&ReFS);
    }
    ReadFileSystems(KEY_WOW64_64KEY);
    ReadFileSystems(KEY_WOW64_32KEY);
    /* the last one, a later version of the driver could add itself */
    if (BtrfsAvailable()) {
        AddFileSystem(&Btrfs);
    }
}

/*
 * volumes
 */

/* Name is an NT path */
static HANDLE OpenVolume(PCWSTR Name)
{
    WCHAR Path[MAX_PATH + 32];

    if (wcsncmp(Name, L"\\??\\", 4) == 0) {
        swprintf(Path, ARRAYSIZE(Path), L"\\\\.\\%ls", Name + 4);
    } else {
        swprintf(Path, ARRAYSIZE(Path), L"\\\\?\\GLOBALROOT%ls", Name);
    }

    /* no access is needed for the ioctls, and nothing gets mounted */
    return CreateFileW(Path, FILE_READ_ATTRIBUTES,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_EXISTING, 0, NULL);
}

static BOOL Query(HANDLE Handle, DWORD Code, PVOID Out, DWORD Size)
{
    DWORD Bytes;

    return Handle != INVALID_HANDLE_VALUE &&
           DeviceIoControl(Handle, Code, NULL, 0, Out, Size, &Bytes, NULL);
}

/* TRUE for the volume with the boot files, it can have an ordinary type */
static BOOL IsBootVolume(PCWSTR Name)
{
    WCHAR   Device[MAX_PATH], Boot[MAX_PATH];
    HKEY    Key;
    BOOL    Found = FALSE;

    if (wcsncmp(Name, L"\\??\\", 4) != 0) {
        lstrcpynW(Device, Name, MAX_PATH);
    } else if (!QueryDosDeviceW(Name + 4, Device, MAX_PATH)) {
        return FALSE;
    }

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup", 0,
                      KEY_READ, &Key) == ERROR_SUCCESS) {
        Found = ReadString(Key, L"SystemPartition", Boot, MAX_PATH) &&
                lstrcmpiW(Device, Boot) == 0;
        RegCloseKey(Key);
    }
    return Found;
}

/* TRUE for the volumes Windows needs to start or to repair itself */
static BOOL IsSystemVolume(PCWSTR Name)
{
    static const GUID Types[] = {
        /* EFI system partition */
        {0xC12A7328, 0xF81F, 0x11D2,
            {0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B}},
        /* Microsoft reserved partition */
        {0xE3C9E316, 0x0B5C, 0x4DB8,
            {0x81, 0x7D, 0xF9, 0x2D, 0xF0, 0x02, 0x15, 0xAE}},
        /* Windows recovery environment */
        {0xDE94BBA4, 0x06D1, 0x4D40,
            {0xA1, 0x6A, 0xBF, 0xD5, 0x01, 0x79, 0xD6, 0xAC}}
    };
    WCHAR                       Windows[] = L"\\??\\C:";
    WCHAR                       Directory[MAX_PATH];
    STORAGE_DEVICE_NUMBER       a, b;
    PARTITION_INFORMATION_EX    Info;
    HANDLE                      Handle, WindowsHandle;
    BOOL                        System = FALSE;
    int                         i;

    Handle = OpenVolume(Name);

    if (GetSystemWindowsDirectoryW(Directory, MAX_PATH)) {
        Windows[4] = Directory[0];
        System = lstrcmpiW(Name, Windows) == 0;
        WindowsHandle = OpenVolume(Windows);
        if (Query(Handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, &a, sizeof(a)) &&
            Query(WindowsHandle, IOCTL_STORAGE_GET_DEVICE_NUMBER,
                  &b, sizeof(b)) &&
            a.DeviceType == b.DeviceType && a.DeviceNumber == b.DeviceNumber &&
            a.PartitionNumber == b.PartitionNumber) {
            System = TRUE;
        }
        if (WindowsHandle != INVALID_HANDLE_VALUE) {
            CloseHandle(WindowsHandle);
        }
    }

    if (IsBootVolume(Name)) {
        System = TRUE;
    }

    if (Query(Handle, IOCTL_DISK_GET_PARTITION_INFO_EX, &Info, sizeof(Info))) {
        if (Info.PartitionStyle == PARTITION_STYLE_GPT) {
            for (i = 0; i < (int)ARRAYSIZE(Types); i++) {
                if (!memcmp(&Info.Gpt.PartitionType, &Types[i],
                            sizeof(GUID))) {
                    System = TRUE;
                }
            }
        } else if (Info.PartitionStyle == PARTITION_STYLE_MBR) {
            /* recovery partition and EFI system partition */
            if (Info.Mbr.PartitionType == 0x27 ||
                Info.Mbr.PartitionType == 0xEF) {
                System = TRUE;
            }
        }
    }

    if (Handle != INVALID_HANDLE_VALUE) {
        CloseHandle(Handle);
    }

    return System;
}

/* TRUE for a local drive that is a volume, and not one Windows needs */
static BOOL CanFormat(WCHAR Letter)
{
    WCHAR   Root[] = L"X:\\", Name[] = L"\\??\\X:", Device[MAX_PATH];
    UINT    Type;

    Root[0] = Name[4] = Letter;
    Type = GetDriveTypeW(Root);
    if (Type != DRIVE_FIXED && Type != DRIVE_REMOVABLE) {
        return FALSE;
    }
    /* a letter of the command subst is only another name for a directory */
    if (!QueryDosDeviceW(Name + 4, Device, MAX_PATH) ||
        wcsncmp(Device, L"\\??\\", 4) == 0) {
        return FALSE;
    }
    return !IsSystemVolume(Name);
}

/*
 * TRUE for a drive that can be taken out, like a USB disk. Those have the type
 * of a fixed drive, but Windows doesn't support ReFS on them and refuses to
 * mount it: https://support.microsoft.com/help/5130741
 */
static BOOL IsRemovable(WCHAR Letter)
{
    WCHAR                       Root[] = L"X:\\", Name[] = L"\\??\\X:";
    STORAGE_PROPERTY_QUERY      Property = {StorageDeviceProperty,
                                            PropertyStandardQuery};
    STORAGE_DEVICE_DESCRIPTOR   Device;
    HANDLE                      Handle;
    DWORD                       Bytes;
    BOOL                        Removable = FALSE;

    Root[0] = Name[4] = Letter;
    if (GetDriveTypeW(Root) == DRIVE_REMOVABLE) {
        return TRUE;
    }

    /* volumes on several disks don't answer */
    Handle = OpenVolume(Name);
    if (Handle != INVALID_HANDLE_VALUE) {
        if (DeviceIoControl(Handle, IOCTL_STORAGE_QUERY_PROPERTY,
                            &Property, sizeof(Property),
                            &Device, sizeof(Device), &Bytes, NULL) &&
            Bytes >= RTL_SIZEOF_THROUGH_FIELD(STORAGE_DEVICE_DESCRIPTOR,
                                              BusType)) {
            Removable = Device.RemovableMedia ||
                        Device.BusType == BusTypeUsb ||
                        Device.BusType == BusType1394 ||
                        Device.BusType == BusTypeSd ||
                        Device.BusType == BusTypeMmc;
        }
        CloseHandle(Handle);
    }
    return Removable;
}

static ULONGLONG VolumeSize(PCWSTR Name)
{
    PARTITION_INFORMATION_EX Info;
    ULONGLONG Size = 0;
    HANDLE Handle = OpenVolume(Name);

    if (Query(Handle, IOCTL_DISK_GET_PARTITION_INFO_EX, &Info, sizeof(Info))) {
        Size = (ULONGLONG)Info.PartitionLength.QuadPart;
    }
    if (Handle != INVALID_HANDLE_VALUE) {
        CloseHandle(Handle);
    }
    return Size;
}

static BOOL IsFileSystem(const FILESYSTEM *Fs, PCWSTR Name)
{
    return lstrcmpiW(Fs->Name, Name) == 0;
}

/*
 * TRUE if the volume is not too large for FAT or UDF, a cluster size of 0 is
 * for the largest one. Windows doesn't always refuse a larger volume: instead
 * of FAT it can create FAT32, and UDF then only has a part of the volume.
 */
static BOOL Fits(const FILESYSTEM *Fs, PCWSTR Name, ULONG ClusterSize)
{
    DISK_GEOMETRY   Geometry;
    ULONGLONG       Size, Max;
    HANDLE          Handle;
    BOOL            Udf = IsFileSystem(Fs, L"UDF");

    if (!Udf && !IsFileSystem(Fs, L"FAT")) {
        return TRUE;
    }

    Handle = OpenVolume(Name);
    if (!Query(Handle, IOCTL_DISK_GET_DRIVE_GEOMETRY,
               &Geometry, sizeof(Geometry))) {
        Geometry.BytesPerSector = 512;
    }
    if (Handle != INVALID_HANDLE_VALUE) {
        CloseHandle(Handle);
    }

    if (Udf) {
        Max = (ULONGLONG)MAXDWORD * Geometry.BytesPerSector;
    } else {
        if (ClusterSize == 0) {
            ClusterSize = Geometry.BytesPerSector > 512 ? 256 * KB : 64 * KB;
        }
        Max = (ULONGLONG)FAT_MAX_CLUSTERS * ClusterSize;
    }
    Size = VolumeSize(Name);
    return Size && Size <= Max;
}

/* TRUE if the filesystem can be used for the drive, 0 is without a letter */
static BOOL CanUse(const FILESYSTEM *Fs, WCHAR Letter)
{
    WCHAR Name[] = L"\\??\\X:";

    if (Fs->Library[0] || Fs->Function) {
        return TRUE;
    }
    /* Windows can only format volumes that have a drive letter */
    if (Letter == 0) {
        return FALSE;
    }
    if (IsFileSystem(Fs, ReFS.Name)) {
        return !IsRemovable(Letter);
    }
    Name[4] = Letter;
    return Fits(Fs, Name, 0);
}

static BOOL ReadVolume(PCWSTR Root, PWSTR VolumeLabel, PWSTR Type)
{
    if (!GetVolumeInformationW(Root, VolumeLabel, VolumeLabel ? MAX_PATH : 0,
                               NULL, NULL, NULL, Type, MAX_PATH)) {
        return FALSE;
    }
    if (lstrcmpiW(Type, L"NTFS") == 0 && BtrfsIsMounted(Root)) {
        lstrcpyW(Type, Btrfs.Name);
    }
    return TRUE;
}

/* size, filesystem and label, like "64 GB exFAT, Backup" */
static void DescribeVolume(WCHAR Letter, PCWSTR Name, PWSTR Text, size_t Count)
{
    WCHAR       Root[] = L"X:\\";
    WCHAR       VolumeLabel[MAX_PATH] = L"", Type[MAX_PATH] = L"";
    WCHAR       SizeText[32] = L"";
    ULONGLONG   Size = VolumeSize(Name) / MB;

    if (Size >= 10 * KB) {
        swprintf(SizeText, ARRAYSIZE(SizeText), Str(IDS_SIZE_GB), Size / KB);
    } else if (Size) {
        swprintf(SizeText, ARRAYSIZE(SizeText), Str(IDS_SIZE_MB), Size);
    }

    if (Letter) {
        Root[0] = Letter;
        if (!ReadVolume(Root, VolumeLabel, Type)) {
            lstrcpynW(Type, Str(IDS_NOT_FORMATTED), MAX_PATH);
        }
    }
    swprintf(Text, Count, L"%ls%.32ls%ls%.32ls", SizeText, Type,
             VolumeLabel[0] ? L", " : L"", VolumeLabel);
}

static void FillDrives(HWND List)
{
    WCHAR   Letter, Root[] = L"X:\\";
    PCWSTR  Short;
    DWORD   Drives = GetLogicalDrives();
    int     Index, Selected = -1;

    ComboBox_ResetContent(List);

    if (DevicePath[0]) {
        Short = wcsrchr(DevicePath, L'\\') + 1;
        Index = (int)SendMessageW(List, CB_ADDSTRING, 0, (LPARAM)Short);
        ComboBox_SetItemData(List, Index, 0);
        Selected = Index;
    }

    for (Letter = L'A'; Letter <= L'Z'; Letter++) {
        if (!(Drives & (1u << (Letter - L'A'))) || !CanFormat(Letter)) {
            continue;
        }
        Root[0] = Letter;
        Index = (int)SendMessageW(List, CB_ADDSTRING, 0, (LPARAM)Root);
        ComboBox_SetItemData(List, Index, Letter);
        if (Letter == FirstLetter) {
            Selected = Index;
        }
    }

    ComboBox_SetCurSel(List, Selected);
}

/*
 * the confirmed volume
 *
 * A drive letter can get another volume at any time. So the volume is used
 * with the name of its device, and a handle is kept open: Windows can't give
 * this name to another device before the handle is closed, and the handle
 * stops working when the device is removed.
 */

/* counts the changes of a card in its reader, not all devices support it */
static DWORD MediaChanges(DWORD *Count)
{
    DWORD Bytes;

    *Count = 0;
    return DeviceIoControl(Target, IOCTL_STORAGE_CHECK_VERIFY2, NULL, 0,
                           Count, sizeof(*Count), &Bytes, NULL) ?
           ERROR_SUCCESS : GetLastError();
}

static void ForgetVolume(void)
{
    if (Target != INVALID_HANDLE_VALUE) {
        CloseHandle(Target);
        Target = INVALID_HANDLE_VALUE;
    }
}

/* appends a text of the device to Text, without the spaces around it */
static void AddDeviceText(PWSTR Text, size_t Count, const BYTE *Data,
                          DWORD Size, DWORD Offset)
{
    size_t Length = wcslen(Text), Start;

    if (Offset == 0) {
        return;
    }
    if (Length && Length + 1 < Count) {
        Text[Length++] = L' ';
    }
    Start = Length;
    for (; Offset < Size && Data[Offset] && Length + 1 < Count; Offset++) {
        if (Data[Offset] > ' ' && Data[Offset] < 0x7F) {
            Text[Length++] = Data[Offset];
        } else if (Length > Start && Text[Length - 1] != L' ') {
            Text[Length++] = L' ';
        }
    }
    while (Length && Text[Length - 1] == L' ') {
        Length--;
    }
    Text[Length] = 0;
}

/* like "Samsung SSD 870 EVO", empty if the disk of Target doesn't tell it */
static void DiskModel(PWSTR Text, size_t Count)
{
    STORAGE_PROPERTY_QUERY  Property;
    union {
        STORAGE_DEVICE_DESCRIPTOR Device;
        BYTE Data[1024];
    } Out;
    DWORD Bytes;

    Text[0] = 0;
    memset(&Property, 0, sizeof(Property));
    Property.PropertyId = StorageDeviceProperty;
    Property.QueryType = PropertyStandardQuery;
    if (!DeviceIoControl(Target, IOCTL_STORAGE_QUERY_PROPERTY,
                         &Property, sizeof(Property), &Out, sizeof(Out),
                         &Bytes, NULL) ||
        Bytes < offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties)) {
        return;
    }

    AddDeviceText(Text, Count, Out.Data, Bytes, Out.Device.VendorIdOffset);
    /* the type of the connection, not a manufacturer */
    if (lstrcmpiW(Text, L"ATA") == 0 || lstrcmpiW(Text, L"NVMe") == 0) {
        Text[0] = 0;
    }
    AddDeviceText(Text, Count, Out.Data, Bytes, Out.Device.ProductIdOffset);
}

/*
 * TRUE for a disk that only takes space for what is written, like most virtual
 * disks. Windows 11 and Server 2025 refuse a full format with NTFS and ReFS
 * on those.
 */
static BOOL IsThin(void)
{
    STORAGE_PROPERTY_QUERY              Property;
    DEVICE_LB_PROVISIONING_DESCRIPTOR   Out;
    DWORD                               Bytes;

    memset(&Property, 0, sizeof(Property));
    Property.PropertyId = StorageDeviceLBProvisioningProperty;
    Property.QueryType = PropertyStandardQuery;
    memset(&Out, 0, sizeof(Out));
    return DeviceIoControl(Target, IOCTL_STORAGE_QUERY_PROPERTY,
                           &Property, sizeof(Property), &Out, sizeof(Out),
                           &Bytes, NULL) && Out.ThinProvisioningEnabled;
}

/* sets Volume and VolumeLetter */
static BOOL RememberVolume(WCHAR Letter)
{
    WCHAR Drive[] = L"X:";

    ForgetVolume();

    VolumeLetter = Letter;
    Drive[0] = Letter;
    if (Letter == 0) {
        lstrcpynW(Volume, DevicePath, ARRAYSIZE(Volume));
    } else if (!QueryDosDeviceW(Drive, Volume, ARRAYSIZE(Volume))) {
        return FALSE;
    }

    Target = OpenVolume(Volume);
    if (Target == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    TargetMediaError = MediaChanges(&TargetMedia);
    return TRUE;
}

/* ERROR_MEDIA_CHANGED if it is not the volume of RememberVolume any more */
static DWORD CheckVolume(void)
{
    WCHAR                   Drive[] = L"X:", Device[MAX_PATH];
    STORAGE_DEVICE_NUMBER   Number;
    DWORD                   Media;

    if (VolumeLetter) {
        Drive[0] = VolumeLetter;
        if (!QueryDosDeviceW(Drive, Device, ARRAYSIZE(Device)) ||
            lstrcmpiW(Device, Volume) != 0) {
            return ERROR_MEDIA_CHANGED;
        }
    }

    /* volumes on several disks have no number, but they still answer */
    if (!Query(Target, IOCTL_STORAGE_GET_DEVICE_NUMBER,
               &Number, sizeof(Number))) {
        switch (GetLastError()) {
        case ERROR_INVALID_FUNCTION:
        case ERROR_NOT_SUPPORTED:
        case ERROR_INVALID_PARAMETER:
            break;
        default:
            return ERROR_MEDIA_CHANGED;
        }
    }

    if (MediaChanges(&Media) != TargetMediaError || Media != TargetMedia) {
        return ERROR_MEDIA_CHANGED;
    }
    return ERROR_SUCCESS;
}

/*
 * format with the function in Windows
 */

/* the commands of the callback, not documented by Microsoft */
#define FCC_PROGRESS                    0
#define FCC_INCOMPATIBLE_FILE_SYSTEM    3
#define FCC_ACCESS_DENIED               6
#define FCC_MEDIA_WRITE_PROTECTED       7
#define FCC_VOLUME_IN_USE               8
#define FCC_DONE                        11
#define FCC_BAD_LABEL                   12
#define FCC_CLUSTER_SIZE_TOO_SMALL      16
#define FCC_CLUSTER_SIZE_TOO_BIG        17
#define FCC_VOLUME_TOO_SMALL            18
#define FCC_VOLUME_TOO_BIG              19
#define FCC_NO_MEDIA_IN_DRIVE           20
#define FCC_NOT_ALIGNED                 37

typedef BOOLEAN (WINAPI *FMIFS_CALLBACK)(int Command, ULONG Action,
                                         PVOID Data);
typedef VOID (WINAPI *FMIFS_FORMATEX)(PWSTR DriveRoot, MEDIA_TYPE MediaType,
                                      PWSTR FileSystem, PWSTR Label,
                                      BOOL Quick, ULONG BlockSize,
                                      FMIFS_CALLBACK Callback);

/* the callback has no context parameter */
static DWORD FmifsError;

static BOOLEAN WINAPI FmifsCallback(int Command, ULONG Action, PVOID Data)
{
    DWORD rc = ERROR_SUCCESS;

    UNREFERENCED_PARAMETER(Action);

    switch (Command) {
    case FCC_PROGRESS:
        return (BOOLEAN)Request.Progress(Request.Context, *(PULONG)Data);
    case FCC_DONE:
        if (*(PBOOLEAN)Data) {
            FmifsError = ERROR_SUCCESS;
        } else if (Cancelled) {
            FmifsError = ERROR_CANCELLED;
        }
        return TRUE;
    case FCC_INCOMPATIBLE_FILE_SYSTEM:
        rc = ERROR_UNRECOGNIZED_VOLUME;
        break;
    case FCC_ACCESS_DENIED:
    case FCC_VOLUME_IN_USE:
        rc = ERROR_ACCESS_DENIED;
        break;
    case FCC_MEDIA_WRITE_PROTECTED:
        rc = ERROR_WRITE_PROTECT;
        break;
    case FCC_BAD_LABEL:
        rc = ERROR_INVALID_NAME;
        break;
    case FCC_CLUSTER_SIZE_TOO_SMALL:
    case FCC_CLUSTER_SIZE_TOO_BIG:
        rc = ERROR_INVALID_PARAMETER;
        break;
    case FCC_VOLUME_TOO_SMALL:
        rc = ERROR_DISK_FULL;
        break;
    case FCC_VOLUME_TOO_BIG:
        rc = ERROR_NOT_SUPPORTED;
        break;
    case FCC_NO_MEDIA_IN_DRIVE:
        rc = ERROR_NOT_READY;
        break;
    case FCC_NOT_ALIGNED:
        rc = ERROR_OFFSET_ALIGNMENT_VIOLATION;
        break;
    }

    /* keep the reason, FCC_DONE only says that it failed */
    if (rc) {
        FmifsError = rc;
    }
    return TRUE;
}

/*
 * reads what the format command prints, like "\r10 percent completed." in the
 * language of Windows. Number is the one at the start of the line, or -1.
 */
static void ReadProgress(HANDLE Pipe, int *Number)
{
    char    Text[256];
    DWORD   Bytes, i;

    while (PeekNamedPipe(Pipe, NULL, 0, NULL, &Bytes, NULL) && Bytes &&
           ReadFile(Pipe, Text, sizeof(Text), &Bytes, NULL)) {
        for (i = 0; i < Bytes; i++) {
            if (Text[i] == '\r' || Text[i] == '\n') {
                *Number = 0;
            } else if (*Number >= 0 && Text[i] >= '0' && Text[i] <= '9') {
                *Number = *Number * 10 + (Text[i] - '0');
                if (*Number > 100) {
                    *Number = -1;
                }
            } else if (*Number != 0 || Text[i] != ' ') {
                /* not the start of a size like "5.8 GB" */
                if (*Number > 0 && (Text[i] == ' ' || Text[i] == '%')) {
                    Request.Progress(Request.Context, *Number);
                }
                *Number = -1;
            }
        }
    }
}

static DWORD FormatWithCommand(void)
{
    WCHAR               Path[MAX_PATH], Command[MAX_PATH + 64];
    WCHAR               Root[] = L"X:\\";
    SECURITY_ATTRIBUTES Inherit = {sizeof(Inherit), NULL, TRUE};
    STARTUPINFOW        Startup = {sizeof(Startup)};
    PROCESS_INFORMATION Process = {0};
    HANDLE              Read, Write;
    DWORD               rc, Code = 1;
    int                 Number = -1;

    if (!GetSystemDirectoryW(Path, MAX_PATH - 16)) {
        return GetLastError();
    }
    lstrcatW(Path, L"\\format.com");
    /* the label is set afterwards, there is no way to quote all characters */
    swprintf(Command, ARRAYSIZE(Command),
             L"\"%ls\" %lc: /FS:ReFS /V:ReFS /Y%ls", Path, VolumeLetter,
             Request.Flags & VOLFMT_QUICK ? L" /Q" : L"");
    if (Request.BlockSize) {
        swprintf(Command + wcslen(Command), 16, L" /A:%luK",
                 Request.BlockSize / KB);
    }

    if (!CreatePipe(&Read, &Write, &Inherit, 0)) {
        return GetLastError();
    }
    SetHandleInformation(Read, HANDLE_FLAG_INHERIT, 0);
    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdOutput = Startup.hStdError = Write;

    /* it only takes the drive letter, so look at the last moment */
    rc = CheckVolume();
    if (rc == ERROR_SUCCESS &&
        !CreateProcessW(Path, Command, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, NULL, &Startup, &Process)) {
        rc = GetLastError();
    }
    CloseHandle(Write);
    if (rc) {
        CloseHandle(Read);
        return rc;
    }

    while (WaitForSingleObject(Process.hProcess, 200) == WAIT_TIMEOUT) {
        ReadProgress(Read, &Number);
        if (Cancelled) {
            TerminateProcess(Process.hProcess, 1);
            WaitForSingleObject(Process.hProcess, INFINITE);
            rc = ERROR_CANCELLED;
            break;
        }
    }
    GetExitCodeProcess(Process.hProcess, &Code);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    CloseHandle(Read);

    if (rc == ERROR_SUCCESS && Code != 0) {
        /* Windows 11 needs a little more than 1 GB, Server 2022 less */
        rc = VolumeSize(Volume) < 1100ULL * MB ? ERROR_DISK_FULL :
             ERROR_GEN_FAILURE;
    }
    if (rc == ERROR_SUCCESS) {
        Root[0] = VolumeLetter;
        if (!SetVolumeLabelW(Root, Label[0] ? Label : NULL)) {
            rc = GetLastError();
        }
    }
    return rc;
}

/*
 * Windows formats the volume without a label if it is not valid. So look at it
 * before anything is written.
 */
static DWORD CheckLabel(void)
{
    PCWSTR p;

    if (IsFileSystem(FileSystem, L"FAT")) {
        return Fat32CheckLabel(Label);
    }
    if (IsFileSystem(FileSystem, L"UDF")) {
        for (p = Label; *p; p++) {
            if (*p < L' ' || *p == L'/' || *p == L'\\') {
                return ERROR_INVALID_NAME;
            }
        }
    }
    return ERROR_SUCCESS;
}

static DWORD FormatWithWindows(void)
{
    WCHAR           Path[MAX_PATH], Root[] = L"X:\\";
    FMIFS_FORMATEX  Format;
    HMODULE         Module;
    VOLUME          Access;
    DWORD           rc;

    if (!Fits(FileSystem, Volume, Request.BlockSize)) {
        return ERROR_NOT_SUPPORTED;
    }
    rc = CheckLabel();
    if (rc) {
        return rc;
    }

    /*
     * Windows can't be told if it may dismount a volume that is in use. Find
     * out here, this also closes the open files with VOLFMT_FORCE.
     */
    rc = VolumeAcquire(&Request, &Access);
    if (rc) {
        return rc;
    }
    rc = BtrfsRemove(&Access);
    VolumeRelease(&Request, &Access);
    if (rc) {
        return rc;
    }

    if (IsFileSystem(FileSystem, ReFS.Name)) {
        return FormatWithCommand();
    }

    if (!GetSystemDirectoryW(Path, MAX_PATH - 16)) {
        return GetLastError();
    }
    lstrcatW(Path, L"\\fmifs.dll");
    Module = LoadLibraryW(Path);
    if (Module == NULL) {
        return GetLastError();
    }

    Format = (FMIFS_FORMATEX)(void *)GetProcAddress(Module, "FormatEx");
    if (Format) {
        MEDIA_TYPE Type;

        Root[0] = VolumeLetter;
        Type = GetDriveTypeW(Root) == DRIVE_REMOVABLE ?
               RemovableMedia : FixedMedia;
        /* it only takes the drive letter, so look at the last moment */
        FmifsError = CheckVolume();
        if (FmifsError == ERROR_SUCCESS) {
            FmifsError = ERROR_GEN_FAILURE;
            Format(Root, Type, (PWSTR)FileSystem->Name, Label,
                   (Request.Flags & VOLFMT_QUICK) != 0,
                   Request.BlockSize, FmifsCallback);
        }
    } else {
        FmifsError = ERROR_PROC_NOT_FOUND;
    }
    FreeLibrary(Module);

    return FmifsError;
}

static DWORD FormatWithLibrary(void)
{
    VOLFMT_FUNCTION Format;
    HMODULE         Module;
    DWORD           rc;

    /* only a full path, so that it is clear which file is loaded */
    if (FileSystem->Library[0] == 0 || FileSystem->Library[1] != L':' ||
        FileSystem->Library[2] != L'\\') {
        return ERROR_BAD_PATHNAME;
    }
    Module = LoadLibraryExW(FileSystem->Library, NULL,
                            LOAD_WITH_ALTERED_SEARCH_PATH);
    if (Module == NULL) {
        return GetLastError();
    }

    Format = (VOLFMT_FUNCTION)(void *)GetProcAddress(Module, "FormatVolume");
    rc = Format ? Format(&Request) : ERROR_PROC_NOT_FOUND;
    FreeLibrary(Module);

    return rc;
}

static BOOL CALLBACK FormatProgress(PVOID Context, ULONG Percent)
{
    UNREFERENCED_PARAMETER(Context);

    PostMessageW(Dialog, WM_FORMAT_PROGRESS, Percent, 0);
    return !Cancelled;
}

/* the systems a filesystem is for expect their own type of partition */
static VOLUME_KEEP KeepType(const FILESYSTEM *Fs)
{
    if (Fs->Library[0] == 0 || IsFileSystem(Fs, L"FATX") ||
        IsFileSystem(Fs, L"XTAF")) {
        return VOLUME_KEEP_NONE;
    }
    if (wcsncmp(Fs->Name, L"APFS", 4) == 0 ||
        wcsncmp(Fs->Name, L"HFS", 3) == 0) {
        return VOLUME_KEEP_APPLE;
    }
    return VOLUME_KEEP_LINUX;
}

static DWORD WINAPI FormatThread(LPVOID Parameter)
{
    DWORD rc;

    UNREFERENCED_PARAMETER(Parameter);

    /* a full format takes hours, the display can still be turned off */
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);

    /* the user can have taken any time to answer */
    rc = CheckVolume();
    if (rc) {
        /* nothing has been written */
    } else if (FileSystem->Function) {
        rc = FileSystem->Function(&Request);
    } else if (FileSystem->Library[0]) {
        rc = FormatWithLibrary();
    } else {
        rc = FormatWithWindows();
        if (rc == ERROR_GEN_FAILURE && !(Request.Flags & VOLFMT_QUICK) &&
            IsThin()) {
            rc = ERROR_INVALID_FLAGS;
        }
    }

    /*
     * Otherwise a former Mac or Linux partition loses its drive letter.
     * WinBtrfs doesn't look at the type.
     */
    if (rc == ERROR_SUCCESS && FileSystem->Function != BtrfsFormatVolume) {
        VolumeSetType(Volume, FileSystem->Function ? 0x0C :
                              IsFileSystem(FileSystem, L"FAT") ? 0x0E : 0x07,
                      KeepType(FileSystem));
    }

    SetThreadExecutionState(ES_CONTINUOUS);
    PostMessageW(Dialog, WM_FORMAT_DONE, rc, 0);

    return 0;
}

/*
 * dialog
 */

static int Message(UINT Type, PCWSTR Text)
{
    return MessageBoxW(Dialog, Text, L"VolFormat", Type);
}

static void EnableControls(BOOL Enable)
{
    static const int Ids[] = {IDC_DRIVE, IDC_FS, IDC_BLOCK, IDC_LABEL,
                              IDC_QUICK, IDOK};
    int i;

    for (i = 0; i < (int)ARRAYSIZE(Ids); i++) {
        EnableWindow(GetDlgItem(Dialog, Ids[i]), Enable);
    }
    SetDlgItemTextW(Dialog, IDCANCEL, Str(Enable ? IDS_CLOSE : IDS_CANCEL));
}

/* add a line to the text box */
static void Log(PCWSTR Format, ...)
{
    HWND    Box = GetDlgItem(Dialog, IDC_LOG);
    WCHAR   Text[512];
    va_list List;
    int     Length;

    va_start(List, Format);
    vswprintf(Text, ARRAYSIZE(Text) - 2, Format, List);
    va_end(List);
    Text[ARRAYSIZE(Text) - 3] = 0;
    lstrcatW(Text, L"\r\n");

    Length = GetWindowTextLengthW(Box);
    SendMessageW(Box, EM_SETSEL, Length, Length);
    SendMessageW(Box, EM_REPLACESEL, FALSE, (LPARAM)Text);
}

static WCHAR SelectedLetter(void)
{
    HWND List = GetDlgItem(Dialog, IDC_DRIVE);
    int Index = ComboBox_GetCurSel(List);

    return Index < 0 ? 0 : (WCHAR)ComboBox_GetItemData(List, Index);
}

/* the NT path of the selected drive */
static void GetVolumeName(PWSTR Name, int Count)
{
    WCHAR Letter = SelectedLetter();

    if (Letter) {
        swprintf(Name, Count, L"\\??\\%lc:", Letter);
    } else {
        lstrcpynW(Name, DevicePath, Count);
    }
}

static const FILESYSTEM *SelectedFileSystem(void)
{
    HWND List = GetDlgItem(Dialog, IDC_FS);
    int Index = ComboBox_GetCurSel(List);

    return Index < 0 ? NULL :
           &FileSystems[ComboBox_GetItemData(List, Index)];
}

/* show the options of the selected filesystem */
static void OnSelectFileSystem(void)
{
    const FILESYSTEM *Fs = SelectedFileSystem();
    HWND List = GetDlgItem(Dialog, IDC_BLOCK);
    WCHAR Text[32];
    int i;

    ComboBox_ResetContent(List);
    SendMessageW(List, CB_ADDSTRING, 0, (LPARAM)Str(IDS_DEFAULT));
    ComboBox_SetItemData(List, 0, 0);
    for (i = 0; Fs && Fs->BlockSizes[i]; i++) {
        swprintf(Text, ARRAYSIZE(Text), Str(IDS_BYTES), Fs->BlockSizes[i]);
        SendMessageW(List, CB_ADDSTRING, 0, (LPARAM)Text);
        ComboBox_SetItemData(List, i + 1, Fs->BlockSizes[i]);
    }
    ComboBox_SetCurSel(List, 0);

    if (Fs) {
        SendDlgItemMessageW(Dialog, IDC_LABEL, EM_LIMITTEXT, Fs->LabelMax, 0);
    }
}

static void ShowInfo(void)
{
    WCHAR Name[MAX_PATH], Text[160] = L"";

    if (ComboBox_GetCurSel(GetDlgItem(Dialog, IDC_DRIVE)) >= 0) {
        GetVolumeName(Name, ARRAYSIZE(Name));
        DescribeVolume(SelectedLetter(), Name, Text, ARRAYSIZE(Text));
    }
    SetDlgItemTextW(Dialog, IDC_INFO, Text);
}

static void OnSelectDrive(void)
{
    HWND List = GetDlgItem(Dialog, IDC_FS);
    WCHAR Root[] = L"X:\\", Current[MAX_PATH] = L"";
    int i, Index, Selected = 0;

    ShowInfo();

    /* start with the filesystem that is on it now */
    if (SelectedLetter()) {
        Root[0] = SelectedLetter();
        ReadVolume(Root, NULL, Current);
    }

    ComboBox_ResetContent(List);
    for (i = 0; i < FileSystemCount; i++) {
        if (CanUse(&FileSystems[i], SelectedLetter())) {
            Index = (int)SendMessageW(List, CB_ADDSTRING, 0,
                                      (LPARAM)FileSystems[i].Name);
            ComboBox_SetItemData(List, Index, i);
            if (lstrcmpiW(FileSystems[i].Name, Current) == 0) {
                Selected = Index;
            }
        }
    }
    ComboBox_SetCurSel(List, Selected);
    OnSelectFileSystem();
}

static void StartFormat(void)
{
    Cancelled = FALSE;
    EnableControls(FALSE);
    SendDlgItemMessageW(Dialog, IDC_PROGRESS, PBM_SETPOS, 0, 0);
    Log(Str(IDS_FORMATTING));

    Thread = CreateThread(NULL, 0, FormatThread, NULL, 0, NULL);
    if (Thread == NULL) {
        ForgetVolume();
        EnableControls(TRUE);
        Message(MB_OK | MB_ICONERROR, Str(IDS_NOT_STARTED));
    }
}

static void OnStart(void)
{
    WCHAR   Info[160], Name[MAX_PATH], Drive[MAX_PATH], Text[768];
    WCHAR   Model[128];
    HWND    Blocks = GetDlgItem(Dialog, IDC_BLOCK);
    WCHAR   Letter = SelectedLetter();
    int     Index;

    FileSystem = SelectedFileSystem();
    Index = ComboBox_GetCurSel(GetDlgItem(Dialog, IDC_DRIVE));
    if (Thread) {
        return;
    }
    if (Index < 0 || FileSystem == NULL) {
        Message(MB_OK | MB_ICONINFORMATION, Str(IDS_SELECT_DRIVE));
        return;
    }

    /* first, so that all that follows is about this volume or gets refused */
    if (!RememberVolume(Letter)) {
        Message(MB_OK | MB_ICONERROR, Str(IDS_NOT_OPENED));
        return;
    }
    GetVolumeName(Name, ARRAYSIZE(Name));
    if (Letter ? !CanFormat(Letter) : IsSystemVolume(Name)) {
        ForgetVolume();
        Message(MB_OK | MB_ICONERROR, Str(IDS_SYSTEM_VOLUME));
        return;
    }
    if (BtrfsIsDevice(Volume)) {
        ForgetVolume();
        Message(MB_OK | MB_ICONERROR, Str(IDS_BTRFS_MOUNTED));
        return;
    }
    if (!CanUse(FileSystem, Letter)) {
        ForgetVolume();
        Message(MB_OK | MB_ICONERROR, Str(IDS_NOT_USABLE));
        return;
    }

    /* describe it again, the media could have been changed */
    DescribeVolume(Letter, Name, Info, ARRAYSIZE(Info));
    DiskModel(Model, ARRAYSIZE(Model));
    lstrcpynW(Drive, Letter ? Name + 4 : Name, ARRAYSIZE(Drive));
    swprintf(Text, ARRAYSIZE(Text), Str(IDS_CONFIRM), Drive, Info, Model[0] ? L"\n" : L"", Model,
             FileSystem->Name);
    if (Message(MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2, Text) != IDYES) {
        ForgetVolume();
        return;
    }

    GetDlgItemTextW(Dialog, IDC_LABEL, Label, ARRAYSIZE(Label));

    memset(&Request, 0, sizeof(Request));
    Request.Size = sizeof(Request);
    Request.Volume = Volume;
    Request.FileSystem = FileSystem->Name;
    Request.Label = Label;
    Request.BlockSize = (ULONG)ComboBox_GetItemData(Blocks,
                                                    ComboBox_GetCurSel(Blocks));
    if (IsDlgButtonChecked(Dialog, IDC_QUICK) == BST_CHECKED) {
        Request.Flags |= VOLFMT_QUICK;
    }
    Request.Progress = FormatProgress;

    SetDlgItemTextW(Dialog, IDC_LOG, L"");
    Log(Str(IDS_LOG_DRIVE), Drive, Info);
    Log(Str(IDS_LOG_FS), FileSystem->Name);
    if (Request.BlockSize) {
        Log(Str(IDS_LOG_BLOCK), Request.BlockSize);
    }
    StartFormat();
}

/* reasons that the text of Windows doesn't explain */
static PCWSTR ErrorText(DWORD rc)
{
    switch (rc) {
    case ERROR_INVALID_PARAMETER:
        return Str(IDS_ERROR_BLOCK);
    case ERROR_DISK_FULL:
        return Str(IDS_ERROR_SMALL);
    case ERROR_NOT_SUPPORTED:
        return Str(IDS_ERROR_LARGE);
    case ERROR_OFFSET_ALIGNMENT_VIOLATION:
        return Str(IDS_ERROR_ALIGNMENT);
    case ERROR_GEN_FAILURE:
        return Str(IDS_ERROR_WINDOWS);
    case ERROR_INVALID_FLAGS:
        return Str(IDS_ERROR_QUICK);
    case ERROR_LABEL_TOO_LONG:
        return Str(IDS_ERROR_LABEL_LONG);
    case ERROR_INVALID_NAME:
        return Str(IDS_ERROR_LABEL);
    case ERROR_MEDIA_CHANGED:
        return Str(IDS_ERROR_CHANGED);
    }
    return NULL;
}

static void OnDone(DWORD rc)
{
    WCHAR Text[768], Error[256] = L"", Root[] = L"X:\\";

    CloseHandle(Thread);
    Thread = NULL;

    if (rc == ERROR_ACCESS_DENIED && !(Request.Flags & VOLFMT_FORCE)) {
        if (Message(MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2,
                    Str(IDS_IN_USE)) == IDYES) {
            Request.Flags |= VOLFMT_FORCE;
            StartFormat();
            return;
        }
        ForgetVolume();
        EnableControls(TRUE);
        Log(Str(IDS_LOG_IN_USE));
        return;
    }

    ForgetVolume();
    EnableControls(TRUE);
    SendDlgItemMessageW(Dialog, IDC_PROGRESS, PBM_SETPOS,
                        rc == ERROR_SUCCESS ? 100 : 0, 0);

    if (rc == ERROR_SUCCESS) {
        Log(Str(IDS_COMPLETE));
        Message(MB_OK | MB_ICONINFORMATION, Str(IDS_COMPLETE));
    } else if (rc == ERROR_CANCELLED) {
        Log(Str(IDS_CANCELLED));
    } else {
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS, NULL, rc, 0,
                       Error, ARRAYSIZE(Error), NULL);
        swprintf(Text, ARRAYSIZE(Text), Str(IDS_FAILED_WHY),
                 rc, ErrorText(rc) ? ErrorText(rc) : Error);
        Log(Str(IDS_FAILED), rc);
        Message(MB_OK | MB_ICONERROR, Text);
    }

    /* keep the same drive selected with its new name */
    FirstLetter = SelectedLetter();
    if (FirstLetter) {
        Root[0] = FirstLetter;
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, Root, NULL);
    }
    FillDrives(GetDlgItem(Dialog, IDC_DRIVE));
    ShowInfo();
}

/*
 * explanation of the filesystem under the cursor
 */

static PCWSTR TipText(const FILESYSTEM *Fs)
{
    int i;

    if (Fs->Description[0]) {
        return Fs->Description;
    }
    for (i = 0; i < (int)ARRAYSIZE(Tips); i++) {
        if (lstrcmpiW(Tips[i].Name, Fs->Name) == 0) {
            return Str(Tips[i].Id);
        }
    }
    return L"";
}

static void InitTipInfo(TTTOOLINFOW *Info)
{
    memset(Info, 0, sizeof(*Info));
    Info->cbSize = sizeof(*Info);
    Info->uFlags = TTF_TRACK | TTF_ABSOLUTE | TTF_TRANSPARENT;
    Info->hwnd = Dialog;
    Info->uId = 1;
}

static void HideTip(HWND List)
{
    TTTOOLINFOW Info;

    KillTimer(List, TIP_TIMER);
    TipItem = -1;
    if (TipVisible) {
        InitTipInfo(&Info);
        SendMessageW(Tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&Info);
        TipVisible = FALSE;
    }
}

/* on the right of the list, or on the left if there is no place */
static void ShowTip(HWND List)
{
    TTTOOLINFOW         Info;
    MONITORINFO         Monitor = {sizeof(Monitor)};
    RECT                Rect, Item, Size;
    const FILESYSTEM    *Fs;
    PCWSTR              Text;
    LRESULT             Index;
    int                 x, y;

    Index = SendDlgItemMessageW(Dialog, IDC_FS, CB_GETITEMDATA, TipItem, 0);
    if (Index < 0 || Index >= FileSystemCount) {
        return;
    }
    Fs = &FileSystems[Index];
    Text = TipText(Fs);
    if (Text[0] == 0 || !GetWindowRect(List, &Rect) ||
        SendMessageW(List, LB_GETITEMRECT, TipItem, (LPARAM)&Item) == LB_ERR) {
        return;
    }
    MapWindowPoints(List, NULL, (POINT *)&Item, 2);

    InitTipInfo(&Info);
    Info.lpszText = (PWSTR)Text;
    SendMessageW(Tip, TTM_SETTITLEW, TTI_NONE, (LPARAM)Fs->Name);
    SendMessageW(Tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&Info);
    x = Rect.right + 2;
    y = Item.top;
    SendMessageW(Tip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
    SendMessageW(Tip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&Info);
    TipVisible = TRUE;

    /* the size is only known now */
    GetWindowRect(Tip, &Size);
    if (GetMonitorInfoW(MonitorFromWindow(List, MONITOR_DEFAULTTONEAREST),
                        &Monitor)) {
        if (Size.right > Monitor.rcWork.right) {
            x = max(Rect.left - 2 - (Size.right - Size.left),
                    Monitor.rcWork.left);
        }
        if (Size.bottom > Monitor.rcWork.bottom) {
            y = Monitor.rcWork.bottom - (Size.bottom - Size.top);
        }
        SendMessageW(Tip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
    }
}

static int ItemUnderCursor(HWND List)
{
    RECT    Rect;
    POINT   Point;
    LRESULT Item;

    /* the open list gets all mouse messages, also those from outside */
    if (!IsWindowVisible(List) || !GetCursorPos(&Point) ||
        !ScreenToClient(List, &Point) || !GetClientRect(List, &Rect) ||
        !PtInRect(&Rect, Point)) {
        return -1;
    }
    Item = SendMessageW(List, LB_ITEMFROMPOINT, 0,
                        MAKELPARAM(Point.x, Point.y));
    return HIWORD(Item) ? -1 : LOWORD(Item);
}

/* the list that the combo box of the filesystems opens */
static LRESULT CALLBACK ListProc(HWND List, UINT Msg, WPARAM wParam,
                                 LPARAM lParam, UINT_PTR Id, DWORD_PTR Data)
{
    LRESULT Result;
    UINT    Delay = 400;
    int     Item;

    UNREFERENCED_PARAMETER(Data);

    if (Msg == WM_TIMER && wParam == TIP_TIMER) {
        KillTimer(List, TIP_TIMER);
        if (TipItem >= 0 && ItemUnderCursor(List) == TipItem) {
            ShowTip(List);
        }
        return 0;
    }
    if (Msg == WM_NCDESTROY) {
        RemoveWindowSubclass(List, ListProc, Id);
    }

    Result = DefSubclassProc(List, Msg, wParam, lParam);

    if (Msg == WM_MOUSEMOVE || Msg == WM_MOUSEWHEEL || Msg == WM_VSCROLL) {
        Item = ItemUnderCursor(List);
        if (Item != TipItem) {
            HideTip(List);
            TipItem = Item;
        }
        /* wait until the cursor has stopped */
        if (Item >= 0 && !TipVisible) {
            SystemParametersInfoW(SPI_GETMOUSEHOVERTIME, 0, &Delay, 0);
            SetTimer(List, TIP_TIMER, Delay, NULL);
        }
    }
    return Result;
}

static HWND FileSystemList(void)
{
    COMBOBOXINFO Info = {sizeof(Info)};

    return GetComboBoxInfo(GetDlgItem(Dialog, IDC_FS), &Info) ?
           Info.hwndList : NULL;
}

static void CreateTip(void)
{
    TTTOOLINFOW Info;
    HWND        List = FileSystemList();
    RECT        Width = {0, 0, 150, 0};

    Tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW,
                          NULL, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                          0, 0, 0, 0, Dialog, NULL, GetModuleHandleW(NULL),
                          NULL);
    if (Tip == NULL || List == NULL) {
        return;
    }
    MapDialogRect(Dialog, &Width);
    SendMessageW(Tip, WM_SETFONT, SendMessageW(Dialog, WM_GETFONT, 0, 0), 0);
    SendMessageW(Tip, TTM_SETMAXTIPWIDTH, 0, Width.right);
    InitTipInfo(&Info);
    Info.lpszText = L"";
    SendMessageW(Tip, TTM_ADDTOOLW, 0, (LPARAM)&Info);
    SetWindowSubclass(List, ListProc, 1, 0);
}

/* the dialog in VolFormat.rc has no text, it is the same for all languages */
static void SetTexts(void)
{
    static const int Texts[][2] = {
        {IDC_DRIVE_TEXT, IDS_DRIVE}, {IDC_FS_TEXT, IDS_FS},
        {IDC_BLOCK_TEXT, IDS_BLOCK}, {IDC_LABEL_TEXT, IDS_LABEL},
        {IDC_OPTIONS_TEXT, IDS_OPTIONS}, {IDC_QUICK, IDS_QUICK},
        {IDOK, IDS_START}, {IDCANCEL, IDS_CLOSE}
    };
    int i;

    for (i = 0; i < (int)ARRAYSIZE(Texts); i++) {
        SetDlgItemTextW(Dialog, Texts[i][0], Str(Texts[i][1]));
    }
}

static void OnInit(HWND hWnd)
{
    HICON Icon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_MAIN));

    Dialog = hWnd;
    SendMessageW(hWnd, WM_SETICON, ICON_BIG, (LPARAM)Icon);
    SendMessageW(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)Icon);

    SetTexts();
    CreateTip();
    LoadFileSystems();
    FillDrives(GetDlgItem(hWnd, IDC_DRIVE));
    CheckDlgButton(hWnd, IDC_QUICK, BST_CHECKED);
    OnSelectDrive();
}

/* the text box is read-only, but not disabled */
static INT_PTR LogColor(HDC Dc)
{
    SetTextColor(Dc, GetSysColor(COLOR_WINDOWTEXT));
    SetBkColor(Dc, GetSysColor(COLOR_WINDOW));
    return (INT_PTR)GetSysColorBrush(COLOR_WINDOW);
}

static INT_PTR CALLBACK DialogProc(HWND hWnd, UINT Msg, WPARAM wParam,
                                   LPARAM lParam)
{
    switch (Msg) {

    case WM_INITDIALOG:
        OnInit(hWnd);
        return TRUE;

    case WM_CTLCOLORSTATIC:
        if ((HWND)lParam == GetDlgItem(hWnd, IDC_LOG)) {
            return LogColor((HDC)wParam);
        }
        break;

    case WM_FORMAT_PROGRESS:
        SendDlgItemMessageW(hWnd, IDC_PROGRESS, PBM_SETPOS, wParam, 0);
        return TRUE;

    case WM_FORMAT_DONE:
        OnDone((DWORD)wParam);
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_DRIVE:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                OnSelectDrive();
            }
            return TRUE;
        case IDC_FS:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                OnSelectFileSystem();
            } else if (HIWORD(wParam) == CBN_CLOSEUP) {
                HideTip(FileSystemList());
            }
            return TRUE;
        case IDOK:
            OnStart();
            return TRUE;
        case IDCANCEL:
            if (Thread) {
                /* OnDone is called when the thread has stopped */
                InterlockedExchange(&Cancelled, TRUE);
                Log(Str(IDS_CANCELLING));
            } else {
                EndDialog(hWnd, 0);
            }
            return TRUE;
        }
        break;
    }

    return FALSE;
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE Previous, PWSTR CommandLine,
                    int Show)
{
    INITCOMMONCONTROLSEX Controls = {sizeof(Controls),
                                     ICC_PROGRESS_CLASS | ICC_BAR_CLASSES};
    WCHAR Letter, *End;

    UNREFERENCED_PARAMETER(Previous);
    UNREFERENCED_PARAMETER(Show);

    /* no message box for a card reader without a card */
    SetErrorMode(SEM_FAILCRITICALERRORS);

    while (*CommandLine == L' ' || *CommandLine == L'"') {
        CommandLine++;
    }
    if (*CommandLine == L'\\') {
        lstrcpynW(DevicePath, CommandLine, ARRAYSIZE(DevicePath));
        End = DevicePath + wcslen(DevicePath);
        while (End[-1] == L' ' || End[-1] == L'"') {
            *--End = 0;
        }
    } else if (*CommandLine && CommandLine[1] == L':') {
        Letter = (WCHAR)towupper(CommandLine[0]);
        if (Letter >= L'A' && Letter <= L'Z') {
            FirstLetter = Letter;
        }
    }

    if ((DevicePath[0] && IsSystemVolume(DevicePath)) ||
        (FirstLetter && !CanFormat(FirstLetter))) {
        Message(MB_OK | MB_ICONERROR, Str(IDS_REFUSED));
        return 1;
    }

    InitCommonControlsEx(&Controls);
    DialogBoxParamW(Instance, MAKEINTRESOURCEW(IDD_MAIN), NULL, DialogProc, 0);

    return 0;
}
