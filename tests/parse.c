/* gcc -std=c11 -O2 -Wall -Wextra -Werror src/parse.c tests/parse.c -o /tmp/lf-test && /tmp/lf-test */
#include "../src/parse.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int seen;
static char output[2048];
static int emit(char t, const char *s, int exclude)
{
    size_t off = strlen(output);
    assert(strlen(s) <= 253);
    assert(off + strlen(s) + 4 < sizeof(output));
    snprintf(output + off, sizeof(output) - off, "%s%s%c:%s", off ? " " : "", exclude ? "!" : "", t, s);
    seen++;
    return 0;
}
static int fail(char t, const char *s, int exclude)
{
    (void)t;
    (void)s;
    (void)exclude;
    return 1;
}
static void check(const char *line, int expected, const char *want)
{
    size_t n = strlen(line);
    char *buf = malloc(n + 1);
    assert(buf);
    memcpy(buf, line, n + 1);
    seen = 0;
    output[0] = 0;
    int actual = lf_parse(buf, emit);
    if (actual != expected || (actual < 0 ? 0 : actual) != seen || strcmp(output, want)) {
        fprintf(stderr, "'%s' got %d[%s], expected %d[%s]\n",line,actual,output,expected,want);
        abort();
    }
    free(buf);
}
int main(void)
{
    const char *bad[] = {
        "255.0.0.999", "1.2.3", "123", "a._tld", "a.c", "single", "-", "*", "a..com", "..invalid.net",
        "-abc.net", "abc-.net", "foo..bar.com", "||example.com", "||example.com^$third-party",
        "@@||example.com^$script", "https://example.com/", "http://example.com/foo", "test.com/path",
        "foo.com:8443", "bar.com##p", "abc.ru $invalid", "abc.com not-a-comment", "abc.com @@ @",
        "0.0.0.0 valid.org not-a-domain", "nftset=/foo.local/***/4#inet#fw4#id",
        "keyword:net", "regexp:.*abc.net", "include:foo.net", "domain:..foo.com",
        "DOMAIN-KEYWORD,shop", "IP-CIDR6,1.1.1.1", "IP-CIDR,1::1", "SRC-IP-CIDR,1.2.3.4/24",
        "255.0.0.1/0", "0.0.0.0/0", "2001:db8::1/0", "10.0.0.1/33", "10.0.0.1/",
        "10.0.0.1/-1", "10.0.0.1/0x1", "2001:db8::1/129", "1.2.3.4:53", "[invalid.ip]",
        "192.168.01.01", "full:foo./bar", "address=/foo.com", "abc", "xn--bcher-kva",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.foo",
        "foo.com#bad", "--!?", "254.0.0.1 @", "abc.com @attr trailing",
        "add address=foo.com address=bar.com", "add address=$(foo)", "add address=example.org;",
        "add comment=\"address=evil.example\" list=x", "payload:", NULL
    };
    for (size_t i = 0; bad[i]; ++i) check(bad[i], !strcmp(bad[i], "payload:") ? 0 : -1, "");
    check("  # hello", 0, "");
    check("", 0, "");
    check("! ho", 0, "");
    check("  ::1 localhost ip6-localhost ip6-loopback", 0, "");
    check("\xef\xbb\xbf" "Foo.EXAMPLE.com. # comment \r\n",1,"d:foo.example.com");
    check("*.Example.com",1,"d:example.com");
    check(" _sip._tcp.example.net",1,"d:_sip._tcp.example.net");
    check(".xn--e1afmkfd.XN--P1AI",1,"d:xn--e1afmkfd.xn--p1ai");
    check("12.org",1,"d:12.org");
    check("1.2.3.4/32",1,"4:1.2.3.4");
    check("192.0.2.201/25",1,"4:192.0.2.128/25");
    check("::FFFF:192.0.2.1/128",1,"6:::ffff:192.0.2.1");
    check("2001:DB8::7/64",1,"6:2001:db8::/64");
    check("2001:DB8:ABCD::1234/37",1,"6:2001:db8:a800::/37");
    check("::1",1,"6:::1");
    check("0.0.0.0 foo.com     bar.org   # baz.org",2,"d:foo.com d:bar.org");
    check("::1 foo.com my.foo.com",2,"d:foo.com d:my.foo.com");
    check("127.0.0.1 localhost foo.com",1,"d:foo.com");
    check("domain:ex.org @cn @attr",1,"d:ex.org");
    check("full:example.net:@attr",1,"d:example.net");
    check("example.com @cn",1,"d:example.com");
    check("||example.com^",1,"d:example.com");
    check("@@||Ex.com^$important",1,"!d:ex.com");
    check("||bar.com^$important",1,"d:bar.com");
    check("nftset=/foo.org/bar.com/4#inet#detour#a,6#inet#detour#b",2,"d:foo.org d:bar.com");
    check("address=/foo.org/100::",1,"d:foo.org");
    check("server=/.domain.ru/1.1.1.1#53",1,"d:domain.ru");
    check("ipset=/example.com/example.org/one,two",2,"d:example.com d:example.org");
    check("local=/domain.local/",1,"d:domain.local");
    check("DOMAIN,ex.org",1,"d:ex.org");
    check(" - 'DOMAIN-SUFFIX,Ex.org,Proxy'",1,"d:ex.org");
    check(" - '+.Example.org'",1,"d:example.org");
    check(" - IP-CIDR, 1.2.3.5/24, DIRECT,no-resolve",1,"4:1.2.3.0/24");
    check(" - IP-CIDR6,2001:db8::7/127",1,"6:2001:db8::6/127");
    check("/ip firewall address-list add list=one address=1.2.3.4 comment=\"two words\"",1,"4:1.2.3.4");
    check("/ipv6 firewall address-list add address=2001:db8::7/126 list=three",1,"6:2001:db8::4/126");
    check("add list=two address=foo.org disabled=yes",0,"");
    check("add address=example.org list=two",1,"d:example.org");
    char txt[] = "0.0.0.0 one.org two.org", ip[] = "1.2.3.4", d[] = "one.org";
    assert(lf_parse(txt, fail) == -2);
    assert(lf_parse(ip, fail) == -2);
    assert(lf_parse(d, fail) == -2);
    puts("Parser tests passed");
    return 0;
}
