/*
 * fat32.h: formatting of a Windows volume as FAT32.
 */

#ifndef _FAT32_H_
#define _FAT32_H_

#include "../sdk/volfmt.h"

/* the same interface as the libraries for other filesystems */
DWORD WINAPI Fat32FormatVolume(const VOLFMT_REQUEST *Request);

/* the error for a label that FAT32 and FAT can't have */
DWORD Fat32CheckLabel(PCWSTR Label);

#endif /* _FAT32_H_ */
