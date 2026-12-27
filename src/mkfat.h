/*
 * mkfat.h: creation of FAT32 filesystems.
 *
 * This part does not depend on Windows, all disk access is done through
 * the callbacks in MKFAT_PARAMS.
 */

#ifndef _MKFAT_H_
#define _MKFAT_H_

#include <stdint.h>

/* return codes, callbacks return 0 or a positive error code of their own */
#define MKFAT_OK            0
#define MKFAT_ERR_PARAM     (-1)    /* invalid cluster or sector size */
#define MKFAT_ERR_SMALL     (-2)    /* too small for this cluster size */
#define MKFAT_ERR_LARGE     (-3)    /* too large for this cluster size */
#define MKFAT_ERR_MEMORY    (-4)

typedef struct _MKFAT_PARAMS {

    uint64_t    VolumeSize;         /* in bytes */
    uint64_t    PartitionOffset;    /* in bytes from the start of the disk */
    uint32_t    SectorSize;         /* 512 to 4096 */
    uint32_t    ClusterSize;        /* in bytes, 0 for default */
    char        Label[11];          /* OEM code page, upper case, padded with
                                       spaces, all spaces for none */
    uint32_t    VolumeId;           /* should be random */
    uint16_t    Date;               /* local time in the format of FAT */
    uint16_t    Time;
    int         ZeroAll;            /* overwrite the whole volume first */

    /* Offset and Length are always multiples of SectorSize */
    int       (*Write)(void *Context, uint64_t Offset,
                       const void *Buffer, uint32_t Length);
    /* everything written so far must be on the disk when Flush returns */
    int       (*Flush)(void *Context);
    /* a non zero return value cancels the operation */
    int       (*Progress)(void *Context, unsigned Percent);
    void       *Context;

} MKFAT_PARAMS;

int MkFatFormat(const MKFAT_PARAMS *Params);

#endif /* _MKFAT_H_ */
