#ifndef LF_PARSE_H
#define LF_PARSE_H

/* The input line is NUL-terminated and mutable. The callback must copy value
 * before returning. One line can contain several domain entries (hosts or
 * dnsmasq). Return the number of records, 0 for a comment/header, -1 for an
 * unsupported/invalid rule, or -2 if the callback failed. Domains are stored
 * as names, without a separate exact/suffix flag. */
int lf_parse(char *line, int (*emit)(char type, const char *value, int exclude));

#endif
