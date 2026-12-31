/*
 * driver.h: finds out which driver a volume belongs to, with the signatures
 * that the drivers have in the registry, see volchk.h. Nothing is written to
 * the volume.
 */

#ifndef _DRIVER_H_
#define _DRIVER_H_

#include <windows.h>

#define NAME_LENGTH         32
#define SIGNATURES_LENGTH   1024

typedef struct _DRIVER {
    WCHAR   Name[NAME_LENGTH];
    WCHAR   File[MAX_PATH];         /* from the registry, not checked */
    REGSAM  View;                   /* where its key is */
    BOOL    WinBtrfs;               /* not in the registry, see btrfs.h */
} DRIVER;

/*
 * Name is an NT path: \??\X: or \Device\... Value is the name of the value in
 * the registry with the path of a file. With Required a driver without this
 * value is ignored, otherwise its File is empty.
 *
 * Returns an error code if the volume can't be read. Otherwise either Foreign
 * is the name of a filesystem that belongs to someone else, or Count is the
 * number of drivers that fit. Only use Found[0] if it is 1, there can be the
 * rest of an old filesystem on the volume. The volume is closed again.
 *
 * Btrfs is known without the registry, unless a driver has registered it. It
 * is only certain when BtrfsOpen has found the driver.
 */
DWORD FindDriver(PCWSTR Name, PCWSTR Value, BOOL Required, DRIVER Found[2],
                 int *Count, const char **Foreign);

#endif /* _DRIVER_H_ */
