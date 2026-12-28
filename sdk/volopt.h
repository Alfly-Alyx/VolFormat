/*
 * volopt.h: how a driver lets "defrag X:" optimize its volumes, see also
 * defrag/defrag.c.
 *
 * defrag.exe only accepts the filesystems of Microsoft. defrag.com of VolFormat
 * starts the program of the driver instead, if all volumes on the command line
 * belong to a driver. The values are in the same key as those for chkdsk, see
 * volchk.h, and "Signatures" is used in the same way. "Library" is not needed.
 *
 *   HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\Checkers\<name>
 *
 *   OptimizeProgram    REG_SZ   Full path of an .exe, without quotes and
 *                      or       arguments, in a directory where only
 *                      REG_EXPAND_SZ  administrators can write.
 *   OptimizeArguments  REG_SZ   Arguments for "defrag X:" and "defrag X: /O",
 *                               the best for this type of disk.
 *   OptimizeAnalyze    REG_SZ   the same for /A, must not write anything
 *   OptimizeDefrag     REG_SZ   the same for /D
 *   OptimizeTrim       REG_SZ   the same for /L
 *
 * %1 in the arguments is replaced by the drive, for example "X:", and must be
 * there. Without a value the option is not available. For example for ext:
 *
 *   OptimizeProgram    C:\Program Files\Ext2Fsd\Ext2Defrag.exe
 *   OptimizeArguments  %1
 *   OptimizeAnalyze    %1 /A
 *
 * The program
 * - looks at the filesystem again, and changes nothing if it is not its own
 * - writes to its standard output, without a window and without questions
 * - returns 0 if it has done what was asked, this is the exit code of defrag.
 *   For OptimizeArguments that is also 0, with a message, if there is nothing
 *   to do for this disk, for example a solid-state drive without TRIM. If one
 *   task was asked for and is not possible, like OptimizeTrim without TRIM, it
 *   is not 0.
 * - never optimizes a disk that is already being optimized. All programs have
 *   the same mutex for this, for each physical disk of the volume, in ascending
 *   order. If the number of the disk can't be found, for example because
 *   VeraCrypt refuses IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, it takes
 *   VOLOPT_MUTEX_NO_DISK. defrag.com takes none of them.
 */

#ifndef _VOLOPT_H_
#define _VOLOPT_H_

/* followed by the number of the disk in decimal, not needed only to analyze */
#define VOLOPT_MUTEX    L"Global\\VolFormatOptimize-Disk"
#define VOLOPT_MUTEX_NO_DISK    L"Global\\VolFormatOptimize-NoDisk"

#define VOLOPT_PROGRAM  L"OptimizeProgram"
#define VOLOPT_BEST     L"OptimizeArguments"
#define VOLOPT_ANALYZE  L"OptimizeAnalyze"
#define VOLOPT_DEFRAG   L"OptimizeDefrag"
#define VOLOPT_TRIM     L"OptimizeTrim"

#endif /* _VOLOPT_H_ */
