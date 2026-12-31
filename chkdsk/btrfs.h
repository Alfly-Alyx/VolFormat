/*
 * btrfs.h: what the driver WinBtrfs can do with its volumes.
 *
 * Others have made this driver, and it registers nothing for chkdsk or defrag.
 * Its library ubtrfs.dll has a function ChkdskEx that checks nothing and has
 * other parameters than Windows uses now, so it must not be called. But the
 * driver itself can scrub a volume and trim its free space.
 */

#ifndef _BTRFS_H_
#define _BTRFS_H_

#include <windows.h>

#define BTRFS_NAME          L"Btrfs"
#define BTRFS_SIGNATURE     L"65600:5F42485266535F4D"

typedef struct _BTRFS_RESULT {
    ULONGLONG   Bytes;              /* that have been read */
    ULONG       Corrected;          /* errors */
    ULONG       Left;               /* errors without a second copy */
} BTRFS_RESULT;

/* File is NULL to report only the progress. Returns FALSE to cancel. */
typedef BOOL (*BTRFS_CALLBACK)(ULONG Percent, PCWSTR File);

/*
 * Name is an NT path, \??\X: or \Device\... Returns ERROR_UNRECOGNIZED_VOLUME
 * if WinBtrfs has not mounted this volume.
 */
DWORD BtrfsOpen(PCWSTR Name, PHANDLE Handle);

/*
 * Reads everything that is used and compares it with the checksums. The driver
 * always corrects what it can, there is no way to only look.
 */
DWORD BtrfsScrub(HANDLE Handle, BTRFS_CALLBACK Callback, BTRFS_RESULT *Result);

/* TRUE if the driver uses TRIM for this volume */
BOOL BtrfsHasTrim(HANDLE Handle);

/*
 * Trims the space that belongs to no block group, and gives back the empty
 * block groups first. The driver trims the rest when files are deleted.
 */
DWORD BtrfsTrim(HANDLE Handle);

#endif /* _BTRFS_H_ */
