#include "common.h"
#include <sys/prctl.h>
#include <sys/resource.h>
#include <limits.h>
#define SETTINGS CONFIG "/storage.json"
#define JOBS CONFIG "/lists"
#define LOCK RUNTIME "/lock"
#define SCHEMA "{\"status\":{},\"get\":{\"id\":\"\"},\"save\":{\"data\":\"\"},\"build\":{\"id\":\"\"},\"remove\":{\"id\":\"\"},\"settings\":{\"storage\":\"\",\"budget\":0,\"reserve\":0,\"detour\":false},\"chunk\":{\"id\":\"\",\"format\":\"\",\"offset\":0}}"
#ifdef LF_TEST
#define DETOUR "./integration"
#define UPDATE "./detour-update"
#else
#define DETOUR "/usr/libexec/listforge-detour"
#define UPDATE "/usr/libexec/detour/lists-update"
#endif
#define RELAY RUNTIME "/detour.pending"
#define RELAY_ERROR RUNTIME "/detour.failed"
static int detour;

typedef struct {char id[32];uint64_t parents,prior; int visit,bad,filter,position;} Node;
static J *plan;
static char plan_id[24];
static Node nodes[MAXSETS];
static int order[MAXSETS],nsets,ntopo,links;
static const char *fields[]={"refs","subtract","formats"};
static int locked(void){
    int fd=open(LOCK,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0||flock(fd,LOCK_EX|LOCK_NB)){if(fd>=0)close(fd);return -1;}
    return fd;
}
static void config_path(char *p,const char *id){path(p,JOBS "/%s.json",id);}
static void state_path(char *p,const char *id){path(p,RUNTIME "/%s.status",id);}
static void pending_path(char *p,const char *id){path(p,RUNTIME "/%s.queue",id);}
static J *config(const char *id){
    char file[PATHBUF];config_path(file,id);return read_json(file);
}
static J *state(const char *id){
    char file[PATHBUF];state_path(file,id);J *st=read_json(file);
    return st?st:OBJ();
}
static int clean_string(J *v){return IS(v,string)&&(int)strlen(strval(v))==json_object_get_string_len(v);}
static int protected_names(const char *s){
    unsigned n=0;
    while(*s){
        s+=strspn(s," \t\r\n");if(!*s)break;
        size_t len=strcspn(s," \t\r\n"),label=0;
        int dot=0;
        if(++n>64||len>253)return 0;
        for(size_t i=0;i<len;i++){
            if(s[i]=='.'){if(!label||s[i-1]=='-')return 0;dot=1;label=0;continue;}
            if(!isalnum((unsigned char)s[i])&&s[i]!='-'&&s[i]!='_')return 0;
            if((!label&&s[i]=='-')||++label>63)return 0;
        }
        if(!dot||!label||s[len-1]=='-'||strspn(s,"0123456789.")==len)return 0;
        s+=len;
    }
    return 1;
}
static int validate(J *c){
    if(!IS(c,object)||strlen(JSON(c))>MAXCFG)return fail("Лимит конфигурации 40 КиБ");
    const char *ss[]={"id","name","manual","exclude","urls"};
    for(int i=0;i<5;i++)if(!clean_string(GET(c,ss[i])))return fail("Проверьте текстовые поля");
    if(!valid_id(STR(c,"id"))||!strlen(STR(c,"name"))||strlen(STR(c,"name"))>200)
        return fail("Неверный код или название");
    if(GET(c,"lazyPlain")&&!IS(GET(c,"lazyPlain"),boolean))
        return fail("Проверьте настройку общего TXT");
    const char *priority=STR(c,"priority");
    if(GET(c,"priority")&&(!clean_string(GET(c,"priority"))||
       (*priority&&strcmp(priority,"profile")&&strcmp(priority,"fallback"))))
        return fail("Неизвестный режим приоритета");
    if(GET(c,"protect")&&(!clean_string(GET(c,"protect"))||!protected_names(STR(c,"protect"))))
        return fail("Защита VPN принимает до 64 доменов без URL, масок и IP");
    int64_t every=NUM(c,"interval");
    if(!IS(GET(c,"enabled"),boolean)||!IS(GET(c,"compact"),boolean)||
       !IS(GET(c,"interval"),int)||!IS(GET(c,"min"),int)||
       (every&&(every<5||every>43200))||NUM(c,"min")<1||NUM(c,"min")>10000000)
        return fail("Проверьте интервал и минимум записей");
    for(int i=0;i<3;i++){
        J *a=GET(c,fields[i]);if(!IS(a,array)||LEN(a)>32)return fail("До 32 ссылок на другие сборки");
        EACH(j,a){
            J *v=ITEM(a,j);const char *s=strval(v);
            if(!clean_string(v)||(i==2?fmt_index(s)<0:!valid_id(s)))return fail("Некорректная ссылка или формат");
        }
    }
    int num=0;
    const char *s=STR(c,"urls");
    while(*s){
        s+=strspn(s," \t\r\n");if(!*s)break;
        size_t len=strcspn(s,"\r\n"),end=len;
        while(end&&isspace((unsigned char)s[end-1]))end--;
        if(++num>32||end>2048||!((!strncmp(s,"https://",8)&&end>8)||(!strncmp(s,"http://",7)&&end>7)||(!strncmp(s,"v2fly:",6)&&end>6)))
            return fail("Нужно до 32 адресов HTTP(S) или v2fly:имя");
        if(strcspn(s," \t")<end)return fail("Пробелы внутри адресов недопустимы");
        s+=len;
    }
    if(!num&&!*STR(c,"manual")&&!LEN(GET(c,"refs")))return fail("Добавьте хотя бы один источник");
    return 0;
}
static int find(const char *id){
    for(int i=0;i<nsets;i++)if(!strcmp(nodes[i].id,id))return i;
    return -1;
}
static int visit(int pos){
    Node *x=nodes+pos;
    if(x->visit==1)return fail("Циклическая зависимость через %s",x->id);
    if(x->visit==2)return 0;
    x->visit=1;
    for(int j=0;j<nsets;j++)if(((x->parents|x->prior)&(UINT64_C(1)<<j))&&visit(j))return -1;
    x->visit=2;order[ntopo++]=pos;return 0;
}
static int scan(void){
    DIR *d=opendir(JOBS);if(!d)return fail("Нет каталога настроек");
    struct dirent *e;
    while((e=readdir(d))){
        size_t n=strlen(e->d_name);if(n<6||n>36||strcmp(e->d_name+n-5,".json"))continue;
        char id[32];memcpy(id,e->d_name,n-5);id[n-5]=0;
        if(!valid_id(id))continue;
        if(nsets>=MAXSETS){closedir(d);return fail("До 64 сборок");}
        strcpy(nodes[nsets++].id,id);
    }
    closedir(d);return 0;
}
/* Explicit references take precedence over inferred edges. Track the
 * transitive closure so a policy reorder can never introduce a cycle. */
static void infer_edges(void){
    uint64_t reach[MAXSETS];
    plan=policy_order();
    if(!plan)return;
    U hash=14695981039346656037ULL;
    const char *s=JSON(GET(plan,"policies"));
    while(*s){hash^=(unsigned char)*s++;hash*=1099511628211ULL;}
    snprintf(plan_id,sizeof plan_id,"%016llx",hash);
    for(int i=0;i<nsets;i++){
        nodes[i].position=policy_index(plan,nodes[i].id);
        reach[i]=nodes[i].parents|(UINT64_C(1)<<i);
    }
    for(int k=0;k<nsets;k++)for(int i=0;i<nsets;i++)
        if(reach[i]&(UINT64_C(1)<<k))reach[i]|=reach[k];
    for(int i=0;i<nsets;i++){
        Node *x=nodes+i;
        if(!x->filter||x->position<0)continue;
        for(int j=0;j<nsets;j++){
            uint64_t bit=UINT64_C(1)<<j;
            if(nodes[j].position<0||nodes[j].position>=x->position||
               (x->parents&bit)||(reach[j]&(UINT64_C(1)<<i)))continue;
            x->prior|=bit;
            for(int k=0;k<nsets;k++)if(reach[k]&(UINT64_C(1)<<i))reach[k]|=reach[j];
        }
    }
}
static int graph(J *change,const char *remove_id){
    const char *newid=STR(change,"id");
    int filters=0;
    if(change&&find(newid)<0){
        if(nsets==MAXSETS)return fail("До 64 сборок");
        strcpy(nodes[nsets++].id,newid);
    }
    for(int i=0;i<nsets;i++){
        Node *x=nodes+i;
        J *c=!strcmp(x->id,newid)?json_object_get(change):config(x->id);
        if(!c||validate(c)||strcmp(STR(c,"id"),x->id)){
            FREE(c);return fail("Повреждена конфигурация %s",x->id);
        }
        x->filter=BOOL(c,"enabled")&&*STR(c,"priority");
        filters+=x->filter;
        for(int k=0;k<2;k++){
            J *a=GET(c,fields[k]);
            EACH(j,a){
                const char *id=strval(ITEM(a,j));int idx=find(id);
                if(idx<0){FREE(c);return fail("Не найдена зависимость у %s",x->id);}
                if(remove_id&&!strcmp(id,remove_id)){FREE(c);return fail("Сначала уберите ссылку из %s",x->id);}
                uint64_t bit=UINT64_C(1)<<idx;
                if((x->parents&bit)||++links>256){FREE(c);return fail("Повтор связи или больше 256 связей");}
                x->parents|=bit;
            }
        }
        FREE(c);
    }
    if(filters&&!change&&!remove_id)infer_edges();
    for(int i=0;i<nsets;i++)if(visit(i))return -1;
    return 0;
}
static int location(const char *s){
    if(!strcmp(s,DEFAULT_STORE))return 1;
    if(strncmp(s,"/mnt/",5)||strlen(s)>96)return 0;
    const char *p=s+5;size_t n=strspn(p,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.");
    if(!n||*p=='.'||strcmp(p+n,"/listforge"))return 0;
    char m[128];memcpy(m,s,5+n);m[5+n]=0;
    struct stat a,b;
    return !lstat(m,&a)&&S_ISDIR(a.st_mode)&&!stat("/mnt",&b)&&a.st_dev!=b.st_dev;
}
static int prepare(void){
    if(!location(storage))return fail("Накопитель недоступен. Укажите /tmp/listforge или /mnt/имя/listforge");
    if(dir(storage))return -1;
    char p[PATHBUF];path(p,"%s/.listforge",storage);
    if(access(p,F_OK)){
        DIR *dd=opendir(storage);struct dirent *en;
        if(!dd)return fail("Нет доступа к каталогу");
        int occupied=0;
        while((en=readdir(dd)))if(strcmp(en->d_name,".")&&strcmp(en->d_name,"..")){occupied=1;break;}
        closedir(dd);
        if(occupied)return fail("Укажите пустой каталог для ListForge");
        int marker=open(p,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
        if(marker<0)return fail("Нет прав на создание каталога ListForge");
        close(marker);
    }
    path(p,"%s/out",storage);
    return dir(p);
}
static int prefs(J *a){
    const char *s=STR(a,"storage");int64_t b=NUM(a,"budget"),r=NUM(a,"reserve");
    if(b<1||b>512||r<4||r>128||!clean_string(GET(a,"storage"))||strlen(s)>96)
        return fail("Проверьте каталог и лимиты");
    if(GET(a,"detour")&&!IS(GET(a,"detour"),boolean))return fail("Проверьте настройку Detour");
    if(GET(a,"detour"))detour=BOOL(a,"detour");
    strcpy(storage,s);budget=(U)b*MiB;reserve=(U)r*MiB;return 0;
}
static int load_prefs(void){
    J *a=read_json(SETTINGS);
    if(!a)return access(SETTINGS,F_OK)?0:fail("Проверьте настройки хранилища");
    int rc=prefs(a);FREE(a);return rc;
}
static void clean(const char *id){
    char p[PATHBUF],sub[PATHBUF],current[33];
    path(p,"%s/out/%s",storage,id);
    version(id,current);
    DIR *d=opendir(p);if(!d)return;
    struct dirent *e;
    while((e=readdir(d)))if(!strncmp(e->d_name,"gen-",4)&&strlen(e->d_name)==10&&strcmp(e->d_name,current)){
        path(sub,"%s/%s",p,e->d_name);purge(sub);
    }
    closedir(d);
}
static int enqueue(const char *id){
    char p[PATHBUF];pending_path(p,id);
    int f=open(p,O_WRONLY|O_CREAT|O_NOFOLLOW,0600);
    if(f<0)return fail("Ошибка очереди обновлений");
    close(f);return 0;
}
static void wakeup(void){
#ifndef LF_TEST
    FILE *f=fopen(RUNTIME "/pid","r");int pid;
    if(f){
        if(fscanf(f,"%d",&pid)==1&&pid>1){
            char file[PATHBUF],exe[PATHBUF];path(file,"/proc/%d/exe",pid);
            ssize_t n=readlink(file,exe,sizeof exe-1);
            if(n>0){exe[n]=0;if(!strcmp(exe,"/usr/libexec/rpcd/listforge"))kill(pid,SIGUSR1);}
        }
        fclose(f);
    }
#endif
}
static J *status(void){
    J *o=OBJ(),*items=json_object_new_array();
    J *guards=read_json(RUNTIME "/guard.state");
    int fd=locked(),busy=fd<0;
    if(fd>=0)close(fd);
    PUT(o,"items",items);PUT(o,"busy",JB(busy));
    PUT(o,"storage",JS(storage));PUT(o,"budget",JI(budget/MiB));PUT(o,"reserve",JI(reserve/MiB));
    PUT(o,"detour",JB(detour));PUT(o,"detourInstalled",JB(!access(UPDATE,X_OK)));
    PUT(o,"syncFailed",JB(detour&&!access(RELAY_ERROR,F_OK)));
    PUT(o,"syncPending",JB(detour&&!access(RELAY,F_OK)));
    PUT(o,"cacheWarning",JB(detour&&!access(RUNTIME "/cache.warning",F_OK)));
    int mounted=location(storage);
    PUT(o,"free",JI(mounted?space():0));PUT(o,"available",JI(available()));
    for(int i=0;i<nsets;i++){
        char ver[33],p[PATHBUF];const char *id=nodes[i].id;
        J *c=config(id),*s=state(id);
        if(!c){FREE(s);continue;}
        const char *copy[]={"id","name","enabled","interval","refs","subtract","formats","priority"};
        for(unsigned j=0;j<sizeof(copy)/sizeof(*copy);j++)PUT(s,copy[j],json_object_get(GET(c,copy[j])));
        if(*STR(c,"protect")){
            const char *mode=STR(guards,id);
            if(!access(RUNTIME "/guard.error",F_OK))mode="error";
            PUT(s,"guard",JS(*mode?mode:"waiting"));
        }
        int sources=0;
        const char *u=STR(c,"urls");
        while(*u){u+=strspn(u," \t\r\n");if(*u){sources++;u+=strcspn(u,"\r\n");}}
        PUT(s,"sources",JI(sources));PUT(s,"manual",JB(*STR(c,"manual")!=0));
        int ready=mounted&&version(id,ver);
        PUT(s,"ready",JB(ready));
        /* A rejected rebuild can leave an older set of exports in place. */
        if(ready){
            path(p,"%s/out/%s/%s/plain.txt",storage,id,ver);
            PUT(s,"plainVirtual",JB(access(p,F_OK)<0 && errno==ENOENT));
            J *files=json_object_new_array();
            for(int k=3;k<NFMT;k++){
                path(p,"%s/out/%s/%s/%s.%s",storage,id,ver,fmts[k],ext(k));
                if(!access(p,R_OK))json_object_array_add(files,JS(fmts[k]));
            }
            PUT(s,"formats",files);
        }
        pending_path(p,id);
        int q=!access(p,F_OK);
        PUT(s,"running",JB(mounted&&(q||(busy&&BOOL(s,"running")))));
        if(!mounted)PUT(s,"error",JS("Хранилище недоступно"));
        json_object_object_del(s,"parents");
        json_object_object_del(s,"waiting");
        json_object_array_add(items,s);FREE(c);
    }
    FREE(guards);return o;
}
static J *chunk(J *a){
    const char *id=STR(a,"id");int k=fmt_index(STR(a,"format"));int64_t offset=NUM(a,"offset");
    char p[PATHBUF],ver[33],buf[16384];
    if(k<0||offset<0||offset>512*1024*1024||!location(storage)||!version(id,ver))return NULL;
    /* A combined TXT is always domains followed by addresses. Read the
     * published pair in one bounded buffer, including a split at any byte. */
    int first=k?k:1,last=k?k:2;
    size_t n=0;
    int64_t total=0;
    for(int part=first;part<=last;part++){
        path(p,"%s/out/%s/%s/%s.%s",storage,id,ver,fmts[part],ext(part));
        int fd=open(p,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0)return NULL;
        struct stat st;
        if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<0||st.st_size>512*1024*1024){
            close(fd);return NULL;
        }
        int64_t pos=offset+(int64_t)n-total;
        total+=st.st_size;
        while(n<sizeof buf && pos>=0 && pos<st.st_size){
            size_t need=sizeof buf-n;
            if((int64_t)need>st.st_size-pos)need=(size_t)(st.st_size-pos);
            ssize_t got=pread(fd,buf+n,need,(off_t)pos);
            if(got<0&&errno==EINTR)continue;
            if(got<=0){close(fd);return NULL;}
            n+=(size_t)got;pos+=got;
        }
        close(fd);
    }
    if(offset>total)return NULL;
    J *r=OBJ();PUT(r,"data",json_object_new_string_len(buf,(int)n));
    PUT(r,"next",JI(offset+n));PUT(r,"eof",JB(offset+(int64_t)n>=total));PUT(r,"version",JS(ver));return r;
}

static void mark(const char *file){
    int f=open(file,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    if(f>=0)close(f);
}
/* A single native update per batch. Only lists already linked in Detour
 * are eligible. Failed imports are retried without redownloading sources. */
static void check_guard(void);
static void deliver(void){
    struct stat s;
    if(!detour||access(UPDATE,X_OK)||access(RELAY,F_OK))return;
    if(!stat(RELAY_ERROR,&s)&&s.st_mtime<=time(NULL)&&time(NULL)-s.st_mtime<300)return;
    pid_t pid=fork();
    if(!pid){
        prctl(PR_SET_PDEATHSIG,SIGTERM);
        execl(DETOUR,DETOUR,"sync",(char *)NULL);
        _exit(127);
    }
    int st=0;pid_t done=-1;
    if(pid>0)do{done=waitpid(pid,&st,0);}while(done<0&&errno==EINTR);
    /* A batch can replace DNS rules even if a different list failed. */
    check_guard();
    if(done<=0||!WIFEXITED(st)||WEXITSTATUS(st)){mark(RELAY_ERROR);return;}
    unlink(RELAY);unlink(RELAY_ERROR);
}
static void check_guard(void){
#ifndef LF_TEST
    int poll=access(RUNTIME "/guard.wait",F_OK)&&access(RUNTIME "/guard.dirty",F_OK)&&
             access(RUNTIME "/guard.error",F_OK);
    if(poll&&access(RUNTIME "/guard.state",F_OK))return;
    pid_t pid=fork();
    if(!pid){
        prctl(PR_SET_PDEATHSIG,SIGTERM);alarm(180);
        execl("/usr/bin/ucode","ucode","/usr/libexec/listforge-guard",poll?"poll":"update",(char *)NULL);
        _exit(127);
    }
    int st=0;pid_t done=-1;
    if(pid>0)do{done=waitpid(pid,&st,0);}while(done<0&&errno==EINTR);
    if(done<=0||!WIFEXITED(st)||WEXITSTATUS(st))mark(RUNTIME "/guard.error");
    else unlink(RUNTIME "/guard.error");
#endif
}
static int schedule(void){
    int lock=locked();
    if(lock<0)return 0;
    check_guard();
    if(load_prefs()||scan()||prepare()||!nsets||graph(NULL,NULL))return *why?1:0;
    char scratch[PATHBUF];path(scratch,"%s/work",storage);purge(scratch);
    for(int z=0;z<nsets;z++){
        Node *x=nodes+order[z];const char *id=x->id;
        char q[PATHBUF],p[PATHBUF],v[33];
        pending_path(q,id);state_path(p,id);
        J *c=config(id),*st=state(id),*parents=OBJ(),*prior=json_object_new_array();
        int queued=!access(q,F_OK);
        if(!BOOL(c,"enabled")){unlink(q);goto next;}
        const char *broken=NULL;
        const char *stamp=x->filter?(plan?plan_id:"unavailable"):"";
        int changed=strcmp(stamp,STR(st,"policyVersion"))!=0;
        for(int j=0;j<nsets;j++)if((x->parents|x->prior)&(UINT64_C(1)<<j)){
            const char *dep=nodes[j].id;
            int automatic=(x->prior&(UINT64_C(1)<<j))!=0;
            if(!version(dep,v)||(!automatic&&nodes[j].bad))broken=dep;
            if(automatic)json_object_array_add(prior,JS(dep));
            if(strcmp(v,STR(GET(st,"parents"),dep)))changed=1;
            PUT(parents,dep,JS(v));
        }
        time_t now=time(NULL);
        int64_t last=NUM(st,"checked"),interval=NUM(c,"interval")*60;
        int retry=*STR(st,"error")!=0;
        int due=(!last||last>now||BOOL(st,"running")||(interval&&last+interval<=now));
        if(!retry&&(!version(id,v)||changed))due=1;
        if(retry&&!broken&&(changed||BOOL(st,"waiting")))due=1;
        if(retry&&interval&&last+300<=now)due=1;
        if(!queued&&!due){x->bad=retry;goto next;}
        /* Track the inputs of the last attempt. A failed build must not
         * spin every minute on the same inputs. A blocked one must resume
         * even if its parent recovers with an identical generation. */
        PUT(st,"parents",json_object_get(parents));
        PUT(st,"policyVersion",JS(stamp));
        PUT(st,"waiting",JB(broken!=NULL));
        PUT(st,"running",JB(1));save_json(p,st);
        why[0]=0;
        if(broken)fail("Источник %s недоступен или не обновился",broken);
        else if(available()<reserve+2*MiB)fail("Недостаточно свободной оперативной памяти");
        else{
            clean(id);
            pid_t child=fork();
            if(!child){
                prctl(PR_SET_PDEATHSIG,SIGTERM);
                alarm(900);int priority=nice(8);(void)priority;
                int rc=build(c,st,plan,prior);
                PUT(st,"checked",JI(time(NULL)));PUT(st,"running",JB(0));
                PUT(st,"error",JS(rc?(*why?why:"Не удалось собрать список"):""));
                _exit(save_json(p,st)?1:0);
            }
            int code=0;pid_t done;
            if(child<0)fail("Не удалось запустить сборку");
            else{
                do{done=waitpid(child,&code,0);}while(done<0&&errno==EINTR);
                if(done<0||!WIFEXITED(code)||WEXITSTATUS(code))fail("Сборка остановлена или превысила 15 минут");
            }
            clean(id);purge(scratch);
        }
        if(*why){
            PUT(st,"running",JB(0));PUT(st,"checked",JI(time(NULL)));PUT(st,"error",JS(why));
            save_json(p,st);why[0]=0;
        }
        unlink(q);
        FREE(st);st=state(id);x->bad=*STR(st,"error")!=0;
        if(!x->bad&&detour&&!access(UPDATE,X_OK))mark(RELAY);
next:
        FREE(st);FREE(c);FREE(parents);FREE(prior);
    }
    deliver();close(lock);return 0;
}
static volatile sig_atomic_t wake;
static void handle(int sig){(void)sig;wake=1;}
static int daemon_loop(void){
    signal(SIGUSR1,handle);
    FILE *f=fopen(RUNTIME "/pid","w");if(!f)return 1;
    fprintf(f,"%d\n",(int)getpid());fclose(f);
    for(;;){
        wake=0;
        pid_t pid=fork();
        if(!pid){
            prctl(PR_SET_PDEATHSIG,SIGTERM);
            _exit(schedule());
        }
        if(pid>0)while(waitpid(pid,NULL,0)<0&&errno==EINTR){}
        if(!wake)sleep(60);
    }
}
static J *request(const char *method,J *a){
    const char *id=STR(a,"id");char p[PATHBUF];
    if(strcmp(method,"settings")&&load_prefs())return NULL;
    if(scan())return NULL;
    if(!strcmp(method,"status"))return status();
    if(!strcmp(method,"get")||!strcmp(method,"remove")||!strcmp(method,"chunk")||(!strcmp(method,"build")&&*id)){
        if(!valid_id(id)||find(id)<0){fail("Список не найден");return NULL;}
    }
    if(!strcmp(method,"get")){
        J *r=OBJ();PUT(r,"config",config(id));return r;
    }
    if(!strcmp(method,"chunk"))return chunk(a);
    int lk=locked();if(lk<0){fail("Сейчас идёт обновление. Повторите после завершения");return NULL;}
    if(!strcmp(method,"settings")){
        /* Clients from 1.0 do not send the switch. Preserve its value. */
        J *old=read_json(SETTINGS);
        if(old){detour=BOOL(old,"detour");FREE(old);}
        if(prefs(a)||prepare())return NULL;
        char chk[PATHBUF];path(chk,"%s/.link-XXXXXX",storage);
        if(!mkdtemp(chk)){fail("Нет доступа к накопителю");return NULL;}
        char test[PATHBUF];path(test,"%s/test",chk);
        int bad=symlink("target",test);purge(chk);
        if(bad){fail("Выберите накопитель с поддержкой символьных ссылок, например ext4");return NULL;}
        J *set=OBJ();PUT(set,"storage",JS(storage));PUT(set,"budget",JI(budget/MiB));PUT(set,"reserve",JI(reserve/MiB));
        PUT(set,"detour",JB(detour));
        J *prev=read_json(SETTINGS);
        int rebuild=!prev||strcmp(STR(prev,"storage"),storage)||NUM(prev,"budget")!=(int64_t)(budget/MiB)||NUM(prev,"reserve")!=(int64_t)(reserve/MiB);
        FREE(prev);
        int rc=save_json(SETTINGS,set);FREE(set);
        if(rc)return NULL;
        unlink(RELAY_ERROR);
        if(detour&&!access(UPDATE,X_OK))mark(RELAY);else unlink(RELAY);
        if(rebuild)for(int i=0;i<nsets;i++)if(enqueue(nodes[i].id))return NULL;
    }else if(!strcmp(method,"save")){
        if(!clean_string(GET(a,"data"))||strlen(STR(a,"data"))>MAXCFG){fail("Лимит 40 КиБ");return NULL;}
        J *c=json_tokener_parse(STR(a,"data"));
        if(validate(c)||graph(c,NULL)){FREE(c);return NULL;}
        id=STR(c,"id");config_path(p,id);
        J *old=config(id);
        int update_guard=strcmp(STR(old,"protect"),STR(c,"protect"))!=0;
        FREE(old);
        int rc=save_json(p,c);
        if(!rc&&update_guard)mark(RUNTIME "/guard.dirty");
        if(!rc&&BOOL(c,"enabled"))rc=enqueue(id);
        FREE(c);if(rc)return NULL;
    }else if(!strcmp(method,"remove")){
        if(graph(NULL,id)||prepare())return NULL;
        J *c=config(id);
        int protected=*STR(c,"protect")!=0;
        FREE(c);
        if(protected){fail("Сначала отключите защиту VPN для этого списка");return NULL;}
        path(p,"%s/out/%s",storage,id);
        if(purge(p)){fail("Не удалось удалить результат");return NULL;}
        config_path(p,id);if(unlink(p)){fail("Не удалось удалить настройки");return NULL;}
        state_path(p,id);unlink(p);pending_path(p,id);unlink(p);
    }else if(!strcmp(method,"build")){
        for(int i=0;i<nsets;i++)if(!*id||!strcmp(id,nodes[i].id))if(enqueue(nodes[i].id))return NULL;
    }else return NULL;
    close(lk);wakeup();
    J *r=OBJ();PUT(r,"ok",JB(1));return r;
}
int main(int argc,char **argv){
    umask(0077);
    if(argc==2&&!strcmp(argv[1],"list")){puts(SCHEMA);return 0;}
    if(dir(CONFIG)||dir(JOBS)||dir(RUNTIME)){fputs(why,stderr);return 1;}
    if(argc==3&&!strcmp(argv[1],"daemon")&&!strcmp(argv[2],"boot")){
        /* S17 precedes dnsmasq and the network. A first successful health
         * check can release protected DNS before large downloads start. */
        for(int i=0;i<15;i++){
            sleep(4);
            if(access(RUNTIME "/guard.wait",F_OK))continue;
            int lk=locked();if(lk<0)continue;
            check_guard();close(lk);
        }
        return daemon_loop();
    }
    if(argc==2&&!strcmp(argv[1],"daemon"))return daemon_loop();
    if(argc==2&&!strcmp(argv[1],"tick"))return schedule();
    if(argc!=3||strcmp(argv[1],"call"))return 2;
    struct json_tokener *tok=json_tokener_new_ex(12);
    if(!tok)return 1;
    J *a=NULL;char buf[4096];ssize_t n;size_t total=0;
    while((n=read(STDIN_FILENO,buf,sizeof buf))>0){
        if((total+=(size_t)n)>131072)break;
        a=json_tokener_parse_ex(tok,buf,(int)n);
        if(json_tokener_get_error(tok)!=json_tokener_continue)break;
    }
    json_tokener_free(tok);
    if(!a)a=OBJ();
    J *r=request(argv[2],a);
    if(!r){r=OBJ();PUT(r,"error",JS(*why?why:"Не удалось обработать запрос"));}
    puts(JSON(r));fflush(stdout);FREE(a);FREE(r);
    return 0;
}
