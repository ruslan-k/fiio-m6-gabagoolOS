/* the app engine on its own: what a good app gets, and that a bad one gets nothing more */
#include "../sloppy_script.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char dir[400], keep[440], path[440], why[200];
static int asks, songs = 3;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void put(const char *src, size_t n) { FILE *f = fopen(path, "wb"); assert(f && fwrite(src, 1, n, f) == n); fclose(f); }
static void page(void)                   /* the page's side of a question */
{
    struct sl_script_ask q;
    if (!sl_script_asked(&q)) return;
    asks++;
    q.ok = true;
    if (q.what == SL_ASK_NOW) { snprintf(q.title, sizeof q.title, "Song"); snprintf(q.artist, sizeof q.artist, "Artist"); q.playing = true; q.elapsed = 12; q.length = 200; q.volume = 40; }
    if (q.what == SL_ASK_SONGS) q.number = songs;
    if (q.what == SL_ASK_SONG && !(q.ok = q.arg >= 1 && q.arg <= songs)) return sl_script_answer(&q);
    if (q.what == SL_ASK_SONG) snprintf(q.title, sizeof q.title, "Song %d", q.arg);
    sl_script_answer(&q);
}
static int wait_end(double most)
{
    double t = now();
    while (sl_script_state(why, sizeof why) == SL_SCRIPT_RUNNING) { assert(now() - t < most); page(); usleep(500); }
    int s = sl_script_state(why, sizeof why);
    assert(sl_script_collect() && sl_script_state(NULL, 0) == SL_SCRIPT_OFF);
    return s;
}
static void start(const char *src, unsigned may) { put(src, strlen(src)); assert(sl_script_start(path, keep, may, 480, 720)); }
/* runs to its close(), which only a script whose every assert held reaches */
static void good(const char *name, const char *src, unsigned may)
{
    start(src, may);
    int s = wait_end(20);
    if (s != SL_SCRIPT_DONE) { printf("FAIL %s: %s\n", name, why); exit(1); }
}
static void bad(const char *name, const char *src, const char *says, double most)
{
    double t = now();
    start(src, 0);
    int s = wait_end(most);
    if (s != SL_SCRIPT_FAILED || !strstr(why, says)) { printf("FAIL %s: state %d, \"%s\", wanted \"%s\"\n", name, s, why, says); exit(1); }
    printf("  %-28s %5.2f s  %s\n", name, now() - t, why);
}
/* a script that never ends is told to: how soon it does */
static void stopped(const char *name, const char *src, double most)
{
    start(src, 0);
    usleep(150000);
    if (sl_script_state(why, sizeof why) != SL_SCRIPT_RUNNING) { printf("FAIL %s ended: %s\n", name, why); exit(1); }
    double t = now();
    sl_script_stop();
    int s = wait_end(most);
    assert(s == SL_SCRIPT_DONE);
    printf("  %-28s stopped in %.3f s\n", name, now() - t);
}
int main(int argc, char **argv)
{
    bool quick = argc > 2;
    snprintf(dir, sizeof dir, "%s", argv[1]);
    snprintf(keep, sizeof keep, "%s/keep", dir);
    snprintf(path, sizeof path, "%s/main.lua", dir);

    good("the world", "assert(math.floor(2.7) == 2 and 7 % 3 == 1 and -7 % 3 == 2 and 2^10 == 1024 and 1/4 == 0.25)\n"
         "for _, n in ipairs{'io','os','debug','package','require','module','load','loadstring','loadfile','dofile','getfenv','setfenv','print','collectgarbage','newproxy','gcinfo','stripdebug'} do assert(_G[n] == nil, n) end\n"
         "assert(string.dump == nil) assert(('x'):rep(3) == 'xxx') local f = string.format('%5.1f|%s|%d', 2.25, 'a', 7) assert(f == '  2.2|a|7', f)\n"
         "local w, h = screen.size() assert(w == 480 and h == 720)\n"
         "local r = math.random(5) assert(r >= 1 and r <= 5)\n"
         "local c = coroutine.wrap(function() coroutine.yield(1) return 2 end) assert(c() == 1 and c() == 2)\n"
         "assert(('key = value'):match('^(%w+)%s*=%s*(%w+)$') == 'key') local t = {3,1,2} table.sort(t) assert(t[1] == 1 and t[3] == 3)\n"
         "assert(not pcall(screen.rect, 0, 0, 1, 1, 0)) close()", 0);
    /* everything there is to reach from the start, by name: something new here is a decision, not an accident */
    good("nothing more", "local seen, t = {}, {} local function walk(x, at) if type(x) == 'function' or type(x) == 'userdata' then t[#t + 1] = at elseif type(x) == 'table' and not seen[x] then seen[x] = true for k, v in pairs(x) do walk(v, at .. '.' .. tostring(k)) end walk(getmetatable(x), at .. '!') end end\n"
         "walk(_G, '') walk(getmetatable(''), 's!') table.sort(t) local s = table.concat(t, ' ') files.write('all.txt', s) assert(getmetatable(_G) == nil and getmetatable(string) == nil) close()", 0);
    {
        static const char all[] = ".assert .clock .close .coroutine.create .coroutine.resume .coroutine.running .coroutine.status .coroutine.wrap .coroutine.yield .error .every "
            ".files.list .files.read .files.remove .files.write .getmetatable .ipairs .library.song .library.songs .math.abs .math.atan2 .math.ceil .math.cos .math.floor .math.max .math.min "
            ".math.random .math.sin .math.sqrt .ms .music.next .music.now .music.pause .music.play .music.prev .music.volume .next .notify .pairs .pcall .rawequal .rawget .rawset .redraw "
            ".screen.circle .screen.clear .screen.frame .screen.line .screen.rect .screen.size .screen.text .select .setmetatable .string.byte .string.char .string.find .string.format "
            ".string.gmatch .string.gsub .string.len .string.lower .string.match .string.rep .string.reverse .string.sub .string.upper "
            ".table.concat .table.foreach .table.foreachi .table.getn .table.insert .table.maxn .table.remove .table.setn .table.sort .tonumber .tostring .type .unpack .xpcall";
        char f[500], b[4096];
        snprintf(f, sizeof f, "%s/all.txt", keep);
        FILE *g = fopen(f, "rb"); assert(g);
        b[fread(b, 1, sizeof b - 1, g)] = '\0'; fclose(g); remove(f);
        /* the string library is met twice when the words' own table is walked: seen the once */
        if (strcmp(b, all)) { printf("FAIL: what an app can reach is\n%s\n", b); exit(1); }
    }
    good("numbers past the end", "local t = {} for _, n in ipairs{1e300, -1e300, 2147483648, -2147483649, 0.5} do t[n] = n assert(t[n] == n) end t[1e300] = nil assert(next(t))\n"
         "assert(('abc'):sub(-1e300, 1e300) == 'abc' and ('abc'):sub(1e300) == '' and not pcall(function() t[tonumber('nan')] = 1 end)) assert(not pcall(unpack, {}, 1, 1e300) and not pcall(unpack, {}, -1e300, 1e300)) close()", 0);
    good("files", "assert(#files.list() == 0 and files.read('a.txt') == nil) assert(files.write('a.txt', 'one\\0two')) assert(files.read('a.txt') == 'one\\0two')\n"
         "assert(files.write('b', '')) assert(files.read('b') == '') assert(#files.list() == 2)\n"
         "for _, n in ipairs{'../x', 'a/b', '.new', '', 'A', 'x\\0y', '..', 'a.', (' '):rep(3), ('a'):rep(41), 'c:x'} do assert(not pcall(files.write, n, 'x'), n) assert(not pcall(files.read, n)) assert(not pcall(files.remove, n)) end\n"
         "assert(files.remove('b') and not files.remove('b')) assert(not pcall(files.write, 'big', ('x'):rep(512 * 1024 + 1)))\n"
         "local s = ('x'):rep(512 * 1024) for i = 1, 15 do assert(files.write('f' .. i, s)) end assert(not pcall(files.write, 'f16', s)) assert(files.write('f15', s))\n"
         "for i = 1, 15 do files.remove('f' .. i) end for i = 1, 63 do assert(files.write('n' .. i, 'x')) end assert(not pcall(files.write, 'n64', 'x')) assert(files.write('n1', 'y')) close()", 0);
    good("no permission", "for _, f in ipairs{music.now, music.play, music.next, library.songs, function() library.song(1) end, function() notify('x') end, function() music.volume(5) end} do local ok, e = pcall(f) assert(not ok and e:find('ask for')) end close()", 0);
    assert(!asks);
    good("permission", "local m = music.now() assert(m.title == 'Song' and m.playing and m.elapsed == 12 and m.length == 200 and m.volume == 40) assert(music.next() and music.volume(1e300) and notify('hi'))\n"
         "assert(library.songs() == 3 and library.song(2).title == 'Song 2' and library.song(9) == nil) close()", 15);
    assert(asks == 7);

    /* a picture, touches in order, a tick */
    start("local n, at, z = 0, '', tonumber('nan') function draw() screen.clear(0x102030) screen.rect(1, 2, 30, 40, 0xff0000, 8) screen.text(5, 6, 'h\\195\\169 \\255' .. at, 0xffffff, 'large', 'centre') screen.circle(1e9, z, 5, -4) end\n"
          "function touch(p, x, y) at = at .. p .. x .. ',' .. y .. ' ' redraw() end function key(k) at = at .. k redraw() end every(1) function tick() n = n + 1 if n == 3 then at = at .. 'T' redraw() end end", 0);
    const struct sl_script_view *v = NULL, *g;
    double t = now();
    while (!v) { v = sl_script_look(); if (sl_script_state(why, sizeof why) != SL_SCRIPT_RUNNING || now() - t > 5) { printf("FAIL the picture: %s\n", why); return 1; } usleep(500); }
    assert(v->n == 3 && v->back == 0x102030 && v->cmd[0].op == SL_DRAW_RECT && v->cmd[0].w == 30 && v->cmd[0].r == 8 && v->cmd[1].size == 2 && v->cmd[1].align == 1);
    assert(!strcmp(v->text + v->cmd[1].text, "h\xc3\xa9 ?") && v->cmd[2].x == 4000 && v->cmd[2].y == -4000 && v->cmd[2].color == 0);
    sl_script_touch(SL_TOUCH_DOWN, 3, 4); sl_script_touch(SL_TOUCH_UP, 5, 6); sl_script_key("play");
    assert(sl_script_keys());
    for (t = now(); now() - t < 5;) { if ((g = sl_script_look())) v = g; if (strchr(v->text + v->cmd[1].text, 'T') && strstr(v->text + v->cmd[1].text, "play")) break; usleep(500); }
    assert(strstr(v->text + v->cmd[1].text, "down3,4 up5,6 ") && strstr(v->text + v->cmd[1].text, "play"));
    sl_script_stop(); assert(wait_end(2) == SL_SCRIPT_DONE);
    /* no ticks while nobody looks: the screen dark, another page over it */
    start("local n = 0 every(33) function tick() n = n + 1 files.write('n1', tostring(n)) end", 0);
    { char f[500], a[16] = "", b[16] = ""; FILE *g; snprintf(f, sizeof f, "%s/n1", keep);
      for (int i = 0; i < 300; i++) { sl_script_look(); usleep(5000); }
      assert(!sl_script_keys()); g = fopen(f, "rb"); assert(g && fgets(a, sizeof a, g)); fclose(g); assert(atoi(a) > 10);
      usleep(1500000); g = fopen(f, "rb"); assert(g && fgets(a, sizeof a, g)); fclose(g); usleep(400000);
      g = fopen(f, "rb"); assert(g && fgets(b, sizeof b, g)); fclose(g); assert(!strcmp(a, b));
      for (int i = 0; i < 100; i++) { sl_script_look(); usleep(5000); }
      g = fopen(f, "rb"); assert(g && fgets(b, sizeof b, g)); fclose(g); assert(atoi(b) > atoi(a) + 3); remove(f); }
    sl_script_stop(); assert(wait_end(2) == SL_SCRIPT_DONE);

    puts("ends badly, and only itself:");
    bad("a mistake", "local x = nil\nx.y = 1", "main.lua: 2", 2);
    good("10 names and more", "local function f(p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, ...) end local function g(n) f() f(1, 2, 3) if n > 0 then g(n - 1) end end for i = 1, 200 do coroutine.wrap(function() g(i % 90) end)() end close()", 0);
    good("20 names and more", "local function f(p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14, p15, p16, p17, p18, p19, p20, ...) end local function g(n) f() f(1, 2, 3) if n > 0 then g(n - 1) end end for i = 1, 200 do coroutine.wrap(function() g(i % 90) end)() end close()", 0);
    good("80 names and more", "local function f(p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14, p15, p16, p17, p18, p19, p20, p21, p22, p23, p24, p25, p26, p27, p28, p29, p30, p31, p32, p33, p34, p35, p36, p37, p38, p39, p40, p41, p42, p43, p44, p45, p46, p47, p48, p49, p50, p51, p52, p53, p54, p55, p56, p57, p58, p59, p60, p61, p62, p63, p64, p65, p66, p67, p68, p69, p70, p71, p72, p73, p74, p75, p76, p77, p78, p79, p80, ...) end local function g(n) f() f(1, 2, 3) if n > 0 then g(n - 1) end end for i = 1, 200 do coroutine.wrap(function() g(i % 90) end)() end close()", 0);
    good("divided by nothing", "local z, big = 0, 1 / 0 assert(1 / z == big and -1 / z == -big and z / z ~= z / z and 5 % z ~= 5 % z and big > 1e300) close()", 0);
    bad("memory, in a coroutine being started", "local args, t = {}, {} for i = 1, 3500 do args[i] = i end while true do pcall(function() t[#t + 1] = ('x'):rep(1500) .. #t end) local co pcall(function() co = coroutine.create(function() end) end) if co then pcall(function() coroutine.resume(co, unpack(args)) end) end end", "", 14);
    bad("not Lua", "this is not lua", "main.lua:", 2);
    put("\033Lua\x51\0\1\4\4\4\10\0", 13); assert(sl_script_start(path, keep, 0, 480, 720) && wait_end(2) == SL_SCRIPT_FAILED && strstr(why, "not a script"));
    bad("empty", "", "can't be read", 2);
    bad("memory, a table", "local t = {} while true do t[#t + 1] = {} end", "memory", 9);
    bad("memory, a string", "local s = 'x' while true do s = s .. s end", "memory", 9);
    bad("memory, caught for ever", "local t = {} while true do pcall(function() while true do t[#t + 1] = ('x'):rep(1000) .. #t end end) end", "", 14);
    bad("deep calls", "local function f() return 1 + f() end f()", "overflow", 9);
    bad("deep calls through gsub", "local function f() return (('x'):gsub('x', f)) end f()", "", 9);
    good("deep coroutines", "local n = 0 local function f() n = n + 1 local ok, e = coroutine.resume(coroutine.create(f)) end f() assert(n > 20) local c = {} for i = 1, 900 do c[i] = coroutine.create(function() if c[i + 1] then coroutine.resume(c[i + 1]) end end) end coroutine.resume(c[1]) close()", 0);
    good("deep handlers", "local t = setmetatable({}, {__index = function(t, k) return t[k + 1] end}) pcall(function() return t[1] end) local m = {} m.__lt = function(a, b) return a < b end pcall(function() return setmetatable({}, m) < setmetatable({}, m) end) close()", 0);
    bad("deep source", "local x = ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((1))", "main.lua", 2);
    bad("a pattern too deep", "('x'):rep(100000):find(('x?'):rep(100000))", "too long", 2);
    bad("a pattern, deep", "('x'):rep(100000):find(('x-'):rep(400) .. 'y')", "", 14);
    bad("sort with no order", "local t = {} for i = 1, 3000 do t[i] = i % 7 end table.sort(t, function() return true end)", "order", 9);
    bad("an error that is no string", "error({})", "error", 2);
    bad("shapes without end", "function draw() while true do screen.rect(0, 0, 1, 1, 0) end end", "shapes", 2);
    bad("paint without end", "function draw() for i = 1, 20 do screen.rect(0, 0, 480, 720, i) end end", "paint", 2);
    bad("words without end", "function draw() while true do screen.text(0, 0, ('x'):rep(9000), 0) end end", "letters", 2);
    bad("a message with nonsense", "error('\\255\\1' .. ('y'):rep(5000), 0)", "??yyy", 2);
    bad("error in the handler", "xpcall(function() error('a') end, function() error('b') end) error('after')", "after", 2);
    puts("told to stop:");
    stopped("a loop", "while true do end", .5);
    stopped("a loop that catches", "while true do pcall(function() while true do end end) end", .5);
    stopped("caught many times over", "local function f(n) while true do pcall(f, n + 1) end end f(1)", 1);
    stopped("caught in its handler", "while true do xpcall(function() while true do end end, function() while true do end end) end", .5);
    stopped("coroutines", "while true do coroutine.wrap(function() pcall(function() while true do end end) end)() end", .5);
    stopped("a pattern that explodes", "('a'):rep(300):find(('a-'):rep(20) .. 'b')", .5);
    stopped("a pattern, caught", "while true do pcall(string.find, ('a'):rep(300), ('a-'):rep(20) .. 'b') end", .5);
    stopped("a long plain search", "local a, b = ('a'):rep(300000), ('a'):rep(150000) .. 'b' while true do a:find(b, 1, true) end", 2);
    stopped("sets inside patterns", "while true do pcall(string.find, ('a'):rep(400000), '[' .. ('b'):rep(400000) .. 'a]*c') end", .5);
    stopped("brackets that never close", "local s = ('x'):rep(300000) while true do pcall(string.find, s, '%bxy') end", .5);
    stopped("sorting long words", "local a = ('x'):rep(100000) local b, t = a .. 'b', {} a = a .. 'a' for i = 1, 40000 do t[i] = i % 2 == 0 and a or b end while true do pcall(table.sort, t) end", .5);
    stopped("an insert from far away", "table.insert({}, -2147483648, 1)", .5);
    stopped("the same, caught", "while true do pcall(table.insert, {}, -2147483648, 1) end", .5);
    stopped("a table that says it is long: remove", "local t = {} t[1] = 1 t[2] = 1 t[4] = 1 for i = 0, 27 do t[5 * 2 ^ i] = 1 end table.remove(t, 1)", .5);
    stopped("a table that says it is long: sort", "local t = {} t[1] = 1 t[2] = 1 t[4] = 1 for i = 0, 27 do t[5 * 2 ^ i] = 1 end table.sort(t, rawequal)", .5);
    stopped("a table that says it is long: foreachi", "local t = {} t[1] = 1 t[2] = 1 t[4] = 1 for i = 0, 27 do t[5 * 2 ^ i] = 1 end table.foreachi(t, redraw)", .5);
    stopped("a table that says it is long: concat", "local t = {} t[1] = 1 t[2] = 1 t[4] = 1 for i = 0, 27 do t[5 * 2 ^ i] = 1 end while true do pcall(table.concat, t) end", .5);
    stopped("drawing for ever", "function draw() redraw() end", .1);
    stopped("nothing, for ever", "while true do (''):rep(2147483647) end", .1);
    stopped("asleep", "function draw() end", .1);
    stopped("asking a page that is gone", "function draw() end every(33) function tick() pcall(music.now) end", .5);
    if (!quick)
    {
        puts("left alone (ten seconds each):");
        bad("a loop", "while true do end", "10 seconds", 11);
        bad("a loop that catches", "while true do pcall(function() while true do end end) end", "10 seconds", 11);
        bad("coroutines", "while true do coroutine.wrap(function() pcall(function() while true do end end) end)() end", "10 seconds", 11);
        bad("a pattern that explodes", "('a'):rep(300):find(('a-'):rep(20) .. 'b')", "10 seconds", 11);
    }
    /* nothing outside its folder, whatever they tried */
    int n = 0;
    DIR *d = opendir(dir);
    for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.') { n++; assert(!strcmp(e->d_name, "main.lua") || !strcmp(e->d_name, "keep")); }
    closedir(d);
    assert(n == 2);
    /* the source damaged at random: it ends one way or the other, every time */
    int count = quick ? atoi(argv[2]) : 2000, fine = 0;
    static const char seed[] = "local t = {} for i = 1, 20 do t[i] = ('%d:%s'):format(i, tostring(i * 1.5)) end\nlocal s = table.concat(t, ',') for a, b in s:gmatch('(%d+):([%d.]+)') do t[a] = b end\n"
        "function draw() screen.clear(0) for i = 1, #t do screen.text(i, i, t[i], 0xffffff) end close() end\nlocal c = coroutine.wrap(function(...) local n = select('#', ...) coroutine.yield(n) end) c(1, 2, 3)\n";
    srand(7);
    for (int i = 0; i < count; i++)
    {
        char b[sizeof seed];
        memcpy(b, seed, sizeof b);
        for (int k = 1 + rand() % 4; k > 0; k--) b[rand() % (sizeof b - 1)] = rand() % 3 ? seed[rand() % (sizeof seed - 1)] : (char)(rand() % 256);
        put(b, sizeof b - 1);
        assert(sl_script_start(path, keep, 0, 480, 720));
        double t0 = now();
        while (sl_script_state(NULL, 0) == SL_SCRIPT_RUNNING) { if (now() - t0 > .5) sl_script_stop(); assert(now() - t0 < 5); usleep(50); }
        fine += sl_script_state(NULL, 0) == SL_SCRIPT_DONE;
        assert(sl_script_collect());
    }
    printf("PASS: apps: the engine gives what it says, and bad scripts end by themselves or in under a second when told; %d damaged scripts: %d still ran, the rest ended with a message\n", count, fine);
    return 0;
}
