/* krunfw FIRMWARE DISK [ports]: boot a firmware image under libkrun, its virtio console on stdin/stdout */
#include <errno.h>
#include <libkrun.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#define DO(x) do{int r=(x);if(r<0){fprintf(stderr,"%s: %s\n",#x,strerror(-r));return 1;}}while(0)
int main(int argc,char**argv){
  krun_set_log_level(3); int c=krun_create_ctx(); DO(c);
  DO(krun_set_vm_config(c,1,512)); DO(krun_set_firmware(c,argv[1])); DO(krun_add_disk(c,"root",argv[2],false));
  DO(krun_disable_implicit_console(c));
  if(getenv("SERIAL"))DO(krun_add_serial_console_default(c,-1,open(getenv("SERIAL"),O_WRONLY|O_CREAT|O_TRUNC,0644)));
  if(argc>3){int d=krun_add_virtio_console_multiport(c); DO(d); DO(krun_add_console_port_tty(c,d,"first",dup(0))); FILE*n=fopen("/dev/null","r+"); DO(krun_add_console_port_inout(c,d,"second",fileno(n),fileno(n)));}
  else DO(krun_add_virtio_console_default(c,0,1,2));
  DO(krun_start_enter(c)); return 0;
}
