/*
 * samplefs.c: the smallest library that adds a filesystem to VolFormat.
 *
 * "SampleFS" is only a superblock, no driver can mount it. Copy this file
 * together with sdk/volfmt.h, sdk/volume.h and sdk/volume.c, and replace
 * CreateFileSystem with the code for the real filesystem.
 */

#include <windows.h>
#include <string.h>
#include "../sdk/volume.h"

#define CHUNK_SIZE      (1024 * 1024)
#define SUPER_OFFSET    65536

typedef struct _SAMPLE_SUPER {
    char        Magic[8];           /* "SAMPLEFS" */
    ULONGLONG   VolumeSize;
    ULONG       BlockSize;
    char        Label[68];          /* UTF-8 */
} SAMPLE_SUPER;

static DWORD WriteZeros(const VOLFMT_REQUEST *Request, PVOLUME Volume,
                        const void *Zeros, ULONGLONG Offset, ULONGLONG Length)
{
    ULONGLONG   Done;
    ULONG       Size;
    DWORD       rc;

    for (Done = 0; Done < Length; Done += Size) {
        Size = Length - Done < CHUNK_SIZE ? (ULONG)(Length - Done) : CHUNK_SIZE;
        rc = VolumeWrite(Volume, Offset + Done, Zeros, Size);
        if (rc) {
            return rc;
        }
        /* keep 100 for the end, when everything is on the disk */
        if (!Request->Progress(Request->Context,
                               (ULONG)((Done + Size) * 99 / Length))) {
            return ERROR_CANCELLED;
        }
    }
    return ERROR_SUCCESS;
}

static DWORD CreateFileSystem(const VOLFMT_REQUEST *Request, PVOLUME Volume,
                              const SAMPLE_SUPER *Super, PUCHAR Buffer)
{
    ULONGLONG   Size = Volume->Size / Volume->SectorSize * Volume->SectorSize;
    DWORD       rc;

    /* first remove what other filesystems have at both ends of a volume */
    rc = VolumeWrite(Volume, 0, Buffer, CHUNK_SIZE);
    if (rc == ERROR_SUCCESS) {
        rc = VolumeWrite(Volume, Size - CHUNK_SIZE, Buffer, CHUNK_SIZE);
    }
    if (rc == ERROR_SUCCESS && !(Request->Flags & VOLFMT_QUICK)) {
        rc = WriteZeros(Request, Volume, Buffer, 0, Size);
    }

    /* a real filesystem writes its metadata here */

    /* the superblock is last, an interrupted format must not look valid */
    if (rc == ERROR_SUCCESS) {
        rc = VolumeFlush(Volume);
    }
    if (rc == ERROR_SUCCESS) {
        memcpy(Buffer, Super, sizeof(*Super));
        rc = VolumeWrite(Volume, SUPER_OFFSET, Buffer, Volume->SectorSize);
    }
    if (rc == ERROR_SUCCESS) {
        rc = VolumeFlush(Volume);
    }
    return rc;
}

DWORD WINAPI FormatVolume(const VOLFMT_REQUEST *Request)
{
    SAMPLE_SUPER    Super;
    VOLUME          Volume;
    PUCHAR          Buffer;
    DWORD           rc;

    /* check everything that is possible before the volume is touched */
    if (Request == NULL || Request->Size < sizeof(VOLFMT_REQUEST)) {
        return ERROR_INVALID_PARAMETER;
    }
    memset(&Super, 0, sizeof(Super));
    memcpy(Super.Magic, "SAMPLEFS", 8);
    Super.BlockSize = Request->BlockSize ? Request->BlockSize : 4096;
    if (Super.BlockSize != 4096 && Super.BlockSize != 8192) {
        return ERROR_INVALID_PARAMETER;
    }
    if (Request->Label && Request->Label[0] &&
        !WideCharToMultiByte(CP_UTF8, 0, Request->Label, -1, Super.Label,
                             sizeof(Super.Label), NULL, NULL)) {
        return ERROR_LABEL_TOO_LONG;
    }

    Buffer = (PUCHAR)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, CHUNK_SIZE);
    if (Buffer == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    rc = VolumeAcquire(Request, &Volume);
    if (rc == ERROR_SUCCESS) {
        Super.VolumeSize = Volume.Size;
        if (Volume.Size < 4 * CHUNK_SIZE) {
            rc = ERROR_DISK_FULL;
        } else {
            rc = CreateFileSystem(Request, &Volume, &Super, Buffer);
        }
        VolumeRelease(Request, &Volume);
    }
    HeapFree(GetProcessHeap(), 0, Buffer);

    if (rc == ERROR_SUCCESS) {
        Request->Progress(Request->Context, 100);
    }
    return rc;
}
