#!/bin/bash
# Creates Btrfs disks with and without errors for tests/btrfs.ps1, as root.
set -e
cd "$1"; mkdir -p m
for name in good one both; do
    truncate -s 300M p.img
    # all files are written twice
    mkfs.btrfs -q -f -L "${name^^}" -d dup -m dup p.img
    mount -o loop p.img m
    yes 'the same text in every line' | head -c 3000000 >m/good.txt
    yes 'DAMAGED-PATTERN-0123456789' | head -c 200000 >m/file.txt
    (cd m; sha256sum good.txt file.txt >sums)
    umount m
    # change one byte in the copies
    python3 - p.img "$name" <<'P'
import sys, re
d = bytearray(open(sys.argv[1], 'rb').read()); p = b'DAMAGED-PATTERN-0123456789\n' * 20
n = []; i = d.find(p)
while i >= 0:
    if not n or i > n[-1] + 1000000: n.append(i)
    i = d.find(p, i + 1000000)
print(sys.argv[2], 'copies at', n); assert len(n) == 2
for i in n[:{'good': 0, 'one': 1, 'both': 2}[sys.argv[2]]]: d[i + 5] ^= 0xFF
open(sys.argv[1], 'wb').write(d)
P
    truncate -s 310M d.raw; echo '2048,614400,83' | sfdisk -q d.raw
    dd if=p.img of=d.raw bs=1M seek=1 conv=notrunc,sparse status=none
    qemu-img convert -O vpc -o subformat=fixed,force_size=on d.raw "$name.vhd"
    rm p.img d.raw
done
rmdir m; ls -l
