/*
 * fat32.c: formatting of a Windows volume as FAT32.
 *
 * The function in Windows refuses volumes over 32 GB in most versions, this
 * one only has the limits of FAT32.
 */

#include <windows.h>
#include <string.h>
#include "../sdk/volume.h"
#include "fat32.h"
#include "mkfat.h"

/* SystemFunction036 in advapi32, there since Windows XP */
BOOLEAN NTAPI SystemFunction036(PVOID Buffer, ULONG Length);
#define RtlGenRandom SystemFunction036

typedef struct _FAT32_CONTEXT {
    const VOLFMT_REQUEST   *Request;
    VOLUME                  Volume;
} FAT32_CONTEXT;

static int Fat32Write(void *Context, uint64_t Offset, const void *Buffer,
                      uint32_t Length)
{
    return (int)VolumeWrite(&((FAT32_CONTEXT *)Context)->Volume, Offset,
                            Buffer, Length);
}

static int Fat32Flush(void *Context)
{
    return (int)VolumeFlush(&((FAT32_CONTEXT *)Context)->Volume);
}

static int Fat32Progress(void *Context, unsigned Percent)
{
    const VOLFMT_REQUEST *Request = ((FAT32_CONTEXT *)Context)->Request;

    return Request->Progress(Request->Context, Percent) ? 0 : ERROR_CANCELLED;
}

/* Target has 11 bytes */
static DWORD ConvertLabel(PCWSTR Label, char *Target)
{
    WCHAR   Upper[12];
    char    Oem[32];
    BOOL    Replaced = FALSE;
    int     Length, i;

    memset(Target, ' ', 11);
    if (Label == NULL || Label[0] == 0) {
        return ERROR_SUCCESS;
    }
    if (wcslen(Label) > 11) {
        return ERROR_LABEL_TOO_LONG;
    }

    lstrcpynW(Upper, Label, ARRAYSIZE(Upper));
    CharUpperW(Upper);
    Length = WideCharToMultiByte(CP_OEMCP, WC_NO_BEST_FIT_CHARS, Upper, -1,
                                 Oem, sizeof(Oem), NULL, &Replaced);
    if (Length == 0 || Replaced) {
        return ERROR_INVALID_NAME;
    }
    Length--;
    if (Length > 11) {
        return ERROR_LABEL_TOO_LONG;
    }
    for (i = 0; i < Length; i++) {
        if ((UCHAR)Oem[i] < 0x20 || strchr("\"*+,./:;<=>?[\\]|", Oem[i])) {
            return ERROR_INVALID_NAME;
        }
    }
    if (Oem[0] == ' ') {
        return ERROR_INVALID_NAME;
    }
    memcpy(Target, Oem, Length);

    return ERROR_SUCCESS;
}

DWORD Fat32CheckLabel(PCWSTR Label)
{
    char Target[11];

    return ConvertLabel(Label, Target);
}

static DWORD ConvertError(int rc)
{
    switch (rc) {
    case MKFAT_ERR_PARAM:
        return ERROR_INVALID_PARAMETER;
    case MKFAT_ERR_SMALL:
        return ERROR_DISK_FULL;
    case MKFAT_ERR_LARGE:
        return ERROR_NOT_SUPPORTED;
    case MKFAT_ERR_MEMORY:
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    return (DWORD)rc;
}

DWORD WINAPI Fat32FormatVolume(const VOLFMT_REQUEST *Request)
{
    FAT32_CONTEXT   Context;
    MKFAT_PARAMS    Params;
    SYSTEMTIME      Now;
    DWORD           rc;

    memset(&Params, 0, sizeof(Params));
    rc = ConvertLabel(Request->Label, Params.Label);
    if (rc) {
        return rc;
    }
    if (!RtlGenRandom(&Params.VolumeId, sizeof(Params.VolumeId))) {
        return ERROR_GEN_FAILURE;
    }
    GetLocalTime(&Now);
    Params.Date = (uint16_t)(((Now.wYear - 1980) << 9) | (Now.wMonth << 5) |
                             Now.wDay);
    Params.Time = (uint16_t)((Now.wHour << 11) | (Now.wMinute << 5) |
                             (Now.wSecond / 2));

    Context.Request = Request;
    rc = VolumeAcquire(Request, &Context.Volume);
    if (rc) {
        return rc;
    }

    Params.VolumeSize = Context.Volume.Size;
    Params.PartitionOffset = Context.Volume.PartitionOffset;
    Params.SectorSize = Context.Volume.SectorSize;
    Params.ClusterSize = Request->BlockSize;
    Params.ZeroAll = !(Request->Flags & VOLFMT_QUICK);
    Params.Write = Fat32Write;
    Params.Flush = Fat32Flush;
    Params.Progress = Fat32Progress;
    Params.Context = &Context;

    rc = ConvertError(MkFatFormat(&Params));
    VolumeRelease(Request, &Context.Volume);
    if (rc == ERROR_SUCCESS) {
        Request->Progress(Request->Context, 100);
    }

    return rc;
}
