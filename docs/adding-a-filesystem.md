# Adding a filesystem

A driver adds its filesystem to VolFormat with two things:

1. a **DLL** that exports the function `FormatVolume`
2. a **registry key**, written by the installation program of the driver

VolFormat needs no change, and it does not have to be installed first. The key
does nothing until VolFormat is there.

## 1. The DLL

Copy these files into the project of the driver:

| File | |
|---|---|
| `sdk/volfmt.h` | the interface, always needed |
| `sdk/volume.c`, `sdk/volume.h` | optional: locks, dismounts and writes the volume. Link with `ntdll.lib`. |
| `samples/samplefs.c`, `samples/samplefs.def` | a complete library to start from |

There is one function to write:

```c
DWORD WINAPI FormatVolume(const VOLFMT_REQUEST *Request);
```

| Field of `Request` | |
|---|---|
| `Size` | `sizeof(VOLFMT_REQUEST)`. Refuse a smaller value; a larger one is a newer VolFormat with fields at the end. |
| `Flags` | `VOLFMT_QUICK`: don't overwrite the free space. `VOLFMT_FORCE`: dismount even if files are open. |
| `Volume` | NT path of the volume, `\??\X:` or `\Device\HarddiskVolume3`. For `NtCreateFile`, not for `CreateFile`. VolFormat gives the second form also for a volume with a drive letter, because the letter can change to another volume. |
| `FileSystem` | name of the registry key, so one DLL can create several filesystems |
| `Label` | volume label, empty for none |
| `BlockSize` | in bytes, 0 for the default |
| `Progress`, `Context` | call `Request->Progress(Request->Context, Percent)` with 0 to 100. Stop when it returns `FALSE`. |

It returns a Win32 error code. VolFormat explains these to the user:

| Code | Meaning |
|---|---|
| `ERROR_SUCCESS` | the filesystem is on the disk |
| `ERROR_ACCESS_DENIED` | The volume is in use, **nothing has been written**. VolFormat asks the user, and calls again with `VOLFMT_FORCE`. |
| `ERROR_CANCELLED` | `Progress` has returned `FALSE` |
| `ERROR_INVALID_PARAMETER` | the block size is not possible |
| `ERROR_DISK_FULL` | the volume is too small |
| `ERROR_NOT_SUPPORTED` | the volume is too large |
| `ERROR_LABEL_TOO_LONG` | the label is too long |
| `ERROR_INVALID_NAME` | the label has characters that can't be used |

VolFormat shows the text of Windows for all other codes.

### Rules

- Lock the volume and dismount the old filesystem before the first write.
  Otherwise it can write its cache on top of the new filesystem.
  `VolumeAcquire` does this.
- Remove the old signatures at both ends of the volume first, and write the new
  superblock last. Then an interrupted format never looks like a valid
  filesystem.
- Test it on a volume that was FAT32 and exFAT before, like most USB sticks. The
  drivers of Windows for them fail with `ERROR_NOT_READY` when a dismounted
  volume is flushed. `VolumeFlush` opens the volume again in this case.
- All offsets, lengths and buffers must be aligned to the sector size, which can
  be 4096 bytes. `VolumeWrite` aligns the buffer.
- Report `ERROR_ACCESS_DENIED` only when nothing has been written.
- The function runs in a thread of its own, one format at a time. Don't show a
  window.
- VolFormat already refuses the volumes that Windows needs, and asks the user
  for confirmation.
- After a successful format VolFormat gives a partition from another system the
  type of a normal Windows partition, so that it keeps a drive letter. Mac types
  stay for names that begin with `APFS` or `HFS`, Linux types for all other
  libraries except `FATX` and `XTAF`. The driver itself has to give letters to
  partitions with these types.
- VolFormat runs as administrator. The DLL must be in a directory where only
  administrators can write, like `Program Files`.
- Build the DLL for the architecture of Windows: x64, ARM64 or x86. VolFormat is
  installed with the same one.

## 2. The registry key

    HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\FileSystems\<name>

`<name>` is what the list shows, up to 31 characters. NTFS, exFAT, FAT32, FAT and UDF are
taken. Add one key for each filesystem.

| Value | Type | |
|---|---|---|
| `Library` | `REG_SZ` or `REG_EXPAND_SZ` | full path of the DLL, with the drive |
| `BlockSizes` | `REG_SZ` | optional, the sizes to choose from: `1024 2048 4096`, 19 at most |
| `LabelMax` | `REG_DWORD` | optional, longest label in characters, 32 if it is missing |
| `Description` | `REG_SZ` | optional, the tooltip in the list, up to 399 characters |
| `Description-fr` | `REG_SZ` | optional, the same in French, or with the two letters of another language |

The tooltip says for which systems and devices the filesystem is, and its limits.
VolFormat already has a text in English and French for ext2, ext3, ext4, XFS,
ReiserFS, FATX, XTAF, APFS, HFS and HFS+ with their variants, the names are in
`Tips` in `src/VolFormat.c`. `Description` replaces it. Without any text there is
no tooltip.

In an NSIS installer:

```nsis
WriteRegStr   HKLM "Software\VolFormat\FileSystems\MyFS" "Library" "$INSTDIR\myfsfmt.dll"
WriteRegStr   HKLM "Software\VolFormat\FileSystems\MyFS" "BlockSizes" "1024 2048 4096"
WriteRegDWORD HKLM "Software\VolFormat\FileSystems\MyFS" "LabelMax" 16
```

The uninstaller deletes only its own key, and the parents if they are empty:

```nsis
DeleteRegKey HKLM "Software\VolFormat\FileSystems\MyFS"
DeleteRegKey /ifempty HKLM "Software\VolFormat\FileSystems"
DeleteRegKey /ifempty HKLM "Software\VolFormat"
```

A 32-bit installer on 64-bit Windows can use its own view of the registry
(`WOW6432Node`), VolFormat reads both. The path in `Library` is used as it is, so
it must be the one a 64-bit program sees: `C:\Windows\System32`, not `sysnative`.

The driver does **not** add an entry to the right-click menu, VolFormat has one
for all filesystems.

### Installing VolFormat together with the driver

The installation program of a driver can download and install VolFormat when it
is missing. Everything it needs:

| | |
|---|---|
| Is it installed? | `DisplayVersion` in `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VolFormat` exists. Use the 64-bit view of the registry on 64-bit Windows. |
| Address | `https://github.com/Alfly-Alyx/VolFormat-windows/releases/download/v<version>/VolFormat-setup.exe` |
| SHA-256 | same address with `.sha256` at the end |
| Silent installation | `VolFormat-setup.exe /S`, as administrator |
| Exit code | 0 if it is installed or a newer version already was, 3 if the files could not be written, other values for other errors |

- Use the address of one version, and write its SHA-256 **into the installation
  program of the driver**. Compare it before the file is started. A hash that is
  downloaded together with the file gives no protection, and the address
  `releases/latest` can change to another file.
- Look first if VolFormat is installed, and take version 1.1 or later. The
  installation programs of 1.0 and 1.0.1 don't look for a newer version and
  replace it.
- Download into a directory where only administrators can write, like the
  installation directory of the driver. In `%TEMP%` another program could
  replace the file after the check.
- Install the driver also when this fails, for example without a connection.
  VolFormat can be installed later, the registry keys of the driver are then
  used.
- Don't remove VolFormat when the driver is removed, other drivers can use it.

### Without a new DLL

If the driver already has a `U<name>.dll` in `System32` for `format X: /fs:<name>`,
leave out `Library`. VolFormat then uses the
function in Windows that loads this DLL. The volume needs a drive letter for
this, and it has not been tested yet. Btrfs with WinBtrfs doesn't need a key,
VolFormat, `chkdsk` and `defrag.com` recognize this driver themselves.

## 3. Checking with chkdsk

Optional, and only with VolFormat 1.1 or later. `chkdsk X:` of
Windows then also works for the filesystem of the driver. VolFormat has no
button for this.

chkdsk loads `uraw.dll` from the system directory for every filesystem that is
not from Microsoft. VolFormat installs this file. It recognizes the filesystem
and calls the DLL of its driver. A driver must **not** install, replace or
delete `uraw.dll` itself.

    HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\Checkers\<name>

| Value | Type | |
|---|---|---|
| `Library` | `REG_SZ` or `REG_EXPAND_SZ` | full path of a DLL that exports `ChkdskEx`, with the drive. It can be the same DLL as for the format. |
| `Signatures` | `REG_SZ` | how to recognize the volume |

One key for each DLL is enough. `<name>` has up to 31 characters and is shown to
the user when something is wrong. The rules for the registry are the same as in
part 2.

`Signatures` has one or more alternatives with spaces in between. Each one has
conditions with a `+` in between, all must be true:

| Condition | |
|---|---|
| `1024:4244` | the volume has the bytes 42 44 at position 1024 |
| `1148!482B` | the volume does not have the bytes 48 2B at position 1148 |

The position is decimal, in the first MB of the volume. Each alternative needs 4
bytes or more, and one condition with `:`. A key with a mistake is ignored.
Nothing is checked if the libraries of two drivers fit.

The function is described in `sdk/volchk.h`:

```c
BOOL WINAPI ChkdskEx(PVOLCHK_STRING Volume, PVOID Message, BOOLEAN Fix,
                     PVOLCHK_OPTIONS Options, PULONG ExitStatus);
```

| Result | `*ExitStatus` | Returns |
|---|---|---|
| no errors | 0 | `TRUE` |
| all errors corrected | 1 | `TRUE` |
| only harmless errors, not corrected | 2 | `TRUE` |
| checked, errors are left | 3 | `TRUE` |
| not checked | 3 | `FALSE`, and `SetLastError` |
| not this filesystem, nothing written | 3 | `FALSE`, and `ERROR_UNRECOGNIZED_VOLUME` |

- Look at the superblock again, the signature only selects the DLL.
- Write only if `Fix` is set, whatever is in `Options->Flags`: 0x1 for `/v`, 0x6
  for `/r`, 0x100 for `/x`, 0x4000 for `/spotfix`.
- Lock the volume before the first write. If it is in use, write nothing, and
  dismount it only with `/x`. chkdsk itself doesn't look if it is in use.
- Always set `*ExitStatus`, chkdsk looks at nothing else.
- Write the text to `STD_OUTPUT_HANDLE`. `Message` is an internal object of
  chkdsk.
- `Volume->String` is an NT path. It can also be a shadow copy.

This interface is not documented by Microsoft. It has been tested on Windows
Server 2022 only.

## 4. Optimizing with defrag

Optional, and only with a later version than VolFormat 1.1. defrag of Windows
refuses every filesystem that is not from Microsoft. VolFormat installs
`defrag.com`, which Windows starts when somebody types `defrag X:`. If the volume
belongs to a driver, it starts the program of this driver. Everything else goes
to `defrag.exe` of Windows with the same command line.
It is always installed together with VolFormat, also with `/S`. The section "The
defrag command" in the [README](../README.md) has the details for users.

The driver still optimizes its volumes automatically without it. A driver must
**not** install, replace or delete `defrag.com`.

The values are in the same key as those for chkdsk. `Signatures` is needed,
`Library` is not:

    HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\Checkers\<name>

| Value | Type | |
|---|---|---|
| `OptimizeProgram` | `REG_SZ` or `REG_EXPAND_SZ` | full path of an `.exe`, without quotes and arguments, where only administrators can write |
| `OptimizeArguments` | `REG_SZ` | arguments for `defrag X:` and `/O`: the best for this type of disk |
| `OptimizeAnalyze` | `REG_SZ` | for `/A`, must not write anything |
| `OptimizeDefrag` | `REG_SZ` | for `/D` |
| `OptimizeTrim` | `REG_SZ` | for `/L` |

`%1` in the arguments is replaced by the drive, `X:`, and must be there. Without a
value the option is not available. In an NSIS installer:

```nsis
WriteRegStr HKLM "Software\VolFormat\Checkers\MyFS" "OptimizeProgram" "$INSTDIR\myfsopt.exe"
WriteRegStr HKLM "Software\VolFormat\Checkers\MyFS" "OptimizeArguments" "%1"
WriteRegStr HKLM "Software\VolFormat\Checkers\MyFS" "OptimizeAnalyze" "%1 /A"
```

What the program must do is in `sdk/volopt.h`:

- Look at the filesystem again, and change nothing if it is not its own.
- Write to its standard output, without a window and without questions.
- Return 0 if it has done what was asked, or if `OptimizeArguments` finds nothing
  to do for this disk. This is the exit code of defrag.
- Never optimize a disk that is already being optimized. All drivers have the
  same mutex for this: `Global\VolFormatOptimize-Disk<number>` for each physical
  disk, in ascending order, or `Global\VolFormatOptimize-NoDisk` if the number
  can't be found. `defrag.com` does not take it.

## 5. Test it

1. Build `VolFormat.sln`, or take the installation program from the
   [releases](../../../releases).
2. Add the registry key. `samples/register.cmd` does it for the sample library.
3. Create a virtual disk: "Disk Management", "Action", "Create VHD". Never test
   on a real disk.
4. Format it with VolFormat, then check the result with the tools of the
   filesystem.

`tests/windows.ps1` does the same automatically for ext2, ext3, ext4 and the
sample. A complete example of a driver is Ext4Fsd: `Ext2Fmt/uext.c` has the
function, and `Setup/ext2fsd.nsi` the registry keys.
