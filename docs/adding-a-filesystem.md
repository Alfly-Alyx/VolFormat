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

## 5. The message of Windows for a damaged volume

Optional, VolFormat is not needed for this. Windows tells the user that a disk is
damaged and offers to repair it, also for the filesystem of a driver, and then
calls the DLL of the driver. The driver needs no window of its own.

**The driver** answers `FSCTL_IS_VOLUME_DIRTY`:

- 4 bytes, `VOLUME_IS_DIRTY` if the volume is damaged, 0 if not and after a
  repair. A wrong answer makes Windows ask each time.
- also for a handle without the right to write.
- `GetVolumeInformation` must work too, even if the root directory is damaged.
  Windows needs it before it can call the DLL.

**The installation program** copies the DLL to the system directory as
`U<name>.dll`, one for each name. `<name>` is exactly what the driver returns as
the name of the filesystem (`GetVolumeInformation`), for example `UEXT4.dll`. It
exports the same `ChkdskEx` as in part 3. Remove it together with the driver.

- `Fix` is set, because the user has already agreed.
- The DLL runs in a process of Windows without a console. Never end the process.
- Windows shows only the result, not the text of the DLL.
- Lock and dismount the volume before the first write.

This is enough for a disk that is damaged when it is plugged in. The driver sends
nothing then.

**Damage that the driver finds while the disk is in use:** Windows doesn't look
again by itself. The driver

1. writes the error to the disk, if the filesystem has a place for it. If not,
   Windows says nothing the next time that the disk is plugged in.
2. answers 1 to `FSCTL_IS_VOLUME_DIRTY` from now on.
3. tells Windows that the medium was removed and has come back. The volume stays
   mounted, open files and the drive letter stay as they are.

```c
/* The PDO of the volume, referenced. Vpb->RealDevice is not always a PDO, and
   IoReportTargetDeviceChangeAsynchronous stops the system without one. */
static PDEVICE_OBJECT QueryPdo(PDEVICE_OBJECT TargetDevice)
{
    KEVENT              Event;
    IO_STATUS_BLOCK     Io;
    PIRP                Irp;
    PIO_STACK_LOCATION  Sp;
    PDEVICE_RELATIONS   Relations;
    PDEVICE_OBJECT      Pdo = NULL;
    NTSTATUS            Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Irp = IoBuildSynchronousFsdRequest(IRP_MJ_PNP, TargetDevice, NULL, 0, NULL,
                                       &Event, &Io);
    if (Irp == NULL) {
        return NULL;
    }
    Irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    Sp = IoGetNextIrpStackLocation(Irp);
    Sp->MinorFunction = IRP_MN_QUERY_DEVICE_RELATIONS;
    Sp->Parameters.QueryDeviceRelations.Type = TargetDeviceRelation;
    Status = IoCallDriver(TargetDevice, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Io.Status;
    }
    if (NT_SUCCESS(Status) && Io.Information != 0) {
        Relations = (PDEVICE_RELATIONS)Io.Information;
        if (Relations->Count != 0) {
            Pdo = Relations->Objects[0];
        }
        ExFreePool(Relations);
    }
    return Pdo;
}

VOID AlertDamage(PDEVICE_OBJECT TargetDevice)
{
    /* GUID_IO_MEDIA_REMOVAL, GUID_IO_MEDIA_ARRIVAL */
    static const GUID Events[2] = {
        { 0xd07433c1, 0xa98e, 0x11d2,
          { 0x91, 0x7a, 0x00, 0xa0, 0xc9, 0x06, 0x8f, 0xf3 } },
        { 0xd07433c0, 0xa98e, 0x11d2,
          { 0x91, 0x7a, 0x00, 0xa0, 0xc9, 0x06, 0x8f, 0xf3 } } };
    TARGET_DEVICE_CUSTOM_NOTIFICATION   Notification;
    PDEVICE_OBJECT                      Pdo = QueryPdo(TargetDevice);
    ULONG                               i;

    if (Pdo == NULL) {
        return;
    }
    for (i = 0; i < 2; i++) {
        RtlZeroMemory(&Notification, sizeof(Notification));
        Notification.Version = 1;
        Notification.Size = sizeof(Notification);
        Notification.Event = Events[i];
        Notification.NameBufferOffset = -1;
        IoReportTargetDeviceChangeAsynchronous(Pdo, &Notification, NULL, NULL);
    }
    ObDereferenceObject(Pdo);
}
```

- `TargetDevice` is the device that the volume is mounted on.
- Call it at `PASSIVE_LEVEL` from a work item or a thread. The disk can be removed
  at any time: take a reference on `TargetDevice` (`ObReferenceObject`) before the
  work item is queued, and release it at the end. `QueryPdo` returns the PDO with
  its own reference, this keeps it valid for the notification. No lock of the
  volume is necessary for this, only to read the state of the volume before.
- Send nothing if the volume is no longer mounted. The driver must not be unloaded
  before the work item has ended.
- Only once for each mount, the user is told each time. Not for a disk that was
  already damaged when it was mounted.
- Send both events. Windows showed nothing with only one of them.
- A folder of the disk that is open in Explorer can be closed.

**A damaged disk that is already there when a user logs on:** Windows shows
nothing by itself. The same signal works, but only once Explorer runs, and the
driver can't rely on an access to the disk to notice that. A service of the
driver, or a task that starts one of its tools when a user logs on, waits about
15 seconds after the start of Explorer. It then asks the driver to send the
signal for each damaged volume that has a drive letter, once for each logon. The
driver checks again that the volume is damaged.

In the tests, the notification came 18 to 22 seconds after the start of Explorer.
Several damaged volumes can be announced together, Windows shows a notification for
each one.

**An event in the system log** is optional. Windows and VolFormat don't need it for
the message, but it tells an administrator what has happened. NTFS writes event 55
(`IO_FILE_SYSTEM_CORRUPT_WITH_NAME`) with `IoWriteErrorLogEntry`.

**A volume that the driver can't mount** gets no message. Windows only shows an
error when it is opened, for example 1393 (`ERROR_DISK_CORRUPT`). This is a known
limit. A driver can mount an empty read-only volume in its place, this is optional:

- only if the superblock proves that it is this filesystem. Not for a healthy
  volume with a feature that the driver doesn't know, and not for an old
  superblock under something else, like LUKS, RAID or a newer format. In doubt,
  don't mount it.
- `GetVolumeInformation` returns the real name, `FSCTL_IS_VOLUME_DIRTY` answers 1,
  and all writes are refused.
- The repair locks and dismounts the volume before the first write. The next
  mount then shows the real files.

What Windows shows is its own choice. In the tests with an ext driver:

| | Plugged in | In use, with the signal | Log on, with the signal |
|---|---|---|---|
| Windows 10 x64 | notification | notification | notification |
| Windows 11 x64 | notification | notification | notification |
| Windows 11 ARM64 | window | window | not tested |
| Windows Server 2022, 2025 | nothing | nothing | not tested |

A click on the notification opens the window with the question. Without the signal,
Windows showed nothing in the last two cases. On Windows Server,
`chkdsk X: /f` works with part 3.

## 6. Test it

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
