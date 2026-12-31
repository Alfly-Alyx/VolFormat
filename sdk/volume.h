/*
 * volume.h: access to a volume that gets formatted.
 *
 * VolFormat uses this for FAT32. Libraries for other filesystems can use it
 * too, but they don't have to.
 */

#ifndef _VOLUME_H_
#define _VOLUME_H_

#include <windows.h>
#include "volfmt.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _VOLUME {
    PCWSTR      Name;               /* NT path */
    HANDLE      Handle;
    PUCHAR      Buffer;             /* page aligned */
    ULONGLONG   Size;               /* in bytes */
    ULONGLONG   PartitionOffset;    /* from the start of the disk, 0 if
                                       there is no partition */
    ULONG       SectorSize;
} VOLUME, *PVOLUME;

/*
 * All functions return a Win32 error code.
 *
 * VolumeAcquire locks the volume and dismounts the old filesystem. It returns
 * ERROR_ACCESS_DENIED if the volume is in use and VOLFMT_FORCE is not set.
 */
DWORD VolumeAcquire(const VOLFMT_REQUEST *Request, PVOLUME Volume);

/* Offset and Length must be multiples of the sector size */
DWORD VolumeWrite(PVOLUME Volume, ULONGLONG Offset, const void *Data,
                  ULONG Length);

/*
 * Returns when everything is on the disk. Remove the signatures of the old
 * filesystem before the first call, the volume can get mounted again here.
 */
DWORD VolumeFlush(PVOLUME Volume);

/* unlocks the volume, Windows then looks for a filesystem on it again */
void VolumeRelease(const VOLFMT_REQUEST *Request, PVOLUME Volume);

/* the types of partitions that fit the new filesystem and stay as they are */
typedef enum _VOLUME_KEEP {
    VOLUME_KEEP_NONE,       /* Windows filesystems */
    VOLUME_KEEP_LINUX,      /* filesystems of Linux */
    VOLUME_KEEP_APPLE       /* APFS, HFS and HFS+ */
} VOLUME_KEEP;

/*
 * Changes the type of the partition after a successful format, to MbrType on a
 * MBR disk and to a normal Windows partition on a GPT disk. Windows gives no
 * drive letter to a partition with a type of another system. Does nothing for
 * the types of Windows itself, like recovery partitions.
 *
 * VolFormat does this after each format, also with the library of a driver.
 */
DWORD VolumeSetType(PCWSTR Name, BYTE MbrType, VOLUME_KEEP Keep);

#ifdef __cplusplus
}
#endif

#endif /* _VOLUME_H_ */
