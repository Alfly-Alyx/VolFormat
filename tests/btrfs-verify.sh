#!/bin/bash
# Checks the Btrfs disks that tests/btrfs.ps1 has used, as root on Linux.
cd "$1" || exit 1
bad=0; mkdir -p m
fail() { echo "FAIL $*"; bad=1; }
for f in *.vhd; do
    echo "--- $f"
    loop=$(losetup -f --show -r -P "$f"); p=${loop}p1; udevadm settle; sleep 1
    blkid -p "$p"
    btrfs check --readonly "$p" 2>&1 || fail "$f: check"
    btrfs inspect-internal dump-super "$p" | grep -E 'label|flags|sectorsize|nodesize'
    if mount -o ro "$p" m; then
        ls -la m
        [ ! -f m/sums ] || (cd m; sha256sum -c sums) || { [ "$f" = both.vhd ] || fail "$f: files"; }
        umount m
    else fail "$f: mount"; fi
    if [ "$f" != both.vhd ]; then btrfs check --readonly --check-data-csum "$p" >/dev/null 2>&1 || fail "$f: checksums"; fi
    losetup -d "$loop"
done
exit $bad
