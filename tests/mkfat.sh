#!/bin/bash
# Checks the FAT32 filesystems of src/mkfat.c with fsck.fat (dosfstools), and
# with the driver of Linux when this runs as root.
cd "$(dirname "$0")" || exit 1
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cc -Wall -Wextra -Werror -O2 -o "$work/mkfat" mkfat_test.c ../src/mkfat.c || exit 1
bad=0

# size sector cluster offset label full expected
run() {
    img=$work/img; rm -f "$img"; truncate -s "$1" "$img"
    # an old ext superblock and NTFS boot sectors, all of it must disappear
    if [ "$6" = 0 ]; then
        printf 'NTFS    ' | dd of="$img" bs=1 seek=3 conv=notrunc status=none
        printf '\x53\xef' | dd of="$img" bs=1 seek=1080 conv=notrunc status=none
    fi
    got=$("$work/mkfat" "$img" "$2" "$3" "$4" "$5" "$6")
    text="size=$1 sector=$2 cluster=$3 offset=$4 label=$5 full=$6"
    if [ "$got" != "$7" ]; then echo "FAIL $text: $got, expected $7"; bad=1; return; fi
    [ "$got" = 0 ] || { echo "OK   $text refused ($got)"; return; }
    if ! out=$(fsck.fat -n -v "$img" 2>&1); then echo "FAIL $text"; echo "$out"; bad=1; return; fi
    if echo "$out" | grep -qiE 'differ|wrong|invalid|dirty'; then echo "FAIL $text"; echo "$out"; bad=1; return; fi
    type=$(blkid -p -s TYPE -o value "$img"); name=$(blkid -p -s LABEL -o value "$img")
    if [ "$type" != vfat ] || [ "$name" != "$5" ]; then echo "FAIL $text: $type '$name'"; bad=1; return; fi
    start=$(echo "$out" | sed -n 's/^Data area starts at byte \([0-9]*\).*/\1/p')
    used=$(echo "$out" | sed -n 's/^ *\([0-9]*\) bytes per cluster/\1/p')
    if [ $(((start + $4) % used)) != 0 ]; then echo "FAIL $text: not aligned"; bad=1; return; fi
    if [ "$(id -u)" = 0 ] && [ "$2" = 512 ]; then
        mkdir -p "$work/m"
        if mount -o loop "$img" "$work/m" 2>/dev/null; then
            head -c 3000000 /dev/urandom > "$work/data"; cp "$work/data" "$work/m/a long name.bin"
            umount "$work/m"; mount -o loop,ro "$img" "$work/m"
            cmp "$work/data" "$work/m/a long name.bin" || { echo "FAIL $text: data"; bad=1; }
            umount "$work/m"; text="$text, mounted"
            fsck.fat -n "$img" >/dev/null || { echo "FAIL $text: after writing"; bad=1; }
        fi
    fi
    echo "OK   $text -> cluster $used"
}

M=1048576
run 20M    512  0     $M TEST 0 -2          # FAT32 needs 65525 clusters
run 34M    512  0     $M TEST 0 0
run 64M    512  0     $M TEST 1 0
run 100M   512  0     0  ""   0 0
run 200M   512  0     32256 "A LABEL 11C" 0 0
run 256M   512  4096  $M TEST 0 -2
run 300M   512  4096  $M TEST 0 0
run 300M   512  0     $M TEST 1 0
run 200M   4096 0     $M TEST 0 -2
run 300M   4096 0     $M TEST 0 0
run 8G     512  0     $M TEST 0 0
run 33G    512  0     $M TEST 0 0           # Windows stops at 32 GB
run 120G   512  4096  $M TEST 0 0
run 1T     512  0     32256 TEST 0 0
run 1T     512  65536 $M TEST 0 0
run 1T     512  2048  $M TEST 0 -3          # too many clusters
run 2199023255040 512 0 $M TEST 0 0         # the maximum, 2^32 - 1 sectors
run 2T     512  0     $M TEST 0 -3
run 3T     4096 0     $M TEST 0 0
run 1G     512  3000  $M TEST 0 -1
run 1G     512  131072 $M TEST 0 -1
run 1000000001 512 0  $M TEST 0 0           # not a multiple of the sector size
exit $bad
