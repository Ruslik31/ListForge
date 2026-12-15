#ifndef LF_MERGE_H
#define LF_MERGE_H

/* One instance per process. Directory must be private and empty. Quota is
 * for allocated scratch blocks; reserve is the free space left on that fs.
 * The caller discards the entire scratch directory on error or interruption.
 * Inputs are canonical values from lf_parse. Outputs are sorted by DNS
 * labels (TLD first), then network bytes for IPv4 and IPv6. Callback strings
 * are valid only until the callback returns. All failures are non-zero.
 * Domain exclusion filters names, not holes in a wildcard. IP exclusions
 * perform actual subtraction, splitting containing networks as needed.
 * The exclusion-only type 'e' matches a domain without its descendants. */
int lf_init(const char *workdir, unsigned long long quota,
            unsigned long long reserve, int compact);
int lf_add(char type, const char *value, int exclude);
int lf_finish(int (*write_item)(char type, const char *value));
const char *lf_error(void);

#endif
