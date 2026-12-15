#include "common.h"
#include <limits.h>
char storage[128]=DEFAULT_STORE, why[300];
U budget=8*MiB,reserve=8*MiB;
const char *fmts[NFMT]={"plain","domains","cidr","ipv4","ipv6","hosts","adblock","dnsmasq","clash","singbox","geosite"};

int fail(const char *fmt,...){
    va_list ap;va_start(ap,fmt);vsnprintf(why,sizeof why,fmt,ap);va_end(ap);
    return -1;
}
void path(char *buf,const char *fmt,...){
    va_list ap;va_start(ap,fmt);int n=vsnprintf(buf,PATHBUF,fmt,ap);va_end(ap);
    if(n<0||n>=PATHBUF)abort();
}
int valid_id(const char *s){
    if(*s<'a'||*s>'z'||strlen(s)>31)return 0;
    for(;*s;s++)if(!(*s>='a'&&*s<='z')&&!isdigit((unsigned char)*s)&&*s!='_')return 0;
    return 1;
}
int fmt_index(const char *s){
    for(int i=0;i<NFMT;i++)if(!strcmp(s,fmts[i]))return i;
    return -1;
}
int dir(const char *p){
    struct stat s;
    if(!mkdir(p,0700))return 0;
    if(errno==EEXIST&&!lstat(p,&s)&&S_ISDIR(s.st_mode)&&s.st_uid==geteuid()&&!(s.st_mode&0022))return 0;
    return fail("Нужен закрытый каталог %s",p);
}
/* All recursive operations are restricted to our own runtime / generation trees.
 * Never follow symlinks, in particular the published current link. */
static U walk(const char *p,int drop,int depth){
    struct stat st;
    if(lstat(p,&st))return errno==ENOENT?0:ULLONG_MAX;
    if(!S_ISDIR(st.st_mode)){
        if(drop)return unlink(p)?ULLONG_MAX:0;
        return S_ISREG(st.st_mode)?(U)st.st_blocks*512:0;
    }
    if(!depth)return ULLONG_MAX;
    DIR *d=opendir(p);if(!d)return ULLONG_MAX;
    U sum=0;struct dirent *e;
    while((e=readdir(d))){
        if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
        char sub[PATHBUF];
        if(strlen(p)+strlen(e->d_name)+2>=PATHBUF){sum=ULLONG_MAX;break;}
        path(sub,"%s/%s",p,e->d_name);
        U n=walk(sub,drop,depth-1);
        if(n==ULLONG_MAX){sum=n;break;}
        sum+=n;
    }
    closedir(d);
    if(drop&&rmdir(p))return ULLONG_MAX;
    return sum;
}
U used(const char *p){return walk(p,0,6);}
int purge(const char *p){return walk(p,1,6)==ULLONG_MAX?-1:0;}
U available(void){
    FILE *f=fopen("/proc/meminfo","r");char buf[256];U kb=0;
    if(f){
        while(fgets(buf,sizeof buf,f))if(sscanf(buf,"MemAvailable: %llu",&kb)==1)break;
        fclose(f);
    }
    return kb*1024;
}
U space(void){
    struct statvfs sv;
    return statvfs(storage,&sv)?0:(U)sv.f_frsize*sv.f_bavail;
}
int save_json(const char *file,J *o){
    char p[PATHBUF];path(p,"%s.XXXXXX",file);
    int f=mkstemp(p);if(f<0)return fail("Нет места для записи");
    const char *s=JSON(o);size_t n=strlen(s);
    int bad=(write(f,s,n)!=(ssize_t)n||fsync(f));
    if(close(f)||bad||rename(p,file)){unlink(p);return fail("Ошибка сохранения");}
    return 0;
}
J *read_json(const char *file){
    struct stat s;
    if(lstat(file,&s)||!S_ISREG(s.st_mode)||s.st_size>65536)return NULL;
    J *o=json_object_from_file(file);
    if(IS(o,object))return o;
    FREE(o);return NULL;
}
int version(const char *id,char *out){
    char p[PATHBUF];path(p,"%s/out/%s/current",storage,id);
    ssize_t n=readlink(p,out,32);
    if(n!=10||strncmp(out,"gen-",4)){*out=0;return 0;}
    out[n]=0;
    for(int i=4;i<10;i++)if(!isalnum((unsigned char)out[i])){*out=0;return 0;}
    return 1;
}
