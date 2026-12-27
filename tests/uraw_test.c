/*
 * uraw_test.c: tests uraw.dll with files in place of volumes, and helps
 * chkdsk.ps1 with real ones. Only for a disposable machine, it changes
 * HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\Checkers.
 *
 *   uraw_test uraw.dll checker.dll      all tests, in the current directory
 *   uraw_test write \\.\X: 1024 4244    write bytes (hexadecimal)
 *   uraw_test sum \\.\X:                checksum of the first 2 MB
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../sdk/volchk.h"
#include "../chkdsk/signature.h"

#define AREA (2 * 1024 * 1024)

/* the lines of the drivers */
#define EXT     L"1080:53EF+1100:00000000 1080:53EF+1100:01000000"
#define XFS     L"0:58465342"
#define APFS    L"32:4E585342"
#define HFSP    L"1024:482B0004 1024:48580005 1024:4244+1148:482B"
#define HFS     L"1024:4244+1148!482B"
#define FATX    L"0:46415458 0:58544146"
#define REISER  L"65588:5265497345724673 65588:526549734572324673 " \
                L"65588:526549734572334673 8244:5265497345724673 " \
                L"8212:5265497345724673"

static int Bad;
static WCHAR Folder[MAX_PATH], Image[MAX_PATH], A[MAX_PATH], B[MAX_PATH];
static VOLCHK_FUNCTION Check;

static void Expect(const char *What, long long Got, long long Want)
{
    printf("%s %s = %lld", Got == Want ? "OK  " : "FAIL", What, Got);
    if (Got != Want) {
        printf(", expected %lld", Want);
        Bad++;
    }
    printf("\n");
    fflush(stdout);
}

static unsigned char *Area(void)
{
    return (unsigned char *)VirtualAlloc(NULL, AREA, MEM_COMMIT,
                                         PAGE_READWRITE);
}

static int Put(unsigned char *Data, unsigned long Position, const char *Hex)
{
    unsigned Value;
    for (; sscanf(Hex, "%2x", &Value) == 1; Hex += 2) {
        Data[Position++] = (unsigned char)Value;
    }
    return 0;
}

static unsigned long Sum(PCWSTR Name)
{
    unsigned char *Data = Area();
    unsigned long Hash = 2166136261u;
    HANDLE File = CreateFileW(Name, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, 0, NULL);
    DWORD Bytes = 0, i;

    if (File == INVALID_HANDLE_VALUE ||
        !ReadFile(File, Data, AREA, &Bytes, NULL)) {
        printf("can't read, error %lu\n", GetLastError());
        exit(2);
    }
    CloseHandle(File);
    for (i = 0; i < Bytes; i++) {
        Hash = (Hash ^ Data[i]) * 16777619u;
    }
    VirtualFree(Data, 0, MEM_RELEASE);
    return Hash;
}

/* a volume that has the bytes at the given places: "1024:4244 1148:482B" */
static void Volume(const char *Text, DWORD Size)
{
    unsigned char *Data = Area();
    HANDLE File;
    DWORD Bytes;

    while (*Text) {
        char *Hex;
        unsigned long Position = strtoul(Text, &Hex, 10);
        Put(Data, Position, Hex + 1);
        Text = strchr(Text, ' ');
        if (Text == NULL) {
            break;
        }
        Text++;
    }
    File = CreateFileW(Image, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (!WriteFile(File, Data, Size, &Bytes, NULL)) {
        exit(2);
    }
    CloseHandle(File);
    VirtualFree(Data, 0, MEM_RELEASE);
}

static void Remove(PCWSTR Name, REGSAM View)
{
    WCHAR Path[200];
    swprintf(Path, 200, VOLCHK_KEY L"\\%ls", Name);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Path, View, 0);
}

static void AddIn(REGSAM View, PCWSTR Name, PCWSTR Library, DWORD Type,
                  PCWSTR Signatures)
{
    WCHAR Path[200];
    HKEY Key;

    swprintf(Path, 200, VOLCHK_KEY L"\\%ls", Name);
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, Path, 0, NULL, 0,
                        KEY_WRITE | View, NULL, &Key, NULL)) {
        printf("FAIL no access to the registry\n");
        exit(2);
    }
    RegSetValueExW(Key, L"Library", 0, Type, (const BYTE *)Library,
                   (DWORD)(wcslen(Library) + 1) * 2);
    if (Signatures) {
        RegSetValueExW(Key, L"Signatures", 0, REG_SZ, (const BYTE *)Signatures,
                       (DWORD)(wcslen(Signatures) + 1) * 2);
    }
    RegCloseKey(Key);
}

static void Add(PCWSTR Name, PCWSTR Library, PCWSTR Signatures)
{
    AddIn(KEY_WOW64_64KEY, Name, Library, REG_SZ, Signatures);
}

static void Clear(void)
{
    static const PCWSTR Names[] = {L"test1", L"test2", L"test3", L"test4",
                                   L"test5", L"test6", L"test7"};
    int i;
    for (i = 0; i < 7; i++) {
        Remove(Names[i], KEY_WOW64_64KEY);
        Remove(Names[i], KEY_WOW64_32KEY);
    }
}

/* Want: "" if no library may be called, otherwise the start of its line */
static void Run(const char *What, const char *Want, BOOL Result, ULONG Status,
                DWORD Error)
{
    WCHAR Name[MAX_PATH + 8];
    char Called[1024] = "", Text[200];
    VOLCHK_STRING String = {NULL, NULL, Name};
    VOLCHK_OPTIONS Options = {2, 0, 0x101};
    unsigned long Before = Sum(Image);
    ULONG Got = 99;
    BOOL rc;
    DWORD Last;

    swprintf(Name, MAX_PATH + 8, L"\\??\\%ls", Image);
    SetEnvironmentVariableA("CHECKER_CALLED", NULL);
    fflush(stdout);
    rc = Check(&String, &Options, TRUE, &Options, &Got);
    Last = GetLastError();
    GetEnvironmentVariableA("CHECKER_CALLED", Called, sizeof(Called));

    snprintf(Text, sizeof(Text), "%s: library", What);
    Expect(Text, *Want ? strncmp(Called, Want, strlen(Want)) : *Called, 0);
    if (*Want) {
        snprintf(Text, sizeof(Text), "%s: arguments", What);
        Expect(Text, strstr(Called, " fix=1 flags=0x101 message=1 status=3 "
                                    "open=0 ") != NULL, 1);
    }
    snprintf(Text, sizeof(Text), "%s: result", What);
    Expect(Text, rc, Result);
    snprintf(Text, sizeof(Text), "%s: exit status", What);
    Expect(Text, Got, Status);
    snprintf(Text, sizeof(Text), "%s: error", What);
    Expect(Text, Last, Error);
    snprintf(Text, sizeof(Text), "%s: volume unchanged", What);
    Expect(Text, Sum(Image) == Before, 1);
}

static void Refused(const char *What, DWORD Error)
{
    Run(What, "", FALSE, 3, Error);
}

static void Answer(const char *Result, const char *Status, const char *Error)
{
    SetEnvironmentVariableA("CHECKER_RESULT", Result);
    SetEnvironmentVariableA("CHECKER_STATUS", Status);
    SetEnvironmentVariableA("CHECKER_ERROR", Error);
}

static void TestSyntax(void)
{
    static const struct { int Valid; PCWSTR Text; } List[] = {
        {1, EXT}, {1, XFS}, {1, APFS}, {1, HFSP}, {1, HFS}, {1, FATX},
        {1, REISER}, {1, L" 0:58465342 "}, {1, L"1048572:01020304"},
        {1, L"0:abCDef01"},
        {0, L""}, {0, L" "}, {0, L"0"}, {0, L"0:"}, {0, L":58465342"},
        {0, L"0:584653"}, {0, L"0:5846534"}, {0, L"0:5846534G"},
        {0, L"0x0:58465342"}, {0, L"-1:58465342"}, {0, L"0:58465342+"},
        {0, L"+0:58465342"}, {0, L"0:58465342,1:58465342"},
        {0, L"0:58465342 1"}, {0, L"0:58465342 0:58"},
        {0, L"0: 58465342"}, {0, L"0!58465342"}, {0, L"0:58465342\t"},
        {0, L"1048573:01020304"}, {0, L"4294967296:58465342"},
        {0, L"99999999999999999999:58465342"}
    };
    size_t i;
    char Text[100];

    for (i = 0; i < sizeof(List) / sizeof(List[0]); i++) {
        snprintf(Text, sizeof(Text), "syntax of '%.60ls'", List[i].Text);
        Expect(Text, SignatureValid(List[i].Text), List[i].Valid);
    }
}

static void TestFilesystems(void)
{
    static const struct { const char *Name, *Data, *Dll; } List[] = {
        {"ext2, old", "1080:53EF", "ext"},
        {"ext4", "1080:53EF 1100:01000000", "ext"},
        {"ext, unknown revision", "1080:53EF 1100:02000000", ""},
        {"XFS", "0:58465342", "xfs"},
        {"APFS", "32:4E585342", "apfs"},
        {"HFS+", "1024:482B0004", "hfsp"},
        {"HFSX", "1024:48580005", "hfsp"},
        {"HFS", "1024:4244", "hfs"},
        {"HFS+ in HFS", "1024:4244 1148:482B", "hfsp"},
        {"FATX", "0:46415458", "fatx"},
        {"XTAF", "0:58544146", "fatx"},
        {"ReiserFS 3.5", "65588:5265497345724673", "reiser"},
        {"ReiserFS 3.6", "65588:526549734572324673", "reiser"},
        {"ReiserFS, other journal", "65588:526549734572334673", "reiser"},
        {"ReiserFS, old place", "8244:5265497345724673", "reiser"},
        {"empty", "", ""}
    };
    static const struct { PCWSTR Name, Key, Signatures; } Drivers[] = {
        {L"ext.dll", L"test1", EXT}, {L"xfs.dll", L"test2", XFS},
        {L"apfs.dll", L"test3", APFS}, {L"hfsp.dll", L"test4", HFSP},
        {L"hfs.dll", L"test5", HFS}, {L"fatx.dll", L"test6", FATX},
        {L"reiser.dll", L"test7", REISER}
    };
    WCHAR Path[MAX_PATH];
    char Want[50];
    size_t i;

    for (i = 0; i < 7; i++) {
        swprintf(Path, MAX_PATH, L"%ls\\%ls", Folder, Drivers[i].Name);
        CopyFileW(A, Path, FALSE);
        Add(Drivers[i].Key, Path, Drivers[i].Signatures);
    }
    Answer("1", "0", "0");
    for (i = 0; i < sizeof(List) / sizeof(List[0]); i++) {
        Volume(List[i].Data, AREA);
        snprintf(Want, sizeof(Want), "CHECKER %s.dll ", List[i].Dll);
        if (*List[i].Dll) {
            Run(List[i].Name, Want, TRUE, 0, 0);
        } else {
            Refused(List[i].Name, ERROR_UNRECOGNIZED_VOLUME);
        }
    }

    /* the rest of an old filesystem */
    Volume("0:58465342 65588:526549734572324673", AREA);
    Refused("XFS and ReiserFS", ERROR_UNRECOGNIZED_VOLUME);
    Volume("0:4C554B53BABE 1080:53EF", AREA);
    Refused("LUKS over ext", ERROR_UNRECOGNIZED_VOLUME);
    Volume("3:2D4656452D46532D 1080:53EF", AREA);
    Refused("BitLocker over ext", ERROR_UNRECOGNIZED_VOLUME);
    Volume("3:4E54465320202020 65588:526549734572324673", AREA);
    Refused("NTFS over ReiserFS", ERROR_UNRECOGNIZED_VOLUME);
    Volume("3:4558464154202020 65588:526549734572324673", AREA);
    Refused("exFAT over ReiserFS", ERROR_UNRECOGNIZED_VOLUME);
    Volume("82:4641543332202020 65588:526549734572324673", AREA);
    Refused("FAT32 over ReiserFS", ERROR_UNRECOGNIZED_VOLUME);
    Clear();
}

static void TestRegistration(void)
{
    WCHAR Path[MAX_PATH];

    Volume("0:58465342 6000:0102030405", AREA);
    Answer("1", "0", "0");
    Refused("nothing registered", ERROR_UNRECOGNIZED_VOLUME);

    Add(L"test1", A, XFS);
    Add(L"test2", A, L"6000:01020304");
    Run("same library twice", "CHECKER a.dll", TRUE, 0, 0);
    Add(L"test2", B, L"6000:01020304");
    Refused("two libraries", ERROR_UNRECOGNIZED_VOLUME);
    Add(L"test2", B, L"6000:FF020304");
    Run("second one doesn't fit", "CHECKER a.dll", TRUE, 0, 0);
    Add(L"test2", B, L"6000:01020304 junk");
    Run("second one has a mistake", "CHECKER a.dll", TRUE, 0, 0);
    Clear();

    AddIn(KEY_WOW64_32KEY, L"test1", A, REG_SZ, XFS);
    Run("32-bit view", "CHECKER a.dll", TRUE, 0, 0);
    AddIn(KEY_WOW64_64KEY, L"test1", B, REG_SZ, XFS);
    Run("64-bit view goes first", "CHECKER b.dll", TRUE, 0, 0);
    Clear();

    SetEnvironmentVariableW(L"URAW_TEST", Folder);
    AddIn(KEY_WOW64_64KEY, L"test1", L"%URAW_TEST%\\a.dll", REG_EXPAND_SZ,
          XFS);
    Run("REG_EXPAND_SZ", "CHECKER a.dll", TRUE, 0, 0);
    AddIn(KEY_WOW64_64KEY, L"test1", A, REG_SZ, NULL);
    Clear();
    Add(L"test1", A, NULL);
    Refused("no signatures", ERROR_UNRECOGNIZED_VOLUME);
    AddIn(KEY_WOW64_64KEY, L"test1", A, REG_BINARY, XFS);
    Refused("wrong type", ERROR_UNRECOGNIZED_VOLUME);

    Add(L"test1", L"a.dll", XFS);
    Refused("relative path", ERROR_BAD_PATHNAME);
    swprintf(Path, MAX_PATH, L"\\\\localhost\\%lc$%ls", A[0], A + 2);
    Add(L"test1", Path, XFS);
    Refused("network path", ERROR_BAD_PATHNAME);
    swprintf(Path, MAX_PATH, L"\\\\?\\%ls", A);
    Add(L"test1", Path, XFS);
    Refused("device path", ERROR_BAD_PATHNAME);
    swprintf(Path, MAX_PATH, L"%ls\\missing.dll", Folder);
    Add(L"test1", Path, XFS);
    Refused("library is missing", ERROR_MOD_NOT_FOUND);
    GetSystemDirectoryW(Path, MAX_PATH);
    wcscat(Path, L"\\kernel32.dll");
    Add(L"test1", Path, XFS);
    Refused("no ChkdskEx", ERROR_PROC_NOT_FOUND);
    Clear();

    /* the end of the volume is not an error */
    Add(L"test1", A, XFS);
    Add(L"test2", B, REISER);
    Volume("0:58465342", 8192);
    Run("small volume", "CHECKER a.dll", TRUE, 0, 0);
}

static void TestAnswers(void)
{
    Volume("0:58465342", AREA);
    Answer("1", "1", "0");
    Run("fixed", "CHECKER a.dll", TRUE, 1, 0);
    Answer("1", "3", "0");
    Run("errors left", "CHECKER a.dll", TRUE, 3, 0);
    Answer("0xCCCCCC00", "3", "5");
    Run("BOOLEAN, false", "CHECKER a.dll", FALSE, 3, 5);
    Answer("0xCCCCCC01", "0", "0");
    Run("BOOLEAN, true", "CHECKER a.dll", TRUE, 0, 0);
    Clear();
}

int wmain(int Count, WCHAR **Args)
{
    HMODULE Uraw;

    if (Count == 5 && wcscmp(Args[1], L"write") == 0) {
        unsigned char *Data = Area();
        unsigned long Position = wcstoul(Args[3], NULL, 10);
        unsigned long Block = Position & ~4095ul;
        char Hex[200];
        DWORD Bytes;
        HANDLE File = CreateFileW(Args[2], GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_EXISTING, 0, NULL);
        snprintf(Hex, sizeof(Hex), "%ls", Args[4]);
        SetFilePointer(File, (LONG)Block, NULL, FILE_BEGIN);
        if (!ReadFile(File, Data, 4096, &Bytes, NULL)) {
            printf("can't read, error %lu\n", GetLastError());
            return 2;
        }
        Put(Data, Position - Block, Hex);
        SetFilePointer(File, (LONG)Block, NULL, FILE_BEGIN);
        if (!WriteFile(File, Data, 4096, &Bytes, NULL)) {
            printf("can't write, error %lu\n", GetLastError());
            return 2;
        }
        return 0;
    }
    if (Count != 3) {
        return 2;
    }
    if (wcscmp(Args[1], L"sum") == 0) {
        printf("%08lx\n", Sum(Args[2]));
        return 0;
    }

    GetFullPathNameW(Args[1], MAX_PATH, Folder, NULL);
    Uraw = LoadLibraryW(Folder);
    Check = Uraw ? (VOLCHK_FUNCTION)(void *)GetProcAddress(Uraw, "ChkdskEx") :
            NULL;
    if (Check == NULL) {
        printf("FAIL uraw.dll, error %lu\n", GetLastError());
        return 2;
    }
    GetCurrentDirectoryW(MAX_PATH - 20, Folder);
    swprintf(Image, MAX_PATH, L"%ls\\image.bin", Folder);
    swprintf(A, MAX_PATH, L"%ls\\a.dll", Folder);
    swprintf(B, MAX_PATH, L"%ls\\b.dll", Folder);
    CopyFileW(Args[2], A, FALSE);
    CopyFileW(Args[2], B, FALSE);
    Clear();

    if (sizeof(void *) == 4) {
        BOOL Wow64 = FALSE;
        IsWow64Process(GetCurrentProcess(), &Wow64);
        if (Wow64) {
            Add(L"test1", A, XFS);
            Volume("0:58465342", AREA);
            Refused("32-bit chkdsk", ERROR_NOT_SUPPORTED);
            Clear();
            printf("failed: %d\n", Bad);
            return Bad != 0;
        }
    }
    TestSyntax();
    TestFilesystems();
    TestRegistration();
    TestAnswers();
    printf("failed: %d\n", Bad);
    return Bad != 0;
}
