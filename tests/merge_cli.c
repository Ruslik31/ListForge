/* Test adapter. Read sorted-engine inputs as d:example.org or -4:10.0.0.1. */
#include "../src/merge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int output(char t, const char *s) {
    return printf("%c:%s\n", t, s) < 0;
}
int main(int argc, char **argv) {
    if (argc != 5) return 2;
    if (lf_init(argv[1], strtoull(argv[2], NULL, 10),
                strtoull(argv[3], NULL, 10), atoi(argv[4]))) goto fail;
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        int skip = *line == '-';
        char *p = line + skip;
        if (p[1] != ':' || lf_add(*p, p + 2, skip)) goto fail;
    }
    if (!lf_finish(output)) return 0;
fail:
    fprintf(stderr, "%s\n", lf_error());
    return 1;
}
