/*
 * defrag.c: lets "defrag X:" optimize the filesystems of all drivers.
 *
 * This is defrag.com in the system directory. No file of Windows is changed:
 * cmd and PowerShell prefer .com when "defrag" is typed without an extension.
 * defrag.exe, "Optimize Drives" and the scheduled task of Windows don't come
 * here.
 *
 * Scripts that optimize the disks of Windows do come here. So everything goes
 * to defrag.exe with the same command line, unless it is certain that all
 * volumes belong to a driver that is registered, see volopt.h. A doubt or an
 * error of any kind means defrag.exe.
 *
 * WinBtrfs registers nothing, but its driver can trim, see chkdsk/btrfs.h.
 */

#include <windows.h>
#include <winioctl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../sdk/volchk.h"
#include "../sdk/volopt.h"
#include "../chkdsk/driver.h"
#include "../chkdsk/btrfs.h"
#include "resource.h"

#define MAXIMUM_VOLUMES     26
#define COMMAND_LENGTH      32768

typedef struct _TARGET {
    WCHAR   Drive[3];               /* X: */
    DRIVER  Driver;
    BOOL    Conflict;               /* it looks like two filesystems */
    WCHAR   Other[NAME_LENGTH];     /* the second one */
} TARGET;

typedef struct _REQUEST {
    PCWSTR  Volumes[MAXIMUM_VOLUMES];
    int     Count;
    PCWSTR  Task;                   /* the value in the registry */
    WCHAR   Option;                 /* its letter */
    BOOL    Unavailable;            /* only defrag.exe can do this */
} REQUEST;

/* the texts are in src/lang/defrag */
static void Print(UINT Id, ...)
{
    HANDLE  Handle = GetStdHandle(STD_ERROR_HANDLE);
    WCHAR   Format[512], Text[1024];
    char    Bytes[3 * 1024];
    va_list List;
    DWORD   Written;
    int     Length;

    if (Handle == NULL || Handle == INVALID_HANDLE_VALUE ||
        !LoadStringW(GetModuleHandleW(NULL), Id, Format, ARRAYSIZE(Format))) {
        return;
    }
    va_start(List, Id);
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
 * processes
 */

/* Ctrl+C also reaches the other program, wait until it has stopped */
static BOOL WINAPI OnControl(DWORD Type)
{
    return Type == CTRL_C_EVENT || Type == CTRL_BREAK_EVENT;
}

/* Command is changed by CreateProcess. Returns an error code. */
static DWORD Run(PCWSTR Program, PWSTR Command, PDWORD ExitCode)
{
    STARTUPINFOW        Startup;
    PROCESS_INFORMATION Process;
    DWORD               rc = ERROR_SUCCESS;

    memset(&Startup, 0, sizeof(Startup));
    Startup.cb = sizeof(Startup);
    SetConsoleCtrlHandler(OnControl, TRUE);

    /* it has the same input and output, console and priority */
    if (!CreateProcessW(Program, Command, NULL, NULL, TRUE, 0, NULL, NULL,
                        &Startup, &Process)) {
        return GetLastError();
    }
    CloseHandle(Process.hThread);
    WaitForSingleObject(Process.hProcess, INFINITE);
    if (!GetExitCodeProcess(Process.hProcess, ExitCode)) {
        rc = GetLastError();
    }
    CloseHandle(Process.hProcess);
    return rc;
}

/* what follows the name of the program, with the spaces before it */
static PCWSTR Arguments(void)
{
    PCWSTR p = GetCommandLineW();
    BOOL   Quoted = FALSE;

    for (; *p && (Quoted || (*p != L' ' && *p != L'\t')); p++) {
        if (*p == L'"') {
            Quoted = !Quoted;
        }
    }
    return p;
}

static int RunWindows(void)
{
    static WCHAR    Command[COMMAND_LENGTH];
    WCHAR           Program[MAX_PATH + 16];
    DWORD           ExitCode = 1, rc;
#ifdef TEST_DEFRAG
    /* only for the tests, to see the command line */
    lstrcpyW(Program, TEST_DEFRAG);
#else
    UINT            Length = GetSystemDirectoryW(Program, MAX_PATH);

    if (Length == 0 || Length >= MAX_PATH) {
        Print(IDS_NO_DIRECTORY);
        return 1;
    }
    /* with the extension, otherwise this program would start itself */
    lstrcatW(Program, L"\\defrag.exe");
#endif

    if (wcslen(Arguments()) + 8 > COMMAND_LENGTH) {
        Print(IDS_TOO_LONG);
        return 1;
    }
    lstrcpyW(Command, L"defrag");
    lstrcatW(Command, Arguments());

    rc = Run(Program, Command, &ExitCode);
    if (rc) {
        Print(IDS_WINDOWS_FAILED, Program, rc);
        return 1;
    }
    return (int)ExitCode;
}

/*
 * command line
 */

static BOOL IsNumber(PCWSTR Text)
{
    return *Text && wcsspn(Text, L"0123456789") == wcslen(Text);
}

/* the options have a letter and a name, 0 for all others */
static WCHAR OptionLetter(PCWSTR Text)
{
    static const PCWSTR Names[] = {
        L"Analyze", L"BootOptimize", L"Defrag", L"GTierOptimize",
        L"HNormalPriority", L"IMaxRuntime", L"KSlabConsolidate", L"LRetrim",
        L"MultiThread", L"Optimize", L"TrackProgress", L"UPrintProgress",
        L"Verbose", L"XFreespaceConsolidate"
    };
    int i;

    for (i = 0; i < (int)ARRAYSIZE(Names); i++) {
        WCHAR Letter = Names[i][0];
        /* the letter is in front of a name that starts with another one */
        PCWSTR Name = Names[i][1] >= L'A' && Names[i][1] <= L'Z' ?
                      Names[i] + 1 : Names[i];

        if ((towupper(Text[0]) == Letter && Text[1] == 0) ||
            _wcsicmp(Text, Name) == 0) {
            return Letter;
        }
    }
    return 0;
}

/* FALSE for everything that is not fully understood */
static BOOL ReadRequest(int argc, wchar_t **argv, REQUEST *Request)
{
    int i, Tasks = 0;

    memset(Request, 0, sizeof(*Request));
    Request->Task = VOLOPT_BEST;
    Request->Option = L'O';

    for (i = 1; i < argc; i++) {
        PCWSTR Text = argv[i];

        if (Text[0] != L'/' && Text[0] != L'-') {
            if (Request->Count == MAXIMUM_VOLUMES) {
                return FALSE;
            }
            Request->Volumes[Request->Count++] = Text;
            continue;
        }
        switch (OptionLetter(Text + 1)) {
        case L'O':
            Tasks++;
            break;
        case L'A':
            Request->Task = VOLOPT_ANALYZE;
            Request->Option = L'A';
            Tasks++;
            break;
        case L'D':
            Request->Task = VOLOPT_DEFRAG;
            Request->Option = L'D';
            Tasks++;
            break;
        case L'L':
            Request->Task = VOLOPT_TRIM;
            Request->Option = L'L';
            Tasks++;
            break;
        case L'B':
        case L'G':
        case L'K':
        case L'T':
        case L'X':
            Request->Unavailable = TRUE;
            break;
        case L'H':      /* priority, output: these change nothing important */
        case L'U':
        case L'V':
            break;
        case L'M':
        case L'I':
            if (i + 1 < argc && IsNumber(argv[i + 1])) {
                i++;
            }
            break;
        default:        /* also /C and /E, these are about all volumes */
            return FALSE;
        }
    }
    if (Tasks > 1) {
        Request->Unavailable = TRUE;
    }
    return Request->Count > 0;
}

/*
 * volumes
 */

/* the drive letter of X:, X:\, a mounted folder or \\?\Volume{...}\ */
static BOOL FindDrive(PCWSTR Name, PWSTR Drive)
{
    WCHAR  Path[MAX_PATH + 2], Volume[64], Names[1024];
    PWSTR  p;
    DWORD  Length;

    if (((Name[0] >= L'A' && Name[0] <= L'Z') ||
         (Name[0] >= L'a' && Name[0] <= L'z')) && Name[1] == L':' &&
        (Name[2] == 0 || (Name[2] == L'\\' && Name[3] == 0))) {
        Drive[0] = towupper(Name[0]);
        Drive[1] = L':';
        Drive[2] = 0;
        return TRUE;
    }

    Length = (DWORD)wcslen(Name);
    if (Length < 3 || Length >= MAX_PATH) {
        return FALSE;
    }
    lstrcpyW(Path, Name);
    if (Path[Length - 1] != L'\\') {
        lstrcatW(Path, L"\\");
    }
    if (!GetVolumeNameForVolumeMountPointW(Path, Volume, ARRAYSIZE(Volume)) ||
        !GetVolumePathNamesForVolumeNameW(Volume, Names, ARRAYSIZE(Names),
                                          &Length)) {
        return FALSE;
    }
    for (p = Names; *p; p += wcslen(p) + 1) {
        if (p[1] == L':' && p[2] == L'\\' && p[3] == 0) {
            Drive[0] = towupper(p[0]);
            Drive[1] = L':';
            Drive[2] = 0;
            return TRUE;
        }
    }
    return FALSE;
}

/* TRUE only if the volume belongs to a driver that is registered */
static BOOL FindTarget(PCWSTR Name, TARGET *Target)
{
    static const PCWSTR Windows[] = {
        L"NTFS", L"ReFS", L"CSVFS", L"FAT32", L"FAT", L"exFAT", L"UDF", L"CDFS"
    };
    WCHAR       Root[] = L"?:\\", Path[] = L"\\??\\?:", System[MAX_PATH + 1];
    DRIVER      Found[2];
    const char  *Foreign;
    UINT        Type;
    HANDLE      Volume;
    int         Count, i;

    memset(Target, 0, sizeof(*Target));
    if (!FindDrive(Name, Target->Drive)) {
        return FALSE;
    }
    Root[0] = Path[4] = Target->Drive[0];

    Type = GetDriveTypeW(Root);
    if (Type != DRIVE_FIXED && Type != DRIVE_REMOVABLE) {
        return FALSE;
    }

    /* the disks of Windows are not even opened */
    if (GetVolumeInformationW(Root, NULL, 0, NULL, NULL, NULL, System,
                              ARRAYSIZE(System))) {
        for (i = 0; i < (int)ARRAYSIZE(Windows); i++) {
            if (lstrcmpiW(System, Windows[i]) == 0) {
                return FALSE;
            }
        }
    }

    if (FindDriver(Path, VOLOPT_PROGRAM, FALSE, Found, &Count, &Foreign) ||
        Foreign || Count == 0) {
        return FALSE;
    }
    if (Found[0].WinBtrfs) {
        if (BtrfsOpen(Path, &Volume)) {
            return FALSE;
        }
        CloseHandle(Volume);
    }
    Target->Driver = Found[0];
    if (Count > 1) {
        Target->Conflict = TRUE;
        lstrcpyW(Target->Other, Found[1].Name);
    }
    return TRUE;
}

/*
 * programs of the drivers
 */

static BOOL ReadArguments(const DRIVER *Driver, PCWSTR Value, PWSTR Text,
                          DWORD Count)
{
    WCHAR Key[ARRAYSIZE(VOLCHK_KEY) + 1 + NAME_LENGTH];
    HKEY  Handle;
    DWORD Size = Count * sizeof(WCHAR);
    LONG  rc;

    lstrcpyW(Key, VOLCHK_KEY L"\\");
    lstrcatW(Key, Driver->Name);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, Key, 0, KEY_READ | Driver->View,
                      &Handle)) {
        return FALSE;
    }
    rc = RegGetValueW(Handle, NULL, Value, RRF_RT_REG_SZ, NULL, Text, &Size);
    RegCloseKey(Handle);
    return rc == ERROR_SUCCESS && wcsstr(Text, L"%1") != NULL;
}

/*
 * Btrfs
 */

static int CompareNumbers(const void *a, const void *b)
{
    DWORD x = *(const DWORD *)a, y = *(const DWORD *)b;

    return x < y ? -1 : x > y;
}

/*
 * Takes the mutex of each disk, see volopt.h. FALSE if one of them is already
 * being optimized. All are released when this program ends.
 */
static BOOL LockDisks(PCWSTR Drive)
{
    union {
        VOLUME_DISK_EXTENTS Extents;
        BYTE                Data[1024];
    } Out;
    WCHAR   Path[16], Name[64];
    DWORD   Numbers[ARRAYSIZE(Out.Data) / sizeof(DISK_EXTENT)];
    DWORD   Count = 0, i, Bytes;
    HANDLE  Handle, Mutex;

    lstrcpyW(Path, L"\\\\.\\");
    lstrcatW(Path, Drive);
    Handle = CreateFileW(Path, FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_EXISTING, 0, NULL);
    if (Handle != INVALID_HANDLE_VALUE) {
        if (DeviceIoControl(Handle, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL,
                            0, &Out, sizeof(Out), &Bytes, NULL)) {
            Count = min(Out.Extents.NumberOfDiskExtents, ARRAYSIZE(Numbers));
        }
        CloseHandle(Handle);
    }
    for (i = 0; i < Count; i++) {
        Numbers[i] = Out.Extents.Extents[i].DiskNumber;
    }
    qsort(Numbers, Count, sizeof(Numbers[0]), CompareNumbers);

    for (i = 0; i < Count || i == 0; i++) {
        if (i && Numbers[i] == Numbers[i - 1]) {
            continue;
        }
        if (Count) {
            swprintf(Name, ARRAYSIZE(Name), VOLOPT_MUTEX L"%lu", Numbers[i]);
        } else {
            lstrcpyW(Name, VOLOPT_MUTEX_NO_DISK);
        }
        Mutex = CreateMutexW(NULL, FALSE, Name);
        if (Mutex == NULL) {
            return FALSE;
        }
        Bytes = WaitForSingleObject(Mutex, 0);
        if (Bytes != WAIT_OBJECT_0 && Bytes != WAIT_ABANDONED) {
            return FALSE;
        }
    }
    return TRUE;
}

/* the driver can't defragment, and it can only analyze with a scrub */
static int RunBtrfs(const TARGET *Target, const REQUEST *Request)
{
    WCHAR   Path[] = L"\\??\\?:";
    HANDLE  Volume;
    DWORD   rc;
    int     Result = 1;

    if (Request->Unavailable) {
        Print(IDS_OPTIONS, Target->Drive, Target->Driver.Name);
        return 1;
    }
    if (Request->Option != L'L' && Request->Option != L'O') {
        Print(IDS_BTRFS_ONLY_TRIM, Target->Drive);
        return 1;
    }

    Path[4] = Target->Drive[0];
    rc = BtrfsOpen(Path, &Volume);
    if (rc) {
        Print(IDS_BTRFS_FAILED, Target->Drive, rc);
        return 1;
    }
    if (!BtrfsHasTrim(Volume)) {
        Print(IDS_BTRFS_NO_TRIM, Target->Drive);
        Result = Request->Option == L'L';
    } else if (!LockDisks(Target->Drive)) {
        Print(IDS_BTRFS_BUSY, Target->Drive);
    } else {
        rc = BtrfsTrim(Volume);
        if (rc == ERROR_NOT_READY) {
            Print(IDS_BTRFS_BUSY, Target->Drive);
        } else if (rc) {
            Print(IDS_BTRFS_FAILED, Target->Drive, rc);
        } else {
            Print(IDS_BTRFS_DONE, Target->Drive);
            Result = 0;
        }
    }
    CloseHandle(Volume);
    return Result;
}

static int RunDriver(const TARGET *Target, const REQUEST *Request)
{
    const DRIVER *Driver = &Target->Driver;
    WCHAR   Text[512], Command[MAX_PATH + 4 + 2 * ARRAYSIZE(Text)];
    PCWSTR  p;
    PWSTR   To;
    size_t  Length;
    DWORD   ExitCode = 1, rc;

    if (Target->Conflict) {
        Print(IDS_CONFLICT, Target->Drive, Driver->Name, Target->Other);
        return 1;
    }
    if (Driver->WinBtrfs) {
        return RunBtrfs(Target, Request);
    }
    if (Driver->File[0] == 0) {
        Print(IDS_NO_PROGRAM, Driver->Name,
              Target->Drive);
        return 1;
    }
    if (Request->Unavailable) {
        Print(IDS_OPTIONS, Target->Drive, Driver->Name);
        return 1;
    }
    if (!ReadArguments(Driver, Request->Task, Text, ARRAYSIZE(Text))) {
        Print(IDS_OPTION, Request->Option, Target->Drive, Driver->Name);
        return 1;
    }

    /* only a full path on a drive, so that it is clear which file is started */
    Length = wcslen(Driver->File);
    if (!((Driver->File[0] >= L'A' && Driver->File[0] <= L'Z') ||
          (Driver->File[0] >= L'a' && Driver->File[0] <= L'z')) ||
        Driver->File[1] != L':' || Driver->File[2] != L'\\' || Length < 8 ||
        wcschr(Driver->File, L'"') ||
        lstrcmpiW(Driver->File + Length - 4, L".exe") != 0) {
        Print(IDS_BAD_PATH, Driver->Name, Driver->File);
        return 1;
    }

    /* %1 has the same length as X: */
    lstrcpyW(Command, L"\"");
    lstrcatW(Command, Driver->File);
    lstrcatW(Command, L"\" ");
    To = Command + wcslen(Command);
    for (p = Text; *p; ) {
        if (p[0] == L'%' && p[1] == L'1') {
            *To++ = Target->Drive[0];
            *To++ = L':';
            p += 2;
        } else {
            *To++ = *p++;
        }
    }
    *To = 0;

    rc = Run(Driver->File, Command, &ExitCode);
    if (rc) {
        Print(IDS_NOT_STARTED, Driver->Name, rc, Driver->File);
        return 1;
    }
    return (int)ExitCode;
}

int wmain(int argc, wchar_t **argv)
{
    static TARGET   Targets[MAXIMUM_VOLUMES];
    REQUEST         Request;
    int             i, Count = 0, Result = 0, rc;

    /* a language that the console can show */
    SetThreadUILanguage(0);
#ifdef TEST_DEFRAG
    if (GetEnvironmentVariableW(L"TEST_FRENCH", NULL, 0)) {
        SetThreadUILanguage(MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH));
    }
#endif

    if (!ReadRequest(argc, argv, &Request)) {
        return RunWindows();
    }
    for (i = 0; i < Request.Count; i++) {
        if (FindTarget(Request.Volumes[i], &Targets[Count])) {
            Count++;
        }
    }
    if (Count < Request.Count) {
        if (Count) {
            Print(IDS_MIXED, Targets[0].Drive,
                  Targets[0].Driver.Name);
        }
        return RunWindows();
    }

    for (i = 0; i < Count; i++) {
        rc = RunDriver(&Targets[i], &Request);
        if (Result == 0) {
            Result = rc;
        }
    }
    return Result;
}
