#!/bin/bash
# ch.sh FW-DIR VERSION: VserTest on Cloud Hypervisor, stock and patched driver
grep -m1 "model name" /proc/cpuinfo; sudo chmod 666 /dev/kvm; curl -sfL -o ch https://github.com/cloud-hypervisor/cloud-hypervisor/releases/download/$2/cloud-hypervisor-static && chmod +x ch && ./ch --version
gcc -O2 -static -o ptyrun "$(dirname "$0")/ptyrun.c"
for v in stock fix; do cp $1/plain-x86_64.img d.img; ./ptyrun 60 ch-$2-$v.console ./ch --cpus boot=1 --memory size=512M --kernel $1/$v/CLOUDHV.fd --disk path=d.img --console tty --serial file=$v.serial --debug-console off 2> $v.log; tail -5 $v.log; for f in $v.serial; do echo "-- $f $(wc -c < $f)"; tr -d "\r" < $f | grep -a . | tail -${TAILN:-15} | cut -c1-200; done
  mtype -i d.img ::/VSER.TXT | tr -d '\r'; "$(dirname "$0")/vsercheck.py" ch-$2-$v.console; done
[ -n "$("$(dirname "$0")/vsercheck.py" ch-$2-fix.console | grep ^PASS)" ]
