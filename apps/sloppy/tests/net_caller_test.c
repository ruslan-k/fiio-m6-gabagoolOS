/* DLNA's little server and callers that do not wait for the answer. run-net-caller-test.sh */
#include "net_real.h"

static volatile int signals;
static void on_signal(int s) { (void)s; signals++; }
static int call(const struct sockaddr_in *a, const char *say)
{
    int c = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(c, (const struct sockaddr *)a, sizeof *a) || send(c, say, strlen(say), 0) < 0) { perror("call"); exit(2); }
    return c;
}
int main(void)
{
    static const char *const say[] = {
        "GET /none HTTP/1.1\r\nHost: 192.168.1.5\r\n\r\n",
        "SUBSCRIBE /none HTTP/1.1\r\nHost: 192.168.1.5\r\n\r\n",
        "POST /none HTTP/1.1\r\nHost: 192.168.1.5\r\nContent-Length: 0\r\n\r\n",
        "GET /none HTTP/1.1\r\nHost: 192.168.1.5\r\nOrigin: http://example.org\r\n\r\n" };
    struct sockaddr_in a = { .sin_family = AF_INET };
    socklen_t al = sizeof a;
    int l = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 4) || getsockname(l, (struct sockaddr *)&a, &al)) { perror("listen"); return 2; }
    signal(SIGPIPE, on_signal);
    dl_run = true;
    for (int i = 0; i < 80; i++)
    {
        int c = call(&a, say[i % 4]), s = accept(l, NULL, NULL);
        struct linger now = { 1, 0 };
        if (i & 4) setsockopt(c, SOL_SOCKET, SO_LINGER, &now, sizeof now);
        if (i & 8) shutdown(s, SHUT_WR);   /* the end already known here */
        close(c);
        usleep(2000);
        http_client(s, &a);
        close(s);
    }
    CHECK(!signals, "80 callers that left at once: %d signals", (int)signals);
    int c = call(&a, say[0]), s = accept(l, NULL, NULL);
    http_client(s, &a);
    close(s);
    char b[1024];
    size_t n = 0;
    for (ssize_t r; n < sizeof b - 1 && (r = recv(c, b + n, sizeof b - 1 - n, 0)) > 0; ) n += (size_t)r;
    b[n] = '\0';
    CHECK(!strncmp(b, "HTTP/1.1 404 ", 13) && strstr(b, "\r\n\r\n"), "one that stays has its answer");
    printf("%d checks, %d bad\n", runs, bad);
    return bad != 0;
}
