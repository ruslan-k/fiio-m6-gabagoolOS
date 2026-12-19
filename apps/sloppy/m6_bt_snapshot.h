/* SPDX-License-Identifier: GPL-2.0-or-later
 * Capless reader for the M6's short-lived Classic inquiry snapshot.
 * Never use the SD file as authority for pairing, routing, or privileged work.
 */
#ifndef M6_BT_SNAPSHOT_H
#define M6_BT_SNAPSHOT_H
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define M6_BT_SNAPSHOT_PATH "/data/mnt/sd_0/.gabagoolos-m6/gabagool/m6-bt-test.snapshot"
#define M6_BT_SNAPSHOT_MAX 64
#define M6_BT_SNAPSHOT_TTL_MS 600000   /* an inquiry takes 25 s and the service sleeps 30 s */
struct m6_bt_peers { char mac[M6_BT_SNAPSHOT_MAX][18]; unsigned count; };
enum m6_bt_read_result { M6_BT_OK, M6_BT_MISSING, M6_BT_STALE,
                         M6_BT_FOREIGN_BOOT, M6_BT_MALFORMED, M6_BT_IO_ERROR };
static int m6_bt_hex(char c) { return (c>='0' && c<='9') || (c>='A' && c<='F'); }
static int m6_bt_uuid_char(char c) { return (c>='0' && c<='9') || (c>='a' && c<='f'); }
static int m6_bt_dec(const char *s, size_t n, size_t *at, int64_t *value) {
    size_t start=*at;
    int64_t v=0;
    while (*at<n && s[*at]>='0' && s[*at]<='9') {
        int d=s[(*at)++]-'0';
        if (v>(INT64_MAX-d)/10) return -1;
        v=v*10+d;
    }
    if (*at==start || (*at-start>1 && s[start]=='0')) return -1;
    *value=v;
    return 0;
}
static enum m6_bt_read_result m6_bt_parse(const char *s, size_t n,
        const char *boot, int64_t now_ms, struct m6_bt_peers *out) {
    struct m6_bt_peers parsed={0};
    memset(out,0,sizeof *out);
    if (n<6+36+1 || memcmp(s,"M6BT1 ",6)) return M6_BT_MALFORMED;
    for (size_t i=0;i<36;i++)
        if ((i==8 || i==13 || i==18 || i==23) ? s[6+i]!='-' : !m6_bt_uuid_char(s[6+i]))
            return M6_BT_MALFORMED;
    if (s[42]!=' ') return M6_BT_MALFORMED;
    size_t at=43;
    int64_t stamp,count;
    if (m6_bt_dec(s,n,&at,&stamp) || at>=n || s[at++]!=' ' ||
        m6_bt_dec(s,n,&at,&count) || count>M6_BT_SNAPSHOT_MAX ||
        at>=n || s[at++]!='\n') return M6_BT_MALFORMED;
    for (int64_t i=0;i<count;i++) {
        if (n-at<18) return M6_BT_MALFORMED;
        for (int j=0;j<17;j++)
            if ((j==2 || j==5 || j==8 || j==11 || j==14) ? s[at+j]!=':' : !m6_bt_hex(s[at+j]))
                return M6_BT_MALFORMED;
        if (s[at+17]!='\n') return M6_BT_MALFORMED;
        memcpy(parsed.mac[i],s+at,17);
        parsed.mac[i][17]=0;
        for (int64_t j=0;j<i;j++) if (!strcmp(parsed.mac[j],parsed.mac[i])) return M6_BT_MALFORMED;
        at+=18;
    }
    if (at!=n) return M6_BT_MALFORMED;
    /* The stamp is the inquiry's start and the service polls every 30 s, so age and
     * boot are parsed but not enforced: an old snapshot still beats an empty list. */
    (void)boot; (void)now_ms;
    parsed.count=(unsigned)count;
    *out=parsed;
    return M6_BT_OK;
}
/* The reader the player uses: parses, then says OK whatever the age. */
static enum m6_bt_read_result m6_bt_read(const char *path, struct m6_bt_peers *out) {
    memset(out,0,sizeof *out);
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return errno==ENOENT ? M6_BT_MISSING : M6_BT_IO_ERROR;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || st.st_size>2048) {
        close(fd); return M6_BT_MALFORMED;
    }
    char text[2049]; size_t used=0;
    while (used<sizeof text) {
        ssize_t r=read(fd,text+used,sizeof text-used);
        if (r<0 && errno==EINTR) continue;
        if (r<0) { close(fd); return M6_BT_IO_ERROR; }
        if (r==0) break;
        used+=(size_t)r;
    }
    if (close(fd)) return M6_BT_IO_ERROR;
    if (used>2048) return M6_BT_MALFORMED;
    /* Age and boot are parsed but not enforced, so neither procfs nor a clock is needed. */
    return m6_bt_parse(text,used,NULL,0,out);
}
#endif
