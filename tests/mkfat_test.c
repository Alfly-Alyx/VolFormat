/*
 * mkfat_test.c: creates a FAT32 filesystem in a file.
 *
 * Usage: mkfat_test file sector-size cluster-size partition-offset label full
 */

#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/mkfat.h"

static uint32_t SectorSize;
static uint64_t FileSize;

static int Write(void *Context, uint64_t Offset, const void *Buffer,
                 uint32_t Length)
{
    if (Offset % SectorSize || Length % SectorSize ||
        Offset + Length > FileSize) {
        fprintf(stderr, "bad write at %llu, length %u\n",
                (unsigned long long)Offset, Length);
        exit(2);
    }
    return fseeko((FILE *)Context, (off_t)Offset, SEEK_SET) ||
           fwrite(Buffer, 1, Length, (FILE *)Context) != Length;
}

static int Flush(void *Context)
{
    return fflush((FILE *)Context);
}

static int Progress(void *Context, unsigned Percent)
{
    static unsigned Last;

    (void)Context;
    if (Percent > 100 || Percent < Last) {
        fprintf(stderr, "bad progress %u\n", Percent);
        exit(2);
    }
    Last = Percent;
    return 0;
}

int main(int argc, char **argv)
{
    MKFAT_PARAMS Params;
    FILE *File;
    int rc;

    if (argc != 7 || (File = fopen(argv[1], "r+b")) == NULL) {
        return 2;
    }
    fseeko(File, 0, SEEK_END);
    FileSize = (uint64_t)ftello(File);

    memset(&Params, 0, sizeof(Params));
    Params.VolumeSize = FileSize;
    Params.SectorSize = SectorSize = (uint32_t)atoi(argv[2]);
    Params.ClusterSize = (uint32_t)atoi(argv[3]);
    Params.PartitionOffset = strtoull(argv[4], NULL, 10);
    memset(Params.Label, ' ', 11);
    memcpy(Params.Label, argv[5], strlen(argv[5]) > 11 ? 11 : strlen(argv[5]));
    Params.ZeroAll = atoi(argv[6]);
    Params.VolumeId = 0x12345678;
    Params.Date = (46 << 9) | (12 << 5) | 27;
    Params.Write = Write;
    Params.Flush = Flush;
    Params.Progress = Progress;
    Params.Context = File;

    rc = MkFatFormat(&Params);
    fclose(File);
    printf("%d\n", rc);
    return rc != 0;
}
