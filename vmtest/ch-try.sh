#!/bin/bash
sudo chmod 666 /dev/kvm; v=v52.0; curl -sfL -o ch-$v https://github.com/cloud-hypervisor/cloud-hypervisor/releases/download/$v/cloud-hypervisor-static; chmod +x ch-*
u=$(gh api repos/cloud-hypervisor/edk2/releases/latest --jq '.assets[].browser_download_url' | grep 'CLOUDHV.fd'); curl -sfL -o theirs.fd "$u"; lscpu | grep "Model name"
gcc -O2 -static -o ptyrun vmtest/ptyrun.c
for f in theirs.fd $1/stock/CLOUDHV.fd $1/fix/CLOUDHV.fd; do cp $1/plain-x86_64.img d.img; rm -f dbg ser
 ./ptyrun 8 c.out ./ch-$v -v --cpus boot=1 --memory size=1G --firmware $f --disk path=d.img --console tty --serial file=ser --debug-console file=dbg,iobase=0x402 2> c.log; echo "== $f: console $(wc -c < c.out) serial $(wc -c < ser) debug $(wc -c < dbg) $(grep -c triple c.log) triple | $(tail -1 c.log | cut -c1-120)"
 head -c 5000 c.out | cat -v | head -70 | cut -c1-150; echo "-- serial"; head -c 1200 ser | cat -v; echo "-- debug"; tr -d '\r' < dbg | head -c 60000 | tail -60 | cut -c1-200; echo "-- log"; grep -v "^$" c.log | head -40 | cut -c1-220; mtype -i d.img ::/VSER.TXT; done
