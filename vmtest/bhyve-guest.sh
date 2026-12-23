cd /root/t; uname -a; kldload vmm; dmesg | tail -5; sysctl hw.vmm 2>/dev/null | head -20; cc -O2 -o ptyrun ptyrun.c || exit 1
# bhyve closes the socket once a port has received as much input as it has buffers (64), so send it slowly.
export PERIOD=.25
for n in stock fix; do for k in "" -named; do cp plain-x86_64.img d.img; rm -f v.sock; cp $n/BHYVE_VARS.fd vars.fd
  ./ptyrun 100 $n$k.console @/root/t/v.sock bhyve -c 1 -m 512M -A -H -P -s 0,hostbridge -s 3,virtio-blk,d.img -s 4,virtio-console,org.test.port0=/root/t/v.sock -s 31,lpc -l com1,stdio -l bootrom,$n/BHYVE_CODE$k.fd,vars.fd t1 2> $n$k.log
  echo "== $n$k: $(tail -1 $n$k.log), $(wc -c < $n$k.console) bytes"; bhyvectl --destroy --vm=t1 2>/dev/null; done; done
