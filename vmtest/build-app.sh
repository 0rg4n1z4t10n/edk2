#!/bin/bash
# build-app.sh: test disks for the drivers of STOCK, MAIN and ALL. Run in the edk2 checkout (submodules present). Output in $OUT.
set -e; here=$(cd "$(dirname "$0")" && pwd); export WORKSPACE=$PWD GCC_AARCH64_PREFIX=aarch64-linux-gnu-
make -s -C BaseTools -j$(nproc) > /dev/null; set +e; . ./edksetup.sh > /dev/null; set -e; ln -sfn "$here/VserTestPkg" VserTestPkg; mkdir -p $OUT
for v in stock:$STOCK main:$MAIN all:$ALL; do n=${v%%:*}; git checkout -q ${v#*:} -- OvmfPkg/VirtioSerialDxe
  for a in X64:x86_64 AARCH64:arm64; do build -q -n $(nproc) -t GCC -b RELEASE -a ${a%:*} -p VserTestPkg/VserTest.dsc > build.log 2>&1 || { tail -40 build.log; exit 1; }
    V=Build/VserTest/RELEASE_GCC/${a%:*}; "$here/mkimg.sh" $OUT/$n-${a#*:}.img ${a%:*} $V/VserTest.efi $V/Virtio10.efi $V/VirtioSerialDxe.efi; echo "$n $(md5sum $V/VirtioSerialDxe.efi)"; done
done; ls -la $OUT
