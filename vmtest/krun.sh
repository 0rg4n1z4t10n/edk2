#!/bin/bash
# krun.sh FW-DIR VERSION: libkrun (and kvmtool, Cloud Hypervisor) on arm64 Linux, whose KVM runs on QEMU's emulated EL2
set -e; fw=$(realpath $1); here=$(cd "$(dirname "$0")" && pwd); mkdir -p k && cd k
curl -sfL https://github.com/containers/libkrun/archive/refs/tags/$2.tar.gz | tar xz; (cd libkrun-${2#v} && make BLK=1 > ../krun-build.log 2>&1) || { tail -30 krun-build.log; exit 1; }
L=$PWD/libkrun-${2#v}; so=$(ls $L/target/release/libkrun.so.* | grep -v '\.d$' | head -1); mkdir -p r/{bin,lib,dev,proc,sys,work,root}; cp $so r/lib/libkrun.so.1; ln -sf libkrun.so.1 r/lib/libkrun.so
gcc -O2 -I$L/include -o r/bin/krunfw $here/krunfw.c -Lr/lib -lkrun; gcc -O2 -static -o r/bin/ptyrun $here/ptyrun.c
for f in r/bin/krunfw r/lib/libkrun.so.1; do LD_LIBRARY_PATH=r/lib ldd $f | grep -o '/[^ ]*' ; done | sort -u | while read x; do case $x in *libkrun*|r/*) ;; /lib/ld-*) cp -L $x r/lib/;; *) cp -L $x r/lib/;; esac; done
cp /bin/busybox r/bin/; apt-get download linux-image-unsigned-$(uname -r | sed 's/azure/generic/') 2>/dev/null || { K=$(apt-cache search --names-only '^linux-image-unsigned-6.8.0-[0-9]*-generic$' | awk '{print $1}' | sort -V | tail -1); apt-get download $K; }
dpkg-deb -x linux-image-unsigned*.deb kern; V=$(ls kern/boot/vmlinuz-*)
cat > r/init <<'I'
#!/bin/busybox sh
/bin/busybox --install -s /bin; export PATH=/bin LD_LIBRARY_PATH=/lib
mount -t devtmpfs dev /dev; mount -t proc proc /proc; mount -t sysfs sys /sys; mkdir -p /dev/pts /dev/shm /tmp; mount -t devpts pts /dev/pts; mount -t tmpfs tmp /work; mount -t tmpfs tmp /tmp
cd /work; tar xf /dev/vda; ip link set lo up; ls -la /dev/kvm
for v in stock fix; do for p in "" two; do cp plain-arm64.img d.img; SERIAL=krun-$v$p.serial ptyrun 130 krun-$v$p.console krunfw $v/CLOUDHV_EFI.fd d.img $p 2> krun-$v$p.log; echo "== krun-$v$p: $(tail -1 krun-$v$p.log), $(wc -c < krun-$v$p.console) bytes, up $(cut -d. -f1 /proc/uptime) s"; dd if=d.img of=krun-$v$p.img bs=1M count=8 2>/dev/null; done; done
tar cf /dev/vdb *.console *.log *.serial; sync; poweroff -f
I
chmod +x r/init; (cd r && find . | cpio -o -H newc 2>/dev/null | gzip -1 > ../ir.gz); tar cf in.tar -C $fw plain-arm64.img stock/CLOUDHV_EFI.fd fix/CLOUDHV_EFI.fd; truncate -s 64M in.tar out.tar; truncate -s 128M in.tar
timeout 900 qemu-system-aarch64 -M virt,virtualization=on,gic-version=3 -cpu max,pauth-impdef=on -accel tcg,thread=multi -smp 3 -m 4096 -nographic -net none -kernel $V -initrd ir.gz -append "console=ttyAMA0 quiet panic=5" -drive if=none,id=a,format=raw,file=in.tar -device virtio-blk-pci,drive=a -drive if=none,id=b,format=raw,file=out.tar -device virtio-blk-pci,drive=b < /dev/null | tr -d '\r' | tail -40
tar xf out.tar; for f in krun-*.log; do echo "-- $f"; head -c 1500 $f; done; for f in krun-*.serial; do echo "-- $f $(wc -c < $f)"; tr -d "\r" < $f | grep -a . | grep -a -m1 -B25 -A22 "xception at" | cut -c1-200 || true; tail -3 $f; done; $here/vsercheck.py krun-*.console || true
[ -n "$($here/vsercheck.py krun-fix.console | grep ^PASS)" ]
