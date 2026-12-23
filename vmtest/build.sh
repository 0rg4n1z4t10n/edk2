#!/bin/bash
# build.sh: test firmware and disks for the drivers of STOCK and FIX. Run in the edk2 checkout (submodules present). Output in $OUT.
set -e; here=$(cd "$(dirname "$0")" && pwd); export WORKSPACE=$PWD GCC_AARCH64_PREFIX=aarch64-linux-gnu-
make -s -C BaseTools -j$(nproc) > /dev/null; set +e; . ./edksetup.sh > /dev/null; set -e; ln -sfn "$here/VserTestPkg" VserTestPkg; git checkout -q -- OvmfPkg ArmVirtPkg; python3 "$here/testfw.py"; git apply -R --whitespace=nowarn "$here/cloudhv-memmap.patch"
b(){ echo "build $*"; build -q -n $(nproc) -t GCC "$@" > build.log 2>&1 || { tail -40 build.log; exit 1; }; }
for v in stock:$STOCK fix:$FIX; do n=${v%%:*}; git checkout -q ${v#*:} -- OvmfPkg/VirtioSerialDxe; o=$OUT/$n; mkdir -p $o
  b -b DEBUG -a X64 -p OvmfPkg/CloudHv/CloudHvX64.dsc; cp Build/CloudHvX64/DEBUG_GCC/FV/CLOUDHV.fd $o/
  b -b DEBUG -a X64 -p OvmfPkg/OvmfPkgX64.dsc; cp Build/OvmfX64/DEBUG_GCC/FV/OVMF_{CODE,VARS}.fd $o/
  b -b DEBUG -a X64 -p OvmfPkg/Bhyve/BhyveX64.dsc; cp Build/BhyveX64/DEBUG_GCC/FV/BHYVE_{CODE,VARS}.fd $o/
  # bhyve only offers named ports, for which the driver installs no serial port. This build treats them as consoles.
  python3 - <<'P'
p='OvmfPkg/VirtioSerialDxe/VirtioSerial.c'; s=open(p,newline='').read(); a='Dev->NumNamedPorts++;'; assert a in s
open(p,'w',newline='').write(s.replace(a,a+' VirtioSerialPortSetConsole (Dev, Control.Id); VirtioSerialPortSetDeviceOpen (Dev, Control.Id, 1);'))
P
  b -b DEBUG -a X64 -p OvmfPkg/Bhyve/BhyveX64.dsc; cp Build/BhyveX64/DEBUG_GCC/FV/BHYVE_CODE.fd $o/BHYVE_CODE-named.fd
  git checkout -q ${v#*:} -- OvmfPkg/VirtioSerialDxe
  b -b DEBUG -a AARCH64 -p ArmVirtPkg/ArmVirtKvmTool.dsc; cp Build/ArmVirtKvmTool-AARCH64/DEBUG_GCC/FV/KVMTOOL_EFI.fd $o/
  b -b DEBUG -a AARCH64 -p ArmVirtPkg/ArmVirtCloudHv.dsc; cp Build/ArmVirtCloudHv-AARCH64/DEBUG_GCC/FV/CLOUDHV_EFI.fd $o/
  # libkrun starts firmware the way Cloud Hypervisor does, but without ACPI tables.
  sed -i /CloudHvAcpiPlatformDxe.inf/d ArmVirtPkg/ArmVirtCloudHv.fdf; b -b DEBUG -a AARCH64 -p ArmVirtPkg/ArmVirtCloudHv.dsc; cp Build/ArmVirtCloudHv-AARCH64/DEBUG_GCC/FV/CLOUDHV_EFI.fd $o/KRUN_EFI.fd
  git checkout -q -- ArmVirtPkg OvmfPkg; python3 "$here/testfw.py"; git apply -R --whitespace=nowarn "$here/cloudhv-memmap.patch"; git checkout -q ${v#*:} -- OvmfPkg/VirtioSerialDxe
  for a in X64:x86_64 AARCH64:arm64; do b -b RELEASE -a ${a%:*} -p VserTestPkg/VserTest.dsc; V=Build/VserTest/RELEASE_GCC/${a%:*}
    "$here/mkimg.sh" $OUT/$n-${a#*:}.img ${a%:*} $V/VserTest.efi $V/Virtio10.efi $V/VirtioSerialDxe.efi; "$here/mkimg.sh" $OUT/plain-${a#*:}.img ${a%:*} $V/VserTest.efi; done
done; ls -la $OUT $OUT/*/
