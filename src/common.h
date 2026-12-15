#ifndef LF_COMMON
#define LF_COMMON
#include <json-c/json.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <errno.h>
#include <signal.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <ctype.h>
typedef struct json_object J;
typedef unsigned long long U;
#define GET json_object_object_get
#define PUT json_object_object_add
#define ITEM json_object_array_get_idx
#define JS json_object_new_string
#define JI json_object_new_int64
#define JB json_object_new_boolean
#define OBJ json_object_new_object
#define FREE json_object_put
#define NUM(o,k) json_object_get_int64(GET((o),(k)))
#define BOOL(o,k) json_object_get_boolean(GET((o),(k)))
#define STR(o,k) strval(GET((o),(k)))
#define JSON(o) json_object_to_json_string_ext((o),JSON_C_TO_STRING_PLAIN|JSON_C_TO_STRING_NOSLASHESCAPE)
#define IS(o,t) json_object_is_type((o),json_type_##t)
#define LEN(a) (IS((a),array) ? json_object_array_length(a) : 0)
#define EACH(i,a) for(size_t i=0;i<LEN(a);++i)
#define MiB 1048576ULL
#define MAXSETS 64
#define PATHBUF 512
#define NFMT 11
#define MAXCFG 40960
#ifdef LF_TEST
#define CONFIG "./config"
#define RUNTIME "./run"
#define DEFAULT_STORE "./data"
#else
#define CONFIG "/etc/listforge"
#define RUNTIME "/tmp/listforge-state"
#define DEFAULT_STORE "/tmp/listforge"
#endif
extern char storage[128], why[300];
extern const char *fmts[NFMT];
extern U budget,reserve;
static inline const char *strval(J *v) {return IS(v,string)?json_object_get_string(v):"";}
static inline const char *ext(int n) {return n==8?"yaml":n==9?"json":"txt";}
int fail(const char *fmt,...) __attribute__((format(printf,1,2)));
void path(char *buf,const char *fmt,...) __attribute__((format(printf,2,3)));
int dir(const char *p);
int purge(const char *p);
int save_json(const char *file,J *o);
J *read_json(const char *file);
int fmt_index(const char *s);
U available(void);
U space(void);
U used(const char *p);
int version(const char *id,char *out);
int build(J *cfg,J *st,J *policy,J *earlier);
J *policy_order(void);
int policy_index(J *plan,const char *id);
int policy_exclusions(J *cfg,J *plan,J *prior);
int valid_id(const char *s);
#endif
