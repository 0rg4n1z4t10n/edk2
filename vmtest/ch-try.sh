#!/bin/bash
sudo chmod 666 /dev/kvm; for v in v52.0 v45.0; do curl -sfL -o ch-$v https://github.com/cloud-hypervisor/cloud-hypervisor/releases/download/$v/cloud-hypervisor-static; done; chmod +x ch-*
u=$(gh api repos/cloud-hypervisor/edk2/releases/latest --jq '.assets[].browser_download_url' | grep 'CLOUDHV.fd'); echo "$u"; curl -sfL -o theirs.fd "$u"; ls -la theirs.fd; lscpu | grep -i "model name\|hyperv\|Address sizes"
gcc -O2 -static -o ptyrun vmtest/ptyrun.c
for v in v52.0 v45.0; do for f in theirs.fd $1/fix/CLOUDHV.fd; do for o in --firmware --kernel; do for m in 512M 2G; do cp $1/plain-x86_64.img d.img; rm -f dbg ser
 ./ptyrun 12 c.out ./ch-$v --cpus boot=1 --memory size=$m $o $f --disk path=d.img --console tty --serial file=ser --debug-console file=dbg 2> c.log; echo "$v $f $o $m: console $(wc -c < c.out) serial $(wc -c < ser) debug $(wc -c < dbg) $(grep -c triple c.log) triple | $(tail -1 c.log | cut -c1-120)"; done; done; done; done
tr -d '\r' < dbg | tail -5
