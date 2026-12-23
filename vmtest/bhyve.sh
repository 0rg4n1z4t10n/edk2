#!/bin/bash
# bhyve.sh FW-DIR RELEASE: FreeBSD under nested KVM, VserTest on its bhyve
fw=$1; rel=$2; here=$(dirname "$0"); sudo chmod 666 /dev/kvm; grep -m1 "model name" /proc/cpuinfo; cat /sys/module/kvm_{intel,amd}/parameters/nested 2>/dev/null
if [ -e /sys/module/kvm_intel ]; then sudo modprobe -r kvm_intel; sudo modprobe kvm_intel nested=1 enlightened_vmcs=0; sudo chmod 666 /dev/kvm; cat /sys/module/kvm_intel/parameters/enlightened_vmcs; fi
curl -sfL https://download.freebsd.org/releases/CI-IMAGES/ | grep -o '[0-9.]*-RELEASE' | sort -u | tr "\n" " "; u=https://download.freebsd.org/releases/CI-IMAGES/$rel-RELEASE/amd64/Latest; curl -sfL $u/ | grep -o 'FreeBSD[^"<>]*xz' | sort -u; img=FreeBSD-$rel-RELEASE-amd64-BASIC-CI-ufs.raw.xz; curl -sfLO $u/$img || { img=FreeBSD-$rel-RELEASE-amd64-BASIC-CI.raw.xz; curl -sfLO $u/$img; } || exit 1
xz -d $img; img=${img%.xz}; truncate -s 8G $img
qemu-system-x86_64 -accel kvm -cpu host -smp 3 -m 6144 -display none -serial file:freebsd.log -drive file=$img,format=raw,if=virtio -nic user,model=virtio,hostfwd=tcp::2222-:22 &
S="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o PreferredAuthentications=none -o LogLevel=ERROR -o ConnectTimeout=5"
for i in $(seq 90); do ssh -p 2222 $S root@127.0.0.1 true 2>/dev/null && break; sleep 3; done; tail -5 freebsd.log
tar cf - -C "$here" ptyrun.c bhyve-guest.sh -C "$(realpath $fw)" {stock,fix}/{BHYVE_CODE,BHYVE_CODE-named,BHYVE_VARS}.fd plain-x86_64.img | ssh -p 2222 $S root@127.0.0.1 'mkdir -p /root/t; tar xf - -C /root/t'
timeout 900 ssh -p 2222 $S root@127.0.0.1 'sh /root/t/bhyve-guest.sh'
ssh -p 2222 $S root@127.0.0.1 'cd /root/t; tar cf - *.console *.log' | tar xf -; tail -30 freebsd.log
export MIN=8; "$here/vsercheck.py" *-named.console; for v in stock stock-named fix fix-named; do echo "-- $v"; head -c 1500 $v.log; tr -d '\r' < $v.log | grep -a "^VSER" | cut -c1-200; done
[ -n "$("$here/vsercheck.py" fix-named.console | grep ^PASS)" ]
