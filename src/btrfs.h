/*
 * btrfs.h: formatting of a Windows volume as Btrfs, with WinBtrfs.
 */

#ifndef _BTRFS_H_
#define _BTRFS_H_

#include "../sdk/volume.h"

/* TRUE if WinBtrfs is installed and its driver is running */
BOOL BtrfsAvailable(void);

/* TRUE if WinBtrfs has mounted the drive. Root is like "X:\". */
BOOL BtrfsIsMounted(PCWSTR Root);

/*
 * TRUE for a volume that WinBtrfs has created. Such a volume must not be
 * dismounted: Windows can stop with an error in IopParseDevice, because version
 * 1.10 of the driver removes the filesystem while something else is opening it.
 * The format command of Windows with ubtrfs.dll does the same.
 */
BOOL BtrfsIsDevice(PCWSTR Device);

/*
 * Removes the signature of Btrfs, if there is one. Windows doesn't overwrite it
 * with every filesystem, and WinBtrfs would use the volume again.
 */
DWORD BtrfsRemove(PVOLUME Volume);

/* the same interface as the libraries for other filesystems */
DWORD WINAPI BtrfsFormatVolume(const VOLFMT_REQUEST *Request);

#endif /* _BTRFS_H_ */
