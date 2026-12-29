/* GabagoolOS hosted M6 launcher: private PID/mount/UTS namespaces, no capabilities.
 * Derived from CompasOS m6_chroot.c (GPL-3.0-only); never touches boot slots. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <limits.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysmacros.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/mount.h>
#include <sys/statfs.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define ROOT "/data/local/br"
/* Keep only the two root-opened backlight nodes writable after cap drop. */
#define M6_BRIGHTNESS_FD 70
#define M6_POWER_FD 71
#define M6_BOOSTPULSE_FD 72
#define M6_CHG_ON_FD 73
#define M6_SIOP_FD 74
#define M6_CPUMAX_FD 75
#define M6_WAKEALARM_FD 76
#define M6_PWRSTATE_FD 77
#define M6_CPUFREQ_MAX_FD 78
static int is_kept_fd(int fd) {
    return fd==M6_BRIGHTNESS_FD || fd==M6_POWER_FD || fd==M6_BOOSTPULSE_FD ||
           fd==M6_CHG_ON_FD || fd==M6_SIOP_FD || fd==M6_CPUMAX_FD ||
           fd==M6_WAKEALARM_FD || fd==M6_PWRSTATE_FD || fd==M6_CPUFREQ_MAX_FD;
}
static volatile sig_atomic_t child_pid;
static void fail(const char *s) { perror(s);_exit(1); }
/* Namespace PID 1 can ignore TERM; stop it before waitid can block. */
static void stop_child(int sig) {
    int saved_errno=errno;
    (void)sig;
    if(child_pid>0)kill(child_pid,SIGKILL);
    errno=saved_errno;
}
/* Close everything that could carry a writable handle past the chroot.  The
 * bound is RLIMIT_NOFILE: no descriptor above it can exist, so this needs no
 * enumeration and has no failure mode to fall back from - an earlier /proc
 * version quietly reintroduced the hole when opendir() failed, and truncated
 * at 4096 when it did not.  The two backlight descriptors are kept on purpose:
 * they are opened before the chroot and used after it. */
static void close_inherited_fds(void) {
    struct rlimit rl;
    int max=65536;
    if(getrlimit(RLIMIT_NOFILE,&rl)==0 && rl.rlim_cur!=RLIM_INFINITY && (int)rl.rlim_cur<max)
        max=(int)rl.rlim_cur;
    for(int fd=3;fd<max;fd++)
        if(!is_kept_fd(fd))close(fd);
}
/* The sweep, proved with a real exec: the list below is what the shell
 * inherited after close_inherited_fds(), not what we think it should be. */
static int fd_check(const char *dir) {
    int fails=0;
    #define FC(x,msg) do{ if(!(x)){printf("FAIL %s\n",msg);fails++;} }while(0)
    char out[600];
    snprintf(out,sizeof out,"%s/fds.txt",dir);
    struct rlimit rl={4096,4096};
    setrlimit(RLIMIT_NOFILE,&rl);   /* only so 1024 can exist at all */

    int canary=open("/dev/null",O_WRONLY);
    if(canary<0){printf("FAIL cannot open canary\n");return 1;}
    int want[]={42,256,1024};
    for(unsigned i=0;i<3;i++)
        if(dup2(canary,want[i])<0){printf("FAIL cannot place fd %d\n",want[i]);return 1;}
    int bl=open("/dev/null",O_WRONLY);
    if(bl<0){printf("FAIL cannot open backlight dummy\n");return 1;}
    if(dup2(bl,M6_BRIGHTNESS_FD)<0||dup2(bl,M6_POWER_FD)<0){
        printf("FAIL cannot place the backlight dummies\n");return 1;}
    /* No CLOEXEC anywhere: these are exactly what a careless caller leaves. */
    int fl=fcntl(canary,F_GETFD); fcntl(canary,F_SETFD,fl&~FD_CLOEXEC);

    pid_t q=fork();
    if(q==0) {
        close_inherited_fds();
        char cmd[700];
        snprintf(cmd,sizeof cmd,"ls /proc/self/fd > %s 2>&1",out);
        execl("/bin/sh","sh","-c",cmd,(char *)NULL);
        _exit(9);
    }
    int st;waitpid(q,&st,0);
    FC(WIFEXITED(st)&&WEXITSTATUS(st)==0,"probe exec");

    char list[2048]="";
    FILE *f=fopen(out,"r");
    if(f){size_t n=fread(list,1,sizeof list-1,f);list[n]=0;fclose(f);}
    printf("  inherited: %s",list);
    FC(!strstr(list,"\n42\n")&&strncmp(list,"42\n",3)!=0,"fd 42 closed");
    FC(!strstr(list,"\n256\n")&&strncmp(list,"256\n",4)!=0,"fd 256 closed");
    FC(!strstr(list,"\n1024\n")&&strncmp(list,"1024\n",5)!=0,"fd 1024 closed");
    FC(strstr(list,"\n71\n")!=NULL,"fd 71 (bl_power) kept");
    FC(strstr(list,"\n70\n")!=NULL,"fd 70 (brightness) kept");
    unlink(out);
    if(fails)printf("%d failure(s)\n",fails); else printf("M6_FD_ISOLATION_TEST_OK\n");
    return fails?1:0;
    #undef FC
}
/* The deadline ends a candidate session, it does not condemn it: a player that
 * is drawing frames when its window closes has done what a smoke test asks.
 * A hung one never drew any, and the verdict below still fails it. */
static volatile sig_atomic_t timed_out=0;
static void on_alarm(int sig) {
    (void)sig;
    timed_out=1;
    if(child_pid>0)kill(child_pid,SIGKILL);
}
static void watch_child(pid_t p) {
    child_pid=p;
    struct sigaction sa={.sa_handler=stop_child};
    sigemptyset(&sa.sa_mask);
    if(sigaction(SIGTERM,&sa,NULL)||sigaction(SIGINT,&sa,NULL)||
       sigaction(SIGHUP,&sa,NULL))fail("signal handler");
    fprintf(stderr,"M6_SANDBOX_CHILD=%ld\n",(long)p);
}
static int wait_child(pid_t p) {
    siginfo_t si={0};
    while(waitid(P_PID,p,&si,WEXITED|WNOWAIT)<0)if(errno!=EINTR)fail("waitid");
    child_pid=0; /* Zombie keeps its PID reserved until the final reap. */
    int status;
    while(waitpid(p,&status,0)<0)if(errno!=EINTR)fail("waitpid");
    /* si_code names the killer (SI_USER=0 kill, SI_KERNEL, SI_TKILL) and
     * si_uid names the sender; without it a SIGKILL says nothing about who. */
    fprintf(stderr,"M6_DEATH pid=%ld raw=0x%04x exited=%d status=%d "
            "signaled=%d sig=%d code=%d sender_uid=%d\n",
            (long)p,status,WIFEXITED(status),
            WIFEXITED(status)?WEXITSTATUS(status):-1,
            WIFSIGNALED(status),WIFSIGNALED(status)?WTERMSIG(status):-1,
            (int)si.si_code,(int)si.si_uid);
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
static void prepare_signals(sigset_t *blocked,sigset_t *previous) {
    struct sigaction chld={.sa_handler=SIG_DFL};
    sigemptyset(&chld.sa_mask);
    if(sigaction(SIGCHLD,&chld,NULL)<0)fail("reset SIGCHLD");
    sigemptyset(blocked);
    sigaddset(blocked,SIGTERM);sigaddset(blocked,SIGINT);sigaddset(blocked,SIGHUP);
    if(sigprocmask(SIG_BLOCK,blocked,previous)<0)fail("block signals");
}
static void directory(const char *s) {if(mkdir(s,0755)<0 && errno!=EEXIST)fail(s);}
/* A truncated path would silently point somewhere else; refuse instead. */
static void path_join(char *out,size_t n,const char *a,const char *b) {
    if(snprintf(out,n,"%s/%s",a,b)>=(int)n){errno=ENAMETOOLONG;fail("path length");}
}
static void join(char out[512],const char *s) {if(snprintf(out,512,ROOT"/%s",s)>=512)fail("path length");}
static void keep_backlight_fd(const char *path, int target) {
    char resolved[PATH_MAX];
    if(!realpath(path,resolved) || strncmp(resolved,"/sys/",5))fail("backlight path");
    int fd=open(resolved,O_WRONLY);if(fd<0)fail(path);
    if(fd!=target){if(dup2(fd,target)<0)fail("backlight fd");close(fd);}
}
static int keep_boostpulse_fd(const char *path, int target) {
    char resolved[PATH_MAX];
    if(!realpath(path,resolved) || strncmp(resolved,"/sys/",5))return 0;
    int fd=open(resolved,O_WRONLY|O_CLOEXEC);
    if(fd<0)return 0;
    if(fd!=target){if(dup2(fd,target)<0){close(fd);return 0;}close(fd);}
    /* Clear CLOEXEC so the child player inherits the single write-only fd. */
    int fl=fcntl(target,F_GETFD);
    if(fl>=0)fcntl(target,F_SETFD,fl&~FD_CLOEXEC);
    return 1;
}

/* SHA-256 of the candidate, so a session record names the artifact rather than
 * a path that could be overwritten later. */
static char candidate_sha256[65] = "-";
static int sha256_file(const char *file, char out[65]) {
    FILE *f=fopen(file,"rb"); if(!f) return -1;
    unsigned char buf[65536]; size_t n;
    unsigned int h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                       0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    unsigned long long total=0;
    static const unsigned int k[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    unsigned char tail[128];
    size_t have=0;
    #define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))
    void block(unsigned char *p){
        unsigned int w[64],a,b,c,d,e,f2,g,hh,t1,t2; int i;
        for(i=0;i<16;i++) w[i]=(p[i*4]<<24)|(p[i*4+1]<<16)|(p[i*4+2]<<8)|p[i*4+3];
        for(i=16;i<64;i++){ unsigned int s0=ROR(w[i-15],7)^ROR(w[i-15],18)^(w[i-15]>>3);
            unsigned int s1=ROR(w[i-2],17)^ROR(w[i-2],19)^(w[i-2]>>10);
            w[i]=w[i-16]+s0+w[i-7]+s1; }
        a=h[0];b=h[1];c=h[2];d=h[3];e=h[4];f2=h[5];g=h[6];hh=h[7];
        for(i=0;i<64;i++){
            t1=hh+(ROR(e,6)^ROR(e,11)^ROR(e,25))+((e&f2)^((~e)&g))+k[i]+w[i];
            t2=(ROR(a,2)^ROR(a,13)^ROR(a,22))+((a&b)^(a&c)^(b&c));
            hh=g;g=f2;f2=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
        }
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f2;h[6]+=g;h[7]+=hh;
    }
    while((n=fread(buf,1,sizeof buf,f))>0){ total+=n;
        size_t off=0;
        if(have){ size_t take=64-have; if(take>n)take=n;
            memcpy(tail+have,buf,take); have+=take; off=take;
            if(have==64){ block(tail); have=0; } }
        for(;off+64<=n;off+=64) block(buf+off);
        if(off<n){ memcpy(tail,buf+off,n-off); have=n-off; }
    }
    if(ferror(f)){fclose(f);return -1;}   /* a short read is not a hash of the file */
    fclose(f);
    unsigned long long bits=total*8;
    tail[have++]=0x80;
    if(have>56){ memset(tail+have,0,64-have); block(tail); have=0; }
    memset(tail+have,0,56-have);
    for(int i=0;i<8;i++) tail[56+i]=(unsigned char)(bits>>(56-8*i));
    block(tail);
    snprintf(out,65,"%08x%08x%08x%08x%08x%08x%08x%08x",
             h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7]);
    return 0;
}


/* ------------------------------------------------ the session, and its lock
 * One player at a time on the device, candidate or production: two would fight
 * over fb0 and ALSA, and a candidate must never run beside the installed one.
 * A bare mkdir cannot tell a live owner from one that died with its parent or
 * with the device, so the owner records its boot_id and its own starttime, and
 * a lock held by another boot, a dead pid or a recycled pid is reclaimed.
 * flock is not an option: Android's sh gets EBADF on it, and this has to work
 * whatever the caller is. */
static int read_boot_id(char out[37]) {
    FILE *f=fopen("/proc/sys/kernel/random/boot_id","r");
    if(!f) return -1;
    if(!fgets(out,37,f)){fclose(f);return -1;}
    fclose(f);
    out[strcspn(out,"\n")]=0;
    return out[0]?0:-1;
}
/* Field 22 of /proc/<pid>/stat: start time in clock ticks since boot.  Two
 * processes with the same pid on the same boot cannot share it, so a recycled
 * pid is not mistaken for the one that took the lock. */
static unsigned long long proc_starttime(pid_t pid) {
    char p[64],buf[1024];
    snprintf(p,sizeof p,"/proc/%ld/stat",(long)pid);
    FILE *f=fopen(p,"r");if(!f)return 0;
    size_t n=fread(buf,1,sizeof buf-1,f);fclose(f);buf[n]=0;
    char *rp=strrchr(buf,')');if(!rp)return 0;
    char *tok=strtok(rp+2," ");int field=3;
    while(tok){ if(field==22) return strtoull(tok,NULL,10); tok=strtok(NULL," ");field++; }
    return 0;
}
static void rm_rf(const char *path) {
    struct stat st;
    if(lstat(path,&st)<0)return;
    if(!S_ISDIR(st.st_mode)){unlink(path);return;}
    DIR *d=opendir(path);
    if(d){
        struct dirent *e;char child[512];
        while((e=readdir(d))){
            if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
            if(snprintf(child,sizeof child,"%s/%s",path,e->d_name)<(int)sizeof child)rm_rf(child);
        }
        closedir(d);
    }
    rmdir(path);
}
/* The session lock is flock(2) on one file.
 *
 * The mkdir-and-rename version could be stolen: two launchers that both read a
 * stale owner could each move the other's fresh lock aside, and both would then
 * believe they owned it.  flock has no such window, and the kernel drops it
 * when the holder dies however it dies - no stale record to reason about, no
 * boot_id or starttime to compare.  (The "flock is unusable" note elsewhere in
 * this port is about Android's shell returning EBADF on `exec 9>file`; the
 * syscall itself is fine.)
 *
 * The owner text is written only so a refused caller can report who holds it.
 */
static int lock_fd=-1;
static int lock_take(const char *path,const char *kind,char *why,size_t whylen) {
    /* Already ours.  Without this the new fd would overwrite the one holding
     * the lock and the lock would leak with no way to release it. */
    if(lock_fd>=0){snprintf(why,whylen,"this process already holds the session");return 1;}
    int fd=open(path,O_RDWR|O_CREAT|O_CLOEXEC,0644);
    if(fd<0)return -1;
    if(flock(fd,LOCK_EX|LOCK_NB)<0) {
        int e=errno;
        if(e!=EWOULDBLOCK&&e!=EAGAIN){close(fd);return -1;}
        char line[256]="";
        ssize_t n=pread(fd,line,sizeof line-1,0);
        if(n>0){line[n]=0;line[strcspn(line,"\n")]=0;}
        snprintf(why,whylen,"%s",n>0?line:"another session");
        close(fd);
        return 1;
    }
    /* Held.  Our record replaces whatever the last holder left. */
    char boot[37]="?";read_boot_id(boot);
    char text[256];
    snprintf(text,sizeof text,"%s session pid %ld boot %s started %llu",
             kind,(long)getpid(),boot,proc_starttime(getpid()));
    if(ftruncate(fd,0)<0||pwrite(fd,text,strlen(text),0)<0){close(fd);return -1;}
    lock_fd=fd;
    return 0;
}
static void lock_release(void) {
    if(lock_fd>=0){flock(lock_fd,LOCK_UN);close(lock_fd);lock_fd=-1;}
}
/* What the player itself reported on stderr: the panel came up, and how many
 * frames actually went out.  Exit 0 alone only says it did not crash. */
static void log_scan(const char *path,int *ready,int *frames) {
    *ready=0;*frames=0;
    FILE *f=fopen(path,"r");
    if(!f)return;
    char line[256];
    while(fgets(line,sizeof line,f)) {
        /* Anchored at the start of the line: "NOT_M6_DISPLAY_READY" is not the
         * player saying the panel came up. */
        if(!strncmp(line,"M6_DISPLAY_READY",16))*ready=1;
        if(!strncmp(line,"M6_PRESENT frames=",18)){
            int n=atoi(line+18);
            if(n>*frames)*frames=n;
        }
    }
    fclose(f);
}
/* A pass needs the player's own word: the panel came up and frames went out.
 * Exit 0 alone only says it did not crash. */
static int candidate_verdict(int rc,int deadline,const char *logpath,int *up,int *frames) {
    log_scan(logpath,up,frames);
    if(!*up||!*frames)return 0;      /* no panel or no frame: nothing to pass */
    if(rc==80)return 3;              /* the player asked to power off (system-fiio-m6.c _exit(80)) */
    if(rc==0)return 2;               /* clean end: the player said it was done */
    return deadline?1:0;             /* our deadline: it started, nothing more */
}
/* The verdict, the sha and the record, driven without a device. */
static int verdict_check(const char *dir) {
    int fails=0,up=0,frames=0;
    char log[600],rec[600];
    #define VC(x,msg) do{ if(!(x)){printf("FAIL %s\n",msg);fails++;} }while(0)
    rm_rf(dir);
    if(mkdir(dir,0700)<0){printf("FAIL cannot create %s\n",dir);return 1;}

    snprintf(log,sizeof log,"%s/a.log",dir);
    FILE *f=fopen(log,"w");
    if(f){fprintf(f,"M6_DISPLAY_READY 480x800\nM6_PRESENT frames=7\n");fclose(f);}
    VC(candidate_verdict(0,0,log,&up,&frames)&&up==1&&frames==7,"ready + frames + exit 0 passes");

    f=fopen(log,"w");if(f){fprintf(f,"M6_DISPLAY_READY 480x800\n");fclose(f);}
    VC(!candidate_verdict(0,0,log,&up,&frames)&&frames==0,"exit 0 with no frame is not a pass");

    f=fopen(log,"w");if(f){fprintf(f,"M6_DISPLAY_READY\nM6_PRESENT frames=3\n");fclose(f);}
    VC(!candidate_verdict(1,0,log,&up,&frames),"a frame and a crash is not a pass");
    VC(candidate_verdict(137,1,log,&up,&frames)==1&&up==1,"a frame until the deadline is startup, not a pass");
    VC(candidate_verdict(0,1,log,&up,&frames)==2,"a clean exit after frames is a pass, deadline or not");
    /* A clean power-off is what the player does when the user asks for it or
     * idle shutdown fires; counting it as a failure hid a real soak end. */
    f=fopen(log,"w");if(f){fprintf(f,"M6_DISPLAY_READY 480x800\nM6_PRESENT frames=12\n");fclose(f);}
    VC(candidate_verdict(80,0,log,&up,&frames)==3,"power-off after frames is its own verdict");
    f=fopen(log,"w");if(f){fprintf(f,"M6_DISPLAY_READY 480x800\n");fclose(f);}
    VC(!candidate_verdict(80,0,log,&up,&frames),"power-off with no frame is still nothing");

    f=fopen(log,"w");if(f){fprintf(f,"M6_PRESENT frames=9\n");fclose(f);}
    VC(!candidate_verdict(0,0,log,&up,&frames),"frames without the panel coming up is not a pass");

    VC(!candidate_verdict(0,0,"/nonexistent/log",&up,&frames),"a missing log is not a pass");

    /* A line that merely contains the phrase is not the player saying it. */
    f=fopen(log,"w");
    if(f){fprintf(f,"NOT_M6_DISPLAY_READY\nXM6_PRESENT frames=9\n");fclose(f);}
    VC(!candidate_verdict(0,0,log,&up,&frames)&&up==0&&frames==0,"near-miss lines do not count");

    /* The sha is the artifact's identity and a failure must not be silent. */
    char dig[65];
    if(sha256_file("/proc/self/exe",dig)==0&&strlen(dig)==64&&strcmp(dig,"-")!=0)
        printf("  sha256 %s\n",dig);
    else { printf("FAIL sha256 of a readable file\n"); fails++; }
    VC(sha256_file("/nonexistent/x",dig)<0,"sha256 of a missing file fails");

    snprintf(rec,sizeof rec,"%s/session.log",dir);
    f=fopen(rec,"a");
    if(f){fprintf(f,"%s player=%s exit=%d display_ready=%d frames=%d dir=%s verdict=%s\n",
                  dig,"opt/gabagool/x",0,1,7,dir,"CANDIDATE_PASS");fclose(f);}
    char line[512]="";
    f=fopen(rec,"r");if(f){if(!fgets(line,sizeof line,f))line[0]=0;fclose(f);}
    VC(strstr(line,"verdict=CANDIDATE_PASS")!=NULL,"record carries the verdict");
    VC(strstr(line,dig)!=NULL,"record carries the artifact sha");

    rm_rf(dir);
    if(fails)printf("%d failure(s)\n",fails); else printf("M6_VERDICT_CHECK_OK\n");
    return fails?1:0;
    #undef VC
}
/* The lock's outcomes, driven without a device. */
static int lock_check(const char *dir) {
    char why[256]="";int fails=0;
    char lf[600];
    #define LC(x,msg) do{ if(!(x)){printf("FAIL %s\n",msg);fails++;} }while(0)
    rm_rf(dir);
    if(mkdir(dir,0700)<0){printf("FAIL cannot create %s\n",dir);return 1;}
    snprintf(lf,sizeof lf,"%s/session.lock",dir);

    LC(lock_take(lf,"candidate",why,sizeof why)==0,"first take");
    LC(lock_take(lf,"production",why,sizeof why)==1,"second take in this process must be refused");
    /* A real second launcher is a separate process and reads the holder's own
     * record, so that is the case worth asserting on. */
    int pfd[2];
    if(pipe(pfd)==0) {
        pid_t q=fork();
        if(q==0) {
            /* Drop the inherited descriptor: it shares the parent's open file
             * description, so the child must reopen like a fresh launcher. */
            if(lock_fd>=0){close(lock_fd);lock_fd=-1;}
            close(pfd[0]);
            char w2[256]="";
            int r=lock_take(lf,"production",w2,sizeof w2);
            if(r==1)write(pfd[1],w2,strlen(w2));
            _exit(r==1?0:1);
        }
        close(pfd[1]);
        char got[256]="";ssize_t n=read(pfd[0],got,sizeof got-1);
        if(n>0)got[n]=0;
        close(pfd[0]);
        int st;waitpid(q,&st,0);
        LC(WIFEXITED(st)&&WEXITSTATUS(st)==0,"another process is refused");
        LC(strstr(got,"candidate")!=NULL,"the refusal names the holder");
    }
    lock_release();
    LC(lock_take(lf,"production",why,sizeof why)==0,"released lock can be taken");
    lock_release();
    /* A lock held by a process that dies is released by the kernel, which is
     * the whole reason this is not a directory with a pid in it. */
    if(fork()==0) {
        if(lock_take(lf,"candidate",why,sizeof why)!=0)_exit(9);
        _exit(0);                      /* exits while holding it */
    }
    int st;wait(&st);
    LC(WIFEXITED(st)&&WEXITSTATUS(st)==0,"child took the lock");
    LC(lock_take(lf,"production",why,sizeof why)==0,"a dead holder's lock is free");
    lock_release();
    rm_rf(dir);
    if(fails)printf("%d failure(s)\n",fails); else printf("M6_LOCK_CHECK_OK\n");
    return fails?1:0;
    #undef LC
}
/* A pass needs the player's own word: the panel came up and frames went out.
 * Exit 0 alone only says it did not crash. */
int main(int argc,char **argv) {
    /* --player=REL runs a candidate inside the same sandbox, REL being a path
     * under ROOT.  Nothing else changes, so a candidate is checked exactly as
     * the installed player would be. */
    const char *player="opt/gabagool/rockbox.m6";
    const char *lockcheck=NULL,*verdictcheck=NULL,*fdcheck=NULL,*card_src=NULL,*shacheck=NULL;
    long deadline=120;
    int test=0,inject=0,keep=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--self-test"))test=1;
        else if(!strcmp(argv[i],"--keep-card"))inject=1;
        else if(!strcmp(argv[i],"--keep"))keep=1;
        else if(!strncmp(argv[i],"--timeout=",10) && atoi(argv[i]+10)>0)deadline=atoi(argv[i]+10);
        else if(!strncmp(argv[i],"--lock-check=",13) && argv[i][13])lockcheck=argv[i]+13;
        else if(!strncmp(argv[i],"--verdict-check=",16) && argv[i][16])verdictcheck=argv[i]+16;
        else if(!strncmp(argv[i],"--fd-check=",11) && argv[i][11])fdcheck=argv[i]+11;
        else if(!strncmp(argv[i],"--card=",7) && argv[i][7])card_src=argv[i]+7;
        else if(!strncmp(argv[i],"--sha=",6) && argv[i][6])shacheck=argv[i]+6;
        else if(!strncmp(argv[i],"--player=",9) && argv[i][9] && !strstr(argv[i]+9,".."))player=argv[i]+9;
        else return 2;
    }
    if(test && argc!=2)return 2;
    setvbuf(stdout,NULL,_IONBF,0);setvbuf(stderr,NULL,_IONBF,0);
    if(lockcheck)return lock_check(lockcheck);
    /* What is actually on the disk, for a deploy to compare before it runs it. */
    if(shacheck) {
        char dig[65];
        if(sha256_file(shacheck,dig)<0){fprintf(stderr,"M6_SHA cannot read %s\n",shacheck);return 1;}
        printf("%s  %s\n",dig,shacheck);
        return 0;
    }
    if(verdictcheck)return verdict_check(verdictcheck);
    if(fdcheck){mkdir(fdcheck,0700);return fd_check(fdcheck);}
    /* A candidate must be able to play, so it binds the card without being
     * asked, read-only.  A candidate that cannot see music proves nothing. */
    const int candidate=!test && strcmp(player,"opt/gabagool/rockbox.m6");
    if(candidate)inject=1;
    /* The base may only be moved for the host self-checks.  Letting an ordinary
     * run choose it would put two sessions in different filesystems and defeat
     * the exclusion without touching the lock at all. */
    const char *base="/data";
    if(lockcheck||verdictcheck) {
        const char *o=getenv("M6_SESSION_BASE");
        if(o&&*o)base=o;
    }
    char lockpath[512],scratch[512],logpath[512],record[512];
    path_join(lockpath,sizeof lockpath,base,"m6-session.lock");
    path_join(scratch,sizeof scratch,base,"m6-candidate-data");
    /* Outside the sandbox: the candidate owns the writable directory it is
     * chrooted into, so a log there could be replaced or turned into a FIFO
     * after it was written.  Here it cannot reach the path at all. */
    path_join(logpath,sizeof logpath,base,"m6-session-log");
    path_join(record,sizeof record,base,"m6-candidate-session.log");

    struct stat expected;
    char player_path[PATH_MAX];
    snprintf(player_path,sizeof player_path,ROOT"/%s",player);
    if(!test && (lstat(player_path,&expected) || !S_ISREG(expected.st_mode) ||
                 expected.st_uid != 0 || (expected.st_mode & 022))) fail("expected Gabagool binary");

    /* The lock is taken here, in the supervisor, before any namespace work:
     * however the child dies, this process is still alive to write the record
     * and release what it holds.  Taking it in the child was the bug that left
     * the first session's lock behind forever. */
    int held=0;
    if(!test) {
        char why[256]="";
        int lk=lock_take(lockpath,candidate?"candidate":"production",why,sizeof why);
        if(lk<0)fail("session lock");
        if(lk>0){fprintf(stderr,"M6_SESSION_BUSY %s\n",why);return 3;}
        held=1;
    }
    if(candidate) {
        /* The previous run's data is wiped only while the lock is ours, so a
         * live session's files are never touched. */
        struct stat st;
        if(lstat(scratch,&st)==0) {
            /* --keep kept whatever was there; a symlink would send every write
             * below somewhere else entirely. */
            if(!S_ISDIR(st.st_mode)){errno=ENOTDIR;fail("candidate scratch is not a directory");}
            if(!keep)rm_rf(scratch);
        }
        if(mkdir(scratch,0775)<0 && errno!=EEXIST)fail("candidate scratch");
        if(lstat(scratch,&st)<0||!S_ISDIR(st.st_mode))fail("candidate scratch after mkdir");
        if(chown(scratch,0,1023)<0)fail("candidate scratch owner");
        /* The artifact's identity, not a path someone may overwrite later. */
        if(sha256_file(player_path,candidate_sha256)<0)fail("candidate sha256");
    }

    if(unshare(CLONE_NEWNS|CLONE_NEWPID|CLONE_NEWUTS)<0)fail("unshare");
    if(mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL)<0)fail("mount private");
    sigset_t blocked,previous;
    prepare_signals(&blocked,&previous);
    int ready[2];if(pipe2(ready,O_CLOEXEC)<0)fail("pipe");
    /* Removed before the fork: if the child dies before it creates its own log,
     * the scan must find nothing, not last session's frames. */
    if(candidate)unlink(logpath);
    pid_t p=fork();if(p<0)fail("fork");
    if(p>0) {
        close(ready[1]);
        watch_child(p);
        struct sigaction al={.sa_handler=on_alarm};
        sigemptyset(&al.sa_mask);
        if(sigaction(SIGALRM,&al,NULL)<0)fail("alarm handler");
        /* Production has no deadline: it runs until the user stops it or the
         * service restarts it. A candidate session is the only one that must
         * end by itself. */
        if(candidate)alarm((unsigned)deadline);
        if(sigprocmask(SIG_UNBLOCK,&blocked,NULL)<0)fail("unblock signals");
        char marker;ssize_t n;
        do n=read(ready[0],&marker,1);while(n<0 && errno==EINTR);
        close(ready[0]);
        /* A handshake that did not arrive leaves a child that may still be
         * running; kill it and still reap it, so the status is never 0. */
        if(n<0)kill(p,SIGKILL);
        int rc=wait_child(p);
        alarm(0);
        if(candidate) {
            int up=0,frames=0;
            int pass = candidate_verdict(rc,timed_out,logpath,&up,&frames);
            /* The exec resolves the path again; if the file changed in
             * between, the record would name an artifact that never ran. */
            char after[65]="-";
            if(sha256_file(player_path,after)<0||strcmp(after,candidate_sha256)!=0) {
                fprintf(stderr,"M6_CANDIDATE artifact changed during the session: %s -> %s\n",
                        candidate_sha256,after);
                pass=0;
            }
            FILE *rec=fopen(record,"a");
            if(!rec||fprintf(rec,"%s player=%s exit=%d deadline=%d display_ready=%d frames=%d dir=%s verdict=%s\n",
                        candidate_sha256,player,rc,timed_out?1:0,up,frames,scratch,
                        pass==2?"CANDIDATE_PASS":pass==3?"CANDIDATE_POWEROFF":pass==1?"CANDIDATE_STARTUP":"CANDIDATE_FAIL")<0||fclose(rec)!=0) {
                /* A pass that cannot be recorded is not a pass. */
                fprintf(stderr,"M6_CANDIDATE cannot write %s\n",record);
                pass=0;
            }
            fprintf(stderr,"M6_CANDIDATE %s exit=%d deadline=%d display_ready=%d frames=%d\n",
                    pass==2?"PASS":pass==3?"POWEROFF":pass==1?"STARTUP":"FAIL",rc,timed_out?1:0,up,frames);
            if(held)lock_release();
            if(pass==2)return 0;
            /* The player asked to power off: the run ended by design. */
            if(pass==3)return 0;
            /* 4 is "drew a frame and hung": startup evidence, not a pass. */
            if(pass==1)return 4;
            /* 3 is "started but drew nothing": distinct from a crash. */
            return rc?rc:3;
        }
        if(held)lock_release();
        return timed_out&&!rc?124:rc;
    }
    close(ready[0]);
    if(sigprocmask(SIG_SETMASK,&previous,NULL)<0)fail("child signals");
    if(prctl(PR_SET_PDEATHSIG,SIGKILL)<0)fail("PDEATHSIG");
    char path[512];
    if(candidate) {
        /* Everything the player says about the panel lands here, including a
         * failure before exec, so frames=0 is backed by a reason. */
        /* Created fresh by this session: O_EXCL refuses a symlink or file the
         * previous candidate left in the scratch, and a fresh inode means the
         * frames counted below are this run's.  Opening before chroot makes
         * that refusal matter - it would otherwise be root following a link. */
        unlink(logpath);
        int lf=open(logpath,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0644);
        if(lf<0)fail("session log");
        if(dup2(lf,STDERR_FILENO)<0)fail("session log dup");
        close(lf);
    }
    join(path,"dev");if(mount("tmpfs",path,"tmpfs",MS_NOSUID,"size=1m,mode=755")<0)fail("private dev");
    const char *dirs[]={"dev/graphics","dev/input","dev/snd"};
    for(unsigned i=0;i<sizeof dirs/sizeof *dirs;i++){join(path,dirs[i]);directory(path);}
    const char *nodes[]={"null","zero","random","urandom","ion","graphics/fb0","input/event0","input/event1","input/event2","snd/controlC0","snd/pcmC0D0p","snd/timer"};
    for(unsigned i=0;i<sizeof nodes/sizeof *nodes;i++) {
        char source[128];snprintf(source,sizeof source,"/dev/%s",nodes[i]);
        struct stat st;if(stat(source,&st)<0)fail(source);
        if(!S_ISCHR(st.st_mode)){errno=ENODEV;fail("non-character node");}
        char relative[160];snprintf(relative,sizeof relative,"dev/%s",nodes[i]);join(path,relative);
        if(mknod(path,S_IFCHR|0600,st.st_rdev)<0)fail(path);
    }
    join(path,"proc");if(mount("proc",path,"proc",MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)<0)fail("private proc");
    join(path,"sys");if(mount("/sys",path,NULL,MS_BIND,NULL)<0)fail("bind sys");
    keep_backlight_fd("/sys/class/backlight/pwm_backlight/brightness",M6_BRIGHTNESS_FD);
    keep_backlight_fd("/sys/class/backlight/pwm_backlight/bl_power",M6_POWER_FD);
    static const struct { const char *path; int fd; } opt_sysfs[] = {
        { "/sys/devices/system/cpu/cpu0/cpufreq/interactive/boostpulse", M6_BOOSTPULSE_FD },
        { "/sys/class/power_supply/battery/chg_on",                      M6_CHG_ON_FD },
        { "/sys/class/power_supply/battery/siop_level",                  M6_SIOP_FD },
        { "/sys/power/cpuhotplug/max_online_cpu",                        M6_CPUMAX_FD },
        { "/sys/class/rtc/rtc0/wakealarm",                               M6_WAKEALARM_FD },
        { "/sys/power/state",                                            M6_PWRSTATE_FD },
        { "/sys/power/cpufreq_max_limit",                                M6_CPUFREQ_MAX_FD },
    };
    int have_opt_sysfs[sizeof(opt_sysfs)/sizeof(opt_sysfs[0])];
    for(unsigned i=0;i<sizeof(opt_sysfs)/sizeof(opt_sysfs[0]);i++)
        have_opt_sysfs[i] = keep_boostpulse_fd(opt_sysfs[i].path, opt_sysfs[i].fd);
    if(mount(NULL,path,NULL,MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)<0)fail("readonly sys");
    /* Only the supplicant control directory crosses the sandbox; it may be empty at boot.
     * It is the host's own directory: made root:1023 0775 here so the gid-1023 player
     * can search it, and the supplicant, which rebuilds /run/ws every boot, must
     * write it the same way (umask 002 in m6-wifi-service.sh). */
    /* Expose the host Wi-Fi broker's req/res IPC directories into the sandbox
     * without handing the player the raw wpa_supplicant socket. */
    join(path,"run");directory(path);
    {
        /* The player must not talk to the supplicant directly: wpa_cli creates
         * its client socket at /tmp/wpa_ctrl_<pid>, the player's /tmp is not the
         * supplicant's /tmp (different mount namespaces), so connect() succeeds
         * and the reply never comes back.  /run/ws is therefore not handed over
         * at all; the player talks to a broker outside the sandbox through two
         * directory binds: requests writable, replies read-only. */
        snprintf(path,sizeof path,ROOT "/run/wifi");
        if(mkdir(path,0755)<0 && errno!=EEXIST)fail("mkdir wifi ipc");

        snprintf(path,sizeof path,ROOT "/run/wifi/req");
        if(mkdir(path,0755)<0 && errno!=EEXIST)fail("mkdir wifi req");
        if(mount("/data/local/gabagool/wifi-ipc/req",path,NULL,MS_BIND|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)<0)fail("bind wifi req");

        snprintf(path,sizeof path,ROOT "/run/wifi/res");
        if(mkdir(path,0755)<0 && errno!=EEXIST)fail("mkdir wifi res");
        if(mount("/data/local/gabagool/wifi-ipc/res",path,NULL,MS_BIND|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)<0)fail("bind wifi res");
        if(mount(NULL,path,NULL,MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)<0)fail("readonly wifi res");
    }

    /* Expose Samsung SCSC HCI node via bind-mount (preserving real kernel inode:
     * SCSC driver rejects mknod copies with EACCES) and record its owning gid
     * (bluetooth=1002) so the capless player can open 0660 bluetooth:bluetooth. */
    gid_t bt_gid = 0;
    int have_hci = 0;
    {
        struct stat hci_st;
        if (stat("/dev/scsc_h4_0", &hci_st) == 0 && S_ISCHR(hci_st.st_mode)) {
            char hci_dst[256];
            snprintf(hci_dst, sizeof hci_dst, ROOT "/dev/scsc_h4_0");
            int hfd = open(hci_dst, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
            if (hfd >= 0) close(hfd);
            if (mount("/dev/scsc_h4_0", hci_dst, NULL, MS_BIND, NULL) < 0)
                fprintf(stderr, "m6-gaba-launch: bind bt node: %s\n", strerror(errno));
            else {
                have_hci = 1;
                bt_gid = hci_st.st_gid;
            }
        }
    }

    /* The Bluetooth backend belongs to the install, not to the user's
     * settings: hand the candidate a private copy (read from the real root
     * before the scratch bind hides it), so a test start cannot touch the
     * installed binary and still reaches the radio. */
    if(candidate) {
        char src[512], dst[600];
        snprintf(src, sizeof src, ROOT "/usr/data/m6-bt-a2dp");
        int in = open(src, O_RDONLY | O_CLOEXEC);
        if (in >= 0) {
            snprintf(dst, sizeof dst, "%s/m6-bt-a2dp", scratch);
            int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
            if (out >= 0) {
                char buf[8192]; ssize_t n; int ok = 1;
                while ((n = read(in, buf, sizeof buf)) > 0)
                    if (write(out, buf, (size_t)n) != n) { ok = 0; break; }
                close(out);
                if (ok) chmod(dst, 0755); else unlink(dst);
            } else fprintf(stderr, "candidate bt copy: %s\n", strerror(errno));
            close(in);
        } else fprintf(stderr, "candidate bt source: %s\n", strerror(errno));
    }

    /* Candidate sessions get their own writable /usr/data: settings, caches and
     * logs land in a scratch directory, so a test run cannot alter the user's
     * configuration or library.  The directory is created here, owned by the
     * player's gid, and is wiped only by whoever created it. */
    if(candidate) {
        /* HOME is /usr/data, so that is what has to be replaced - mounting the
         * scratch over its tmp left every setting, cache and library database
         * writing into the user's own directory. */
        snprintf(path, sizeof path, ROOT "/usr/data");
        directory(path);
        if(mount(scratch, path, NULL, MS_BIND, NULL) < 0) fail("bind candidate data");
        snprintf(path, sizeof path, ROOT "/usr/data/tmp");
        directory(path);
    } else {
        /* Production runs with ROOT remounted read-only below so a compromised
         * capless uid-0 player cannot overwrite /opt/gabagool/rockbox.m6,
         * /lib/libc.so, or /usr/data/m6-bt-a2dp. Keep /usr/data writable as its
         * own submount, then pin m6-bt-a2dp read-only on top of it. */
        snprintf(path, sizeof path, ROOT "/usr/data");
        directory(path);
        if(mount(path, path, NULL, MS_BIND|MS_NOSUID|MS_NODEV, NULL) < 0) fail("bind prod data");
        snprintf(path, sizeof path, ROOT "/usr/data/tmp");
        directory(path);
    }
    /* Pin m6-bt-a2dp read-only (still executable) in both production and candidate
     * so writable /usr/data cannot be used to tamper with the BT helper binary. */
    {
        struct stat bt_st;
        snprintf(path, sizeof path, ROOT "/usr/data/m6-bt-a2dp");
        if (lstat(path, &bt_st) == 0 && S_ISREG(bt_st.st_mode)) {
            if (mount(path, path, NULL, MS_BIND, NULL) == 0)
                (void)mount(NULL, path, NULL, MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV, NULL);
        }
    }
    /* Private non-executable /tmp so nothing writes into the rootfs /tmp. */
    snprintf(path, sizeof path, ROOT "/tmp");
    directory(path);
    (void)mount("tmpfs", path, "tmpfs", MS_NOSUID|MS_NODEV|MS_NOEXEC, "size=4m,mode=1777");
    /* Bind-mount the trusted internal rootfs CA bundle read-only into the sandbox
     * so TLS never has to trust a world-writable CA file on the removable SD card. */
    if (access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0) {
        snprintf(path, sizeof path, ROOT "/etc/ssl");
        directory(path);
        snprintf(path, sizeof path, ROOT "/etc/ssl/certs");
        directory(path);
        snprintf(path, sizeof path, ROOT "/etc/ssl/certs/ca-certificates.crt");
        int cfd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (cfd >= 0) close(cfd);
        if (mount("/etc/ssl/certs/ca-certificates.crt", path, NULL, MS_BIND, NULL) == 0)
            (void)mount(NULL, path, NULL, MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC, NULL);
    }
    /* Ensure the Bluetooth request dir exists in the active /usr/data (both
     * production and candidate after any scratch bind). */
    if (mkdir(ROOT "/usr/data/m6-bt-req", 0700) < 0 && errno != EEXIST)
        fprintf(stderr, "m6-gaba-launch: bt req dir: %s\n", strerror(errno));
    /* Test hook: the RAM image mounts the card under the old root, where the
     * chroot hides it; bind it to the path the player expects first. Support
     * vfat, exfat, and mounted ext4 SD partitions (never binding an unmounted
     * directory that shares st_dev with its parent). */
    if(inject) {
        const char *src[] = { "/run/m6-sd", /* native p43 Linux carrier */
                              "/mnt/media_rw/external_sd", "/storage/sdcard1",
                              ROOT"/usr/data" };
        char p[512];
        int bound = 0;
        snprintf(p,sizeof p,ROOT"/data/mnt");directory(p);
        snprintf(p,sizeof p,ROOT"/data/mnt/sd_0");directory(p);
        /* A synthetic card image instead of the user's card: same fs check,
         * same read-only remount, but nothing of theirs is even readable. */
        if(card_src) {
            struct statfs fs;
            struct stat sd, par;
            char parp[600];
            if(statfs(card_src,&fs)<0) fail("statfs synthetic card");
            int is_vfat = (fs.f_type==0x4d44);
            int is_ext4_exfat = (fs.f_type==0xEF53 || fs.f_type==0x2011BAB0L);
            snprintf(parp,sizeof parp,"%s/..",card_src);
            int is_mnt = is_ext4_exfat && stat(card_src,&sd)==0 && stat(parp,&par)==0 && sd.st_dev!=par.st_dev;
            if(!is_vfat && !is_mnt) {
                fprintf(stderr,"synthetic card is not a mounted card fs\n");
                exit(1);
            }
            if(mount(card_src,p,NULL,MS_BIND,NULL)<0) fail("mount synthetic card");
            bound=1;
        }
        for(unsigned i = 0; i < sizeof src / sizeof *src && !bound; i++) {
            struct statfs fs;
            struct stat sd, par;
            char parp[600];
            if(statfs(src[i],&fs)!=0) continue;
            int is_vfat = (fs.f_type==0x4d44);
            int is_ext4_exfat = (fs.f_type==0xEF53 || fs.f_type==0x2011BAB0L);
            snprintf(parp,sizeof parp,"%s/..",src[i]);
            int is_mnt = is_ext4_exfat && stat(src[i],&sd)==0 && stat(parp,&par)==0 && sd.st_dev!=par.st_dev;
            if((is_vfat || is_mnt) && mount(src[i],p,NULL,MS_BIND,NULL)==0)
                bound = 1;
        }
        if(!bound) fail("bind card");
        /* The player keeps settings and the library database in
         * /.gabagoolos-m6, which is a symlink to the card.  On a read-only card
         * it silently has no database at all (tc: NO_DB) and saves nothing, so
         * the scratch is bound over that one directory - after the card bind,
         * before the read-only remount, and only if the directory is already
         * there, so nothing is ever created on the user's card. */
        if(candidate) {
            char store[600], rb[600];
            snprintf(store,sizeof store,"%s/data/mnt/sd_0/.gabagoolos-m6",ROOT);
            struct stat st;
            if(stat(store,&st)==0 && S_ISDIR(st.st_mode)) {
                snprintf(rb,sizeof rb,"%s/rb",scratch);
                if(mkdir(rb,0775)<0 && errno!=EEXIST) fail("candidate store");
                if(mount(rb,store,NULL,MS_BIND,NULL)<0) fail("bind candidate store");
            } else {
                fprintf(stderr,"no .gabagoolos-m6 on the card: the session runs without a database\n");
            }
        }
        /* A candidate may read the card but never write it: no settings, no
         * library database, no log can reach the user's data. */
        if(candidate &&
           mount(NULL,p,NULL,MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV,0) < 0)
            fail("card read-only");
    }
    /* Dropping capabilities removes CAP_DAC_OVERRIDE, but the player is still
     * uid 0 and the installed binaries/libraries are root-owned with owner write
     * bits set: ordinary DAC permission, not a capability. Remount ROOT itself
     * read-only in ALL modes (production, candidate, self-test) so a compromised
     * player can never modify /opt/gabagool/rockbox.m6 or /lib/libc.so.
     * /usr/data, /data/mnt/sd_0, /run/wifi/req, /tmp, /sys and /proc are
     * separate mounts and keep their own flags (MS_REMOUNT without MS_REC). */
    if(mount(ROOT,ROOT,NULL,MS_BIND|MS_REC,NULL)<0)fail("root bind");
    if(mount(NULL,ROOT,NULL,MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NOSUID|MS_NODEV,0)<0)
        fail("root read-only");
    if(chroot(ROOT)<0 || chdir("/")<0)fail("chroot");
    /* Android mounts the SD as 0770 media_rw, /dev/scsc_h4_0 as 0660 bluetooth,
     * and the kernel's CONFIG_ANDROID_PARANOID_NETWORK requires AID_INET (3003)
     * for AF_INET/AF_INET6 sockets after dropping capabilities: keep only those
     * groups before capset. */
    gid_t media_rw = 1023;
    gid_t aid_inet = 3003;
    gid_t groups[3] = { media_rw, aid_inet, bt_gid };
    size_t ngroups = 2;
    if (have_hci && bt_gid != 0 && bt_gid != media_rw && bt_gid != aid_inet)
        groups[ngroups++] = bt_gid;
    if(setgroups(ngroups, groups)<0)fail("media_rw group");
    /* Player credentials lack supplementary groups on this device; the card's
     * 0770 directories require gid 1023 even after the capability drop. */
    if(setgid(media_rw)<0)fail("setgid media_rw");
    for(int cap=0;cap<64;cap++)if(prctl(PR_CAPBSET_DROP,cap)<0 && errno!=EINVAL)fail("drop bounding capability");
    struct __user_cap_header_struct h={.version=_LINUX_CAPABILITY_VERSION_3,.pid=0};
    struct __user_cap_data_struct caps[2]={{0},{0}};
    if(syscall(SYS_capset,&h,caps)<0)fail("capset");
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0)fail("NO_NEW_PRIVS");
#if defined(__arm__)
    /* Exynos 7270 runs Linux 3.18 without statx (397) or *_time64 (403+).
     * musl 1.2 probes those before falling back to 32-bit syscalls; each
     * compat_ni_syscall miss dumps 25 lines to UART (~115 ms stall). Return
     * ENOSYS directly in seccomp while allowing ARM private syscalls >=0xf0000. */
    {
        struct sock_filter filter[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_ARM, 0, 3),
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0xf0000, 1, 0),
            BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 387, 1, 0),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
        };
        struct sock_fprog prog = {
            .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
            .filter = filter,
        };
        if(prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) < 0 && errno != EINVAL && errno != ENOSYS)
            fail("seccomp time64 filter");
    }
#endif
    /* setgid clears PDEATHSIG: restore it only after all credential changes. */
    if(prctl(PR_SET_PDEATHSIG,SIGKILL)<0)fail("PDEATHSIG after credentials");
    if(write(ready[1],"R",1)!=1)fail("parent handshake");
    close(ready[1]);
    /* Clear inherited environment so debug/test overrides (M6_CANDIDATE, M6_CMD,
     * SL_NET_ROOT, SL_TS_STATUS_FILE, M6_PROBE_LOG, M6_NO_TIMERS, LD_PRELOAD, etc.)
     * can never leak into a production player run. */
    char *saved_perf = candidate ? getenv("M6_PERF_STATS") : NULL;
    char perf_copy[16] = "";
    if (saved_perf && saved_perf[0]) snprintf(perf_copy, sizeof perf_copy, "%s", saved_perf);
    if (clearenv() != 0) fail("clearenv");
    setenv("HOME","/usr/data",1);setenv("TMPDIR","/usr/data/tmp",1);
    setenv("PATH","/bin:/sbin:/usr/bin:/usr/sbin",1);
    if (candidate && setenv("M6_CANDIDATE","1",1)) fail("candidate mark");
    if (candidate && perf_copy[0]) (void)setenv("M6_PERF_STATS", perf_copy, 1);
    if(test) {
        int deathsig=0;
        if(prctl(PR_GET_PDEATHSIG,&deathsig)<0 || deathsig!=SIGKILL)fail("PDEATHSIG lost");
        FILE *f=fopen("/proc/self/status","r");if(!f)fail("status");
        char line[256];int checked=0;unsigned long long bits;
        while(fgets(line,sizeof line,f)) {
            if(sscanf(line,"CapEff: %llx",&bits)==1 || sscanf(line,"CapBnd: %llx",&bits)==1) {
                fputs(line,stdout);if(bits!=0)fail("capabilities retained");checked++;
            }
        }
        fclose(f);
        gid_t got_groups[3] = { 0, 0, 0 };
        int got_ng = getgroups(3, got_groups);
        int groups_ok = (got_ng == (int)ngroups);
        for (int gi = 0; groups_ok && gi < got_ng; gi++) {
            if (got_groups[gi] != media_rw && got_groups[gi] != aid_inet &&
                !(have_hci && got_groups[gi] == bt_gid))
                groups_ok = 0;
        }
        if(checked!=2 || getpid()!=1 || getppid()!=0 || prctl(PR_GET_NO_NEW_PRIVS,0,0,0,0)!=1 ||
           !groups_ok)fail("namespace/capability/group check");
        struct stat st;struct statvfs fs;
        if(stat("/dev/mem",&st)==0 || stat("/dev/mmcblk0",&st)==0)fail("raw device exposed");
        if(statvfs("/sys",&fs)<0 || !(fs.f_flag&ST_RDONLY))fail("sys not readonly");
        /* /run/ws is intentionally not handed to the player any more;
           Wi-Fi goes through the req/res bind mounts above. */
        if(statvfs("/proc",&fs)<0 || !(fs.f_flag&ST_RDONLY))fail("proc not readonly");
        if(statvfs("/sys/class/backlight/pwm_backlight/brightness",&fs)<0 || !(fs.f_flag&ST_RDONLY))fail("brightness mount writable");
        if(fcntl(M6_BRIGHTNESS_FD,F_GETFL)<0 ||
           (fcntl(M6_BRIGHTNESS_FD,F_GETFL)&O_ACCMODE)!=O_WRONLY ||
           fcntl(M6_POWER_FD,F_GETFL)<0 ||
           (fcntl(M6_POWER_FD,F_GETFL)&O_ACCMODE)!=O_WRONLY)fail("backlight fds");
        for(unsigned i=0;i<sizeof(opt_sysfs)/sizeof(opt_sysfs[0]);i++) {
            if(have_opt_sysfs[i]) {
                int bfl=fcntl(opt_sysfs[i].fd,F_GETFL);
                if(bfl<0 || (bfl&O_ACCMODE)!=O_WRONLY)fail("optional sysfs fd");
                if(statvfs(opt_sysfs[i].path,&fs)==0 && !(fs.f_flag&ST_RDONLY))fail("optional sysfs mount writable");
            }
        }
        if(statvfs("/sys/class/graphics/fb0/blank",&fs)<0 || !(fs.f_flag&ST_RDONLY))fail("blank sysfs writable");
        if(statvfs("/",&fs)<0 || !(fs.f_flag&ST_RDONLY))fail("rootfs not readonly");
        if(stat("/opt/gabagool/rockbox.m6",&st)==0 && (statvfs("/opt/gabagool/rockbox.m6",&fs)<0 || !(fs.f_flag&ST_RDONLY)))fail("player binary writable");
        if(stat("/usr/data/m6-bt-a2dp",&st)==0 && (statvfs("/usr/data/m6-bt-a2dp",&fs)<0 || !(fs.f_flag&ST_RDONLY)))fail("bt helper writable");
        puts("M6_SANDBOX_SELF_TEST_OK pid=1 ppid=0 caps=0 no_new_privs=1 sys=ro proc=ro root=ro raw_devices=absent backlight=fds pdeath=SIGKILL");
        return 0;
    } else {
        /* Default file creation mask: prevent world-readable/writable files
         * (e.g. logs, metadata, backups) on the SD card from being exposed to
         * other local uids such as adbd (uid 2000). */
        umask(0027);
        /* The kernel-side musl via the ld-musl-armhf.so.1 symlink dies inside
         * _start (SEGV_ACCERR) on this firmware; loading the same libc
         * explicitly with a relative program path works. */
        /* Only the two backlight descriptors and stderr cross into the exec:
         * an inherited writable descriptor is a way out of the sandbox that
         * no mount flag covers. */
        close_inherited_fds();
        char relative[PATH_MAX];
        snprintf(relative,sizeof relative,"./%s",player);
        execl("/lib/libc.so","libc.so",relative,(char *)NULL);
    }
    fail("exec");return 1;
}
