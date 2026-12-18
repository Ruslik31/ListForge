#include "common.h"
#include "parse.h"
#include "merge.h"
#include <sys/prctl.h>
/* The worker is forked once per job. Neither downloads nor the sorted result
 * are copied into JSON. The most recent complete generation remains readable. */
static char scratch[PATHBUF], dest[PATHBUF], base[PATHBUF];
static FILE *fp[NFMT];
static U accepted, skipped, raw, count[3], previous, written, checkpoint, hard;
static int negative, section;
static char categories[256][72];
static unsigned ncat;

static int emit(char t,const char *s,int ex){
    if (lf_add(t,s,negative||ex)) return fail("%s",lf_error());
    ++accepted;
    return 0;
}
static int exact_domain(char t,const char *s,int ex){
    return t!='d'||ex?-1:emit('e',s,1);
}
static int queue(const char *s){
    size_t n=strcspn(s," \t\r\n#");
    if (!n || n>=sizeof categories[0] || !isalnum((unsigned char)s[0]))
        return fail("Неверное имя категории V2Fly");
    for(size_t i=0;i<n;++i) if(!isalnum((unsigned char)s[i]) && !strchr("_-!.",s[i]))
        return fail("Неверное имя категории V2Fly");
    for(unsigned i=0;i<ncat;i++) if(strlen(categories[i])==n&&!strncasecmp(categories[i],s,n)) return 0;
    if(ncat==256)return fail("Более 256 включений V2Fly");
    for(size_t i=0;i<n;i++)categories[ncat][i]=(char)tolower((unsigned char)s[i]);
    categories[ncat++][n]=0;
    return 0;
}
static int lines(FILE *f,int kind){
    char buf[8194];unsigned line=0;U before=accepted;
    int seen=0;
    while(fgets(buf,sizeof buf,f)){
        line++;
        size_t len=strlen(buf);
        raw+=len;
        if(raw>128*MiB)return fail("Вход превысил 128 МиБ");
        if(!len || (buf[len-1]!='\n' && !feof(f)))return fail("Строка %u слишком длинная или бинарные данные",line);
        char *s=buf;
        if(!strncmp(s,"\xef\xbb\xbf",3))s+=3;
        while(isspace((unsigned char)*s))s++;
        if(!*s)continue;
        if(*s=='<')return fail("Получен HTML/XML вместо списка");
        if(kind==2&&!strncasecmp(s,"include:",8)){
            if(queue(s+8))return -1;
            seen=1; continue;
        }
        int exact=kind==0&&negative&&*s=='=';
        int r=lf_parse(s+exact,exact?exact_domain:emit);
        if(exact&&r!=1)return fail("Ожидается один домен после = в строке %u",line);
        if(r==-2)return -1;
        if(r<0){
            if(kind==0)return fail("Проверьте строку %u в поле «%s»",line,negative?"Исключения":"Вручную");
            if(kind==3)return fail("Повреждён исходный результат, строка %u",line);
            ++skipped;
        }
    }
    if(ferror(f))return fail("Ошибка чтения источника");
    if((kind==1||kind==2)&&!seen&&before==accepted)return fail("Нет распознанных записей в источнике");
    return 0;
}
static int fetch(const char *url,int category){
    int fds[2];
    if(pipe2(fds,O_CLOEXEC))return fail("pipe: %s",strerror(errno));
    pid_t pid=fork();
    if(pid==0){
        prctl(PR_SET_PDEATHSIG,SIGTERM);
        dup2(fds[1],1); close(fds[0]);close(fds[1]);
        signal(SIGPIPE,SIG_DFL);
        const char *proto=!strncmp(url,"https://",8)?"=https":"=http,https";
        execlp("curl","curl","-q","--globoff","-fsL","--proto",proto,"--proto-redir",proto,
            "--max-redirs","4","--connect-timeout","12","--max-time","120",
            "--speed-limit","256","--speed-time","20","--max-filesize","33554432",
            "-A","ListForge/1.0","--url",url,(char*)NULL);
        _exit(127);
    }
    close(fds[1]);
    if(pid<0){close(fds[0]);return fail("fork: %s",strerror(errno));}
    FILE *f=fdopen(fds[0],"r");
    int rc=f?lines(f,category?2:1):fail("fdopen");
    if(f)fclose(f);else close(fds[0]);
    if(rc)kill(pid,SIGTERM);
    int st=0;
    while(waitpid(pid,&st,0)<0)if(errno!=EINTR)return fail("Сбой ожидания curl");
    if(!WIFEXITED(st)||WEXITSTATUS(st)){
        if(rc&&raw&&*why&&strcmp(why,"Нет распознанных записей в источнике"))return rc;
        return fail("Ошибка загрузки, код curl %d",WIFEXITED(st)?WEXITSTATUS(st):-1);
    }
    return rc;
}
static int inputs(J *cfg){
    for(int ex=0;ex<2;++ex){
        negative=ex;
        const char *s=STR(cfg,ex?"exclude":"manual");
        if(*s){
            FILE *f=fmemopen((void*)s,strlen(s),"r");
            if(!f)return fail("Недостаточно памяти");
            int rc=lines(f,0);fclose(f);if(rc)return rc;
        }
        J *refs=GET(cfg,ex?"subtract":"refs");
        EACH(i,refs){
            char p[PATHBUF];
            const char *id=strval(ITEM(refs,i));
            if(!valid_id(id))return fail("Некорректная ссылка");
            /* Pin one generation, even when a mixed TXT is not stored. */
            char ver[33];
            if(!version(id,ver))return fail("Нет результата у %s",id);
            for(int k=1;k<=2;k++){
                path(p,"%s/out/%s/%s/%s.txt",storage,id,ver,fmts[k]);
                FILE *f=fopen(p,"r");
                if(!f)return fail("Нет результата у %s",id);
                int rc=lines(f,3);fclose(f);if(rc)return rc;
            }
        }
    }
    negative=0;
    char *urls=strdup(STR(cfg,"urls")),*left=urls,*s;
    if(!urls)return fail("Недостаточно памяти");
    int k=0;
    while((s=strsep(&left,"\r\n"))){
        s+=strspn(s," \t");
        size_t n=strlen(s);while(n && isspace((unsigned char)s[n-1]))s[--n]=0;
        if(!*s)continue;
        ++k;
        if(!strncmp(s,"v2fly:",6)){if(queue(s+6)){free(urls);return -1;}continue;}
        if(fetch(s,0)){
            char msg[sizeof why];strcpy(msg,why);free(urls);
            return fail("Источник %d. %.245s",k,msg);
        }
    }
    free(urls);
    for(unsigned i=0;i<ncat;++i){
        char url[PATHBUF];path(url,"https://raw.githubusercontent.com/v2fly/domain-list-community/master/data/%s",categories[i]);
        if(fetch(url,1)){
            char msg[sizeof why];strcpy(msg,why);
            return fail("V2Fly %s. %.180s",categories[i],msg);
        }
    }
    return 0;
}

static int room(void){
    if (written>hard || used(scratch)>hard-written)
        return fail("Лимит хранилища. Уменьшите число форматов или увеличьте бюджет");
    if(space()<reserve+65536 || available()<reserve)
        return fail("Исчерпан резерв памяти или места");
    checkpoint=written+32768;
    return 0;
}
static int put(int k,const char *fmt,...) __attribute__((format(printf,2,3)));
static int put(int k,const char *fmt,...){
    if(!fp[k])return 0;
    va_list ap;va_start(ap,fmt);int n=vfprintf(fp[k],fmt,ap);va_end(ap);
    if(n<0)return fail("Ошибка записи: %s",strerror(errno));
    written+=(U)n;
    if(written>=checkpoint)return room();
    return 0;
}
static int output(char t,const char *s){
    int k=t=='d'?0:t=='4'?1:2;
    count[k]++;
    if(k==0){
        if(put(1,"%s\n",s)||put(5,"0.0.0.0 %s\n",s)||put(6,"||%s^\n",s)||
           put(7,"address=/%s/#\n",s)||put(10,"domain:%s\n",s))return -1;
    }else if(put(2,"%s\n",s)||put(2+k,"%s\n",s))return -1;
    const char *mask=k&&!strchr(s,'/')?(k==1?"/32":"/128"):"";
    if(put(8,"  - '%s,%s%s'\n",k==0?"DOMAIN-SUFFIX":k==1?"IP-CIDR":"IP-CIDR6",s,mask))return -1;
    int next=k?2:1;
    if(section!=next){
        if(put(9,"%s\"%s\":[",section?"],":"",k?"ip_cidr":"domain_suffix"))return -1;
        section=next;
    }else if(put(9,","))return -1;
    return put(9,"\"%s%s\"",s,mask);
}
static int outpath(char *p,const char *d,int k){
    path(p,"%s/%s.%s",d,fmts[k],ext(k));
    return 0;
}
static int start_files(J *cfg){
    J *a=GET(cfg,"formats");
    for(int k=1;k<NFMT;k++){
        int on=k<3;
        EACH(i,a)if(!strcmp(strval(ITEM(a,i)),fmts[k]))on=1;
        if(!on)continue;
        char p[PATHBUF];outpath(p,dest,k);
        fp[k]=fopen(p,"we");
        if(!fp[k])return fail("Создание результата: %s",strerror(errno));
    }
    return put(8,"payload:\n")||put(9,"{\"version\":1,\"rules\":[{");
}
static int finish_files(int lazy_plain){
    if(put(9,"]}]}\n"))return -1;
    for(int k=1;k<NFMT;k++)if(fp[k]){
        if(fclose(fp[k]))return fail("Не удалось записать %s",fmts[k]);
        fp[k]=NULL;
    }
    char p[PATHBUF];outpath(p,dest,0);
    if(!count[0]||!(count[1]+count[2])){
        if(symlink(count[0]?"domains.txt":"cidr.txt",p))return fail("Для хранения нужна ФС с поддержкой символьных ссылок");
    }else if(!lazy_plain){
        FILE *mix=fopen(p,"wb");
        if(!mix)return fail("Ошибка создания TXT");
        for(int k=1;k<=2;k++){
            outpath(p,dest,k);
            FILE *in=fopen(p,"rb");
            if(!in){fclose(mix);return fail("Ошибка чтения TXT");}
            size_t n; char buf[8192];
            while((n=fread(buf,1,sizeof buf,in))){
                written+=n;
                if((written>=checkpoint&&room())||fwrite(buf,1,n,mix)!=n){
                    fclose(in);fclose(mix);return *why?-1:fail("Ошибка записи TXT");
                }
            }
            int bad=ferror(in);fclose(in);
            if(bad){fclose(mix);return fail("Ошибка чтения TXT");}
        }
        if(fclose(mix))return fail("Ошибка завершения TXT");
    }
    if(used(dest)>budget-previous)return fail("Превышен бюджет хранилища");
    return 0;
}
static int same(const char *old){
    for(int i=0;i<NFMT;++i){
        char p[PATHBUF],q[PATHBUF];struct stat a,b;
        outpath(p,old,i);outpath(q,dest,i);
        int x=stat(p,&a),y=stat(q,&b);
        if(x&&y)continue;
        if(x||y||a.st_size!=b.st_size)return 0;
        if(i>2)continue;
        FILE *f=fopen(p,"r"),*g=fopen(q,"r");int eq=0;
        if(f&&g){
            char one[4096],two[4096];size_t n;
            eq=1;
            while((n=fread(one,1,sizeof one,f))){
                if(fread(two,1,n,g)!=n||memcmp(one,two,n)){eq=0;break;}
            }
            if(ferror(f)||ferror(g))eq=0;
        }
        if(f)fclose(f);
        if(g)fclose(g);
        if(!eq)return 0;
    }
    return 1;
}
int build(J *cfg,J *st,J *policy,J *earlier){
    const char *id=STR(cfg,"id");
    path(base,"%s/out/%s",storage,id);
    path(scratch,"%s/work",storage);
    path(dest,"%s/gen-XXXXXX",base);
    if(dir(base)||purge(scratch)||dir(scratch))return fail("Недоступен рабочий каталог");
    previous=used(storage);
    if(previous>=budget||previous+65536>=budget)return fail("Нет места для новой версии рядом с предыдущей");
    hard=budget-previous;
    if(room())return -1;
    if(lf_init(scratch,hard,reserve,BOOL(cfg,"compact")))return fail("%s",lf_error());
    if(policy_exclusions(cfg,policy,earlier)||inputs(cfg))return -1;
    if(!mkdtemp(dest))return fail("Создание каталога: %s",strerror(errno));
    if(start_files(cfg))return -1;
    if(lf_finish(output))return *why?-1:fail("%s",lf_error());
    U n=count[0]+count[1]+count[2];
    if(!n||n<(U)NUM(cfg,"min"))return fail("После обработки %llu записей, минимум %lld",n,(long long)NUM(cfg,"min"));
    if(finish_files(BOOL(cfg,"lazyPlain")))return -1;
    char old[PATHBUF],tmp[PATHBUF];
    path(old,"%s/current",base); path(tmp,"%s/.next",base);
    if(!same(old)){
        unlink(tmp);
        if(symlink(strrchr(dest,'/')+1,tmp)||rename(tmp,old))return fail("Не удалось переключить версию");
        PUT(st,"updated",JI(time(NULL)));
    }
    PUT(st,"count",JI(n));PUT(st,"domains",JI(count[0]));PUT(st,"ipv4",JI(count[1]));PUT(st,"ipv6",JI(count[2]));
    PUT(st,"bytes",JI(written));PUT(st,"skipped",JI(skipped));PUT(st,"accepted",JI(accepted));
    return 0;
}
