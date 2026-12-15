/* Detour integration is optional. Only explicit policy names and the list
 * order enter this small snapshot. Published outputs are read line by line. */
#include "common.h"
#include "merge.h"
#include <sys/prctl.h>

J *policy_order(void){
#ifdef LF_TEST
    return read_json(CONFIG "/routes.json");
#else
    const char *target=RUNTIME "/routes.json";
    struct stat conf,shot;
    if(stat("/etc/config/detour",&conf))return errno==ENOENT?OBJ():NULL;
    char tag[100];
    snprintf(tag,sizeof tag,"2-%llu-%lld-%lu-%llu",(U)conf.st_ino,(long long)conf.st_mtime,
             (unsigned long)conf.st_mtim.tv_nsec,(U)conf.st_size);
    if(!stat(target,&shot)){
        J *old=read_json(target);
        if(old&&!strcmp(STR(old,"root"),storage)&&!strcmp(STR(old,"file"),tag))return old;
        FREE(old);
    }
    char p[PATHBUF]=RUNTIME "/.routes-XXXXXX";
    int fd=mkstemp(p);
    if(fd<0)return NULL;
    pid_t pid=fork();
    if(!pid){
        prctl(PR_SET_PDEATHSIG,SIGTERM);
        alarm(10);
        if(dup2(fd,STDOUT_FILENO)<0)_exit(126);
        close(fd);
        execl("/usr/bin/ucode","ucode","/usr/libexec/listforge-policies","detour",storage,(char *)NULL);
        _exit(127);
    }
    close(fd);
    int st=0;pid_t done=-1;
    if(pid>0)do{done=waitpid(pid,&st,0);}while(done<0&&errno==EINTR);
    J *o=done>0&&WIFEXITED(st)&&!WEXITSTATUS(st)?read_json(p):NULL;
    unlink(p);
    if(!o||!IS(GET(o,"policies"),array)){FREE(o);return NULL;}
    PUT(o,"root",JS(storage));
    PUT(o,"file",JS(tag));
    /* Cache only if the underlying configuration did not change mid-read. */
    struct stat now;
    if(!stat("/etc/config/detour",&now)&&now.st_ino==conf.st_ino&&
       now.st_mtime==conf.st_mtime&&now.st_mtim.tv_nsec==conf.st_mtim.tv_nsec&&
       now.st_size==conf.st_size&&save_json(target,o)){FREE(o);return NULL;}
    return o;
#endif
}
int policy_index(J *plan,const char *id){
    J *policies=GET(plan,"policies");
    EACH(i,policies){
        J *lists=GET(ITEM(policies,i),"lists");
        EACH(j,lists)if(!strcmp(strval(ITEM(lists,j)),id))return (int)i;
    }
    return -1;
}

int policy_exclusions(J *cfg,J *plan,J *prior){
    if(!*STR(cfg,"priority"))return 0;
    if(!plan)return fail("Не удалось прочитать политики Detour");
    int own=policy_index(plan,STR(cfg,"id"));
    if(own<0)return 0;
    int broad=!strcmp(STR(cfg,"priority"),"fallback");
    J *policies=GET(plan,"policies");
    EACH(i,policies){
        if((int)i==own)continue;
        J *domains=GET(ITEM(policies,i),"domains");
        EACH(j,domains){
            const char *d=strval(ITEM(domains,j));
            if(lf_add(broad&&(int)i<own?'d':'e',d,1))return fail("%s",lf_error());
        }
    }
    EACH(i,prior){
        const char *id=strval(ITEM(prior,i));
        if(!valid_id(id))return fail("Неверная связь Detour");
        char file[PATHBUF],s[256];
        path(file,"%s/out/%s/current/domains.txt",storage,id);
        FILE *f=fopen(file,"r");
        if(!f)return fail("Нет файла доменов у %s",id);
        while(fgets(s,sizeof s,f)){
            size_t n=strcspn(s,"\r\n");
            if(!n||n>253||!s[n]){fclose(f);return fail("Ошибка домена у %s",id);}
            s[n]=0;
            if(lf_add(broad?'d':'e',s,1)){fclose(f);return fail("%s",lf_error());}
        }
        int bad=ferror(f);fclose(f);
        if(bad)return fail("Ошибка чтения доменов у %s",id);
    }
    return 0;
}
