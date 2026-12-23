/* ptyrun SECONDS OUTPUT [@SOCKET] command...: run a VMM on a raw pseudo terminal, feed VserTest's numbered input lines to it
   (or to the unix socket that it listens on), save the output */
#ifdef __linux__
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
int main(int argc,char**argv){
  int m=posix_openpt(O_RDWR|O_NOCTTY); grantpt(m); unlockpt(m); int s=open(ptsname(m),O_RDWR|O_NOCTTY); struct termios t; tcgetattr(s,&t); cfmakeraw(&t); tcsetattr(s,TCSANOW,&t);
  double end=now()+atof(argv[1]),next=0; int out=open(argv[2],O_WRONLY|O_CREAT|O_TRUNC,0644),st=-1,seq=0,off=0; char line[32]="",buf[65536];
  char*sock=argv[3][0]=='@'?argv[3]+1:NULL; char**cmd=argv+(sock?4:3); int pt=m; signal(SIGPIPE,SIG_IGN);
  pid_t p=fork(); if(!p){setsid();ioctl(s,TIOCSCTTY,0);dup2(s,0);dup2(s,1);close(m);execvp(cmd[0],cmd);_exit(127);}
  close(s); if(sock)m=-1; else fcntl(m,F_SETFL,O_NONBLOCK); fcntl(pt,F_SETFL,O_NONBLOCK);
  for(;;){
    if(sock){
      ssize_t k; while((k=read(pt,buf,sizeof buf))>0)if(write(2,buf,k)<0)break;
      if(m<0){struct sockaddr_un a={0};a.sun_family=AF_UNIX;strncpy(a.sun_path,sock,sizeof a.sun_path-1);int c=socket(AF_UNIX,SOCK_STREAM,0);
        if(connect(c,(void*)&a,sizeof a)==0){m=c;fcntl(m,F_SETFL,O_NONBLOCK);}else close(c);}
    }
    struct pollfd f={m,POLLIN,0}; poll(&f,1,5);
    ssize_t n=read(m,buf,sizeof buf); if(n>0&&write(out,buf,n)<0)perror("write");
    if(!line[off]&&now()>next){sprintf(line,"HOST-%06d\n",++seq);off=0;next=now()+(getenv("PERIOD")?atof(getenv("PERIOD")):.02);}
    if(line[off]){n=write(m,line+off,strlen(line+off));if(n>0)off+=n;}
    if(waitpid(p,&st,WNOHANG)==p){while((n=read(m,buf,sizeof buf))>0)if(write(out,buf,n)<0)break;fprintf(stderr,"exit %d signal %d\n",WEXITSTATUS(st),WTERMSIG(st));return 0;}
    if(now()>end){kill(-p,SIGKILL);waitpid(p,&st,0);fprintf(stderr,"killed after the time limit\n");return 1;}
  }
}
