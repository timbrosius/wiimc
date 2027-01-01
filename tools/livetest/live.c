#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include "ytlive.h"
#include "ytnet.h"
static volatile int stop; static YtNet net[2]; static pthread_mutex_t m=PTHREAD_MUTEX_INITIALIZER; static char *base;
static unsigned now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000u+t.tv_nsec/1000000;}
static void sl(int ms){usleep(ms*1000);}
static int op(const char*h){int s=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(8099);a.sin_addr.s_addr=htonl(0x7f000001);if(connect(s,(void*)&a,sizeof a))return -1;fcntl(s,F_SETFL,O_NONBLOCK);return s;}
static int sn(int f,const void*b,int l){int r=send(f,b,l,MSG_NOSIGNAL);return r<0?(errno==EAGAIN?0:-1):r;}
static int rc(int f,void*b,int l){int r=recv(f,b,l,0);return r<0?(errno==EAGAIN?-2:-1):r;}
static void cl(int f){close(f);}
static const YtSockets so={op,sn,rc,cl,sl,now};
static int get(void*c,int w,const char*u){int r=YtNetGet(&net[w],u); if(r) fprintf(stderr,"get %d: %d %s\n",w,r,net[w].error); return r;}
static int rd(void*c,int w,unsigned char*b,int l){return YtNetBody(&net[w],b,l);}
static void lk(void*c,int on){if(on)pthread_mutex_lock(&m);else pthread_mutex_unlock(&m);}
static void nt(const char*t){fprintf(stderr,"[%u] %s\n",now()/1000%10000,t);}
static int rf(void*c,char*u,int s){snprintf(u,s,"%s",base);return 0;}
static void*work(void*f){YtLiveWork(f);return 0;}
int main(int c,char**v){ base=v[1]; int secs=atoi(v[2]); YtNetInit(&net[0],&so,&stop);YtNetInit(&net[1],&so,&stop);
 YtLiveHost h={0,get,rd,sl,now,lk,rf,nt,0,&stop}; char e[200]; mkdir("/tmp/yc",0777);
 YtLive*f=YtLiveOpen(&h,base,"/tmp/yc",360,0,e,200); if(!f){fprintf(stderr,"open failed: %s\n",e);return 1;}
 pthread_t t; pthread_create(&t,0,work,f);
 while(YtLiveReady(f)<YtLiveGoal(f)&&!YtLiveError(f)[0]) sl(100);
 fprintf(stderr,"ready: %d s, goal %d, speed %u needs %u %dx%d\n",YtLiveReady(f),YtLiveGoal(f),YtLiveSpeed(f)/1024,YtLiveNeeds(f)/1024,YtLiveWidth(f),YtLiveLines(f));
 static unsigned char b[32768]; unsigned pos=0,t0=now(); int waits=0;
 while(now()-t0<secs*1000){ if(!YtLiveHas(f,pos)){waits++;sl(20);continue;} int r=YtLiveRead(f,pos,b,sizeof b); if(r<=0){fprintf(stderr,"end %d %s\n",r,YtLiveError(f));break;} fwrite(b,1,r,stdout);pos+=r;}
 fprintf(stderr,"read %u bytes, waited %d ms; connections %u %u\n",pos,waits*20,net[0].opened,net[1].opened);
 stop=1;YtLiveStop(f);pthread_join(t,0);YtLiveFree(f);YtNetClose(&net[0]);YtNetClose(&net[1]);return 0;}
