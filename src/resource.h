#define IDI_MAIN        100
#define IDD_MAIN        101

#define IDC_DRIVE       1001
#define IDC_FS          1002
#define IDC_BLOCK       1003
#define IDC_LABEL       1004
#define IDC_QUICK       1005
#define IDC_PROGRESS    1006
#define IDC_LOG         1007
#define IDC_INFO        1008
#define IDC_DRIVE_TEXT  1009
#define IDC_FS_TEXT     1010
#define IDC_BLOCK_TEXT  1011
#define IDC_LABEL_TEXT  1012
#define IDC_OPTIONS_TEXT 1013

#ifndef IDC_STATIC
#define IDC_STATIC      (-1)
#endif

/* texts, see lang/en.rc */
#define IDS_SIZE_GB             200
#define IDS_SIZE_MB             201
#define IDS_NOT_FORMATTED       202
#define IDS_BYTES               203
#define IDS_DEFAULT             204
#define IDS_DRIVE               205
#define IDS_FS                  206
#define IDS_BLOCK               207
#define IDS_LABEL               208
#define IDS_OPTIONS             209
#define IDS_QUICK               210
#define IDS_START               211
#define IDS_CLOSE               212
#define IDS_CANCEL              213
#define IDS_CONFIRM             214
#define IDS_FORMATTING          215
#define IDS_CANCELLING          216
#define IDS_CANCELLED           217
#define IDS_COMPLETE            218
#define IDS_FAILED              219
#define IDS_FAILED_WHY          220
#define IDS_LOG_DRIVE           221
#define IDS_LOG_FS              222
#define IDS_LOG_BLOCK           223
#define IDS_LOG_IN_USE          224
#define IDS_IN_USE              225
#define IDS_NOT_STARTED         226
#define IDS_SELECT_DRIVE        227
#define IDS_NOT_OPENED          228
#define IDS_SYSTEM_VOLUME       229
#define IDS_NOT_USABLE          230
#define IDS_REFUSED             231
#define IDS_ERROR_BLOCK         232
#define IDS_ERROR_SMALL         233
#define IDS_ERROR_LARGE         234
#define IDS_ERROR_ALIGNMENT     235
#define IDS_ERROR_WINDOWS       236
#define IDS_ERROR_QUICK         237
#define IDS_ERROR_LABEL_LONG    238
#define IDS_ERROR_LABEL         239
#define IDS_ERROR_CHANGED       240
#define IDS_BTRFS_MOUNTED       241

/* explanations of the filesystems, up to 399 characters */
#define IDS_TIP_NTFS            300
#define IDS_TIP_EXFAT           301
#define IDS_TIP_FAT32           302
#define IDS_TIP_REFS            303
#define IDS_TIP_EXT2            304
#define IDS_TIP_EXT3            305
#define IDS_TIP_EXT4            306
#define IDS_TIP_XFS             307
#define IDS_TIP_REISERFS        308
#define IDS_TIP_FATX            309
#define IDS_TIP_XTAF            310
#define IDS_TIP_APFS            311
#define IDS_TIP_APFS_CASE       312
#define IDS_TIP_HFSPLUS         313
#define IDS_TIP_HFSPLUS_JOURNAL 314
#define IDS_TIP_HFSX            315
#define IDS_TIP_HFSX_JOURNAL    316
#define IDS_TIP_HFS             317
#define IDS_TIP_FAT             318
#define IDS_TIP_UDF             319
#define IDS_TIP_BTRFS           320

/* the installation program writes this number into the registry */
#define IDS_MENU                400
