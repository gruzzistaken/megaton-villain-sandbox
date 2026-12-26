/* Only in the build for testing (sh build.sh link), never in a release. It lets a program outside the game play it:
 * Mods\test_live.txt says what's going on, a few times a second, and what's in Mods\test_do.txt gets done, one line after the other.
 *   run | free                  from the main menu
 *   wait 3 | until shop | until enemy | until over      the next line waits (at most 90 s)
 *   city paris | goto 0 300 0 | fly 100 0 0 2           (m/s and s, x y z)
 *   side 100 3 | look 0 -1 0                            fly sideways, seen from the closest enemy; look somewhere
 *   aim 1 | aim 0 | fire 0.1 | right 1                  keep looking at the closest enemy; hold a mouse button for so many seconds
 *   enemy 1 | wave 3 | points 5000 | health 50 | buy 6 | next | clear
 *   snap name                                           a picture, Mods\test_name.bmp */
#define INPUT            0xa8256c       /* +0x40: what the mouse does, buttons from +0xc on */
#define IN_FRONT         0x888eb0       /* is the game's window in front? */
static float step_seconds; static double all_seconds;
static struct {
    char lines[256][96];
    int next, count, was_held[2], aim, sideways, picked, ended;
    float wait, fly[3], flies, side, sides, hold[2], off[2], look[3], frames, since, sweep, sweeps, across[3], beside, calm;
    BYTE *item;
    float watch[3]; char until[16];
    float off_boss[3];
    float cut[2], was[3]; BYTE *victim; float *late, *lasts; int seen, held;       /* the next enemy a laser cuts in half */
} link;
static float test_ball_at[3], test_ball_wide;
static int test_mark = 2;
static void test_path(char *out, const char *name) { snprintf(out, MAX_PATH, "%.*s%s", (int)(strrchr(settings_path, '\\') + 1 - settings_path), settings_path, name); }

#define CITY_SCENE       0xa8b738
#define TYPE_CITY_PART   0xa73760       /* what the crashes after a trip look for in it */
static void test_scenes(const char *when)
{
    BYTE *scene, *player = GLOBAL(BYTE *, PLAYER), *city = GLOBAL(BYTE *, CITY_SCENE);
    float *at = (float *)(player + 0x194);
    char line[500];
    int depth = 0, length = snprintf(line, sizeof line, "test: %s: at %.0f %.0f %.0f, space %d, city %p, now %p, you %p, sea %p, scenes", when, at[0], at[1], at[2], player[IN_SPACE], (void *)city, GLOBAL(void *, CURRENT_SCENE), *(void **)(player + 0x610), GLOBAL(void *, SEA));
    for (scene = first_scene(); scene && depth < 9 && length < 440; scene = inner_scene(scene), depth++) length += snprintf(line + length, sizeof line - length, " %p:%u", (void *)scene, objects(scene, TYPE_CITY_PART) ? objects(scene, TYPE_CITY_PART)->count : 0);
    mega->log("%s", line);
    { BYTE *town = GLOBAL(BYTE *, 0xa8b71c); if (town) mega->log("test: town %p, number %d, count %d", (void *)town, *(int *)(town + 0x260), *(int *)(town + 0x1e4)); }
}

static void test_read(void)
{
    static DWORD last;
    char path[MAX_PATH], line[96];
    FILE *file;
    if (GetTickCount() - last < 100) return;
    last = GetTickCount();
    test_path(path, "test_do.txt");
    if (!(file = fopen(path, "r"))) return;
    if (link.next >= link.count) link.next = link.count = 0;
    while (fgets(line, sizeof line, file) && link.count < COUNT(link.lines)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "stop")) { link.next = link.count = 0; link.wait = link.flies = link.sides = link.hold[0] = link.hold[1] = 0; link.aim = 0; link.until[0] = 0; continue; }
        if (line[0]) strcpy(link.lines[link.count++], line);
    }
    fclose(file);
    DeleteFileA(path);
}

static BYTE *closest_enemy(BYTE *player);
static int closest_hunter(BYTE *player)
{
    int i, best = -1;
    float least = 1e9f;
    for (i = 0; i < COUNT(hunters); i++) {
        float away;
        if (!hunters[i].ufo || hunters[i].leaves) continue;
        away = apart(place_of(hunters[i].ufo), (float *)(player + 0x194));
        if (away < least) { least = away; best = i; }
    }
    return best;
}

static const char *test_dots(BYTE *ufo)
{
    static char text[300];
    BYTE *dots[16];
    int n = find_dots(ufo, dots, COUNT(dots), 0, 0), i, length = 0;
    text[0] = 0;
    for (i = 0; i < n && length < 240; i++) length += snprintf(text + length, sizeof text - length, ", dot %.1f/%.1f %04x flags %x", *(float *)(dots[i] + DOT_LEFT), *(float *)(dots[i] + DOT_FULL), *(WORD *)(dots[i] + DOT_YELLOW), *(unsigned *)(*(BYTE **)(dots[i] + DOT_OBJECT) + 0x10c));
    return text;
}

static void test_live(BYTE *player)
{
    static DWORD last;
    char path[MAX_PATH], other[MAX_PATH];
    FILE *file;
    int i, flying = 0;
    if (GetTickCount() - last < 200) return;
    test_path(path, "test_live.txt");
    test_path(other, "test_live.tmp");
    if (!(file = fopen(other, "w"))) return;
    fprintf(file, "clock %lu\nplaying %d\nfps %.0f\nmenu_item %d\ncommands_left %d%s\n", GetTickCount(), was_playing, link.frames * 1000 / (GetTickCount() - last), link.item != NULL, link.count - link.next, link.until[0] ? " (waiting)" : "");
    link.frames = 0;
    last = GetTickCount();
    if (player && was_playing) {
        const float *at = (float *)(player + 0x194), *look = (float *)(player + LOOKS_AT);
        fprintf(file, "at %.0f %.0f %.0f\nlook %.2f %.2f %.2f\naiming off by %.4f %.4f\ncharge %.2f\nreload %.1f %.1f %.1f\n", at[0], at[1], at[2], look[0], look[1], look[2],
                link.off[0], link.off[1], *charge_of(player), *(float *)(player + RELOAD_LEFT), *(float *)(player + RELOAD_LEFT + 4), *(float *)(player + RELOAD_LEFT + 8));
        fprintf(file, "side %.2f %.2f %.2f, up %.2f %.2f %.2f\n", look[3], look[4], look[5], look[6], look[7], look[8]);
        fprintf(file, "roguelike %d\ncity %s there %d wide %.0f\nhealth %.1f of %.0f beaten %.1f\nwave %d left %d alive %d shop %d wait %.1f\npoints %d of %d\n", rogue.on, rogue.on ? arenas[arena.city].shown : "-", arena.there, arena.wide,
                health.left, full_health(), health.beaten, waves.number, enemies_left(), waves.alive, waves.shop, waves.wait, score.points, score.all);
        for (i = 0; i < SHOP; i++) fprintf(file, "%s%s %d", i ? ", " : "shop ", shop[i].name, rogue.level[i]);
        fprintf(file, "\n");
        for (i = 0; i < COUNT(hunters); i++) {
            const float *p;
            if (!hunters[i].ufo) continue;
            p = place_of(hunters[i].ufo);
            fprintf(file, "enemy %d %s%s%s: %.0f m away, at %.0f %.0f %.0f, state %d, %.0f m/s, age %.1f, on %d, time %.1f, burst %d, lives %d%s%s\n", i, hunters[i].laser ? "laser" : hunters[i].shoots ? "shooter" : "rammer",
                    hunters[i].chases ? "" : " (own)", hunters[i].leaves ? " leaves" : "", apart(p, at), p[0], p[1], p[2], *(int *)(hunters[i].ufo + UFO_STATE_NOW), sqrtf(dot(hunters[i].speed, hunters[i].speed)),
                    hunters[i].age, hunters[i].on, hunters[i].time, hunters[i].burst, hunters[i].lives, hunters[i].dazed ? " dazed" : "", test_dots(hunters[i].ufo));
        }
        for (i = 0; i < COUNT(bolts); i++) flying += bolts[i].left > 0;
        fprintf(file, "shots flying %d\n", flying);
        fprintf(file, "time x%g x%g, set x%g, steps %.5f, %.2f s passed\n", (&GLOBAL(float, TIME_FACTOR))[0], (&GLOBAL(float, TIME_FACTOR))[1], slowed, step_seconds, all_seconds);
        fprintf(file, "message %s\nbanner %s / %s\n", (int)(message_until - GetTickCount()) > 0 ? message : "", (int)(banner.until - GetTickCount()) > 0 ? banner.big : "", (int)(banner.until - GetTickCount()) > 0 ? banner.small : "");
    }
    fclose(file);
    MoveFileExA(other, path, MOVEFILE_REPLACE_EXISTING);
}

/* What an enemy is made of: every object that hangs on it, with its model. */
static void test_tree(BYTE *object, int deep, int *count)
{
    BYTE *child, *model = *(BYTE **)(object + 0x110);
    int many = 0;
    if ((*count)++ > 60) return;
    if (IsBadReadPtr(model, 0x2a0)) model = NULL;
    mega->log("tree %*s%s %p, flags %x, at %.1f %.1f %.1f, model %p, points %u, corners %u, parts %u, uv %u, facing %u, bones %u", deep * 2, "", class_name(object), object, *(unsigned *)(object + 0x10c),
              ((float *)(object + 0x70))[12], ((float *)(object + 0x70))[13], ((float *)(object + 0x70))[14], model, model ? *(unsigned *)(model + 0x20) : 0, model ? *(unsigned *)(model + 0x80) : 0,
              model ? *(unsigned *)(model + 0x298) : 0, model ? *(unsigned *)(model + 0x50) : 0, model ? *(unsigned *)(model + 0x2c) : 0, model ? *(unsigned *)(model + 0x74) : 0);
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 60; child = *(BYTE **)(child + NEXT_CHILD)) test_tree(child, deep + 1, count);
}

static void log_parts(BYTE *object, int deep)      /* its models: the look of each part, and the colours of its corners */
{
    BYTE *child, *model = *(BYTE **)(object + 0x110);
    int many = 0;
    unsigned i, k, parts;
    if (!IsBadReadPtr(model, 0x2a0) && *(unsigned *)(model + 0x20)) {
        BYTE *list = *(BYTE **)(model + 0x294);
        const DWORD *color = *(DWORD **)(model + 0x40), *index = *(DWORD **)(model + 0x7c);
        unsigned colors = *(unsigned *)(model + 0x44), corners = *(unsigned *)(model + 0x80);
        parts = *(unsigned *)(model + 0x298);
        mega->log("model %p of %p, %u points, %u corners, %u parts, %u colours", model, object, *(unsigned *)(model + 0x20), corners, parts, colors);
        for (i = 0; list && i < parts && i < 20; i++) {
            const DWORD *p = (DWORD *)(list + i * 20);
            DWORD seen[6] = {0};
            unsigned n[6] = {0}, kinds = 0;
            log_look("  part", (BYTE *)p[0]);
            for (k = p[1]; k < p[1] + p[3] && k < corners; k++) {
                unsigned c, q;
                if (index[k] >= colors) continue;
                c = color[index[k]];
                for (q = 0; q < kinds && seen[q] != c; q++) {}
                if (q == kinds) { if (kinds == 6) continue; seen[kinds++] = c; }
                n[q]++;
            }
            mega->log("  numbers %u %u %u %u, colours %08lx x%u %08lx x%u %08lx x%u %08lx x%u", (unsigned)p[1], (unsigned)p[2], (unsigned)p[3], (unsigned)p[4], seen[0], n[0], seen[1], n[1], seen[2], n[2], seen[3], n[3]);
        }
    }
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 60; child = *(BYTE **)(child + NEXT_CHILD)) log_parts(child, deep + 1);
}

static int test_done(void)              /* what "until" waits for */
{
    if (!strcmp(link.until, "shop")) return waves.shop;
    if (!strcmp(link.until, "enemy")) return waves.alive > 0 || (!rogue.on && enemy_count > 0);
    if (!strcmp(link.until, "over")) return health.beaten > 0;
    if (!strcmp(link.until, "play")) return was_playing;
    if (!strcmp(link.until, "there")) return arena.there;
    if (!strcmp(link.until, "peace")) return !war.on && !(war.over > 0) && !want_spawn;
    if (!strcmp(link.until, "menu")) return link.item != NULL;
    return 1;
}

/* The mod's own keys, by their DIK number. */
static float test_side[3], test_seconds, test_watch;
static MegaApi test_api;
static int (*real_pressed)(int), test_key, test_middle;
static int test_pressed(int key) { if (test_key && key == test_key) { test_key = 0; return 1; } return real_pressed(key); }
static int test_middle_held(void) { return test_middle > 0 && test_middle--; }

static BYTE *test_planet(BYTE *player)          /* the closest planet or star, and the way there */
{
    BYTE *scene = planet_scene(), *found = NULL;
    List *planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    const float *eye = scene ? (float *)(scene + 0x2e0) : NULL;
    float least = 1e30f;
    unsigned n;
    int k;
    (void)player;
    for (n = 0; planets && n < planets->count; n++) {
        float m[12], to[3], away;
        if (!read_mark(planets->items[n], m)) continue;
        for (k = 0; k < 3; k++) to[k] = m[9 + k] - eye[k];
        away = sqrtf(dot(to, to)) - *(float *)(planets->items[n] + SIZE);
        if (away < least) { least = away; found = planets->items[n]; memcpy(link.look, to, 12); }
    }
    return found;
}

/* Look at the closest building that's at least so high, and with a distance: go stand that far from it. */
static int test_tower(BYTE *player, float high, float away)
{
    const float *at = (float *)(player + 0x194);
    float ring, turn, to[3], ball[4];
    unsigned found[4];
    int k;
    for (ring = 40; ring < 1500; ring += 20) for (turn = 0; turn < 6.28f; turn += 15 / ring) {
        ball[0] = at[0] + ring * cosf(turn); ball[1] = 0; ball[2] = at[2] + ring * sinf(turn); ball[3] = 14;
        ball[1] = 2000 - game_height((float[3]){ball[0], 2000, ball[2]}) + high;
        if (!do_buildings(ball, found, COUNT(found))) continue;
        if (away > 0) {
            for (k = 0; k < 3; k++) to[k] = ball[k];
            to[0] -= cosf(turn) * away; to[2] -= sinf(turn) * away;
            move_player(player, to);
        } else memcpy(to, at, 12);
        for (k = 0; k < 3; k++) link.look[k] = ball[k] - to[k];
        link.aim = 2;
        mega->log("test: a building %.0f high, %.0f away, at %.0f %.0f %.0f", high, ring, ball[0], ball[1], ball[2]);
        return 1;
    }
    mega->log("test: no building that high near, the ground is %.0f under %.0f", game_height(at), at[1]);
    return 0;
}
static int test_held; static float test_holds;

/* Says where the game is when a frame takes longer than 1.5 s: its place in the code and who called that, as the addresses in the exe file. */
static volatile DWORD frame_at;
static HANDLE frame_thread;
static DWORD WINAPI watch_frames(void *unused)
{
    static DWORD stack[4096];
    int said = 0;
    (void)unused;
    for (;;) {
        CONTEXT c;
        char line[400];
        SIZE_T got = 0;
        int length = 0;
        unsigned i;
        Sleep(250);
        if (GetTickCount() - frame_at < 1500) { said = 0; continue; }
        if (said++ >= 12) continue;
        c.ContextFlags = CONTEXT_CONTROL;
        SuspendThread(frame_thread);
        if (GetThreadContext(frame_thread, &c)) ReadProcessMemory(GetCurrentProcess(), (void *)c.Esp, stack, sizeof stack, &got);
        ResumeThread(frame_thread);
        if (!got && c.Esp) { DWORD at; for (at = 0; at < sizeof stack; at += 4) if (!ReadProcessMemory(GetCurrentProcess(), (BYTE *)c.Esp + at, (BYTE *)stack + at, 4, NULL)) break; got = at; }
        for (i = 0; i < got / 4 && length < 330; i++) {
            DWORD a = stack[i] - (DWORD)base + 0x400000;
            if (a > 0x401000 && a < 0xa00000 && (((BYTE *)stack[i])[-5] == 0xe8 || ((BYTE *)stack[i])[-2] == 0xff || ((BYTE *)stack[i])[-3] == 0xff || ((BYTE *)stack[i])[-6] == 0xff)) length += snprintf(line + length, sizeof line - length, " %lx", a);
        }
        mega->log("test: stuck for %lu ms at %lx, called from%s", GetTickCount() - frame_at, c.Eip - (DWORD)base + 0x400000, length ? line : " ?");
    }
    return 0;
}

static void test_do(BYTE *player, float seconds)
{
    frame_at = GetTickCount();
    if (!frame_thread) { DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &frame_thread, 0, FALSE, DUPLICATE_SAME_ACCESS); CreateThread(NULL, 0, watch_frames, NULL, 0, NULL); }
    if (link.wait > 0) link.wait -= seconds;
    if (link.until[0]) {
        if (test_done() || link.wait <= 0) { mega->log("test: %s %s", link.until, link.wait > 0 ? "came" : "never came"); link.until[0] = 0; link.wait = 0; }
        else return;
    }
    while (link.next < link.count && link.wait <= 0 && !(link.watch[0] > 0) && !(link.cut[0] > 0)) {
        char *line = link.lines[link.next++], word[16] = "", *rest;
        float n[4] = {0};
        int k;
        sscanf(line, "%15s", word);
        rest = strchr(line, ' ') ? strchr(line, ' ') + 1 : line + strlen(line);
        sscanf(rest, "%f %f %f %f", n, n + 1, n + 2, n + 3);
        mega->log("test: %s", line);
        if (!strcmp(word, "wait")) link.wait = n[0];
        else if (!strcmp(word, "until")) { snprintf(link.until, sizeof link.until, "%s", rest); link.wait = 90; return; }
        else if (!strcmp(word, "snap")) {
            void (*snap)(const char *) = (void (*)(const char *))(void *)GetProcAddress(GetModuleHandleA("dinput8.dll"), "test_snap");
            char name[64], path[MAX_PATH];
            snprintf(name, sizeof name, "test_%.40s.bmp", rest);
            test_path(path, name);
            if (snap) snap(path);
            link.wait = 0.1f;
        } else if (!strcmp(word, "run") || !strcmp(word, "free")) {
            BYTE *item = link.item;
            if (!item || was_playing) { mega->log("test: no main menu"); continue; }
            link.item = NULL;
            rogue.picked = word[0] == 'r';
            ((void (__cdecl *)(void *))AT(PICKS_FREE))(item);
            link.wait = 1;
        } else if (!player || !was_playing) mega->log("test: not playing, so that did nothing");
        else if (!strcmp(word, "city")) snprintf(want_city, sizeof want_city, "%s", rest);
        else if (!strcmp(word, "houses")) {     /* how many buildings are this near, and how long it takes to find them */
            static unsigned found[20000];
            static BYTE __attribute__((aligned(16))) step[0x1000];
            float ball[4] = {n[1], n[2], n[3], n[0]};
            LARGE_INTEGER from, to, each;
            int many;
            if (!n[1] && !n[3]) memcpy(ball, player + 0x194, 12);
            QueryPerformanceFrequency(&each);
            QueryPerformanceCounter(&from);
            step_in(step, *(BYTE **)(player + 0x610));
            many = do_buildings(ball, found, COUNT(found));
            step_out(step);
            QueryPerformanceCounter(&to);
            mega->log("test: %d buildings within %.0f m of %.0f %.0f %.0f, %.2f ms", many, n[0], ball[0], ball[1], ball[2], (to.QuadPart - from.QuadPart) * 1000.0 / each.QuadPart);
        }
        else if (!strcmp(word, "goal")) {       /* this one, now */
            int k;
            goals = 1;
            goal.on = goal.level = 0;
            for (k = 0; k < 500 && !(goal.on && goal.kind == (int)n[0]); k++) { goal.last = 0; goal.level = n[0] > 8 ? 4 : 0; pick_goal(!away_from_home(goal_kinds[(int)n[0]].what)); }
        }
        else if (!strcmp(word, "daily")) {      /* that kind, that many, for today */
            daily.kind = (int)n[0]; daily.many = (int)n[1];
            daily.got = daily.over = daily.told = 0; daily.since = 0;
            daily.seen = done[daily_kinds[daily.kind].what];
        }
        else if (!strcmp(word, "goto")) move_player(player, n);
        else if (!strcmp(word, "fly")) { memcpy(link.fly, n, 12); link.flies = n[3]; }
        else if (!strcmp(word, "side")) { link.side = n[0]; link.sides = n[1]; }
        else if (!strcmp(word, "cut")) { link.cut[0] = n[0]; link.cut[1] = n[1]; link.victim = NULL; }       /* go and look at the next enemy a laser is about to cut in half, from so far and so high */
        else if (!strcmp(word, "watch")) { link.watch[0] = n[0]; link.watch[1] = n[1]; link.watch[2] = n[2]; }        /* go and look at the next house a laser cuts */
        else if (!strcmp(word, "see")) {        /* so far from the Mothership, and so high, with the city behind it */
            int i, k;
            for (i = 0; i < COUNT(hunters) && !(hunters[i].ufo && hunters[i].kind == SHIP_KIND); i++) {}
            if (i < COUNT(hunters)) {
                const float *ship = place_of(hunters[i].ufo);
                float to[3] = {ship[0], 0, ship[2]}, way[3];
                if (!make_unit(to)) to[0] = 1;
                for (k = 0; k < 3; k++) to[k] = k == 1 ? n[1] : ship[k] + to[k] * n[0];
                for (k = 0; k < 3; k++) way[k] = ship[k] - (k == 1 ? n[2] : 0) - to[k];
                make_unit(way);
                move_player(player, to);
                memcpy(link.look, way, 12);
                link.aim = 2;
            }
        }
        else if (!strcmp(word, "aim")) link.aim = (int)n[0];
        else if (!strcmp(word, "look")) { memcpy(link.look, n, 12); link.aim = 2; }
        else if (!strcmp(word, "key")) { test_key = (int)n[0]; link.wait = 0.15f; }
        else if (!strcmp(word, "type")) { snprintf(typed, sizeof typed, "%s", rest); search(); }
        else if (!strcmp(word, "down")) {               /* the same from top to bottom */
            link.sweep = 0; link.sweeps = n[0]; link.across[0] = link.across[2] = 0; link.across[1] = -1; }
        else if (!strcmp(word, "sweep")) {              /* the view goes from left to right over what it's aimed at */
            link.sweep = 0; link.sweeps = n[0]; memcpy(link.across, test_side, 12); }
        else if (!strcmp(word, "tower")) test_tower(player, n[0], n[1]);
        else if (!strcmp(word, "press")) { test_held = (int)n[0]; test_holds = n[1]; }        /* a key of the game */
        else if (!strcmp(word, "again")) { start_wave(1); arena.there = arena.tries = 0; arena.wait = 0; }      /* a run that starts in the city he's in */
        else if (!strcmp(word, "drop")) test_middle = 3;
        else if (!strcmp(word, "planet")) { BYTE *ball = test_planet(player); mega->log("test: the closest is %s, %.4f away, size %.4f", planet_name(ball), sqrtf(dot(link.look, link.look)), ball ? *(float *)(ball + SIZE) : 0); link.aim = 2; }
        else if (!strcmp(word, "burst")) {               /* blows up the planet or star with this name, or the closest one */
            BYTE *scene = planet_scene(), *ball = *rest ? NULL : test_planet(player); List *all = scene ? objects(scene, TYPE_PLANET) : NULL; unsigned q;
            for (q = 0; *rest && all && q < all->count; q++) if (!strcmp(planet_name(all->items[q]), rest)) ball = all->items[q];
            mega->log("test: burst %s: %d", planet_name(ball), ball ? do_break(ball) : -1);
        }
        else if (!strcmp(word, "planets")) {
            BYTE *scene = planet_scene(); List *all = scene ? objects(scene, TYPE_PLANET) : NULL; unsigned q;
            for (q = 0; all && q < all->count; q++) mega->log("test: %s kind %d size %.2f", planet_name(all->items[q]), *(int *)(all->items[q] + PLANET_KIND), *(float *)(all->items[q] + SIZE));
        }
        else if (!strcmp(word, "ahead")) { for (k = 0; k < 3; k++) link.fly[k] = ((float *)(player + LOOKS_AT))[k] * n[0]; link.flies = n[1]; }
        else if (!strcmp(word, "watch")) test_watch = n[0];
        else if (!strcmp(word, "sea")) test_scenes("asked");
        else if (!strcmp(word, "fire")) link.hold[0] = n[0];
        else if (!strcmp(word, "right")) link.hold[1] = n[0];
        else if (!strcmp(word, "enemy") && n[0] >= 0 && n[0] < COUNT(enemies)) { if (rogue.on) { waves.to_come++; next_kind = (int)n[0]; } else enemy = (int)n[0]; want_spawn = 1; }
        else if (!strcmp(word, "near_")) {              /* go this far from the closest enemy, a little above it */
            BYTE *ufo = closest_enemy(player);
            if (!ufo) mega->log("test: no enemy to go to");
            else { float to[3]; memcpy(to, place_of(ufo), 12); to[0] += n[0]; to[1] += n[0] * 0.2f; move_player(player, to); }
        }
        else if (!strcmp(word, "slice")) cut_enemies = (int)n[0];
        else if (!strcmp(word, "wave")) { waves.shop = 0; start_wave((int)n[0]); }
        else if (!strcmp(word, "hold")) waves.wait = n[0];          /* no enemies of its own for so long */
        else if (!strcmp(word, "points")) score.points = (int)n[0];
        else if (!strcmp(word, "health")) health.left = n[0];
        else if (!strcmp(word, "buy") && n[0] >= 0 && n[0] < SHOP) buy((int)n[0]);
        else if (!strcmp(word, "war")) { war_team[0] = (int)n[0]; war_team[1] = (int)n[1]; war_size = (int)n[2] % 10; war_ships = (int)n[2] / 10 % 10; war_launches = (int)n[2] / 100; start_war(player); }      /* in war_kinds, war_kinds, war_sizes */
        else if (!strcmp(word, "ball")) { memcpy(test_ball_at, n, 12); test_ball_wide = 200; }      /* a force field there, 0 0 0 takes it away */
        else if (!strcmp(word, "crash")) { float b[4] = {n[0], n[1], n[2], 45}, in[3] = {n[0], n[1] - 3, n[2]}; static BYTE __attribute__((aligned(16))) step[0x1000]; quiet++; step_in(step, *(BYTE **)(player + 0x610)); do_crash(b, in, 0.7f); step_out(step); quiet--; test_ball_wide = test_ball_wide > 0 ? test_ball_wide : -1; }
        else if (!strcmp(word, "mark")) test_mark = (int)n[0];
        else if (!strcmp(word, "blast")) { float b[4] = {n[0], n[1], n[2], 45}; quiet++; do_crash(b, NULL, 0.7f); quiet--; test_ball_wide = -1; }       /* what a landing does: only the blast, */
        else if (!strcmp(word, "shatter")) { unsigned f[8]; float b[4] = {n[0], n[1], n[2], 45}; mega->log("test: %u buildings within 45 m, ground %.0f m below", do_buildings(b, f, 8), do_height(b)); quiet++; ((void (__cdecl *)(const float *, int))AT(SHATTER))(n, 1); quiet--; test_ball_wide = -1; }       /* only cutting the building there, */
        else if (!strcmp(word, "crater")) { quiet++; land_hard(player, closest_enemy(player), n, 94, 140); quiet--; test_ball_wide = -1; }       /* only the crater */
        else if (!strcmp(word, "burgers")) war_burgers = (int)n[0];
        else if (!strcmp(word, "parts")) { int i; for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].kind == (int)n[0]) { log_parts(hunters[i].ufo, 0); break; } }      /* the models of an enemy, and their looks */
        else if (!strcmp(word, "send")) send_fighters(player, (int)n[0], (int)n[1], (int)n[2]);
        else if (!strcmp(word, "random")) random_war(player);
        else if (!strcmp(word, "unseen")) unseen = (int)n[0];
        else if (!strcmp(word, "calm")) link.calm = n[0];           /* they hold their fire */
        else if (!strcmp(word, "beside")) link.beside = n[0];      /* aims so many degrees next to it, to the right */
        else if (!strcmp(word, "foe")) { next_kind = (int)n[0]; if (waves.to_come < 1) waves.to_come = 1; want_spawn = 1; }     /* one of the wave, of this kind */
        else if (!strcmp(word, "row")) rogue.row = (int)n[0];       /* the line of the shop */
        else if (!strcmp(word, "enter")) { if (rogue.row >= NEXT_WAVE) { rogue.risk = rogue.row == RISK_ROW; next_wave(); } else if (rogue.row == SWAP_ROW) swap_shop(); else buy_offer(rogue.row); }
        else if (!strcmp(word, "only")) waves.to_come = bosses_in(waves.number);        /* no others with the boss */
        else if (!strcmp(word, "bosses")) { waves.to_come += (int)n[1] - bosses_in(waves.number); waves.bosses = (int)n[0]; }      /* which of boss_kinds come, and how many that is */
        else if (!strcmp(word, "boss")) { memcpy(link.off_boss, n, 12); link.aim = 5; }     /* stay there from the boss, and look at it */
        else if (!strcmp(word, "hit")) { int i, n1 = (int)n[0]; for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && (hunters[i].boss ? n1 > 0 : n1 < 0 && is_armored(i))) { hit_boss(i, abs(n1)); if (n1 < 0) break; } }      /* the bosses so many times, or with less than 0 the first Burger */
        else if (!strcmp(word, "kill1")) { BYTE *ufo = closest_enemy(player); if (ufo) do_kill(ufo, place_of(ufo)); }
        else if (!strcmp(word, "next")) next_wave();
        else if (!strcmp(word, "die")) { health.calm = 0; hurt(1e9f); }
        else if (!strcmp(word, "trip")) { pick_arena(0); }           /* the next city at once */
        else if (!strcmp(word, "kill") || !strcmp(word, "tree")) {      /* all that are here */
            List *all = enemies_here(player);
            unsigned u;
            for (u = 0; all && u < all->count; u++) {
                if (word[0] == 'k') do_kill(all->items[u], place_of(all->items[u]));
                else { int count = 0; mega->log("test: %s", "a tree"); test_tree(all->items[u], 0, &count); }
            }
        }
        else if (!strcmp(word, "crash")) {      /* a hit at x y z, so many metres wide, and how long the game takes for it */
            unsigned found[64]; int many = do_buildings(n, found, COUNT(found)); DWORD start = GetTickCount();
            do_crash(n, NULL, 0.7f);
            mega->log("test: %d buildings hit in %lu ms", many, GetTickCount() - start);
        }
        else if (!strcmp(word, "hole")) {       /* a hole in the ground, so wide, so many metres ahead */
            static BYTE __attribute__((aligned(16))) step[0x1000];
            float wide = 60, off = 500, spot[4];
            int k;
            sscanf(rest, "%f %f", &wide, &off);
            for (k = 0; k < 3; k++) spot[k] = ((float *)(player + 0x194))[k] + ((float *)(player + LOOKS_AT))[k] * off;
            spot[1] -= do_height(spot);
            step_in(step, *(BYTE **)(player + 0x610));
            ((void (__thiscall *)(void *, const float *, float, int, int))AT(0x664dc0))(GLOBAL(void *, 0xa8b7e4), spot, wide, 0, 1);
            step_out(step);
        }
        else if (!strcmp(word, "pit")) {        /* to the newest crater, so many times its width up and away */
            float up = 1, off = 1; int n = 0;
            sscanf(rest, "%f %f", &up, &off);
            for (k = 1; k < PITS; k++) if (pits[k].object && (!pits[n].object || pits[k].seconds < pits[n].seconds)) n = k;
            mega->log("test: crater %d of %.0f m, %.1f s old, flat %d of %d, object %p", n, pits[n].wide, pits[n].seconds, pits[n].flat, pits[n].all, pits[n].object);
{ float to[3] = {pits[n].at[0] - off * pits[n].wide, pits[n].at[1] + up * pits[n].wide, pits[n].at[2]}; move_player(player, to); }
        }
        else if (!strcmp(word, "land")) {       /* as if something so wide and fast came down so many metres ahead */
            static BYTE __attribute__((aligned(16))) step[0x1000];
            List *list = enemies_here(player);
            float wide = 100, fast = 70, off = 500, spot[3];
            sscanf(rest, "%f %f %f", &wide, &fast, &off);
            for (k = 0; k < 3; k++) spot[k] = ((float *)(player + 0x194))[k] + ((float *)(player + LOOKS_AT))[k] * off;
            if (list && list->count) { step_in(step, *(BYTE **)(player + 0x610)); land_hard(player, list->items[0], spot, wide, fast); step_out(step); }
        }
        else if (!strcmp(word, "effects")) {    /* every effect that plays now: its name and where */
            List *all = objects(*(BYTE **)(player + 0x610), 0xa97eec);
            unsigned i; int j;
            mega->log("test: %u effects, %u enemies", all ? all->count : 0, enemies_here(player) ? enemies_here(player)->count : 0);
            for (i = 0; all && i < all->count && i < 300; i++) {
                BYTE *o = all->items[i], *def;
                if (IsBadReadPtr(o, 0x1a0)) { mega->log("test: effect %u is bad: %p", i, o); continue; }
                def = *(BYTE **)(o + 0x19c);
                if (IsBadReadPtr(def, 0x24)) def = NULL;
                char text[400] = "";
                for (j = 0; def && j < 0x20; j += 4) {
                    const char *t = *(const char **)(def + j);
                    if (!t || IsBadStringPtrA(t, 41) || t[0] < 'A' || t[0] > 'z' || t[1] < '0' || t[1] > 'z' || t[2] < '0' || t[2] > 'z') continue;
                    snprintf(text + strlen(text), sizeof text - strlen(text), " +%x %.40s", j, t);
                }
                mega->log("test: effect %p flags %02x at %.0f %.0f %.0f%s", o, o[0x1c], ((float *)(o + 0xa0))[0], ((float *)(o + 0xa0))[1], ((float *)(o + 0xa0))[2], text);
            }
        }
        else if (!strcmp(word, "play")) {       /* an effect of the game, so big and so many metres ahead */
            char name[64] = ""; float big = 1, far_ = 500, spot[3];
            sscanf(rest, "%63s %f %f", name, &big, &far_);
            for (k = 0; k < 3; k++) spot[k] = ((float *)(player + 0x194))[k] + ((float *)(player + LOOKS_AT))[k] * far_;
            { static BYTE __attribute__((aligned(16))) step[0x1000]; step_in(step, *(BYTE **)(player + 0x610)); do_play(name, spot, big, 0, 0); step_out(step); }
        }
        else if (!strcmp(word, "script")) run(rest);        /* a command as in the game's own mission files */
        else if (!strcmp(word, "turn")) {       /* turns the Earth to this angle: another time of day */
            float to = 0;
            sscanf(rest, "%f", &to);
            GLOBAL(float, 0xa8c1ec) = to;
        }
        else if (!strcmp(word, "black") || !strcmp(word, "lava") || !strcmp(word, "worm")) {       /* one of the Bomber's special bombs, so many metres ahead */
            static BYTE __attribute__((aligned(16))) step[0x1000];
            static float from[4], to[4];
            float far_ = 400;
            BYTE *scene = *(BYTE **)(player + 0x610), *bomb;
            sscanf(rest, "%f", &far_);
            for (k = 0; k < 3; k++) { from[k] = ((float *)(player + 0x194))[k] + ((float *)(player + LOOKS_AT))[k] * 30; to[k] = from[k] + ((float *)(player + LOOKS_AT))[k] * far_; }
            step_in(step, scene);
            scene = GLOBAL(BYTE *, CURRENT_SCENE);
            if (*word == 'b') {
                bomb = ((BYTE *(__thiscall *)(void *))AT(0x6302f0))(scene);
                ((void (__thiscall *)(void *, const float *, const float *))AT(0x5edc30))(bomb, from, to);
            } else if (*word == 'l') {
                float way[4];
                for (k = 0; k < 3; k++) way[k] = ((float *)(player + LOOKS_AT))[k] * far_;
                bomb = ((BYTE *(__thiscall *)(void *))AT(0x62f9f0))(scene);
                ((void (__thiscall *)(void *, const float *, const float *, float, int, float))AT(0x678740))(bomb, from, way, 5, 1, 10);
            } else {
                bomb = ((BYTE *(__thiscall *)(void *))AT(0x630320))(scene);
                ((void (__thiscall *)(void *, const float *, float, float))AT(0x5edd30))(bomb, from, far_, 100);
            }
            step_out(step);
            mega->log("test: %s bomb %p from %.0f %.0f %.0f", word, bomb, from[0], from[1], from[2]);
        }
        else if (!strcmp(word, "clear")) want_clear = 1;
        else mega->log("test: I don't know %s", word);
        for (k = 0; k < 2; k++) if (link.hold[k] > 0) mega->log("test: button %d for %.2f s", k, link.hold[k]);
    }
}

/* The game turns him by how far the pointer got from the middle, so this adds to that. */
#define ASKS_POINTER     0x5b29fe
#define ASK_POINTER      0x889460       /* thiscall(input, out), the place is in out[5] and out[6] */
static int moved_pointer[2];
static int __attribute__((fastcall, force_align_arg_pointer)) test_pointer(void *input, void *unused, int *out)
{
    int answer = ((int (__thiscall *)(void *, int *))AT(ASK_POINTER))(input, out);
    (void)unused;
    out[5] += moved_pointer[0];
    out[6] += moved_pointer[1];
    moved_pointer[0] = moved_pointer[1] = 0;
    return answer;
}


/* The closest enemy of any mode, that isn't dying. */
static BYTE *closest_enemy(BYTE *player)
{
    List *list = enemies_here(player);
    BYTE *best = NULL;
    float least = 1e9f;
    unsigned i;
    for (i = 0; list && i < list->count; i++) {
        float away = apart(place_of(list->items[i]), (float *)(player + 0x194));
        if (*(int *)(list->items[i] + UFO_STATE_NOW) == 8 || *(int *)(list->items[i] + UFO_STATE_NOW) == 9 || away >= least) continue;
        least = away; best = list->items[i];
    }
    return best;
}

/* A camera for a whole war: it goes slowly around the fight, and every other shot it stays with one fighter. */
static void test_parts(BYTE *o, const char *what)
{
    char parts[200] = ""; unsigned q; const float *at = place_of(o), *box = box_of(o);
    for (q = 0; q < *(unsigned *)(o + 0x24) && q < 8; q++) snprintf(parts + strlen(parts), sizeof parts - strlen(parts), " %lx/%d", *(DWORD *)(*(DWORD **)(o + 0x20))[q] - (DWORD)base + 0x400000, (*(int ***)(o + 0x20))[q][2]);
    mega->log("cut:   %s %p flags %08lx/%02x at %.0f %.0f %.0f size %.0f %.0f %.0f parts%s", what, o, *(DWORD *)(o + 0x10c), o[0x1c], at[0], at[1], at[2], box[3] - box[0], box[4] - box[1], box[5] - box[2], parts);
}
/* Every object the cutter asks a copy of the shape of: that's the one it cuts. */
static void *(__fastcall *real_copy)(void *, void *, void *, int, int, int);
static void *__fastcall test_copy(void *model, void *edx, void *from, int a, int b, int c)
{
    DWORD *up = (DWORD *)__builtin_frame_address(0); char text[300] = ""; int i, n = 0;
    for (i = 1; i < 400 && n < 12; i++) if (up[i] - (DWORD)base > 0x1000 && up[i] - (DWORD)base < 0x5ea000) { snprintf(text + strlen(text), sizeof text - strlen(text), " %lx", up[i] - (DWORD)base + 0x400000); n++; }
    mega->log("cut: copies shape %p into %p, from%s", from, model, text);
    return real_copy(model, edx, from, a, b, c);
}
static void test_landing(const float *ball, const float *inside, float strength)
{
    List *all = objects(GLOBAL(BYTE *, CURRENT_SCENE), TYPE_PIECE);
    unsigned i, before = all ? all->count : 0;
    DWORD start = GetTickCount();
    BYTE *close_[32]; int n = 0, k;
    for (i = 0; inside && all && i < all->count && n < 32; i++) {
        const float *b = box_of(all->items[i]);
        for (k = 0; k < 3 && inside[k] > b[k] - 10 && inside[k] < b[k + 3] + 10; k++) {}
        if (k == 3) { close_[n++] = all->items[i]; }
    }
    for (k = 0; k < n && k < 6; k++) test_parts(close_[k], is_listed(all, close_[k]) ? "there" : "?");
    game_crash(ball, NULL, strength);
    { DWORD first = GetTickCount() - start; List *now; unsigned mid;
      now = objects(GLOBAL(BYTE *, CURRENT_SCENE), TYPE_PIECE); mid = now ? now->count : 0;
      for (k = 0; k < n && k < 6; k++) mega->log("cut:   %p after the blast %02x flags %08lx, type %d, pieces are %d, first list %d, second %d", close_[k], close_[k][0x1c], *(DWORD *)(close_[k] + 0x10c), *(int *)(close_[k] + 0x14), GLOBAL(int, TYPE_PIECE), GLOBAL(int, 0xa88d2c), GLOBAL(int, 0xa88d34));
      if (inside && !real_copy) { real_copy = (void *)AT(0x861fa0); mega->log("cut: hooks %d %d, the test reads %02x %02x %02x", change_call(0x72cc57, 0x861fa0, test_copy), change_call(0x72cf8b, 0x861fa0, test_copy), AT(0x72c66a)[0], AT(0x72c66a)[6], AT(0x72c66a)[7]); }
      for (k = 0; k < n && k < 6; k++) mega->log("cut:   %p has shape %p", close_[k], *(void **)(close_[k] + 0x110));
      if (inside) ((void (__cdecl *)(const float *, int))AT(SHATTER))(inside, 1);
      if (inside) mega->log("cut: the blast %lu ms, %u after it, the cut %lu ms", first, mid, GetTickCount() - start - first); }
    for (k = 0; k < n && k < 6; k++) mega->log("cut:   %p is now %02x", close_[k], close_[k][0x1c]);
    all = objects(GLOBAL(BYTE *, CURRENT_SCENE), TYPE_PIECE);
    if (inside) mega->log("cut: at %.0f %.0f %.0f, %d pieces there, %u before, %u after, %lu ms", inside[0], inside[1], inside[2], n, before, all ? all->count : 0, GetTickCount() - start);
}

/* The biggest clump of pieces: the piece with the most others within 60 m, and what those are. */
static void test_clump(BYTE *player)
{
    static float wait;
    static float was[3];
    static BYTE *kept;
    List *all = objects(*(BYTE **)(player + 0x610), TYPE_PIECE);
    unsigned i, j, n, most = 0, best = 0, told = 0;
    if ((wait += test_seconds) < 2 || !all) return;
    wait = 0;
    for (i = 0; i < all->count; i++) {
        for (n = j = 0; j < all->count; j++) n += apart(place_of(all->items[i]), place_of(all->items[j])) < 60;
        if (n > most) { most = n; best = i; }
    }
    if (!most) return;
    { float *at = place_of(all->items[best]); mega->log("clump: %u pieces, %u together at %.0f %.0f %.0f; the one from before moved %.1f", all->count, most, at[0], at[1], at[2], kept && is_listed(all, kept) ? apart(place_of(kept), was) : -1); kept = all->items[best]; memcpy(was, at, 12); }
    for (j = 0; j < all->count && told < 8; j++) if (apart(place_of(all->items[best]), place_of(all->items[j])) < 60) {
        BYTE *o = all->items[j]; const float *box = box_of(o), *at = place_of(o); char parts[200] = ""; unsigned q;
        for (q = 0; q < *(unsigned *)(o + 0x24) && q < 8; q++) snprintf(parts + strlen(parts), sizeof parts - strlen(parts), " %lx/%d", (*(DWORD **)(o + 0x20))[q] ? *(DWORD *)(*(DWORD **)(o + 0x20))[q] - (DWORD)base + 0x400000 : 0, (*(int ***)(o + 0x20))[q][2]);
        told++;
        mega->log("clump:   %p flags %08lx/%02x at %.0f %.0f %.0f size %.0f %.0f %.0f parts%s", o, *(DWORD *)(o + 0x10c), o[0x1c], at[0], at[1], at[2], box[3] - box[0], box[4] - box[1], box[5] - box[2], parts);
    }
    for (i = 0; i < COUNT(shields); i++) if (shields[i].object) { float *at = place_of(shields[i].object); mega->log("clump:   shield %p at %.0f %.0f %.0f, %.0f wide, flags %08lx", shields[i].object, at[0], at[1], at[2], shield_wide(i), *(DWORD *)(shields[i].object + 0x10c)); }
}

static void test_ball(BYTE *player)      /* only the ball, no enemies: does it break buildings, do pieces stick to it? */
{
    static BYTE *ball;
    static int frame;
    BYTE *scene = *(BYTE **)(player + 0x610);
    List *pieces = objects(scene, TYPE_PIECE);
    float m[16] = {0};
    unsigned i, near_it = 0;
    if (!test_ball_at[0] && !test_ball_at[1] && !test_ball_at[2]) { if (ball) drop_shield(scene, ball); ball = NULL; test_ball_wide = -1; return; }
    if (!ball && !(ball = make_shield(scene, closest_enemy(player), 0))) { if (frame++ % 100 == 0) mega->log("test: no ball"); return; }
    m[0] = m[5] = m[10] = test_ball_wide; m[15] = 1; memcpy(m + 12, test_ball_at, 12);
    place_object(ball, m);
    *(DWORD *)(ball + 0x10c) = (*(DWORD *)(ball + 0x10c) & ~0x1e) | test_mark;
    draw_late(ball);
    for (i = 0; pieces && i < pieces->count; i++) near_it += apart(place_of(pieces->items[i]), test_ball_at) < test_ball_wide * 1.3f;
    if (frame++ % 60 == 0) mega->log("test: ball %p flags %08lx, %u pieces in the city, %u at the ball", ball, *(DWORD *)(ball + 0x10c), pieces ? pieces->count : 0, near_it);
}

static void test_film(BYTE *player)
{
    static float eye[3], spot[3], turn, left;
    static int shot, star;
    float to[3] = {0}, want[3], room = 0, step, out, high;
    int i, k, n = 0, close_, plane;
    for (i = 0; i < COUNT(hunters); i++) if (can_fight(i) && hunters[i].kind != SHIP_KIND) { for (k = 0; k < 3; k++) to[k] += place_of(hunters[i].ufo)[k]; n++; }
    if (n) for (k = 0; k < 3; k++) to[k] /= n;
    else for (k = 0; k < 3; k++) to[k] = war.middle[k];
    for (i = 0; i < COUNT(hunters); i++) if (can_fight(i) && hunters[i].kind != SHIP_KIND) room = fmaxf(room, fminf(apart(to, place_of(hunters[i].ufo)), 500));
    close_ = shot & 1 && star >= 0 && can_fight(star);
    if ((left -= test_seconds) <= 0 || (shot & 1 && !close_ && left > 2)) {
        if (left > 0) left = 2;                         /* its fighter is gone: a little longer on the place */
        else {
            shot++;
            left = shot & 1 ? 7 : 18;
            turn += 1.3f;
            for (i = 0; i < COUNT(hunters) && !(hunters[i].ufo && hunters[i].kind == SHIP_KIND); i++) {}
            if (i < COUNT(hunters)) turn = atan2f(place_of(hunters[i].ufo)[2] - war.middle[2], place_of(hunters[i].ufo)[0] - war.middle[0]) + (shot / 2 & 1 ? 1.1f : -2.0f);      /* the Motherships to the sides, or their dark hulls fill the picture */
            star = -1;
            if (shot & 1) for (i = 0, k = rand() % COUNT(hunters); i < COUNT(hunters) && star < 0; i++) { int j = (i + k) % COUNT(hunters); if (can_fight(j) && hunters[j].kind != SHIP_KIND && hunters[j].kind != 9 && place_of(hunters[j].ufo)[1] > 90) star = j; }
            if (star < 0 && shot & 1) { shot++; left = 18; }
            memset(eye, 0, 12);
        }
        close_ = shot & 1 && star >= 0 && can_fight(star);
    }
    if (close_) memcpy(to, place_of(hunters[star].ufo), 12);
    else if (shot & 1) memcpy(to, spot, 12);
    turn += test_seconds * (shot & 1 ? 0.1f : 0.06f);
    out = shot & 1 ? 70 + hunters[star >= 0 ? star : 0].half * 4 : 200 + room * 0.75f;
    high = shot & 1 ? 30 : 110;
    want[0] = to[0] + cosf(turn) * out; want[1] = to[1] + high; want[2] = to[2] + sinf(turn) * out;
    if (do_height(want) < 90) want[1] += 90 - do_height(want);
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].kind == SHIP_KIND && ships[i].points) for (n = 0; n < 12 && from_hull(i, want, &plane) < 70; n++) want[1] -= want[1] > 200 ? 40 : -90;     /* not inside a Mothership */
    if (!eye[0] && !eye[2]) { memcpy(eye, want, 12); memcpy(spot, to, 12); }
    step = 1 - expf(-1.6f * test_seconds);
    for (k = 0; k < 3; k++) { eye[k] += (want[k] - eye[k]) * step; spot[k] += (to[k] - spot[k]) * (1 - expf(-3 * test_seconds)); }
    move_player(player, eye);
    for (k = 0; k < 3; k++) link.look[k] = spot[k] - eye[k];
    make_unit(link.look);
}

static void test_aim(BYTE *player)
{
    const float *look = (float *)(player + LOOKS_AT), *side = look + 3, *at = (float *)(player + 0x194), *spot;
    float way[3], off[2];
    BYTE *dots[16], *dot_at = NULL;
    int i = closest_hunter(player), k, n;
    memcpy(test_side, side, 12);
    if (link.calm) { for (k = 0; k < COUNT(hunters); k++) hunters[k].time = 0; message_until = 0; }
    if (link.cut[0] > 0) {
        int i, g, k;
        for (i = 0; i < COUNT(ships); i++) for (g = 0; g <= SHIP_LASERS && link.cut[0] > 0; g++) {       /* the last one is for a laser walker */
            const int walks = g == SHIP_LASERS;
            int foe = walks ? hunters[i].foe : ships[i].gun[g].foe;
            float way[3], to[3];
            if (walks && !hunters[i].ufo) continue;
            if (!((walks ? hunters[i].firing : ships[i].gun[g].firing) > 0) || !(walks ? hunters[i].slices : ships[i].gun[g].slices) || foe < 0 || !hunters[foe].ufo || !hunters[foe].team || hunters[foe].kind == SHIP_KIND) continue;
            link.victim = hunters[foe].ufo;
            for (k = 0; k < 3; k++) way[k] = place_of(link.victim)[k] - (walks ? hunters[i].place[k] : ships[i].gun[g].at[k]);
            way[1] = 0;
            if (!make_unit(way)) continue;
            to[0] = place_of(link.victim)[0] - way[2] * link.cut[0]; to[2] = place_of(link.victim)[2] + way[0] * link.cut[0];       /* from the side of the ray */
            to[1] = fmaxf(place_of(link.victim)[1] + link.cut[1], 40);
            for (k = 0, n = 0; k < COUNT(hunters); k++) if (hunters[k].ufo && hunters[k].kind == SHIP_KIND) { const float *box = box_of(hunters[k].ufo); n |= to[0] > box[0] - 90 && to[0] < box[3] + 90 && to[1] > box[1] - 60 && to[1] < box[4] + 60 && to[2] > box[2] - 90 && to[2] < box[5] + 90; }
            if (n || do_height(to) < 60) continue;                  /* not inside a Mothership, nor between the houses */
            link.seen = -1;
            link.late = walks ? hunters[i].end : ships[i].gun[g].end; link.lasts = walks ? &hunters[i].firing : &ships[i].gun[g].firing; link.held = 110;
            move_player(player, to);
            link.cut[0] = 0;
            link.aim = 4;
            mega->log("test: watching a %s that's about to be cut", enemies[hunters[foe].kind].name);
        }
    }
    do_crash = test_landing;
    if (link.aim == 6) test_film(player);
    if (test_ball_wide > 0) test_ball(player);
    if (war.on || test_ball_wide < 0) test_clump(player);
    if (link.aim == 5) {
        int i;
        float to[3];
        for (i = 0; i < COUNT(hunters) && !(hunters[i].ufo && hunters[i].boss); i++) {}
        if (i < COUNT(hunters)) memcpy(link.was, place_of(hunters[i].ufo), 12);
        for (k = 0; k < 3; k++) { to[k] = link.was[k] + link.off_boss[k]; link.look[k] = -link.off_boss[k]; }
        if (do_height(to) > 5) move_player(player, to);
        make_unit(link.look);
    }
    if (link.aim == 4 && link.held > 0) {   /* the ray misses it until the camera is still */
        int i;
        for (i = 0; i < COUNT(hunters) && hunters[i].ufo != link.victim; i++) {}
        if (i < COUNT(hunters) && --link.held) { hunters[i].hp = fmaxf(hunters[i].hp, 60); *link.lasts = SHIP_LASTS; memcpy(link.late, place_of(link.victim), 12); link.late[1] += 20 + link.held * 0.7f; }
        else link.held = 0;
    }
    if (link.aim == 4) {                    /* on it, and then on its halves */
        int i;
        float to[3], best = 80;
        if (link.victim && is_listed(enemies_here(player), link.victim)) memcpy(link.was, place_of(link.victim), 12);
        else if (link.victim) {
            for (i = 0; i < COUNT(halves); i++) if (halves[i].parts && halves[i].seconds < 0.3f && apart(halves[i].middle, link.was) < best) { best = apart(halves[i].middle, link.was); link.seen = i; }
            link.victim = NULL;
        }
        if (link.seen >= 0 && halves[link.seen].parts) for (k = 0; k < 3; k++) link.was[k] = halves[link.seen].middle[k] + halves[link.seen].move[k];
        for (k = 0; k < 3; k++) to[k] = link.was[k] - at[k];
        make_unit(to);
        memcpy(link.look, to, 12);
    }
    if (link.watch[0] > 0) {
        int i, g, k;
        for (i = 0; i < COUNT(ships); i++) for (g = 0; g < SHIP_LASERS && link.watch[0] > 0; g++) if (ships[i].gun[g].firing > 0 && ships[i].gun[g].slices && ships[i].gun[g].time < 0.2f && do_height(ships[i].gun[g].line) > link.watch[2]) {
            const float *line = ships[i].gun[g].line;
            float middle[3], way[3], to[3];
            for (k = 0; k < 3; k++) { middle[k] = (line[k] + line[3 + k]) / 2; way[k] = -ships[i].gun[g].at[k]; }
            way[1] = 0;
            if (!make_unit(way)) continue;
            {                                       /* from where nothing is in between */
                float out[3];
                unsigned house[4];
                int a, j, clear = 0;
                for (a = 0; a < 16 && !clear; a++) {
                    turn(out, way, (float[3]){-way[2], 0, way[0]}, (a & 1 ? -1 : 1) * (15 + a / 2 * 13));
                    for (k = 0; k < 3; k++) to[k] = middle[k] + (k == 1 ? link.watch[1] : out[k] * link.watch[0]);
                    for (j = 0, clear = 1; j <= 24 && clear; j++) {
                        float spot[4], part = j / 24.0f;
                        for (k = 0; k < 3; k++) spot[k] = to[k] + (middle[k] - to[k]) * part;
                        if (apart(spot, middle) < 45) break;
                        spot[3] = 14;
                        clear = !do_buildings(spot, house, COUNT(house));
                    }
                }
                if (!clear) continue;
            }
            for (k = 0; k < 3; k++) way[k] = middle[k] - to[k];
            make_unit(way);
            move_player(player, to);
            memcpy(link.look, way, 12);
            link.aim = 2;
            link.watch[0] = 0;
            mega->log("test: watching a cut at %.0f %.0f %.0f", middle[0], middle[1], middle[2]);
        }
    }
    if (link.aim >= 2) {
        memcpy(way, link.look, 12);
        if (link.aim == 3) {            /* 3 is any enemy, by its middle, and stays on where it was while there is none */
            BYTE *ufo = closest_enemy(player);
            if (ufo) { const float *box = box_of(ufo); for (k = 0; k < 3; k++) link.look[k] = way[k] = (box[k] + box[k + 3]) / 2 - at[k]; }
        }
        if (link.beside) {
            float all = sqrtf(dot(way, way));
            for (k = 0; k < 3; k++) way[k] = way[k] / all + side[k] * tanf(link.beside * 0.01745329f);
        }
        if (link.sweeps > 0) {
            float all = sqrtf(dot(way, way)), part = (link.sweep / link.sweeps * 2 - 1) * (link.aim == 3 ? 0.25f : 0.42f);
            for (k = 0; k < 3; k++) way[k] = way[k] / all + link.across[k] * part;
            if ((link.sweep += test_seconds) >= link.sweeps) link.sweeps = 0;
        }
    } else {
        if (i < 0) return;
        n = find_dots(hunters[i].ufo, dots, COUNT(dots), 0, 0);         /* one that's destroyed has no object any more */
        for (k = 0; k < n; k++) if (!dot_at || dots[k] == hunters[i].dot) dot_at = dots[k];
        spot = dot_at ? NULL : place_of(hunters[i].ufo);
        if (spot) for (k = 0; k < 3; k++) way[k] = spot[k] - at[k];
        else {
            const float *box = box_of(*(BYTE **)(dot_at + DOT_OBJECT));
            for (k = 0; k < 3; k++) way[k] = (box[k] + box[k + 3]) / 2 - at[k];
        }
    }
    if (!make_unit(way)) return;
    /* sideways goes round the world's up, and he can also hang upside down, so where he's heading comes from his side */
    if (player[IN_SPACE]) {             /* no up there */
        const float *up = look + 6;
        off[0] = asinf(fmaxf(-1, fminf(1, dot(way, side)))); off[1] = asinf(fmaxf(-1, fminf(1, dot(way, up))));
        if (dot(way, look) < 0) off[0] = off[0] < 0 ? -1.5f : 1.5f;
    } else {
    off[0] = remainderf(atan2f(way[0], way[2]) - atan2f(-side[2], side[0]), 6.2831853f);
    off[1] = remainderf(asinf(fmaxf(-1, fminf(1, way[1]))) - atan2f(look[1], (look[2] * side[0] - look[0] * side[2]) / (sqrtf(side[0] * side[0] + side[2] * side[2]) + 1e-6f)), 6.2831853f);
    }
    for (k = 0; k < 2; k++) {
        link.off[k] = off[k];
        moved_pointer[k] = (int)((k ? -1 : 1) * fmaxf(-0.5f, fminf(0.5f, off[k])) * 250);
        if (abs(moved_pointer[k]) < 2) moved_pointer[k] = fabsf(off[k]) < 0.0015f ? 0 : (off[k] > 0) == !k ? 2 : -2;     /* the game ignores 1 */
    }
}

static void test_before(BYTE *player, float seconds)
{
    BYTE *input = GLOBAL(BYTE *, INPUT), *mouse = input ? *(BYTE **)(input + 0x40) : NULL;
    float *at = (float *)(player + 0x194), to[3];
    int k, i;
    link.frames++;
    step_seconds = seconds; all_seconds += seconds;
    if (!(seconds > 0)) return;
    if (link.flies > 0) { link.flies -= seconds; for (k = 0; k < 3; k++) to[k] = at[k] + link.fly[k] * seconds; move_player(player, to); }
    if (link.sides > 0 && (i = closest_hunter(player)) >= 0) {
        const float *p = place_of(hunters[i].ufo);
        float way[3] = {at[2] - p[2], 0, p[0] - at[0]};
        link.sides -= seconds;
        if (make_unit(way)) { for (k = 0; k < 3; k++) to[k] = at[k] + way[k] * link.side * seconds; move_player(player, to); }
    }
    test_seconds = seconds;
    if (test_watch > 0) {
        static float next;
        const float *at = (float *)(player + 0x194);
        if ((next -= seconds) <= 0) { next = 0.1f; mega->log("test: place %.3f %.3f %.3f, near %s, space %d, scene %p", at[0], at[1], at[2], planet_name(*(BYTE **)(player + 0x614)), player[IN_SPACE], (void *)*(BYTE **)(player + PLAYER_SCENE)); }
        test_watch -= seconds;
    }
    if (link.aim || link.cut[0] > 0) test_aim(player);
    if (test_held && input && *(BYTE **)(input + 0x2d8)) {
        BYTE *keys = *(BYTE **)(input + 0x2d8);
        keys[test_held] = test_holds > 0 ? 0x80 : 0x10;
        if (test_holds <= 0) test_held = 0;
        test_holds -= seconds;
    }
    for (k = 0; mouse && k < 2; k++) {
        if (link.hold[k] <= 0) { if (link.was_held[k]) mouse[0xc + k] = link.was_held[k] = 0; continue; }     /* the game doesn't clear it behind other windows */
        link.was_held[k] = 1;
        link.hold[k] -= seconds;
        mouse[0xc + k] = 0x80;
        if (link.hold[k] <= 0) mouse[0xc + k] = 0x10;       /* let go just now */
    }
}

static void test_frame(void)
{
    static DWORD last;
    DWORD now = GetTickCount();
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    if (!last) last = now;
    test_read();
    test_do(player, fminf((now - last) / 1000.0f, 0.2f));
    test_live(player);
    last = now;
}

static void test_item(BYTE *item) { link.item = item; }

/* Where a crash happens, also outside a trip. */
static LONG CALLBACK __attribute__((force_align_arg_pointer)) test_crash(EXCEPTION_POINTERS *what)
{
    static int told;
    const CONTEXT *c = what->ContextRecord;
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    MEMORY_BASIC_INFORMATION in;
    char name[MAX_PATH] = "nowhere";
    if (what->ExceptionRecord->ExceptionCode < 0xc0000000 || told++ > 9) return EXCEPTION_CONTINUE_SEARCH;
    if (VirtualQuery((void *)c->Eip, &in, sizeof in) && in.AllocationBase) GetModuleFileNameA(in.AllocationBase, name, sizeof name);
    else in.AllocationBase = 0;
    mega->log("test: fault %lx at %lx, %lx into %s, esp %lx", what->ExceptionRecord->ExceptionCode, c->Eip, c->Eip - (DWORD)in.AllocationBase, name, c->Esp);
    mega->log("test: CRASH %lx touching %x, eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx ebp %lx", what->ExceptionRecord->ExceptionCode, (unsigned)what->ExceptionRecord->ExceptionInformation[1], c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp);
    if (VirtualQuery((void *)c->Esp, &in, sizeof in)) log_place("test: the crash", c, (DWORD *)c->Esp, min(0x1800, (DWORD)in.BaseAddress + in.RegionSize - c->Esp));
    if (player && told < 3) test_scenes("at the crash");
    if (player) mega->log("test: scene %p, nearest %p, going to %p, in space %d", *(void **)(player + 0x610), *(void **)(player + NEAR_PLANET), *(void **)(player + GOING_TO), player[IN_SPACE]);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void test_ends(void) { mega->log("test: the game closes the normal way"); }

static BOOL WINAPI test_terminate(HANDLE process, UINT code)
{
    mega->log("test: something ends process %p with %x, from %p", (void *)process, code, __builtin_return_address(0));
    return TerminateProcess(process, code);
}

static void test_watch_end(void)            /* the game's own calls to TerminateProcess */
{
    BYTE *header = base + *(DWORD *)(base + 0x3c);
    IMAGE_IMPORT_DESCRIPTOR *from = (void *)(base + *(DWORD *)(header + 0x80));
    void *real = (void *)GetProcAddress(GetModuleHandleA("kernel32"), "TerminateProcess");
    DWORD old;
    for (; from->FirstThunk; from++) {
        void **slot = (void **)(base + from->FirstThunk);
        for (; *slot; slot++) if (*slot == real && VirtualProtect(slot, 4, PAGE_READWRITE, &old)) { *slot = (void *)test_terminate; VirtualProtect(slot, 4, old, &old); mega->log("test: watching for the end"); }
    }
}

static void test_start(void)
{
    atexit(test_ends);
    test_api = *mega; real_pressed = mega->key_pressed; test_api.key_pressed = test_pressed; mega = &test_api;
    is_letting_go = test_middle_held;
    test_watch_end();
    static const BYTE yes[] = {0xb0, 1, 0xc3};          /* the window counts as in front, so the game goes on behind other ones */
    DWORD old;
    BYTE *code = AT(IN_FRONT);
    if (code[0] == 0x83 && code[1] == 0xec && VirtualProtect(code, sizeof yes, PAGE_EXECUTE_READWRITE, &old)) { memcpy(code, yes, sizeof yes); VirtualProtect(code, sizeof yes, old, &old); }
    AddVectoredExceptionHandler(1, test_crash);
    if (!change_call(ASKS_POINTER, ASK_POINTER, test_pointer)) mega->log("test: aiming doesn't work");
    if (code[0] != 0xb0) mega->log("test: the game stops behind other windows");
    mega->log("test: THIS IS THE BUILD FOR TESTING, it does what Mods\\test_do.txt says");
}
