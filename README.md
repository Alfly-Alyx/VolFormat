# VolFormat

[Français](README.fr.md)

Formats a disk in Windows with any filesystem that is installed.

The list in the format dialog of Windows is fixed, a filesystem driver can't
add its own filesystem there. VolFormat is a separate program with an open list:

- **NTFS, exFAT, FAT32, FAT (FAT16) and UDF** are included, with all their
  allocation unit sizes and without the 32 GB limit for FAT32.
- **ReFS** is in the list if the installed Windows can create it.
- **Btrfs** is in the list if the driver
  [WinBtrfs](https://github.com/maharmstone/btrfs) is installed and running.
- **Any filesystem driver** can add its filesystems. This takes a registry key
  and a DLL with one function, see
  [Adding a filesystem](docs/adding-a-filesystem.md).

VolFormat does not contain a driver. ext2, ext3 and ext4 for example appear in
the list when a driver that supports VolFormat is installed.

| Start | File systems, with a driver for ext2, ext3 and ext4 | FAT32 on 63 GB |
|---|---|---|
| ![The window of VolFormat](docs/images/window.png) | ![The open list of file systems](docs/images/list.png) | ![A completed format](docs/images/done.png) |

## Use

Right-click on a drive in the Explorer and select **Format (more file
systems)...** In Windows 11 it is under "Show more options". There is also an
entry in the start menu, and `VolFormat X:` starts it for a drive.

Open the list of file systems and leave the cursor on one of them: a tooltip
explains for which systems and devices it is, and its limits. The program is in
the language of Windows, English or French, and in English for all others.

With WinBtrfs, `chkdsk X: /F` compares a Btrfs volume with its checksums and
repairs what has a second good copy, and `defrag X: /L` trims it.

**Formatting deletes everything on the volume.** VolFormat asks before it
starts. It refuses the volume of Windows and the boot, EFI, reserved and
recovery partitions.

### The defrag command

VolFormat always installs `defrag.com` in the system directory (since the version
after 1.1). Windows starts it when `defrag` is typed without an extension in the
command prompt or in PowerShell, or used like this in a script:

- For the disk of a driver that supports it, `defrag X:` starts the optimization
  program of this driver. `/A`, `/D`, `/L` and `/O` work if the driver has them.
- For everything else, like NTFS, `/C`, `/E` and unknown options, it starts
  `defrag.exe` of Windows with the same options. The output and the exit code are
  those of `defrag.exe`.
- With disks of both kinds in one command, only `defrag.exe` is started, and a
  message says which disk needs a command of its own.

No file of Windows is changed. `defrag.exe` with its extension, "Optimize Drives"
and the scheduled optimization of Windows work as before and still refuse the
disks of drivers. Removing VolFormat also removes `defrag.com`. A `defrag.com` of
another program is never replaced.

## Limits

### Sizes

These are the limits of the filesystems, VolFormat adds none:

| Filesystem | Allocation unit | Largest volume |
|---|---|---|
| NTFS | 512 bytes to 2 MB | 2^32 - 1 allocation units |
| exFAT | 512 bytes to 32 MB | 2^32 - 11 allocation units |
| FAT32 | 512 bytes to 64 KB | 2 TB, or 16 TB on disks with sectors of 4096 bytes |
| FAT | 512 bytes to 64 KB, or 256 KB on disks with sectors of 4096 bytes | 4 GB, or 16 GB on disks with sectors of 4096 bytes |
| UDF | the size of a sector | 2 TB, or 16 TB on disks with sectors of 4096 bytes |
| ReFS | 4 KB or 64 KB | 35 PB |
| Btrfs | 4 KB, or the size of a sector if it is larger | 16 EB |

- FAT32 needs at least 65525 allocation units, this is about 33 MB.
- FAT is FAT16, or FAT12 on volumes under 16 MB. It is only in the list for
  volumes that are small enough. Above 2 GB it needs units of 64 KB, which some
  old devices can't read.
- UDF is not in the list for larger volumes, Windows would only use a part of
  them.
- NTFS, exFAT, FAT and UDF are created by Windows itself (`fmifs.dll`). Units over 64 KB
  for NTFS need Windows 10 version 1709 or later.
- ReFS is created by the `format` command of Windows. It needs about 1.1 GB.
- Btrfs is created by WinBtrfs. It needs at least 128 MB.

### What VolFormat does not do

- It formats existing volumes. It does not create, delete or resize partitions,
  a new disk needs a partition first ("Disk Management" in Windows).
  After a successful format it only changes the type of a partition from another
  system, like Mac or Linux, if that doesn't fit the new file system. Otherwise
  Windows gives it no drive letter. The letter can be another one the next time
  the disk is connected.
- It does not check, repair or convert a filesystem itself. It installs a library
  (`uraw.dll`, since version 1.1) that lets `chkdsk` of Windows use the checker
  of a driver, if the driver has registered one.
- It can't undo a format. A cancelled format leaves a volume that must be
  formatted again.
- ReFS only appears in editions of Windows that can create it: Windows Server,
  Enterprise and Pro for Workstations. VolFormat reads this from the license of
  Windows and does not work around it. A Dev Drive can't be created.
- ReFS is not offered for USB disks, USB sticks and memory cards. Windows does
  not support it there and [will refuse to mount
  it](https://support.microsoft.com/help/5130741).
- A ReFS volume created by a recent Windows can be unreadable in an older one.
- WinBtrfs is a separate project. VolFormat does not contain, install or change
  it, and Btrfs is only offered for what WinBtrfs can do:
  - It can't defragment, so `defrag` refuses `/D` and `/A` for Btrfs.
  - It can't check without writing, so `chkdsk` without `/F` checks nothing and
    says so. With `/F`, damaged files that have no second copy are only named.
  - A volume that WinBtrfs is using can't be formatted again. Windows can stop
    with a blue screen while WinBtrfs 1.10 dismounts a volume, its own `format`
    has the same problem. Uninstall or disable WinBtrfs and restart Windows
    first, then VolFormat can format it with another file system.
  - Only volumes on one disk can be created, no RAID.
- The list only has local disks with a drive letter: no network drives, CDs,
  DVDs or letters made with `subst`. A volume without a letter can be given as
  `VolFormat \Device\HarddiskVolume3`, but only for FAT32 and the
  filesystems of drivers, because Windows formats the others by letter.
- The filesystem and its options can only be selected in the window, not on the
  command line.
- The window and the installation program are in English and French only.
- It needs administrator rights.
- "Quick Format" does not erase the old files, they can be recovered. The full
  format of FAT32 overwrites the volume, but does not look for bad sectors.
- Windows Server 2025 and Windows 11 refuse the full format of a thinly
  provisioned volume, like a virtual disk, with NTFS and ReFS. This comes from
  Windows, its `format` command does the same. Use "Quick Format" there.
- During a format, automatic sleep is blocked, but not sleep that the user
  starts or that closing the lid starts.
- If the drive was exchanged after the confirmation, VolFormat refuses to format
  it. For NTFS, exFAT, FAT, UDF and ReFS a very short moment is not covered,
  between this check and the start of the function in Windows.

**Before version 1.1**, VolFormat does not have the last two protections: it
does not check the drive again after the confirmation, and the computer can go
to sleep during a format. Update older versions.

### What has not been tested

The automatic tests run on Windows Server 2022 (x64) with virtual disks. They
don't cover:

- Windows 10, Windows 11 and other versions of Windows Server. ReFS was also
  tried on Windows Server 2025 and Windows 11 Enterprise, but not on editions
  that can't create it
- `defrag X:` with the program of a real driver, the tests have a stand-in. This
  test also runs on Windows Server 2025
- Btrfs, it has a test of its own that is started by hand. It was run on Windows
  Server 2022 and 2025 with WinBtrfs 1.10
- real disks, USB sticks and card readers
- the x86 and ARM64 versions, they are only compiled
- the installation program and the right-click menu on a French Windows
- in Windows, disks with sectors of 4096 bytes, and a full format until its end,
  except for ReFS. For FAT32, both are tested on Linux with image files.

The installation program is not signed, Windows can show a warning.

## Compile

Open `VolFormat.sln` in Visual Studio 2022, or run

    msbuild VolFormat.sln /p:Configuration=Release /p:Platform=x64

for `x86`, `x64` and `ARM64`. The files are created in `build`. Then run
`makensis setup\volformat.nsi` (NSIS 3) for the installation program.

| Directory | |
|---|---|
| `src` | the program, and FAT32; one file for each language in `src/lang` |
| `sdk` | what a driver needs to add its filesystem |
| `samples` | a small library to start from |
| `setup` | the installation program |
| `tests` | tests, they run on GitHub for every push, those for Btrfs only by hand |

## Contribute

This project is open source. You can reuse it, modify it and share it. If
possible, propose your changes here, with an
[issue](https://github.com/Alfly-Alyx/VolFormat-windows/issues) or a
[pull request](https://github.com/Alfly-Alyx/VolFormat-windows/pulls), so that everyone
benefits from them.

## License

MIT, see [LICENSE](LICENSE). The files in `sdk` and `samples` can be copied into
a driver with another license, including the GPL.

The window is modelled on the one of fat32format by Ridgecrop Consultants. No
code of it is used.
