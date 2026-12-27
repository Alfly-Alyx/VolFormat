#!/bin/bash
# Checks the disks that tests/windows.ps1 has formatted, as root on Linux.
cd "$1" || exit 1
bad=0; mkdir -p m
fail() { echo "FAIL $*"; bad=1; }
for f in ext2 ext3 ext4 FAT32 SampleFS; do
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
    SampleFS)
        [ "$(dd if="$p" bs=1 skip=65536 count=8 status=none)" = SAMPLEFS ] || fail "$f" ;;
    esac
    [ $f = SampleFS ] || { mount -o ro "$p" m && umount m || fail "$f: mount"; }
    losetup -d "$loop"; echo "done $f"
done
exit $bad
