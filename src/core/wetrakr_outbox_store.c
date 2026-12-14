#include "core/wetrakr_outbox_store.h"
#include <pthread.h>
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define OUTBOX_FILE_MAX (4u * 1024u * 1024u)
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;
static int running,done,ok;
static char path_copy[1400];
static char *body_copy;
static int write_all_fd(int fd,const char *p,size_t n){size_t at=0;while(at<n){ssize_t w=write(fd,p+at,n-at);if(w<0&&errno==EINTR)continue;if(w<=0)return 0;at+=(size_t)w;}return 1;}
static int atomic_write(const char *path,const char *body){char tmp[1450];int n=snprintf(tmp,sizeof tmp,"%s.tmp",path);if(n<=0||(size_t)n>=sizeof tmp)return 0;int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0600);if(fd<0)return 0;int good=write_all_fd(fd,body,strlen(body))&&fsync(fd)==0;int saved=errno;if(close(fd)!=0)good=0;errno=saved;if(good&&rename(tmp,path)!=0)good=0;if(good){char dir[1400];snprintf(dir,sizeof dir,"%s",path);char *slash=strrchr(dir,'/');if(slash){*slash=0;int dfd=open(*dir?dir:"/",O_RDONLY|O_DIRECTORY);if(dfd>=0){if(fsync(dfd)!=0)good=0;close(dfd);}}}if(!good)unlink(tmp);return good;}
static void *writer(void *unused){(void)unused;int result=atomic_write(path_copy,body_copy);pthread_mutex_lock(&mu);ok=result;done=1;pthread_mutex_unlock(&mu);return NULL;}
int wetrakr_outbox_store_start(const char *path,const char *json){if(!path||!*path||strlen(path)>=sizeof path_copy||!json||strlen(json)>OUTBOX_FILE_MAX)return 0;char *copy=strdup(json);if(!copy)return 0;pthread_mutex_lock(&mu);if(running){pthread_mutex_unlock(&mu);free(copy);return 0;}snprintf(path_copy,sizeof path_copy,"%s",path);body_copy=copy;running=1;done=0;ok=0;if(pthread_create(&thread,NULL,writer,NULL)!=0){running=0;body_copy=NULL;pthread_mutex_unlock(&mu);free(copy);return 0;}pthread_mutex_unlock(&mu);return 1;}
int wetrakr_outbox_store_poll(int *success){pthread_mutex_lock(&mu);if(!running||!done){pthread_mutex_unlock(&mu);return 0;}pthread_t t=thread;char *body=body_copy;int result=ok;running=0;done=0;body_copy=NULL;pthread_mutex_unlock(&mu);pthread_join(t,NULL);free(body);if(success)*success=result;return 1;}
cJSON *wetrakr_outbox_store_load(const char *path,int *status){if(status)*status=-1;if(!path||!*path)return NULL;int fd=open(path,O_RDONLY);if(fd<0){if(errno==ENOENT&&status)*status=0;return NULL;}struct stat st;if(fstat(fd,&st)!=0||st.st_size<0||(uint64_t)st.st_size>OUTBOX_FILE_MAX){close(fd);return NULL;}size_t n=(size_t)st.st_size;char *buf=malloc(n+1);if(!buf){close(fd);return NULL;}size_t at=0;while(at<n){ssize_t r=read(fd,buf+at,n-at);if(r<0&&errno==EINTR)continue;if(r<=0){free(buf);close(fd);return NULL;}at+=(size_t)r;}close(fd);buf[n]=0;cJSON *json=cJSON_ParseWithLength(buf,n);free(buf);if(status)*status=json?1:-1;return json;}
