/*
 * mkfat.c: creation of FAT32 filesystems.
 *
 * Written from the "Microsoft Extensible Firmware Initiative FAT32 File
 * System Specification". The only limits are the ones of FAT32 itself:
 *
 *   - the number of sectors has 32 bits, this is 2 TB with sectors of 512
 *     bytes and 16 TB with sectors of 4096 bytes
 *   - from 65525 to 268435445 clusters
 *
 * Layout: reserved sectors, two FATs, clusters. The number of reserved sectors
 * is chosen so that the clusters are aligned on the disk, what flash memory
 * and disks with physical sectors of 4096 bytes need to be fast.
 */

#include <stdlib.h>
#include <string.h>
#include "mkfat.h"

#define IO_SIZE             (1024 * 1024)
#define ALIGNMENT           (1024 * 1024)
#define MAX_CLUSTER_SIZE    65536
#define MIN_CLUSTERS        65525u
#define MAX_CLUSTERS        268435445u
#define MIN_RESERVED        32
#define FATS                2
#define FSINFO_SECTOR       1
#define BACKUP_SECTOR       6
#define ROOT_CLUSTER        2

typedef struct _LAYOUT {
    uint32_t    Sectors;            /* total */
    uint32_t    SectorsPerCluster;
    uint32_t    Reserved;
    uint32_t    FatSectors;         /* of one FAT */
    uint32_t    Clusters;
} LAYOUT;

typedef struct _STATE {
    const MKFAT_PARAMS *Params;
    uint8_t    *Zero;
    uint64_t    Total;              /* bytes to zero, for the progress */
    uint64_t    Done;
} STATE;

static void Put16(uint8_t *p, uint32_t Value)
{
    p[0] = (uint8_t)Value;
    p[1] = (uint8_t)(Value >> 8);
}

static void Put32(uint8_t *p, uint32_t Value)
{
    Put16(p, Value);
    Put16(p + 2, Value >> 16);
}

static uint32_t DefaultClusterSize(uint64_t Size)
{
    const uint64_t MB = 1024 * 1024, GB = 1024 * MB;

    /* the same as Windows up to 32 GB */
    if (Size <= 64 * MB) {
        return 512;
    }
    if (Size <= 128 * MB) {
        return 1024;
    }
    if (Size <= 256 * MB) {
        return 2048;
    }
    if (Size <= 8 * GB) {
        return 4096;
    }
    if (Size <= 16 * GB) {
        return 8192;
    }
    if (Size <= 32 * GB) {
        return 16384;
    }
    return Size <= 2048 * GB ? 32768 : 65536;
}

static int ComputeLayout(const MKFAT_PARAMS *Params, uint32_t ClusterSize,
                         LAYOUT *Layout)
{
    uint32_t    SectorSize = Params->SectorSize;
    uint64_t    Sectors = Params->VolumeSize / SectorSize;
    uint64_t    Start = Params->PartitionOffset / SectorSize;
    uint64_t    Clusters, FatSectors, Data, Align;

    if (ClusterSize < SectorSize || ClusterSize > MAX_CLUSTER_SIZE ||
        (ClusterSize & (ClusterSize - 1)) || ClusterSize / SectorSize > 128) {
        return MKFAT_ERR_PARAM;
    }
    if (Sectors > 0xFFFFFFFFu) {
        return MKFAT_ERR_LARGE;
    }

    Layout->Sectors = (uint32_t)Sectors;
    Layout->SectorsPerCluster = ClusterSize / SectorSize;

    /* large enough for all sectors, there will be fewer clusters than this */
    Clusters = Sectors / Layout->SectorsPerCluster;
    FatSectors = ((Clusters + 2) * 4 + SectorSize - 1) / SectorSize;

    /* don't waste space for the alignment on a small volume */
    Align = Params->VolumeSize >= 512ull * ALIGNMENT ? ALIGNMENT : ClusterSize;
    Align /= SectorSize;
    Data = Start + MIN_RESERVED + FATS * FatSectors;
    Data = (Data + Align - 1) / Align * Align - Start;
    if (Data >= Sectors) {
        return MKFAT_ERR_SMALL;
    }

    Clusters = (Sectors - Data) / Layout->SectorsPerCluster;
    if (Clusters < MIN_CLUSTERS) {
        return MKFAT_ERR_SMALL;
    }
    if (Clusters > MAX_CLUSTERS) {
        return MKFAT_ERR_LARGE;
    }

    Layout->FatSectors = (uint32_t)FatSectors;
    Layout->Reserved = (uint32_t)(Data - FATS * FatSectors);
    Layout->Clusters = (uint32_t)Clusters;
    return MKFAT_OK;
}

static int WriteZeros(STATE *State, uint64_t Offset, uint64_t Length)
{
    const MKFAT_PARAMS *Params = State->Params;
    uint32_t Size;
    int rc;

    while (Length) {
        Size = Length < IO_SIZE ? (uint32_t)Length : IO_SIZE;
        rc = Params->Write(Params->Context, Offset, State->Zero, Size);
        if (rc) {
            return rc;
        }
        Offset += Size;
        Length -= Size;
        State->Done += Size;
        /* 100 is only reported when everything is on the disk */
        rc = Params->Progress(Params->Context, (unsigned)
                              (State->Done * 99 / State->Total));
        if (rc) {
            return rc;
        }
    }
    return 0;
}

static void BuildBootSector(const MKFAT_PARAMS *Params, const LAYOUT *Layout,
                            uint8_t *b)
{
    uint64_t Hidden = Params->PartitionOffset / Params->SectorSize;
    int i, HasLabel = 0;

    for (i = 0; i < 11; i++) {
        HasLabel |= Params->Label[i] != ' ';
    }

    b[0] = 0xEB;                            /* jump to the code below */
    b[1] = 0x58;
    b[2] = 0x90;
    memcpy(b + 3, "MSWIN4.1", 8);           /* what the specification wants */
    Put16(b + 11, Params->SectorSize);
    b[13] = (uint8_t)Layout->SectorsPerCluster;
    Put16(b + 14, Layout->Reserved);
    b[16] = FATS;
    b[21] = 0xF8;                           /* fixed media */
    Put16(b + 24, 63);                      /* geometry, only for the BIOS */
    Put16(b + 26, 255);
    Put32(b + 28, Hidden > 0xFFFFFFFFu ? 0 : (uint32_t)Hidden);
    Put32(b + 32, Layout->Sectors);
    Put32(b + 36, Layout->FatSectors);
    Put32(b + 44, ROOT_CLUSTER);
    Put16(b + 48, FSINFO_SECTOR);
    Put16(b + 50, BACKUP_SECTOR);
    b[64] = 0x80;                           /* drive number */
    b[66] = 0x29;                           /* the next fields are valid */
    Put32(b + 67, Params->VolumeId);
    memcpy(b + 71, HasLabel ? Params->Label : "NO NAME    ", 11);
    memcpy(b + 82, "FAT32   ", 8);
    b[90] = 0xF4;                           /* not bootable: hlt, jmp $-1 */
    b[91] = 0xEB;
    b[92] = 0xFD;
    b[510] = 0x55;
    b[511] = 0xAA;
}

static int WriteStructures(STATE *State, const LAYOUT *Layout)
{
    const MKFAT_PARAMS *Params = State->Params;
    uint32_t    SectorSize = Params->SectorSize;
    uint8_t    *Buffer, *b;
    uint64_t    Offset;
    uint32_t    i;
    int         rc = 0;

    /* boot sector, FSInfo and the third boot sector with only a signature */
    Buffer = (uint8_t *)calloc(3, SectorSize);
    if (Buffer == NULL) {
        return MKFAT_ERR_MEMORY;
    }

    /* the first entries of the FATs: media type, flags, root directory */
    Put32(Buffer, 0x0FFFFFF8);
    Put32(Buffer + 4, 0x0FFFFFFF);
    Put32(Buffer + 8, 0x0FFFFFFF);
    for (i = 0; i < FATS && rc == 0; i++) {
        Offset = Layout->Reserved + (uint64_t)i * Layout->FatSectors;
        rc = Params->Write(Params->Context, Offset * SectorSize, Buffer,
                           SectorSize);
    }

    /* the label is an entry of the root directory */
    if (rc == 0 && memcmp(Params->Label, "           ", 11) != 0) {
        memset(Buffer, 0, SectorSize);
        memcpy(Buffer, Params->Label, 11);
        if (Buffer[0] == 0xE5) {
            Buffer[0] = 0x05;               /* 0xE5 means deleted */
        }
        Buffer[11] = 0x08;
        Put16(Buffer + 22, Params->Time);
        Put16(Buffer + 24, Params->Date);
        Offset = Layout->Reserved + (uint64_t)FATS * Layout->FatSectors;
        rc = Params->Write(Params->Context, Offset * SectorSize, Buffer,
                           SectorSize);
    }

    if (rc == 0) {
        memset(Buffer, 0, 3 * SectorSize);
        BuildBootSector(Params, Layout, Buffer);
        b = Buffer + SectorSize;
        Put32(b, 0x41615252);
        Put32(b + 484, 0x61417272);
        Put32(b + 488, Layout->Clusters - 1);
        Put32(b + 492, ROOT_CLUSTER + 1);
        Put32(b + 508, 0xAA550000);
        Put32(Buffer + 2 * SectorSize + 508, 0xAA550000);
        rc = Params->Write(Params->Context, BACKUP_SECTOR * SectorSize,
                           Buffer, 3 * SectorSize);
    }

    /* the filesystem exists when the first boot sector is there */
    if (rc == 0) {
        rc = Params->Flush(Params->Context);
    }
    if (rc == 0) {
        rc = Params->Write(Params->Context, 0, Buffer, 3 * SectorSize);
    }
    if (rc == 0) {
        rc = Params->Flush(Params->Context);
    }

    free(Buffer);
    return rc;
}

int MkFatFormat(const MKFAT_PARAMS *Params)
{
    STATE       State;
    LAYOUT      Layout;
    uint32_t    SectorSize = Params->SectorSize, ClusterSize;
    uint64_t    Size, Metadata, Tail;
    int         rc;

    if (SectorSize < 512 || SectorSize > 4096 ||
        (SectorSize & (SectorSize - 1))) {
        return MKFAT_ERR_PARAM;
    }

    ClusterSize = Params->ClusterSize;
    if (ClusterSize) {
        rc = ComputeLayout(Params, ClusterSize, &Layout);
    } else {
        ClusterSize = DefaultClusterSize(Params->VolumeSize);
        if (ClusterSize < SectorSize) {
            ClusterSize = SectorSize;
        }
        rc = ComputeLayout(Params, ClusterSize, &Layout);
        while (rc == MKFAT_ERR_SMALL && ClusterSize > SectorSize) {
            ClusterSize /= 2;
            rc = ComputeLayout(Params, ClusterSize, &Layout);
        }
    }
    if (rc) {
        return rc;
    }

    memset(&State, 0, sizeof(State));
    State.Params = Params;
    State.Zero = (uint8_t *)calloc(1, IO_SIZE);
    if (State.Zero == NULL) {
        return MKFAT_ERR_MEMORY;
    }

    Size = Params->VolumeSize / SectorSize * SectorSize;
    /* up to the end of the root directory */
    Metadata = ((uint64_t)Layout.Reserved + (uint64_t)FATS * Layout.FatSectors +
                Layout.SectorsPerCluster) * SectorSize;
    Tail = IO_SIZE;                         /* a volume has at least 32 MB */
    State.Total = 2 * Tail + (Params->ZeroAll ? Size : Metadata);

    /*
     * First remove the signatures of the old filesystem at both ends of the
     * volume. An interrupted format then leaves nothing that looks valid.
     */
    rc = WriteZeros(&State, 0, IO_SIZE);
    if (rc == 0) {
        rc = WriteZeros(&State, Size - Tail, Tail);
    }
    if (rc == 0) {
        rc = Params->Flush(Params->Context);
    }
    if (rc == 0) {
        rc = WriteZeros(&State, 0, Params->ZeroAll ? Size : Metadata);
    }
    if (rc == 0) {
        rc = WriteStructures(&State, &Layout);
    }

    free(State.Zero);
    return rc;
}
