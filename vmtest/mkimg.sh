#!/bin/bash
# mkimg.sh OUT ARCH(X64|AARCH64) VserTest.efi [driver.efi...]: FAT disk that boots straight into the test
set -e; o=$1; n=BOOTX64.EFI; [ $2 = AARCH64 ] && n=BOOTAA64.EFI; t=$3; shift 3
rm -f $o; truncate -s ${SIZE:-34M} $o; mkfs.vfat -F 32 -s 1 $o >/dev/null; mmd -i $o ::/EFI ::/EFI/BOOT; mcopy -i $o $t ::/EFI/BOOT/$n; for f in "$@"; do mcopy -i $o $f ::/; done
