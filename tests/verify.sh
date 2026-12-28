#!/bin/bash
# Checks the disks that tests/windows.ps1 has formatted, as root on Linux.
cd "$1" || exit 1
bad=0; mkdir -p m
fail() { echo "FAIL $*"; bad=1; }
# Windows only writes the label of FAT to the root directory. fsck.fat tells
# this and returns 1, anything else that it finds is an error.
check_fat() {
    local out rc
    out=$(LC_ALL=C fsck.fat -n "$1" 2>&1); rc=$?
    echo "$out"
    [ $rc = 0 ] && return 0
    [ $rc = 1 ] && ! echo "$out" | grep -vE \
        '^$|^fsck\.fat |^There is no label in boot sector, but there is volume label|^  Auto-copying volume label from root|^Leaving filesystem unchanged\.$|: [0-9]+ files, [0-9]+/[0-9]+ clusters$'
}
for f in ext2 ext3 ext4 FAT32 FAT UDF SampleFS; do
    # a fixed VHD is the plain disk followed by a footer
    loop=$(losetup -f --show -r -P "$f.vhd"); p=${loop}p1
    # the device of the partition appears a moment later
    udevadm settle
    for i in $(seq 50); do blockdev --getsize64 "$p" >/dev/null 2>&1 && break; sleep 0.1; done
    case $f in
    ext*)
        [ "$(blkid -p -s TYPE -o value "$p")" = "$f" ] || fail "$f: type"
        [ "$(blkid -p -s LABEL -o value "$p")" = TEST ] || fail "$f: label"
        e2fsck -fn "$p" || fail "$f: e2fsck" ;;
    FAT32)
        [ "$(blkid -p -s LABEL -o value "$p")" = TEST ] || fail "$f: label"
        fsck.fat -n "$p" || fail "$f: fsck.fat" ;;
    FAT)
        [ "$(blkid -p -s VERSION -o value "$p")" = FAT16 ] || fail "$f: version"
        [ "$(blkid -p -s LABEL -o value "$p")" = TEST ] || fail "$f: label"
        check_fat "$p" || fail "$f: fsck.fat" ;;
    UDF)
        [ "$(blkid -p -s TYPE -o value "$p")" = udf ] || fail "$f: type"
        [ "$(blkid -p -s LABEL -o value "$p")" = TEST ] || fail "$f: label"
        blkid -p "$p" ;;
    SampleFS)
        [ "$(dd if="$p" bs=1 skip=65536 count=8 status=none)" = SAMPLEFS ] || fail "$f" ;;
    esac
    [ $f = SampleFS ] || { mount -o ro "$p" m && umount m || fail "$f: mount"; }
    losetup -d "$loop"; echo "done $f"
done
exit $bad
