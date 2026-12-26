/* Villain Sandbox for MegaLoader. Written fresh; uses nothing from the old
 * Lua mod or the game's own mod system.
 *
 * Play it in the game's own Free Mode, which already has every power and no
 * casualty limit. The mod unlocks that menu entry while it is loaded.
 *
 * The addresses below belong to one exact MegatonRainfall.exe. mod_start
 * checks for it and refuses to run on any other. */
#include <windows.h>
#include <stdarg.h>
#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "megaloader.h"

static const MegaApi *mega;

/* ------------------------------------------------------- inside the game */
static BYTE *base;                  /* where Windows put the game this time */
#define AT(address) (base + ((address) - 0x400000))
#define GLOBAL(type, address) (*(type *)AT(address))

#define PLAYER_UPDATE_SLOT 0xa06ed0     /* CPlayer's table of functions, entry 5 */
#define PLAYER_UPDATE      0x5aff40
#define POWER_RELOADS      0xa73008     /* float[3]: seconds for the megaton, heat vision and paralyze, all normally 45 */
#define FREE_UNLOCKED      0xa88dd1     /* byte: Free Mode can be chosen */
#define FREE_MODE          0xa88dc6     /* byte: playing Free Mode */
#define PLAYER             0xa88db4
#define GAME               0xa947f4     /* +0x7c: the outermost scene */
#define EMPTY_TEXT         0xa9e378

#define TYPE_UFO           0xa88d0c     /* each holds the number of an object type */
#define TYPE_TITLE         0xa88c04     /* CGameTitle: only in the main menu */
#define TYPE_BOMB          0xa88d18
#define TYPE_GRAVITY_BOMB  0xa88d08
#define TYPE_DRILL_BOMB    0xa88d04
#define TYPE_SUBSCENE      0xa73788

#define DEFEATS 0xa88db8               /* int: times the casualties ended a game */

#define CASUALTIES_COUNT 0x722          /* CPlayer, byte: 0 turns the casualty limit off */
#define PLANET_HOLD 30.0f               /* held longer than this and fired straight down, it breaks the Earth */
#define BLAST_ENDS 0x3c8                /* world manager: game time when the last big blast is over */
#define RESTART_IN 0x3c4                /* world manager: seconds until the game restarts, or -1 */
#define GAME_TIME 0x268                 /* the game: seconds, as used for blasts */
#define HOLD 0xccc                      /* CPlayer: seconds the shot has been held */
#define RELOAD_LEFT 0xcd0               /* CPlayer: float[3], seconds until each power is ready again */
#define FULL_HOLD 1.5f                  /* held longer than this, it's a megaton */

typedef struct { BYTE **items; unsigned count; } List;
typedef struct { char *text; int length, room; } Text;
typedef struct { Text name; char *data; unsigned length; int position; } Reader;
typedef struct Command { void **functions; } Command;

static List *objects(BYTE *scene, unsigned type_address)
{
    int type = GLOBAL(int, type_address);
    List **lists = *(List ***)(scene + 0x1c);
    return type < 0 || !lists ? NULL : lists[type];
}

/* Runs commands written the way the game's own mission files are. */
static void run(const char *commands)
{
    typedef void (__thiscall *OpenFn)(Reader *, const char *, unsigned, const char *);
    typedef void (__thiscall *SkipFn)(Reader *, int);
    typedef Command **(__cdecl *ParserFn)(void);
    typedef void (__thiscall *ParseFn)(void *, Reader *, Text *, Command **);
    typedef void (__thiscall *ExecuteFn)(Command *);
    typedef void *(__thiscall *DeleteFn)(Command *, int);
    typedef void (__cdecl *FreeFn)(void *);
    char *empty = (char *)AT(EMPTY_TEXT);
    Reader reader = {{empty, 1, 1}, NULL, 0, -1};
    Text word = {empty, 1, 1};
    Command *list[16];
    int count = 0, i;

    ((OpenFn)AT(0x82f9b0))(&reader, commands, strlen(commands), NULL);
    while (count < 16) {
        void *parser;
        ((SkipFn)AT(0x82f530))(&reader, 0);
        if (reader.position == -1 || (unsigned)reader.position >= reader.length || !reader.data[reader.position]) break;
        list[count] = NULL;
        parser = ((ParserFn)AT(0x59afd0))();
        ((ParseFn)(*(void ***)parser)[0])(parser, &reader, &word, &list[count]);
        count++;
    }
    for (i = 0; i < count; i++) {
        if (!list[i]) continue;
        ((ExecuteFn)list[i]->functions[1])(list[i]);
        ((DeleteFn)list[i]->functions[0])(list[i], 1);
    }
    if (word.text && word.text != empty) ((FreeFn)AT(0x9198e8))(word.text);
    if (reader.name.text && reader.name.text != empty) ((FreeFn)AT(0x9198e8))(reader.name.text);
    if (reader.data) GLOBAL(FreeFn, 0x9ea2cc)(reader.data);
}

/* The world is scenes inside scenes. Enemies can be in any of them. */
static BYTE *first_scene(void)
{
    BYTE *game = GLOBAL(BYTE *, GAME);
    return game ? *(BYTE **)(game + 0x7c) : NULL;
}

static BYTE *inner_scene(BYTE *scene)
{
    List *list = objects(scene, TYPE_SUBSCENE);
    return list && list->count ? *(BYTE **)(list->items[0] + 0x190) : NULL;
}

static int count_everywhere(unsigned type)
{
    BYTE *scene;
    int total = 0, depth = 0;
    for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, type);
        if (list) total += list->count;
    }
    return total;
}

/* Marks an object as finished and queues it for removal, as the game does. */
typedef char (__thiscall *RemoveFn)(BYTE *, int, unsigned);
static int remove_everywhere(unsigned type)
{
    BYTE *scene;
    int removed = 0, depth = 0;
    for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, type);
        unsigned i;
        for (i = 0; list && i < list->count; i++) {
            BYTE *object = list->items[i];
            if (object[0x1c] & 8) continue;             /* already going */
            object[0x1c] |= 8;
            ((RemoveFn)AT(0x873db0))(scene, GLOBAL(int, type), i);
            removed++;
        }
    }
    return removed;
}

/* --------------------------------------------------------------- settings */
static const float speeds[] = {0.25f, 0.5f, 1, 2, 3, 5, 10, 50};
static const float reloads[] = {0.1f, 1, 2, 5, 10, 20, 45, 90};
#define COUNT(list) ((int)(sizeof(list) / sizeof *(list)))
static const char *const powers[] = {"Megaton", "Heat vision", "Paralyze"};
/* all start at the game's normal values */
static int speed = 2, reload[COUNT(powers)] = {6, 6, 6};

static const struct { const char *name, *parts; } enemies[] = {
    {"Sweep ray", "component \"ufo_sweep_ray\""},
    {"Shooter", "component \"ufo_shoot\""},
    {"Morpher", "component \"ufo_morpher\""},
    {"Chameleon", "component \"ufo_chameleon\""},
    {"Saw", "component \"ufo_saw\""},
    {"Dasher", "component \"ufo_dash\""},
    {"Drill", "component \"ufo_drill\""},
    {"Crown", "component \"ufo_crown\""},
    {"Magnet", "component \"ufo_magnet\""},
    {"Burger", "component \"ufo_burguer\""},
    {"Drop", "component \"ufo_drop\""},
    {"Spike", "component \"ufo_spike\""},
    {"Wrecking ball", "component \"ufo_wrecking_ball\""},
    {"Delusion", "component \"ufo_delusion\" { delusions 5 }"},
    {"Disintegrator", "component \"ufo_disintegrator\""},
    {"Bomber", "bool invulnerable yes component \"ufo_bombs\" { bombs_to_launch 2 }"},
    {"Spider", "component \"ufo_spider\""},
    {"Butcher", "component \"ufo_butcher\""},
    {"Mothership", "component \"ufo_mothership\" component \"ufo_runes\" { bool complex no }"},
};
#define WAVE 5
static int enemy;

/* Keys, as DirectInput numbers */
enum { PAD0 = 0x52, PAD_DOT = 0x53, PAD7 = 0x47, PAD8 = 0x48, PAD9 = 0x49, PAD5 = 0x4C, PAD1 = 0x4F, PAD3 = 0x51, PAD6 = 0x4D, KEY_K = 0x25,
       UP = 0xC8, DOWN = 0xD0, LEFT = 0xCB, RIGHT = 0xCD, ENTER = 0x1C, PAD_ENTER = 0x9C, BACKSPACE = 0x0E };
static const BYTE own_keys[] = {PAD0, PAD_DOT, PAD7, PAD8, PAD9, PAD5, KEY_K, PAD1, PAD3, PAD6};
static const BYTE menu_keys[] = {UP, DOWN, LEFT, RIGHT};     /* the mod's only while its menu is open */
enum { ROW_SPEED, ROW_RELOADS, ROW_SHOTS = ROW_RELOADS + COUNT(powers), ROW_SPREAD, ROW_CUT, ROW_SLICE, ROW_ENEMY, ROW_TWEAKED, ROW_WAR, ROW_UNSEEN, ROW_LANDING, ROW_GOALS, ROW_DAILY, ROW_STATS, ROWS };
/* The simple blast, megaton and heat vision: how many at once, and the degrees between two of them. */
static const int shot_counts[] = {1, 2, 3, 4, 5, 7, 9};
static const float spreads[] = {1, 2, 3, 5, 10, 15, 20, 30};
static int shots, spread = 3;
static const int off_on[] = {0, 1};
static int cut_planets;                 /* heat vision cuts planets and stars in half */
static int cut_enemies;                 /* and enemies. Not in Roguelike */
static int row;
/* A war between enemies, in Free Mode. These are the kinds that can fight: the Spider never comes out, and the Mothership
 * is a boss that a team can have besides. */
static const int war_kinds[] = {5, 4, 1, 0, 7, 13, 12, 11, 8, 9, 2, 3, 15, 10, 6, 17, 14};       /* in enemies[] */
static const int war_sizes[] = {1, 3, 5, 10, 20, 50};
static int war_team[2] = {1, 2}, war_size = 2;
#define SHIP_KIND        18
static const int ship_teams[] = {0, 1, 2, 3};               /* a bit for each team */
static const char *const ship_names[] = {"nobody", "red team", "blue team", "both teams"};
static int tweaked = 1;                 /* a Mothership you spawn has these weapons too, and not the one of the game that takes a city at once */
static int next_raider = -1;            /* the one in hunters[] that launches what's made now */
static const int war_helpers[] = {0, 1, 2, 3};
static int war_burgers;               /* so many of them help each team, in war_helpers */
static int war_ships, war_launches = 2;                     /* in war_sizes */
static int landing = 1, goals, dailies = 1;   /* the shockwave when you hit the ground fast, villain goals, and the goal of the day */
static int unseen, seen_before;         /* no enemy fires at you or fights you */
static struct { int on, to_come[2], alive[2], next, begun, ships, to_launch[2], launches, open, endless, met, crowd, used[2], small[2]; BYTE line[2][240]; float launch_wait[2], more_wait[2], ship_wait, lost; int asked; float middle[3], ahead[3], wait, over, time; } war;       /* next: the team of the one that's being made */
static const char *const teams[] = {"Red", "Blue"};

/* ----------------------------------------------------------------- cities */
/* The game's own list of every city, in its memory: City *, count */
#define CITIES        0xa88de8
typedef struct { char *name; int length, room, people; double longitude, latitude; BYTE flags; } City;

/* "santiago de cuba" -> "Santiago de Cuba". The game ends the second of two equal names with _ */
static char *nice_name(const char *name, char *out)
{
    static const char *const small[] = {"de", "da", "do", "dos", "das", "del", "di", "es", "na", "of"};
    const char *start = name;
    int i;
    for (; *name; name++) {
        int first = name == start || name[-1] == ' ' || name[-1] == '-', length = (int)strcspn(name, " -_");
        if (*name == '_') continue;
        if (first && name != start)
            for (i = 0; i < COUNT(small); i++) if ((int)strlen(small[i]) == length && !strncmp(name, small[i], length)) first = 0;
        *out++ = first && *name >= 'a' && *name <= 'z' ? *name - 32 : *name;
    }
    *out = 0;
    return out;
}

static int more_people(const void *a, const void *b)
{
    const City *one = *(const City *const *)a, *two = *(const City *const *)b;
    return (two->people > one->people) - (two->people < one->people);
}

/* Written out once as lines, biggest first: name in the game|name to show| */
static const char *city_lines(void)
{
    static char *lines;
    const City *list = GLOBAL(const City *, CITIES), **order;
    unsigned count = GLOBAL(unsigned, CITIES + 4), i, n = 0;
    size_t size = 1;
    char *out;
    if (lines) return lines;
    if (!list || !count || count > 1000000 || !(order = malloc(count * sizeof *order))) return "";
    for (i = 0; i < count; i++) {
        size_t length = list[i].name ? strlen(list[i].name) : 0;
        if (!length || length > 100 || strpbrk(list[i].name, "|\n")) continue;
        order[n++] = &list[i];
        size += 2 * length + 3;
    }
    qsort(order, n, sizeof *order, more_people);
    if ((out = malloc(size)) != NULL) {
        lines = out;
        for (i = 0; i < n; i++) {
            strcpy(out, order[i]->name);
            out += strlen(out);
            *out++ = '|';
            out = nice_name(order[i]->name, out);
            *out++ = '|'; *out++ = '\n';
        }
        *out = 0;
        mega->log("the game knows %u cities", n);
    }
    free(order);
    return lines ? lines : "";
}

/* Planets and moons, in the same form as the cities; @ marks them. The first part is the game's
 * name, the last how big it is in thousands of km. */
#define GALAXY "@@galaxy"      /* a new one every time */
#define ANY_PLANET "@@planet"  /* this too */
#define ANY_RINGED "@@ringed"  /* one with rings */
#define ANY_CITY "@@city"      /* one of the biggest ones, most of the others are villages */
#define BIG_CITIES 1000
static const char planet_data[] =
    GALAXY "|Random galaxy|\n"
    ANY_PLANET "|Random planet|\n"
    ANY_RINGED "|Random ringed planet|\n"
    ANY_CITY "|Random city|\n"
    "@sun_sun|Sun|star|86\n@mercury|Mercury|planet|2.44\n@venus|Venus|planet|6.052\n@earth|Earth|planet|6.371\n@moon|Moon|moon|1.738\n@mars|Mars|planet|3.39\n"
    "@jupiter|Jupiter|planet|69.911\n@saturn|Saturn|planet|58.232\n@uranus|Uranus|planet|25.362\n@neptune|Neptune|planet|24.622\n"
    "@fobos|Phobos|moon|0.222\n@deimos|Deimos|moon|0.126\n@io|Io|moon|3.643\n@europa|Europa|moon|3.122\n@ganimedes|Ganymede|moon|5.262\n@calisto|Callisto|moon|4.821\n"
    "@encelado|Enceladus|moon|0.499\n@tetis|Tethys|moon|1.046\n@dione|Dione|moon|1.118\n@rea|Rhea|moon|1.528\n@titan|Titan|moon|5.15\n@japeto|Iapetus|moon|1.436\n"
    "@ariel|Ariel|moon|1.158\n@umbriel|Umbriel|moon|1.169\n@titania|Titania|moon|1.577\n@oberon|Oberon|moon|1.522\n@triton|Triton|moon|2.707\n";

#define SHOWN 14
#define MAX_TYPED 30
static const char letters[] =                       /* indexed by key number */
    "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "qwertyuiop\0\0\0\0as" "dfghjkl\0\0\0\0\0zxcv" "bnm\0\0\0\0\0\0 ";
static char typed[MAX_TYPED + 1];
static const char *found[SHOWN];
static int found_count, choice;

/* Compares ignoring case, spaces and punctuation. 2 same, 1 starts with, 0 no;
 * -1 when it only appears later in the name. */
static int matches(const char *city, const char *want)
{
    char plain[128];
    int n = 0;
    size_t length = strlen(want);
    for (; *city && *city != '|' && n < 127; city++) {
        char c = *city | 32;
        if (c >= 'a' && c <= 'z') plain[n++] = c;
    }
    plain[n] = 0;
    if (strncmp(plain, want, length) == 0) return plain[length] ? 1 : 2;
    return strstr(plain, want) ? -1 : 0;
}

static void search(void)
{
    const char *exact[SHOWN], *starts[SHOWN], *inside[SHOWN], *line;
    int e = 0, s = 0, n = 0, i, list;
    char want[MAX_TYPED + 1], *w = want;
    for (i = 0; typed[i]; i++) if (typed[i] != ' ') *w++ = typed[i];
    *w = 0;
    for (list = 0; list < 2; list++) for (line = list ? city_lines() : planet_data; *line; line = strchr(line, '\n') + 1) {
        int m = matches(list ? line : strchr(line, '|') + 1, want);
        if (m == 2 && e < SHOWN) exact[e++] = line;
        else if (m == 1 && s < SHOWN) starts[s++] = line;
        else if (m == -1 && n < SHOWN) inside[n++] = line;
    }
    found_count = choice = 0;
    for (i = 0; i < e && found_count < SHOWN; i++) found[found_count++] = exact[i];
    for (i = 0; i < s && found_count < SHOWN; i++) found[found_count++] = starts[i];
    for (i = 0; i < n && found_count < SHOWN; i++) found[found_count++] = inside[i];
}

/* Copies one of the three parts of a city's line. */
static const char *part(const char *line, int which, char *out, size_t size)
{
    size_t n = 0;
    while (which--) line = strchr(line, '|') + 1;
    while (*line != '|' && *line != '\n' && n + 1 < size) out[n++] = *line++;
    out[n] = 0;
    return out;
}

/* ------------------------------------------------- jobs for the game thread */
/* Keys only leave requests here; the player update below carries them out, at
 * the moment the game itself runs mission commands. */
static volatile int want_spawn, want_clear;
static char want_city[128];
static volatile DWORD last_update;      /* when the player last moved on */
static volatile int enemy_count;
static DWORD message_until, clear_check, fight_check;
static int fighting;
static char message[160];

static int in_free_mode(void);
static int quiet;                       /* what the mod breaks itself, like with an enemy that falls down, earns nothing */
#define HEALTH_FULL      100.0f
#define HEALTH_RESTS     6.0f           /* s after a hit, then it grows back */
#define HEALTH_GROWS     10.0f          /* a second */
#define BEATEN_LASTS     1.6f           /* s of white */
static struct { float left, calm, beaten, safe, shield; } health = {HEALTH_FULL, 0, 0, 0, 0};       /* shield: s until it blocks again */
#define SHIELD_SAFE      0.7f           /* s that nothing hurts after it blocked something */
#define CALM_BELOW       0.35f          /* of the full health, for the slow motion */
#define FIELD_REACH      400.0f         /* m, of the slow field */
#define INTEREST_MOST    2000
#define CHANCE_SAFE      2.0f           /* s that nothing hurts after a second chance */

/* ---- destruction points, and Roguelike: the same Free Mode, but you start with the game's own powers and buy better ones with
 * the points. Nothing of it is saved. When they beat you it's all gone and you start again. What you picked for the sandbox
 * waits until you're back there. */
static void say(const char *format, ...);
static void cross(float *out, const float *a, const float *b);
static DWORD megaton_until;             /* one was fired a moment ago */
enum { HIT_BUILDING, HIT_ENEMY, HIT_WALKER, HIT_BOSS, HIT_PLANET, HIT_STAR, HIT_GALAXY, HIT_KINDS };
static const struct { const char *one, *many; int points; } destroyed[HIT_KINDS] = {
    {"building hit", "buildings hit", 10}, {"enemy", "enemies", 100}, {"laser walker", "laser walkers", 300}, {"boss", "bosses", 1000},
    {"planet", "planets", 2000}, {"star", "stars", 5000}, {"galaxy", "galaxies", 20000}};
static struct { int points, all, count[HIT_KINDS], kind, many; DWORD until; } score;     /* all is without what you spent. The last three are the line that shows up for a moment */

enum { BUY_UNLOCK, BUY_CHARGE, BUY_MEGATON, BUY_HEAT, BUY_PARALYZE, BUY_SHOTS, BUY_HEALTH, BUY_SMASH, BUY_KILL_HEAL, BUY_ARMOR, BUY_REST, BUY_JUMP, BUY_POINTS, BUY_CHANCE,
    BUY_CURVE, BUY_POISON, BUY_FAST, BUY_SHIELD, BUY_SLOW, BUY_CALM, BUY_INTEREST, SHOP };
#define SHOP_STEPS 5
static const struct { const char *name, *about, *step[SHOP_STEPS]; int cost[SHOP_STEPS], gives[SHOP_STEPS]; } shop[SHOP] = {
    {"Megaton", "Your biggest blast. It flattens a big part of the city", {"locked", "yes"}, {0, 25000}, {0, 1}},      /* one of them flattens a good part of the city */
    {"Megaton charge speed", "The megaton charges up faster", {"x1", "x2", "x3", "x5", "x10"}, {0, 500, 1500, 4000, 10000}, {2, 3, 4, 5, 6}},           /* gives: the place in the list of the sandbox */
    {"Megaton cooldown", "Less waiting before the next megaton", {"45 s", "20 s", "10 s", "5 s", "2 s"}, {0, 500, 1500, 4000, 9000}, {6, 5, 4, 3, 2}},
    {"Heat vision cooldown", "Less waiting before you can use heat vision again", {"45 s", "20 s", "10 s", "5 s", "2 s"}, {0, 300, 800, 2000, 5000}, {6, 5, 4, 3, 2}},
    {"Paralyze cooldown", "Less waiting before you can paralyze again", {"45 s", "20 s", "10 s", "5 s", "2 s"}, {0, 300, 800, 2000, 5000}, {6, 5, 4, 3, 2}},
    {"Multishot", "Fires more shots side by side", {"1", "2", "3", "5", "7"}, {0, 1000, 2500, 6000, 12000}, {0, 1, 2, 4, 5}},
    {"Health", "More health, so you can take more hits", {"100", "150", "200", "300"}, {0, 500, 1500, 4000}, {100, 150, 200, 300}},
    {"Fly through buildings", "Fly fast and you smash right through them", {"locked", "yes"}, {0, 800}, {0, 1}},
    {"Heal for each kill", "You get this much health back for every enemy you kill", {"0", "5", "10", "20"}, {0, 400, 1200, 3000}, {0, 5, 10, 20}},
    {"Armor", "Every hit takes less of your health", {"0%", "15%", "30%", "45%", "60%"}, {0, 400, 1200, 3000, 7000}, {100, 85, 70, 55, 40}},                    /* gives: how much of a hit is left */
    {"Health regen", "Your health starts to grow back sooner, and faster", {"x1", "x2", "x4"}, {0, 300, 1000}, {1, 2, 4}},
    {"Kills hit the next enemy", "The closest enemy within this distance takes a hit too", {"no", "300 m", "600 m", "1 km"}, {0, 1200, 3500, 9000}, {0, 300, 600, 1000}},
    {"Point multiplier", "More points for everything you destroy", {"x1", "x1.25", "x1.5", "x2"}, {0, 600, 2000, 6000}, {100, 125, 150, 200}},
    {"Second chance", "Saves you once with half your health, instead of ending the run", {"no", "one"}, {0, 1500}, {0, 1}},
    {"Curving blasts", "Your basic blasts curve towards the nearest enemy", {"0%", "25%", "50%", "100%"}, {0, 500, 1500, 9000}, {0, 40, 80, 160}},     /* degrees a second. The last one nearly aims for you, so it costs more and hits less hard, see soft_blast */
    {"Poison blasts", "Enemies your basic blast flies past keep taking hits", {"no", "30 m", "60 m", "100 m"}, {0, 800, 2500, 6000}, {0, 30, 60, 100}},
    {"Blast speed", "Your basic blasts fly faster and further", {"x1", "x1.5", "x2", "x3"}, {0, 400, 1200, 3000}, {100, 150, 200, 300}},
    {"Shield", "Blocks one hit completely, then needs this long to come back", {"no", "30 s", "20 s", "10 s"}, {0, 700, 2000, 5000}, {0, 30, 20, 10}},
    {"Slow field", "Enemies close to you move this much slower", {"0%", "20%", "35%", "50%"}, {0, 600, 1800, 4500}, {100, 80, 65, 50}},
    {"Slow motion", "The world slows down around you when you're almost beaten", {"no", "x0.75", "x0.6", "x0.45"}, {0, 500, 1500, 4000}, {100, 75, 60, 45}},
    {"Interest", "Points you didn't spend grow after each wave, by 2000 at most", {"0%", "5%", "10%", "20%"}, {0, 400, 1200, 3000}, {0, 5, 10, 20}}};       /* once it saved you, you can buy it again */
static struct { int picked, on, level[SHOP], row, before[6], swaps, risk; } rogue;     /* picked in the main menu; it starts once you're in the game */

static int goal_fights;                /* a villain goal sends enemies after you */
static int hidden(void) { return unseen && !rogue.on; }       /* being invisible is for the sandbox, in a run they always see you */
static int gives(int what) { return shop[what].gives[rogue.level[what]]; }
static int soft_blast(void) { return rogue.on && rogue.level[BUY_CURVE] == 3; }
static const char *about(int what) { return what == BUY_CURVE && rogue.level[what] >= 2 ? "Almost aims for you, but your basic blasts do a third less damage" : shop[what].about; }
static float full_health(void) { return rogue.on ? (float)gives(BUY_HEALTH) : HEALTH_FULL; }
static int may_blast(void) { return !rogue.on || gives(BUY_UNLOCK); }
static int needs_blast(int what) { return (what == BUY_CHARGE || what == BUY_MEGATON) && !may_blast(); }
static int may_smash(void) { return !rogue.on || gives(BUY_SMASH); }
static int may_break(void) { return !rogue.on; }     /* a run stays in one city, so the Earth has to last */

static void use_run(void)
{
    speed = gives(BUY_CHARGE);
    reload[0] = gives(BUY_MEGATON); reload[1] = gives(BUY_HEAT); reload[2] = gives(BUY_PARALYZE);
    shots = gives(BUY_SHOTS);
    cut_planets = 0;
}
static int menu_open;
/* The enemies come in waves. After each one the shop opens, and closing it starts the next. */
#define WAVE_COMES       4.0f           /* s before the first enemy */
#define BANNER_LASTS     2200           /* thousandths of a second */
static struct { int number, to_come, alive, shop, bonus, bosses, debut, won, offer[4], swaps, risk; float wait, away, harder; } waves;     /* bosses: a bit for each that still has to come. offer: what the shop has now, -1 is an empty place */
static struct { char big[32], small[96]; DWORD until; } banner;
static int smaller(int a, int b) { return a < b ? a : b; }
/* Every 5th wave has a boss and half the others, and the one after it is a short one. The run is won after LAST_WAVE, and from
 * there it goes on for as long as you last. */
#define LAST_WAVE        20
#define WON_LASTS        7.0f           /* s, before the shop opens */
static int is_boss_wave(int n) { return n > 0 && n % 5 == 0; }
static int is_short_wave(int n) { return n > 5 && n % 5 == 1; }
static int bosses_in(int n) { return !is_boss_wave(n) ? 0 : n < LAST_WAVE ? 1 : n == LAST_WAVE || n >= 30 ? 3 : 2; }
static int wave_size(int n)
{
    int all = n <= LAST_WAVE ? smaller(2 + n, 14) : smaller(14 + n - LAST_WAVE, 30);
    return is_boss_wave(n) ? bosses_in(n) + all / 2 : is_short_wave(n) ? all * 7 / 10 : all;
}
static int wave_at_once(int n) { return (n <= LAST_WAVE ? smaller(1 + (n + 1) / 2, 6) : smaller(6 + (n - LAST_WAVE) / 3, 10)) - is_short_wave(n); }
static float wave_speed(int n) { return (float)(n <= LAST_WAVE ? smaller(110 + 30 * n, 360) : smaller(360 + 10 * (n - LAST_WAVE), 500)); }       /* m/s, of those that ram him */
/* How many times as much their hits take. */
static float wave_harder(int n) { return n <= 1 ? 1 : n <= LAST_WAVE ? 1 + 0.05f * (n - 1) : fminf(1.95f * powf(1.1f, (float)(n - LAST_WAVE)), 10); }
static const int boss_kinds[] = {6, 17, 14, SHIP_KIND, 10};       /* in enemies[], see run_hunter */
static int wave_bonus(int n) { return 100 + 100 * n; }
/* The harder wave you can pick in the shop: half as many enemies more, hits that hurt more, and twice the points. */
#define RISK_MORE        3 / 2
#define RISK_HURTS       1.4f
#define RISK_PAYS        2
static int swap_price(void) { return 100 * (rogue.swaps + 1); }        /* more each time, until the run is over */
static void fill_shop(void);
static int enemies_left(void) { return waves.to_come + waves.alive; }
static int wave_runs(void) { return rogue.on && waves.number && !waves.shop && !(health.beaten > 0); }
static void show_banner(const char *big, const char *small, int time)
{
    snprintf(banner.big, sizeof banner.big, "%s", big);
    snprintf(banner.small, sizeof banner.small, "%s", small);
    banner.until = GetTickCount() + time;
}
static void show_wave(void);
static const struct { int kind, from; } wave_kinds[] = {{5, 1}, {0, 2}, {1, 3}, {4, 4}, {11, 5}, {7, 7}, {9, 8}, {8, 10}, {13, 13}};       /* in enemies[], and the first wave with it */
/* A run stays in one city, inside a dome that you only see when you're close to it. The middle of the city is 0 0 0 there. */
#define WALL_HIGH        5000.0f        /* m, at most */
#define WALL_SEEN        400.0f
#define WALL_CELL        80.0f
#define WALL_STOPS       50.0f          /* m before it, so that you see it in front of you. In it, its lines go through your eyes */
static const struct { const char *name, *shown; } arenas[] = {
    {"new york", "New York"}, {"los angeles", "Los Angeles"}, {"chicago", "Chicago"}, {"london", "London"}, {"paris", "Paris"},
    {"tokyo", "Tokyo"}, {"hong kong", "Hong Kong"}, {"shanghai", "Shanghai"}, {"dubai", "Dubai"}, {"sydney", "Sydney"},
    {"rio de janeiro", "Rio de Janeiro"}, {"las vegas", "Las Vegas"}};
static struct { int city, there, tries, told; float wait, grace, out, wide, high; } arena;     /* the wall is this far from the middle, and this high there */
static float wall_rows[256];             /* the angles of the rows of bricks, so that all are as high */
static int wall_count;
static City *find_city(const char *name);
/* The game makes a city this many metres wide, from its number of people. */
static float city_width(int people) { return floorf(fminf(fmaxf(sqrtf((float)people) * 13.36f, 5000), 25000) / 1000 + 0.5f) * 1000; }
static void size_wall(int people)
{
    float up = 0;
    arena.wide = city_width(people) / 2;
    arena.high = fminf(arena.wide, WALL_HIGH);
    for (wall_count = 0; wall_count < COUNT(wall_rows) && up < 1.5707f; wall_count++) {
        wall_rows[wall_count] = up;
        up += WALL_CELL / sqrtf(arena.wide * arena.wide * sinf(up) * sinf(up) + arena.high * arena.high * cosf(up) * cosf(up));
    }
}
static void pick_arena(float wait)          /* another one than the last */
{
    int tries, next = arena.city;
    for (tries = 0; tries < 100; tries++) {
        next = (rand() + GetTickCount()) % COUNT(arenas);
        if (next != arena.city && find_city(arenas[next].name)) break;
    }
    memset(&arena, 0, sizeof arena);
    arena.city = next;
    arena.wait = wait;
    size_wall(find_city(arenas[next].name) ? find_city(arenas[next].name)->people : 0);
    mega->log("this run is in %s, the wall is %.0f m from the middle and %.0f m high", arenas[next].shown, arena.wide, arena.high);
}
static void start_wave(int n)
{
    int i;
    memset(&waves, 0, sizeof waves);
    waves.number = n;
    waves.to_come = wave_size(n);
    waves.harder = wave_harder(n);
    if (rogue.risk) { waves.risk = 1; waves.to_come = waves.to_come * RISK_MORE; waves.harder *= RISK_HURTS; }
    rogue.risk = 0;
    for (i = 0; i < bosses_in(n); i++) waves.bosses |= 1 << (n / 5 - 1 + i) % COUNT(boss_kinds);
    waves.wait = WAVE_COMES;
    if (arena.there) show_wave();           /* or when he gets there */
    mega->log("wave %d starts, %d enemies, %d of them bosses, hits take %.2f times as much", n, waves.to_come, bosses_in(n), waves.harder);
}
static void show_wave(void)
{
    char big[32], small[96];
    int i, n = 0, bosses = 0, all = waves.to_come + waves.alive;     /* when he comes back in the middle of a wave, a part of it is gone */
    for (i = 0; i < COUNT(boss_kinds); i++) bosses += waves.bosses >> i & 1;
    snprintf(big, sizeof big, waves.number == LAST_WAVE ? "FINAL WAVE" : is_boss_wave(waves.number) ? "BOSS WAVE %d" : waves.risk ? "HARD WAVE %d" : "WAVE %d", waves.number);
    if (bosses) {
        for (i = 0; i < COUNT(boss_kinds); i++) if (waves.bosses & 1 << i) n += snprintf(small + n, sizeof small - n, "%s, ", enemies[boss_kinds[i]].name);
        n -= 2;                                 /* the last comma */
        if (all > bosses) n += snprintf(small + n, sizeof small - n, all - bosses == 1 ? " and 1 other" : " and %d others", all - bosses);
        snprintf(small + n, sizeof small - n, " in %s", arenas[arena.city].shown);
    } else {
        n = snprintf(small, sizeof small, all == 1 ? "%d enemy in %s" : "%d enemies in %s", all, arenas[arena.city].shown);
        for (i = 0; i < COUNT(wave_kinds); i++) if (waves.number > 5 && wave_kinds[i].from == waves.number) snprintf(small + n, sizeof small - n, ". New: %s", enemies[wave_kinds[i].kind].name);
    }
    if (waves.risk) { n = strlen(small); snprintf(small + n, sizeof small - n, ". Double points"); }
    show_banner(big, small, BANNER_LASTS);
}
static void arrive(void)
{
    arena.there = 1;
    arena.tries = 0;
    arena.out = 0;
    arena.grace = 2;                        /* the game still moves him around at first */
    waves.wait = WAVE_COMES;
    if (!waves.shop) show_wave();
}
static void end_wave(void)
{
    if (waves.number == LAST_WAVE && !waves.won) {      /* a moment to enjoy it, and then this runs again */
        char text[96];
        snprintf(text, sizeof text, "You beat all %d waves with %d points", LAST_WAVE, score.all);
        show_banner("YOU WON", text, (int)(WON_LASTS * 1000) - 300);
        mega->log("the run is won with %d points", score.all);
        waves.won = 1;
        waves.wait = WON_LASTS;
        return;
    }
    waves.shop = 1;
    waves.bonus = wave_bonus(waves.number) * (waves.risk ? RISK_PAYS : 1);
    waves.risk = 0;
    if (gives(BUY_INTEREST) && score.points) {
        int more = smaller(score.points / 100 * gives(BUY_INTEREST), INTEREST_MOST);
        score.points += more;
        score.all += more;
        say("Interest: +%d points", more);
    }
    score.points += waves.bonus;
    score.all += waves.bonus;
    fill_shop();                            /* now that he has the points */
    mega->log("wave %d is over, %d points", waves.number, score.points);
}
static void new_run(void)
{
    memset(rogue.level, 0, sizeof rogue.level);
    memset(&score, 0, sizeof score);
    rogue.swaps = 0;
    use_run();
}
static void start_run(void)
{
    int now[6] = {speed, reload[0], reload[1], reload[2], shots, cut_planets};
    memcpy(rogue.before, now, sizeof now);
    rogue.on = 1;
    rogue.row = 0;
    new_run();
    health.left = full_health();
    say("Roguelike: beat the wave to get to the shop. Everything you destroy earns points");
    mega->log("a new run starts");
    arena.city = -1;
    pick_arena(0);
    start_wave(1);
}
static void stop_run(void)
{
    if (!rogue.on) return;
    rogue.on = 0;
    if (want_city[0] && !strcmp(want_city, arenas[arena.city].name)) want_city[0] = 0;
    memset(&arena, 0, sizeof arena);
    memset(&waves, 0, sizeof waves);
    banner.until = 0;
    speed = rogue.before[0]; reload[0] = rogue.before[1]; reload[1] = rogue.before[2]; reload[2] = rogue.before[3];
    shots = rogue.before[4]; cut_planets = rogue.before[5];
    menu_open = 0;
    mega->log("the run is over, the sandbox has its own settings back");
}
#define SWAP_ROW         COUNT(waves.offer)     /* the lines below what you can buy */
#define NEXT_WAVE        (SWAP_ROW + 1)
#define RISK_ROW         (SWAP_ROW + 2)
static int price(int what) { int next = rogue.level[what] + 1; return next < SHOP_STEPS ? shop[what].cost[next] : 0; }    /* 0: you have the best one */
/* Four different ones that you can still buy, and not the ones that were there just now. One of them you can pay for, if there is
 * any. What's far too expensive comes up less often. */
static unsigned dice;
static int lucky(int below)
{
    if (!dice) dice = GetTickCount() | 1;
    dice = dice * 1664525 + 1013904223;
    return (int)((dice >> 8) % (unsigned)below);
}
static void fill_shop(void)
{
    int was[COUNT(waves.offer)], i, k, what, round;
    memcpy(was, waves.offer, sizeof was);
    for (i = 0; i < COUNT(waves.offer); i++) waves.offer[i] = -1;
    for (i = 0; i < COUNT(waves.offer); i++) {
        for (round = i ? 1 : 0; round < 3; round++) {       /* 0: one he can pay for, 1: any, 2: also what was there just now */
            int weight[SHOP], all = 0;
            for (what = 0; what < SHOP; what++) {
                int costs = price(what);
                weight[what] = !costs || needs_blast(what) || (!round && score.points < costs) ? 0 : score.points * 2 < costs ? 1 : what == BUY_UNLOCK && score.points >= costs ? 10 : 3;
                for (k = 0; k < COUNT(was); k++) if (waves.offer[k] == what || (round < 2 && waves.swaps && was[k] == what)) weight[what] = 0;
                all += weight[what];
            }
            if (!all) continue;
            for (k = lucky(all), what = 0; k >= weight[what]; what++) k -= weight[what];
            waves.offer[i] = what;
            break;
        }
    }
    rogue.row = 0;
    for (i = 0; i < COUNT(waves.offer); i++) if (waves.offer[i] >= 0) mega->log("the shop has %s for %d", shop[waves.offer[i]].name, price(waves.offer[i]));
}
static void swap_shop(void)
{
    int costs = swap_price();
    if (score.points < costs) { say("You need %d more points", costs - score.points); return; }
    score.points -= costs;
    waves.swaps++;
    rogue.swaps++;
    mega->log("swapped the shop for %d, %d points left", costs, score.points);
    fill_shop();
    rogue.row = COUNT(waves.offer);         /* stays there, to do it again */
}
static int buy(int what)
{
    int costs = price(what);
    float full = full_health();
    if (!costs) { say("You already have the best one"); return 0; }
    if (needs_blast(what)) { say("You need the megaton itself first"); return 0; }
    if (score.points < costs) { say("You need %d more points", costs - score.points); return 0; }
    score.points -= costs;
    rogue.level[what]++;
    use_run();
    health.left += full_health() - full;
    say("%s: %s", shop[what].name, shop[what].step[rogue.level[what]]);
    mega->log("bought %s %s for %d, %d points left", shop[what].name, shop[what].step[rogue.level[what]], costs, score.points);
    return 1;
}
static void buy_offer(int place)
{
    if (waves.offer[place] < 0) say("You already bought that one");
    else if (buy(waves.offer[place])) waves.offer[place] = -1;
}

/* ---- what you've done, since the game started and in all. The second one is kept in Mods\\villain_sandbox_stats.ini. Roguelike
 * counts too: it gives you nothing there, so a run still starts from nothing. */
enum { DID_HOUSES, DID_CITIES, DID_ENEMIES, DID_BOSSES, DID_PLANETS, DID_STARS, DID_GALAXIES, DID_BLASTS, DID_LASERS, DID_MEGATONS, DID_PARALYZES,
    DID_THROWS, DID_FLOWN, DID_SHOCKS, DID_GOALS, DID_DAILIES, DID_WAVE, DID_METERS, DIDS,
    DID_SHOCKED = DIDS, DID_THROWN_AT, DID_SLOWED, DID_LOW, DID_PLACES, DID_SLICED, ALL_DIDS };        /* these are only for goals, and not on the page */
static const struct { const char *name, *shown; } deeds[DIDS] = {
    {"buildings", "Buildings destroyed"}, {"cities", "Cities destroyed"}, {"enemies", "Enemies destroyed"}, {"bosses", "Bosses beaten"},
    {"planets", "Planets and moons destroyed"}, {"stars", "Stars destroyed"}, {"galaxies", "Galaxies destroyed"}, {"blasts", "Blasts fired"},
    {"lasers", "Lasers fired"}, {"megatons", "Megatons fired"}, {"paralyzes", "Paralyze used"}, {"throws", "Cars and pieces thrown"},
    {"flown_through", "Buildings flown through"}, {"shockwaves", "Landing shockwaves"}, {"goals", "Villain goals done"}, {"daily_goals", "Daily goals done"},
    {"best_wave", "Highest Roguelike wave"}, {"meters", "Distance flown"}};
static double done[ALL_DIDS], done_before[DIDS];
static int throwing, slow;                /* what does the damage now, and slow motion */
static struct { int here, wrecked[64], count; } towns = {-1, {0}, 0};      /* the city he's in, and those where he broke something */
static void did(int what, double many) { if (in_free_mode()) done[what] += many; }
static void wreck_town(void)
{
    int i;
    for (i = 0; i < towns.count && towns.wrecked[i] != towns.here; i++) {}
    if (towns.here < 0 || i < towns.count || i == COUNT(towns.wrecked)) return;
    towns.wrecked[towns.count++] = towns.here;
    did(DID_PLACES, 1);
}
static int city_gone;                   /* a megaton destroyed this city. The game goes on blowing up what's left of it, and all of that is counted already */
static double done_ever(int what) { return what == DID_WAVE ? fmax(done[what], done_before[what]) : done[what] + done_before[what]; }

static int worth(int kind) { return rogue.on ? destroyed[kind].points * gives(BUY_POINTS) / 100 * (waves.risk ? RISK_PAYS : 1) : destroyed[kind].points; }
static void earn(int kind)
{
    if (quiet || !in_free_mode()) return;
    if (score.kind != kind || (int)(score.until - GetTickCount()) <= 0) score.many = 0;
    score.kind = kind;
    score.many++;
    score.until = GetTickCount() + 2500;
    score.count[kind]++;
    if (kind == HIT_BUILDING) {
        wreck_town();
        if (throwing && !city_gone) did(DID_THROWN_AT, 1);
        if (slow && !city_gone) did(DID_SLOWED, 1);
    }
    if (kind != HIT_BUILDING || !city_gone) did(kind == HIT_BUILDING ? DID_HOUSES : kind == HIT_BOSS ? DID_BOSSES : kind == HIT_PLANET ? DID_PLANETS : kind == HIT_STAR ? DID_STARS : kind == HIT_GALAXY ? DID_GALAXIES : DID_ENEMIES, 1);
    score.points += worth(kind);
    score.all += worth(kind);
    if (rogue.on && (kind == HIT_ENEMY || kind == HIT_WALKER || kind == HIT_BOSS) && !(health.beaten > 0)) health.left = fminf(health.left + gives(BUY_KILL_HEAL), full_health());
    if (kind != HIT_BUILDING) mega->log("%s destroyed, %d points", destroyed[kind].one, score.points);
}
/* A planet can break in more than one way, and one way leads to another. */
static void earn_planet(BYTE *planet, int kind)
{
    static BYTE *last;
    static DWORD when;
    if (planet == last && GetTickCount() - when < 15000) return;
    last = planet;
    when = GetTickCount();
    earn(kind == 2 ? HIT_STAR : HIT_PLANET);
}
static void before_spawn(int kind);
static void forget_enemies(void);
static int next_kind = -1;            /* what want_spawn makes instead of the enemy you picked */

static void say(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    message_until = GetTickCount() + 4000;
}
/* What hit him isn't shown, he sees that himself. Only the log and the tests know. */
static char last_hit[160];
static void keep_quiet(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(last_hit, sizeof last_hit, format, args);
    va_end(args);
}

static int in_free_mode(void)
{
    BYTE *scene = first_scene();
    List *title = scene ? objects(scene, TYPE_TITLE) : NULL;
    return GLOBAL(BYTE, FREE_MODE) == 1 && !(title && title->count);
}

/* The game knows every city, but it only gives the ones with over two million
 * people (and a few more) a named place on the map, and it can only travel to
 * named places. So a smaller city gets its place here, made with the game's own
 * function and the same sums the game uses for the big ones. */
#define PLACES        0xa8b7cc          /* the tree of named places */
#define LAST_PLACE    0xa8b7d0
#define CURRENT_SCENE 0xa97f04
typedef BYTE *(__thiscall *FindPlaceFn)(BYTE *, const char *);
typedef BYTE *(__cdecl *AddPlaceFn)(const char *name, const char *parent, float *where, float distance);
static AddPlaceFn add_place;

/* The game notes "jupiter" = "destroyed" when Jupiter's gone, but its place stays on the map. Travelling
 * there never ends, and the game hangs. */
static int noted_destroyed(const char *body)
{
    const char *note = *((const char **(__cdecl *)(const char *))AT(0x50d320))(body);
    return note && !strcmp(note, "destroyed");
}
static int (*is_destroyed)(const char *) = noted_destroyed;     /* tests replace this */

static BYTE *find_place(const char *name)
{
    BYTE *root = GLOBAL(BYTE *, PLACES);
    return root ? ((FindPlaceFn)AT(0x45a790))(root, name) : NULL;
}

static City *find_city(const char *name)
{
    City *list = GLOBAL(City *, CITIES);
    unsigned i, count = GLOBAL(unsigned, CITIES + 4);
    for (i = 0; list && i < count; i++) if (list[i].name && !strcmp(list[i].name, name)) return &list[i];
    return NULL;
}

/* Where a city is, as a direction from the middle of the Earth. */
static void direction(const City *city, float *where)
{
    double turn = city->longitude * 0.017453292519943295 + 3.14159265358979, up = city->latitude * 0.017453292519943295;
    where[0] = (float)(cos(turn) * cos(up));
    where[1] = (float)sin(up);
    where[2] = (float)(sin(turn) * cos(up));
}

static int make_place(const char *name)
{
    City *city;
    BYTE *scene, *last;
    float where[3];
    if (find_place(name)) return 1;
    city = find_city(name);
    if (!city || !first_scene() || !find_place("earth")) return 0;
    direction(city, where);
    scene = GLOBAL(BYTE *, CURRENT_SCENE);
    last = GLOBAL(BYTE *, LAST_PLACE);
    GLOBAL(BYTE *, CURRENT_SCENE) = first_scene();      /* the Earth's place is found through this */
    add_place(name, "earth", where, 0.0f);
    GLOBAL(BYTE *, CURRENT_SCENE) = scene;
    GLOBAL(BYTE *, LAST_PLACE) = last;
    mega->log("put %s on the map at %.4f %.4f %.4f", name, where[0], where[1], where[2]);
    return find_place(name) != NULL;
}

/* How far above a planet to arrive, in the game's metres: far enough to see all of it. */
static double view_height(const char *planet)
{
    const char *line;
    char name[64], size[16];
    for (line = planet_data; *line; line = strchr(line, '\n') + 1)
        if (!strcmp(part(line, 0, name, sizeof name) + 1, planet)) return atof(part(line, 3, size, sizeof size)) * 2.2e6;
    return 44000000;    /* one that isn't on the list */
}

/* The same for a planet or moon: a spot on it, on the side that faces the Sun. */
static int make_planet_place(const char *planet, char *name, size_t size)
{
    BYTE *body = find_place(planet), *scene, *last;
    float where[3] = {0.6f, 0.5f, -0.6f}, *at, far_out;
    snprintf(name, size, "go_%s", planet);
    if (!body || is_destroyed(planet) || !first_scene()) return 0;
    if (find_place(name)) return 1;
    at = (float *)(body + 0x20);
    far_out = (float)sqrt(at[0] * at[0] + at[1] * at[1] + at[2] * at[2]);
    if (far_out > 1) {
        where[0] = -at[0] / far_out; where[1] = -at[1] / far_out + 0.3f; where[2] = -at[2] / far_out;
    }
    scene = GLOBAL(BYTE *, CURRENT_SCENE);
    last = GLOBAL(BYTE *, LAST_PLACE);
    GLOBAL(BYTE *, CURRENT_SCENE) = first_scene();
    add_place(name, planet, where, 0.0f);
    GLOBAL(BYTE *, CURRENT_SCENE) = scene;
    GLOBAL(BYTE *, LAST_PLACE) = last;
    mega->log("put %s on the map at %.4f %.4f %.4f, planet at %.1f %.1f %.1f", name, where[0], where[1], where[2], at[0], at[1], at[2]);
    return find_place(name) != NULL;
}

/* All galaxies are points in 2 clouds: the few near the Milky Way, and 5000 far ones. The Milky Way is at 0 0 0.
 * Gives a random other one. Something that was moved far off the map isn't there for the player either. */
#define TYPE_GALAXIES 0xa73828
static int random_galaxy(float *at)
{
    BYTE *scene = first_scene();
    List *list = scene ? objects(scene, TYPE_GALAXIES) : NULL;
    float *cloud[2] = {NULL, NULL};
    unsigned count[2] = {0, 0}, tries, n;
    int i;
    for (i = 0; list && list->count && i < 2; i++) {
        BYTE *model = *(BYTE **)(list->items[0] + 0x238 + i * 4), *part_of = model ? *(BYTE **)(model + 0x294) : NULL;
        if (!part_of || !(cloud[i] = *(float **)(model + 0x1c))) continue;
        count[i] = *(unsigned *)(part_of + 0x10);
        if (count[i] > *(unsigned *)(model + 0x20)) count[i] = *(unsigned *)(model + 0x20);
    }
    for (tries = 0; count[0] + count[1] && tries < 100; tries++) {
        const float *p;
        n = (rand() * 32768u + rand() + GetTickCount() * 2654435761u) % (count[0] + count[1]);
        p = n < count[0] ? cloud[0] + n * 3 : cloud[1] + (n - count[0]) * 3;
        if (fabsf(p[0]) + fabsf(p[1]) + fabsf(p[2]) < 0.1f || fabsf(p[0]) + fabsf(p[1]) + fabsf(p[2]) > 50000) continue;
        memcpy(at, p, 12);
        return 1;
    }
    return 0;
}

/* A spot from where you see all of a galaxy: they are about 1.7 in radius, and you arrive looking along x. */
#define GALAXY_BACK   4.5f
#define GALAXY_UP     2.0f
/* Or, for a trip that goes on from there, among its stars. The game only lets you in where a galaxy's disc is: within 3 of the
 * middle, but only 0.2 above or below it, and every disc is tilted another way. So this stays close enough for any tilt. */
static float trip_galaxy[3];
static int make_galaxy_place(char *name, size_t size, int inside)
{
    static int made;
    BYTE *scene, *last;
    float at[3], where[3];
    snprintf(name, size, "go_galaxy_%d", made);
    if (!find_place("universe") || !random_galaxy(at)) return 0;
    where[0] = at[0] - (inside ? 0.08f : GALAXY_BACK); where[1] = at[1] + (inside ? 0.02f : GALAXY_UP); where[2] = at[2] + (inside ? 0.05f : 0);
    memcpy(trip_galaxy, at, sizeof trip_galaxy);
    scene = GLOBAL(BYTE *, CURRENT_SCENE);
    last = GLOBAL(BYTE *, LAST_PLACE);
    GLOBAL(BYTE *, CURRENT_SCENE) = first_scene();
    add_place(name, "universe", where, 0.0f);
    GLOBAL(BYTE *, CURRENT_SCENE) = scene;
    GLOBAL(BYTE *, LAST_PLACE) = last;
    made++;
    mega->log("put %s on the map, galaxy at %.2f %.2f %.2f", name, at[0], at[1], at[2]);
    return find_place(name) != NULL;
}

/* Notes whether the sums above agree with a place the game made itself. */
static void check_map(void)
{
    static int done;
    City *city;
    BYTE *place;
    float where[3], *real;
    if (done) return;
    done = 1;
    city = find_city("tokyo");
    place = find_place("tokyo");
    if (!city || !place) { mega->log("map check: Tokyo not found"); return; }
    direction(city, where);
    real = (float *)(place + 0x20);
    mega->log("map check: Tokyo is at %.4f %.4f %.4f, worked out as %.4f %.4f %.4f", real[0], real[1], real[2], where[0], where[1], where[2]);
}

static void (*run_commands)(const char *) = run;

/* The game chains each new enemy to one that's already here and still open to
 * others. A Delusion rebuilds its own chain when it splits, which leaves anyone
 * else on it with a one-sided link, and the game crashes on that a bit later.
 * So each frame every enemy here is closed to newcomers, and one-sided links are
 * cut. What spawns together in one frame still fights as a group. */
#define UFO_BEFORE 0x60c
#define UFO_AFTER  0x610
#define UFO_OPEN   0x614
static int is_listed(const List *list, const BYTE *ufo)
{
    unsigned i;
    for (i = 0; list && i < list->count; i++) if (list->items[i] == ufo) return 1;      /* the game has no list when there never was one of them */
    return 0;
}

static int tidy_groups(void)
{
    BYTE *scene;
    int depth = 0, cut = 0;
    for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, TYPE_UFO);
        unsigned i;
        for (i = 0; list && i < list->count; i++) {
            BYTE *ufo = list->items[i], **before = (BYTE **)(ufo + UFO_BEFORE), **after = (BYTE **)(ufo + UFO_AFTER);
            ufo[UFO_OPEN] = 0;
            if (*after && (!is_listed(list, *after) || *(BYTE **)(*after + UFO_BEFORE) != ufo)) { *after = NULL; cut++; }
            if (*before && (!is_listed(list, *before) || *(BYTE **)(*before + UFO_AFTER) != ufo)) { *before = NULL; cut++; }
        }
    }
    if (cut) mega->log("cut %d broken links between enemies", cut);
    return cut;
}

/* Every scene knows which place on the map it is. The scenes inside other galaxies aren't on the map and have none, and the
 * game doesn't check for that when you travel away from one: it reads the missing place. So for as long as the trip takes,
 * those scenes get a place that's far from everything. */
#define SCENE_PLACE   0x328
#define NOWHERE       "go_nowhere"
static int fill_places(BYTE *from, BYTE *to)
{
    BYTE *scene;
    int depth = 0, n = 0;
    for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, TYPE_SUBSCENE);
        if (!list || !list->count || *(BYTE **)(list->items[0] + SCENE_PLACE) != from) continue;
        *(BYTE **)(list->items[0] + SCENE_PLACE) = to;
        n++;
    }
    return n;
}

static BYTE *nowhere(void)
{
    static float where[3] = {0, -90000, 0};
    BYTE *scene, *last, *place = find_place(NOWHERE);
    if (place || !first_scene() || !find_place("universe")) return place;
    scene = GLOBAL(BYTE *, CURRENT_SCENE);
    last = GLOBAL(BYTE *, LAST_PLACE);
    GLOBAL(BYTE *, CURRENT_SCENE) = first_scene();
    add_place(NOWHERE, "universe", where, 0.0f);
    GLOBAL(BYTE *, CURRENT_SCENE) = scene;
    GLOBAL(BYTE *, LAST_PLACE) = last;
    return find_place(NOWHERE);
}

/* The trip can also go through scenes that only appear on the way, and those have no place either. So while it takes, they're
 * filled in again before every update of the player. And if one still gets through, the 2 places in the player's update that
 * read it get the made-up one. */
#define COMPARE_NAME  0x44d120
#define COMPARES_NAME 0x5bc5a5
#define FIND_INSIDE   0x441cc0
#define FINDS_INSIDE  0x5bc5c4
#define PLACE_NAME    0x8
#define PLACES_INSIDE 0x74
static BYTE *trip_fake;                 /* only set during a trip */
static void fill_new_places(const char *when)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    int n = trip_fake ? fill_places(NULL, trip_fake) : 0;
    char line[300];
    BYTE *scene;
    int depth = 0, length;
    if (!n) return;
    length = snprintf(line, sizeof line, "%d new scenes aren't on the map (%s), from the outside in:", n, when);
    for (scene = first_scene(); scene && depth < 16 && length < 230; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, TYPE_SUBSCENE);
        BYTE *place = list && list->count ? *(BYTE **)(list->items[0] + SCENE_PLACE) : NULL;
        length += snprintf(line + length, sizeof line - length, " %.24s%s", place ? *(const char **)(place + PLACE_NAME) : "-", player && scene == *(BYTE **)(player + 0x610) ? " (you)" : "");
    }
    mega->log("%s", line);
}

static int (__thiscall *compare_name)(BYTE *, void *);
static int __thiscall my_compare_name(BYTE *name, void *other)
{
    if (name == (BYTE *)PLACE_NAME) {
        if (!trip_fake) return 1;       /* another name */
        name = trip_fake + PLACE_NAME;
    }
    return compare_name(name, other);
}

static char (__thiscall *find_inside)(BYTE *, void *, int *);
static char __thiscall my_find_inside(BYTE *places, void *wanted, int *number)
{
    if (places == (BYTE *)PLACES_INSIDE) {
        if (!trip_fake) { *number = -1; return 0; }
        places = trip_fake + PLACES_INSIDE;
    }
    return find_inside(places, wanted, number);
}

/* While you travel the game updates everything again and again until you're there. If that never happens it would hang, so
 * after a while the trip is called off, the way the game marks one as finished. */
#define TRAVEL_STEP   0x5a8064
#define UPDATE_SCENE  0x884fe0
#define GOING_TO      0x3d8
#define TRAVEL_TIME   8000
static void (__thiscall *real_travel_step)(BYTE *, float);
static struct { DWORD start, last, said; int steps, gave_up; } travel;
static void __thiscall my_travel_step(BYTE *scene, float time)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    DWORD now;
    fill_new_places("before a step");
    real_travel_step(scene, time);
    now = GetTickCount();
    if (!travel.steps || now - travel.last > 3000) { travel.start = now; travel.steps = 0; }
    travel.last = now;
    travel.steps++;
    if (player && now - travel.said >= 500) {       /* a long trip leaves a trace, in case it's never finished */
        float *at = (float *)(player + 0x194);
        travel.said = now;
        mega->log("on the way, step %d, %s, at %.2f %.2f %.2f", travel.steps, *(BYTE **)(player + GOING_TO) ? "not there yet" : "there", at[0], at[1], at[2]);
    }
    if (!player || !*(BYTE **)(player + GOING_TO)) { travel.steps = 0; return; }
    if (now - travel.start > TRAVEL_TIME) {
        float *at = (float *)(player + 0x194);
        BYTE *here = first_scene();
        int depth = 0;
        while (here && here != *(BYTE **)(player + 0x610) && depth < 16) { here = inner_scene(here); depth++; }
        mega->log("called the trip off after %d steps, you are at %.2f %.2f %.2f in scene %d", travel.steps, at[0], at[1], at[2], here ? depth : -1);
        *(BYTE **)(player + GOING_TO) = NULL;
        travel.steps = 0;
        travel.gave_up = 1;
    }
}

/* A trip that never ends freezes the game, and then nobody can say where. So a second thread looks at the first one a few
 * times when a trip takes too long, and logs where it is and what called that. */
#define STUCK_AFTER   2000
#define STUCK_LOOKS   6
static struct { HANDLE thread, over, crashed, noted; DWORD thread_id; void *handler; EXCEPTION_RECORD what; CONTEXT where; } trip_watch;

/* The addresses on the stack that are inside the game or the mod and come right after a call. */
static int find_callers(const DWORD *stack, const DWORD *end, DWORD *found, int most)
{
    int n = 0;
    MEMORY_BASIC_INFORMATION about;
    for (; stack < end && n < most; stack++) {
        BYTE *at = (BYTE *)*stack;
        if (at < (BYTE *)AT(0x401000) || at >= (BYTE *)AT(0x9ea000)) continue;
        if (!VirtualQuery(at - 6, &about, sizeof about) || about.State != MEM_COMMIT || !(about.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) continue;
        if (at[-5] == 0xe8 || (at[-2] == 0xff && (at[-1] & 0x38) == 0x10) || (at[-3] == 0xff && (at[-2] & 0x38) == 0x10) || (at[-6] == 0xff && (at[-5] & 0x38) == 0x10)) found[n++] = *stack;
    }
    return n;
}

static void log_place(const char *text, const CONTEXT *now, const DWORD *stack, DWORD size)
{
    DWORD callers[24];
    char line[600];
    int i, n = find_callers(stack, stack + size / 4, callers, COUNT(callers));
    int length = snprintf(line, sizeof line, "%s, step %d, at %x, called from", text, travel.steps, (unsigned)(now->Eip - (DWORD)AT(0)));
    for (i = 0; i < n; i++) length += snprintf(line + length, sizeof line - length, " %x", (unsigned)(callers[i] - (DWORD)AT(0)));
    mega->log("%s", line);
}

static DWORD WINAPI __attribute__((force_align_arg_pointer)) watch_trip(void *stack_end)
{
    static DWORD stack[8192];
    int look;
    DWORD wait = STUCK_AFTER, size;
    HANDLE either[2] = {trip_watch.over, trip_watch.crashed};
    for (look = 0; ; look++, wait = 1500) {
        CONTEXT now;
        DWORD why = WaitForMultipleObjects(2, either, FALSE, look < STUCK_LOOKS ? wait : INFINITE);
        if (why == WAIT_OBJECT_0 + 1) {             /* the other thread waits meanwhile */
            char text[120];
            snprintf(text, sizeof text, "the trip crashed, error %x, touching %x", (unsigned)trip_watch.what.ExceptionCode, trip_watch.what.NumberParameters > 1 ? (unsigned)trip_watch.what.ExceptionInformation[1] : 0);
            size = (DWORD)stack_end - trip_watch.where.Esp;
            if (size > 0x400000) size = 0;
            log_place(text, &trip_watch.where, (DWORD *)trip_watch.where.Esp, size > sizeof stack ? sizeof stack : size);
            mega->log("registers: eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x, %u bytes of stack in use", (unsigned)trip_watch.where.Eax, (unsigned)trip_watch.where.Ebx, (unsigned)trip_watch.where.Ecx,
                (unsigned)trip_watch.where.Edx, (unsigned)trip_watch.where.Esi, (unsigned)trip_watch.where.Edi, (unsigned)trip_watch.where.Ebp, (unsigned)trip_watch.where.Esp, (unsigned)size);
            SetEvent(trip_watch.noted);
            look = STUCK_LOOKS;
            continue;
        }
        if (why != WAIT_TIMEOUT) return 0;
        memset(&now, 0, sizeof now);
        now.ContextFlags = CONTEXT_CONTROL;
        size = 0;
        if (SuspendThread(trip_watch.thread) == (DWORD)-1) return 0;
        if (GetThreadContext(trip_watch.thread, &now)) {        /* only copies: the other thread may be holding a lock */
            size = (DWORD)stack_end - now.Esp;
            if (size > sizeof stack) size = sizeof stack;
            memcpy(stack, (void *)now.Esp, size);
        }
        ResumeThread(trip_watch.thread);
        log_place("the trip is stuck", &now, stack, size);
    }
}

/* Only notes what went wrong. The game goes on with it as it would without this. */
static LONG CALLBACK note_crash(EXCEPTION_POINTERS *about)
{
    DWORD code = about->ExceptionRecord->ExceptionCode;
    static int noted;
    if (GetCurrentThreadId() != trip_watch.thread_id || noted >= 3 || (code & 0xf0000000) != 0xc0000000) return EXCEPTION_CONTINUE_SEARCH;
    noted++;
    trip_watch.what = *about->ExceptionRecord;
    trip_watch.where = *about->ContextRecord;
    ResetEvent(trip_watch.noted);
    SetEvent(trip_watch.crashed);
    WaitForSingleObject(trip_watch.noted, 2000);
    return EXCEPTION_CONTINUE_SEARCH;
}

static HANDLE start_watch(void)
{
    HANDLE watcher = NULL;
    DWORD *here = (DWORD *)__builtin_frame_address(0);
    ULONG spare = 32768;            /* so there's room left to note that the stack was full */
    MEMORY_BASIC_INFORMATION about;
    if (!VirtualQuery(here, &about, sizeof about)) return NULL;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &trip_watch.thread, 0, FALSE, DUPLICATE_SAME_ACCESS)) return NULL;
    trip_watch.thread_id = GetCurrentThreadId();
    trip_watch.over = CreateEventA(NULL, TRUE, FALSE, NULL);
    trip_watch.crashed = CreateEventA(NULL, FALSE, FALSE, NULL);
    trip_watch.noted = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (trip_watch.over && trip_watch.crashed && trip_watch.noted) watcher = CreateThread(NULL, 0, watch_trip, (BYTE *)about.BaseAddress + about.RegionSize, 0, NULL);
    if (watcher) {
        BOOL (WINAPI *keep)(ULONG *) = (void *)GetProcAddress(GetModuleHandleA("kernel32"), "SetThreadStackGuarantee");
        if (keep) keep(&spare);
        trip_watch.handler = AddVectoredExceptionHandler(1, note_crash);
    } else {
        if (trip_watch.over) CloseHandle(trip_watch.over);
        if (trip_watch.crashed) CloseHandle(trip_watch.crashed);
        if (trip_watch.noted) CloseHandle(trip_watch.noted);
        CloseHandle(trip_watch.thread);
    }
    return watcher;
}

static void end_watch(HANDLE watcher)
{
    if (!watcher) return;
    if (trip_watch.handler) RemoveVectoredExceptionHandler(trip_watch.handler);
    SetEvent(trip_watch.over);
    WaitForSingleObject(watcher, INFINITE);
    CloseHandle(watcher);
    CloseHandle(trip_watch.over);
    CloseHandle(trip_watch.crashed);
    CloseHandle(trip_watch.noted);
    CloseHandle(trip_watch.thread);
}

static void stop_breaking(void);
static void clear_remains(void);
static int home_gone(void);
/* The Earth and the planets only appear when the game loads the Milky Way in the normal way. Straight from a star in another
 * galaxy it doesn't, and the trip never arrives. So from a scene that isn't on the map, the trip first goes to where the game
 * itself starts when you begin: just outside the Milky Way. A moment later it goes on from there. The same from outside the
 * galaxies: the scenes inside may still be the old ones with their names, and then they lose them on the way. */
#define HOME_FIRST    "go_home"
#define HOME_WAIT     1000
static struct { char city[sizeof want_city]; DWORD since; int second; } go_on;
static int make_home_place(void)
{
    static float where[3] = {-0.68f, -0.55f, 0.15f};
    BYTE *scene, *last;
    if (find_place(HOME_FIRST)) return 1;
    if (!first_scene() || !find_place("universe")) return 0;
    scene = GLOBAL(BYTE *, CURRENT_SCENE);
    last = GLOBAL(BYTE *, LAST_PLACE);
    GLOBAL(BYTE *, CURRENT_SCENE) = first_scene();
    add_place(HOME_FIRST, "universe", where, 0.0f);
    GLOBAL(BYTE *, CURRENT_SCENE) = scene;
    GLOBAL(BYTE *, LAST_PLACE) = last;
    return find_place(HOME_FIRST) != NULL;
}

static int outside_all(void)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    return player && first_scene() && *(BYTE **)(player + 0x610) == first_scene() && inner_scene(first_scene());
}

/* How many of the scenes here aren't on the map. Also logs them all, from the outside in. */
static int count_unmapped(void)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER), *scene;
    char line[300] = "";
    int depth = 0, length = 0, n = 0;
    for (scene = first_scene(); scene && depth < 16 && length < 230; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, TYPE_SUBSCENE);
        BYTE *place = list && list->count ? *(BYTE **)(list->items[0] + SCENE_PLACE) : NULL;
        if (list && list->count && !place) n++;
        length += snprintf(line + length, sizeof line - length, " %.24s%s", place ? *(const char **)(place + PLACE_NAME) : "-", player && scene == *(BYTE **)(player + 0x610) ? " (you)" : "");
    }
    mega->log("scenes:%s", line);
    return n;
}

static int trip_ringed;                 /* only a planet with rings will do */
static int travelling;                  /* the game is still on its way */
static int trip_next;                   /* what the trip to a random planet waits for, see run_trip */
#define TOO_FAR_OFF   100000.0f        /* m. A city's map is moved so that he's always near its middle */
static int lost_the_map(void)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    float *at = (float *)(player + 0x194);
    return player && !*(BYTE **)(player + GOING_TO) && (fabsf(at[0]) > TOO_FAR_OFF || fabsf(at[1]) > TOO_FAR_OFF || fabsf(at[2]) > TOO_FAR_OFF);
}

/* Which city the map is around now. The game knows it a moment after a trip, -1 until then. */
#define TOWN          0xa8b71c
#define TOWN_NUMBER   0x260             /* in CITIES */
static char last_trip[128];
static float game_height(const float *at);
static void move_player(BYTE *player, const float *to);
static int here_already(const char *city)
{
    BYTE *town = GLOBAL(BYTE *, TOWN), *player = GLOBAL(BYTE *, PLAYER);
    const City *list = GLOBAL(const City *, CITIES);
    int number = town ? *(int *)(town + TOWN_NUMBER) : -1, i;
    if (!player || player[0x620] || lost_the_map()) return 0;          /* 0x620: in space */
    for (i = 0; i < 3; i++) if (!(fabsf(((float *)(player + 0x194))[i]) < 20000)) return 0;
    if (list && number >= 0 && number < GLOBAL(int, CITIES + 4)) return list[number].name && !strcmp(list[number].name, city);
    return !strcmp(last_trip, city);
}
/* The game's own trip to the city you're in throws you out of it on the next frame, and then it crashes. */
static void go_to_middle(void)
{
    float to[3] = {0, 1000, 0};
    to[1] += 500 - game_height(to);
    if (!(to[1] > 0 && to[1] < 20000)) to[1] = 1000;
    move_player(GLOBAL(BYTE *, PLAYER), to);
}

#ifdef TEST_LINK
static void test_scenes(const char *when);
#endif
static void do_jobs_once(void)
{
    DWORD now = GetTickCount();
    if (want_city[0]) go_on.city[0] = go_on.second = 0;         /* another trip was picked meanwhile */
    else if (go_on.city[0] && now - go_on.since >= HOME_WAIT) {
        strcpy(want_city, go_on.city);
        go_on.city[0] = 0;
        go_on.second = 1;
    }
    if (want_city[0]) {
        char text[256], city[sizeof want_city + 4], picked[sizeof want_city];
        int planet = want_city[0] == '@', ready;
        strcpy(city, want_city);
        strcpy(picked, want_city);
        trip_next = 0;
        want_city[0] = 0;       /* first, because travelling updates the player again */
        check_map();
        if (!strcmp(city, GALAXY)) {
            ready = make_galaxy_place(city, sizeof city, 0);
            snprintf(text, sizeof text, "CScriptTeleportPlayer { pos { \"%s\" { 0.0 0.0 0.0 } } pitch -0.42 }", city);
        } else if (!strcmp(city, ANY_PLANET) || !strcmp(city, ANY_RINGED)) {
            trip_ringed = !strcmp(city, ANY_RINGED);
            ready = make_galaxy_place(city, sizeof city, 1);
            snprintf(text, sizeof text, "CScriptTeleportPlayer { pos { \"%s\" { 0.0 0.0 0.0 } } }", city);
            trip_next = ready;
        } else if (planet) {
            char body[sizeof want_city];
            strcpy(body, city + 1);
            ready = !home_gone() && make_planet_place(body, city, sizeof city);
            snprintf(text, sizeof text, "CScriptTeleportPlayer { pos { \"%s\" { 0.0 %.1f 0.0 } } pitch -1.5 }", city, view_height(body));
        } else {
            ready = !home_gone() && !is_destroyed("earth") && make_place(city);
            snprintf(text, sizeof text, "CScriptTeleportPlayer { pos { \"%s\" { 0.0 500.0 0.0 } } }", city);
        }
        if (ready && strncmp(city, "go_galaxy", 9) && (count_unmapped() || outside_all()) && !go_on.second && make_home_place()) {
            mega->log("going to the Milky Way first, %s comes after that", city);
            strcpy(go_on.city, picked);
            go_on.since = now;
            strcpy(city, HOME_FIRST);
            snprintf(text, sizeof text, "CScriptTeleportPlayer { pos { \"%s\" { 0.0 0.0 0.0 } } }", city);
        }
        go_on.second = 0;
        if (ready) {
            mega->log("going to %s", city);
#ifdef TEST_LINK
            test_scenes("before");
#endif
            stop_breaking();
            clear_remains();
            {
                BYTE *fake = nowhere();
                HANDLE watcher;
                int n = fake ? fill_places(NULL, fake) : 0;
                if (n) mega->log("%d scenes here aren't on the map", n);
                travel.gave_up = travel.steps = 0;
                trip_fake = fake;
                travelling = 1;
                watcher = start_watch();
                if (!planet && strncmp(city, "go_", 3) && here_already(city)) { mega->log("he's in %s already", city); go_to_middle(); }
                else run_commands(text);
                /* Now and then the game puts him at the new city but leaves the map where it was, so he's thousands of km off. It
                 * takes that for space, throws the city away while it's still being drawn, and crashes. Going there again helps. */
                for (n = 0; n < 5 && !planet && strncmp(city, "go_", 3) && !travel.gave_up && lost_the_map(); n++) {
                    mega->log("the map didn't come along, going there again");
                    run_commands(text);
                }
                end_watch(watcher);
                trip_fake = NULL;
                travelling = 0;
                if (fake) fill_places(fake, NULL);
            }
            mega->log("travel done");
            snprintf(last_trip, sizeof last_trip, "%s", city);
#ifdef TEST_LINK
            test_scenes("after");
#endif
            if (rogue.on && !travel.gave_up && !strcmp(city, arenas[arena.city].name)) arrive();
            if (travel.gave_up) { trip_next = go_on.city[0] = 0; say("Couldn't get there. If that keeps happening, restart the game"); }
        } else {
            mega->log("could not find %s on the map", city);
            say(!strncmp(city, "go_galaxy", 9) ? "Couldn't find a galaxy" : planet || home_gone() || is_destroyed("earth") ? "It isn't there any more" : "The game can't find that city");
        }
    }
    if (want_spawn) {
        char text[512];
        int n = next_kind >= 0 ? 1 : want_spawn, i, chosen = enemy;
        int enemy = next_kind >= 0 ? next_kind : chosen;
        want_spawn = 0;
        before_spawn(next_kind);
        next_kind = -1;
        mega->log("spawning %d x %s", n, enemies[enemy].name);
        run_commands("CScriptSetVariable { \"in_mission\" \"yes\" } CScriptSetVariable { \"ufo_spawn\" \"\" } CScriptSetVariable { \"ia\" \"enabled\" }");
        if (enemy == COUNT(enemies) - 1)
            run_commands("CScriptSetVariable { \"max_runes_attacks\" \"1000\" } CScriptSetVariable { \"runes_move\" \"yes\" }");
        snprintf(text, sizeof text, "CScriptSpawnObject { object UFO { %s } }", enemies[enemy].parts);
        if (strstr(text, "ufo_delusion")) { want_spawn = n - 1; n = 1; }     /* one each frame, see tidy_groups */
        for (i = 0; i < n; i++) run_commands(text);
        fighting = 1;
        fight_check = now + 3000;
    }
    if (want_clear) {
        int n;
        want_clear = 0;
        forget_enemies();
        n = remove_everywhere(TYPE_UFO);
        n += remove_everywhere(TYPE_BOMB) + remove_everywhere(TYPE_GRAVITY_BOMB) + remove_everywhere(TYPE_DRILL_BOMB);
        run_commands("CScriptRemoveObject { type \"DISINTEGRATOR_WAVES\" } CScriptSetVariable { \"in_mission\" \"no\" }");
        mega->log("K: removing %d things", n);
        fighting = 0;
        clear_check = now + 1000;
    }
    enemy_count = count_everywhere(TYPE_UFO);
    if (clear_check && (int)(now - clear_check) >= 0) {
        clear_check = 0;
        mega->log("K: %d enemies left", enemy_count);
        if (enemy_count) say("%d enemies are still here", enemy_count);
        else say("Enemies removed");
    }
    if (fighting && (int)(now - fight_check) >= 0) {
        fight_check = now + 1000;
        if (!enemy_count) {
            fighting = 0;
            run_commands("CScriptSetVariable { \"in_mission\" \"no\" }");
        }
    }
}

/* A command can make the game update the player again before it's finished, which
 * would bring us back here. Only the first call may do anything. */
static void do_jobs(void)
{
    static int busy;
    if (busy) return;
    busy = 1;
    tidy_groups();
    do_jobs_once();
    busy = 0;
}

#define EARTH            0xa8b7fc       /* the Earth, or NULL */
#define ABOVE_GROUND     0xc98          /* CPlayer: metres */
#define ABOVE_SEA        0xca4
#define UNDER_WATER      0xcf4          /* CPlayer: set below -1.5 m on Earth */
static DWORD sea_logged;
#define NEAR_PLANET      0x614          /* CPlayer: the planet it's at */
/* The planet's name, as the game's own files have it. */
static const char *planet_name(BYTE *planet)
{
    const char *name = planet ? *(const char **)(planet + 8) : NULL;
    return !planet ? "none" : name && *name ? name : "unnamed";
}

static void forget_smoke(void);
/* Another city: its buildings have the same numbers as the last one's, and it's whole. So is one that was destroyed, when he comes back. */
static void watch_town(void)
{
    BYTE *town = GLOBAL(BYTE *, TOWN);
    int number = town ? *(int *)(town + TOWN_NUMBER) : -1;
    if (number < 0 || number == towns.here || travelling) return;
    if (towns.here >= 0) forget_smoke();
    towns.here = number;
    mega->log("he's in city %d", number);
}

/* The game restarts Free Mode by itself a little after a megaton destroys a city
 * or the Earth. Only the Earth's restart is let through: with a city gone there's
 * plenty left to play. How long the game waits tells them apart: 21.5 s for the
 * Earth, 20 s or less for anything else. */
static int earth;                       /* the restart that's coming is for the Earth */
static void watch_restart(BYTE *player)
{
    BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
    BYTE *scene = first_scene();
    List *managers = scene ? objects(scene, TYPE_SUBSCENE) : NULL;
    BYTE *timer;
    player[CASUALTIES_COUNT] = 0;
    if (!managers || !managers->count) return;
    timer = managers->items[0] + RESTART_IN;
    if (*(int *)timer == -1) {
        earth = 0;
    } else if (!earth && *(float *)timer > 20.8f && planet && planet != GLOBAL(BYTE *, EARTH)) {
        mega->log("planet breaking up: %s. Stopped the restart", planet_name(planet));
        say("The planet is breaking up");
        *(int *)timer = -1;
    } else if (!earth && *(float *)timer > 20.8f) {
        earth = 1;
        mega->log("the game restarts in %.1f s (the Earth is breaking up)", *(float *)timer);
        say("The Earth is breaking up. The game restarts in %.0f s", *(float *)timer);
    } else if (!earth) {
        mega->log("stopped a restart that was due in %.1f s", *(float *)timer);
        if (!city_gone) did(DID_CITIES, 1);
        city_gone = 1;
        *(int *)timer = -1;
    }
}

/* The game can't go on without the Earth. When the mod is what ends it, the game restarts like it does after its own megaton. */
static void end_of_earth(void)
{
    BYTE *scene = first_scene();
    List *managers = scene ? objects(scene, TYPE_SUBSCENE) : NULL;
    if (!managers || !managers->count || *(int *)(managers->items[0] + RESTART_IN) != -1) return;
    *(float *)(managers->items[0] + RESTART_IN) = 21.5f;
    earth = 1;
    mega->log("the Earth is gone, the game restarts in 21.5 s");
}

typedef void (__thiscall *UpdateFn)(BYTE *, float);

/* ------------------------------------------------------ planet breaker
 * The game has a real explosion for the Earth, but only for a megaton held for 30
 * seconds that comes down within 30 degrees of straight down. Aimed flatter than
 * that, nothing much happens. So a planet breaker aimed anywhere but up is turned
 * to go straight down, and if the game still lets it fizzle out, the mod starts
 * the same explosion where it landed. */
#define SHOT_UPDATE_SLOT 0xa020d0       /* CShoot's update */
#define DEFORMER         0xa8b708       /* bends the ground to follow the Earth; NULL out in space */
#define SHOT_AT          0x19c
#define SHOT_WAY         0x1b4
#define SHOT_VELOCITY    0x1c0
#define SHOT_HIT_AT      0x214
#define SHOT_HIT         0x234          /* the object it hit, or NULL */
#define SHOT_SPEED       0x240
#define SHOT_GONE        0x244          /* how far it has flown, and how far it can */
#define SHOT_RANGE       0x248
#define SHOT_KIND        0x25c          /* 1: the player's megaton */
#define SHOT_LANDED      0x266
#define SHOT_BREAKER     0x267          /* breaks the planet */
#define SHOT_NUMBER      0x268
static float charge;                    /* how long the last shot was held */
static UpdateFn real_shot_update;

static void break_planet(const float *at, const float *way)
{
    float place[4];
    void *blast;
    ((float *(__thiscall *)(void *, float *, const float *))AT(0x5d5200))(GLOBAL(void *, DEFORMER), place, at);
    blast = ((void *(__thiscall *)(void *))AT(0x630520))(GLOBAL(void *, 0xa97f04));
    ((void (__thiscall *)(void *, const float *, const float *, int))AT(0x70d000))(blast, place, way, 1);
}
static void (*start_blast)(const float *, const float *) = break_planet;

/* A planet takes 8.5 s to go; a second blast on it meanwhile would be one too many. */
static DWORD breaking_until;
static int doomed(void)
{
    return breaking_until && (int)(breaking_until - GetTickCount()) > 0;
}

/* The class of a game object, from the type information the compiler left. */
static const char *class_name(BYTE *object)
{
    BYTE *table = object ? *(BYTE **)object : NULL, *type;
    if (!table || table < base || table >= base + EXE_SIZE) return "nothing";
    table = *(BYTE **)(table - 4);
    if (!table || table < base || table >= base + EXE_SIZE) return "unknown";
    type = *(BYTE **)(table + 12);
    return type && type >= base && type < base + EXE_SIZE ? (const char *)type + 8 : "unknown";
}

/* True when the game has just begun to blow up the planet by itself. */
/* The scene that holds the planets, or NULL. The game's own search (0x466220) makes new objects when there is none. */
static BYTE *planet_scene(void)
{
    BYTE *scene;
    int depth = 0;
    for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
        List *list = objects(scene, 0xa88d24);
        if (list && list->count) return scene;
    }
    return NULL;
}

/* Work in another scene for a moment, with the game's own code for it. */
static void enter_scene(BYTE *step, BYTE *scene)
{
    ((void *(__thiscall *)(void *, void *))AT(0x45ab80))(step, scene);
}
static void leave_scene(BYTE *step)
{
    ((void (__thiscall *)(void *))AT(0x88b0c0))(step + 0x20);
    GLOBAL(void *, 0xa9ce48) = *(void **)(step + 0x10);
    GLOBAL(BYTE, 0xa8171c) = 1;
    **(void ***)(step + 4) = *(void **)step;
}

static void (*step_in)(BYTE *, BYTE *) = enter_scene, (*step_out)(BYTE *) = leave_scene;   /* tests replace these */

/* ---- the supernova. The game has no explosion for a star, so this makes one: the star pulses
 * faster and faster and swells, the screen goes white, and behind the white the star is gone.
 * The glow, sparks, shaking, shock ring and sound come from the game's planet explosion, minus its rocks. */
#define PLANET_KIND      0x1a8          /* 0 rock, 1 gas, 2 star, 3 neutron star, 4 black hole. The game only breaks 0 */
#define TYPE_PLANET      0xa88d24
#define TYPE_RING        0xa88cc0       /* a planet's rings are an asteroid field of their own, "saturn_ring" */
#define SIZE             0xd0           /* three numbers: x, y, z */
#define AIR_COLOR        (0x1a4 + 0x6c) /* red, green, blue: what a star is coloured with */
#define NOVA_BLAST       6.0f           /* the game's shock ring and sound start here */
typedef struct StarLook StarLook;
/* In space, the game lights everything from the nearest star, and turns that light off when there is none. On the ground it has
 * another light that stays. So planets went black when their star blew up, until you got close. The light now stays where the
 * star was. Only the light is told about it, or the game would draw a star there too. */
#define NEAREST_STAR     0xa8b800
#define STAR_LIGHT       0x308
#define CAMERA           0xa9ce48
static struct { int going, known, empty; float at[3], color[3]; char near_[4][48]; } dusk;       /* near_: the planets it shines on */
static BYTE *light_star;                /* the star the light comes from */
static BYTE __attribute__((aligned(16))) gone_star[0x500];
static void (__cdecl *real_nearest)(void);

static void keep_light(const float *at, const float *color)
{
    memcpy(dusk.at, at, sizeof dusk.at);
    memcpy(dusk.color, color, sizeof dusk.color);
    dusk.going = 1;
    dusk.known = dusk.empty = 0;
    mega->log("its light stays at %.1f %.1f %.1f", at[0], at[1], at[2]);
}
/* How far the camera is from a spot. */
static float from_camera(const float *at)
{
    const float *eye = (const float *)(GLOBAL(BYTE *, CAMERA) + 0x200);
    float d[3] = {eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
/* The next star can be close enough for the game to know about it. It would light the planets from the wrong side, so the
 * star that's gone keeps doing it for as long as it's the nearest. */
static void pick_light(void)
{
    static int said;
    BYTE *star = GLOBAL(BYTE *, NEAREST_STAR);
    float gone = 0, other = 0;
    light_star = star;
    if (!dusk.going) { said = 0; return; }
    if (star) {
        if (*(int *)(star + 0xe0) && *(int *)(star + 0x70) == -1) ((void (__thiscall *)(BYTE *))AT(0x80a030))(star);
        other = from_camera((float *)(star + (*(int *)(star + 0xe0) ? 0xa0 : 0x60)));
    }
    gone = from_camera(dusk.at);
    if (!star || gone <= other) {
        memcpy(gone_star + 0x60, dusk.at, sizeof dusk.at);      /* where it is, when it's not part of something else */
        memcpy(gone_star + AIR_COLOR, dusk.color, sizeof dusk.color);
        *(float *)(gone_star + AIR_COLOR + 12) = 1;
        *(float *)(gone_star + STAR_LIGHT) = 1;
        light_star = gone_star;
    }
    if (said != (light_star == star ? 1 : 2)) {
        said = light_star == star ? 1 : 2;
        mega->log("light from %s: that one is %.0f away, the next star %.0f", said == 2 ? "the star that's gone" : "the next star", gone, star ? other : -1);
    }
}
static void __cdecl my_nearest(void) { real_nearest(); pick_light(); }

static int connect_light(void)
{
    static const DWORD reads[] = {0x6c957e, 0x6c9651, 0x6c968b, 0x6c96dd};
    BYTE *call = AT(0x6c92ba), *first = AT(reads[0]);
    DWORD old;
    int i;
    if (call[0] != 0xe8 || call + 5 + *(int *)(call + 1) != (BYTE *)AT(0x5f3730)) return 0;
    for (i = 0; i < COUNT(reads); i++) {
        BYTE *code = AT(reads[i]);
        if (*(BYTE **)(code + (*code == 0xa1 ? 1 : 2)) != (BYTE *)AT(NEAREST_STAR)) return 0;
    }
    if (!VirtualProtect(call, first + 0x200 - call, PAGE_EXECUTE_READWRITE, &old)) return 0;
    real_nearest = (void (__cdecl *)(void))AT(0x5f3730);
    pick_light();
    for (i = 0; i < COUNT(reads); i++) {
        BYTE *code = AT(reads[i]);
        *(BYTE ***)(code + (*code == 0xa1 ? 1 : 2)) = &light_star;
    }
    *(int *)(call + 1) = (int)((BYTE *)my_nearest - (call + 5));
    VirtualProtect(call, first + 0x200 - call, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, first + 0x200 - call);
    return 1;
}

static struct { BYTE *star; float time, size, color[3]; int going, kind, belts, layer; float next, middle[3], seen_from[3], radius; const StarLook *look; } nova;

/* A gas planet: shivers and falls in on itself, slowly and then all at once, and bursts. */
static void gas_look(float time, float *size, float *light, float *white)
{
    float along = time / NOVA_BLAST;
    if (along > 1) along = 1;
    *size = 1 - 0.88f * along * along * along + 0.012f * (float)sin(time * 25) * along * (1 - along) * 4;
    *light = 1 + 2 * along * along;
    *white = time < NOVA_BLAST - 0.2f ? 0 : time < NOVA_BLAST ? (time - NOVA_BLAST + 0.2f) * 4 : 0.8f - (time - NOVA_BLAST) / 1.5f;
    if (*white < 0) *white = 0;
}

#define NOVA_FALL        1.3f           /* the last moment, when it falls in on itself */
/* How big, how bright and how white at a moment. */
static void nova_look(float time, float *size, float *light, float *white)
{
    float along = time / NOVA_BLAST, beat;
    if (along > 1) along = 1;
    beat = (float)sin(6.2832 * (0.5 * time + 0.35 * time * time));      /* half a beat a second, then up to 4.7 */
    *size = 1 + 0.6f * along * along * along + 0.05f * beat * (0.3f + along);
    if (time > NOVA_BLAST - NOVA_FALL) *size *= 1 - 0.85f * powf(time < NOVA_BLAST ? (time - NOVA_BLAST + NOVA_FALL) / NOVA_FALL : 1, 2);
    *light = 1 + 3 * along * along + 0.6f * beat * along;
    *white = time < NOVA_BLAST - 0.12f ? 0 : time < NOVA_BLAST ? (time - NOVA_BLAST + 0.12f) / 0.12f :
             time < NOVA_BLAST + 0.4f ? 1 : 1 - (time - NOVA_BLAST - 0.4f) / 2.5f;
    if (*white < 0) *white = 0;
}

static void resize(BYTE *object, float size)
{
    ((void (__thiscall *)(void *, float))AT(0x47fe90))(object, size);
}

/* One of the game's effects by name. The parts numbered in skip (bits) are left out if the effect has exactly that many parts. */
static BYTE *start_effect(const char *name, const float *at, float size, unsigned parts, unsigned skip)
{
    static const float straight[4] = {0, 0, 0, 1};
    BYTE *effect = NULL, *made;
    void **list, *kept[32];
    unsigned i, count;
    ((char (__thiscall *)(BYTE **, const char *, int))AT(0x892a50))(&effect, name, 0);
    if (!effect) { mega->log("no effect called %s", name); return NULL; }
    list = *(void ***)(effect + 0x20);
    count = *(unsigned *)(effect + 0x24);
    if (count != parts || count > 32) { if (skip) mega->log("%s has %u parts, not %u", name, count, parts); skip = 0; }
    for (i = 0; skip && i < count; i++) { kept[i] = list[i]; if (skip >> i & 1) list[i] = NULL; }
    made = ((BYTE *(__thiscall *)(BYTE **, void *, const float *, const float *, float, void *, int, float))AT(0x892ac0))
        (&effect, NULL, at, straight, size, NULL, 1, 1);
    for (i = 0; skip && i < count; i++) list[i] = kept[i];
    return made;
}
static void play_effect(const char *name, const float *at, float size, unsigned parts, unsigned skip)
{
    start_effect(name, at, size, parts, skip);
}

/* The game's effects are made for the Earth. While a star or gas planet goes, some of their settings are
 * changed, and put back afterwards. Each change is found again by effect and part when it's put back. */
#define COMMON           "planet_explosion_common"
#define WAKE             "planet_wake"          /* what the flying bits of COMMON leave behind them */
#define RING             ((BYTE *)AT(0xa01018)) /* what kind of part it is */
#define BITS             ((BYTE *)AT(0xa048c4))
#define GPU_BITS         ((BYTE *)AT(0xa04f84))
#define EFFECT_TIME      24.0f          /* 6 s wait, 10 s of ring, then the last gas, and some to spare */
static struct { const char *effect; int parts, part, offset; BYTE *kind; DWORD old; } changed[160];
static int changes;
static float effect_left;

static BYTE *find_part(const char *name, int parts, int part, BYTE *kind)
{
    BYTE *effect = NULL, *found;
    ((char (__thiscall *)(BYTE **, const char *, int))AT(0x892a50))(&effect, name, 0);
    if (!effect || *(int *)(effect + 0x24) != parts) return NULL;
    found = (*(BYTE ***)(effect + 0x20))[part];
    return found && (!kind || *(BYTE **)found == kind) ? found : NULL;
}
static BYTE *(*get_part)(const char *, int, int, BYTE *) = find_part;

/* offset is into the part, or below 0 into the points of the curve or colour curve there: -(where * 1000 + byte). */
static DWORD *setting(BYTE *part, int offset)
{
    if (offset >= 0) return (DWORD *)(part + offset);
    offset = -offset;
    return (DWORD *)(*(BYTE **)(part + offset / 1000) + offset % 1000);
}
static void change(const char *effect, int parts, int part, BYTE *kind, int offset, DWORD value)
{
    BYTE *found = get_part(effect, parts, part, kind);
    if (!found || changes == COUNT(changed)) { mega->log("couldn't change part %d of %s", part, effect); return; }
    changed[changes].effect = effect; changed[changes].parts = parts; changed[changes].part = part;
    changed[changes].offset = offset; changed[changes].kind = kind; changed[changes++].old = *setting(found, offset);
    *setting(found, offset) = value;
}
static DWORD bits(float value) { DWORD d; memcpy(&d, &value, 4); return d; }

/* A number that can follow a curve: the value, how random it is, then the points (time, value). */
static void change_curve_of(BYTE *kind, const char *effect, int parts, int part, int offset, float value)
{
    BYTE *found = get_part(effect, parts, part, kind);
    int i, points = found ? *(int *)(found + offset + 12) : 0;
    change(effect, parts, part, kind, offset, bits(value));
    for (i = 0; i < points && i < 4; i++) change(effect, parts, part, kind, -((offset + 8) * 1000 + i * 8 + 4), bits(value));
}
static void change_curve(const char *effect, int parts, int part, int offset, float value)
{
    change_curve_of(BITS, effect, parts, part, offset, value);
}
static void change_colour_of(BYTE *kind, const char *effect, int parts, int part, int offset, const float *colour)
{
    BYTE *found = get_part(effect, parts, part, kind);
    int i, c, points = found ? *(int *)(found + offset + 20) : 0;
    for (c = 0; c < 3; c++) change(effect, parts, part, kind, offset + c * 4, bits(colour[c]));
    for (i = 0; i < points && i < 4; i++)
        for (c = 0; c < 3; c++) change(effect, parts, part, kind, -((offset + 16) * 1000 + i * 20 + 4 + c * 4), bits(colour[c]));
}
static void change_colour(const char *effect, int parts, int part, int offset, const float *colour)
{
    change_colour_of(BITS, effect, parts, part, offset, colour);
}
static void put_effects_back(void)
{
    while (changes > 0) {
        BYTE *found = get_part(changed[changes - 1].effect, changed[changes - 1].parts, changed[changes - 1].part, changed[changes - 1].kind);
        changes--;
        if (found) *setting(found, changed[changes].offset) = changed[changes].old;
    }
}

/* The ring grows 6 a second for 10 s whatever explodes: right for the Earth, but it never gets out of a star. */
static void fit_ring(float times)
{
    change(COMMON, 11, 1, RING, 0x10, bits(6 * times));
    change(COMMON, 11, 1, RING, 0x14, bits(0.1f / times));      /* the pattern on it, stretched to match */
}

/* Gas: the bits that fly out in all directions stay flat instead, keep up with the ring, and
 * leave a trail of gas in the planet's colour. The trails thin out and fade as they go. */
static void gas_disk(const float *colour)
{
    int c, part;
    for (c = 0; c < 3; c++) change(COMMON, 11, 1, RING, 0x1c + c * 4, bits(colour[c]));
    for (part = 4; part <= 5; part++) {
        change(COMMON, 11, part, BITS, 0x78, part == 4 ? 20 : 50);              /* how many */
        change(COMMON, 11, part, BITS, 0x64 + 4, bits(0.06f));                  /* how far up or down */
        change_curve(COMMON, 11, part, 0x28, 1);                                /* starts at the small core */
    }
    change_curve(COMMON, 11, 5, 0x3c, 6.5f);                                    /* speed, just ahead of the ring */
    change_curve(COMMON, 11, 5, 0xd4, 9);                                       /* seconds */
    change_colour(WAKE, 1, 0, 0x11c, colour);
    change_curve(WAKE, 1, 0, 0x14c, 1.4f);                                      /* bigger, softer puffs */
}

/* What colour a gas planet's gas is. The game keeps that in pictures, so the known ones are listed. */
static void gas_colour(BYTE *planet, float *colour)
{
    static const struct { const char *name; float colour[3]; } known[] = {
        {"jupiter", {1.0f, 0.72f, 0.48f}}, {"saturn", {1.0f, 0.86f, 0.58f}}, {"uranus", {0.55f, 0.92f, 1.0f}}, {"neptune", {0.35f, 0.52f, 1.0f}}};
    float most = 0;
    int i;
    memcpy(colour, planet + AIR_COLOR, 3 * sizeof *colour);
    for (i = 0; i < COUNT(known); i++) if (!strcmp(planet_name(planet), known[i].name)) memcpy(colour, known[i].colour, sizeof known[i].colour);
    for (i = 0; i < 3; i++) if (colour[i] > most) most = colour[i];
    if (!(most > 0.05f)) { colour[0] = 1; colour[1] = 0.8f; colour[2] = 0.6f; most = 1; }
    for (i = 0; i < 3; i++) colour[i] /= most;
}

/* What a star's explosion looks like, by the colour of the star. Clouds: outside, inside, between. */
enum { YELLOW, RED, BLUE };
struct StarLook { float blast[3], cloud[3][3], dying[3]; };
static const StarLook star_looks[] = {
    {{1, 0.64f, 0.28f}, {{1, 0.2f, 0.12f}, {0.25f, 0.5f, 1}, {0.25f, 1, 0.6f}}, {2.4f, 0.2f, 0.02f}},
    {{1, 0.16f, 0.06f}, {{1, 0.05f, 0.08f}, {1, 0.45f, 0.18f}, {1, 0.12f, 0.45f}}, {1.8f, 0.05f, 0.02f}},
    {{0.22f, 0.52f, 1}, {{0.42f, 0.2f, 1}, {0.6f, 0.85f, 1}, {0.1f, 0.75f, 1}}, {0.06f, 0.4f, 2.6f}}};
/* The light it gives: yellow 1 .8 .5, red 1 .35 .3, blue .7 .9 1 */
static int star_kind(const float *air)
{
    return air[2] > air[0] * 1.1f ? BLUE : air[1] < air[0] * 0.75f ? RED : YELLOW;
}
/* Everything in the game's explosion that's yellow, and the flares. Yellow stars keep the game's own colours. */
#define RAYS_COLOUR      0x48
static void star_blast(const StarLook *look)
{
    static const float game_rays[3] = {1.5f, 0.96f, 0.42f};
    BYTE *rays = get_part("planet_explosion", 1, 0, NULL);
    float bright[3];
    int i;
    if (look == &star_looks[YELLOW]) return;
    for (i = 0; i < 3; i++) { bright[i] = look->blast[i] * 1.5f; change(COMMON, 11, 1, RING, 0x1c + i * 4, bits(look->blast[i])); }
    if (rays && !memcmp(rays + RAYS_COLOUR, game_rays, sizeof game_rays)) change_colour_of(NULL, "planet_explosion", 1, 0, RAYS_COLOUR, bright);
    else mega->log("couldn't colour the light rays");
    for (i = 4; i <= 6; i++) change_colour(COMMON, 11, i, 0x11c, look->blast);
    change_colour_of(GPU_BITS, COMMON, 11, 10, 0x11c, look->blast);
    change_colour(WAKE, 1, 0, 0x11c, look->blast);
    for (i = 1; i <= 2; i++) change_colour("planetary_explosion_pre", 3, i, 0x11c, look->blast);
}

static int make_unit(float *v);
/* The colours of its layers, from the outside in, and of what's left. */
static void gas_colours(BYTE *planet, float tint[4][3])
{
    static const struct { const char *name; float tint[4][3]; } known[] = {
        {"jupiter", {{1, 0.8f, 0.6f}, {0.95f, 0.45f, 0.2f}, {0.65f, 0.28f, 0.14f}, {1, 0.6f, 0.34f}}},
        {"saturn", {{1, 0.9f, 0.66f}, {0.95f, 0.74f, 0.42f}, {0.75f, 0.5f, 0.24f}, {1, 0.78f, 0.45f}}},
        {"uranus", {{0.62f, 0.96f, 1}, {0.35f, 0.8f, 0.9f}, {0.2f, 0.55f, 0.75f}, {0.45f, 0.88f, 1}}},
        {"neptune", {{0.45f, 0.65f, 1}, {0.2f, 0.4f, 1}, {0.16f, 0.2f, 0.8f}, {0.25f, 0.45f, 1}}}};
    static const float light[4] = {1, 0.8f, 0.6f, 0.9f}, deep[4] = {1, 1.5f, 2.2f, 1.3f};
    float colour[3];
    int i, k;
    for (i = 0; i < COUNT(known); i++) if (!strcmp(planet_name(planet), known[i].name)) { memcpy(tint, known[i].tint, sizeof known[i].tint); return; }
    gas_colour(planet, colour);
    for (i = 0; i < 4; i++) for (k = 0; k < 3; k++) tint[i][k] = light[i] * powf(colour[k], deep[i]);
}

/* A planet's rings, or -1 when it has none. Saturn's are called saturn_ring. Planets the game makes up have
 * other names for theirs, so what counts is where they are: around the planet's middle, where nothing else is. */
static void refresh_planet(BYTE *planet) { ((void (__thiscall *)(BYTE *))AT(0x80a030))(planet); }
static void (*do_refresh)(BYTE *) = refresh_planet;
static int ring_place(BYTE *scene, const char *planet, const float *middle, float radius)
{
    List *rings = objects(scene, TYPE_RING);
    char name[72];
    unsigned i;
    int k, found = -1;
    float best = radius * 0.5f;
    snprintf(name, sizeof name, "%s_ring", planet);
    for (i = 0; rings && i < rings->count; i++) {
        BYTE *ring = rings->items[i];
        const float *at = (float *)(ring + 0x60);
        float gap = 0;
        if (ring[0x1c] & 8) continue;
        if (!strcmp(planet_name(ring), name)) return i;
        if (*(void **)(ring + 0xe0)) {          /* it hangs on something, so its own place isn't the real one */
            if (*(int *)(ring + 0x70) == -1) do_refresh(ring);
            at = (float *)(ring + 0xa0);
        }
        for (k = 0; k < 3; k++) gap += (at[k] - middle[k]) * (at[k] - middle[k]);
        if ((gap = sqrtf(gap)) < best) { best = gap; found = i; }
    }
    return found;
}
/* Which way the rings lie: 3 directions, the second one straight up from them, and then how big they are next to Saturn's. */
#define RING_EDGE        2.27f          /* Saturn's outer edge, in planet sizes */
static int find_ring(BYTE *scene, const char *planet, const float *middle, float radius, float *out)
{
    int k, i = ring_place(scene, planet, middle, radius);
    BYTE *ring;
    float edge;
    if (i < 0) return 0;
    ring = objects(scene, TYPE_RING)->items[i];
    if (*(int *)(ring + 0x70) == -1) do_refresh(ring);
    memcpy(out, ring + 0x70, 12 * sizeof *out);
    for (k = 0; k < 3; k++) if (!make_unit(out + k * 4)) return 0;
    edge = *(float *)(ring + 0x1e0) / radius;
    out[12] = edge > 1.3f && edge < 6 ? edge / RING_EDGE : 1;
    mega->log("its ring is called \"%s\" and is %.2f planets big", planet_name(ring), edge);
    return 1;
}
static void remove_rings(BYTE *scene, const char *planet, const float *middle, float radius);

static int dress(BYTE *scene, BYTE *planet, const float *ring);
static void put_aside(void);
static int start_nova(BYTE *scene, BYTE *star)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    float middle[3], radius, ring[13];
    int ringed;
    if (nova.going) return 0;
    put_aside();
    memcpy(middle, ((float *(__thiscall *)(void *))AT(0x44b430))(star), sizeof middle);
    radius = ((float (__thiscall *)(void *))AT(0x44b500))(star);
    earn_planet(star, *(int *)(star + PLANET_KIND));
    nova.star = star;
    nova.time = nova.next = 0;
    nova.layer = 0;
    memcpy(nova.middle, middle, sizeof middle);
    memcpy(nova.seen_from, scene + 0x2e0, sizeof nova.seen_from);
    nova.radius = radius;
    nova.size = *(float *)(star + SIZE);
    memcpy(nova.color, star + AIR_COLOR, sizeof nova.color);
    nova.going = 1;
    nova.kind = *(int *)(star + PLANET_KIND);
    mega->log("%s: %s, radius %.2f, size %.2f, colour %.2f %.2f %.2f", nova.kind == 2 ? "supernova" : "gas planet", planet_name(star), radius, nova.size, nova.color[0], nova.color[1], nova.color[2]);
    nova.look = &star_looks[YELLOW];
    if (nova.kind == 2) {
        nova.look = &star_looks[star_kind(nova.color)];
        mega->log("a %s star", nova.look == &star_looks[RED] ? "red" : nova.look == &star_looks[BLUE] ? "blue" : "yellow");
    }
    ringed = nova.kind == 1 && find_ring(scene, planet_name(star), middle, radius, ring);
    step_in(step, scene);
    nova.belts = dress(scene, star, ringed ? ring : NULL);
    put_effects_back();
    effect_left = EFFECT_TIME;
    fit_ring(radius > 6.37f ? radius / 6.37f : 1);
    if (nova.kind == 2) {
        star_blast(nova.look);
        play_effect("planet_explosion", middle, radius / 6.37f, 0, 0);
        play_effect(COMMON, middle, radius / 6.37f, 11, 3 << 8);
    } else {
        float colour[3];
        gas_colour(star, colour);
        gas_disk(colour);
        play_effect(COMMON, middle, radius / 6.37f, 11, 1 << 6 | 7 << 8);      /* no glare, rocks or sparks */
    }
    step_out(step);
    return 1;
}

/* ---- rocky planets. The game breaks these itself: the planet wobbles for 6 s and bursts. This adds
 * to that: eruptions all over the side you see, faster and faster, then a flash, more sparks and
 * blasts among the pieces. The game's own pieces get bigger, and their trails hang around and cool from yellow to red. */
#define ONLY_SPARKS      0x3ff          /* what to skip of COMMON's 11 parts */
static int chunks_going(void);
#define ERUPTION         "planetary_explosion_pre"      /* 3 parts: sound, fire, smoke. Made for a city seen from space */
#define ROCK_END         13.5f
static struct { int going, count, ringed; char planet[64]; float time, next, middle[3], seen_from[3], radius; BYTE *object; } rock;
static void dress_rock(BYTE *scene, BYTE *planet, const float *ring);
static void (*do_play)(const char *, const float *, float, unsigned, unsigned) = play_effect;

static float dot(const float *a, const float *b);
static float chance(float low, float high) { return low + (high - low) * rand() / RAND_MAX; }

/* Seconds until the next eruption, and how big it is for a planet of radius 1. */
static float eruption_gap(float time)
{
    float along = time / NOVA_BLAST;
    if (time >= NOVA_BLAST) return 0.1f + (time - NOVA_BLAST) * 0.04f;
    return 0.45f - 0.4f * along;
}
static float eruption_size(float time)
{
    return time < NOVA_BLAST ? 24 + 30 * time / NOVA_BLAST : 54 - 4 * (time - NOVA_BLAST);      /* then embers */
}

/* Before the burst on the ground, facing the player. After it anywhere among the pieces. */
static void eruption_place(float time, float *at)
{
    float way[3], out = 1.06f, side = 0;          /* just clear of the wobbling ground */
    int i;
    do for (i = 0; i < 3; i++) way[i] = chance(-1, 1); while (!make_unit(way));
    for (i = 0; i < 3; i++) side += way[i] * (rock.seen_from[i] - rock.middle[i]);
    if (time >= NOVA_BLAST) out = chance(0.2f, 0.8f + (time - NOVA_BLAST) * 0.3f);
    else if (chunks_going() && rand() & 1) out = chance(0.5f, 0.9f);       /* inside, seen through the cracks */
    if (time < NOVA_BLAST && side < 0) for (i = 0; i < 3; i++) way[i] = -way[i];
    for (i = 0; i < 3; i++) at[i] = rock.middle[i] + way[i] * out * rock.radius;
}

static void rock_settings(float radius)
{
    static const float hot[3] = {1, 0.6f, 0.3f}, cold[3] = {0.75f, 0.13f, 0.03f}, glare[3] = {0.55f, 0.4f, 0.2f};
    int part, i;
    put_effects_back();
    effect_left = EFFECT_TIME;
    fit_ring(radius > 6.37f ? radius / 6.37f : 1);
    for (part = 4; part <= 5; part++) change(COMMON, 11, part, BITS, 0x78, 48);     /* how many, was 30 */
    change_curve(COMMON, 11, 4, 0x3c, 3);                                           /* half of them stay close, was 12 */
    change(COMMON, 11, 4, BITS, 0x3c + 4, bits(2));                                 /* speeds that differ, so they fill the space */
    change(COMMON, 11, 5, BITS, 0x3c + 4, bits(8));
    for (part = 8; part <= 9; part++) {                                             /* the rocks */
        change_curve_of(GPU_BITS, COMMON, 11, part, 0x14c, part == 8 ? 0.11f : 0.36f);
        change(COMMON, 11, part, GPU_BITS, 0x14c + 4, bits(part == 8 ? 0.05f : 0.2f));
    }
    for (i = 0; i < 3; i++) {
        change(WAKE, 1, 0, BITS, -((0x11c + 16) * 1000 + 4 + i * 4), bits(hot[i]));
        change(WAKE, 1, 0, BITS, -((0x11c + 16) * 1000 + 20 + 4 + i * 4), bits(cold[i]));
    }
    change_curve(WAKE, 1, 0, 0xd4, 9);
    change_colour(COMMON, 11, 6, 0x11c, glare);                                     /* the glare hides less of it */
}

static void start_rock(BYTE *planet, const float *from)
{
    BYTE *scene = planet_scene();
    float ring[13];
    memset(&rock, 0, sizeof rock);
    memcpy(rock.middle, ((float *(__thiscall *)(void *))AT(0x44b430))(planet), sizeof rock.middle);
    memcpy(rock.seen_from, from, sizeof rock.seen_from);
    rock.object = planet;
    rock.radius = ((float (__thiscall *)(void *))AT(0x44b500))(planet);
    if (!(rock.radius > 0)) return;
    snprintf(rock.planet, sizeof rock.planet, "%s", planet_name(planet));
    mega->log("rocky planet: %s, radius %.2f", planet_name(planet), rock.radius);
    if (scene && find_ring(scene, rock.planet, rock.middle, rock.radius, ring)) {
        rock.ringed = 1;
        dress_rock(scene, planet, ring);
    }
    rock_settings(rock.radius);
    do_play(COMMON, rock.middle, rock.radius / 6.37f * 1.8f, 11, ONLY_SPARKS);      /* these wait for the burst by themselves */
    rock.going = 1;
}

/* The game restarts soon after the Earth is gone, and then there's a new one. */
static int rock_is_back(BYTE *scene)
{
    List *planets = objects(scene, TYPE_PLANET);
    unsigned i;
    if (!strcmp(rock.planet, "unnamed")) return 0;      /* its neighbours have no name either */
    for (i = 0; planets && i < planets->count; i++)
        if (!(planets->items[i][0x1c] & 8) && !strcmp(planet_name(planets->items[i]), rock.planet)) return 1;
    return 0;
}

/* The planet is gone by then, so its rings go too. */
static void lose_ring(void)
{
    BYTE *scene = rock.ringed ? planet_scene() : NULL;
    rock.ringed = 0;
    if (scene) remove_rings(scene, rock.planet, rock.middle, rock.radius);
}

static void run_rock(float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene;
    float at[3], white;
    int made = 0;
    if (!rock.going || seconds <= 0) return;
    rock.time += seconds;
    if (rock.time >= rock.next) {
        if (!(scene = planet_scene()) || rock_is_back(scene)) {
            mega->log("the extra blasts stop after %.1f s", rock.time);
            rock.going = 0;
            mega->flash(0);
            return;
        }
        step_in(step, scene);
        for (; rock.time >= rock.next && rock.time < ROCK_END - 0.5f && made < 3; made++) {
            eruption_place(rock.time, at);
            do_play(ERUPTION, at, rock.radius * eruption_size(rock.time) * chance(0.7f, 1.4f), 3, 1 | 4);
            rock.next += eruption_gap(rock.time);
            rock.count++;
        }
        if (made == 3 || rock.time >= ROCK_END - 0.5f) rock.next = rock.time + 0.05f;       /* a slow frame: don't catch up */
        step_out(step);
    }
    if (rock.time >= NOVA_BLAST + 0.1f) lose_ring();          /* the flash hides it, and the pieces take over */
    white = rock.time < NOVA_BLAST ? 0 : 1.1f - (rock.time - NOVA_BLAST) / 0.45f;
    if (rock.time < NOVA_BLAST + 2) mega->flash(white > 1 ? 1 : white > 0 ? white : 0);
    if (rock.time >= ROCK_END) { mega->log("%d extra blasts", rock.count); rock.going = 0; }
}

/* ---- the pieces. The game's own way is to peel the skin off the planet. Instead its model gets cut
 * into solid chunks of rock. The game has a cutter too, but that leaves holes and takes a second. The chunks sit together at first, crack open, and fly apart in the burst. */
#define TYPE_PIECE       0xa75bc8
#define PEELS_SKIN       0x71d070       /* thiscall(peeler, &model, matrix, 0x17, name, vector) */
#define SKIN_PEELS       0x7268fd
#define CHUNKS           26
#define CHUNKS_END       45.0f
#define SPLITS           4              /* a big chunk splits again on its way, into this many at most */
#define PIECES           (CHUNKS * 3)
/* middle, way, axis, speed and spin are the big chunk's. The rest is for after the split: when, the piece's
 * own middle, how fast it leaves the others, and how much faster or slower it turns than before. */
typedef struct { BYTE *object; float middle[3], way[3], axis[3], speed, spin; int core, leader; float split, own[3], leave[3], twist; } Chunk;
static struct { int count; float time, size; BYTE *scene; float __attribute__((aligned(16))) matrix[16]; Chunk chunk[PIECES + 1]; } chunks;

static int chunks_going(void) { return chunks.count > 0; }

static void times(const float *a, const float *b, float *out)
{
    int i, j;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++)
        out[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

/* How far a chunk is from its place, for a planet of radius 1, and how far it has turned. */
static float chunk_gap(float time, float speed)
{
    float along = time / NOVA_BLAST, after = time - NOVA_BLAST;
    if (after <= 0) return 0.004f + 0.13f * along * along;
    return 0.134f + speed * ((1 - expf(-after * 0.4f)) / 0.4f + after * 0.03f);
}
static float chunk_turn(float time, float spin)
{
    float along = time / NOVA_BLAST, after = time - NOVA_BLAST;
    return after <= 0 ? 0.1f * spin * along * along : spin * (0.1f + after);
}

static void turn_matrix(const float *axis, float turn, float *m)
{
    float c = cosf(turn), s = sinf(turn), x = axis[0], y = axis[1], z = axis[2];
    float out[16] = {c + x * x * (1 - c), x * y * (1 - c) + z * s, x * z * (1 - c) - y * s, 0,
                     x * y * (1 - c) - z * s, c + y * y * (1 - c), y * z * (1 - c) + x * s, 0,
                     x * z * (1 - c) + y * s, y * z * (1 - c) - x * s, c + z * z * (1 - c), 0, 0, 0, 0, 1};
    memcpy(m, out, sizeof out);
}
/* Turn (and scale) around this point, and then move. */
static void around(float *m, const float *point, const float *move)
{
    int i, j;
    for (j = 0; j < 3; j++) {
        m[12 + j] = point[j] + move[j];
        for (i = 0; i < 3; i++) m[12 + j] -= point[i] * m[i * 4 + j];
    }
}

/* The chunk turns around its own middle, moves, and then goes where the planet was. After the split a piece
 * keeps the speed it had as a part of the turning chunk, and drifts away from the others. */
static void chunk_matrix(const Chunk *k, float time, float size, const float *planet, float *out)
{
    float whole = k->split > 0 && time > k->split ? k->split : time, after = time - whole;
    float gap = chunk_gap(time, k->speed) * size, shrink = time > CHUNKS_END - 3 ? (CHUNKS_END - time) / 3 : 1;
    float m[16], own[16], both[16], move[3];
    int i, j;
    if (k->core) { shrink = 1 + gap / size; gap = 0; if (time > NOVA_BLAST) shrink *= 1 - (time - NOVA_BLAST) / 0.25f; }     /* it goes during the white flash */
    if (shrink < 0.001f) shrink = 0.001f;
    turn_matrix(k->axis, chunk_turn(whole, k->spin), m);
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) m[i * 4 + j] *= shrink;
    for (j = 0; j < 3; j++) move[j] = k->way[j] * gap;
    around(m, k->middle, move);
    if (after > 0) {
        float from[3];
        for (i = 0; i < 3; i++) from[i] = k->own[i] - k->middle[i];
        turn_matrix(k->axis, (k->spin + k->twist) * after, own);
        for (i = 0; i < 3; i++) {
            float swing = (k->axis[(i + 1) % 3] * from[(i + 2) % 3] - k->axis[(i + 2) % 3] * from[(i + 1) % 3]) * k->spin;
            move[i] = (k->leave[i] * size + swing) * after;
        }
        around(own, k->own, move);
        times(own, m, both);
        times(both, planet, out);
    } else times(m, planet, out);
}

static void place_object(BYTE *object, const float *matrix)
{
    float __attribute__((aligned(16))) m[16], turn[4], scale[4];
    memcpy(m, matrix, sizeof m);
    ((void (__thiscall *)(float *, float *, float *))AT(0x458120))(m, scale, turn);
    ((void (__thiscall *)(BYTE *, float *, float *, float *))AT(0x80c4e0))(object, m, turn, scale);
}
static void place_chunk(Chunk *k, const float *matrix) { place_object(k->object, matrix); }

typedef void (__stdcall *LockFn)(void *);
static void drop_model(BYTE **model)
{
    if (!*model || GLOBAL(BYTE, 0xa97ce0)) return;
    GLOBAL(LockFn, 0x9ea170)(AT(0xa97d0c));         /* the game's own lock for these */
    ((void (__thiscall *)(BYTE **, BYTE **))AT(0x8611e0))(model, model);
    GLOBAL(LockFn, 0x9ea16c)(AT(0xa97d0c));
    *model = NULL;
}

/* The middle of a model and how far it reaches from there. 0 when it has no points of its own. */
static float model_size(BYTE *model, float *middle)
{
    const float *at = *(const float **)(model + 0x1c);
    unsigned count = *(unsigned *)(model + 0x20), i, j;
    float low[3], high[3], most = 0;
    if (!at || !count) return 0;
    for (j = 0; j < 3; j++) low[j] = high[j] = at[j];
    for (i = 1; i < count; i++) for (j = 0; j < 3; j++) {
        if (at[i * 3 + j] < low[j]) low[j] = at[i * 3 + j];
        if (at[i * 3 + j] > high[j]) high[j] = at[i * 3 + j];
    }
    for (j = 0; j < 3; j++) { middle[j] = (low[j] + high[j]) / 2; most += (high[j] - low[j]) * (high[j] - low[j]); }
    return sqrtf(most) / 2;
}

/* ---- the cutter. Each chunk is everything closest to its own centre, a random spot in the planet. All of it
 * happens in a slightly bent copy of the planet, so the breaks come out rough, and two neighbours still fit together. */
typedef struct { float q[3], at[3], face[3], uv[2], deep; unsigned from; } Corner;
typedef struct { Corner *corner; unsigned count, room; unsigned *index, corners; } Heap;     /* 3 corners for every triangle, or 3 numbers in index after weld() */
#define MAX_PARTS        6
typedef struct { Heap ground[MAX_PARTS], rock, hot, bright; float middle[3]; } Chunkful;
typedef struct { const float *at; const DWORD *facing, *uv; const unsigned *index; unsigned count, corners, parts, end[MAX_PARTS]; } Ball;

static float half_to_float(unsigned h)
{
    int power = h >> 10 & 31;
    float v = power ? ldexpf(1024 + (h & 1023), power - 25) : ldexpf(h & 1023, -24);
    return h & 0x8000 ? -v : v;
}
static unsigned float_to_half(float v)
{
    unsigned sign = v < 0 ? 0x8000 : 0, n;
    int power;
    v = fabsf(v);
    if (!(v > 6e-5f)) return sign;
    if (v > 65000) v = 65000;
    v = frexpf(v, &power);
    n = (unsigned)(v * 2048 + 0.5f);            /* 1024 to 2048 */
    if (n == 2048) { n = 1024; power++; }
    return sign | (power + 14) << 10 | (n - 1024);
}
static DWORD pack_way(const float *v)
{
    DWORD out = 0;
    int i;
    for (i = 0; i < 3; i++) out |= (DWORD)(BYTE)(signed char)(v[i] * 127 + (v[i] < 0 ? -0.5f : 0.5f)) << i * 8;
    return out;
}

static unsigned bend_seed;
static float grain(int x, int y, int z, int which)
{
    unsigned h = x * 374761393u + y * 668265263u + z * 2147483647u + which * 1274126177u + bend_seed;
    h = (h ^ h >> 13) * 1274126177u;
    return ((h ^ h >> 16) & 0xffff) / 32767.5f - 1;
}
/* Smooth random numbers, 3 at a time, that depend on the place only. */
static void wave(const float *q, float times_over, float strength, float *add)
{
    int cell[3], i, x, y, z;
    float in[3];
    for (i = 0; i < 3; i++) { float v = q[i] * times_over; cell[i] = (int)v; if (v < cell[i]) cell[i]--; v -= cell[i]; in[i] = v * v * (3 - 2 * v); }
    for (x = 0; x < 2; x++) for (y = 0; y < 2; y++) for (z = 0; z < 2; z++) {
        float part = strength * (x ? in[0] : 1 - in[0]) * (y ? in[1] : 1 - in[1]) * (z ? in[2] : 1 - in[2]);
        for (i = 0; i < 3; i++) add[i] += part * grain(cell[0] + x, cell[1] + y, cell[2] + z, i);
    }
}
/* 0 at the ground, where the breaks are clean, and 1 from a bit below it, where they're rough. */
static float roughness(const float *q)
{
    float down = (0.97f - sqrtf(dot(q, q))) / 0.12f;
    return down < 0 ? 0 : down > 1 ? 1 : down * down * (3 - 2 * down);
}
static void bend_by(const float *q, float *add)
{
    float rough = roughness(q);
    add[0] = add[1] = add[2] = 0;
    wave(q, 2.6f, 0.075f, add);
    wave(q, 7, 0.026f + 0.004f * rough, add);
    wave(q, 17, 0.009f + 0.004f * rough, add);
}
/* From the bent copy to the real planet. The ground stays exactly where it is. */
static void bend(const float *q, float *at)
{
    float add[3], out = sqrtf(dot(q, q)), now, fix;
    int i;
    bend_by(q, add);
    for (i = 0; i < 3; i++) at[i] = q[i] + add[i];
    now = sqrtf(dot(at, at));
    fix = out < 0.7f ? 0 : out > 1 ? 1 : (out - 0.7f) / 0.3f;
    if (now > 0.001f) for (i = 0; i < 3; i++) at[i] *= 1 + fix * (out / now - 1);
}
/* And back, for a point on the ground. */
static void unbend(const float *at, float *q)
{
    float add[3], v[3];
    int i, again;
    for (i = 0; i < 3; i++) q[i] = at[i];
    for (again = 0; again < 10; again++) {
        float scale;
        bend_by(q, add);
        for (i = 0; i < 3; i++) v[i] = q[i] + add[i];
        scale = sqrtf(dot(v, v));               /* bend() gives v / scale, for a point at 1 */
        for (i = 0; i < 3; i++) v[i] = at[i] * scale - add[i];
        if (!make_unit(v)) return;
        for (i = 0; i < 3; i++) q[i] = v[i];
    }
}

static int put_triangle(Heap *heap, const Corner *a, const Corner *b, const Corner *c)
{
    if (heap->count + 3 > heap->room) {
        unsigned room = heap->room ? heap->room * 2 : 384;
        Corner *more = realloc(heap->corner, room * sizeof *more);
        if (!more) return 0;
        heap->corner = more;
        heap->room = room;
    }
    heap->corner[heap->count++] = *a;
    heap->corner[heap->count++] = *b;
    heap->corner[heap->count++] = *c;
    return 1;
}

/* Triangles next to each other have the same corners. This keeps one of each, so there's a lot less to draw. */
static void weld(Heap *heap)
{
    unsigned size = 64, kept = 0, i, *table, *index;
    if (!heap->count || heap->index) return;
    while (size < heap->count * 2) size *= 2;
    table = calloc(size, sizeof *table);
    index = malloc(heap->count * sizeof *index);
    if (!table || !index) { free(table); free(index); return; }        /* it works without */
    for (i = 0; i < heap->count; i++) {
        const DWORD *bits = (const DWORD *)&heap->corner[i];
        unsigned h = 0, k, at;
        for (k = 0; k < sizeof(Corner) / 4; k++) h = (h ^ bits[k]) * 16777619u;
        for (at = (h ^ h >> 15) & (size - 1); table[at] && memcmp(&heap->corner[table[at] - 1], bits, sizeof(Corner)); at = (at + 1) & (size - 1)) {}
        if (!table[at]) { heap->corner[kept] = heap->corner[i]; table[at] = ++kept; }
        index[i] = table[at] - 1;
    }
    free(table);
    heap->index = index;
    heap->corners = heap->count;
    heap->count = heap->room = kept;
    index = realloc(heap->corner, kept * sizeof *heap->corner);
    if (index) heap->corner = (Corner *)index;
}
static void drop_heap(Heap *heap)
{
    free(heap->corner);
    free(heap->index);
    memset(heap, 0, sizeof *heap);
}

#define MAX_SIDES        24
/* Keep the part of a flat shape that's closer to centre a than to centre b. */
static int clip(Corner *shape, int sides, const float *a, const float *b)
{
    Corner out[MAX_SIDES];
    float way[3], far_away, side[MAX_SIDES];
    int i, j, k, count = 0, all = 1;
    for (i = 0; i < 3; i++) way[i] = b[i] - a[i];
    far_away = (dot(b, b) - dot(a, a)) / 2;
    for (i = 0; i < sides; i++) { side[i] = dot(shape[i].q, way) - far_away; if (side[i] > 0) all = 0; }
    if (all) return sides;
    for (i = 0; i < sides; i++) {
        j = (i + 1) % sides;
        if (side[i] <= 0 && count < MAX_SIDES) out[count++] = shape[i];
        if ((side[i] <= 0) != (side[j] <= 0) && count < MAX_SIDES) {
            float part = side[i] / (side[i] - side[j]), *to = (float *)&out[count];
            const float *from = (const float *)&shape[i], *next = (const float *)&shape[j];
            for (k = 0; k < 11; k++) to[k] = from[k] + part * (next[k] - from[k]);
            out[count++].from = shape[part < 0.5f ? i : j].from;
        }
    }
    memcpy(shape, out, count * sizeof *out);
    return count < 3 ? 0 : count;
}

/* Which chunks there are, and the pieces each of them splits into later. */
typedef struct { int chunks, first[CHUNKS + 1]; float centre[CHUNKS][3], middle[CHUNKS][3], part[PIECES][3]; unsigned seed; } Plan;

static int nearest_centre(const float *q, const float (*centre)[3], int count)
{
    int i, best = 0;
    float least = 1e9f;
    for (i = 0; i < count; i++) {
        float v[3] = {q[0] - centre[i][0], q[1] - centre[i][1], q[2] - centre[i][2]}, d = dot(v, v);
        if (d < least) { least = d; best = i; }
    }
    return best;
}

/* Keep what's in chunk a. b is a neighbour that needs no check. */
static int clip_to_chunk(Corner *shape, int sides, const Plan *plan, int a, int b)
{
    int k;
    for (k = 0; sides && k < plan->chunks; k++) if (k != a && k != b) sides = clip(shape, sides, plan->centre[a], plan->centre[k]);
    return sides;
}
/* The sides of chunk a, and 0 when a small triangle is surely outside one of them. Most are, and this is quicker than cutting them. */
typedef struct { int count; float way[CHUNKS][3], limit[CHUNKS]; } Sides;
static void sides_of(const Plan *plan, int a, int b, Sides *to)
{
    const float *mine = plan->centre[a];
    int i, k;
    for (to->count = k = 0; k < plan->chunks; k++) {
        const float *other = plan->centre[k];
        if (k == a || k == b) continue;
        for (i = 0; i < 3; i++) to->way[to->count][i] = other[i] - mine[i];
        to->limit[to->count++] = (dot(other, other) - dot(mine, mine)) / 2;
    }
}
static int near_chunk(const Corner *t, const Sides *s)
{
    int k;
    for (k = 0; k < s->count; k++) {
        const float *w = s->way[k];
        float limit = s->limit[k];
        if (t[0].q[0] * w[0] + t[0].q[1] * w[1] + t[0].q[2] * w[2] > limit && t[1].q[0] * w[0] + t[1].q[1] * w[1] + t[1].q[2] * w[2] > limit &&
            t[2].q[0] * w[0] + t[2].q[1] * w[1] + t[2].q[2] * w[2] > limit) return 0;
    }
    return 1;
}
static int clip_to_piece(Corner *shape, int sides, const Plan *plan, int chunk, int a, int b)
{
    int k;
    for (k = plan->first[chunk]; sides && k < plan->first[chunk + 1]; k++) if (k != a && k != b) sides = clip(shape, sides, plan->part[a], plan->part[k]);
    return sides;
}
static int nearest_piece(const float *q, const Plan *plan)
{
    int chunk = nearest_centre(q, plan->centre, plan->chunks), first = plan->first[chunk];
    return first + nearest_centre(q, &plan->part[first], plan->first[chunk + 1] - first);
}

/* Rock doesn't break with sharp edges. Below the ground, near an edge of the piece (where two of its sides meet), this moves
 * a point inwards, in some places more than in others. It depends on the place only, so the sides still meet. */
#define CHIP_WIDE        0.10f
#define CHIP_DEEP        0.06f
static void side_gap(const float *q, const float *mine, const float *other, float *gap)
{
    float way[3] = {other[0] - mine[0], other[1] - mine[1], other[2] - mine[2]};
    float d = ((dot(other, other) - dot(mine, mine)) / 2 - dot(q, way)) / sqrtf(dot(way, way));
    if (d < gap[0]) { gap[1] = gap[0]; gap[0] = d; }
    else if (d < gap[1]) gap[1] = d;
}
static void chip(const float *q, const Plan *plan, int piece, float *at)
{
    float gap[2] = {1 - sqrtf(dot(q, q)), 9}, add[3] = {0}, in[3], much, edge, rough = roughness(q);       /* the two nearest sides */
    int chunk = 0, k;
    if (rough <= 0) return;
    while (plan->first[chunk + 1] <= piece) chunk++;
    for (k = 0; k < plan->chunks; k++) if (k != chunk) side_gap(q, plan->centre[chunk], plan->centre[k], gap);
    for (k = plan->first[chunk]; k < plan->first[chunk + 1]; k++) if (k != piece) side_gap(q, plan->part[piece], plan->part[k], gap);
    if (gap[1] >= CHIP_WIDE) return;
    edge = gap[1] > 0 ? 1 - gap[1] / CHIP_WIDE : 1;
    wave(q, 9, 0.6f, add);
    wave(q, 23, 0.5f, add);
    much = 0.4f + add[0];
    much = CHIP_DEEP * rough * edge * edge * (much < 0.08f ? 0.08f : much > 1 ? 1 : much);
    for (k = 0; k < 3; k++) in[k] = plan->part[piece][k] - q[k];
    if (make_unit(in)) for (k = 0; k < 3; k++) at[k] += in[k] * much;
}

/* The ground: whole triangles go to the piece they're in, the ones on a crack get cut. */
static int share_ground(const Ball *ball, float size, const Plan *plan, Chunkful *into)
{
    float (*q)[3] = malloc(ball->count * sizeof *q);
    BYTE *in = malloc(ball->count);
    unsigned i, t, part = 0;
    int ok = q && in, j, k, n, a, sides, most;
    for (i = 0; ok && i < ball->count; i++) {
        float at[3] = {ball->at[i * 3] / size, ball->at[i * 3 + 1] / size, ball->at[i * 3 + 2] / size};
        unbend(at, q[i]);
        in[i] = nearest_piece(q[i], plan);
    }
    for (t = 0; ok && t + 2 < ball->corners; t += 3) {
        Corner whole[3], most_of[MAX_SIDES], shape[MAX_SIDES];
        while (part + 1 < ball->parts && t >= ball->end[part]) part++;
        for (k = 0; k < 3; k++) {
            unsigned v = ball->index[t + k];
            if (v >= ball->count) { ok = 0; break; }
            memcpy(whole[k].q, q[v], sizeof whole[k].q);
            for (j = 0; j < 3; j++) { whole[k].at[j] = ball->at[v * 3 + j]; whole[k].face[j] = (signed char)(ball->facing[v] >> j * 8) / 127.0f; }
            whole[k].uv[0] = half_to_float(ball->uv[v] & 0xffff);
            whole[k].uv[1] = half_to_float(ball->uv[v] >> 16);
            whole[k].from = v;
        }
        if (!ok) break;
        n = in[whole[0].from];
        if (in[whole[1].from] == n && in[whole[2].from] == n) { ok = put_triangle(&into[n].ground[part], &whole[0], &whole[1], &whole[2]); continue; }
        for (a = 0; ok && a < plan->chunks; a++) {
            memcpy(most_of, whole, sizeof whole);
            if (!(most = clip_to_chunk(most_of, 3, plan, a, a))) continue;
            for (n = plan->first[a]; ok && n < plan->first[a + 1]; n++) {
                memcpy(shape, most_of, most * sizeof *shape);
                sides = clip_to_piece(shape, most, plan, a, n, n);
                for (k = 2; ok && k < sides; k++) ok = put_triangle(&into[n].ground[part], &shape[0], &shape[k - 1], &shape[k]);
            }
        }
    }
    free(q);
    free(in);
    return ok;
}

/* A corner of a broken face: where it really is, which way the rock faces there, and its spot on the rock picture. */
static void work_out_corner(Corner *c, float size, const Plan *plan, int piece, const float *right, const float *up, const float *way)
{
    float beside[3], above[3], a[3], b[3];
    int i;
    bend(c->q, c->at);
    for (i = 0; i < 3; i++) { beside[i] = c->q[i] + right[i] * 0.012f; above[i] = c->q[i] + up[i] * 0.012f; }
    bend(beside, a);
    bend(above, b);
    chip(c->q, plan, piece, c->at);
    chip(beside, plan, piece, a);
    chip(above, plan, piece, b);
    for (i = 0; i < 3; i++) { a[i] -= c->at[i]; b[i] -= c->at[i]; }
    for (i = 0; i < 3; i++) c->face[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
    if (!make_unit(c->face)) memcpy(c->face, way, sizeof c->face);
    beside[0] = beside[1] = beside[2] = 0;
    wave(c->q, 9, 0.12f, beside);
    c->deep = sqrtf(dot(c->q, c->q)) + beside[0];
    c->uv[0] = dot(c->q, right) * 1.6f;
    c->uv[1] = dot(c->q, up) * 1.6f;
    c->from = 0;
    for (i = 0; i < 3; i++) c->at[i] *= size;
}
/* Triangles next to each other share their corners, so most have been worked out already. */
static struct Known { float q[3], way[3]; int piece; Corner corner; } known[4096];
static void finish_corner(Corner *c, float size, const Plan *plan, int piece, const float *right, const float *up, const float *way)
{
    DWORD bits[3], h;
    struct Known *k;
    memcpy(bits, c->q, sizeof bits);
    h = (bits[0] * 374761393u ^ bits[1] * 668265263u ^ bits[2] * 1274126177u) + piece * 2654435761u;
    k = &known[(h ^ h >> 15) & 4095];
    if (k->piece != piece + 1 || memcmp(k->q, c->q, sizeof k->q) || memcmp(k->way, way, sizeof k->way)) {
        memcpy(k->q, c->q, sizeof k->q);
        memcpy(k->way, way, sizeof k->way);
        k->piece = piece + 1;
        work_out_corner(c, size, plan, piece, right, up, way);
        k->corner = *c;
    } else *c = k->corner;
}

/* How hot the rock is, from how far out it is: glowing veins nearly up to the ground, and hot all over near the middle. */
static float vein_heat(float deep) { float heat = (0.93f - deep) / 0.55f; return heat < 0 ? 0 : heat > 1 ? 1 : heat; }
static float lava_part(float heat) { return heat < 0.45f ? 0 : heat > 1 ? 1 : (heat - 0.45f) / 0.55f; }
static float ember_heat(float deep) { float heat = (0.66f - deep) / 0.5f; return heat < 0 ? 0 : heat > 1 ? 1 : heat * heat; }

typedef struct { float size, way[3], right[3], up[3]; } Sheet;
/* One flat shape of a broken face, for the piece in front of it or the one behind it. */
static int put_face(const Sheet *sheet, Corner *shape, int sides, int behind, const Plan *plan, int piece, Chunkful *all)
{
    Chunkful *into = &all[piece];
    int i, j, k, ok = 1;
    for (i = 0; i < sides; i++) {
        finish_corner(&shape[i], sheet->size, plan, piece, sheet->right, sheet->up, sheet->way);
        if (behind) for (j = 0; j < 3; j++) shape[i].face[j] *= -1;
    }
    for (k = 2; ok && k < sides; k++) {
        const Corner *a = &shape[0], *b = &shape[k - 1], *c = &shape[k];
        const Corner *second = behind ? c : b, *third = behind ? b : c;
        ok = put_triangle(&into->rock, a, second, third);
        if (ok && (vein_heat(a->deep) > 0 || vein_heat(b->deep) > 0 || vein_heat(c->deep) > 0)) ok = put_triangle(&into->hot, a, second, third);
        if (ok && (a->deep + b->deep + c->deep) / 3 < 0.4f) ok = put_triangle(&into->bright, a, second, third);
    }
    return ok;
}

/* The broken faces between chunks a and b: a round sheet through the planet, cut down to where both of them meet.
 * Or, when a and b are the same, between the pieces pa and pb of that chunk. */
#define RINGS            25
#define SPOKES           120
static int share_face(float size, const Plan *plan, int a, int b, int pa, int pb, Chunkful *into)
{
    const float *front = a == b ? plan->part[pa] : plan->centre[a], *back = a == b ? plan->part[pb] : plan->centre[b];
    Sheet sheet;
    Sides limits;
    float round[SPOKES][2];
    float *way = sheet.way, *right = sheet.right, *up = sheet.up, out, wide, len = 0;
    int i, j, k, ring, spoke, half, sides, ok = 1;
    sheet.size = size;
    for (i = 0; i < 3; i++) { way[i] = back[i] - front[i]; len += way[i] * way[i]; }
    len = sqrtf(len);
    out = (dot(back, back) - dot(front, front)) / 2 / len;
    if (out >= 1 || out <= -1) return 1;
    wide = sqrtf(1 - out * out);
    make_unit(way);
    for (k = 0, i = 1; i < 3; i++) if (fabsf(way[i]) < fabsf(way[k])) k = i;
    for (i = 0; i < 3; i++) up[i] = (i == k) - way[i] * way[k];
    make_unit(up);
    for (i = 0; i < 3; i++) right[i] = up[(i + 1) % 3] * way[(i + 2) % 3] - up[(i + 2) % 3] * way[(i + 1) % 3];
    sides_of(plan, a, b, &limits);
    for (spoke = 0; spoke < SPOKES; spoke++) { round[spoke][0] = cosf(6.2831853f * spoke / SPOKES); round[spoke][1] = sinf(6.2831853f * spoke / SPOKES); }
    for (ring = 0; ok && ring < RINGS; ring++) for (spoke = 0; ok && spoke < SPOKES; spoke++) for (half = 0; ok && half < 2; half++) {
        static const char ring_of[2][3] = {{0, 1, 1}, {0, 1, 0}}, spoke_of[2][3] = {{0, 0, 1}, {0, 1, 1}};
        Corner shape[MAX_SIDES], part[MAX_SIDES];
        if (!ring && half) continue;
        memset(shape, 0, 3 * sizeof *shape);
        for (i = 0; i < 3; i++) {
            float r = wide * (ring + ring_of[half][i]) / RINGS, *turn = round[(spoke + spoke_of[half][i]) % SPOKES];
            for (j = 0; j < 3; j++) shape[i].q[j] = way[j] * out + (right[j] * turn[0] + up[j] * turn[1]) * r;
        }
        if (!near_chunk(shape, &limits) || !(sides = clip_to_chunk(shape, 3, plan, a, b))) continue;
        if (a == b) {
            if (!(sides = clip_to_piece(shape, sides, plan, a, pa, pb))) continue;
            memcpy(part, shape, sides * sizeof *part);
            ok = put_face(&sheet, part, sides, 0, plan, pa, into) && put_face(&sheet, shape, sides, 1, plan, pb, into);
            continue;
        }
        for (j = 0; j < 2; j++) for (k = plan->first[j ? b : a]; ok && k < plan->first[(j ? b : a) + 1]; k++) {
            memcpy(part, shape, sides * sizeof *part);
            ok = put_face(&sheet, part, clip_to_piece(part, sides, plan, j ? b : a, k, k), j, plan, k, into);
        }
    }
    return ok;
}

static void drop_chunkfuls(Chunkful *it, int count)
{
    int i, k;
    for (i = 0; i < count; i++) {
        for (k = 0; k < MAX_PARTS; k++) drop_heap(&it[i].ground[k]);
        drop_heap(&it[i].hot);
        drop_heap(&it[i].bright);
        drop_heap(&it[i].rock);
    }
}

/* Where the chunks are, and how each splits later. The bigger, the more pieces. */
#define SAMPLES          6000
static void make_plan(Plan *plan)
{
    static float spot[SAMPLES][3];
    static BYTE in[SAMPLES];
    float apart = 0.36f;
    int size[CHUNKS] = {0}, i, j, k, tries, total = 0;
    memset(plan, 0, sizeof *plan);
    plan->chunks = CHUNKS;
    for (i = 0; i < CHUNKS; i++) for (tries = 0; ; tries++) {
        float d = 9, *at = plan->centre[i];
        for (j = 0; j < 3; j++) at[j] = chance(-0.95f, 0.95f);
        if (dot(at, at) > 0.9f) continue;
        for (j = 0; j < i; j++) {
            float *to = plan->centre[j], v[3] = {at[0] - to[0], at[1] - to[1], at[2] - to[2]}, now = sqrtf(dot(v, v));
            if (now < d) d = now;
        }
        if (d > apart) break;
        if (tries > 60) { apart *= 0.9f; tries = 0; }
    }
    for (i = 0; i < SAMPLES; i++) {
        do for (j = 0; j < 3; j++) spot[i][j] = chance(-1, 1); while (dot(spot[i], spot[i]) > 1);
        in[i] = k = nearest_centre(spot[i], plan->centre, CHUNKS);
        size[k]++;
        for (j = 0; j < 3; j++) plan->middle[k][j] += spot[i][j];
    }
    for (i = 0; i < CHUNKS; i++) {
        int parts = 1 + size[i] * CHUNKS / SAMPLES + (rand() & 1), room = PIECES - total - (CHUNKS - 1 - i);
        if (parts > SPLITS) parts = SPLITS;
        if (size[i] < SAMPLES / CHUNKS / 3) parts = 1;
        if (parts > room) parts = room;
        plan->first[i] = total;
        for (j = 0; j < 3; j++) plan->middle[i][j] = size[i] ? plan->middle[i][j] / size[i] : plan->centre[i][j];
        memcpy(plan->part[total++], parts == 1 ? plan->middle[i] : plan->centre[i], sizeof *plan->part);
        if (parts > 1) for (total--, k = 0; k < parts; k++, total++) {
            float best = -1;                    /* of some spots inside, the one farthest from the others */
            for (tries = 0, j = rand() % SAMPLES; tries < 12; j = (j + 1) % SAMPLES) {
                float d = 9;
                int m;
                if (in[j] != i) continue;
                tries++;
                for (m = plan->first[i]; m < total; m++) {
                    float *to = plan->part[m], v[3] = {spot[j][0] - to[0], spot[j][1] - to[1], spot[j][2] - to[2]}, now = dot(v, v);
                    if (now < d) d = now;
                }
                if (d > best) { best = d; memcpy(plan->part[total], spot[j], sizeof *plan->part); }
                if (!k) break;
            }
        }
    }
    plan->first[CHUNKS] = total;
}

static int cut_rock(float size, Plan *plan, Chunkful *into)
{
    int i, j, a, b, ok = 1, count;
    bend_seed = rand() * 32768u + rand();
    memset(known, 0, sizeof known);
    make_plan(plan);
    plan->seed = bend_seed;
    count = plan->first[CHUNKS];
    memset(into, 0, count * sizeof *into);
    for (i = 0; ok && i < CHUNKS; i++) for (j = i + 1; ok && j < CHUNKS; j++) ok = share_face(size, plan, i, j, 0, 0, into);
    for (i = 0; ok && i < CHUNKS; i++)
        for (a = plan->first[i]; ok && a < plan->first[i + 1]; a++) for (b = a + 1; ok && b < plan->first[i + 1]; b++) ok = share_face(size, plan, i, i, a, b, into);
    for (i = 0; ok && i < count; i++) { weld(&into[i].rock); weld(&into[i].hot); weld(&into[i].bright); }
    if (!ok) drop_chunkfuls(into, count);
    return ok;
}
static int cut_ground(const Ball *ball, float size, const Plan *plan, Chunkful *into)
{
    int i, k, count = plan->first[CHUNKS];
    bend_seed = plan->seed;             /* a star or gas planet may have used another one meanwhile */
    for (i = 0; i < count; i++) for (k = 0; k < MAX_PARTS; k++) drop_heap(&into[i].ground[k]);
    if (!share_ground(ball, size, plan, into)) { drop_chunkfuls(into, count); return 0; }
    for (i = 0; i < count; i++) for (k = 0; k < MAX_PARTS; k++) weld(&into[i].ground[k]);
    return 1;
}

/* Cutting takes a while, so the next planet gets cut ahead of time, on another thread, while you play. The rock is the same
 * for every planet. So is the ground, nearly always: the shape of the last planet is kept, and if the next one is different,
 * its ground is cut when it's needed. The main thread only touches any of this when the other one is done. */
static struct { HANDLE thread; int ready, has_ground; DWORD seed; Plan plan; Chunkful into[PIECES]; Ball ball; float size; } ahead = {.size = 1};

/* The pieces as models of the game. That takes about 0.1 s, so while the player is pushed back from a planet they are made one
 * by one, and when it breaks they only have to be put there. Lost time is made up for then, so it also works without the push. */
static BYTE *no_stock;                  /* a model that can't be cut, so it isn't tried again every frame */
static struct { BYTE *like, *ground[MAX_PARTS], *piece[PIECES]; char planet[64]; unsigned parts; int next; float size; DWORD took; const char *how; } stock;

static DWORD WINAPI cut_ahead(void *unused)
{
    (void)unused;
    srand(ahead.seed);                  /* every thread has its own */
    ahead.ready = cut_rock(ahead.size, &ahead.plan, ahead.into);
    if (ahead.ready && ahead.ball.at) ahead.has_ground = ahead.ready = cut_ground(&ahead.ball, ahead.size, &ahead.plan, ahead.into);
    return 0;
}
/* Every frame of play: starts on the next one after a planet is used up. */
static void prepare_cut(void)
{
    if (ahead.thread || ahead.ready || stock.like) return;       /* the pieces being built are still in ahead.into */
    ahead.has_ground = 0;
    ahead.seed = rand() * 32768u + rand() + GetTickCount();
    if ((ahead.thread = CreateThread(NULL, 0, cut_ahead, NULL, 0, NULL))) SetThreadPriority(ahead.thread, THREAD_PRIORITY_BELOW_NORMAL);
}
static void finish_cut(void)
{
    if (!ahead.thread) return;
    WaitForSingleObject(ahead.thread, INFINITE);
    CloseHandle(ahead.thread);
    ahead.thread = NULL;
}
static int same_list(const void *a, const void *b, unsigned bytes) { return a && b && !memcmp(a, b, bytes); }
static int same_ball(const Ball *a, const Ball *b)
{
    return a->at && a->count == b->count && a->corners == b->corners && a->parts == b->parts && !memcmp(a->end, b->end, a->parts * sizeof *a->end) &&
           same_list(a->at, b->at, a->count * 12) && same_list(a->facing, b->facing, a->count * 4) && same_list(a->uv, b->uv, a->count * 4) && same_list(a->index, b->index, a->corners * 4);
}
static void *copy_list(const void *from, unsigned bytes) { void *to = malloc(bytes); if (to) memcpy(to, from, bytes); return to; }
static void keep_ball(const Ball *ball)
{
    Ball *mine = &ahead.ball;
    if (same_ball(mine, ball)) return;
    free((void *)mine->at); free((void *)mine->facing); free((void *)mine->uv); free((void *)mine->index);
    *mine = *ball;
    mine->at = copy_list(ball->at, ball->count * 12);
    mine->facing = copy_list(ball->facing, ball->count * 4);
    mine->uv = copy_list(ball->uv, ball->count * 4);
    mine->index = copy_list(ball->index, ball->corners * 4);
    if (mine->at && mine->facing && mine->uv && mine->index) return;
    free((void *)mine->at); free((void *)mine->facing); free((void *)mine->uv); free((void *)mine->index);
    memset(mine, 0, sizeof *mine);
}
static void scale_heap(Heap *heap, float by)
{
    unsigned i;
    for (i = 0; i < heap->count; i++) { heap->corner[i].at[0] *= by; heap->corner[i].at[1] *= by; heap->corner[i].at[2] *= by; }
}

/* Leaves the pieces in ahead.into and ahead.plan. Says what was still to do: 0 nothing, 1 the ground, 2 all of it, -1 if it failed. */
static int cut_ball(const Ball *ball, float size)
{
    int i, left = 0;
    finish_cut();
    if (!ahead.ready) {
        if (!cut_rock(size, &ahead.plan, ahead.into)) return -1;
        ahead.has_ground = 0;
        left = 2;
    } else if (size != ahead.size) {
        for (i = 0; i < ahead.plan.first[CHUNKS]; i++) { scale_heap(&ahead.into[i].rock, size / ahead.size); scale_heap(&ahead.into[i].hot, size / ahead.size); scale_heap(&ahead.into[i].bright, size / ahead.size); }
        ahead.has_ground = 0;
    }
    ahead.ready = 0;                    /* used up, whatever happens now */
    if (!ahead.has_ground || !same_ball(&ahead.ball, ball)) {
        if (!cut_ground(ball, size, &ahead.plan, ahead.into)) return -1;
        if (!left) left = 1;
    }
    ahead.size = size;
    keep_ball(ball);
    return left;
}

/* Our own looks: the game's rock but darker, with light added on top. The veins are the game's lava picture, the embers
 * light up the rock's own picture, and the glare is what the game blurs into a shine around things. All of it cools down. */
#define ROCK_RED         0.6f
#define ROCK_GREEN       0.45f
#define ROCK_BLUE        0.37f
static BYTE *rock_look, *core_look, *vein_look, *ember_look, *glare_look, *core_glare;
static void colour_look(BYTE *look, float r, float g, float b, float a)
{
    float __attribute__((aligned(16))) v[4] = {r, g, b, a};
    ((void (__thiscall *)(BYTE *, const char *, const float *))AT(0x674f00))(look, (const char *)AT(0xa07de4), v);
}
static void cool_glow(float time)
{
    float before = time < NOVA_BLAST ? time / NOVA_BLAST : 1, left = time < NOVA_BLAST ? 1 : expf(-(time - NOVA_BLAST) * 0.06f);
    colour_look(vein_look, 8 * left, 5 * left, 3 * left, 1);
    colour_look(ember_look, 2.6f * left, 0.42f * left * left, 0.05f * left * left, 1);
    colour_look(glare_look, 1.8f * left, 0.4f * left * left, 0.06f * left * left, 0);
    colour_look(core_look, 0.35f + 2.4f * before, 0.05f + 0.3f * before * before, 0.01f + 0.06f * before * before, 1);
    colour_look(core_glare, 2 * before, 0.7f * before, 0.15f * before, 0);
}
static BYTE *new_look(const char *kind, const char *name)
{
    BYTE *look = NULL;
    ((char (__thiscall *)(BYTE **, const char *, const char *))AT(0x84d980))(&look, kind, name);
    return look;
}
static BYTE *copy_look(const char *from, const char *name)
{
    BYTE *look = NULL;
    ((void (__thiscall *)(BYTE **, const char *))AT(0x84cc70))(&look, from);
    return look ? ((BYTE *(__cdecl *)(BYTE *, const char *, int))AT(0x8914e0))(look, name, 1) : NULL;
}
/* Light added over what is there, with one of the game's pictures. */
static BYTE *light_look(const char *name, BYTE **picture, const char *file)
{
    BYTE *look = new_look("DA_Vertex_Additive", name), yes = 1;
    unsigned one = 1;
    if (!look) return NULL;
    if (!*picture) ((void (__thiscall *)(BYTE **, const char *, int))AT(0x82a570))(picture, file, 0);
    if (*(unsigned *)(look + 0x34) < 1) ((void (__thiscall *)(BYTE *, unsigned *, BYTE *))AT(0x467930))(look + 0x30, &one, &yes);
    ((void (__thiscall *)(BYTE *, BYTE **))AT(0x82a900))(*(BYTE **)(look + 0x30), picture);
    return look;
}
static int make_looks(void)
{
    static BYTE *lava, *rock;
    if (!(rock_look = copy_look("rocks", "VillainRock")) || !(core_look = new_look("Constant", "VillainCore")) ||
        !(glare_look = copy_look("asteroid_bloom", "VillainGlare")) || !(core_glare = copy_look("asteroid_bloom", "VillainCoreGlare")) ||
        !(vein_look = light_look("VillainVeins", &lava, "Lava")) || !(ember_look = light_look("VillainEmbers", &rock, "rock_01"))) return 0;
    colour_look(rock_look, ROCK_RED, ROCK_GREEN, ROCK_BLUE, 1);
    cool_glow(0);
    return 1;
}

/* What a look is made of, for the log. */
static void log_look(const char *what, BYTE *look)
{
    char text[400];
    int n = 0;
    unsigned i, count = look ? *(unsigned *)(look + 0x34) : 0;
    BYTE **picture = look ? *(BYTE ***)(look + 0x30) : NULL, *effect = look ? *(BYTE **)(look + 0x20) : NULL;
    text[0] = 0;
    for (i = 0; picture && i < count && i < 8 && n < (int)sizeof text - 60; i++) {
        const char *name = picture[i] ? *(const char **)(picture[i] + 0x48) : "none";
        n += snprintf(text + n, sizeof text - n, " [%.40s %p]", name ? name : "", (void *)picture[i]);
    }
    mega->log("%s: %s %p, made with %s, flags %x, %u pictures:%s", what, look && *(char **)(look + 8) ? *(char **)(look + 8) : "?", (void *)look,
              effect && *(char **)(effect + 8) ? *(char **)(effect + 8) : "?", look ? *(unsigned *)(look + 0x44) : 0, count, text);
}

/* Planets outside our solar system are made up while you fly, and so is what they look like. The game names that after a spot
 * in its memory, which the next planet can get, so the pieces have a copy of their own. */
#define MADE_UP(name)    (!strncmp(name, "PLANET_", 7) || !strcmp(name, "unnamed"))     /* they get their name when the game first needs it */
/* The game draws all planets with the same ball, and puts a planet's look on it just before that. So the ball often still
 * wears the look of a moon close by. This is the planet's own. */
#define PLANET_LOOK      0x2a0
static BYTE *look_of_planet(BYTE *planet, BYTE *worn)
{
    BYTE *look = planet ? *(BYTE **)(planet + PLANET_LOOK) : NULL;
    const char *name = worn ? *(const char **)(worn + 8) : NULL;
    return look && name && !strncmp(name, "Planet_0x", 9) ? look : worn;
}
static BYTE *own_ground(BYTE *look, unsigned which)
{
    char name[32];
    BYTE *copy;
    snprintf(name, sizeof name, "VillainGround%u", which);
    copy = look ? ((BYTE *(__cdecl *)(BYTE *, const char *, int))AT(0x8914e0))(look, name, 1) : NULL;
    log_look("the planet's look", look);
    log_look("the pieces' look", copy);
    return copy ? copy : look;
}

static float light_above;               /* how far the added light is off the rock */
/* Add triangles to a model of the game. Every kind of list the planet has gets filled, and then the game notes which look they have. */
static void add_to_model(BYTE **model, const Heap *heap, BYTE *look, BYTE *planet, int ground, float (*heat)(float))
{
    BYTE *m = *model, yes = 1;
    unsigned points = *(unsigned *)(m + 0x20), corners = *(unsigned *)(m + 0x80), more = heap->index ? heap->corners : heap->count, now, i, list;
    if (!heap->count) return;
    now = points + heap->count;
    ((void (__thiscall *)(BYTE *, unsigned, BYTE *, int))AT(0x7d72d0))(m + 0x1c, now, planet + 0x1c, 1);
    ((void (__thiscall *)(BYTE *, unsigned *, BYTE *))AT(0x4a37c0))(m + 0x40, &now, &yes);        /* rocky planets have no colours, but the light needs them */
    now = corners + more;
    ((void (__thiscall *)(BYTE *, unsigned *, BYTE *))AT(0x4a37c0))(m + 0x7c, &now, &yes);
    for (i = 0; i < heap->count; i++) {
        const Corner *c = &heap->corner[i];
        float side[3] = {c->face[1], -c->face[0], 0};
        memcpy(*(float **)(m + 0x1c) + (points + i) * 3, c->at, 12);
        if (heat) for (list = 0; list < 3; list++) (*(float **)(m + 0x1c))[(points + i) * 3 + list] += c->face[list] * light_above;    /* just above the rock */
        (*(DWORD **)(m + 0x40))[points + i] = heat ? 0xff000000 | (DWORD)(heat(c->deep) * 255) * 0x010101 : 0xffffffff;
        for (list = 0x28; list <= 0x64; list += 0xc) {
            DWORD v;
            if ((list == 0x40 && (heat || *(unsigned *)(planet + 0x44) <= c->from)) || *(unsigned *)(m + list + 4) < points + heap->count || *(unsigned *)(planet + list + 4) <= c->from) continue;
            v = (*(DWORD **)(planet + list))[c->from];
            if (list == 0x28) v = pack_way(c->face);
            if (list == 0x4c) v = float_to_half(c->uv[0]) | float_to_half(c->uv[1]) << 16;
            if (list == 0x34 && !ground) { if (!make_unit(side)) side[0] = 1; v = pack_way(side); }
            (*(DWORD **)(m + list))[points + i] = v;
        }
        if (*(unsigned *)(m + 0x74) >= points + heap->count && *(unsigned *)(planet + 0x74) > c->from)
            memcpy(*(BYTE **)(m + 0x70) + (points + i) * 12, *(BYTE **)(planet + 0x70) + c->from * 12, 12);
    }
    for (i = 0; i < more; i++) (*(unsigned **)(m + 0x7c))[corners + i] = points + (heap->index ? heap->index[i] : i);
    ((void (__thiscall *)(BYTE **, BYTE **, int, int))AT(0x85fea0))(model, &look, 0, 0);
}

/* The model's bounds, its shape for bumps, and its lists for the graphics card. */
static void finish_shape(BYTE **model, int bumps)
{
    BYTE **ready;
    ready = ((BYTE **(__thiscall *)(BYTE **))AT(0x856c10))(model);
    if (bumps) ready = ((BYTE **(__thiscall *)(BYTE **, float, int))AT(0x856f40))(ready, 0.15f, 0);
    *(DWORD *)(*ready + 0x18) &= 0xfddfffff;
    ((void (__thiscall *)(BYTE *, BYTE *, int))AT(0x85e260))(*ready + 0x88, *ready + 0x1c, 0);
}
static void finish_model(BYTE **model) { finish_shape(model, 1); }
/* Puts a finished model in the scene as an object of its own. */
static BYTE *new_object(BYTE **model)
{
    BYTE *scene = GLOBAL(BYTE *, 0xa97f04), *object;
    object = ((BYTE *(__cdecl *)(int))AT(0x44c670))(GLOBAL(int, TYPE_PIECE));
    ((void (__thiscall *)(BYTE *, BYTE *))AT(0x4740b0))(scene, object);
    object[0x190] = 0;
    *(float *)(object + 0x194) = -3.4028235e38f;
    ((void (__thiscall *)(BYTE *, int))AT(0x48e3f0))(object, GLOBAL(int, 0xa75b98));
    *(DWORD *)(object + 0x10c) &= 0x35ffefe1;
    (*(void (__thiscall **)(BYTE *, BYTE **))(*(BYTE **)object + 0x74))(object, model);
    return object;
}

/* When something crashes, the game cuts up the building there. With no building there it takes anything else with a shape: one big enemy
 * that came down near a force field turned the whole ball into rubble, 400 m wide. It leaves objects with this mark alone. The mark
 * for its own rubble, 8, isn't enough: the second time it looks, only this one counts. */
#define NOT_CUT          2
static BYTE *new_city_object(BYTE **model)
{
    BYTE *object = new_object(model);
    *(DWORD *)(object + 0x10c) |= NOT_CUT;
    return object;
}

/* like is the big chunk that this is a piece of. */
static void new_chunk(BYTE **model, const Chunk *like, const float *own)
{
    Chunk *k = &chunks.chunk[chunks.count];
    int i;
    *k = *like;
    k->object = new_object(model);
    for (i = 0; i < 3; i++) { k->own[i] = own[i]; k->leave[i] = own[i] - k->middle[i]; }
    if (!make_unit(k->leave)) k->leave[1] = 1;
    for (i = 0; i < 3; i++) k->leave[i] *= chance(0.04f, 0.1f);
    k->twist = chance(-0.4f, 0.4f);
    chunks.count++;
}

/* The game may have dropped them already, so look each one up first. */
static void remove_piece(BYTE *scene, BYTE *piece)
{
    List *pieces = objects(scene, TYPE_PIECE);
    unsigned i;
    for (i = 0; pieces && i < pieces->count; i++) if (pieces->items[i] == piece) {
        piece[0x1c] |= 8;
        ((char (__thiscall *)(BYTE *, int, unsigned))AT(0x873db0))(scene, GLOBAL(int, TYPE_PIECE), i);
        return;
    }
}
static void clear_chunks(void)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = chunks.count ? planet_scene() : NULL;
    int k;
    if (scene && scene == chunks.scene) {
        step_in(step, scene);
        for (k = 0; k < chunks.count; k++) if (chunks.chunk[k].object) remove_piece(scene, chunks.chunk[k].object);
        step_out(step);
        mega->log("cleared %d pieces after %.1f s", chunks.count, chunks.time);
    }
    chunks.count = 0;
}

/* How a big chunk will fly, and when it splits: once it's clear of the others, each at its own moment. */
static void plan_chunk(Chunk *k, const float *middle, float size, int pieces)
{
    int i;
    memset(k, 0, sizeof *k);
    for (i = 0; i < 3; i++) {
        k->middle[i] = middle[i] * size;
        k->way[i] = middle[i] + chance(-0.12f, 0.12f);
    }
    if (!make_unit(k->way)) k->way[0] = 1;
    do for (i = 0; i < 3; i++) k->axis[i] = chance(-1, 1); while (!make_unit(k->axis));
    k->speed = chance(0.35f, 0.8f);
    k->spin = chance(0.12f, 0.5f);
    if (pieces > 1) k->split = NOVA_BLAST + chance(1.2f, 4.5f);
}

/* A glowing ball inside, so the cracks shine. */
static int make_core(Heap *heap, float size)
{
    enum { ROWS = 24, COLS = 48 };
    static const char row_of[2][3] = {{0, 1, 1}, {0, 1, 0}}, col_of[2][3] = {{0, 0, 1}, {0, 1, 1}};
    int row, col, half, i, k;
    for (row = 0; row < ROWS; row++) for (col = 0; col < COLS; col++) for (half = 0; half < 2; half++) {
        Corner three[3];
        memset(three, 0, sizeof three);
        for (i = 0; i < 3; i++) {
            float down = 3.14159265f * (row + row_of[half][i]) / ROWS, round = 6.2831853f * (col + col_of[half][i]) / COLS;
            three[i].face[0] = sinf(down) * cosf(round);
            three[i].face[1] = cosf(down);
            three[i].face[2] = -sinf(down) * sinf(round);
            for (k = 0; k < 3; k++) three[i].at[k] = three[i].face[k] * size;
            three[i].uv[0] = round * 0.8f;
            three[i].uv[1] = down * 0.8f;
        }
        if (!put_triangle(heap, &three[0], &three[1], &three[2])) return 0;
    }
    return 1;
}

static void drop_built(void)
{
    int i;
    if (!stock.like) return;
    for (i = 0; i < PIECES; i++) drop_model(&stock.piece[i]);
    drop_chunkfuls(ahead.into, ahead.plan.first[CHUNKS]);
    memset(&stock, 0, sizeof stock);
}

/* Cuts the planet, nearly always ahead of time already, and gets everything ready to make the pieces. */
static int start_build(BYTE *planet, const char *name, BYTE *object)
{
    float middle[3], size;
    BYTE *parts;
    unsigned k;
    int left;
    Ball ball;
    DWORD start = GetTickCount();
    drop_built();
    clear_chunks();
    if (!planet || !(size = model_size(planet, middle))) { mega->log("this planet's model has no points to cut"); return 0; }
    ball.at = *(float **)(planet + 0x1c);
    ball.count = *(unsigned *)(planet + 0x20);
    ball.facing = *(DWORD **)(planet + 0x28);
    ball.uv = *(DWORD **)(planet + 0x4c);
    ball.index = *(unsigned **)(planet + 0x7c);
    ball.corners = *(unsigned *)(planet + 0x80);
    parts = *(BYTE **)(planet + 0x294);
    ball.parts = *(unsigned *)(planet + 0x298);
    if (*(unsigned *)(planet + 0x2c) < ball.count || *(unsigned *)(planet + 0x50) < ball.count || !ball.index || !parts || !ball.parts || ball.parts > MAX_PARTS) {
        mega->log("can't cut this planet: %u points, %u facing, %u uv, %u corners, %u parts", ball.count, *(unsigned *)(planet + 0x2c), *(unsigned *)(planet + 0x50), ball.corners, ball.parts);
        return 0;
    }
    for (k = 0; k < ball.parts; k++) ball.end[k] = *(unsigned *)(parts + k * 20 + 4) + *(unsigned *)(parts + k * 20 + 12);
    size /= sqrtf(3);                           /* a ball's radius from its box */
    if (!make_looks()) { mega->log("no rock for the cuts"); return 0; }
    if ((left = cut_ball(&ball, size)) < 0) { mega->log("cutting the planet failed"); return 0; }
    stock.like = planet;
    stock.parts = ball.parts;
    stock.size = size;
    snprintf(stock.planet, sizeof stock.planet, "%s", name);
    for (k = 0; k < ball.parts; k++) {
        stock.ground[k] = look_of_planet(object, *(BYTE **)(parts + k * 20));
        if (MADE_UP(name)) stock.ground[k] = own_ground(stock.ground[k], k); else log_look("the planet's look", stock.ground[k]);
    }
    stock.how = left == 0 ? "all cut ahead" : left == 1 ? "the rock was cut ahead" : "nothing was cut ahead";
    stock.took = GetTickCount() - start;
    return 1;
}

/* Makes the next piece. 0 when there are none left to make. */
static int build_piece(void)
{
    Chunkful *from = &ahead.into[stock.next];
    BYTE **piece = &stock.piece[stock.next];
    float middle[3];
    unsigned k;
    if (!stock.like || stock.next >= ahead.plan.first[CHUNKS]) return 0;
    stock.next++;
    light_above = stock.size * 0.002f;
    ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(piece, (const char *)AT(0xa5c66b));
    if (!*piece) return 1;
    for (k = 0; k < stock.parts; k++) add_to_model(piece, &from->ground[k], stock.ground[k], stock.like, 1, NULL);
    add_to_model(piece, &from->rock, rock_look, stock.like, 0, NULL);
    add_to_model(piece, &from->hot, vein_look, stock.like, 0, vein_heat);
    add_to_model(piece, &from->hot, ember_look, stock.like, 0, ember_heat);
    add_to_model(piece, &from->bright, glare_look, stock.like, 0, NULL);
    if (model_size(*piece, middle)) finish_model(piece);
    else drop_model(piece);
    return 1;
}

/* Every frame of the push. The planet can still turn out to be another one, then cut_planet starts over. */
static void build_ahead(BYTE *scene, BYTE *planet)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *model = *(BYTE **)(planet + 0x110);
    if (*(int *)(planet + PLANET_KIND) || !model || model == no_stock || (stock.like == model && stock.next >= ahead.plan.first[CHUNKS])) return;
    step_in(step, scene);
    if (stock.like == model) build_piece();
    else if (!stock.like && !start_build(model, planet_name(planet), planet)) no_stock = model;
    step_out(step);
}

/* Leaves 0 pieces when the model can't be cut. */
static int cut_planet(BYTE **model, const float *matrix)
{
    Plan *plan = &ahead.plan;
    Chunk like;
    BYTE *planet = *model;
    float middle[3];
    int i, n, early, count;
    Heap core = {0};
    DWORD start = GetTickCount(), making;
    if (stock.like && (stock.like != planet || strcmp(stock.planet, rock.planet))) drop_built();
    if (!stock.like && !start_build(planet, rock.planet, rock.object)) { chunks.count = 0; return 0; }
    early = stock.next;
    while (build_piece()) {}
    making = GetTickCount();
    clear_chunks();
    memset(&chunks, 0, sizeof chunks);
    memcpy(chunks.matrix, matrix, sizeof chunks.matrix);
    chunks.size = stock.size;
    light_above = chunks.size * 0.002f;
    cool_glow(0);
    count = plan->first[CHUNKS];
    for (n = i = 0; i < count; i++) {
        BYTE **piece = &stock.piece[i];
        if (i == plan->first[n]) { plan_chunk(&like, plan->middle[n], chunks.size, plan->first[n + 1] - i); like.leader = 1; n++; }
        if (*piece && model_size(*piece, middle)) { new_chunk(piece, &like, middle); like.leader = 0; }
    }
    if (chunks.count && make_core(&core, chunks.size * 0.87f)) {
        BYTE *piece = NULL;
        ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(&piece, (const char *)AT(0xa5c66b));
        if (piece) {
            add_to_model(&piece, &core, core_look, planet, 0, NULL);
            add_to_model(&piece, &core, vein_look, planet, 0, vein_heat);
            add_to_model(&piece, &core, core_glare, planet, 0, NULL);
            memset(middle, 0, sizeof middle);
            memset(&like, 0, sizeof like);
            like.axis[0] = like.way[0] = 1;
            like.core = 1;
            finish_model(&piece);
            new_chunk(&piece, &like, middle);
            drop_model(&piece);
        }
    }
    drop_heap(&core);
    chunks.scene = GLOBAL(BYTE *, 0xa97f04);
    mega->log("cut into %d chunks, %d pieces: %d of %d made ahead, then %u + %u ms (cutting took %u ms, %s), %u parts, radius %.2f", CHUNKS, chunks.count, early, count,
              (unsigned)(making - start), (unsigned)(GetTickCount() - making), (unsigned)stock.took, stock.how, stock.parts, chunks.size);
    drop_built();
    return chunks.count;
}
static int (*do_cut)(BYTE **, const float *) = cut_planet;
static void (*do_place)(Chunk *, const float *) = place_chunk;
static void (*do_cool)(float) = cool_glow;

/* Every frame of play. The game drops the pieces itself when it leaves their scene. */
static void run_chunks(float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    float __attribute__((aligned(16))) matrix[16];
    BYTE *scene;
    List *pieces;
    unsigned i;
    int k, shake;
    if (!chunks.count || seconds <= 0) return;
    chunks.time += seconds;
    scene = planet_scene();
    pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    for (k = 0; k < chunks.count; k++) {
        Chunk *it = &chunks.chunk[k];
        if (!it->object) continue;
        for (i = 0; pieces && i < pieces->count && pieces->items[i] != it->object; i++) {}
        if (scene != chunks.scene || !pieces || i == pieces->count) {
            mega->log("the pieces are gone after %.1f s", chunks.time);
            chunks.count = 0;
            return;
        }
        if (chunks.time >= CHUNKS_END) {
            step_in(step, scene);
            remove_piece(scene, it->object);
            step_out(step);
            it->object = NULL;
            continue;
        }
        chunk_matrix(it, chunks.time, chunks.size, chunks.matrix, matrix);
        if (chunks.time < NOVA_BLAST)               /* it trembles, more and more */
            for (shake = 0; shake < 3; shake++) matrix[12 + shake] += chance(-1, 1) * 0.006f * rock.radius * chunks.time / NOVA_BLAST;
        do_place(it, matrix);
        if (it->leader && it->split > 0 && chunks.time >= it->split && chunks.time - seconds < it->split) {        /* a puff of fire where it splits */
            float at[3];
            for (shake = 0; shake < 3; shake++)
                at[shake] = it->middle[0] * matrix[shake] + it->middle[1] * matrix[4 + shake] + it->middle[2] * matrix[8 + shake] + matrix[12 + shake];
            step_in(step, scene);
            do_play(ERUPTION, at, rock.radius * chance(22, 34), 3, 1 | 4);
            step_out(step);
        }
        if (!k) do_cool(chunks.time);
        if (!k && (int)(chunks.time / 2) != (int)((chunks.time - seconds) / 2)) {
            float *eye = (float *)(scene + 0x2e0);
            mega->log("pieces %.0f s: around %.1f %.1f %.1f, seen from %.1f %.1f %.1f", chunks.time, chunks.matrix[12], chunks.matrix[13], chunks.matrix[14], eye[0], eye[1], eye[2]);
        }
    }
    if (chunks.time >= CHUNKS_END) { mega->log("the last pieces are gone"); chunks.count = 0; }
}

/* ---- what makes stars and gas planets worth watching. Models of our own, made like the chunks are, and moved each frame:
 *   a star turns red and throws out flares, and leaves glowing clouds with a neutron star or a black hole in them;
 *   a gas planet is rebuilt from belts that spin at their own speeds, with lightning on them. It blows its gas off in
 *   layers of its own colours, until only a hot core is left, and its rings end as flying ice and rock. */
enum { SKIN, CLOUD, GLOW, BALL, BEAM, DISC, BELT, CORE, BOLT, ICE, FLARE, SWARM, SHOCK, JET, HALF };        /* the last ones are for galaxies, and for a planet cut in half */
#define GALAXY_BLAST     5.0f
static struct { int going, gone; float time, next, at[3]; } ruin;          /* the galaxy that is being destroyed */
enum { L_RED, L_BLUE, L_GREEN, L_GAS, L_GLOW = L_GAS + 4, L_BEAM, L_DISC, L_DUST, L_BOLT, L_SKIN, L_BALL, L_WHITE, L_ROCK, L_LAVA, L_EMBER, L_GLARE, L_ICE, L_LEFT_BALL, L_LEFT_WHITE, L_LEFT_GLOW, L_LEFT_BEAM, L_LEFT_DISC, L_LEFT_GLARE, LOOKS };       /* L_LEFT: what a star leaves, which outlasts the rest */
#define BELTS            11
#define MAX_PROPS        48
#define AFTER            (NOVA_BLAST + 0.1f)    /* the real star or planet is gone then */
typedef struct { BYTE *object; int kind; float born, end, size, speed, way[3], spin, lean, base[9]; } Prop;     /* base: which way its x, y and z point */
typedef struct { int count, star, hole, galaxy, split; float time, radius, now, middle[3], tint[4][3]; BYTE *scene; unsigned dice; float __attribute__((aligned(16))) matrix[16]; Prop prop[MAX_PROPS]; } Props;
static Props props, remains;             /* remains: the neutron star or black hole of an earlier star, while something else blows up */
static BYTE *look_of[LOOKS];
/* A galaxy's explosion is out among the galaxies, everything else is where the planets are. */
static BYTE *props_scene(void) { return props.galaxy ? first_scene() : planet_scene(); }

/* How big a gas planet still is: less with every layer that goes, and then there's only the core. */
#define LAYERS           3
#define RING_MIDDLE      1.75f              /* how far out the rings are, in planet sizes */
static const float layer_goes[LAYERS] = {2.4f, 3.6f, 4.6f};
#define BELTS_GO         5.1f
static float belts_size(float time)
{
    static const float drop[LAYERS] = {0.16f, 0.2f, 0.2f};
    float size = 1 + 0.008f * sinf(time * 25) * time / NOVA_BLAST;
    int i;
    for (i = 0; i < LAYERS; i++) if (time > layer_goes[i]) size -= drop[i] * (1 - expf(-(time - layer_goes[i]) * 4));
    if (time > BELTS_GO) size *= 1 - (time - BELTS_GO) / 0.5f;
    return size < 0 ? 0 : size;
}
/* A belt turns faster and faster. */
static float belt_turn(float time, float spin) { return spin * time * (0.25f + 0.15f * time * time); }
#define CORE_SIZE        0.24f
static float core_size(float time)
{
    if (time > AFTER) return 0;
    return CORE_SIZE * (1 + 0.04f * sinf(time * 40) * (time > BELTS_GO)) * (time > 5.5f ? 1 + (time - 5.5f) * 0.6f : 1);
}
/* A cloud shoots out and slows down. In planet sizes. */
static float cloud_size(const Prop *p, float time)
{
    float age = time - p->born;
    return p->size + p->speed * ((1 - expf(-age * 0.5f)) / 0.5f + age * 0.04f);
}
/* The halves of a cut planet: the cut glows for a moment, and then they drift apart, slower and slower, and open up. In planet sizes. */
#define CUT_WAIT         0.6f
static float half_gap(float time)
{
    float after = time - CUT_WAIT;
    if (after <= 0) return 0.012f * time / CUT_WAIT;
    after = after * after / (after + 0.7f);
    return 0.012f + 0.75f * (1 - expf(-after * 0.3f)) + 0.006f * after;
}
static float half_turn(float time)
{
    float after = time - CUT_WAIT;
    if (after <= 0) return 0;
    after = after * after / (after + 0.7f);
    return 0.6f * (1 - expf(-after * 0.25f)) + 0.004f * after;
}
/* 1 at first, 0 at the end of its life. */
static float left_of(float time, float born, float end)
{
    float along = (time - born) / (end - born);
    if (along <= 0) return 1;
    return along >= 1 ? 0 : (1 - along) * (1 - along);
}
/* Lightning: short flickers, more of them as the storm grows. */
static int bolt_is_on(int which, float time)
{
    unsigned h = (unsigned)(time * 14) * 2654435761u + which * 40503u + props.dice;
    h = (h ^ h >> 15) * 2246822519u;
    return time < BELTS_GO && ((h ^ h >> 13) & 1023) < 60 + 50 * time;
}

/* Turns a model's z to where it's seen from. */
static void face_matrix(const float *seen, const float *middle, float size, float *m)
{
    float away[3], right[3], up[3];
    int i;
    for (i = 0; i < 3; i++) away[i] = seen[i] - middle[i];
    if (!make_unit(away)) away[1] = 1;
    if (fabsf(away[1]) > 0.98f) { right[0] = 1; right[1] = right[2] = 0; for (i = 0; i < 3; i++) right[i] -= away[i] * away[0]; }
    else { right[0] = away[2]; right[1] = 0; right[2] = -away[0]; }
    make_unit(right);
    for (i = 0; i < 3; i++) up[i] = away[(i + 1) % 3] * right[(i + 2) % 3] - away[(i + 2) % 3] * right[(i + 1) % 3];
    for (i = 0; i < 3; i++) { m[i] = right[i] * size; m[4 + i] = up[i] * size; m[8 + i] = away[i] * size; m[12 + i] = middle[i]; }
    m[3] = m[7] = m[11] = 0;
    m[15] = 1;
}
static void prop_matrix(const Prop *p, int which, float time, const float *seen, float *out)
{
    float m[16], at[3], size = 0, age = time - p->born;
    int i, j;
    memcpy(at, props.middle, sizeof at);
    if (p->kind == HALF) {              /* way: away from the cut. base: what it turns around. size: how far along way its own middle is */
        float move[3];
        for (i = 0; i < 3; i++) { move[i] = p->way[i] * half_gap(time) * props.radius; at[i] += p->way[i] * p->size * props.radius; }
        turn_matrix(p->base, half_turn(time), m);
        around(m, at, move);
        times(props.matrix, m, out);
        return;
    }
    if (age >= 0 && time < p->end) switch (p->kind) {
        case SKIN: size = props.star ? props.now * 1.012f : belts_size(time) * 1.006f; break;
        case CLOUD: size = cloud_size(p, time); break;
        case CORE: size = core_size(time); break;
        case BOLT: size = bolt_is_on(which, time) ? belts_size(time) * 1.025f : 0; break;
        case BELT: size = belts_size(time); break;
        case ICE: size = p->size * (age > p->end - p->born - 3 ? (p->end - time) / 3 : 1); break;
        case GLOW: size = p->size * (1 + 0.06f * sinf(time * 9)); break;
        case FLARE: size = time < GALAXY_BLAST ? 0.12f + 0.5f * (time / GALAXY_BLAST) * (time / GALAXY_BLAST) * (1 + 0.1f * sinf(time * 14)) : 0.7f + 1.3f * (1 - expf(-(time - GALAXY_BLAST) * 3)); break;
        case SWARM: case SHOCK: size = cloud_size(p, time); break;
        case JET: size = p->size * (1 - expf(-age * 2)); break;
        default: size = p->size;
    }
    if (age >= 0 && age < 1 && (p->kind == BALL || p->kind == GLOW || p->kind == BEAM || p->kind == DISC)) size *= age;
    if (size < 0.001f) size = 0.001f;
    if (p->kind == CLOUD || p->kind == GLOW || p->kind == FLARE) { face_matrix(seen, at, size * props.radius, out); return; }
    if (p->kind == BELT) {              /* it has the planet's own size and tilt */
        static const float up[3] = {0, 1, 0};
        turn_matrix(up, belt_turn(time, p->spin), m);
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) m[i * 4 + j] *= size;
        times(m, props.matrix, out);
        return;
    }
    if (p->kind == BOLT) {              /* somewhere new for every flicker, on the side you see */
        float way[3], tilt[16], twist = (float)((unsigned)(time * 14) * 7 % 13) + which;
        face_matrix(seen, at, 1, m);
        way[0] = sinf(twist * 2.4f); way[1] = cosf(twist * 1.7f); way[2] = 0.3f;
        make_unit(way);
        turn_matrix(way, 0.4f + 0.4f * sinf(twist * 5.1f), tilt);
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) tilt[i * 4 + j] *= size * props.radius;
        times(tilt, m, out);
        return;
    }
    {
        static const float up[3] = {0, 1, 0}, side[3] = {0, 0, 1};
        float lean[16], turn[16], base[16] = {0};
        turn_matrix(side, p->lean, lean);
        turn_matrix(up, p->spin * age, turn);
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) base[i * 4 + j] = p->base[i * 3 + j] * size * props.radius;
        base[15] = 1;
        times(lean, turn, m);
        times(m, base, out);
    }
    for (i = 0; i < 3; i++) out[12 + i] = at[i] + (p->kind == ICE ? p->way[i] * (RING_MIDDLE + p->speed * age) * p->size * props.radius : 0);
}

static void hide_looks(void) { memset(look_of, 0, sizeof look_of); }
static void paint(int which, const float *tint, float light, float alpha)
{
    if (look_of[which]) colour_look(look_of[which], tint[0] * light, tint[1] * light, tint[2] * light, alpha);
}
/* The cut starts white hot and cools down, but the inside keeps glowing. props.tint has the colours of the gas, or first the star's. */
static void colour_split(float time)
{
    static const float white[3] = {1, 0.9f, 0.75f}, orange[3] = {1, 0.5f, 0.16f}, lava[3] = {1, 0.65f, 0.38f}, ember[3] = {1, 0.17f, 0.02f}, ice[3] = {1.05f, 1, 0.92f};
    float heat = 0.45f + 1.1f * expf(-time / 14);
    int i, kind = props.split - 1;
    paint(L_ICE, ice, 1, 1);
    paint(L_DUST, ice, 0.35f * left_of(time, 0, 14), 1);
    if (kind == 2) {
        paint(L_BALL, props.tint[0], 0.9f, 1);
        paint(L_LAVA, props.tint[0], 7, 1);
        paint(L_WHITE, white, 3 + 5 * heat, 1);
        paint(L_GLARE, props.tint[0], 1.6f, 0);
        paint(L_GLOW, props.tint[0], 0.15f + 1.3f * left_of(time, 0, 40), 1);
        return;
    }
    if (kind == 1) {
        paint(L_BALL, props.tint[2], 0.22f, 1);
        paint(L_LAVA, props.tint[0], 7 * heat, 1);
        paint(L_EMBER, props.tint[1], 4 * heat, 1);
        paint(L_GLARE, props.tint[0], 1.2f * heat, 0);
        for (i = 0; i < LAYERS; i++) paint(L_GAS + i, props.tint[i], 0.16f * (time < 2 ? time / 2 : 1) * left_of(time, 2, 45), 1);
        return;
    }
    paint(L_ROCK, ember, 0.4f, 1);
    paint(L_LAVA, lava, 13 * heat, 1);
    paint(L_EMBER, ember, 7 * heat, 1);
    paint(L_GLARE, orange, 1.8f * heat, 0);
}
/* The colours of a moment. */
static void colour_props(float time)
{
    static const float white[3] = {0.75f, 0.88f, 1}, orange[3] = {1, 0.5f, 0.16f},
                       storm[3] = {0.012f, 0.014f, 0.03f}, bolt[3] = {0.7f, 0.8f, 1}, lava[3] = {1, 0.65f, 0.38f}, ember[3] = {1, 0.17f, 0.02f}, ice[3] = {1.05f, 1, 0.92f}, black[3] = {0};
    float along = time < NOVA_BLAST ? time / NOVA_BLAST : 1, heat;
    int i;
    if (props.galaxy) {
        float after = time - GALAXY_BLAST, build = time / GALAXY_BLAST, hot = after < 0 ? 1 : 1 + 3 * expf(-after * 0.9f), fade = left_of(time, GALAXY_BLAST + 3, GALAXY_BLAST + 45);
        paint(L_WHITE, props.tint[0], 1.1f * fade * hot, 1);
        paint(L_BOLT, props.tint[1], 1.1f * fade * hot, 1);
        paint(L_BEAM, props.tint[2], 1.1f * fade * hot, 1);
        paint(L_GREEN, props.tint[0], 0.12f * fade * hot, 1);
        paint(L_GLOW, white, after < 0 ? 0.2f + 1.8f * build * build : 2.2f * left_of(time, GALAXY_BLAST, GALAXY_BLAST + 9), 1);
        paint(L_DISC, props.tint[0], 2.6f * left_of(time, GALAXY_BLAST, GALAXY_BLAST + 16), 1);
        return;
    }
    if (props.split) { colour_split(time); return; }
    if (props.star) {
        float fade = left_of(time, NOVA_BLAST + 4, NOVA_BLAST + 75), hot = 1 + 3 * expf(-(time - NOVA_BLAST) * 0.9f);
        if (time < NOVA_BLAST) fade = 0;
        paint(L_RED, props.tint[0], 0.17f * fade * hot, 1);
        paint(L_BLUE, props.tint[1], 0.16f * fade * hot, 1);
        paint(L_GREEN, props.tint[2], 0.1f * fade * hot, 1);
        paint(L_SKIN, props.tint[3], 1, 0.8f * along * sqrtf(along));
        paint(L_LEFT_BALL, black, 1, 1);
        paint(L_LEFT_WHITE, white, 8, 1);
        paint(L_LEFT_GLOW, props.hole ? orange : white, props.hole ? 0.7f : 1.6f, 1);
        paint(L_LEFT_BEAM, white, 1.5f, 1);
        paint(L_LEFT_DISC, orange, 5, 1);
        paint(L_LEFT_GLARE, props.hole ? orange : white, 1.5f, 0);
        return;
    }
    for (i = 0; i < 4; i++) {
        float born = i < LAYERS ? layer_goes[i] : NOVA_BLAST;
        paint(L_GAS + i, props.tint[i], (i < LAYERS ? 0.32f : 0.16f) * left_of(time, born, born + (i < LAYERS ? 5 : 30)), 1);
    }
    heat = 0.6f + 0.8f * along;
    paint(L_ROCK, ember, 0.4f, 1);
    paint(L_LAVA, lava, 12 * heat, 1);
    paint(L_EMBER, ember, 7 * heat, 1);
    paint(L_GLARE, orange, 2 * heat, 0);
    paint(L_GLOW, orange, time < NOVA_BLAST ? 0.9f * along * along : 0, 1);
    paint(L_BOLT, bolt, 16, 1);
    paint(L_SKIN, storm, 1, time < 3 ? 0.22f * time : 0.66f);       /* it gets dark under the storm */
    paint(L_ICE, ice, 1, 1);
    paint(L_DUST, ice, 0.35f * left_of(time, NOVA_BLAST, NOVA_BLAST + 14), 1);
}

/* A see-through picture in space, seen from both sides. light is how bright its four corners are. */
static int put_picture(Heap *heap, const float *at, const float *right, const float *up, const float *box, const float *light)
{
    static const signed char side[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    Corner c[4];
    int i, k;
    memset(c, 0, sizeof c);
    for (i = 0; i < 4; i++) {
        for (k = 0; k < 3; k++) c[i].at[k] = at[k] + right[k] * side[i][0] + up[k] * side[i][1];
        c[i].face[2] = 1;
        c[i].uv[0] = side[i][0] < 0 ? box[0] : box[2];
        c[i].uv[1] = side[i][1] < 0 ? box[3] : box[1];
        c[i].deep = light[i];
    }
    return put_triangle(heap, &c[0], &c[1], &c[2]) && put_triangle(heap, &c[0], &c[2], &c[3]) && put_triangle(heap, &c[0], &c[2], &c[1]) && put_triangle(heap, &c[0], &c[3], &c[2]);
}
static float as_it_is(float light) { return light < 0 ? 0 : light > 1 ? 1 : light; }

static const float puff_box[4] = {0.004f, 0.008f, 0.121f, 0.242f}, glow_box[4] = {0, 0, 0.71f, 0.69f};     /* the glow isn't in the middle of its picture */
/* Puffs of gas around the middle, thick here and thin there. stretch makes them streaks that point outwards. */
static int make_cloud(Heap *heap, float inner, float outer, int count, float puff, float stretch)
{
    int made = 0, tries, i;
    for (tries = 0; made < count && tries < count * 20; tries++) {
        float way[3], thick[3] = {0}, at[3], right[3] = {0}, up[3] = {0}, light[4], out, size, turn;
        do for (i = 0; i < 3; i++) way[i] = chance(-1, 1); while (!make_unit(way));
        wave(way, 2.2f, 1, thick);
        if (thick[0] < chance(-0.35f, 0.45f)) continue;
        out = chance(inner, outer) * (1 + 0.18f * thick[1]);
        size = puff * chance(0.6f, 1.4f);
        for (i = 0; i < 3; i++) at[i] = way[i] * out;
        turn = stretch > 1 ? atan2f(way[1], way[0]) : chance(0, 6.28f);
        right[0] = cosf(turn) * size * stretch; right[1] = sinf(turn) * size * stretch;
        up[0] = -sinf(turn) * size; up[1] = cosf(turn) * size;
        light[0] = light[1] = light[2] = light[3] = chance(0.25f, 1) * (0.6f + 0.4f * thick[0]);
        if (!put_picture(heap, at, right, up, puff_box, light)) return 0;
        made++;
    }
    return 1;
}
/* A flat disc with a hole, brightest inside. Its picture is wound around it. */
static int make_disc(Heap *heap, float inner, float outer, float waves)
{
    enum { STEPS = 72, ROWS = 6 };
    int i, r, k;
    for (r = 0; r < ROWS; r++) for (i = 0; i < STEPS; i++) {
        Corner c[4];
        memset(c, 0, sizeof c);
        for (k = 0; k < 4; k++) {
            float along = (float)(r + (k == 1 || k == 2)) / ROWS, turn = 6.2831853f * (i + (k >= 2)) / STEPS, out = inner + (outer - inner) * along;
            c[k].at[0] = cosf(turn) * out; c[k].at[2] = sinf(turn) * out;
            c[k].face[1] = 1;
            c[k].uv[0] = along * 0.8f; c[k].uv[1] = (float)(i + (k >= 2)) / STEPS * waves;
            c[k].deep = along == 0 ? 0.5f : (1 - along) * (1 - along) * 1.2f;
        }
        if (!put_triangle(heap, &c[0], &c[1], &c[2]) || !put_triangle(heap, &c[0], &c[2], &c[3]) || !put_triangle(heap, &c[0], &c[2], &c[1]) || !put_triangle(heap, &c[0], &c[3], &c[2])) return 0;
    }
    return 1;
}
/* Two beams of light, up and down, thin at the star and fading out. */
static int make_beams(Heap *heap)
{
    int half, step, k, i;
    for (half = -1; half <= 1; half += 2) for (step = 0; step < 8; step++) for (k = 0; k < 3; k++) {
        float turn = 1.0471976f * k, last = (step + 1) / 8.0f, first = step / 8.0f, wide = 0.05f + 0.14f * (first + last) / 2, at[3], right[3], up[3] = {0, (last - first) / 2 * half, 0}, light[4];
        static const float box[4] = {0, 0.345f, 0.71f, 0.345f};
        right[0] = cosf(turn) * wide; right[1] = 0; right[2] = sinf(turn) * wide;
        at[0] = at[2] = 0; at[1] = half * (first + last) / 2;
        for (i = 0; i < 4; i++) { float out = i < 2 ? first : last; light[i] = (1 - out) * (1 - out); }
        if (!put_picture(heap, at, right, up, box, light)) return 0;
    }
    return 1;
}
/* A crooked line of light over the front of a ball of size 1, with a branch or two. */
static int make_bolt(Heap *heap)
{
    float at[2] = {chance(-0.1f, 0.1f), chance(-0.1f, 0.1f)}, turn = chance(0, 6.28f), side[2] = {at[0], at[1]};
    int i, k, line;
    for (line = 0; line < 3; line++) {
        float now[2] = {side[0], side[1]}, way = turn + (line ? chance(-1.1f, 1.1f) : 0);
        for (i = 0; i < (line ? 5 : 9); i++) {
            float next[2], bend = way + chance(-0.8f, 0.8f), mid[3], right[3], up[3], light[4], wide = 0.022f - 0.0016f * i - 0.004f * line, z[2];
            static const float box[4] = {0, 0.345f, 0.71f, 0.345f};
            next[0] = now[0] + cosf(bend) * 0.06f; next[1] = now[1] + sinf(bend) * 0.06f;
            z[0] = sqrtf(1 - now[0] * now[0] - now[1] * now[1]); z[1] = sqrtf(1 - next[0] * next[0] - next[1] * next[1]);
            for (k = 0; k < 2; k++) { mid[k] = (now[k] + next[k]) / 2; up[k] = (next[k] - now[k]) / 2; }
            mid[2] = (z[0] + z[1]) / 2; up[2] = (z[1] - z[0]) / 2;
            right[0] = -sinf(bend) * wide; right[1] = cosf(bend) * wide; right[2] = 0;
            light[0] = light[1] = light[2] = light[3] = line ? 0.6f : 1;
            if (!put_picture(heap, mid, right, up, box, light)) return 0;
            now[0] = next[0]; now[1] = next[1];
            if (!line && i == 3) { side[0] = now[0]; side[1] = now[1]; }
        }
    }
    {       /* the clouds around it light up */
        float mid[3] = {side[0], side[1], 0}, right[3] = {0.34f, 0, 0}, up[3] = {0, 0.34f, 0}, light[4] = {0.03f, 0.03f, 0.03f, 0.03f};
        mid[2] = sqrtf(1 - side[0] * side[0] - side[1] * side[1]) + 0.05f;
        return put_picture(heap, mid, right, up, glow_box, light);
    }
}
/* Lumps of ice and rock in one part of the rings, which are flat around y. middle is where that part is. */
static int make_ice(Heap *heap, float from, float to, float inner, float outer, int count, const float *middle)
{
    static const signed char tip[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    static const unsigned char side[8][3] = {{0,2,4},{4,2,1},{1,2,5},{5,2,0},{4,3,0},{1,3,4},{5,3,1},{0,3,5}};
    int n, i, k;
    for (n = 0; n < count; n++) {
        float turn = chance(from, to), out = chance(inner, outer), size = 0.008f + 0.03f * chance(0, 1) * chance(0, 1) * chance(0, 1), at[3], point[6][3], axis[3], m[16];
        do for (i = 0; i < 3; i++) axis[i] = chance(-1, 1); while (!make_unit(axis));
        turn_matrix(axis, chance(0, 6), m);
        at[0] = cosf(turn) * out; at[1] = chance(-0.02f, 0.02f); at[2] = sinf(turn) * out;
        for (i = 0; i < 6; i++) {
            float last = size * chance(0.6f, 1.3f);
            for (k = 0; k < 3; k++) point[i][k] = at[k] - middle[k] + (tip[i][0] * m[k] + tip[i][1] * m[4 + k] + tip[i][2] * m[8 + k]) * last;
        }
        for (i = 0; i < 8; i++) {
            Corner c[3];
            float a[3], b[3], face[3];
            memset(c, 0, sizeof c);
            for (k = 0; k < 3; k++) { a[k] = (point[side[i][1]][k] - point[side[i][0]][k]) * 100; b[k] = (point[side[i][2]][k] - point[side[i][0]][k]) * 100; }
            face[0] = a[1] * b[2] - a[2] * b[1]; face[1] = a[2] * b[0] - a[0] * b[2]; face[2] = a[0] * b[1] - a[1] * b[0];
            if (!make_unit(face)) continue;
            for (k = 0; k < 3; k++) {
                memcpy(c[k].at, point[side[i][k]], 12);
                memcpy(c[k].face, face, 12);
                c[k].uv[0] = k == 1; c[k].uv[1] = k == 2;
            }
            if (!put_triangle(heap, &c[0], &c[1], &c[2])) return 0;
        }
    }
    return 1;
}

/* Makes a smooth ball lumpy, with hotter and cooler patches, and winds the picture around it without pinching the poles. */
static void roughen(Heap *heap)
{
    unsigned i;
    int k, n, flat;
    for (i = 0; i + 2 < heap->count; i += 3) {
        Corner *c = &heap->corner[i];
        for (flat = 0, k = 1; k < 3; k++) if (fabsf(c[0].face[k] + c[1].face[k] + c[2].face[k]) > fabsf(c[0].face[flat] + c[1].face[flat] + c[2].face[flat])) flat = k;
        for (n = 0; n < 3; n++) {
            float add[3] = {0};
            wave(c[n].face, 2.3f, 0.35f, add);
            wave(c[n].face, 6, 0.2f, add);
            c[n].deep = 0.3f + add[0];
            for (k = 0; k < 3; k++) c[n].at[k] *= 1 + add[1] * 0.12f;
            c[n].uv[0] = c[n].face[(flat + 1) % 3] * 0.6f + flat * 0.37f;
            c[n].uv[1] = c[n].face[(flat + 2) % 3] * 0.6f;
        }
    }
}

static BYTE *plain_look(const char *kind, const char *name, BYTE how)
{
    BYTE *look = new_look(kind, name);
    if (look) look[0x4c] = how;                 /* 1: hidden behind what's in front, 2: hides what's behind, 4: light doesn't matter */
    return look;
}
static int make_prop_looks(void)
{
    static BYTE *pictures, *glow, *smoke, *lava, *rock;
    static const char *const names[] = {"VillainCloudRed", "VillainCloudBlue", "VillainCloudGreen", "VillainGas0", "VillainGas1", "VillainGas2", "VillainGas3", "VillainGlow", "VillainBeam"};
    /* looks with the same name are one and the same, and what the last star left has to keep its colours */
    static const char *const left[2][6] = {{"VillainLeftBall", "VillainLeftWhite", "VillainLeftGlow", "VillainLeftBeam", "VillainLeftDisc", "VillainLeftGlare"},
                                           {"VillainLeftBall2", "VillainLeftWhite2", "VillainLeftGlow2", "VillainLeftBeam2", "VillainLeftDisc2", "VillainLeftGlare2"}};
    static int other;
    int i;
    if (props.star) other = !other;
    memset(look_of, 0, sizeof look_of);
    look_of[L_LEFT_BALL] = plain_look("Constant", left[other][0], 7);
    look_of[L_LEFT_WHITE] = light_look(left[other][1], &glow, "CircleGalaxyCore");
    look_of[L_LEFT_GLOW] = light_look(left[other][2], &glow, "CircleGalaxyCore");
    look_of[L_LEFT_BEAM] = light_look(left[other][3], &glow, "CircleGalaxyCore");
    look_of[L_LEFT_DISC] = light_look(left[other][4], &smoke, "rock_02");
    look_of[L_LEFT_GLARE] = copy_look("asteroid_bloom", left[other][5]);
    for (i = L_RED; i <= L_BEAM; i++) look_of[i] = i < L_GLOW ? light_look(names[i], &pictures, "Particles") : light_look(names[i], &glow, "CircleGalaxyCore");
    look_of[L_WHITE] = light_look("VillainWhite", &glow, "CircleGalaxyCore");
    look_of[L_DUST] = light_look("VillainDust", &pictures, "Particles");
    look_of[L_BOLT] = light_look("VillainBolt", &glow, "CircleGalaxyCore");
    look_of[L_DISC] = light_look("VillainDisc", &smoke, "rock_02");
    look_of[L_LAVA] = light_look("VillainCoreVeins", &lava, "Lava");
    look_of[L_EMBER] = light_look("VillainCoreEmbers", &rock, "rock_01");
    look_of[L_SKIN] = plain_look("Constant_Alpha", "VillainSkin", 5);
    look_of[L_BALL] = plain_look("Constant", "VillainBall", 7);
    look_of[L_ROCK] = copy_look("rocks", "VillainCoreRock");
    look_of[L_ICE] = copy_look("rocks", "VillainIce");
    look_of[L_GLARE] = copy_look("asteroid_bloom", "VillainPropGlare");
    for (i = 0; i < LOOKS; i++) if (!look_of[i]) { mega->log("look %d is missing", i); hide_looks(); return 0; }
    return 1;
}

/* What a model is made of, up to 4 looks. */
typedef struct { Heap heap; int look; float (*heat)(float); BYTE *real; } Layer;
static Prop *add_prop(int kind, Layer *layer, int layers, BYTE *like, float born, float end)
{
    BYTE *model = NULL;
    float middle[3];
    Prop *p = props.count < MAX_PROPS ? &props.prop[props.count] : NULL;
    int i;
    if (p) ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(&model, (const char *)AT(0xa5c66b));
    for (i = 0; model && i < layers; i++) weld(&layer[i].heap);
    if (model) for (i = 0; i < layers; i++) add_to_model(&model, &layer[i].heap, layer[i].real ? layer[i].real : look_of[layer[i].look], like, layer[i].real != NULL, layer[i].heat);
    for (i = 0; i < layers; i++) drop_heap(&layer[i].heap);
    if (!model) return NULL;
    memset(p, 0, sizeof *p);
    if (model_size(model, middle)) { finish_model(&model); p->object = new_object(&model); }
    drop_model(&model);
    if (!p->object) return NULL;
    p->kind = kind; p->born = born; p->end = end; p->size = 1;
    p->base[0] = p->base[4] = p->base[8] = 1;
    props.count++;
    return p;
}
/* Every corner gets the brightest spot of the glow picture. */
static float full_light(float deep) { (void)deep; return 1; }
static int all_bright(Layer *l)
{
    unsigned i;
    for (i = 0; i < l->heap.count; i++) l->heap.corner[i].uv[0] = l->heap.corner[i].uv[1] = 0.35f;
    l->heat = full_light;
    return 1;
}
static void add_cloud(BYTE *like, int look, float born, float end, float inner, float outer, int count, float puff, float stretch, float size, float speed)
{
    Layer l = {{0}, look, as_it_is, NULL};
    Prop *p;
    if (!make_cloud(&l.heap, inner, outer, count, puff, stretch)) return;
    if ((p = add_prop(CLOUD, &l, 1, like, born, end))) { p->size = size; p->speed = speed; }
}

#define FOREVER          1e9f                   /* until you travel */
/* Turns something so that its top points mostly sideways on the screen, and a bit towards the player. */
static void point_up(Prop *p, const float *seen, float towards)
{
    float m[16], *x = p->base, *y = p->base + 3, *z = p->base + 6;
    int i;
    face_matrix(seen, props.middle, 1, m);
    for (i = 0; i < 3; i++) { y[i] = m[4 + i] + m[i] * 0.35f + m[8 + i] * towards; x[i] = m[i]; }
    make_unit(y);
    for (i = 0; i < 3; i++) z[i] = x[(i + 1) % 3] * y[(i + 2) % 3] - x[(i + 2) % 3] * y[(i + 1) % 3];
    make_unit(z);
    for (i = 0; i < 3; i++) x[i] = y[(i + 1) % 3] * z[(i + 2) % 3] - y[(i + 2) % 3] * z[(i + 1) % 3];
}
static void dress_star(BYTE *like, const float *seen)
{
    static const float flat[3] = {0}, big_right[3] = {1, 0, 0}, big_up[3] = {0, 1, 0}, full[4] = {1, 1, 1, 1};
    Layer l[3];
    Prop *p;
    memset(l, 0, sizeof l);
    l[0].look = L_SKIN;
    if (make_core(&l[0].heap, 1)) add_prop(SKIN, l, 1, like, 0, AFTER);
    add_cloud(like, L_BLUE, NOVA_BLAST, NOVA_BLAST + 75, 0.1f, 0.62f, 130, 0.2f, 1, 0.5f, 0.42f);
    add_cloud(like, L_GREEN, NOVA_BLAST, NOVA_BLAST + 75, 0.5f, 0.85f, 120, 0.15f, 1.5f, 0.5f, 0.5f);
    add_cloud(like, L_RED, NOVA_BLAST, NOVA_BLAST + 75, 0.75f, 1.05f, 220, 0.11f, 2.6f, 0.5f, 0.6f);
    memset(l, 0, sizeof l);
    l[0].look = props.hole ? L_LEFT_BALL : L_LEFT_WHITE;
    l[1].look = L_LEFT_GLARE;
    if (make_core(&l[0].heap, 1) && (props.hole || all_bright(&l[0])) && (props.hole || make_core(&l[1].heap, 1)) && (p = add_prop(BALL, l, 2, like, NOVA_BLAST + 0.3f, FOREVER))) p->size = props.hole ? 0.13f : 0.035f;
    memset(l, 0, sizeof l);
    l[0].look = L_LEFT_GLOW; l[0].heat = as_it_is;
    if (put_picture(&l[0].heap, flat, big_right, big_up, glow_box, full))
        if ((p = add_prop(GLOW, l, 1, like, NOVA_BLAST + 0.3f, FOREVER))) p->size = props.hole ? 0.3f : 0.22f;
    memset(l, 0, sizeof l);
    l[0].look = props.hole ? L_LEFT_DISC : L_LEFT_BEAM; l[0].heat = as_it_is;
    if ((props.hole ? make_disc(&l[0].heap, 0.36f, 1, 6) : make_beams(&l[0].heap)) && (p = add_prop(props.hole ? DISC : BEAM, l, 1, like, NOVA_BLAST + 0.3f, FOREVER))) {
        p->size = props.hole ? 0.55f : 0.9f;
        p->spin = props.hole ? 1.6f : 2.6f;
        p->lean = props.hole ? 0 : 0.7f;
        point_up(p, seen, props.hole ? 0.4f : 0.15f);
    }
}

/* Cuts the planet's own model into belts around its axis, so that every belt keeps its picture. */
static int make_belts(const Ball *ball, float size, Heap *belt)
{
    unsigned i;
    int k, n;
    for (i = 0; i + 2 < ball->corners; i += 3) {
        Corner c[3];
        float high = -1;                            /* its highest corner, so that a whole row of triangles stays together */
        memset(c, 0, sizeof c);
        for (k = 0; k < 3; k++) {
            unsigned v = ball->index[i + k];
            if (v >= ball->count) return 0;
            memcpy(c[k].at, ball->at + v * 3, 12);
            memcpy(c[k].face, c[k].at, 12);
            if (!make_unit(c[k].face)) c[k].face[1] = 1;
            c[k].from = v;
            c[k].uv[0] = half_to_float(ball->uv[v] & 0xffff);
            c[k].uv[1] = half_to_float(ball->uv[v] >> 16);
            if (c[k].at[1] / size > high) high = c[k].at[1] / size;
        }
        n = (int)(acosf(high < -1 ? -1 : high > 1 ? 1 : high) / 3.1415927f * BELTS + 0.001f);
        if (n >= BELTS) n = BELTS - 1;
        if (!put_triangle(&belt[n], &c[0], &c[1], &c[2])) return 0;
    }
    return 1;
}
/* The rings break into 12 swarms of ice that fly off when the planet bursts. */
static void shatter_ring(BYTE *like, const float *ring)
{
    Layer l[2];
    Prop *p;
    int i, k;
    for (i = 0; i < 12; i++) {
        float from = 6.2831853f * i / 12, to = from + 6.2831853f / 12, mid[3] = {cosf((from + to) / 2) * RING_MIDDLE, 0, sinf((from + to) / 2) * RING_MIDDLE}, box[4], light[4];
        memset(l, 0, sizeof l);
        l[0].look = L_ICE; l[1].look = L_DUST; l[1].heat = as_it_is;
        memcpy(box, puff_box, sizeof box);
        make_ice(&l[0].heap, from, to, 1.25f, 2.27f, 90, mid);
        for (k = 0; k < 10; k++) {
            float turn = chance(from, to), out = chance(1.25f, 2.27f), at[3] = {cosf(turn) * out - mid[0], 0, sinf(turn) * out - mid[2]}, r[3] = {0.2f, 0, 0}, u[3] = {0, 0, 0.2f};
            light[0] = light[1] = light[2] = light[3] = chance(0.3f, 1);
            put_picture(&l[1].heap, at, r, u, box, light);
        }
        if (!(p = add_prop(ICE, l, 2, like, NOVA_BLAST, NOVA_BLAST + 40))) continue;
        for (k = 0; k < 3; k++) p->way[k] = (mid[0] * ring[k] + mid[2] * ring[8 + k]) / RING_MIDDLE + chance(-0.12f, 0.12f);
        p->speed = chance(0.16f, 0.3f);
        p->spin = chance(-0.12f, 0.12f);
        p->lean = chance(-0.1f, 0.1f);
        p->size = ring[12];
        for (k = 0; k < 9; k++) p->base[k] = ring[k / 3 * 4 + k % 3];
    }
}
static int dress_gas(BYTE *planet, BYTE *like, const float *ring)
{
    static const float flat[3] = {0}, big_right[3] = {1, 0, 0}, big_up[3] = {0, 1, 0}, full[4] = {1, 1, 1, 1};
    Heap belt[BELTS] = {{0}};
    Ball ball;
    BYTE *parts = *(BYTE **)(like + 0x294);
    float middle[3], size = model_size(like, middle) / sqrtf(3);
    Layer l[4];
    Prop *p;
    int i;
    ball.at = *(float **)(like + 0x1c); ball.count = *(unsigned *)(like + 0x20); ball.uv = *(DWORD **)(like + 0x4c); ball.index = *(unsigned **)(like + 0x7c); ball.corners = *(unsigned *)(like + 0x80);
    if (!(size > 0) || !ball.index || !ball.corners || *(unsigned *)(like + 0x50) < ball.count || !parts || !*(unsigned *)(like + 0x298)) { mega->log("no belts: %u points, %u corners, %u parts", ball.count, ball.corners, *(unsigned *)(like + 0x298)); return 0; }
    if (!make_belts(&ball, size, belt)) { for (i = 0; i < BELTS; i++) free(belt[i].corner); return 0; }
    if (*(int *)(planet + 0x70) == -1) ((void (__thiscall *)(BYTE *))AT(0x80a030))(planet);
    memcpy(props.matrix, planet + 0x70, sizeof props.matrix);
    mega->log("belts from %u points, %u parts, size %.3f, matrix row %.2f %.2f %.2f", ball.count, *(unsigned *)(like + 0x298), size, props.matrix[4], props.matrix[5], props.matrix[6]);
    for (i = 0; i < BELTS; i++) {
        memset(l, 0, sizeof l);
        l[0].heap = belt[i];
        l[0].real = *(BYTE **)(planet + 0x2a0) ? *(BYTE **)(planet + 0x2a0) : *(BYTE **)parts;     /* how it looks from space */
        if ((p = add_prop(BELT, l, 1, like, 0, NOVA_BLAST))) p->spin = (i & 1 ? -1 : 1) * chance(0.12f, 0.3f) * (i == BELTS / 2 ? 1.6f : 1);
    }
    memset(l, 0, sizeof l);
    l[0].look = L_ROCK; l[1].look = L_EMBER; l[1].heat = ember_heat; l[2].look = L_LAVA; l[2].heat = vein_heat; l[3].look = L_GLARE;
    for (i = 0; i < 4; i++) { make_core(&l[i].heap, 1); roughen(&l[i].heap); }
    add_prop(CORE, l, 4, like, 0, AFTER);
    memset(l, 0, sizeof l);
    l[0].look = L_GLOW; l[0].heat = as_it_is;
    if (put_picture(&l[0].heap, flat, big_right, big_up, glow_box, full) && (p = add_prop(GLOW, l, 1, like, layer_goes[1], AFTER))) p->size = 0.75f;
    memset(l, 0, sizeof l);
    l[0].look = L_SKIN;
    if (make_core(&l[0].heap, 1)) add_prop(SKIN, l, 1, like, 0, NOVA_BLAST);
    for (i = 0; i < 6; i++) {
        memset(l, 0, sizeof l);
        l[0].look = L_BOLT; l[0].heat = as_it_is;
        if (make_bolt(&l[0].heap)) add_prop(BOLT, l, 1, like, 0.4f, BELTS_GO);
    }
    for (i = 0; i < LAYERS; i++) add_cloud(like, L_GAS + i, layer_goes[i], layer_goes[i] + 5, 0.78f, 1, 170, 0.17f, 1.3f, 0.95f - 0.2f * i, 0.34f);
    add_cloud(like, L_GAS + 3, NOVA_BLAST, NOVA_BLAST + 30, 0.35f, 1, 170, 0.2f, 1.7f, 0.3f, 0.55f);
    if (ring) shatter_ring(like, ring);
    return 1;
}

static void clear_props(void)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = props.count ? props_scene() : NULL;
    int k;
    if (scene && scene == props.scene) {
        step_in(step, scene);
        for (k = 0; k < props.count; k++) if (props.prop[k].object) remove_piece(scene, props.prop[k].object);
        step_out(step);
    }
    if (props.count) mega->log("cleared %d parts after %.1f s", props.count, props.time);
    props.count = 0;
    hide_looks();
}
/* Everything here works on props, so what's left of a star takes its place for a moment. */
static void swap_remains(int back)
{
    static Props was;
    static BYTE *looks[LOOKS];
    if (!back) {
        was = props;
        memcpy(looks, look_of, sizeof looks);
        props = remains;
        hide_looks();               /* its colours don't change any more */
    } else {
        remains = props;
        props = was;
        memcpy(look_of, looks, sizeof looks);
    }
}
static void clear_remains(void)
{
    if (!remains.count) return;
    swap_remains(0);
    clear_props();
    swap_remains(1);
}
/* Makes room for the next explosion. The neutron star or black hole of the last one stays until you travel. */
static void put_aside(void)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = props.count ? props_scene() : NULL;
    int k, stays = 0;
    if (props.star && !props.galaxy && !props.split && scene && scene == props.scene && props.time > AFTER)
        for (k = 0; k < props.count; k++) stays += props.prop[k].object && props.prop[k].end == FOREVER;
    if (stays) {
        clear_remains();
        step_in(step, scene);
        for (k = 0; k < props.count; k++) if (props.prop[k].object && props.prop[k].end != FOREVER) {
            remove_piece(scene, props.prop[k].object);
            props.prop[k].object = NULL;
        }
        step_out(step);
        remains = props;
        props.count = 0;
        hide_looks();
        mega->log("the %s stays, in %d parts", remains.hole ? "black hole" : "neutron star", stays);
    } else clear_props();
}
/* The planet's or star's second to last moments get dressed up. Called inside its scene. Returns 1 when our own belts stand in for the planet. */
static int dress(BYTE *scene, BYTE *planet, const float *ring)
{
    BYTE *like = *(BYTE **)(planet + 0x110);
    DWORD start = GetTickCount();
    int belts = 0;
    props.count = 0;
    memset(&props, 0, sizeof props);
    memcpy(props.middle, ((float *(__thiscall *)(void *))AT(0x44b430))(planet), sizeof props.middle);
    props.radius = ((float (__thiscall *)(void *))AT(0x44b500))(planet);
    props.now = 1;
    props.dice = rand();
    props.scene = scene;
    props.star = *(int *)(planet + PLANET_KIND) == 2;
    props.hole = props.star && nova.look == &star_looks[BLUE];     /* the big hot ones are blue */
    finish_cut();                       /* it needs the seed too */
    bend_seed = rand() * 32768u + rand();
    light_above = 0.002f;
    if (!like || !(props.radius > 0) || !make_prop_looks()) return 0;
    if (props.star) { memcpy(props.tint, nova.look->cloud, sizeof nova.look->cloud); memcpy(props.tint[3], nova.look->dying, sizeof props.tint[3]); }        /* the 3 clouds, and then the dying star */
    if (props.star) dress_star(like, (float *)(scene + 0x2e0));
    else {
        gas_colours(planet, props.tint);
        belts = dress_gas(planet, like, ring);
    }
    colour_props(0);
    mega->log("%d parts made in %lu ms%s", props.count, GetTickCount() - start, props.hole ? ", it leaves a black hole" : "");
    return belts;
}
/* A rocky planet comes apart by itself, so this is only for its rings. */
static void dress_rock(BYTE *scene, BYTE *planet, const float *ring)
{
    BYTE *like = *(BYTE **)(planet + 0x110);
    put_aside();
    memset(&props, 0, sizeof props);
    memcpy(props.middle, rock.middle, sizeof props.middle);
    props.radius = rock.radius;
    props.now = 1;
    props.dice = rand();
    props.scene = scene;
    finish_cut();                       /* it needs the seed too */
    bend_seed = rand() * 32768u + rand();
    light_above = 0.002f;
    if (!like || !make_prop_looks()) return;
    shatter_ring(like, ring);
    colour_props(0);
    mega->log("its rings are in %d parts", props.count);
}

static int read_mark(BYTE *planet, float *m);
/* ---- a planet cut in half by heat vision. Its own model goes through a flat plane, and each half gets a disc
 * that shows what's inside. The plane: way (a direction in the model) and how far from the middle, both in planet sizes. */
/* The part of a triangle on one side of the plane. */
static int put_side(Heap *heap, const Corner *three, const float *way, float off, float side)
{
    Corner out[4];
    int i, k, n = 0;
    for (i = 0; i < 3; i++) {
        const Corner *a = &three[i], *b = &three[(i + 1) % 3];
        float from = side * (dot(a->at, way) - off), to = side * (dot(b->at, way) - off);
        if (from >= 0) out[n++] = *a;
        if ((from >= 0) != (to >= 0)) {
            float along = from / (from - to);
            Corner *c = &out[n++];
            *c = along < 0.5f ? *a : *b;
            for (k = 0; k < 3; k++) { c->at[k] = a->at[k] + (b->at[k] - a->at[k]) * along; c->face[k] = a->face[k] + (b->face[k] - a->face[k]) * along; }
            for (k = 0; k < 2; k++) c->uv[k] = a->uv[k] + (b->uv[k] - a->uv[k]) * along;
            c->deep = a->deep + (b->deep - a->deep) * along;
            if (!make_unit(c->face)) memcpy(c->face, a->face, sizeof c->face);
        }
    }
    for (k = 2; k < n; k++) if (!put_triangle(heap, &out[0], &out[k - 1], &out[k])) return 0;
    return 1;
}
/* How hot the inside is, this far from the middle. A star is the same everywhere, only brighter in the middle. */
static float inside_heat(const float *at, int kind)
{
    float out = sqrtf(dot(at, at)), rough[3] = {0}, heat, rim;
    wave(at, 3, 0.5f, rough);
    wave(at, 9, 0.25f, rough);
    rim = out > 0.9f ? (out - 0.9f) * 8 : 0;                                    /* where the ray went in */
    if (kind == 2) heat = 1 - 0.7f * out + 0.15f * rough[0];
    else if (kind == 1) heat = (out < 0.3f ? 1 : 0.42f - 0.2f * out + 0.2f * sinf(out * 26 + 3 * rough[1])) + 0.12f * rough[0];     /* belts, all the way in */
    else heat = (out < 0.45f ? 1 : 1 - (out - 0.45f) * 2.1f) + 0.4f * rough[0];
    if (heat < rim) heat = rim;
    return heat < 0 ? 0 : heat > 1 ? 1 : heat;
}
/* The flat side of a half. bright: only its hottest part, for the glare. */
static int make_inside(Heap *all, Heap *bright, float size, const float *way, float off, float side, int kind)
{
    enum { CIRCLES = 28, STEPS = 96 };
    static const char row_of[2][3] = {{0, 1, 1}, {0, 1, 0}}, col_of[2][3] = {{0, 0, 1}, {0, 1, 1}};
    float right[3] = {0}, up[3], wide = sqrtf(1 - off * off);
    int c, s, half, i, k, flat = fabsf(way[1]) < 0.9f;
    right[flat] = 1;
    for (k = 0; k < 3; k++) up[k] = way[(k + 1) % 3] * right[(k + 2) % 3] - way[(k + 2) % 3] * right[(k + 1) % 3];
    make_unit(up);
    for (k = 0; k < 3; k++) right[k] = up[(k + 1) % 3] * way[(k + 2) % 3] - up[(k + 2) % 3] * way[(k + 1) % 3];
    for (c = 0; c < CIRCLES; c++) for (s = 0; s < STEPS; s++) for (half = 0; half < 2; half++) {
        Corner three[3];
        float hot = 0;
        if (!c && half) continue;                       /* the innermost ones have only one */
        memset(three, 0, sizeof three);
        for (i = 0; i < 3; i++) {
            float out = wide * (c + row_of[half][i]) / CIRCLES, turn = 6.2831853f * (s + col_of[half][i]) / STEPS, x = cosf(turn) * out, y = sinf(turn) * out, at[3];
            Corner *it = &three[side > 0 ? 2 - i : i];   /* it faces away from its half */
            for (k = 0; k < 3; k++) { at[k] = way[k] * off + right[k] * x + up[k] * y; it->at[k] = at[k] * size; it->face[k] = -side * way[k]; }
            it->uv[0] = kind == 2 ? 0.35f : x * 0.6f;
            it->uv[1] = kind == 2 ? 0.35f : y * 0.6f;
            it->deep = inside_heat(at, kind);
            hot += it->deep / 3;
        }
        if (!put_triangle(all, &three[0], &three[1], &three[2]) || (hot > 0.6f && !put_triangle(bright, &three[0], &three[1], &three[2]))) return 0;
    }
    return 1;
}
static int copy_heap(Heap *to, const Heap *from)
{
    unsigned i;
    for (i = 0; i + 2 < from->count; i += 3) if (!put_triangle(to, &from->corner[i], &from->corner[i + 1], &from->corner[i + 2])) return 0;
    return 1;
}
/* The outside: the planet's own model, a heap for each of its parts. */
static int cut_shell(const Ball *ball, const float *way, float off, float side, Heap *parts)
{
    unsigned t, part = 0;
    int k, j;
    for (t = 0; t + 2 < ball->corners; t += 3) {
        Corner c[3];
        while (part + 1 < ball->parts && t >= ball->end[part]) part++;
        memset(c, 0, sizeof c);
        for (k = 0; k < 3; k++) {
            unsigned v = ball->index[t + k];
            if (v >= ball->count) return 0;
            memcpy(c[k].at, ball->at + v * 3, 12);
            if (ball->facing) for (j = 0; j < 3; j++) c[k].face[j] = (signed char)(ball->facing[v] >> j * 8) / 127.0f;
            else { memcpy(c[k].face, c[k].at, 12); if (!make_unit(c[k].face)) c[k].face[1] = 1; }
            c[k].uv[0] = half_to_float(ball->uv[v] & 0xffff);
            c[k].uv[1] = half_to_float(ball->uv[v] >> 16);
            c[k].from = v;
        }
        if (!put_side(&parts[part], c, way, off, side)) return 0;
    }
    return 1;
}
/* A star's outside is a ball of our own: the game draws a star in a way that only works for a whole one. */
static int cut_star(float size, const float *way, float off, float side, Heap *to)
{
    Heap ball = {0};
    unsigned i;
    int ok = make_core(&ball, size);
    for (i = 0; ok && i + 2 < ball.count; i += 3) ok = put_side(to, &ball.corner[i], way, off * size, side);
    drop_heap(&ball);
    return ok;
}

/* Makes the halves. cut is the plane's direction in the planets' scene, seen is where the player is. Called inside that scene. */
static int dress_split(BYTE *scene, BYTE *planet, const float *cut, float off, const float *seen, const float *ring)
{
    static const float flat[3] = {0}, big_right[3] = {1, 0, 0}, big_up[3] = {0, 1, 0}, full[4] = {1, 1, 1, 1};
    BYTE *like = *(BYTE **)(planet + 0x110), *parts, *look[MAX_PARTS];
    float mark[12], local[3], middle[3], size, most;
    int kind = *(int *)(planet + PLANET_KIND), i, k, n, side, made = 0;
    Ball ball;
    Layer l[MAX_PARTS + 4];
    Prop *p;
    DWORD start = GetTickCount();
    if (!like || !read_mark(planet, mark) || !(size = model_size(like, middle) / sqrtf(3))) { mega->log("no model to cut"); return 0; }
    memset(&props, 0, sizeof props);
    memcpy(props.middle, mark + 9, sizeof props.middle);
    memcpy(props.matrix, planet + 0x70, sizeof props.matrix);
    props.radius = *(float *)(planet + SIZE);
    props.now = 1;
    props.scene = scene;
    props.split = kind + 1;
    finish_cut();                       /* it needs the seed too */
    bend_seed = rand() * 32768u + rand();
    light_above = size * 0.002f;
    if (!make_prop_looks()) return 0;
    memset(&ball, 0, sizeof ball);
    if (kind != 2) {
        ball.at = *(float **)(like + 0x1c); ball.count = *(unsigned *)(like + 0x20); ball.uv = *(DWORD **)(like + 0x4c);
        ball.index = *(unsigned **)(like + 0x7c); ball.corners = *(unsigned *)(like + 0x80);
        if (*(unsigned *)(like + 0x2c) >= ball.count) ball.facing = *(DWORD **)(like + 0x28);
        parts = *(BYTE **)(like + 0x294); ball.parts = *(unsigned *)(like + 0x298);
        if (!ball.index || !ball.corners || *(unsigned *)(like + 0x50) < ball.count || !parts || !ball.parts || ball.parts > MAX_PARTS) {
            mega->log("can't cut this one: %u points, %u corners, %u parts", ball.count, ball.corners, ball.parts);
            return 0;
        }
        for (k = 0; k < (int)ball.parts; k++) {
            ball.end[k] = *(unsigned *)(parts + k * 20 + 4) + *(unsigned *)(parts + k * 20 + 12);
            look[k] = *(BYTE **)(parts + k * 20);
            if (!kind) look[k] = look_of_planet(planet, look[k]);
            if (kind == 1 && *(BYTE **)(planet + PLANET_LOOK)) look[k] = *(BYTE **)(planet + PLANET_LOOK);      /* how it looks from space */
            else if (!kind && MADE_UP(planet_name(planet))) look[k] = own_ground(look[k], k);
        }
    }
    if (kind == 1) gas_colours(planet, props.tint);
    if (kind == 2) {
        memcpy(props.tint[0], planet + AIR_COLOR, sizeof props.tint[0]);
        for (most = 0.001f, k = 0; k < 3; k++) if (props.tint[0][k] > most) most = props.tint[0][k];
        for (k = 0; k < 3; k++) props.tint[0][k] /= most;
    }
    for (i = 0; i < 3; i++) local[i] = dot(cut, mark + i * 3);
    for (side = -1; side <= 1; side += 2) {
        Heap inside = {0}, bright = {0}, shell[MAX_PARTS] = {{0}};
        float toward[3];
        int ok = make_inside(&inside, &bright, size, local, off, side, kind);
        memset(l, 0, sizeof l);
        n = 0;
        if (kind == 2) {
            ok = ok && cut_star(size, local, off, side, &shell[0]) && copy_heap(&l[0].heap, &shell[0]) && copy_heap(&l[0].heap, &inside) && copy_heap(&l[1].heap, &shell[0]) && copy_heap(&l[3].heap, &l[0].heap);
            l[0].look = L_BALL;
            l[1].look = L_LAVA; l[1].heat = full_light;
            l[2].heap = inside; l[2].look = L_WHITE; l[2].heat = as_it_is;
            l[3].look = L_GLARE;
            drop_heap(&shell[0]);
            drop_heap(&bright);
            n = 4;
        } else {
            ok = ok && cut_shell(&ball, local, off * size, side, shell);
            for (k = 0; k < (int)ball.parts; k++) { l[n].heap = shell[k]; l[n++].real = look[k]; }
            ok = ok && copy_heap(&l[n].heap, &inside) && copy_heap(&l[n + 1].heap, &inside);
            l[n].look = kind ? L_BALL : L_ROCK;
            l[n + 1].look = L_EMBER; l[n + 1].heat = as_it_is;
            l[n + 2].heap = inside; l[n + 2].look = L_LAVA; l[n + 2].heat = lava_part;
            l[n + 3].heap = bright; l[n + 3].look = L_GLARE;
            n += 4;
        }
        if (!ok) { for (k = 0; k < n; k++) drop_heap(&l[k].heap); break; }
        if (!(p = add_prop(HALF, l, n, like, 0, FOREVER))) break;
        for (i = 0; i < 3; i++) { p->way[i] = cut[i] * side; toward[i] = seen[i] - props.middle[i]; }
        p->size = 0.375f + 0.6f * side * off;
        for (i = 0; i < 3; i++) p->base[i] = p->way[(i + 2) % 3] * toward[(i + 1) % 3] - p->way[(i + 1) % 3] * toward[(i + 2) % 3];      /* so that the cut sides turn to the player */
        if (!make_unit(p->base)) p->base[1] = 1;
        made++;
    }
    if (made < 2) { mega->log("cutting it in half failed"); return 0; }
    memset(l, 0, sizeof l);
    l[0].look = L_GLOW; l[0].heat = as_it_is;
    if (kind == 2 && put_picture(&l[0].heap, flat, big_right, big_up, glow_box, full) && (p = add_prop(GLOW, l, 1, like, 0, FOREVER))) p->size = 1.7f;
    for (i = 0; kind == 1 && i < LAYERS; i++) add_cloud(like, L_GAS + i, 0, 47, 0.1f, 0.85f, 130, 0.16f, 1.2f, 0.55f, 0.1f + 0.04f * i);
    if (ring) {                         /* the rings lose their hold, a lot slower than in an explosion */
        k = props.count;
        shatter_ring(like, ring);
        for (; k < props.count; k++) { props.prop[k].born -= NOVA_BLAST; props.prop[k].end -= NOVA_BLAST; props.prop[k].speed *= 0.3f; }
    }
    colour_props(0);
    mega->log("cut in half: kind %d, %u points, %u parts, %.2f off its middle, %d parts made in %lu ms", kind, ball.count, ball.parts, off, props.count, GetTickCount() - start);
    return 1;
}
static void (*do_place_prop)(BYTE *, const float *) = place_object;

static void run_props(float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    float __attribute__((aligned(16))) matrix[16];
    BYTE *scene;
    List *pieces;
    unsigned i;
    int k, left = 0;
    if (!props.count || seconds <= 0) return;
    props.time += seconds;
    scene = props_scene();
    pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    for (k = 0; k < props.count; k++) {
        Prop *p = &props.prop[k];
        if (!p->object) continue;
        for (i = 0; pieces && i < pieces->count && pieces->items[i] != p->object; i++) {}
        if (scene != props.scene || !pieces || i == pieces->count) {
            mega->log("the parts are gone after %.1f s", props.time);
            props.count = 0;
            hide_looks();
            return;
        }
        if (props.time >= p->end) {
            step_in(step, scene);
            remove_piece(scene, p->object);
            step_out(step);
            p->object = NULL;
            continue;
        }
        prop_matrix(p, k, props.time, (float *)(scene + 0x2e0), matrix);
        do_place_prop(p->object, matrix);
        left++;
    }
    if (!left) { mega->log("the last parts are gone"); props.count = 0; hide_looks(); return; }
    colour_props(props.time);
}

static void run_remains(float seconds)
{
    if (!remains.count) return;
    swap_remains(0);
    run_props(seconds);
    swap_remains(1);
}

/* Travelling moves what's left of the last planet along with you. */
static void stop_breaking(void)
{
    if (rock.going) { rock.going = 0; lose_ring(); mega->flash(0); }
    if (ruin.going) { ruin.going = 0; mega->flash(0); if (!ruin.gone) mega->log("the galaxy stays, something else came first"); }
    drop_built();
    clear_chunks();
    clear_props();
}

/* Stands in for the game peeling off the skin. */
static void __attribute__((fastcall, force_align_arg_pointer)) my_peel(void *peeler, void *unused, BYTE **model, const float *matrix, int kind, const float *name, const float *where)
{
    (void)unused;
    if (rock.going && rock.time == 0 && do_cut(model, matrix)) return;
    ((void (__thiscall *)(void *, BYTE **, const float *, int, const float *, const float *))AT(PEELS_SKIN))(peeler, model, matrix, kind, name, where);
}

/* The game breaks a planet by itself when the build-up on its ground is over. This stands in for that call. */
#define BREAKS_ROCK      0x7265d0       /* thiscall(planet, seen from, 6) */
#define GROUND_BREAKS    0x770396
static void __attribute__((fastcall, force_align_arg_pointer)) my_break_rock(BYTE *planet, void *unused, const float *from, float time)
{
    (void)unused;
    if (GLOBAL(BYTE, FREE_MODE) == 1 && !nova.going && *(int *)(planet + PLANET_KIND) == 0) { start_rock(planet, from); earn_planet(planet, 0); }
    ((void (__thiscall *)(void *, const float *, float))AT(BREAKS_ROCK))(planet, from, time);
}

/* Off the map for good, the way the game does it when a planet explodes. */
static void remove_object(BYTE *scene, unsigned type, unsigned place)
{
    List *all = objects(scene, type);
    unsigned i;
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *star = all->items[place], *root = GLOBAL(BYTE *, 0xa8b7cc), *entry;
    if (!*(char **)(star + 8) || !**(char **)(star + 8)) root = NULL;
    for (i = 0; i < all->count; i++) if (i != place && !(all->items[i][0x1c] & 8) && !strcmp(planet_name(all->items[i]), planet_name(star))) root = NULL;     /* the map goes by name, and that could be another one */
    if (root) {
        entry = ((BYTE *(__thiscall *)(void *, void *))AT(0x45a790))(root, *(void **)(star + 8));
        if (entry) ((void (__cdecl *)(void *, const char *))AT(0x55e590))(entry + 8, (const char *)AT(0xa0a2d4));
    }
    step_in(step, scene);
    star[0x1c] |= 8;
    ((char (__thiscall *)(BYTE *, int, unsigned))AT(0x873db0))(scene, GLOBAL(int, type), place);
    step_out(step);
}

/* A planet's rings go with it. */
static void remove_rings(BYTE *scene, const char *planet, const float *middle, float radius)
{
    int i = ring_place(scene, planet, middle, radius);
    List *rings = objects(scene, TYPE_RING);
    if (i < 0) { mega->log("%s has no ring, %u in all", planet, rings ? rings->count : 0); return; }
    mega->log("its ring \"%s\" is gone too", planet_name(rings->items[i]));
    remove_object(scene, TYPE_RING, i);
}

/* A burst of fire from the star's edge or the side you see, bigger and more often as it goes on. */
static void star_flare(BYTE *scene, float size)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    float way[3], at[3], side = 0, along = nova.time / NOVA_BLAST;
    int i;
    do for (i = 0; i < 3; i++) way[i] = chance(-1, 1); while (!make_unit(way));
    for (i = 0; i < 3; i++) side += way[i] * (nova.seen_from[i] - nova.middle[i]);
    for (i = 0; i < 3; i++) at[i] = nova.middle[i] + (side < 0 ? -way[i] : way[i]) * nova.radius * size * 1.04f;
    step_in(step, scene);
    do_play(ERUPTION, at, nova.radius * (22 + 40 * along) * chance(0.7f, 1.4f), 3, 1 | 4);
    step_out(step);
    nova.next = nova.time + 0.5f - 0.42f * along;
}

/* Every frame of play. The star is looked up again each time, in case the game dropped it. */
static void run_nova(float seconds)
{
    BYTE *scene;
    List *planets;
    float size, light, white;
    unsigned i;
    int c;
    if (seconds <= 0) return;
    if (effect_left > 0 && (effect_left -= seconds) <= 0) { put_effects_back(); mega->log("the explosion is over"); }
    if (!nova.going) return;
    nova.time += seconds;
    (nova.kind == 1 ? gas_look : nova_look)(nova.time, &size, &light, &white);
    if (nova.star) {
        scene = planet_scene();
        planets = scene ? objects(scene, TYPE_PLANET) : NULL;
        for (i = 0; planets && i < planets->count && planets->items[i] != nova.star; i++) {}
        if (!planets || i == planets->count || *(int *)(nova.star + PLANET_KIND) != nova.kind) {
            mega->log("it is out of reach, stopped after %.1f s", nova.time);
            nova.going = 0;
            mega->flash(0);
            return;
        }
        if (nova.time >= NOVA_BLAST + 0.1f) {
            mega->log("it is gone");
            if (nova.kind == 2) keep_light(nova.middle, nova.color);
            remove_rings(scene, planet_name(nova.star), nova.middle, nova.radius);
            remove_object(scene, TYPE_PLANET, i);
            nova.star = NULL;
        } else {
            const float *end = nova.look->dying;
            float most = end[0] > end[2] ? end[0] : end[2];
            float along = nova.time < NOVA_BLAST ? nova.time / NOVA_BLAST : 1;
            props.now = size;
            resize(nova.star, nova.size * (nova.belts ? 0.985f * belts_size(nova.time) + 0.001f : size));      /* our belts are around the planet then */
            for (c = 0; c < 3; c++) ((float *)(nova.star + AIR_COLOR))[c] = nova.color[c] * light * (nova.kind == 2 ? 1 + (0.15f + 0.85f * end[c] / most - 1) * along : 1);
            if (nova.kind == 2 && nova.time < NOVA_BLAST - NOVA_FALL && nova.time >= nova.next) star_flare(scene, size);
            if (nova.kind == 1 && nova.belts) for (; nova.layer < LAYERS && nova.time >= layer_goes[nova.layer]; nova.layer++) mega->log("layer %d goes", nova.layer + 1);
        }
    }
    mega->flash(white);
    if (nova.time > NOVA_BLAST + 3) nova.going = 0;
}

/* ---- the game's map. It has no fixed middle: when you fly far enough or arrive somewhere, the game moves and turns
 * everything to where you are. What this mod puts out there has to come along, so it watches a few planets,
 * and when they all jump the same way, so does everything here. */
typedef struct { BYTE *planet; float m[12]; } Mark;             /* 3 directions and a place */
static Mark marks[4];

static int read_mark(BYTE *planet, float *m)
{
    int i;
    if (planet[0x1c] & 8) return 0;
    if (*(int *)(planet + 0x70) == -1) do_refresh(planet);
    for (i = 0; i < 4; i++) memcpy(m + i * 3, planet + 0x70 + i * 16, 12);
    for (i = 0; i < 3; i++) if (!make_unit(m + i * 3)) return 0;
    return 1;
}
/* Turns a direction from the old map to the new one. */
static void map_turn(const float *old, const float *now, float *v)
{
    float along[3], out[3] = {0};
    int i, k;
    for (i = 0; i < 3; i++) along[i] = dot(v, old + i * 3);
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) out[k] += along[i] * now[i * 3 + k];
    memcpy(v, out, sizeof out);
}
static void map_place(const float *old, const float *now, float *v)
{
    int i;
    for (i = 0; i < 3; i++) v[i] -= old[9 + i];
    map_turn(old, now, v);
    for (i = 0; i < 3; i++) v[i] += now[9 + i];
}
static void map_matrix(const float *old, const float *now, float *m)
{
    int i;
    for (i = 0; i < 3; i++) map_turn(old, now, m + i * 4);
    map_place(old, now, m + 12);
}
static float apart(const float *a, const float *b)
{
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(dot(d, d));
}

/* The old star's light goes out when none of the planets around you are the ones it shone on. They can be away for a moment. */
static void watch_dusk(List *planets, const int *here, int count)
{
    unsigned n;
    int k, live = 0;
    if (!dusk.going) return;
    if (count) {
        for (dusk.known = k = 0; k < COUNT(marks); k++) if (here[k]) snprintf(dusk.near_[dusk.known++], sizeof dusk.near_[0], "%s", planet_name(marks[k].planet));
        return;
    }
    for (n = 0; n < planets->count; n++) {
        const char *name = planet_name(planets->items[n]);
        if (planets->items[n][0x1c] & 8) continue;
        live = 1;
        for (k = 0; k < dusk.known; k++) if (strcmp(name, "unnamed") && !strcmp(name, dusk.near_[k])) return;
    }
    if (!live) { dusk.empty = 1; return; }
    if (!dusk.known && !dusk.empty) return;             /* it has only just gone, and nothing is watched yet */
    dusk.going = 0;
    mega->log("other planets here, so the old star's light is gone");
}
static void follow_map(void)
{
    BYTE *scene;
    List *planets;
    float now[COUNT(marks)][12];
    int k, i, lead = -1, agree = 0, against = 0, here[COUNT(marks)] = {0}, count = 0;
    unsigned n;
    if ((!props.count || props.galaxy) && !chunks.count && !nova.going && !rock.going && !dusk.going && !remains.count) { memset(marks, 0, sizeof marks); return; }
    scene = planet_scene();
    planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    if (!planets) { dusk.empty = 1; return; }
    for (k = 0; k < COUNT(marks); k++) {
        for (n = 0; marks[k].planet && n < planets->count && planets->items[n] != marks[k].planet; n++) {}
        if (marks[k].planet && n < planets->count && read_mark(marks[k].planet, now[k])) { here[k] = 1; count++; if (lead < 0) lead = k; }
        else marks[k].planet = NULL;
    }
    watch_dusk(planets, here, count);
    if (lead >= 0 && apart(marks[lead].m + 9, now[lead] + 9) > 0.5f) {
        const float *a = marks[lead].m, *b = now[lead];
        for (k = lead + 1; k < COUNT(marks); k++) if (here[k]) {
            float guess[3];
            memcpy(guess, marks[k].m + 9, sizeof guess);
            map_place(a, b, guess);
            if (apart(guess, now[k] + 9) < 1 + 0.001f * apart(a + 9, marks[k].m + 9)) agree++; else against++;
        }
        if (apart(a + 9, b + 9) > 3000) {
            BYTE *player = GLOBAL(BYTE *, PLAYER);
            float *eye = (float *)(scene + 0x2e0);
            mega->log("a big jump: scene %p, seen from %.1f %.1f %.1f, you are at %.1f %.1f %.1f", (void *)scene, eye[0], eye[1], eye[2], *(float *)(player + 0x194), *(float *)(player + 0x198), *(float *)(player + 0x19c));
            for (k = 0; k < COUNT(marks); k++) if (here[k]) mega->log("  %s kind %d: %.1f %.1f %.1f, was %.1f %.1f %.1f", planet_name(marks[k].planet), *(int *)(marks[k].planet + PLANET_KIND),
                now[k][9], now[k][10], now[k][11], marks[k].m[9], marks[k].m[10], marks[k].m[11]);
        }
        if (agree >= against) {
            static DWORD said;              /* it can move many times a second */
            if (GetTickCount() - said > 5000) { said = GetTickCount(); mega->log("the map moved by %.1f %.1f %.1f, %d of %d planets agree", b[9] - a[9], b[10] - a[10], b[11] - a[11], agree + 1, count); }
            if (!props.galaxy) { map_place(a, b, props.middle); map_matrix(a, b, props.matrix); }
            map_matrix(a, b, chunks.matrix);
            map_place(a, b, nova.middle); map_place(a, b, nova.seen_from); map_place(a, b, rock.middle); map_place(a, b, rock.seen_from);
            map_place(a, b, dusk.at);
            map_place(a, b, remains.middle);
            map_matrix(a, b, remains.matrix);
            for (i = 0; i < remains.count; i++) for (k = 0; k < 3; k++) map_turn(a, b, remains.prop[i].base + k * 3);
            for (i = 0; !props.galaxy && i < props.count; i++) {
                for (k = 0; k < 3; k++) map_turn(a, b, props.prop[i].base + k * 3);
                map_turn(a, b, props.prop[i].way);
            }
        } else {
            mega->log("a planet moved by itself");
            if (dusk.going && apart(a + 9, b + 9) > 3000) { dusk.going = 0; mega->log("another star system, so the old star's light is gone"); }
        }
    }
    for (k = 0; k < COUNT(marks); k++) if (here[k]) memcpy(marks[k].m, now[k], sizeof now[k]);
    for (n = 0; count < COUNT(marks) && n < planets->count; n++) {       /* watch another one */
        for (k = 0; k < COUNT(marks) && marks[k].planet != planets->items[n]; k++) {}
        if (k < COUNT(marks) || !read_mark(planets->items[n], now[0])) continue;
        for (k = 0; marks[k].planet; k++) {}
        marks[k].planet = planets->items[n];
        memcpy(marks[k].m, now[0], sizeof now[0]);
        count++;
    }
}

/* Blow up a planet from space, the way the game does when its build-up on the ground is over:
 * step into the scene that holds the planets, break it on the side facing the player, step back. */
#define IN_SPACE         0x620
static int break_from_space(BYTE *planet)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = planet_scene();
    List *planets = scene ? objects(scene, 0xa88d24) : NULL;
    float from[3];
    unsigned i;
    for (i = 0; planets && i < planets->count && planets->items[i] != planet; i++) {}
    if (planets && i < planets->count && (*(int *)(planet + PLANET_KIND) == 1 || *(int *)(planet + PLANET_KIND) == 2))
        return start_nova(scene, planet);
    if (*(int *)(planet + PLANET_KIND)) return 0;
    if (!planets || i == planets->count) return 0;
    memcpy(from, scene + 0x2e0, sizeof from);
    step_in(step, scene);
    if (planet == GLOBAL(BYTE *, EARTH)) end_of_earth();
    my_break_rock(planet, NULL, from, 6);
    step_out(step);
    return 1;
}

static int break_and_tell(BYTE *planet)
{
    return break_from_space(planet);
}
static int (*do_break)(BYTE *) = break_and_tell;       /* tests replace this */

/* Before a planet blows up, the player is pushed back from where he fired, straight back along the shot, until all of the planet
 * is in view. Then it breaks. Near a planet the player is in a scene of his own, in other units and turned another way, and it
 * changes on the way up. So the way is kept as the planet sees it, and each frame's bit of it is worked out for the scene he's in. */
#define PUSH_TIME        3000           /* thousandths of a second */
#define PUSH_TO          3.0            /* the height where it ends, in planet sizes */
#define PUSH_LEAST       0.5            /* he's always pushed this far, also in planet sizes */
#define PLAYER_SCENE     0x610
#define SUB_INNER        0x190          /* CSubScene: the scene inside this one, the one around it, and how to get from here to the inner one */
#define SUB_OUTER        0x194          /* and back. Rows of four doubles */
#define SUB_TO_INNER     0x1a0
#define SUB_FROM_INNER   0x220
static struct { char planet[64]; DWORD start; int steps, lost; double size, far_, done; float way[3]; BYTE *scene; } push;      /* size and far_ in the planets' scene, where 1 is a thousand km */
static struct { BYTE *planet; float way[3]; } shot_back;        /* the way back from the last planet breaker, as the planet sees it */

/* How far along a smooth push is, 0 to 1 for both. It's how the game moves the player when the Earth breaks: getting up to speed
 * softly, then slowing down for a long time. */
static double glide(double along)
{
    const double k = 6.5, end = 1 - (1 + k) * exp(-k);
    if (along <= 0) return 0;
    if (along >= 1) return 1;
    return (1 - (1 + k * along) * exp(-k * along)) / end;
}

static BYTE *subscene_of(BYTE *scene)
{
    List *list = scene ? objects(scene, TYPE_SUBSCENE) : NULL;
    return list && list->count ? list->items[0] : NULL;
}

/* A direction, with its length, through one of those. */
static void go_through(const double *m, double *v)
{
    double out[3];
    int k;
    for (k = 0; k < 3; k++) out[k] = v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k];
    memcpy(v, out, sizeof out);
}

static int way_out(BYTE *scene, BYTE *outer, double *v)
{
    BYTE *sub;
    int depth;
    for (depth = 0; scene != outer; depth++) {
        if (depth > 16 || !(sub = subscene_of(scene)) || !(scene = *(BYTE **)(sub + SUB_OUTER)) || !(sub = subscene_of(scene))) return 0;
        go_through((double *)(sub + SUB_FROM_INNER), v);
    }
    return 1;
}

static int way_in(BYTE *scene, BYTE *inner, double *v)
{
    BYTE *sub;
    int depth;
    for (depth = 0; scene != inner; depth++) {
        if (depth > 16 || !(sub = subscene_of(scene)) || !*(BYTE **)(sub + SUB_INNER)) return 0;
        go_through((double *)(sub + SUB_TO_INNER), v);
        scene = *(BYTE **)(sub + SUB_INNER);
    }
    return 1;
}

/* When a planet breaker leaves. The way is the player's scene's. */
static void remember_shot(BYTE *player, BYTE *planet, const float *way)
{
    double v[3] = {-way[0], -way[1], -way[2]}, length;
    float back[3], m[12];
    int i;
    shot_back.planet = NULL;
    if (!way_out(*(BYTE **)(player + PLAYER_SCENE), planet_scene(), v)) return;
    length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);         /* tiny, when his scene is in metres */
    if (!(length > 0)) return;
    for (i = 0; i < 3; i++) back[i] = (float)(v[i] / length);
    if (!make_unit(back) || !read_mark(planet, m)) return;
    for (i = 0; i < 3; i++) shot_back.way[i] = dot(back, m + i * 3);
    shot_back.planet = planet;
}

/* Sets push.way and push.far_. Returns 0 when it can't be worked out. */
static int aim_push(BYTE *planet)
{
    BYTE *scene = planet_scene();
    float m[12], from[3], up[3], back[3] = {0}, along;
    double b, c, end = (1 + PUSH_TO) * push.size;
    int i, k;
    if (!scene || !(push.size > 0) || !read_mark(planet, m)) return 0;
    for (i = 0; i < 3; i++) up[i] = from[i] = ((float *)(scene + 0x2e0))[i] - m[9 + i];
    if (!make_unit(up)) return 0;
    if (shot_back.planet == planet) for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) back[k] += shot_back.way[i] * m[i * 3 + k];
    else memcpy(back, up, sizeof back);
    along = dot(back, up);
    if (along < 0.2f) for (i = 0; i < 3; i++) back[i] += (0.2f - along) * up[i];        /* never into the ground */
    if (!make_unit(back)) return 0;
    b = dot(from, back);
    c = dot(from, from) - end * end;
    push.far_ = c < 0 ? -b + sqrt(b * b - c) : 0;
    if (push.far_ < PUSH_LEAST * push.size) push.far_ = PUSH_LEAST * push.size;
    for (i = 0; i < 3; i++) push.way[i] = dot(back, m + i * 3);
    mega->log("pushing the player back from %s: %.2f sizes from its middle, %.2f to go, %.2f of it upwards", push.planet, sqrt(dot(from, from)) / push.size, push.far_ / push.size, dot(back, up));
    return 1;
}

/* That much further back. The game keeps four copies of where the player is. */
static int push_move(BYTE *player, BYTE *planet, double much)
{
    static const int copies[] = {0x194, 0x36c, 0xcb4, 0xd10};
    BYTE *scene = *(BYTE **)(player + PLAYER_SCENE);
    double v[3] = {0};
    float m[12];
    int i, k;
    if (!read_mark(planet, m)) return 0;
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) v[k] += push.way[i] * m[i * 3 + k] * much;
    if (!way_in(planet_scene(), scene, v)) return 0;
    if (scene != push.scene) {
        push.scene = scene;
        mega->log("push step %d, in scene %p, moving %.4f %.4f %.4f", push.steps, (void *)scene, v[0], v[1], v[2]);
    }
    for (i = 0; i < COUNT(copies); i++) for (k = 0; k < 3; k++) ((float *)(player + copies[i]))[k] += (float)v[k];
    return 1;
}

static void (*do_build)(BYTE *, BYTE *) = build_ahead;   /* tests replace this */
static void run_push(BYTE *player)
{
    double along, now;
    BYTE *scene;
    List *planets;
    unsigned i;
    if (!push.planet[0]) return;
    along = (GetTickCount() - push.start) / (double)PUSH_TIME;
    now = glide(along);
    scene = planet_scene();
    planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    for (i = 0; planets && i < planets->count && strcmp(planet_name(planets->items[i]), push.planet); i++) {}
    if (planets && i < planets->count) {
        push.steps++;
        if (push_move(player, planets->items[i], (now - push.done) * push.far_)) push.done = now;
        else push.lost++;
    }
    if (along < 1) {
        if (planets && i < planets->count && !(planets->items[i][0x1c] & 8)) do_build(scene, planets->items[i]);
        return;
    }
    mega->log("pushed back from %s in %d steps (%d lost), %lu ms", push.planet, push.steps, push.lost, GetTickCount() - push.start);
    push.planet[0] = 0;
    breaking_until = GetTickCount() + 10000;
    if (planets && i < planets->count && do_break(planets->items[i])) mega->log("it broke");
    else { breaking_until = 0; mega->log("it couldn't be broken after the push"); }
}

/* ---- cutting planets and stars in half with heat vision. While the ray is on, the mod looks where it meets a planet. A line right
 * across it, as the player sees it, cuts it there: along the plane through that line and the player's eyes. */
#define BEAM_ON     0x8ec               /* how long the ray has been on */
#define BEAM_WAY    0xab4
#define BEAM_END    0x8fc               /* where it's drawn to */
#define CUT_NEAR         1.15f          /* from its middle, in planet sizes. Any closer, and he sees too little of it */
#define CUT_FAR          30.0f          /* it's just a dot from there */
#define CUT_ACROSS       1.1f           /* how long the line has to be. 2 is from edge to edge */
#define CUT_ENOUGH       0.7f           /* and when he stops or leaves the planet */
static struct { BYTE *planet; float first[3], last[3], spark[3], most; int points; DWORD seen; } line;      /* the places are in the planet's own directions and sizes */
static float cut_flash;
static int (*do_split)(BYTE *, BYTE *, const float *, float, const float *, const float *) = dress_split;    /* tests replace this */

/* Where a ray meets a ball around the middle, or -1. */
static float meets(const float *from, const float *way, float size)
{
    float along = -dot(from, way), miss = dot(from, from) - along * along;
    return along <= 0 || miss > size * size ? -1 : along - sqrtf(size * size - miss);
}
static void out_of_planet(const float *m, float size, const float *v, float *out)
{
    int i, k;
    for (k = 0; k < 3; k++) for (out[k] = m[9 + k], i = 0; i < 3; i++) out[k] += v[i] * m[i * 3 + k] * size;
}

static void cut_in_half(BYTE *scene, BYTE *planet, unsigned place)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    float m[12], a[3], b[3], cut[3], eye[3], ring[13], size = *(float *)(planet + SIZE), color[3], off = 0;
    int i, ringed, kind = *(int *)(planet + PLANET_KIND), home = planet == GLOBAL(BYTE *, EARTH), done;
    char name[64];
    if (!read_mark(planet, m)) return;
    memcpy(eye, scene + 0x2e0, sizeof eye);
    out_of_planet(m, size, line.first, a);
    out_of_planet(m, size, line.last, b);
    for (i = 0; i < 3; i++) { a[i] -= eye[i]; b[i] -= eye[i]; }
    for (i = 0; i < 3; i++) cut[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
    if (!make_unit(cut)) return;
    for (i = 0; i < 3; i++) off += cut[i] * (eye[i] - m[9 + i]) / size;
    off = off < -0.8f ? -0.8f : off > 0.8f ? 0.8f : off;
    snprintf(name, sizeof name, "%s", planet_name(planet));
    memcpy(color, planet + AIR_COLOR, sizeof color);
    mega->log("heat vision cuts %s in half: kind %d, size %.2f, from %.2f sizes away, line %.2f long, %d points", name, kind, size, apart(eye, m + 9) / size, line.most, line.points);
    put_aside();
    stop_breaking();
    ringed = find_ring(scene, name, m + 9, size, ring);
    step_in(step, scene);
    done = do_split(scene, planet, cut, off, eye, ringed ? ring : NULL);
    step_out(step);
    if (!done) { clear_props(); say("This one can't be cut"); return; }
    if (kind == 2) keep_light(m + 9, color);
    if (ringed) remove_rings(scene, name, m + 9, size);
    remove_object(scene, TYPE_PLANET, place);
    cut_flash = 0.35f;
    if (home) {
        end_of_earth();
        say("You cut the Earth in half. The game restarts in 21 s");
    } else say(kind == 2 ? "You cut the star in half" : "You cut the planet in half");
}

#define SET_SPEED        0x5cb160       /* thiscall(player, speed) */
#define PLAYER_SPEED     0xae4
static void set_speed(void *player, const float *speed) { ((void (__thiscall *)(void *, const float *))AT(SET_SPEED))(player, speed); }
static void (*do_set_speed)(void *, const float *) = set_speed;     /* the tests change it */

/* Heat vision pushes back a little. But the farther the closest planet, the faster everything he does, and the one that was
 * just cut doesn't count any more. So it would throw him far away. He stays where he is at first, and after that only what
 * goes straight against the ray is taken out, so he can fly on. */
#define HOLD_AFTER_CUT   3.0f
static void no_recoil(BYTE *player, const float *before)
{
    float *at = (float *)(player + 0x194), way[3], to[3], back;
    int i;
    if (!props.split || !player[IN_SPACE] || !(*(float *)(player + BEAM_ON) > 0)) return;
    if (props.time < HOLD_AFTER_CUT) { static const float still[3]; memcpy(to, before, sizeof to); move_player(player, to); do_set_speed(player, still); return; }
    memcpy(way, player + BEAM_WAY, sizeof way);
    for (i = 0; i < 3; i++) to[i] = at[i] - before[i];
    if (!make_unit(way) || !((back = dot(to, way)) < 0)) return;
    for (i = 0; i < 3; i++) to[i] = at[i] - way[i] * back;
    move_player(player, to);
    memcpy(to, player + PLAYER_SPEED, sizeof to);
    if ((back = dot(to, way)) < 0) { for (i = 0; i < 3; i++) to[i] -= way[i] * back; do_set_speed(player, to); }
}

static void watch_cut(BYTE *player, float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    static DWORD told;
    BYTE *scene, *hit = NULL;
    List *planets;
    float way[3], from[3], m[12], here[3], best = 1e9f, at[3], size = 0;
    double v[3], length;
    unsigned n, place = 0;
    int i, on = *(float *)(player + BEAM_ON) > 0, there = 0;
    DWORD now = GetTickCount();
    if (cut_flash > 0) { cut_flash -= seconds; mega->flash(cut_flash > 0 ? cut_flash * 2 : 0); }
    if (!cut_planets || (!on && !line.planet) || nova.going || rock.going || ruin.going || push.planet[0] || doomed()) { line.planet = NULL; return; }
    scene = planet_scene();
    planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    if (!planets) { line.planet = NULL; return; }
    if (on && player[IN_SPACE]) {
        for (i = 0; i < 3; i++) v[i] = ((float *)(player + BEAM_WAY))[i];
        if (!way_out(*(BYTE **)(player + PLAYER_SCENE), scene, v)) on = 0;
        length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);         /* tiny, when his scene is in metres */
        if (!(length > 0)) on = 0;
        for (i = 0; on && i < 3; i++) way[i] = (float)(v[i] / length);
        for (n = 0; on && n < planets->count; n++) {
            float mark[12], eye[3], far_, big = *(float *)(planets->items[n] + SIZE);
            if (!(big > 0) || !read_mark(planets->items[n], mark)) continue;
            for (i = 0; i < 3; i++) eye[i] = ((float *)(scene + 0x2e0))[i] - mark[9 + i];
            far_ = meets(eye, way, big);
            if (far_ < 0 || far_ >= best) continue;
            best = far_; hit = planets->items[n]; place = n; size = big;
            memcpy(m, mark, sizeof m); memcpy(from, eye, sizeof from);
        }
    }
    if (hit) {
        float away = sqrtf(dot(from, from)) / size;
        const char *no = *(int *)(hit + PLANET_KIND) > 2 ? "This one can't be cut" : away < CUT_NEAR ? "Fly a bit further away to cut it in half" : NULL;
        if (no && now - told > 8000) { told = now; say("%s", no); mega->log("no cut: %s, kind %d, %.2f sizes away", planet_name(hit), *(int *)(hit + PLANET_KIND), away); }
        if (no || away > CUT_FAR) hit = NULL;
        else {
            float a[3], b[3], wide;
            for (i = 0; i < 3; i++) at[i] = from[i] + way[i] * best;
            for (i = 0; i < 3; i++) here[i] = dot(at, m + i * 3) / size;
            if (line.planet != hit) {
                if (line.planet) mega->log("the line on the last one was only %.2f long", line.most);
                memset(&line, 0, sizeof line);
                line.planet = hit;
                memcpy(line.first, here, sizeof here); memcpy(line.last, here, sizeof here);
                line.spark[0] = 9;
                mega->log("heat vision is on %s, %.2f sizes away", planet_name(hit), away);
            }
            line.points++;
            line.seen = now;
            out_of_planet(m, size, line.first, a);
            for (i = 0; i < 3; i++) { a[i] -= m[9 + i] + from[i]; b[i] = at[i] - from[i]; at[i] += m[9 + i]; }
            make_unit(a); make_unit(b);
            wide = dot(a, b);
            wide = acosf(wide > 1 ? 1 : wide) / asinf(1 / away);
            if (wide > line.most) { line.most = wide; memcpy(line.last, here, sizeof here); }
            if (apart(here, line.spark) > 0.07f) {
                memcpy(line.spark, here, sizeof here);
                step_in(step, scene);
                do_play(ERUPTION, at, size * chance(7, 11), 3, 1 | 4);
                step_out(step);
            }
            if (line.most >= CUT_ACROSS) { earn_planet(hit, *(int *)(hit + PLANET_KIND)); cut_in_half(scene, hit, place); line.planet = NULL; }
            return;
        }
    }
    if (!line.planet || (on && now - line.seen < 300)) return;         /* a shaky hand is fine */
    for (n = 0; n < planets->count; n++) if (planets->items[n] == line.planet && !(line.planet[0x1c] & 8)) { there = 1; place = n; }
    if (there && line.most >= CUT_ENOUGH) {
        static const float still[3];
        earn_planet(line.planet, *(int *)(line.planet + PLANET_KIND));
        cut_in_half(scene, line.planet, place);
        do_set_speed(player, still);
    }
    else mega->log("the line was %.2f long, too short to cut", line.most);
    line.planet = NULL;
}

/* The trip to a random planet. Those have no name or place to travel to: the game makes a star's planets up when you get close to
 * the star, and forgets them when you leave. So the usual way of travelling only goes to a galaxy. From there the player is moved
 * to one of its stars, and when that has its planets, to one of them. */
#define TYPE_STARS       0xa7382c       /* a galaxy's stars, kept like TYPE_GALAXIES keeps galaxies */
#define LOOKS_AT         0xa6c
#define TRIP_STAR        1
#define TRIP_PLANET      2
#define TRIP_CHECK       3
#define TRIP_TIME        (trip_ringed ? 40000 : 10000)      /* not every star has a planet with rings, so that gets time for more stars */
#define OUT_OF_SYSTEM    1e8f           /* farther than any star's planets */
#define TRIP_AWAY        (trip_ringed ? 6 : 1 + PUSH_TO)    /* far enough back to see the rings too */
static void move_player(BYTE *player, const float *to)
{
    static const int copies[] = {0x194, 0x36c, 0xcb4, 0xd10};
    int i;
    for (i = 0; i < COUNT(copies); i++) memcpy(player + copies[i], to, 12);
}

static int random_star(BYTE *scene, float *at)
{
    List *list = objects(scene, TYPE_STARS);
    int i;
    if (!list || !list->count) return 0;
    for (i = 1; i >= 0; i--) {          /* the near ones first */
        BYTE *model = *(BYTE **)(list->items[0] + 0x238 + i * 4), *part_of = model ? *(BYTE **)(model + 0x294) : NULL;
        const float *points = model ? *(float **)(model + 0x1c) : NULL;
        unsigned count = part_of ? *(unsigned *)(part_of + 0x10) : 0;
        if (count > (model ? *(unsigned *)(model + 0x20) : 0)) count = *(unsigned *)(model + 0x20);
        if (!points || !count) continue;
        memcpy(at, points + (rand() + GetTickCount()) % count * 3, 12);
        mega->log("%u stars %s, going to the one at %.2f %.2f %.2f", count, i ? "close by" : "in this galaxy", at[0], at[1], at[2]);
        return 1;
    }
    return 0;
}

static float marks_spare[12];
static int has_rings(BYTE *scene, BYTE *planet)
{
    float mark[12];
    return read_mark(planet, mark) && ring_place(scene, planet_name(planet), mark + 9, *(float *)(planet + SIZE)) >= 0;
}

/* A planet that the game made up, with rings when that's what the trip is for. */
static BYTE *random_planet(BYTE *scene)
{
    List *planets = objects(scene, TYPE_PLANET);
    BYTE *found = NULL;
    unsigned i;
    int seen = 0;
    for (i = 0; planets && i < planets->count; i++) {
        BYTE *planet = planets->items[i];
        const char *name = planet_name(planet);
        if ((planet[0x1c] & 8) || *(unsigned *)(planet + PLANET_KIND) > 1 || !(*(float *)(planet + SIZE) > 0)) continue;
        if (!MADE_UP(name) || (trip_ringed && !has_rings(scene, planet))) continue;
        if ((rand() + GetTickCount()) % ++seen == 0) found = planet;
    }
    return found;
}

static void run_trip(BYTE *player)
{
    static int stage, tries, rounds;
    static DWORD start, left;
    static BYTE *planet;
    BYTE *scene = *(BYTE **)(player + PLAYER_SCENE);
    float *at = (float *)(player + 0x194), to[3], look[3];
    DWORD now = GetTickCount();
    int i;
    if (!trip_next || push.planet[0]) { stage = rounds = 0; return; }
    if (travelling || go_on.city[0] || *(BYTE **)(player + GOING_TO)) { stage = 0; return; }      /* the planets here are still the ones he leaves */
    if (trip_next != stage) { stage = trip_next; start = now; tries = 0; }
    if (!scene || now - start < 300) return;
    if (now - start > TRIP_TIME) {
        List *stars = objects(scene, TYPE_STARS), *planets = objects(scene, TYPE_PLANET);
        mega->log("the trip stopped at step %d in the %s scene, you are at %.2f %.2f %.2f, %u star clouds, %u planets", stage, scene == first_scene() ? "outermost" : "inner", at[0], at[1], at[2], stars ? stars->count : 0, planets ? planets->count : 0);
        say(trip_ringed ? "Couldn't find a planet with rings this time. Try again" : "Couldn't find a planet this time. Try again");
        trip_next = 0;
        return;
    }
    if (stage == TRIP_STAR) {
        if (random_planet(scene)) { trip_next = TRIP_PLANET; return; }          /* it arrived at a star by itself */
        if (tries && now - start < 1500u * tries) return;                       /* the last one gets some time */
        if (scene == first_scene()) {                                           /* still outside: to the very middle */
            if (now - (tries ? left : start) < (tries ? 600u : 2000u)) return;
            left = now;                                                         /* stepping out of a star's system can also end here */
            mega->log("not in the galaxy yet, going to its middle");
            move_player(player, trip_galaxy);
            if (!tries) tries++;
            return;
        }
        if (!random_star(scene, to)) {                                          /* inside a star's system there are no others: out of it first */
            if (tries && now - left > 500) { left = now; mega->log("nothing at this star, on to the next one"); to[0] = to[1] = OUT_OF_SYSTEM; to[2] = 0; move_player(player, to); }
            return;
        }
        to[0] += 0.1f; to[1] += 0.03f;
        move_player(player, to);
        tries++;
    } else if (stage == TRIP_PLANET) {
        if (!(planet = random_planet(scene))) return;
        if (!read_mark(planet, marks_spare)) return;
        memcpy(look, player + LOOKS_AT, sizeof look);
        if (!make_unit(look)) { look[0] = 1; look[1] = look[2] = 0; }
        for (i = 0; i < 3; i++) to[i] = marks_spare[9 + i] - look[i] * *(float *)(planet + SIZE) * (float)TRIP_AWAY;
        mega->log("going to a planet of radius %.2f at %.1f %.1f %.1f, from %.1f %.1f %.1f", *(float *)(planet + SIZE), marks_spare[9], marks_spare[10], marks_spare[11], at[0], at[1], at[2]);
        move_player(player, to);
        trip_next = TRIP_CHECK;
    } else {
        List *planets = objects(scene, TYPE_PLANET);
        unsigned n;
        for (n = 0; planets && n < planets->count && planets->items[n] != planet; n++) {}
        if (planets && n < planets->count && read_mark(planet, marks_spare)) {
            float far_off = apart(marks_spare + 9, at);
            mega->log("the planet is %.1f away, radius %.2f", far_off, *(float *)(planet + SIZE));
            if (far_off > 50 * *(float *)(planet + SIZE) && ++rounds < 4) { trip_next = TRIP_PLANET; return; }
        } else mega->log("the planet isn't in the player's scene any more");
        say(trip_ringed ? "Here's a planet with rings" : "Here's a new planet");
        trip_next = 0;
    }
}

/* ---- destroying a galaxy. From outside you see it as one of the points in those 2 clouds. Throw a
 * megaton at it: its middle flares up, it bursts, and its stars fly apart along the arms. The game has no way to take a
 * galaxy away, so its point is moved far off and the clouds are made again. They must keep their number of points: with
 * fewer, the game reads past the end and draws a ghost. */
#define GALAXY_RADIUS    1.7f
#define GALAXY_NEAREST   0x20c          /* the galaxy the player is closest to: where, then how it looks (+0xc) and how it's tilted (+0xd) */
#define TILTS            0xa8c200
#define NOT_A_PLACE      0xa0f634
#define ROUND_MODEL      0xa8c1b8       /* the ball that planets are drawn with */
#define GALAXY_REACH     14.0f

static BYTE *galaxies_object(void)
{
    BYTE *scene = first_scene();
    List *list = scene ? objects(scene, TYPE_GALAXIES) : NULL;
    return list && list->count ? list->items[0] : NULL;
}
static unsigned galaxy_points(BYTE *space, int cloud, float **points)
{
    BYTE *model = *(BYTE **)(space + 0x238 + cloud * 4), *part_of = model ? *(BYTE **)(model + 0x294) : NULL;
    unsigned count;
    *points = model ? *(float **)(model + 0x1c) : NULL;
    if (!part_of || !*points) return 0;
    count = *(unsigned *)(part_of + 0x10);
    return count > *(unsigned *)(model + 0x20) ? *(unsigned *)(model + 0x20) : count;
}
static int same_galaxy(const float *a, const float *b) { return fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2]) < 0.02f; }

/* The Milky Way is at 0 0 0, and all places with a name are in it. */
static int home_gone(void)
{
    static const float home[3] = {0};
    BYTE *space = galaxies_object();
    unsigned i, count, all = 0;
    float *p;
    int k;
    for (k = 0; space && k < 2; k++) {
        count = galaxy_points(space, k, &p);
        all += count;
        for (i = 0; i < count; i++) if (same_galaxy(p + i * 3, home)) return 0;
    }
    return all > 0;
}

/* The galaxy you look at, when you're outside it and not too far. */
static int aimed_galaxy(const float *eye, const float *look, float *at)
{
    BYTE *space = galaxies_object();
    float best = 0.6f, *p, d[3], away, straight;
    unsigned i, count;
    int k, found = 0;
    for (k = 0; space && k < 2; k++) {
        count = galaxy_points(space, k, &p);
        for (i = 0; i < count; i++) {
            d[0] = p[i * 3] - eye[0]; d[1] = p[i * 3 + 1] - eye[1]; d[2] = p[i * 3 + 2] - eye[2];
            if (fabsf(d[0]) > GALAXY_REACH || fabsf(d[1]) > GALAXY_REACH || fabsf(d[2]) > GALAXY_REACH) continue;
            away = sqrtf(dot(d, d));
            if (away > GALAXY_REACH || away < GALAXY_RADIUS * 1.2f) continue;
            straight = dot(d, look) / away;
            if (straight <= best || away * sqrtf(1 - (straight > 1 ? 1 : straight * straight)) > GALAXY_RADIUS * 1.5f) continue;     /* you have to look at it, not past it */
            best = straight;
            memcpy(at, p + i * 3, 12);
            found = 1;
        }
    }
    return found;
}

static void rebuild_points(BYTE **model, void *list) { ((void (__cdecl *)(BYTE **, void *, float))AT(0x613420))(model, list, GLOBAL(float, 0xa104a8)); }
static void (*do_rebuild)(BYTE **, void *) = rebuild_points;    /* tests replace this */
static int remove_galaxy(const float *at)
{
    BYTE *space = galaxies_object();
    struct { float *p; unsigned count, room; } list;
    float *from;
    unsigned i;
    int k, moved = 0;
    for (k = 0; space && k < 2; k++) {
        int here = 0;
        list.count = list.room = galaxy_points(space, k, &from);
        for (i = 0; i < list.count; i++) if (same_galaxy(from + i * 3, at)) here++;
        if (!here || !(list.p = malloc(list.count * 12))) continue;
        memcpy(list.p, from, list.count * 12);
        for (i = 0; i < list.count; i++) if (same_galaxy(from + i * 3, at)) list.p[i * 3 + 1] += 100000;
        do_rebuild((BYTE **)(space + 0x238 + k * 4), &list);
        free(list.p);
        moved += here;
    }
    if (moved) {                /* the game looks again which galaxies are near, but it keeps the last one when there are none */
        if (same_galaxy((float *)(space + GALAXY_NEAREST), at)) ((float *)(space + GALAXY_NEAREST))[1] += 100000;
        memcpy(space + 0x220, AT(NOT_A_PLACE), 12);
        memcpy(space + 0x22c, AT(NOT_A_PLACE), 12);
    }
    return moved;
}

/* The galaxy's own stars: where they are, with the outer edge at 1, and which of 3 colours is closest to theirs. */
#define GALAXY_MODELS    0xa8c1f0       /* 9 of them */
#define MOST_STARS       6000
typedef struct { float at[3]; int colour; } Star;
static int read_stars(BYTE *model, Star *star, float tint[3][3])
{
    const float *at = model ? *(const float **)(model + 0x1c) : NULL;
    const DWORD *colour = model ? *(const DWORD **)(model + 0x40) : NULL;
    unsigned count = at ? *(unsigned *)(model + 0x20) : 0, step, i;
    float far_out = 0, middle[3] = {0};
    int n = 0, k, c, round, best;
    if (!count || !colour || *(unsigned *)(model + 0x44) < count) return 0;
    step = (count + MOST_STARS - 1) / MOST_STARS;
    for (i = 0; i < count; i++) for (k = 0; k < 3; k++) middle[k] += at[i * 3 + k] / count;
    for (i = 0; i < count; i += step) far_out += sqrtf((at[i * 3] - middle[0]) * (at[i * 3] - middle[0]) + (at[i * 3 + 2] - middle[2]) * (at[i * 3 + 2] - middle[2])) * step / count;
    if (!(far_out > 0)) return 0;
    for (k = 0; k < 3; k++) for (c = 0; c < 3; c++) tint[k][c] = (colour[(count - 1) * k / 2] >> c * 8 & 255) / 255.0f;
    for (round = 0; round < 8; round++) {
        float sum[3][3] = {{0}};
        int in[3] = {0};
        for (i = n = 0; i < count; i += step, n++) {
            float rgb[3], off, least = 1e9f;
            for (c = 0; c < 3; c++) rgb[c] = (colour[i] >> c * 8 & 255) / 255.0f;
            for (k = best = 0; k < 3; k++) {
                off = (rgb[0] - tint[k][0]) * (rgb[0] - tint[k][0]) + (rgb[1] - tint[k][1]) * (rgb[1] - tint[k][1]) + (rgb[2] - tint[k][2]) * (rgb[2] - tint[k][2]);
                if (off < least) { least = off; best = k; }
            }
            star[n].colour = best;
            for (c = 0; c < 3; c++) { sum[best][c] += rgb[c]; star[n].at[c] = (at[i * 3 + c] - middle[c]) / (far_out * 2); }
            in[best]++;
        }
        for (k = 0; k < 3; k++) for (c = 0; in[k] && c < 3; c++) tint[k][c] = sum[k][c] / in[k];
    }
    return n;
}
/* When the galaxy's own can't be read: a spiral that lies flat around y. */
static int make_stars(Star *star, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        float out = 0.05f + 0.95f * sqrtf(chance(0, 1)), turn = 3.1415927f * (i % 2) + out * 3.2f + chance(-0.5f, 0.5f) * (1.1f - 0.5f * out);
        star[i].at[0] = cosf(turn) * out; star[i].at[1] = chance(-0.07f, 0.07f) * (1.3f - out); star[i].at[2] = sinf(turn) * out;
        star[i].colour = rand() % 3;
    }
    return count;
}
/* Pictures of stars or gas, all facing the way the player sees them from. Every so many stars of one colour, or of any (-1). */
static int put_stars(Heap *heap, const Star *star, int count, int colour, int first, int every, float size, const float *box, const float *towards)
{
    float right[3] = {-towards[2], 0, towards[0]}, up[3], r[3], u[3], light[4];
    int i, k, seen = 0;
    if (!make_unit(right)) { right[0] = 1; right[1] = right[2] = 0; }
    for (k = 0; k < 3; k++) up[k] = towards[(k + 1) % 3] * right[(k + 2) % 3] - towards[(k + 2) % 3] * right[(k + 1) % 3];
    for (i = 0; i < count; i++) {
        float s = size * chance(0.5f, 1.4f);
        if ((colour >= 0 && star[i].colour != colour) || seen++ % every != first) continue;
        if (rand() % 40 == 0) s *= 2;
        for (k = 0; k < 3; k++) { r[k] = right[k] * s; u[k] = up[k] * s; }
        light[0] = light[1] = light[2] = light[3] = chance(0.35f, 1);
        if (!put_picture(heap, star[i].at, r, u, box, light)) return 0;
    }
    return heap->count > 0;
}

static BYTE *model_with_pictures(void)
{
    BYTE *model = GLOBAL(BYTE *, ROUND_MODEL), *scene;
    List *planets;
    if (model && *(unsigned *)(model + 0x20) && *(unsigned *)(model + 0x50)) return model;
    scene = planet_scene();
    planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    model = planets && planets->count ? *(BYTE **)(planets->items[0] + 0x110) : NULL;
    return model && *(unsigned *)(model + 0x20) && *(unsigned *)(model + 0x50) ? model : NULL;
}
/* As bright as the colour gets. */
static void even_out(float *colour)
{
    float most = 0.05f;
    int k;
    for (k = 0; k < 3; k++) if (colour[k] > most) most = colour[k];
    for (k = 0; k < 3; k++) colour[k] /= most;
}
/* Called inside the outermost scene. */
static void dress_galaxy(BYTE *scene, const float *at)
{
    static const float flat[3] = {0}, big_right[3] = {1, 0, 0}, big_up[3] = {0, 1, 0}, full[4] = {1, 1, 1, 1}, *eye,
        colours[3][3][3] = {{{0.45f, 0.65f, 1}, {1, 0.55f, 0.25f}, {0.75f, 0.3f, 1}}, {{0.35f, 0.9f, 1}, {1, 0.4f, 0.6f}, {0.3f, 0.5f, 1}}, {{0.7f, 0.6f, 1}, {1, 0.7f, 0.35f}, {1, 0.3f, 0.35f}}};
    static Star star[MOST_STARS];
    BYTE *space = galaxies_object(), *like = model_with_pictures(), **own = GLOBAL(BYTE **, GALAXY_MODELS);
    float seen[3], towards[3], all[3] = {0};
    int stars = 0;
    float axes[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    DWORD start = GetTickCount();
    Layer l[1];
    Prop *p;
    int i, k;
    memset(&props, 0, sizeof props);
    props.galaxy = 1;
    memcpy(props.middle, at, sizeof props.middle);
    props.radius = GALAXY_RADIUS;
    props.now = 1;
    props.dice = rand();
    props.scene = scene;
    light_above = 0.002f;
    if (!like || !make_prop_looks()) { mega->log("no effects for a galaxy: model %p", (void *)like); return; }
    if (space && same_galaxy((float *)(space + GALAXY_NEAREST), at)) {
        float tilt[16];
        memcpy(tilt, AT(TILTS) + space[GALAXY_NEAREST + 0xd] * 64, sizeof tilt);
        for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) axes[i * 3 + k] = tilt[i * 4 + k];
        for (i = 0; i < 3; i++) if (!make_unit(axes + i * 3)) { memset(axes, 0, sizeof axes); axes[0] = axes[4] = axes[8] = 1; }
        mega->log("the galaxy looks like %d, tilt %d, its top is %.2f %.2f %.2f", space[GALAXY_NEAREST + 0xc], space[GALAXY_NEAREST + 0xd], axes[3], axes[4], axes[5]);
        if (own && space[GALAXY_NEAREST + 0xc] < 9) stars = read_stars(own[space[GALAXY_NEAREST + 0xc]], star, props.tint);
    }
    if (!stars) { stars = make_stars(star, 3000); memcpy(props.tint, colours[rand() % 3], sizeof colours[0]); }
    mega->log("%d stars, colours %.2f %.2f %.2f, %.2f %.2f %.2f, %.2f %.2f %.2f", stars, props.tint[0][0], props.tint[0][1], props.tint[0][2], props.tint[1][0], props.tint[1][1], props.tint[1][2], props.tint[2][0], props.tint[2][1], props.tint[2][2]);
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) all[k] += props.tint[i][k];
    even_out(all);
    for (i = 0; i < 3; i++) {           /* the game draws them over each other, so on their own they're much too colourful */
        even_out(props.tint[i]);
        for (k = 0; k < 3; k++) props.tint[i][k] = 0.45f * props.tint[i][k] + 0.3f * all[k] + 0.25f;
    }
    eye = (const float *)(scene + 0x2e0);
    for (i = 0; i < 3; i++) seen[i] = eye[i] - at[i];
    for (i = 0; i < 3; i++) towards[i] = dot(seen, axes + i * 3);
    if (!make_unit(towards)) towards[1] = 1;
    memset(l, 0, sizeof l);
    l[0].look = L_GLOW; l[0].heat = as_it_is;
    if (put_picture(&l[0].heap, flat, big_right, big_up, glow_box, full)) add_prop(FLARE, l, 1, like, 0, GALAXY_BLAST + 14);
    for (i = 0; i < 11; i++) {          /* the stars in their 3 colours, and some gas, in parts that go at their own speeds */
        static const int looks[3] = {L_WHITE, L_BOLT, L_BEAM};
        int gas = i >= 9;
        memset(l, 0, sizeof l);
        l[0].look = gas ? L_GREEN : looks[i % 3]; l[0].heat = as_it_is;
        if (!put_stars(&l[0].heap, star, stars, gas ? -1 : i % 3, gas ? i - 9 : i / 3, gas ? 60 : 3, gas ? 0.2f : 0.0075f, gas ? puff_box : glow_box, towards)) { free(l[0].heap.corner); continue; }
        if (!(p = add_prop(SWARM, l, 1, like, GALAXY_BLAST, GALAXY_BLAST + 45))) continue;
        p->size = 1; p->speed = gas ? 0.4f + 0.4f * (i - 9) : 0.18f + 0.26f * (i / 3) + 0.08f * (i % 3); p->spin = 0.035f - 0.008f * (i / 3); p->lean = chance(-0.12f, 0.12f);
        memcpy(p->base, axes, sizeof axes);
    }
    for (i = 0; i < 2; i++) {           /* the shock wave, and one more across it */
        memset(l, 0, sizeof l);
        l[0].look = L_DISC; l[0].heat = as_it_is;
        if (!make_disc(&l[0].heap, i ? 0.9f : 0.72f, 1, 9)) continue;
        if (!(p = add_prop(SHOCK, l, 1, like, GALAXY_BLAST, GALAXY_BLAST + 16))) continue;
        p->size = 0.15f; p->speed = i ? 0.9f : 1.7f; p->spin = 0.05f; p->lean = i ? 1.1f : 0;
        memcpy(p->base, axes, sizeof axes);
    }
    memset(l, 0, sizeof l);
    l[0].look = L_GLOW; l[0].heat = as_it_is;
    if (make_beams(&l[0].heap) && (p = add_prop(JET, l, 1, like, GALAXY_BLAST, GALAXY_BLAST + 14))) { p->size = 1.8f; p->spin = 0.8f; memcpy(p->base, axes, sizeof axes); }
    colour_props(0);
    mega->log("%d parts made in %lu ms, for the galaxy", props.count, GetTickCount() - start);
}
static void (*do_dress_galaxy)(BYTE *, const float *) = dress_galaxy;

static void start_ruin(const float *at)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = first_scene();
    stop_breaking();
    memset(&ruin, 0, sizeof ruin);
    memcpy(ruin.at, at, sizeof ruin.at);
    ruin.going = 1;
    mega->log("destroying the galaxy at %.2f %.2f %.2f", at[0], at[1], at[2]);
    step_in(step, scene);
    do_dress_galaxy(scene, at);
    step_out(step);
}

static void run_ruin(BYTE *player, float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = first_scene();
    float white;
    if (!ruin.going || seconds <= 0) return;
    ruin.time += seconds;
    if (!ruin.gone && *(BYTE **)(player + PLAYER_SCENE) != scene) {
        mega->log("you went into a galaxy, so it stays");
        say("You have to stay outside the galaxy");
        ruin.going = 0;
        mega->flash(0);
        clear_props();
        return;
    }
    if (ruin.time >= ruin.next && ruin.time < GALAXY_BLAST + 5) {       /* only the sound of the game's effect */
        ruin.next = ruin.time < GALAXY_BLAST ? ruin.time + 1.2f - 0.15f * ruin.time : ruin.time + 1.5f;
        if (ruin.next > GALAXY_BLAST && ruin.time < GALAXY_BLAST) ruin.next = GALAXY_BLAST;
        step_in(step, scene);
        do_play(ERUPTION, ruin.at, GALAXY_RADIUS * 28, 3, 2 | 4);
        step_out(step);
    }
    if (!ruin.gone && ruin.time >= GALAXY_BLAST) {
        int n;
        ruin.gone = 1;
        step_in(step, scene);
        n = remove_galaxy(ruin.at);
        step_out(step);
        mega->log("the galaxy is gone, %d points moved", n);
        if (n) earn(HIT_GALAXY);
        say(home_gone() ? "The Milky Way is gone, and everything in it" : "The galaxy is gone");
    }
    white = ruin.time < GALAXY_BLAST - 0.5f ? 0 : ruin.time < GALAXY_BLAST ? (ruin.time - GALAXY_BLAST + 0.5f) * 2 : 1 - (ruin.time - GALAXY_BLAST) / 2;
    mega->flash(white < 0 ? 0 : white);
    if (ruin.time > GALAXY_BLAST + 5) ruin.going = 0;
}

/* With VR controllers a megaton charges while he holds a trigger with both hands together, and the game counts that somewhere else. */
#define HAND_PLAY        0x1882         /* a byte in the game */
static int hand_play(void) { BYTE *game = GLOBAL(BYTE *, GAME); return game && game[HAND_PLAY]; }
static int (*is_hand_play)(void) = hand_play;       /* the tests change it */
#define HANDS_TIME       0xf80          /* in the player: seconds */
#define HANDS_FULL       0xf84          /* in the player: when that was last a full charge, on the clock below */
#define PLAY_TIME        0x260          /* in the game: seconds */
#define HANDS_LATE       0.25f          /* the push may come this much later, then the game makes it a simple blast */
static float *charge_of(BYTE *player) { return (float *)(player + (is_hand_play() ? HANDS_TIME : HOLD)); }

static int middle_held(void)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId() && (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
}
static int (*is_letting_go)(void) = middle_held;
static int typing;
/* The galaxy is destroyed with the game's own megaton, so it charges, looks, sounds and reloads like any other, with the
 * same settings. The player's code only takes the mouse buttons away outside a galaxy (BUTTONS_OFF). There the mod
 * gives it the left one back. The shot itself is taken away again: it's made for a planet, not for this. */
#define BUTTONS_OFF      0x5bfc5e       /* mov byte [ebx+0x6b8], 0, the first of the buttons */
#define BUTTONS_ON       0x5bfc9c       /* after all of them */
#define HELD             0x6b4          /* CPlayer: fire is held, was let go just now, then the same for the right button */
#define LET_GO           0x6b5
#define STUNNED_UNTIL    0xc4c
#define FRAME_HELD       0x137          /* on that code's stack: HELD from the frame before */
#define FRAME_READY      0xcd           /* the megaton can be used */
#define GALAXY_FLIGHT    1.0f           /* seconds: that's how long the game draws the ball */
static struct { int going; float left, at[3]; } galaxy_shot;

static int outside_galaxies(BYTE *player)
{
    return player && player == GLOBAL(BYTE *, PLAYER) && in_free_mode() && first_scene() && *(BYTE **)(player + PLAYER_SCENE) == first_scene();
}
/* The game also takes the buttons away in open space, away from any planet. The mod leaves them all on there. */
#define GROUND_ONLY      0xcf4          /* CPlayer: two more reasons to take them away */
#define CAN_FIRE         0x721
static struct { int going; float left; BYTE *planet; } space_shot;       /* a megaton on its way to a planet, from open space */
static int in_open_space(BYTE *player)
{
    return player && player == GLOBAL(BYTE *, PLAYER) && player[IN_SPACE] && in_free_mode() && !outside_galaxies(player);
}
static int space_buttons(BYTE *player)
{
    if (player[GROUND_ONLY] || !player[CAN_FIRE] || typing || trip_next || push.planet[0] || ruin.going || space_shot.going) return 0;
    return *(float *)(player + STUNNED_UNTIL) > *(float *)(GLOBAL(BYTE *, GAME) + GAME_TIME) ? 0 : 2;
}
/* Returns 1 when the player's code can go on with the left button only, and 2 with all of them. */
__attribute__((cdecl, force_align_arg_pointer)) int galaxy_buttons(BYTE *player, BYTE *frame)
{
    int held = player[HELD], before = frame[FRAME_HELD];
    if (in_open_space(player)) return space_buttons(player);
    if (!outside_galaxies(player) || typing || trip_next || push.planet[0] || ruin.going || galaxy_shot.going) return 0;
    if (*(float *)(player + STUNNED_UNTIL) > *(float *)(GLOBAL(BYTE *, GAME) + GAME_TIME)) return 0;
    memset(player + HELD, 0, 5);
    player[HELD] = held;
    /* without a full charge it would be a simple blast, and there's nothing for that to hit */
    if (is_hand_play())             /* here "held" is the push itself, and the game fires one frame after it starts */
        player[LET_GO] = before && *(float *)(GLOBAL(BYTE *, GAME) + PLAY_TIME) - *(float *)(player + HANDS_FULL) < HANDS_LATE && *(float *)(player + RELOAD_LEFT) <= 0;
    else
        player[LET_GO] = before && !held && *(float *)(player + HOLD) > FULL_HOLD && *(float *)(player + RELOAD_LEFT) <= 0;
    frame[FRAME_READY] = 1;
    return 1;
}
void *buttons_go, *buttons_off;
int buttons_answer;
BYTE **buttons_game;
__attribute__((naked)) void my_buttons(void)
{
    __asm__("pushal\n\t"
            "leal 32(%esp), %eax\n\t"
            "pushl %eax\n\t"
            "pushl %ebx\n\t"
            "call _galaxy_buttons\n\t"
            "addl $8, %esp\n\t"
            "movl %eax, _buttons_answer\n\t"
            "popal\n\t"
            "cmpl $1, _buttons_answer\n\t"
            "je 1f\n\t"
            "ja 2f\n\t"
            "movb $0, 0x6b8(%ebx)\n\t"
            "jmp *_buttons_off\n"
            "1:\tmovl _buttons_game, %ecx\n\t"
            "movl (%ecx), %ecx\n\t"
            "movb $0, 0xa3(%esp)\n\t"          /* the other two powers stay off */
            "movb $0, 0x3b(%esp)\n\t"
            "jmp *_buttons_go\n"
            "2:\tmovl _buttons_game, %ecx\n\t"
            "movl (%ecx), %ecx\n\t"
            "jmp *_buttons_go");
}

/* The game throws the player back when he fires a megaton, at a fixed speed. Between the galaxies that's 150 units, and a galaxy is
 * 3 across. So there the mod moves him instead: smoothly, and only until he has the whole galaxy in view. */
#define KICKS            0x6dedea       /* in SET_UP_SHOT */
#define KICK_TIME        2.5f           /* seconds */
#define KICK_VIEW        (GALAXY_RADIUS * 4)    /* as far from the middle as the push from a planet ends */
#define KICK_LEAST       1.0f
static struct { int going; float time, way[3], far_; } kick;

static void __attribute__((fastcall, force_align_arg_pointer)) my_kick(BYTE *player, void *unused, const float *speed)
{
    (void)unused;
    if (!outside_galaxies(player) && !in_open_space(player)) do_set_speed(player, speed);      /* 5 planets a second, out there */
}

/* From the galaxy at that place, or without one just backwards. */
static void start_kick(const float *eye, const float *look, const float *at)
{
    int i;
    float away = 0;
    memset(&kick, 0, sizeof kick);
    for (i = 0; i < 3; i++) kick.way[i] = at ? eye[i] - at[i] : -look[i];
    if (at) away = sqrtf(dot(kick.way, kick.way));
    if (!make_unit(kick.way)) return;
    kick.far_ = at && KICK_VIEW - away > KICK_LEAST ? KICK_VIEW - away : KICK_LEAST;
    kick.going = 1;
}

static void run_kick(BYTE *player, float seconds)
{
    static const int copies[] = {0x194, 0x36c, 0xcb4, 0xd10};
    float step;
    int i, k;
    if (!kick.going || seconds <= 0) return;
    step = (float)(glide((kick.time + seconds) / KICK_TIME) - glide(kick.time / KICK_TIME)) * kick.far_;
    kick.time += seconds;
    for (i = 0; i < COUNT(copies); i++) for (k = 0; k < 3; k++) ((float *)(player + copies[i]))[k] += kick.way[k] * step;
    if (kick.time >= KICK_TIME) { kick.going = 0; mega->log("pushed back %.1f, smoothly", kick.far_); }
}

/* Megatons just left the player, outside every galaxy. */
static void throw_at_galaxy(BYTE *player, float (*ways)[3], int count, int ready)
{
    float look[3], at[3], *eye = (float *)(player + 0x194);
    int i, found;
    memcpy(look, player + LOOKS_AT, sizeof look);
    found = make_unit(look) && aimed_galaxy(eye, look, at);
    for (i = 0; i < count && !found; i++) {
        memcpy(look, ways[i], sizeof look);
        found = make_unit(look) && aimed_galaxy(eye, look, at);
    }
    mega->log("%d megaton(s) thrown outside the galaxies, from %.2f %.2f %.2f, looking %.2f %.2f %.2f: %s, %s", count, eye[0], eye[1], eye[2], look[0], look[1], look[2], found ? "at a galaxy" : "at nothing", ready ? "strong enough" : "too weak");
    start_kick(eye, look, found ? at : NULL);
    if (!found) { say("There's no galaxy there, or it's too far away"); return; }
    if (!ready) { say("Too weak for a galaxy. Keep charging until it says it's ready"); return; }
    galaxy_shot.going = 1;
    galaxy_shot.left = GALAXY_FLIGHT;
    memcpy(galaxy_shot.at, at, sizeof at);
}

static void watch_galaxies(BYTE *player, float seconds)
{
    static DWORD told_at;
    float look[3], at[3], *eye = (float *)(player + 0x194);
    if (trip_next || push.planet[0] || *(BYTE **)(player + PLAYER_SCENE) != first_scene()) {
        if (galaxy_shot.going) mega->log("you left before the megaton got there");
        galaxy_shot.going = kick.going = 0;
        return;
    }
    run_kick(player, seconds);
    if (galaxy_shot.going) {
        if ((galaxy_shot.left -= seconds) > 0) return;
        galaxy_shot.going = 0;
        start_ruin(galaxy_shot.at);
        return;
    }
    if (ruin.going) return;
    memcpy(look, player + LOOKS_AT, sizeof look);
    if (!make_unit(look) || !aimed_galaxy(eye, look, at)) return;
    if (!told_at || GetTickCount() - told_at > 60000) { told_at = GetTickCount() | 1; say(is_hand_play() ? "Hold a trigger with both hands close together until the megaton can break a galaxy, then push" : "Hold the left mouse button until the megaton can break a galaxy, then let go"); }
}

static int push_then_break(BYTE *planet)
{
    int kind = *(int *)(planet + PLANET_KIND);
    const char *name = planet_name(planet);
    if (push.planet[0] || nova.going) return 0;
    if (kind < 0 || kind > 2 || strlen(name) >= sizeof push.planet) return do_break(planet);
    memset(&push, 0, sizeof push);
    strcpy(push.planet, name);
    push.size = *(float *)(planet + SIZE);              /* its real size, so it also fits planets that aren't on the list */
    push.start = GetTickCount();
    no_stock = NULL;
    if (!aim_push(planet)) {
        push.planet[0] = 0;
        mega->log("no push from %s", name);
        return do_break(planet);
    }
    return 1;
}
static int (*start_break)(BYTE *) = push_then_break;

/* ---- weapons in open space, where 1 is 1000 km. The game's shots are made for meters: they'd cross a whole star system in a
 * moment, and their blasts would be bigger than planets. So the mod does the hitting there. */
#define SPACE_AIM        0.05f          /* a planet can be missed by this much, in radians */
#define SPACE_SLOW       0.005f         /* shots go this much slower */
#define SPACE_FAST       1000.0f        /* faster than this: it hasn't been slowed down yet */

/* The planet or star he looks at. Something right on the line goes first, and then the nearest one. */
static BYTE *aimed_planet(const float *eye, const float *way)
{
    BYTE *scene = planet_scene(), *found = NULL;
    List *planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    float best_off = SPACE_AIM, best_far = 1e30f;
    unsigned n;
    int i;
    for (n = 0; planets && n < planets->count; n++) {
        float m[12], to[3], away, along, off, size = *(float *)(planets->items[n] + SIZE);
        if (!(size > 0) || !read_mark(planets->items[n], m)) continue;
        for (i = 0; i < 3; i++) to[i] = m[9 + i] - eye[i];
        away = sqrtf(dot(to, to));
        if (!(away > size)) continue;
        along = dot(to, way) / away;
        off = acosf(along > 1 ? 1 : along < -1 ? -1 : along) - asinf(size / away);
        if (off < 0) off = 0;
        if (off > best_off || (off == best_off && away >= best_far)) continue;
        best_off = off; best_far = away; found = planets->items[n];
    }
    return found;
}

static void throw_at_planet(BYTE *player, int ready)
{
    BYTE *scene = planet_scene(), *planet = NULL;
    float way[3];
    double v[3], length = 0;
    int i;
    for (i = 0; i < 3; i++) v[i] = ((float *)(player + LOOKS_AT))[i];
    if (scene && way_out(*(BYTE **)(player + PLAYER_SCENE), scene, v)) length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length > 0) {
        for (i = 0; i < 3; i++) way[i] = (float)(v[i] / length);
        planet = aimed_planet((float *)(scene + 0x2e0), way);
    }
    mega->log("a megaton in open space, at %s, %s", planet_name(planet), ready ? "strong enough" : "too weak");
    if (doomed()) { say("Wait until the last one is done breaking"); return; }
    if (!planet) { say("There's no planet there"); return; }
    if (!ready) { say("Too weak for a planet. Keep charging until it says it's ready"); return; }
    remember_shot(player, planet, (float *)(player + LOOKS_AT));
    space_shot.going = 1;
    space_shot.left = GALAXY_FLIGHT;
    space_shot.planet = planet;
}

static void run_space_shot(float seconds)
{
    BYTE *scene, *planet = space_shot.planet;
    List *planets;
    unsigned n;
    int kind;
    if (!space_shot.going || seconds <= 0 || (space_shot.left -= seconds) > 0) return;
    space_shot.going = 0;
    scene = planet_scene();
    planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    for (n = 0; planets && n < planets->count && planets->items[n] != planet; n++) {}
    if (!planets || n == planets->count || (planet[0x1c] & 8)) { mega->log("that planet is gone"); return; }
    kind = *(int *)(planet + PLANET_KIND);
    breaking_until = GetTickCount() + 10000;
    if (start_break(planet)) say(kind == 2 ? "Supernova!" : kind == 1 ? "The planet is collapsing" : "The planet is breaking up");
    else { breaking_until = 0; mega->log("it can't be broken"); say("This one can't be broken"); }
}

/* A simple blast in open space: slow enough to see, and it bursts on what it hits. Returns 1 when it's over. */
static int space_blast(BYTE *player, BYTE *shot, float seconds)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *scene = planet_scene();
    List *planets = scene ? objects(scene, TYPE_PLANET) : NULL;
    float *at = (float *)(shot + SHOT_AT), *speed = (float *)(shot + SHOT_SPEED), way[3], place[3];
    unsigned n;
    int i;
    if (*speed > SPACE_FAST) {
        *speed *= SPACE_SLOW;
        *(float *)(shot + SHOT_RANGE) *= SPACE_SLOW;
        for (i = 0; i < 3; i++) ((float *)(shot + SHOT_VELOCITY))[i] *= SPACE_SLOW;
    }
    memcpy(way, shot + SHOT_WAY, sizeof way);
    if (*(BYTE **)(player + PLAYER_SCENE) != scene || !make_unit(way)) return 0;
    for (n = 0; planets && n < planets->count; n++) {
        float m[12], from[3], far_, size = *(float *)(planets->items[n] + SIZE);
        if (!(size > 0) || !read_mark(planets->items[n], m)) continue;
        for (i = 0; i < 3; i++) from[i] = at[i] - m[9 + i];
        far_ = meets(from, way, size);
        if (dot(from, from) > size * size && (far_ < 0 || far_ > *speed * seconds + size * 0.02f)) continue;
        for (i = 0; i < 3; i++) place[i] = at[i] + way[i] * (far_ > 0 ? far_ : 0);
        step_in(step, scene);
        do_play(ERUPTION, place, size * chance(12, 18), 3, 1 | 4);
        step_out(step);
        mega->log("a blast hits %s", planet_name(planets->items[n]));
        shot[SHOT_LANDED] = 1;
        shot[0x1c] |= 8;
        return 1;
    }
    return 0;
}

/* In open space the nearest planet can be anywhere, so the shot has to go towards it. */
static int aimed_at(BYTE *player, BYTE *planet, const float *at, const float *way)
{
    float *middle, x, y, z, along;
    if (!player[IN_SPACE]) return 1;
    middle = ((float *(__thiscall *)(void *))AT(0x44b430))(planet);
    x = middle[0] - at[0], y = middle[1] - at[1], z = middle[2] - at[2];
    along = x * way[0] + y * way[1] + z * way[2];
    return along > 0 && along * along > 0.5f * (x * x + y * y + z * z);
}

static int breaking_up(void)
{
    BYTE *scene = first_scene();
    List *managers = scene ? objects(scene, TYPE_SUBSCENE) : NULL;
    float left;
    if (!managers || !managers->count) return 0;
    left = *(float *)(managers->items[0] + BLAST_ENDS) - *(float *)(GLOBAL(BYTE *, GAME) + GAME_TIME);
    return left > 20.8f && left < 22;
}

static int extra_megatons[256], next_extra;      /* the numbers of the last ones multishot made */

static int is_extra(int number)
{
    int i;
    for (i = 0; i < COUNT(extra_megatons); i++) if (extra_megatons[i] && extra_megatons[i] == number + 1) return 1;
    return 0;
}

/* What's known about each of the player's megatons in the air. The game never gives a number twice. */
typedef struct { int number, breaker, low; float limit; } Flight;       /* number is one too high, 0 is unused */
static Flight flights[64];
static int next_flight;

static Flight *flight_of(int number)
{
    int i;
    for (i = 0; i < COUNT(flights); i++) if (flights[i].number == number + 1) return &flights[i];
    return NULL;
}

static void shot_landed(BYTE *shot);
/* A basic blast that hits something hard isn't over: the game turns it around, four times slower, and it only lands when its
 * time is up. By then it's somewhere else. That happens between two updates, so the mod remembers where each was and how fast. */
static struct { BYTE *shot; float speed, at[3]; int struck; } flown[64];
static int next_blast;
static int blast_of(BYTE *shot) { int i; for (i = 0; i < COUNT(flown); i++) if (flown[i].shot == shot) return i; return -1; }
static int did_strike(BYTE *shot) { int i = blast_of(shot); return i >= 0 && flown[i].struck; }
static void follow_blast(BYTE *shot)
{
    int i = blast_of(shot);
    if (i < 0) flown[i = next_blast++ % COUNT(flown)].shot = shot;
    if (*(float *)(shot + SHOT_GONE) == 0) flown[i].struck = 0;                 /* a new one, maybe in the same place */
    flown[i].speed = *(float *)(shot + SHOT_SPEED);
    memcpy(flown[i].at, shot + SHOT_AT, 12);
}
/* Gives where it was when it hit something, once. */
static const float *has_struck(BYTE *shot)
{
    int i = blast_of(shot);
    if (i < 0 || flown[i].struck || *(float *)(shot + SHOT_GONE) == 0 || *(float *)(shot + SHOT_SPEED) > flown[i].speed * 0.6f) return NULL;
    flown[i].struck = 1;
    return flown[i].at;
}
static void shot_struck(BYTE *shot, const float *there);
static int goes_through(BYTE *shot);
static void better_blast(BYTE *shot, float seconds);
static void flatten(const float *at);
static void __attribute__((fastcall, force_align_arg_pointer)) my_shot_update(BYTE *shot, void *unused, float seconds)
{
    Flight *flight;
    int number = *(int *)(shot + SHOT_NUMBER), landed;
    float *way = (float *)(shot + SHOT_WAY), *at = (float *)(shot + SHOT_AT), before[3];
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    (void)unused;
    if (*(int *)(shot + SHOT_KIND) == 0 && !(shot[0x1c] & 8) && !shot[SHOT_LANDED] && in_open_space(player) && space_blast(player, shot, seconds)) return;
    if (*(int *)(shot + SHOT_KIND) != 1 || !player || !in_free_mode() || (shot[0x1c] & 8) || shot[SHOT_LANDED] || is_extra(number)) {
        int flies = !shot[SHOT_LANDED] && !(shot[0x1c] & 8);
        const float *there = flies && rogue.on && *(int *)(shot + SHOT_KIND) == 0 ? has_struck(shot) : NULL;
        if (there) shot_struck(shot, there);
        else if (flies && rogue.on && *(int *)(shot + SHOT_KIND) == 0 && !did_strike(shot) && goes_through(shot)) return;
        if (flies && rogue.on && *(int *)(shot + SHOT_KIND) == 0) { better_blast(shot, seconds); follow_blast(shot); }
        real_shot_update(shot, seconds);
        if (flies && (shot[SHOT_LANDED] || (shot[0x1c] & 8))) shot_landed(shot);
        return;
    }
    flight = flight_of(number);
    if (!flight) {
        int ready = charge > PLANET_HOLD, ground = *(void **)(player + NEAR_PLANET) != NULL;
        BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
        /* on the Earth the ground is below; near other planets the shot goes where it's aimed */
        int on_earth = planet && planet == GLOBAL(BYTE *, EARTH) && at[1] > -1000 && at[1] < 60000;
        flight = &flights[next_flight++ % COUNT(flights)];
        memset(flight, 0, sizeof *flight);
        flight->number = number + 1;
        mega->log("megaton leaves %.0f %.0f %.0f, aimed %.2f %.2f %.2f, held %.1f, planet breaker: %s (game says %d, planet %s, bent ground %d)",
                  at[0], at[1], at[2], way[0], way[1], way[2], charge, ready ? "yes" : "no", shot[SHOT_BREAKER], planet_name(planet), GLOBAL(void *, DEFORMER) != NULL);
        charge = 0;
        if (doomed()) {
            shot[SHOT_BREAKER] = 0;                 /* once is enough for one planet */
        } else if (ready && ground && !on_earth && aimed_at(player, planet, at, way)) {
            remember_shot(player, planet, way);
            flight->breaker = 1;
            flight->limit = 25000;                          /* one second of flight */
        } else if (ready && on_earth && way[1] < 0.2f) {
            float *velocity = (float *)(shot + SHOT_VELOCITY);
            flight->breaker = flight->low = 1;
            remember_shot(player, planet, way);
            way[0] = way[2] = velocity[0] = velocity[2] = 0;
            way[1] = -1;
            velocity[1] = -*(float *)(shot + SHOT_SPEED);
            shot[SHOT_BREAKER] = 1;
            flight->limit = (at[1] > 0 ? at[1] : 0) + 5000;
            if (*(float *)(shot + SHOT_RANGE) < flight->limit + 5000) *(float *)(shot + SHOT_RANGE) = flight->limit + 5000;
        } else if (ready) {
            say(on_earth ? "Aim at the ground to break the planet" : ground ? "Aim at the planet to break it" : "No planet close enough to break");
        }
    }
    if (flight->breaker && doomed()) {              /* another one got there first */
        flight->breaker = 0;
        shot[SHOT_BREAKER] = 0;
        mega->log("a second planet breaker is an ordinary megaton now");
    }
    memcpy(before, at, sizeof before);
    real_shot_update(shot, seconds);
    landed = shot[SHOT_LANDED] || (shot[0x1c] & 8);
    if (landed) shot_landed(shot);
    if (landed) mega->log("megaton ended near %.0f %.0f %.0f after %.0f, hit %s", before[0], before[1], before[2],
                          *(float *)(shot + SHOT_GONE), class_name(*(BYTE **)(shot + SHOT_HIT)));
    if (landed && !flight->breaker && *(BYTE **)(shot + SHOT_HIT) && strstr(class_name(*(BYTE **)(shot + SHOT_HIT)), "CCitySector")) flatten(before);
    if (!flight->breaker || (!landed && *(float *)(shot + SHOT_GONE) < flight->limit)) return;
    flight->breaker = 0;
    breaking_until = GetTickCount() + 10000;
    if (breaking_up()) {
        mega->log("the game is breaking up the planet");
    } else if (*(void **)(player + NEAR_PLANET) && (!flight->low || !GLOBAL(void *, DEFORMER))) {
        BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
        mega->log("breaking %s from space", planet_name(planet));
        shot[SHOT_LANDED] = 1;
        shot[0x1c] |= 8;
        if (planet[0x1c] & 8) mega->log("the game broke it already");
        else if (start_break(planet)) { say(*(int *)(planet + PLANET_KIND) == 2 ? "Supernova!" : *(int *)(planet + PLANET_KIND) == 1 ? "The planet is collapsing" : "The planet is breaking up"); }
        else { breaking_until = 0; mega->log("it can't be broken"); say("This one can't be broken"); }
    } else if (*(void **)(player + NEAR_PLANET)) {
        static const float down[3] = {0, -1, 0};
        mega->log("the game let the planet breaker fizzle out, so the mod breaks the planet (%s)", planet_name(*(BYTE **)(player + NEAR_PLANET)));
        shot[SHOT_LANDED] = 1;
        shot[0x1c] |= 8;
        start_blast(before, down);
        if (!breaking_up()) mega->log("the blast didn't take");
    }
}

/* The sea near you is a plane: which way is up and how high it is. After a trip it can be left over from somewhere else, and
 * then the whole city is under water. Y is 0 at the sea, and it curves down with the Earth. */
#define SEA             0xa8b7e4
#define TYPE_SEA        0xa7378c
#define SEA_PLANE       0x7b0           /* up, and then the distance; the largest float when there's none */
#define SEA_REBUILD     0x2c4
#define EARTH_RADIUS    6378000.0
static int sea_is_wrong(const float *plane, const float *at)
{
    double real = at[1] + ((double)at[0] * at[0] + (double)at[2] * at[2]) / (2 * EARTH_RADIUS), here;
    if (plane[3] > 3e38f) return 0;
    if (fabsf(at[0]) > 200000 || fabsf(at[1]) > 200000 || fabsf(at[2]) > 200000) return 0;     /* too far for this sum */
    here = (double)plane[0] * at[0] + (double)plane[1] * at[1] + (double)plane[2] * at[2] + plane[3];
    return !(here > real - 100);         /* far below you is fine: inland the sea is lower than the ground at 0 */
}

static void fix_sea(BYTE *player)
{
    static DWORD said;
    static int times;
    BYTE *scene = *(BYTE **)(player + 0x610), *sea = GLOBAL(BYTE *, SEA), *ball = *(BYTE **)(player + NEAR_PLANET);
    const float *at = (const float *)(player + 0x194);
    List *list = scene ? objects(scene, TYPE_SEA) : NULL;
    float *plane;
    if (!sea || !list || !list->count || !ball || strcmp(planet_name(ball), "earth") || *(BYTE **)(player + GOING_TO)) return;
    plane = (float *)(sea + SEA_PLANE);
    if (!sea_is_wrong(plane, at)) return;
    times++;
    if (!said || GetTickCount() - said > 5000) {
        said = GetTickCount();
        mega->log("the sea was in the wrong place (%d times): up %.4f %.4f %.4f, distance %.1f, you at %.1f %.1f %.1f, under water: %d", times, plane[0], plane[1], plane[2], plane[3], at[0], at[1], at[2], player[UNDER_WATER]);
    }
    plane[0] = plane[2] = 0; plane[1] = 1; plane[3] = FLT_MAX;
    sea[SEA_REBUILD] = 1;
    player[UNDER_WATER] = 0;
}

/* Notes what goes on in the game: blasts, enemies coming and going, and every
 * five seconds where the player and the enemies are. Enemies whose place never
 * changes are the ones that just sit there. */
static void watch_game(BYTE *player, float before)
{
    static DWORD next;
    static int enemies_before = -1;
    static float reload_before;
    float after = *charge_of(player), left = *(float *)(player + RELOAD_LEFT), *at = (float *)(player + 0x194);
    DWORD now = GetTickCount();
    if (before <= FULL_HOLD && after > FULL_HOLD) mega->log("megaton fully charged%s", left > 0 ? ", but still reloading" : "");
    static BYTE *earth_before, *planet_before;
    static int too_far;
    BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
    BYTE *earth = GLOBAL(BYTE *, EARTH);
    if (after > 0) charge = after;
    if (earth_before && !earth) mega->log("the Earth is gone");
    earth_before = earth;
    if (after <= 0) too_far = 0;
    if (too_far && planet) { too_far = 0; say(is_hand_play() ? "Close enough now. Push both hands at the planet" : "Close enough now. Aim at the planet and let go"); }
    if (planet != planet_before) mega->log("nearest planet: %s", planet_name(planet));
    planet_before = planet;
    if (before <= PLANET_HOLD && after > PLANET_HOLD) {
        mega->log("planet breaker ready");
        say(outside_galaxies(player) ? (is_hand_play() ? "Galaxy breaker ready. Look at a galaxy and push both hands at it" : "Galaxy breaker ready. Aim at a galaxy and let go") : in_open_space(player) ? (is_hand_play() ? "Planet breaker ready. Look at a planet and push both hands at it" : "Planet breaker ready. Aim at a planet or star and let go") : !planet ? "Planet breaker ready, but no planet is close enough. Keep holding and fly closer" :
            is_hand_play() ? (planet == earth ? "Planet breaker ready. Push both hands at the ground" : "Planet breaker ready. Push both hands at the planet") :
            planet == earth ? "Planet breaker ready. Aim at the ground and let go" : "Planet breaker ready. Aim at the planet and let go");
        too_far = !planet && !outside_galaxies(player) && !in_open_space(player);
    }
    if (left > reload_before + 0.05f) megaton_until = GetTickCount() + 6000;
    if (left > reload_before + 0.05f) mega->log("megaton fired, reload %.1f s", left);
    if (reload_before > 0 && left <= 0) mega->log("megaton reloaded");
    reload_before = left;
    if (enemy_count != enemies_before) {
        if (enemies_before >= 0) mega->log("enemies: %d -> %d", enemies_before, enemy_count);
        enemies_before = enemy_count;
    }
    fix_sea(player);
    if ((int)(now - next) >= 0) {
        BYTE *scene;
        int depth = 0, shown = 0;
        next = now + 5000;
        mega->log("player at %.0f %.0f %.0f", at[0], at[1], at[2]);
        if (*(BYTE **)(player + NEAR_PLANET) && (*(BYTE *)(player + UNDER_WATER) || now - sea_logged > 30000)) {
            BYTE *ball = *(BYTE **)(player + NEAR_PLANET);
            float *middle = (float *)(ball + (*(int *)(ball + 0xe0) ? 0xa0 : 0x60));
            sea_logged = now;
            mega->log("  %.0f m above the sea, %.0f above the ground, under water: %d, %s at %.0f %.0f %.0f, radius %.3f x %.3f", *(float *)(player + ABOVE_SEA), *(float *)(player + ABOVE_GROUND),
                player[UNDER_WATER], planet_name(ball), middle[0], middle[1], middle[2], *(float *)(ball + 0x1d8), *(float *)(ball + 0x1dc));
        }
        for (scene = first_scene(); scene && depth < 16; scene = inner_scene(scene), depth++) {
            List *list = objects(scene, TYPE_UFO);
            unsigned i;
            for (i = 0; list && i < list->count && shown < 10; i++, shown++) {
                BYTE *ufo = list->items[i];
                float *place = (float *)(ufo + (*(int *)(ufo + 0xe0) ? 0xa0 : 0x60));
                mega->log("  enemy %p: scene %d, state %d, at %.0f %.0f %.0f", ufo, depth, *(int *)(ufo + 0x1b0), place[0], place[1], place[2]);
            }
        }
    }
}

static UpdateFn real_update;
static float normal_reloads[COUNT(powers)];
static int reloads_changed;

/* The missions use the same cooldowns and explosions, so they get the game's own back. */
static void stop_pulling(void);
static void tell_costs(void);
/* ---- for pictures and videos. One key hides the hands and the mod's text. Another one slows the world down: the game multiplies
 * the time of everything by one number. The player gets the normal time back, so you still fly around at full speed. */
#define TIME_FACTOR      0xa96e90       /* right after it is the one for the next frame, which the game makes 1 again each time */
#define SHOW_HANDS       0x7d4          /* a byte in the player */
static const float slowness[] = {1, 0.3f, 0.1f, 0.02f};
static int photo, hands_hidden;
static float slowed = 1;                /* what the mod set the game to */
static DWORD photo_told;
static void set_time(float factor)
{
    if (factor == 1 && slowed == 1) return;
    (&GLOBAL(float, TIME_FACTOR))[0] = (&GLOBAL(float, TIME_FACTOR))[1] = factor;
    if (factor != slowed) mega->log("the world goes at x%g", factor);
    slowed = factor;
}
/* A city is a scene in a scene in a scene, and the game multiplies the time by that number in each of them: x0.3 became x0.008. So it's
 * 1 in the inner ones, and only the first one counts. */
#define STEP_SCENE       0x884fe0       /* thiscall(scene, seconds) */
static UpdateFn do_step_scene;
static int inner_steps;
static float pace = 1;                  /* what the outer one did to this frame */
static void __attribute__((fastcall)) step_inner(BYTE *scene, void *unused, float seconds)
{
    float *factor = &GLOBAL(float, TIME_FACTOR);
    (void)unused;
    if (!inner_steps) pace = *factor;
    if (slowed != 1) *factor = 1;
    inner_steps++;
    do_step_scene(scene, seconds);
    inner_steps--;
    if (slowed != 1) *factor = slowed;
}
static int change_call(DWORD where, DWORD from, void *to);
static void connect_steps(void)
{
    do_step_scene = (UpdateFn)AT(STEP_SCENE);
    if (!change_call(0x6c5cf1, STEP_SCENE, step_inner) || !change_call(0x6c5e89, STEP_SCENE, step_inner)) mega->log("slow motion is too slow in cities");
}
static float own_time(float seconds)
{
    float factor = inner_steps ? pace : GLOBAL(float, TIME_FACTOR);          /* the game puts it back to 1 when it starts a scene */
    if (slowed == 1 || !(factor > 0 && factor < 1)) return seconds;
    seconds /= factor;
    return seconds > 0.1f ? 0.1f : seconds;
}
static float calm_time(void)
{
    return rogue.on && wave_runs() && health.left < full_health() * CALM_BELOW ? gives(BUY_CALM) / 100.0f : 1;
}
static void run_photo(BYTE *player)
{
    set_time(slow ? slowness[slow] : calm_time());
    if (photo) {
        if (player[SHOW_HANDS]) { player[SHOW_HANDS] = 0; hands_hidden = 1; }
    } else if (hands_hidden) {
        player[SHOW_HANDS] = 1;
        hands_hidden = 0;
    }
}
static void photo_keys(void)
{
    if (mega->key_pressed(PAD1)) {
        photo = !photo;
        say(photo ? "Everything is hidden. Keypad 1 brings it back, Keypad 3 is slow motion" : "The hands and the text are back");
    } else if (mega->key_pressed(PAD3)) {
        slow = (slow + 1) % COUNT(slowness);
        if (slow) say("Slow motion x%g. You move at normal speed", slowness[slow]);
        else say("Normal speed");
    } else return;
    photo_told = (GetTickCount() + 2500) | 1;
    mega->log("photo: hidden %d, speed x%g", photo, slowness[slow]);
}

static void forget_enemies(void);
static void leave_free_mode(void)
{
    set_time(1);
    photo = slow = hands_hidden = 0;    /* the next game makes a new player */
    drop_built();
    stop_pulling();
    towns.here = -1;
    towns.count = 0;
    if (reloads_changed) {
        memcpy(&GLOBAL(float, POWER_RELOADS), normal_reloads, sizeof normal_reloads);
        reloads_changed = 0;
        tell_costs();
        mega->log("left Free Mode, cooldowns are normal again");
    }
    if (changes) {
        put_effects_back();
        mega->log("left Free Mode, explosions are normal again");
    }
    effect_left = 0;
    if (rock.going || ruin.going) mega->flash(0);
    trip_next = ruin.going = galaxy_shot.going = space_shot.going = kick.going = 0;
    dusk.going = nova.going = rock.going = chunks.count = props.count = remains.count = 0;
    breaking_until = 0;
    charge = 0;
    stop_run();
    memset(&score, 0, sizeof score);
    forget_enemies();
}

/* What the extra charge should be, given the time held before and after one
 * step of the game. Kept apart from the rest so it can be tested. */
static float charged(float before, float after, float times)
{
    float gained = after - before, result;
    if (before < 0 || gained <= 0 || gained > 0.5f) return after;
    /* On to the planet breaker. At most 10 times as fast, about 3 seconds, so an
     * ordinary megaton doesn't turn into one by accident. */
    if (before > FULL_HOLD) return before + gained * (times < 1 ? 1 : times > 10 ? 10 : times);
    result = before + gained * times;
    /* just over the line is enough; far over it gains nothing */
    return result > FULL_HOLD + 0.1f ? FULL_HOLD + 0.1f : result;
}

/* ------------------------------------------------ lifting building pieces */
/* Telekinesis puts a lifting spot where you aim, and the game floats the cars around it. The top of a building
 * that was cut off is a loose object too, but the game leaves those out. This gives them the same "being lifted"
 * part as a car gets, so they float. */
#define TYPE_LIFT_SPOT   0xa73778
#define PART_LOOSE       0xa7376c       /* it moves and falls by itself. Buildings that still stand don't have it */
#define PART_LIFTED      0xa73770
#define LIFT_REACH       50.0f          /* the same as for cars */
#define LIFT_HEIGHT      25.0f          /* how far above the spot its lowest point goes */
#define LIFT_TIME        15.0f          /* seconds until it sinks again */
#define CAN_THROW        0x10000000
#define BOX              0x12c          /* smallest x, y, z, then the largest */

static BYTE *part_of(BYTE *object, unsigned type)
{
    BYTE **parts = *(BYTE ***)(object + 0x20);
    int i, count = *(int *)(object + 0x24), want = GLOBAL(int, type);
    for (i = 0; i < count; i++) if (*(int *)(parts[i] + 8) == want) return parts[i];
    return NULL;
}

static float *place_of(BYTE *object)
{
    if (!*(int *)(object + 0xe0)) return (float *)(object + 0x60);
    if (*(int *)(object + 0x70) == -1) ((void (__thiscall *)(BYTE *))AT(0x80a030))(object);
    return (float *)(object + 0xa0);
}

static void game_lift(BYTE *piece, const float *to)
{
    BYTE *part = ((BYTE *(__thiscall *)(BYTE *, int))AT(0x80d740))(piece, GLOBAL(int, PART_LIFTED));
    ((BYTE *(__thiscall *)(BYTE *, const float *, int, int, float))AT(0x5e2440))(part, to, 0, 0, 0);
    *(float *)(part + 0x58) = LIFT_TIME;
    *(DWORD *)(piece + 0x10c) |= CAN_THROW;
}
static void (*do_lift)(BYTE *, const float *) = game_lift;

static void lift_pieces(void)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *spots = scene ? objects(scene, TYPE_LIFT_SPOT) : NULL, *pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    static struct { BYTE *piece, *spot; } done[64];      /* a spot lifts a piece once, or it would catch the ones you throw */
    static unsigned next_done;
    unsigned i, j, d;
    int k;
    if (!spots || !spots->count) { memset(done, 0, sizeof done); return; }
    for (i = 0; pieces && i < spots->count; i++) {
        float spot[3];
        if (spots->items[i][0x1c] & 8) continue;
        memcpy(spot, place_of(spots->items[i]), sizeof spot);
        for (j = 0; j < pieces->count; j++) {
            BYTE *piece = pieces->items[j];
            const float *box = (float *)(piece + BOX);
            float to[3], far_off = 0;
            if (piece[0x1c] & 8 || !*(BYTE **)(piece + 0x110) || !part_of(piece, PART_LOOSE) || part_of(piece, PART_LIFTED)) continue;
            if (*(int *)(piece + BOX) == -1) ((void (__thiscall *)(BYTE *))AT(0x44b6c0))(piece);
            for (k = 0; k < 3; k++) {
                float away = spot[k] < box[k] ? box[k] - spot[k] : spot[k] > box[k + 3] ? spot[k] - box[k + 3] : 0;
                far_off += away * away;
            }
            if (!(far_off <= LIFT_REACH * LIFT_REACH)) continue;
            for (d = 0; d < COUNT(done) && !(done[d].piece == piece && done[d].spot == spots->items[i]); d++) {}
            if (d < COUNT(done)) continue;
            done[next_done % COUNT(done)].piece = piece;
            done[next_done++ % COUNT(done)].spot = spots->items[i];
            memcpy(to, place_of(piece), sizeof to);
            if (box[1] < spot[1] + LIFT_HEIGHT) to[1] += spot[1] + LIFT_HEIGHT - box[1];
            mega->log("lifting a building piece, %.0f x %.0f x %.0f, %.0f away, up by %.0f", box[3] - box[0], box[4] - box[1], box[5] - box[2], sqrtf(far_off), to[1] - place_of(piece)[1]);
            do_lift(piece, to);
        }
    }
}

/* Holding the right button pulls a car to you: a burst of purple, then it hangs 30 m in front of your hands until you
 * let go or throw it with the left button. This is the same for a building piece, but a big one hangs farther out,
 * and it keeps glowing. The game looks for cars while the button is
 * held, and doesn't get any while a piece is pulled. */
#define FIND_CARS        0x455b00
#define FINDS_CARS       0x5c4bf8       /* the place in the player's update that calls it */
#define EYES             0x194          /* in the player: where he is, and which way he looks */
#define LOOK             0xaa8
#define PULL_REACH       400.0f
#define PULL_AIM         0.2f           /* how far off you can aim, as a slope */
#define PULL_GAP         10.0f          /* its middle is this and its longest side, times PULL_SIDES, from you. The game puts a car */
#define PULL_SIDES       2.0f           /* down at 1 side, but a building that close fills the screen */
#define PULL_LEAST       30.0f          /* and as far as a car at least */
#define GLOW_EVERY       70             /* ms */
static struct { BYTE *piece, *last; int asked, held, coming, wait, yanking; DWORD glow, since; float far_off, to[3], eyes[3]; } pull;

static int is_loose_piece(BYTE *piece)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    unsigned i;
    for (i = 0; piece && pieces && i < pieces->count; i++)
        if (pieces->items[i] == piece)
            return !(piece[0x1c] & 8) && *(BYTE **)(piece + 0x110) && (part_of(piece, PART_LOOSE) || part_of(piece, PART_LIFTED));
    return 0;
}

static const float *box_of(BYTE *piece)
{
    if (*(int *)(piece + BOX) == -1) ((void (__thiscall *)(BYTE *))AT(0x44b6c0))(piece);
    return (float *)(piece + BOX);
}

/* The piece he aims at, or NULL. */
static BYTE *aimed_piece(BYTE *player)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE), *best = NULL;
    List *pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    const float *eyes = (float *)(player + EYES), *look = (float *)(player + LOOK);
    float least = PULL_AIM;
    unsigned i;
    int k;
    for (i = 0; pieces && i < pieces->count; i++) {
        const float *box;
        float along = 0, off = 0;
        if (!is_loose_piece(pieces->items[i])) continue;
        box = box_of(pieces->items[i]);
        for (k = 0; k < 3; k++) along += ((box[k] + box[k + 3]) / 2 - eyes[k]) * look[k];
        if (!(along > 1 && along < PULL_REACH)) continue;
        for (k = 0; k < 3; k++) {
            float at = eyes[k] + look[k] * along, away = at < box[k] ? box[k] - at : at > box[k + 3] ? at - box[k + 3] : 0;
            off += away * away;
        }
        off = sqrtf(off) / along + along * 1e-5f;       /* of two that you aim right at, the near one */
        if (off < least) { least = off; best = pieces->items[i]; }
    }
    return best;
}

/* The same as the game does to a car. The glow draws the piece once more in purple and fades out in 0.3 s, so it's played
 * over and over. The other one is the sound. */
static void game_glow(BYTE *piece, int sound)
{
    static const float straight[4] = {0, 0, 0, 1};
    static const char *const names[2] = {"disintegrator_petal", "Telek"};
    int i;
    for (i = 0; i <= sound; i++) {
        BYTE *effect = NULL;
        ((char (__thiscall *)(BYTE **, const char *, int))AT(0x892a50))(&effect, names[i], 0);
        if (effect) ((void *(__thiscall *)(BYTE **, void *, const float *, const float *, float, void *, int, float))AT(0x892ac0))
            (&effect, piece, place_of(piece), straight, 1, NULL, 1, 1);
    }
}
static void (*do_glow)(BYTE *, int) = game_glow;

static void (__thiscall *find_cars)(BYTE *, void *, void *, void *, int, unsigned, int);
static void __attribute__((thiscall, force_align_arg_pointer)) my_find_cars(BYTE *scene, void *list, void *where, void *out, int types, unsigned flag, int one)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    if (player && in_free_mode()) {
        pull.asked = 1;
        if (pull.wait) return;          /* he let go with the middle button: nothing until the right one is up */
        if (!pull.piece && !*(BYTE **)(player + 0x854)) { pull.piece = aimed_piece(player); pull.held = 0; }
        if (pull.piece) return;         /* the list stays empty */
    }
    find_cars(scene, list, where, out, types, flag, one);
}

/* The game draws an arrow from the car you can throw to where it will fly, 40 m long and starting at its middle. Inside a
 * building piece that can't be seen, so there it starts on the roof and is as much bigger as the piece is. */
#define DRAW_ARROW       0x50a1e0
#define DRAWS_ARROW      0x53ea57       /* the place in the player's drawing that calls it */
#define CAN_THROW_THIS   0x858          /* in the player */
#define ARROW_LONG       40.0f
#define ARROW_LONGER     2.0f           /* than the piece */
#define ARROW_THICKER    4.0f
static void (__thiscall *draw_arrow)(BYTE *, void *, const float *, const float *, const float *, float, float, const float *);
static void __attribute__((thiscall, force_align_arg_pointer)) my_draw_arrow(BYTE *player, void *with, const float *from, const float *to, const float *way, float thin, float thick, const float *color)
{
    BYTE *piece = *(BYTE **)(player + CAN_THROW_THIS);
    float start[3], end[3], length = 0, bigger;
    int k;
    if (in_free_mode() && is_loose_piece(piece)) {
        const float *box = box_of(piece);
        for (k = 0; k < 3; k++) length = fmaxf(length, box[k + 3] - box[k]);
        bigger = fmaxf(length / ARROW_LONG, 1);
        for (k = 0; k < 3; k++) start[k] = k == 1 ? box[4] + thick * bigger * ARROW_THICKER * 0.6f : (box[k] + box[k + 3]) / 2;
        for (k = 0; k < 3; k++) end[k] = start[k] + (to[k] - from[k]) * bigger * ARROW_LONGER;
        draw_arrow(player, with, start, end, way, thin * bigger * ARROW_THICKER, thick * bigger * ARROW_THICKER, color);
        return;
    }
    draw_arrow(player, with, from, to, way, thin, thick, color);
}

/* A floating thing swings around its place like on a spring. The one you pull must not: the game moves a held car a tenth of
 * the way each frame (at 60 a second), and along with you. */
static void bring(BYTE *part, const float *along, float seconds)
{
    float *at = (float *)(part + 0x10), share = 1 - powf(0.9f, seconds * 60), left = 0;
    int k;
    for (k = 0; k < 3; k++) {
        at[k] += along[k];
        at[k] += (pull.to[k] - at[k]) * share;
        left += (pull.to[k] - at[k]) * (pull.to[k] - at[k]);
    }
    memset(part + 0x1c, 0, 12);                             /* its speed */
    memcpy(part + 0x28, left < 1 ? pull.to : at, 12);       /* where the spring pulls it */
    pull.coming = pull.piece || left >= 1;
}

/* With VR controllers there is no button to hold: he pulls the trigger and yanks a hand towards himself. The game keeps a car
 * from then on until he throws it, so a piece stays as well. One more yank drops it. */
static void fall(BYTE *player, BYTE *object, int car);
static void forget_throw(BYTE *piece);
static void follow_dropped(BYTE *piece, int car);
static void pull_pieces(BYTE *player, float seconds)
{
    DWORD now = GetTickCount();
    const float *eyes = (float *)(player + EYES), *look = (float *)(player + LOOK), *box;
    float middle[3], along[3] = {0, 0, 0};
    int k, asked = pull.asked;
    pull.asked = 0;
    if (!asked) pull.wait = 0;
    if (is_hand_play()) {
        int again = asked && !pull.yanking;
        pull.yanking = asked;
        if (again && pull.piece && pull.held && now - pull.since > 700 && is_loose_piece(pull.piece) && part_of(pull.piece, PART_LIFTED)) {
            fall(player, pull.piece, 0);
            pull.piece = pull.last = NULL;
            pull.coming = 0;
            pull.wait = 1;
        }
        asked = 1;
    }
    if (pull.piece && (!asked || !is_loose_piece(pull.piece))) {
        mega->log(asked ? "the building piece broke" : "let go of the building piece");
        pull.piece = NULL;
    }
    if (pull.piece) {
        BYTE *part;
        box = box_of(pull.piece);
        if (!pull.held) pull.far_off = PULL_LEAST;
        for (k = 0; k < 3; k++) {
            middle[k] = (box[k] + box[k + 3]) / 2;
            if (!pull.held) pull.far_off = fmaxf(pull.far_off, (box[k + 3] - box[k]) * PULL_SIDES + PULL_GAP);     /* only once: the box changes while it turns */
            else if (fabsf(eyes[k] - pull.eyes[k]) < 100) along[k] = eyes[k] - pull.eyes[k];
        }
        for (k = 0; k < 3; k++) pull.to[k] = place_of(pull.piece)[k] - middle[k] + eyes[k] + look[k] * pull.far_off;
        memcpy(pull.eyes, eyes, sizeof pull.eyes);
        if (!pull.held) pull.since = now;
        if (!pull.held) mega->log("pulling a building piece, %.0f x %.0f x %.0f, from %.0f away", box[3] - box[0], box[4] - box[1], box[5] - box[2],
                                  sqrtf(powf(middle[0] - eyes[0], 2) + powf(middle[1] - eyes[1], 2) + powf(middle[2] - eyes[2], 2)));
        part = part_of(pull.piece, PART_LIFTED);
        if (!pull.held || !part) do_lift(pull.piece, pull.to);
        else *(float *)(part + 0x58) = LIFT_TIME;
        pull.coming = 1;
        if (!pull.held) { do_glow(pull.piece, 1); pull.glow = now; forget_throw(pull.piece); }
        pull.held = 1;
        pull.last = pull.piece;
    }
    /* it glows until it stops floating */
    if (pull.last && pull.last != pull.piece && (!is_loose_piece(pull.last) || !part_of(pull.last, PART_LIFTED))) {
        if (is_loose_piece(pull.last)) follow_dropped(pull.last, 0);
        mega->log(is_loose_piece(pull.last) ? "the building piece stopped floating" : "the floating building piece is gone");
        pull.last = NULL;
    }
    if (pull.last && pull.coming && part_of(pull.last, PART_LIFTED)) bring(part_of(pull.last, PART_LIFTED), along, seconds);
    if (pull.last && now - pull.glow > GLOW_EVERY) {
        do_glow(pull.last, 0);
        pull.glow = now;
    }
}

/* The game throws an enemy's bomb at 150 or 300 m a second and everything else, cars too, at 50. A piece only breaks what it
 * hits above 150, so pieces and cars are thrown at 300, and where it's stopped the mod does the damage of a crash, as big as the piece. */
#define LAUNCH           0x617d70       /* cdecl(object, velocity, spin, seconds, int, float) */
#define THROWS           0x5c090c       /* the place in the player's update that calls it */
#define DAMAGE           0x743930       /* cdecl(note, middle and radius, float, float, flags, vector) */
#define SHATTER          0x740630       /* cdecl(place, 1): cuts the building there into pieces, like when he dashes through it */
#define LOOSE_BREAKS     0x104          /* in the loose part: breaks up when it lands hard. The game marks its own chunks with it */
#define THROW_SPEED      300.0f
#define FULL_CRASH       100.0f         /* m/s; slower than this does less */
#define THROW_LASTS      29.5f          /* seconds; the game takes a thrown thing away after 30, wherever it is */
#define DROP_STARTS      0.3f           /* seconds; the way it still moved while it floated doesn't count */
#define CAR_CRASHES      4              /* a car bounces from building to building, and the last crash is its end */
#define CAR_CRASH        10.0f          /* a car makes a small hole, at most this far, */
#define CAR_STRENGTH     0.5f           /* half as strong, and doesn't cut up the building */
#define HELD_CAR         0x854          /* in the player: what the game's own pull holds */
#define OBJECT_TYPE      0x14
#define TYPE_FAST_THROW  0xa88d10       /* always thrown at 300, like some of TYPE_BOMB. The mod leaves both alone */
#define CRASHES          3              /* one throw can hit this often */
#define CRASH_GAP        0.3f           /* seconds between them at least */
#define STOPPED          0.5f           /* it hit something if less than this is left of its speed in the direction it flew */
#define LOOK_EVERY       0.1f           /* seconds; from one frame to the next the speed jumps about */
static struct { BYTE *piece; float at[3], speed[3], older[3], size, seconds, since, quiet; int flying, hits, dropped, car, type; } thrown[8];
static unsigned next_thrown;

static void forget_throw(BYTE *piece)
{
    unsigned i;
    for (i = 0; i < COUNT(thrown); i++) if (thrown[i].piece == piece) thrown[i].piece = NULL;
}

static BYTE *game_launch(BYTE *object, const float *velocity, const float *spin, float time, int hard, float more)
{
    return ((BYTE *(__cdecl *)(BYTE *, const float *, const float *, float, int, float))AT(LAUNCH))(object, velocity, spin, time, hard, more);
}
/* The same as the modding function Explode, and then CutBuildingInPieces for the building it hit. */
static void game_crash(const float *ball, const float *inside, float strength)
{
    static const float none[3];
    ((void (__cdecl *)(const char *, const float *, float, float, int, const float *))AT(DAMAGE))("Villain Sandbox", ball, strength, 1, 0, none);
    if (inside) ((void (__cdecl *)(const float *, int))AT(SHATTER))(inside, 1);
}
static BYTE *(*do_launch)(BYTE *, const float *, const float *, float, int, float) = game_launch;
static void (*do_crash)(const float *, const float *, float) = game_crash;

/* It's still there and not on its way out. Only looks at the object if the game still lists it. */
static int is_there(BYTE *object, int type, int car)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List **lists = scene ? *(List ***)(scene + 0x1c) : NULL, *all = lists && type >= 0 ? lists[type] : NULL;
    unsigned i;
    if (!car) return is_loose_piece(object);
    for (i = 0; all && i < all->count; i++) if (all->items[i] == object) return !(object[0x1c] & 8);
    return 0;
}

static int is_bomb(BYTE *object)
{
    int type = *(int *)(object + OBJECT_TYPE);
    return type == GLOBAL(int, TYPE_BOMB) || type == GLOBAL(int, TYPE_FAST_THROW);
}

static float size_of(BYTE *object)
{
    const float *box = box_of(object);
    return fmaxf(fmaxf(box[3] - box[0], box[4] - box[1]), box[5] - box[2]);
}

static int follow(BYTE *object, int car, int dropped)
{
    unsigned i = next_thrown++ % COUNT(thrown);
    memset(&thrown[i], 0, sizeof thrown[i]);
    thrown[i].piece = object;
    thrown[i].size = size_of(object);
    thrown[i].car = car;
    thrown[i].type = *(int *)(object + OBJECT_TYPE);
    thrown[i].dropped = dropped;
    memcpy(thrown[i].at, place_of(object), sizeof thrown[i].at);
    return i;
}

static BYTE *__attribute__((cdecl, force_align_arg_pointer)) my_launch(BYTE *object, const float *velocity, const float *spin, float time, int hard, float more)
{
    float fast[3], speed = sqrtf(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    BYTE *part;
    int k, car, mine;
    if (!in_free_mode() || !(speed > 1) || is_bomb(object)) return do_launch(object, velocity, spin, time, hard, more);
    car = !is_loose_piece(object);
    if (car && !is_there(object, *(int *)(object + OBJECT_TYPE), 1)) {
        mega->log("threw something else, %.0f m/s", speed);
        return do_launch(object, velocity, spin, time, hard, more);
    }
    for (k = 0; k < 3; k++) fast[k] = velocity[k] / speed * THROW_SPEED;
    part = do_launch(object, fast, spin, time, car ? hard : 1, more);
    if (object == pull.piece) pull.piece = NULL;
    if (!car && part && part == part_of(object, PART_LOOSE)) part[LOOSE_BREAKS] = 1;
    forget_throw(object);
    mine = follow(object, car, 0);
    for (k = 0; k < 3; k++) thrown[mine].speed[k] = fast[k] / 2;       /* so a wall right in front of him counts. It starts a moment late */
    thrown[mine].flying = 1;
    did(DID_THROWS, 1);
    mega->log("threw a %s, %.0f m big, %.0f m/s (the game's own %.0f)", car ? "car" : "building piece", size_of(object), THROW_SPEED, speed);
    return part;
}

/* A piece that he pulled and let go of does damage where it lands as well. */
static void follow_dropped(BYTE *piece, int car)
{
    unsigned i;
    for (i = 0; i < COUNT(thrown); i++) if (thrown[i].piece == piece) return;       /* he threw it */
    follow(piece, car, 1);
}

/* So does a car, once it stops floating. */
static struct { BYTE *car; int type; } held_car;
static void watch_held_car(BYTE *player)
{
    BYTE *car = *(BYTE **)(player + HELD_CAR);
    if (car && car != held_car.car && !is_bomb(car)) {
        forget_throw(car);
        held_car.car = car;
        held_car.type = *(int *)(car + OBJECT_TYPE);
    }
    if (!held_car.car || held_car.car == car) return;
    if (!is_there(held_car.car, held_car.type, 1)) held_car.car = NULL;
    else if (!part_of(held_car.car, PART_LIFTED)) { follow_dropped(held_car.car, 1); held_car.car = NULL; }
}

/* The middle button lets go of what floats at once, like a throw without a push. Letting go of the right button leaves it
 * floating for a while. */
static void fall(BYTE *player, BYTE *object, int car)
{
    static const float down[3] = {0, -1, 0}, still[3];
    BYTE *part = do_launch(object, down, still, 30, 1, 0);
    if (!car && part && part == part_of(object, PART_LOOSE)) part[LOOSE_BREAKS] = 1;
    *(DWORD *)(object + 0x10c) &= ~CAN_THROW;
    if (*(BYTE **)(player + HELD_CAR) == object) *(BYTE **)(player + HELD_CAR) = NULL;
    if (*(BYTE **)(player + CAN_THROW_THIS) == object) *(BYTE **)(player + CAN_THROW_THIS) = NULL;
    forget_throw(object);
    follow(object, car, 1);
    mega->log("dropped a %s, %.0f m big", car ? "car" : "building piece", size_of(object));
}

static void let_go(BYTE *player)
{
    static int was;
    int is = is_letting_go(), pressed = is && !was;
    was = is;
    if (!pressed) return;
    if (pull.last && is_loose_piece(pull.last) && part_of(pull.last, PART_LIFTED)) {
        fall(player, pull.last, 0);
        pull.piece = pull.last = NULL;
        pull.coming = 0;
        pull.wait = 1;
    } else if (held_car.car && is_there(held_car.car, held_car.type, 1) && part_of(held_car.car, PART_LIFTED)) {
        fall(player, held_car.car, 1);
        held_car.car = NULL;
        pull.wait = 1;
    }
}

/* How often each car has crashed. It counts on when he picks the car up again. */
#define WEAR_LASTS       120000         /* ms. After that another car may be at the same address */
static struct { BYTE *car; int crashes; DWORD seen; } wear[32];
static unsigned next_wear;
static int *wear_of(BYTE *car)
{
    unsigned i;
    for (i = 0; i < COUNT(wear); i++) if (wear[i].car == car) {
        if (GetTickCount() - wear[i].seen > WEAR_LASTS) wear[i].crashes = 0;
        wear[i].seen = GetTickCount();
        return &wear[i].crashes;
    }
    i = next_wear++ % COUNT(wear);
    wear[i].car = car;
    wear[i].seen = GetTickCount();
    wear[i].crashes = 0;
    return &wear[i].crashes;
}

/* The effect the game plays for a car that you shoot. The car goes away the way the game removes things. */
static void game_burst(BYTE *car, int type)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *all = (*(List ***)(scene + 0x1c))[type];
    float at[3];
    unsigned i;
    memcpy(at, place_of(car), sizeof at);
    play_effect("Explosion_Car", at, 1, 0, 0);
    for (i = 0; i < all->count; i++) if (all->items[i] == car) {
        car[0x1c] |= 8;
        ((char (__thiscall *)(BYTE *, int, unsigned))AT(0x873db0))(scene, type, i);
        return;
    }
}
static void (*do_burst)(BYTE *, int) = game_burst;

static void burst(BYTE *car, int type)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    if (player && *(BYTE **)(player + HELD_CAR) == car) *(BYTE **)(player + HELD_CAR) = NULL;
    if (player && *(BYTE **)(player + CAN_THROW_THIS) == car) *(BYTE **)(player + CAN_THROW_THIS) = NULL;
    if (held_car.car == car) held_car.car = NULL;
    mega->log("the car blew up after %d crashes", *wear_of(car));
    *wear_of(car) = 0;
    do_burst(car, type);
}

static void follow_thrown(float seconds)
{
    unsigned i;
    int k;
    for (i = 0; i < COUNT(thrown); i++) {
        float speed[3], was = 0, now = 0, left = 0, before = 0, still = 0, ball[4], inside[3];
        const float *at;
        int gone;
        if (!thrown[i].piece) continue;
        gone = !is_there(thrown[i].piece, thrown[i].type, thrown[i].car);
        thrown[i].seconds += seconds;
        thrown[i].since += seconds;
        thrown[i].quiet -= seconds;
        if (!gone && thrown[i].since < LOOK_EVERY) continue;
        at = gone ? thrown[i].at : place_of(thrown[i].piece);
        for (k = 0; k < 3; k++) {
            speed[k] = gone ? 0 : (at[k] - thrown[i].at[k]) / thrown[i].since;
            was += thrown[i].speed[k] * thrown[i].speed[k];
            now += speed[k] * speed[k];
            left += speed[k] * thrown[i].speed[k];
            before += thrown[i].older[k] * thrown[i].older[k];
            still += speed[k] * thrown[i].older[k];
        }
        /* a hit in the middle of a look only shows half, so the look before the last one counts too. Going faster is no hit */
        if (before > was && still < before * STOPPED) { memcpy(thrown[i].speed, thrown[i].older, sizeof thrown[i].speed); was = before; left = still; }
        was = sqrtf(was); now = sqrtf(now);
        if (thrown[i].seconds > THROW_LASTS) { thrown[i].piece = NULL; continue; }
        if (thrown[i].dropped && thrown[i].seconds < DROP_STARTS) {}
        else if (!thrown[i].flying) thrown[i].flying = now > (thrown[i].dropped ? 15 : THROW_SPEED / 3);
        else if (was > (thrown[i].dropped ? 15 : thrown[i].car ? 20 : 40) && now < THROW_SPEED * 3 && left < was * was * STOPPED && thrown[i].quiet <= 0) {
            float strength = fminf(was / FULL_CRASH, 1), reach = thrown[i].size / 2, on = gone ? reach + was * thrown[i].since : reach;
            for (k = 0; k < 3; k++) {
                ball[k] = at[k] + thrown[i].speed[k] / was * on;
                inside[k] = ball[k] + thrown[i].speed[k] / was * 5;     /* a little past the wall */
            }
            ball[3] = fminf(fmaxf((reach + 10) * (0.5f + strength / 2), thrown[i].dropped ? 10 : 25), 60);
            if (thrown[i].car) { ball[3] = CAR_CRASH * (0.5f + strength / 2); strength *= CAR_STRENGTH; }
            mega->log("the %s %s %s after %.1f s, from %.0f to %.0f m/s: a crash %.0f m wide, strength %.2f", thrown[i].dropped ? "dropped" : "thrown", thrown[i].car ? "car" : "piece", gone ? "broke" : "hit something", thrown[i].seconds, was, now, ball[3] * 2, strength);
            throwing = 1;
            do_crash(ball, was > 30 && !thrown[i].car ? inside : NULL, strength);
            throwing = 0;
            thrown[i].hits++;
            if (thrown[i].car && gone) *wear_of(thrown[i].piece) = 0;
            else if (thrown[i].car && ++*wear_of(thrown[i].piece) >= CAR_CRASHES) { burst(thrown[i].piece, thrown[i].type); thrown[i].piece = NULL; continue; }
            thrown[i].quiet = CRASH_GAP;
            memset(thrown[i].speed, 0, sizeof thrown[i].speed);
        }
        if (gone || (!thrown[i].car && thrown[i].hits >= CRASHES)) { thrown[i].piece = NULL; continue; }
        memcpy(thrown[i].older, thrown[i].speed, sizeof speed);
        memcpy(thrown[i].speed, speed, sizeof speed);
        memcpy(thrown[i].at, at, sizeof thrown[i].at);
        thrown[i].since = 0;
    }
}
static void forget_smoke(void);

static void stop_pulling(void)
{
    memset(thrown, 0, sizeof thrown);
    forget_smoke();
    memset(&held_car, 0, sizeof held_car);
    memset(wear, 0, sizeof wear);
    pull.piece = pull.last = NULL;
}

static int was_playing;
/* ------------------------------------------------------------ smoke
 * Whatever makes a hole in a building goes through one function of the game. The mod looks for what's left of the building at
 * the edge of the hole, and lets the game's own column of smoke rise there, without its fire. A city is a few big models, but
 * every triangle knows the number of its building. So when nothing of that building is left at the smoke, the smoke goes. */
#define CUT              0x730180       /* cdecl(middle and radius, float *, flags): 1 when it cut something */
#define FINDS_BUILDINGS  0x659c10       /* cdecl(middle and radius, 0): lists the building numbers there, */
#define FOUND_BUILDINGS  0xa8bb2c       /* here, as number << 8 | floor, */
#define LATEST_BUILDINGS 0xa8bb38       /* and also adds them to the latest 25 that were hit, for the game's own use */
#define TYPE_CITY        0xa88d34
#define TYPE_EFFECT      0xa97eec
#define SMOKE            "smoke_column"
#define SMOKES           24             /* more than this, and the oldest one goes */
#define SMOKES_EACH      3              /* for one hit */
#define SMOKE_LOOKS      0.05f          /* seconds; looks at one smoke each time */
#define SMOKE_FAR        1500.0f        /* the game doesn't keep the details of buildings that are far away */
typedef struct { BYTE *object; float at[3], reach; unsigned building; int moves; } Smoke;
static Smoke smokes[SMOKES];
/* Heat vision draws a line, sets the plane through it, and hits the middle of the line with a radius of 25 m. Only what the
 * plane cuts changes, so the smoke starts near the line. */
#define CUT_PLANE        0xa8bb50       /* unsigned: -1 when there's no plane */
#define SLICE_EDGE       10.0f
#define SLICE_REACH      25.0f
#define SLICE_SMOKE      15.0f          /* as much smoke as from a hole with this radius */
static struct { float ball[4], hole, wait; unsigned building; } hits[32];       /* a building's number, or 0 for any */
static float smoke_delay = 0.3f;        /* seconds: right after a cut the game is still changing the building, and lists nothing there */
static int hit_count, next_smoke, look_smoke;
static float smoke_wait;

/* The numbers of the buildings that have something inside this ball. */
static int game_buildings(const float *ball, unsigned *found, int most)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *city = scene ? objects(scene, TYPE_CITY) : NULL;
    unsigned kept[64], count = GLOBAL(unsigned, LATEST_BUILDINGS + 4), i, k;
    int n = 0;
    if (!city || !city->count || count > COUNT(kept)) return 0;
    if (count) memcpy(kept, GLOBAL(void *, LATEST_BUILDINGS), count * 4);
    ((char (__cdecl *)(const float *, int))AT(FINDS_BUILDINGS))(ball, 0);
    if (count) memcpy(GLOBAL(void *, LATEST_BUILDINGS), kept, count * 4);
    GLOBAL(unsigned, LATEST_BUILDINGS + 4) = count;
    for (i = 0; i < GLOBAL(unsigned, FOUND_BUILDINGS + 4) && n < most; i++) {
        unsigned number = GLOBAL(unsigned *, FOUND_BUILDINGS)[i] >> 8 & 0x7ffff;
        for (k = 0; k < (unsigned)n && found[k] != number; k++) {}
        if (k == (unsigned)n) found[n++] = number;
    }
    return n;
}

/* The wind blows the same way for all smoke, and another way each time the game starts. Every column of smoke gets one of a few
 * looks: a copy of the smoke's settings with other numbers in it. The puffs keep reading the settings of their own copy. */
#define COPY_PART        0x8d2c80       /* cdecl(part): a copy of the settings of one part of an effect, */
#define READY_PART       0x8a3dc0       /* thiscall(part): which has to be made ready like after loading */
#define PART_RADIUS      0x28           /* where the puffs start */
#define PART_FORCE       0x80
#define PART_FORCE_RANDOM 0x8c
#define PART_LIFE        0xd4
#define PART_OFTEN       0xf0
#define PART_COLOUR      0x11c
#define PART_ALPHA       0x138
#define PART_SIZE        0x14c
#define SMOKE_KINDS      8
#define WIND             3.5f           /* as strong as in the game */
static BYTE *smoke_kinds[SMOKE_KINDS], *smoke_model;
static float wind[2];                   /* x and z */
static int wind_blows;
static float calm[2][2];                /* what the game's own two parts had */

static float luck(float low, float high)
{
    static unsigned long long state;
    if (!state) { LARGE_INTEGER now; QueryPerformanceCounter(&now); state = (unsigned)now.QuadPart * 2654435761u ^ GetTickCount(); }
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return low + (high - low) * (float)(state >> 40) / 16777215.0f;
}

/* A curve that is one number, and one that goes from the first point to the last; the other points are multiplied. */
static void set_number(BYTE *part, int offset, float value)
{
    float *points = *(float **)(part + offset + 8);
    int i, count = *(int *)(part + offset + 12);
    *(float *)(part + offset) = value;
    for (i = 0; i < count; i++) points[i * 2 + 1] = value;
}
static void multiply_curve(BYTE *part, int offset, float first, float last)
{
    float *points = *(float **)(part + offset + 8);
    int i, count = *(int *)(part + offset + 12);
    *(float *)(part + offset) *= first;
    for (i = 0; i < count; i++) points[i * 2 + 1] *= i == count - 1 ? last : first;
}

static void set_wind(BYTE *part)
{
    ((float *)(part + PART_FORCE))[0] = wind[0];
    ((float *)(part + PART_FORCE))[2] = wind[1];
}

static void vary_smoke(BYTE *part)
{
    float *colour = (float *)(part + PART_COLOUR), *points = *(float **)(part + PART_COLOUR + 16), grey = luck(0.12f, 0.5f);
    int i, k, count = *(int *)(part + PART_COLOUR + 20);
    set_wind(part);
    ((float *)(part + PART_FORCE))[1] *= luck(0.7f, 1.35f);
    *(float *)(part + PART_FORCE_RANDOM) *= luck(0.7f, 1.8f);
    set_number(part, PART_RADIUS, luck(2, 4.5f));
    set_number(part, PART_LIFE, luck(32, 55));
    set_number(part, PART_OFTEN, luck(1.1f, 2.1f));
    multiply_curve(part, PART_ALPHA, luck(0.55f, 1), 0);
    multiply_curve(part, PART_SIZE, luck(0.75f, 1.3f), luck(0.65f, 1.3f));
    for (k = 0; k < 3; k++) {
        colour[k] = grey;
        for (i = 0; i < count; i++) points[i * 5 + 1 + k] = grey;
    }
}

static BYTE *game_copy_part(BYTE *part) { return ((BYTE *(__cdecl *)(BYTE *))AT(COPY_PART))(part); }
static void game_ready_part(BYTE *part) { ((void (__thiscall *)(BYTE *))AT(READY_PART))(part); }
static BYTE *(*do_copy_part)(BYTE *) = game_copy_part;
static void (*do_ready_part)(BYTE *) = game_ready_part;

static void start_wind(void)
{
    int i;
    if (!wind[0] && !wind[1]) {
        float way = luck(0, 6.2832f);
        wind[0] = cosf(way) * WIND;
        wind[1] = sinf(way) * WIND;
        mega->log("the wind blows to %.1f %.1f", wind[0], wind[1]);
    }
    for (i = 0; !wind_blows && i < 2; i++) {
        BYTE *part = get_part(SMOKE, 2, i, BITS);
        if (!part) return;
        calm[i][0] = ((float *)(part + PART_FORCE))[0];
        calm[i][1] = ((float *)(part + PART_FORCE))[2];
    }
    for (i = 0; !wind_blows && i < 2; i++) set_wind(get_part(SMOKE, 2, i, BITS));
    wind_blows = 1;
}
static void stop_wind(void)
{
    int i;
    for (i = 0; wind_blows && i < 2; i++) {
        BYTE *part = get_part(SMOKE, 2, i, BITS);
        if (!part) continue;
        ((float *)(part + PART_FORCE))[0] = calm[i][0];
        ((float *)(part + PART_FORCE))[2] = calm[i][1];
    }
    wind_blows = 0;
}

/* The settings for the next column. NULL: the game's own. */
static BYTE *smoke_kind(void)
{
    BYTE *model;
    int i;
    start_wind();
    model = get_part(SMOKE, 2, 1, BITS);
    if (!model) return NULL;
    if (model != smoke_model) {         /* the first time, or the game has loaded its effects again */
        memset(smoke_kinds, 0, sizeof smoke_kinds);
        smoke_model = model;
    }
    i = (int)luck(0, SMOKE_KINDS - 0.01f);
    if (!smoke_kinds[i] && (smoke_kinds[i] = do_copy_part(model))) {
        vary_smoke(smoke_kinds[i]);
        do_ready_part(smoke_kinds[i]);
    }
    return smoke_kinds[i];
}

static BYTE *game_smoke(const float *at, float size)
{
    BYTE *kind = smoke_kind(), *effect = NULL, *made, *own;
    ((char (__thiscall *)(BYTE **, const char *, int))AT(0x892a50))(&effect, SMOKE, 0);
    if (!kind || !effect) return start_effect(SMOKE, at, size, 2, 1);
    own = (*(BYTE ***)(effect + 0x20))[1];
    (*(BYTE ***)(effect + 0x20))[1] = kind;
    made = start_effect(SMOKE, at, size * luck(0.8f, 1.25f), 2, 1);
    (*(BYTE ***)(effect + 0x20))[1] = own;
    return made;
}

static void game_clear_smoke(BYTE *object)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *all = scene ? objects(scene, TYPE_EFFECT) : NULL;
    unsigned i;
    for (i = 0; all && i < all->count; i++) if (all->items[i] == object) {
        if (object[0x1c] & 8) return;
        object[0x1c] |= 8;
        ((char (__thiscall *)(BYTE *, int, unsigned))AT(0x873db0))(scene, GLOBAL(int, TYPE_EFFECT), i);
        return;
    }
}
static int (*do_buildings)(const float *, unsigned *, int) = game_buildings;
static BYTE *(*do_smoke)(const float *, float) = game_smoke;
static void (*do_clear_smoke)(BYTE *) = game_clear_smoke;

static int smoke_is_there(const Smoke *smoke)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *all = scene ? objects(scene, TYPE_EFFECT) : NULL;
    unsigned i;
    for (i = 0; all && i < all->count; i++) if (all->items[i] == smoke->object) return !(smoke->object[0x1c] & 8);
    return 0;
}

static int add_smoke(const float *at, float reach, unsigned building, float hole)
{
    Smoke *smoke;
    float size = hole / 15, apart_at_least = fmaxf(hole, 12);
    int i;
    for (i = 0; i < SMOKES; i++)
        if (smokes[i].object && smokes[i].building == building && apart(smokes[i].at, at) < apart_at_least) return 0;
    for (i = 0; i < SMOKES && smokes[i].object; i++) {}
    if (i == SMOKES) {
        i = next_smoke;
        if (smoke_is_there(&smokes[i])) do_clear_smoke(smokes[i].object);
    }
    next_smoke = (i + 1) % SMOKES;
    smoke = &smokes[i];
    if (!(smoke->object = do_smoke(at, size < 0.6f ? 0.6f : size > 2.5f ? 2.5f : size))) return 0;
    memcpy(smoke->at, at, sizeof smoke->at);
    smoke->reach = reach;
    smoke->building = building;
    smoke->moves = apart(place_of(smoke->object), at) < 1;      /* the game moves everything now and then, the smoke too */
    return 1;
}

static float smoke_chance = 0.5f;       /* not every damaged spot smokes */

static int has_building(const float *middle, float radius, unsigned building)
{
    unsigned found[64];
    float ball[4];
    int i, n;
    memcpy(ball, middle, 12);
    ball[3] = radius;
    n = do_buildings(ball, found, COUNT(found));
    for (i = 0; i < n; i++) if (found[i] == building) return 1;
    return 0;
}

/* Something of the building is in this ball. Makes the ball smaller around it, lower parts first. */
static void close_in(float *ball, unsigned building)
{
    static const float ways[][3] = {{0, -.5f, 0}, {0, 0, 0}, {.6f, 0, 0}, {-.6f, 0, 0}, {0, 0, .6f}, {0, 0, -.6f}, {0, .6f, 0}};
    int round, i, k;
    for (round = 0; round < 5 && ball[3] > 2.5f; round++) {
        for (i = 0; i < COUNT(ways); i++) {
            float at[3];
            for (k = 0; k < 3; k++) at[k] = ball[k] + ways[i][k] * ball[3];
            if (!has_building(at, ball[3] * 0.6f, building)) continue;
            memcpy(ball, at, sizeof at);
            ball[3] *= 0.6f;
            break;
        }
        if (i == COUNT(ways)) return;
    }
}

/* The edge of the hole: below first, because smoke from there rises through all of it, then around it, then above. */
static int smoke_from(const float *ball, float hole)
{
    static const float ways[][3] = {{0, -1, 0}, {.7f, -.7f, 0}, {-.7f, -.7f, 0}, {0, -.7f, .7f}, {0, -.7f, -.7f}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1},
        {.7f, 0, .7f}, {-.7f, 0, .7f}, {.7f, 0, -.7f}, {-.7f, 0, -.7f}, {.7f, .7f, 0}, {-.7f, .7f, 0}, {0, .7f, .7f}, {0, .7f, -.7f}, {0, 1, 0}};
    unsigned used[SMOKES_EACH], found[32];
    float whole[4];
    int i, k, m, n, made = 0;
    LARGE_INTEGER start, end, often;
    QueryPerformanceCounter(&start);
    memcpy(whole, ball, 12);
    whole[3] = ball[3] * 1.3f + 1;
    n = do_buildings(whole, found, COUNT(found));
    for (i = 0; n && i < COUNT(ways) && made < SMOKES_EACH; i++) {
        float edge[4];
        for (k = 0; k < 3; k++) edge[k] = ball[k] + ways[i][k] * ball[3];
        edge[3] = fmaxf(2, ball[3] * 0.4f);
        n = do_buildings(edge, found, COUNT(found));
        for (k = 0; k < n; k++) {
            for (m = 0; m < made && used[m] != found[k]; m++) {}
            if (m == made) break;
        }
        if (k == n) { n = 1; continue; }
        used[made++] = found[k];
        if (luck(0, 1) >= smoke_chance) { mega->log("no smoke from building %u this time", found[k]); continue; }
        close_in(edge, found[k]);
        if (add_smoke(edge, edge[3] * 1.3f + 1, found[k], hole)) mega->log("smoke from building %u, at %.0f %.0f %.0f, for %.0f m", found[k], edge[0], edge[1], edge[2], hole * 2);
    }
    QueryPerformanceCounter(&end);
    QueryPerformanceFrequency(&often);
    mega->log("%s around the hit at %.0f %.0f %.0f, %.0f m wide (%.1f ms)", made ? "buildings are left" : "no building is left", ball[0], ball[1], ball[2],
              ball[3] * 2, (end.QuadPart - start.QuadPart) * 1000.0 / often.QuadPart);
    return made;
}

/* He flew through this building. A house is gone then, but from a bigger one the nearest part smokes. */
static void smoke_from_tunnel(const float *at, unsigned building, float hole)
{
    static const float wide[] = {1.4f, 2, 3, 4.5f};
    float ball[4];
    int i;
    memcpy(ball, at, 12);
    for (i = 0; i < COUNT(wide); i++) if (has_building(at, ball[3] = hole * wide[i], building)) break;
    if (i == COUNT(wide)) { mega->log("nothing is left of building %u after he flew through", building); return; }
    if (luck(0, 1) >= smoke_chance) { mega->log("no smoke from building %u this time", building); return; }
    close_in(ball, building);
    if (add_smoke(ball, ball[3] * 1.3f + 1, building, hole)) mega->log("smoke from building %u, at %.0f %.0f %.0f, %.0f m from where he flew through", building, ball[0], ball[1], ball[2], apart(ball, at));
}

static void run_smoke(const float *player_at, float seconds)
{
    unsigned found[32];
    Smoke *smoke = NULL;
    float ball[4];
    int i, n;
    for (i = 0; i < hit_count; i++) hits[i].wait -= seconds;
    if (hit_count && hits[0].wait <= 0) {
        float hole = hits[0].hole;
        unsigned building = hits[0].building;
        memcpy(ball, hits[0].ball, sizeof ball);
        hit_count--;
        memmove(hits, hits + 1, hit_count * sizeof hits[0]);
        if (building) smoke_from_tunnel(ball, building, hole);
        else if (!smoke_from(ball, hole) && ball[3] == SLICE_EDGE) { ball[3] = SLICE_REACH; smoke_from(ball, hole); }
    }
    smoke_wait += seconds;
    if (smoke_wait < SMOKE_LOOKS) return;
    smoke_wait = 0;
    for (i = 0; i < SMOKES && !smoke; i++) { look_smoke = (look_smoke + 1) % SMOKES; if (smokes[look_smoke].object) smoke = &smokes[look_smoke]; }
    if (!smoke) return;
    if (!smoke_is_there(smoke)) { smoke->object = NULL; return; }
    if (smoke->moves) memcpy(smoke->at, place_of(smoke->object), sizeof smoke->at);
    if (apart(smoke->at, player_at) > SMOKE_FAR) return;
    memcpy(ball, smoke->at, sizeof smoke->at);
    ball[3] = smoke->reach;
    n = do_buildings(ball, found, COUNT(found));
    for (i = 0; i < n; i++) if (found[i] == smoke->building) return;
    if (n == COUNT(found)) return;
    mega->log("nothing of building %u is left there, its smoke goes", smoke->building);
    do_clear_smoke(smoke->object);
    smoke->object = NULL;
}

/* A megaton flattens a city without cutting anything, and the game keeps its buildings in its lists. So the mod counts the ones
 * around it itself, from the middle out, a square each frame. That's about as fast as the blast goes. */
#define FLAT_SQUARE      450.0f         /* m */
#define FLAT_RINGS       5              /* squares, each way. It goes further than that, but it's fair to count this much */
static struct { float at[3]; int next, going; DWORD seen[0x80000 / 32]; } flat;
static void flatten(const float *at)
{
    memcpy(flat.at, at, sizeof flat.at);
    flat.next = 0;
    flat.going = 1;
}
/* The squares go round and round: 0 is the middle, then the 8 around it. */
static void square_at(int n, int *x, int *z)
{
    int ring = 0, side, along;
    while (n >= (2 * ring + 1) * (2 * ring + 1)) ring++;
    if (!ring) { *x = *z = 0; return; }
    n -= (2 * ring - 1) * (2 * ring - 1);
    side = n / (2 * ring);
    along = n % (2 * ring) - ring;
    *x = side == 0 ? along : side == 1 ? ring : side == 2 ? -along : -ring;
    *z = side == 0 ? -ring : side == 1 ? along : side == 2 ? ring : -along;
}
static void run_flat(void)
{
    static unsigned found[1024];
    float ball[4] = {flat.at[0], 1, flat.at[2], FLAT_SQUARE * 0.72f};
    int x, z, i, n, fresh = 0;
    if (!flat.going) return;
    square_at(flat.next, &x, &z);
    ball[0] += x * FLAT_SQUARE;
    ball[2] += z * FLAT_SQUARE;
    n = do_buildings(ball, found, COUNT(found));
    for (i = 0; i < n; i++) {
        unsigned b = found[i] & 0x7ffff;
        if (flat.seen[b / 32] >> b % 32 & 1) continue;
        flat.seen[b / 32] |= 1u << b % 32;
        fresh++;
    }
    did(DID_HOUSES, fresh);
    if (++flat.next < (2 * FLAT_RINGS + 1) * (2 * FLAT_RINGS + 1)) return;
    flat.going = 0;
    mega->log("the megaton flattened buildings, %.0f destroyed now", done[DID_HOUSES]);
}

static void forget_smoke(void)
{
    memset(smokes, 0, sizeof smokes);
    hit_count = 0;
    memset(&flat, 0, sizeof flat);          /* the next city */
    city_gone = 0;
    stop_wind();
}

static int worm_did_it(const float *at);
/* Gives back 1 when it's new. */
static int note_hit_on(const float *at, float radius, float hole, unsigned building)
{
    int i;
    if (!was_playing) return 0;
    for (i = 0; i < hit_count; i++) {
        if (hits[i].building != building) continue;
        if (building || (hits[i].ball[3] == radius && apart(hits[i].ball, at) < radius)) return 0;
    }
    if (hit_count == COUNT(hits)) { hit_count--; memmove(hits, hits + 1, hit_count * sizeof hits[0]); }
    memcpy(hits[hit_count].ball, at, 12);
    hits[hit_count].ball[3] = radius;
    hits[hit_count].building = building;
    hits[hit_count].wait = smoke_delay;
    hits[hit_count++].hole = hole;
    if (!worm_did_it(at)) earn(HIT_BUILDING);
    return 1;
}
static void note_hit(const float *at, float radius, float hole) { note_hit_on(at, radius, hole, 0); }

static char (__cdecl *real_cut)(const float *, float *, int);
static char __cdecl my_cut(const float *ball, float *strength, int flags)
{
    float copy[4];
    char cut;
    memcpy(copy, ball, sizeof copy);
    cut = real_cut(ball, strength, flags);
    if (cut && GLOBAL(unsigned, CUT_PLANE) != 0xffffffff) note_hit(copy, SLICE_EDGE, SLICE_SMOKE);
    else if (cut && copy[3] > 0.5f) note_hit(copy, copy[3], copy[3]);
    return cut;
}

static int change_call(DWORD where, DWORD from, void *to);
/* Where enemies break buildings by themselves: that's their work and not his, so it earns nothing. */
static const DWORD enemy_hits[] = {0x7490e3, 0x749b82, 0x74a876, 0x74b253, 0x74be95, 0x74d97c, 0x74ec18, 0x7517fb, 0x752837, 0x752f80, 0x75665d, 0x756a6e, 0x759561, 0x77c22a};
#define ENEMY_TOUCHES    0x74a8e2       /* one more, which uses a shorter way in */
#define TOUCH_DAMAGE     0x743900       /* cdecl(middle and radius, what it is, flags) */
static void (__cdecl *real_damage)(const char *, const float *, float, float, int, const float *);
static void (__cdecl *real_touch_damage)(DWORD, DWORD, DWORD);
static void __cdecl my_enemy_damage(const char *note, const float *ball, float force, float more, int flags, const float *way)
{
    quiet++;
    real_damage(note, ball, force, more, flags, way);
    quiet--;
}
static void __cdecl my_enemy_touch(DWORD a, DWORD b, DWORD c)
{
    quiet++;
    real_touch_damage(a, b, c);
    quiet--;
}
static int connect_enemy_hits(void)
{
    int i, all;
    real_damage = (void *)AT(DAMAGE);
    real_touch_damage = (void *)AT(TOUCH_DAMAGE);
    all = change_call(ENEMY_TOUCHES, TOUCH_DAMAGE, my_enemy_touch);
    for (i = 0; i < COUNT(enemy_hits); i++) all &= change_call(enemy_hits[i], DAMAGE, my_enemy_damage);
    return all;
}

/* Everything that cuts a building in two, heat vision too, goes through this one. What's left stands right below the cut.
 * It gives back two models: the piece that came off, and the rest that comes off with it. */
#define SLICE            0x72c560       /* cdecl(middle and radius, model *, matrix, model *, flags) */
static const DWORD slices[] = {0x73c925, 0x73cc29, 0x73dfa6, 0x740da5, 0x746bab};
static int (__cdecl *real_slice)(const float *, BYTE **, void *, BYTE **, int);
static int __cdecl my_slice(const float *ball, BYTE **piece, void *matrix, BYTE **rest, int flags)
{
    static float last[3];
    static DWORD last_time;
    float copy[3];
    int answer;
    memcpy(copy, ball, sizeof copy);
    answer = real_slice(ball, piece, matrix, rest, flags);
    if ((*piece && *(int *)(*piece + 0x20)) || (*rest && *(int *)(*rest + 0x20))) {
        if (GetTickCount() - last_time > 500 || apart(last, copy) > SLICE_EDGE) {
            note_hit(copy, SLICE_EDGE, SLICE_SMOKE);
            memcpy(last, copy, sizeof last);
            last_time = GetTickCount();
        }
    }
    return answer;
}

/* ------------------------------------------------------ flying through buildings
 * The game's dash breaks a building along a line, but after that he has to wait half a second and hits the next wall. When he
 * flies fast, the mod looks for buildings on his way and breaks them the same way before he gets there. So he keeps his speed. */
#define BREAK_LINE       0x759600       /* cdecl(note, from and to and radius, strength, 1, flags, vector) */
#define FAST             150.0f         /* m/s */
#define TOO_FAST         20000.0f       /* that's a trip, not flying */
#define TUNNEL           9.0f           /* radius of the hole, */
#define TUNNEL_LOOK      5.0f           /* and of what has to be free */
#define TUNNEL_STEP      8.0f
#define TUNNEL_MOST      160.0f
#define TUNNEL_WAIT      0.03f
#define NO_BUILDINGS     2000.0f        /* m up: the tallest building is 828 */
#define BUILDING_BLAST   "model_explosion_test"     /* what the game plays, with sound, where a blast hits a building */
#define BLAST_SIZE       2.0f
#define BLASTS_AT_ONCE   3
static struct { float at[3], speed[3], wait, broke[3], since; int known, stops; } flight;
static int tunnels, house_blasts;

static void game_break_line(const float *line)
{
    static const float none[3];
    ((void (__cdecl *)(const char *, const float *, float, float, int, const float *))AT(BREAK_LINE))("Villain Sandbox", line, 0, 1, 0x480, none);
}
static void (*do_break_line)(const float *) = game_break_line;

/* The game's checks whether he touches something: they change his place and his way, and give back 1. The holes aren't always
 * wide enough, above all in a curve, and pieces fly around. So while he flies through buildings, only the ground and enemies stop him. */
#define TOUCHES_SCENE    0x4c9130       /* cdecl, 12 values: place *, way *, ... */
#define TOUCHES_MESH     0x4beee0       /* the same */
#define TOUCHES_OBJECT   0x4bf730       /* the same, and [10] is in the object at 0x144 */
#define BUMP_LOOK        60.0f          /* m: in one frame he flies up to 40 m, and a bump is up to 60 m */
#define THROUGH_FOR      0.6f           /* seconds after the last hole, or as long as a building is near */
static int change_call(DWORD where, DWORD from, void *to);
typedef struct { DWORD v[12]; } Touch;
static int halves_going;               /* of enemies, below */
typedef int (__cdecl *TouchFn)(Touch);
static TouchFn real_touch[3];
static int bumps, touches, turns;

/* The check tests every triangle of every piece of a broken planet, which took 40 to 200 ms a frame: he doesn't need that, so
 * he flies through them. [10] is the list of the types he can bump into, and this gives a copy without the pieces. */
static List *without_pieces(List *types)
{
    static void *kept[64];
    static List fewer;
    unsigned i, n = 0;
    if (!(chunks_going() || halves_going || (props.count && props.time < 60)) || !types || types->count > COUNT(kept)) return types;
    for (i = 0; i < types->count; i++) if ((int)(size_t)types->items[i] != GLOBAL(int, TYPE_PIECE)) kept[n++] = types->items[i];
    fewer.items = (void *)kept;
    fewer.count = n;
    return &fewer;
}

static int touch(int which, Touch t)
{
    float *at = (float *)t.v[0], *way = (float *)t.v[1], before[6], push[3], ball[4], size;
    const char *why = NULL;
    unsigned found[8];
    int i, hit;
    memcpy(before, at, 12);
    memcpy(before + 3, way, 12);
    if (!which) t.v[10] = (DWORD)(size_t)without_pieces((List *)(size_t)t.v[10]);
    hit = real_touch[which](t) & 0xff;
    if (!hit || flight.known < 2 || !was_playing) return hit;
    if (sqrtf(dot(flight.speed, flight.speed)) < FAST * 0.7f) return hit;
    for (i = 0; i < 3; i++) push[i] = at[i] - before[i] + way[i] - before[3 + i];
    size = sqrtf(dot(push, push));
    memcpy(ball, flight.at, 12);
    ball[3] = BUMP_LOOK;
    if (which == 2 && *(int *)(t.v[10] - 0x144 + 0x14) == GLOBAL(int, TYPE_UFO)) why = "an enemy";
    else if (push[1] > size * 0.7f) why = "the ground";
    else if ((!tunnels || flight.since > THROUGH_FOR) && !do_buildings(ball, found, COUNT(found))) why = "no building near";
    if (why) {
        if (touches++ < 100) mega->log("he touched something (%s), it pushed %.2f %.2f %.2f", why, push[0], push[1], push[2]);
        return hit;
    }
    memcpy(at, before, 12);
    memcpy(way, before + 3, 12);
    if (bumps++ < 100) mega->log("no bump against %s, it pushed %.2f %.2f %.2f", which == 2 ? "an object" : which ? "a model" : "a building", push[0], push[1], push[2]);
    return 0;
}
static int __cdecl __attribute__((force_align_arg_pointer)) touch_scene(Touch t) { return touch(0, t); }
static int __cdecl __attribute__((force_align_arg_pointer)) touch_mesh(Touch t) { return touch(1, t); }
static int __cdecl __attribute__((force_align_arg_pointer)) touch_object(Touch t) { return touch(2, t); }

/* Every frame the game also looks for the nearest thing around the player, triangle by triangle. The pieces don't count there either. */
#define LOOKS_AROUND     0x455a50
typedef char (__attribute__((thiscall)) *LookFn)(BYTE *scene, const float *ball, List *types, void *found, DWORD how, DWORD last);
static LookFn real_look;
static char __attribute__((fastcall, force_align_arg_pointer)) look_around(BYTE *scene, void *unused, const float *ball, List *types, void *found, DWORD how, DWORD last)
{
    (void)unused;
    return real_look(scene, ball, without_pieces(types), found, how, last);
}

/* When two loose things touch in more than 4 spots, the game's physics choose which of the 4 they kept makes room. With numbers
 * that aren't numbers in it they choose number -1, look in front of the list, and that can crash the game. Number 0 is what
 * they'd use for the rest anyway. */
#define CHOOSES_SPOT     0x96b5a0       /* thiscall(list, the new one) */
static int (__attribute__((thiscall)) *real_choose)(void *, const void *);
static int __attribute__((fastcall, force_align_arg_pointer)) choose_spot(void *list, void *unused, const void *spot)
{
    int chosen = real_choose(list, spot);
    static int told;
    (void)unused;
    if (chosen >= 0) return chosen;
    if (!told) { told = 1; mega->log("stopped a crash in the game's physics"); }
    return 0;
}

/* The game's cars look which buildings and roads are around them. While another city is loading, what they find can be from the old
 * one, with a number that the new one doesn't have. The game would crash on that. It gets a kind of thing the car isn't looking
 * for, and leaves it out. */
#define THING_NUMBER     0x44a680       /* thiscall(city, number, which list) */
#define THING_KIND       0x15
typedef BYTE *(__attribute__((thiscall)) *ThingFn)(void *, unsigned, int *);
static ThingFn real_thing;
static BYTE *not_wanted(const BYTE *types)              /* types: a bit for each kind it looks for, and how many kinds there are */
{
    static BYTE thing[64];
    const DWORD *bits = *(const DWORD **)(types + 0x278);
    unsigned k, count = *(unsigned *)(types + 0x284);
    for (k = 0; k < 255 && k < count && (bits[k / 32] >> k % 32 & 1); k++) {}
    thing[THING_KIND] = (BYTE)k;
    return thing;
}
static BYTE *__attribute__((thiscall, force_align_arg_pointer, noinline)) find_thing(void *city, unsigned number, int *list)
{
    BYTE *thing = real_thing(city, number, list);
    static int said;
    if (thing) return thing;
    if (!said) { said = 1; mega->log("stopped a crash of a car in a city that's still loading"); }
    return not_wanted(*(BYTE **)((BYTE *)list - 0x30 + 0x20));     /* both are in the caller's own memory: the list at 0x30, the types at 0x20 */
}

/* Holes in buildings are filled in again when he's far away. After a trip that is done with the
   numbers of the last city, and one that the new city doesn't have crashed the game. */
#define FILL_HOLE        0x628720       /* thiscall(city, number) */
#define FILLS_HOLE       0x62b3e3
static void __attribute__((thiscall, force_align_arg_pointer, noinline)) fill_hole(void *city, unsigned number)
{
    int list;
    static int said;
    if (real_thing(city, number, &list)) ((void (__attribute__((thiscall)) *)(void *, unsigned))AT(FILL_HOLE))(city, number);
    else if (!said) { said = 1; mega->log("stopped a crash of a hole from the last city"); }
}

static void connect_touch(void)
{
    real_thing = (ThingFn)AT(THING_NUMBER);
    if (!change_call(FILLS_HOLE, FILL_HOLE, fill_hole)) mega->log("a hole from the last city can still crash the game");
    if (!change_call(0x47bcd3, THING_NUMBER, find_thing)) mega->log("a car can still crash the game when the city changes");
    *(void **)&real_choose = AT(CHOOSES_SPOT);
    if (!change_call(0x96bac7, CHOOSES_SPOT, choose_spot)) mega->log("the game's physics can still crash");
    real_look = (LookFn)AT(LOOKS_AROUND);
    if (!change_call(0x5be119, LOOKS_AROUND, look_around)) mega->log("the game can be slow near the pieces of a planet");
    real_touch[0] = (TouchFn)AT(TOUCHES_SCENE);
    real_touch[1] = (TouchFn)AT(TOUCHES_MESH);
    real_touch[2] = (TouchFn)AT(TOUCHES_OBJECT);
    if (!change_call(0x5ba854, TOUCHES_SCENE, touch_scene) || !change_call(0x5baa86, TOUCHES_SCENE, touch_scene) || !change_call(0x5bab7a, TOUCHES_MESH, touch_mesh)
        || !change_call(0x5bb4da, TOUCHES_MESH, touch_mesh) || !change_call(0x5bb466, TOUCHES_OBJECT, touch_object)) mega->log("buildings can bump him while he flies through");
}

static void fly_through(const float *at, float seconds)
{
    static float before[3];
    float way[3], step[3], line[7], ahead, fast, along, first = -1, last = 0;
    float spots[8][3];
    unsigned found[8], numbers[8];
    int i, k, n, hit = 0;
    if (!(seconds > 0)) return;
    if (!was_playing) { flight.known = 0; return; }
    for (i = 0; i < 3; i++) {
        float now = (at[i] - flight.at[i]) / seconds;
        step[i] = now;
        way[i] = flight.speed[i] = flight.known > 1 ? flight.speed[i] * 0.5f + now * 0.5f : now;
        flight.at[i] = at[i];
    }
    fast = sqrtf(dot(way, way));
    if (!flight.known || fast > TOO_FAST) { flight.known = 1; memset(flight.speed, 0, sizeof flight.speed); return; }
    flight.known = 2;
    flight.wait -= seconds;
    flight.since += seconds;
    if (tunnels && flight.since < 1 && fast > FAST && sqrtf(dot(step, step)) < fast * 0.3f && flight.stops++ < 50) mega->log("the building stopped him, from %.0f to %.0f m/s", fast * 2, sqrtf(dot(step, step)));
    if (sqrtf(dot(before, before)) > FAST && sqrtf(dot(step, step)) > FAST / 2 && dot(before, step) < 0.8f * sqrtf(dot(before, before) * dot(step, step)) && turns++ < 100)
        mega->log("a sharp turn at %.0f %.0f %.0f, from %.0f %.0f %.0f to %.0f %.0f %.0f m/s", at[0], at[1], at[2], before[0], before[1], before[2], step[0], step[1], step[2]);
    memcpy(before, step, sizeof before);
    if (fast < FAST || !may_smash() || flight.wait > 0 || at[1] > NO_BUILDINGS || !make_unit(way)) return;
    flight.wait = TUNNEL_WAIT;
    ahead = fmaxf(fast * 0.12f, 3 * fast * seconds) + TUNNEL;
    if (ahead > TUNNEL_MOST) ahead = TUNNEL_MOST;
    for (along = 0; along < ahead + TUNNEL_STEP; along += TUNNEL_STEP) {
        float ball[4];
        for (i = 0; i < 3; i++) ball[i] = at[i] + way[i] * along;
        ball[3] = TUNNEL_LOOK;
        if (!(n = do_buildings(ball, found, COUNT(found)))) continue;
        while (n-- > 0) {
            for (k = 0; k < hit && numbers[k] != found[n]; k++) {}
            if (k < hit || hit == COUNT(numbers)) continue;
            numbers[hit] = found[n];
            memcpy(spots[hit++], ball, sizeof spots[0]);
        }
        if (first < 0) first = along;
        last = along;
    }
    if (first < 0) return;
    for (i = 0; i < 3; i++) {
        line[i] = at[i] + way[i] * first;
        line[3 + i] = at[i] + way[i] * (last + TUNNEL_STEP);
    }
    line[6] = TUNNEL;
    if (tunnels++ < 200) mega->log("flying through a building at %.0f m/s, %.0f to %.0f m ahead", fast, first, last);
    if (tunnels > 1 && flight.since < 0.5f && apart(line, flight.broke) < TUNNEL_STEP) {     /* it's still there, so make a hole like a hit does */
        float ball[4] = {line[0], line[1], line[2], TUNNEL};
        do_crash(ball, NULL, 0.3f);
        if (tunnels < 200) mega->log("it was still there, so it got a hole");
    } else do_break_line(line);
    memcpy(flight.broke, line, sizeof flight.broke);
    flight.since = 0;
    for (i = k = 0; i < hit; i++) {         /* the nearest first */
        if (!note_hit_on(spots[i], TUNNEL, TUNNEL, numbers[i])) continue;
        did(DID_FLOWN, 1);
        if (k++ >= BLASTS_AT_ONCE) continue;
        do_play(BUILDING_BLAST, spots[i], BLAST_SIZE, 0, 0);
        if (house_blasts++ < 20) mega->log("building %u explodes where he flies in", numbers[i]);
    }
}

/* ---- what a heavy thing does where it lands: the view shakes, earth flies up, and there's a crater */
#define VIEW_SHAKES      0xf2c          /* CPlayer: two of these, for up and sideways. How far, then two for how it moves, and at +0x14 whether it does */
#define VIEW_SHAKES_TOO  0xf60
#define SHAKE_MOST       0.09f          /* the game's own strongest is about 0.02 to 0.04 */
#define EARTH_FLIES      "explosion_terrain"    /* with a yellow light, so only one */
#define DUST_FLIES       "debris_expansive"     /* a dark cloud, about 100 m for each size of 1 */
#define PITS             8
#define PIT_ROUND        56
#define PIT_RINGS        9
#define PIT_FLATTENS     0.05f          /* s between the places where it flattens what stands there */
#define PIT_GROWS        0.45f          /* s */
#define PIT_LASTS        90.0f          /* s, then it sinks away in PIT_SINKS */
#define PIT_SINKS        4.0f
#define PIT_LEAST        12.0f          /* m */
#define PIT_HIGH         0.13f          /* of how wide it is, and at most PIT_HIGHEST */
#define PIT_HIGHEST      50.0f          /* m */
static struct { BYTE *object; float at[3], seconds, wide, wait; int flat, all; } pits[PITS];
static BYTE *pits_scene, *pit_look;
#define NEXT_CHILD       0x184
#define FIRST_CHILD      0x180
#define HEIGHT_AT        0x464fc0       /* cdecl(place): meters above the ground */
static float game_height(const float *at) { return ((float (__cdecl *)(const float *))AT(HEIGHT_AT))(at); }
static float (*do_height)(const float *) = game_height;

static void shake_view(BYTE *player, float far_)
{
    static const int two[2] = {VIEW_SHAKES, VIEW_SHAKES_TOO};
    int i;
    if (!player || !(far_ > 0.001f)) return;
    if (GLOBAL(BYTE *, GAME)[0x1880]) far_ *= 0.25f;         /* it makes you sick in VR */
    far_ = fminf(far_, SHAKE_MOST);
    for (i = 0; i < 2; i++) {
        float *v = (float *)(player + two[i]);
        v[0] = fmaxf(v[0], far_);
        v[1] = v[0] * v[0] * 0.04f;
        v[2] = fmaxf(v[2], v[0] * 0.1f);
        ((BYTE *)v)[0x14] = 1;
    }
}
/* How much of it he feels: bigger, faster and closer is more. */
static float shake_of(float wide, float fast, float away) { return SHAKE_MOST * sqrtf(fminf(wide / 300, 1)) * fminf(fast / 70, 1) / (1 + away / (wide * 4 + 100)); }

/* A wall of earth around a flat middle, 1 wide and 1 high, with lumps. The ground can't have a real hole in the middle of a city. */
static int make_pit(Heap *heap, float wide)
{
    static const float out[PIT_RINGS] = {0, 0.35f, 0.6f, 0.75f, 0.86f, 0.95f, 1.06f, 1.22f, 1.45f}, high[PIT_RINGS] = {0.03f, 0.04f, 0.16f, 0.5f, 0.92f, 1, 0.62f, 0.22f, -0.12f};
    static float at[PIT_RINGS][PIT_ROUND][3];
    float lump[PIT_ROUND];
    int i, j, k, n;
    for (i = 0; i < PIT_ROUND; i++) lump[i] = chance(0.55f, 1.35f);
    for (j = 0; j < PIT_RINGS; j++) for (i = 0; i < PIT_ROUND; i++) {
        float turn = (i + chance(-0.3f, 0.3f) * (j > 1)) * 6.2831853f / PIT_ROUND, o = out[j] * (j > 1 ? chance(0.95f, 1.05f) * (0.9f + 0.1f * lump[i]) : 1);
        at[j][i][0] = cosf(turn) * o;
        at[j][i][2] = sinf(turn) * o;
        at[j][i][1] = high[j] * (j > 1 && j < PIT_RINGS - 1 ? (lump[i] + lump[(i + 1) % PIT_ROUND]) / 2 * chance(0.85f, 1.15f) : 1);
    }
    for (j = 0; j + 1 < PIT_RINGS; j++) for (i = 0; i < PIT_ROUND; i++) {
        const float *q[4] = {at[j][i], at[j][(i + 1) % PIT_ROUND], at[j + 1][(i + 1) % PIT_ROUND], at[j + 1][i]};
        static const int side[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (n = j ? 0 : 1; n < 2; n++) {
            Corner c[3];
            float a[3], b[3], face[3];
            memset(c, 0, sizeof c);
            for (k = 0; k < 3; k++) { a[k] = q[side[n][1]][k] - q[side[n][0]][k]; b[k] = q[side[n][2]][k] - q[side[n][0]][k]; }
            a[1] *= PIT_HIGH; b[1] *= PIT_HIGH;
            cross(face, a, b);
            if (!make_unit(face)) continue;
            if (face[1] < 0) for (k = 0; k < 3; k++) face[k] = -face[k];
            for (k = 0; k < 3; k++) {
                memcpy(c[k].at, q[side[n][k]], 12);
                memcpy(c[k].face, face, 12);
                c[k].uv[0] = c[k].at[0] * wide / 40; c[k].uv[1] = c[k].at[2] * wide / 40;
            }
            if (!put_triangle(heap, &c[0], &c[1], &c[2]) || !put_triangle(heap, &c[0], &c[2], &c[1])) return 0;      /* seen from both sides */
        }
    }
    return 1;
}
static BYTE *new_pit(BYTE *like, float wide)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    BYTE *model = NULL, *object = NULL;
    Heap heap = {0};
    float middle[3];
    if (!pit_look && (pit_look = copy_look("rocks", "VillainPit"))) colour_look(pit_look, 0.85f, 0.68f, 0.54f, 1);
    if (!pit_look || !like || !make_pit(&heap, wide)) { drop_heap(&heap); return NULL; }
    step_in(step, pits_scene);
    ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(&model, (const char *)AT(0xa5c66b));
    if (model) { weld(&heap); add_to_model(&model, &heap, pit_look, like, 0, NULL); }
    drop_heap(&heap);
    if (model && model_size(model, middle)) { finish_shape(&model, 0); object = new_city_object(&model); }
    if (model) drop_model(&model);
    step_out(step);
    return object;
}
static BYTE *(*do_new_pit)(BYTE *, float) = new_pit;

static void drop_pit(int i, int there)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    if (there && pits[i].object) { step_in(step, pits_scene); remove_piece(pits_scene, pits[i].object); step_out(step); }
    pits[i].object = NULL;
}

/* A model that hangs somewhere on this object: the crater is made the way that one is. */
static BYTE *some_model(BYTE *object, int deep)
{
    BYTE *model = *(BYTE **)(object + 0x110), *child;
    int many = 0;
    if (model && *(float **)(model + 0x1c) && *(unsigned *)(model + 0x20)) return model;
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) if ((model = some_model(child, deep + 1))) return model;
    return NULL;
}

/* Something so many metres wide (from its middle) comes down here. */
static void land_hard(BYTE *player, BYTE *object, const float *where, float wide, float fast)
{
    float at[3] = {where[0], where[1] - do_height(where), where[2]}, spot[3], start = chance(0, 6.28f);
    int i, k, n = 0;
    if (!player) return;
    shake_view(player, shake_of(wide, fast, apart((float *)(player + 0x194), at)));
    do_play(EARTH_FLIES, at, fminf(fmaxf(wide / 150, 0.2f), 1.5f), 0, 0);
    do_play(DUST_FLIES, at, fminf(fmaxf(wide / 100, 0.15f), 3), 0, 0);
    if (wide < PIT_LEAST) return;
    n = wide > 200 ? 12 : 7;
    for (i = 0; i < n; i++) {
        float turn = start + i * 6.2831853f / n;
        spot[0] = at[0] + cosf(turn) * wide; spot[1] = at[1]; spot[2] = at[2] + sinf(turn) * wide;
        do_play(DUST_FLIES, spot, fminf(fmaxf(wide / 100, 0.15f), 5), 0, 0);
    }
    n = 0;
    if (pits_scene != *(BYTE **)(player + 0x610)) { for (i = 0; i < PITS; i++) pits[i].object = NULL; pits_scene = *(BYTE **)(player + 0x610); }
    for (i = 0; i < PITS; i++) {
        if (!pits[i].object) { n = i; break; }
        if (pits[i].seconds > pits[n].seconds) n = i;
    }
    drop_pit(n, 1);
    if (!(pits[n].object = do_new_pit(object ? some_model(object, 0) : NULL, wide))) { mega->log("no crater"); return; }
    mega->log("a crater of %.0f m at %.0f %.0f %.0f", wide * 2, at[0], at[1], at[2]);
    for (k = 0; k < 3; k++) pits[n].at[k] = at[k];
    pits[n].seconds = pits[n].wait = 0;
    pits[n].flat = 0;
    pits[n].all = (int)fminf(wide * wide / 1400 + 1, 70);
    pits[n].wide = wide;
}

static void run_pits(BYTE *player, float seconds)
{
    List *pieces = NULL;
    unsigned j;
    int i;
    for (i = 0; i < PITS; i++) {
        float __attribute__((aligned(16))) m[16] = {0};
        float grown, high;
        if (!pits[i].object) continue;
        if (*(BYTE **)(player + 0x610) != pits_scene) { pits[i].object = NULL; continue; }
        if (!pieces) pieces = objects(pits_scene, TYPE_PIECE);
        for (j = 0; pieces && j < pieces->count && pieces->items[j] != pits[i].object; j++) {}
        pits[i].seconds += seconds;
        if (!pieces || j == pieces->count) { if (pits[i].seconds > 0.3f) pits[i].object = NULL; continue; }     /* a new one is only listed in the next frame */
        if (pits[i].seconds > PIT_LASTS + PIT_SINKS) { drop_pit(i, 1); pieces = NULL; continue; }
        if (pits[i].flat < pits[i].all && (pits[i].wait -= seconds) <= 0) {        /* from the middle out */
            float turn = pits[i].flat * 2.399963f, out = sqrtf((pits[i].flat + 0.5f) / pits[i].all) * pits[i].wide;
            float ball[4] = {pits[i].at[0] + cosf(turn) * out, pits[i].at[1] + 15, pits[i].at[2] + sinf(turn) * out, fminf(fmaxf(pits[i].wide * 0.6f, 14), 45)};
            pits[i].flat++;
            pits[i].wait = PIT_FLATTENS;
            quiet++;
            do_crash(ball, NULL, 0.7f);
            quiet--;
        }
        grown = fminf(pits[i].seconds / PIT_GROWS, 1);
        grown = 1 - (1 - grown) * (1 - grown);
        high = grown * fminf(1, (PIT_LASTS + PIT_SINKS - pits[i].seconds) / PIT_SINKS);
        m[0] = m[10] = pits[i].wide * (0.4f + 0.6f * grown);
        m[5] = fmaxf(fminf(pits[i].wide * PIT_HIGH, PIT_HIGHEST) * high, 0.01f);
        m[12] = pits[i].at[0]; m[13] = pits[i].at[1]; m[14] = pits[i].at[2]; m[15] = 1;
        do_place_prop(pits[i].object, m);
    }
}

/* ---- enemies that fall out of the sky. The game has a state for dying enemies, where they drift for 1.5 s and then blow up,
 * wherever they are. Some even do that at once. One that dies high up now falls, and blows up where it hits the ground or a building. */
#define UFO_STATES_SLOT  0xa0a19c       /* CUfo's states: thiscall(ufo + 0x190, what, state, 2 more). 1 when it handled it */
#define UFO_STATE        0x190          /* in the enemy: where the states are */
#define UFO_DYING        8
#define UFO_PLACE        0x1c4          /* where the state puts it */
#define UFO_GONE         0x46f          /* the state sets it when the enemy blows up */
#define UFO_LASTS        0x488          /* seconds it takes to die */
#define UFO_STEADY       0x48c          /* the state leaves UFO_PUSH alone */
#define UFO_SPEED        0x5dc          /* a frame */
#define UFO_PUSH         0x5e8          /* what comes on top each frame */
#define UFO_SPIN         0x5f4          /* a turn each frame, 4 numbers */
#define MOVE_OBJECT      0x47ee20       /* thiscall(object, place, turn) */
#define TURN_OF          0x4816b0       /* thiscall(object): its turn, 4 numbers */
#define FALL_FROM        20.0f          /* m from its underside to the ground; lower ones die like before */
#define FALL_PULL        35.0f          /* m/s each second */
#define FALL_FASTEST     140.0f
#define FALL_KNOCK       30.0f          /* m/s at most, away from the blast that killed it */
#define FALL_LASTS       25.0f          /* s */
#define FALL_FIRE        0.25f          /* s between the fires on a big one */
#define BIG_ENEMY        100000.0f      /* m3. The game blows up those over 125000 at once, so the mod moves them itself */
typedef char (__thiscall *StatesFn)(BYTE *, int, int, void *, void *);
static StatesFn real_ufo_states;
static struct { BYTE *ufo; float speed[3], at[3], half, seconds, fire; int big; DWORD seen; } falling[24];
static void game_move(BYTE *object, const float *at, const float *spin)
{
    const float *q = ((const float *(__thiscall *)(BYTE *))AT(TURN_OF))(object);
    float turn[4] = {
        spin[3] * q[0] + spin[0] * q[3] + spin[1] * q[2] - spin[2] * q[1],
        spin[3] * q[1] - spin[0] * q[2] + spin[1] * q[3] + spin[2] * q[0],
        spin[3] * q[2] + spin[0] * q[1] - spin[1] * q[0] + spin[2] * q[3],
        spin[3] * q[3] - spin[0] * q[0] - spin[1] * q[1] - spin[2] * q[2]};
    ((void (__thiscall *)(BYTE *, const float *, const float *))AT(MOVE_OBJECT))(object, at, turn);
}
static void (*do_move)(BYTE *, const float *, const float *) = game_move;

static void start_fall(BYTE *ufo)
{
    const float *box = box_of(ufo), *was = (float *)(ufo + UFO_SPEED), *at = (float *)(ufo + UFO_PLACE);
    float size[3], fast, high;
    unsigned i, k;
    for (k = 0; k < 3; k++) size[k] = box[3 + k] - box[k];
    high = do_height(at) - size[1] / 2;
    if (!(high > FALL_FROM) || !(size[1] > 0)) return;
    for (i = 0; i < COUNT(falling) && falling[i].ufo && falling[i].ufo != ufo; i++) {}
    if (i == COUNT(falling)) for (i = 0, k = 1; k < COUNT(falling); k++) if ((int)(falling[k].seen - falling[i].seen) < 0) i = k;      /* that one was taken away while it fell */
    memset(&falling[i], 0, sizeof falling[i]);
    falling[i].ufo = ufo;
    falling[i].seen = GetTickCount();
    falling[i].half = size[1] / 2;
    memcpy(falling[i].at, at, 12);
    falling[i].big = size[0] * size[1] * size[2] > BIG_ENEMY || fmaxf(fmaxf(size[0], size[1]), size[2]) > 95;
    fast = sqrtf(dot(was, was));
    if (fast > 0.001f) for (k = 0; k < 3; k++) falling[i].speed[k] = was[k] / fast * FALL_KNOCK;
    if (falling[i].speed[1] > FALL_KNOCK / 3) falling[i].speed[1] = FALL_KNOCK / 3;
    ufo[UFO_STEADY] = 1;
    memset(ufo + UFO_PUSH, 0, 12);
    *(float *)(ufo + UFO_LASTS) = FALL_LASTS * 2;
    mega->log("enemy %p falls from %.0f m, it's %.0f x %.0f x %.0f m%s", ufo, high, size[0], size[1], size[2], falling[i].big ? ", so the mod moves it" : "");
}

/* One frame of the fall of number i. The game's own state makes the sparks and pushes through what's in the way. */
static char fall_down(unsigned i, int state, void *more, void *most)
{
    BYTE *ufo = falling[i].ufo;
    float *at = (float *)(ufo + UFO_PLACE), *speed = falling[i].speed, step[3], ball[4], inside[3], high, fast;
    float seconds = *(float *)(GLOBAL(BYTE *, GAME) + 0x25c);
    unsigned found[8];
    const char *end = NULL;
    char answer = 1;
    int k;
    if (!(seconds > 0)) return 1;
    if (falling[i].big) memcpy(at, falling[i].at, 12);      /* a part of a Sweep ray writes a place 2 km up in there when it dies */
    falling[i].seconds += seconds;
    falling[i].seen = GetTickCount();
    speed[1] -= FALL_PULL * seconds;
    fast = sqrtf(dot(speed, speed));
    if (fast > FALL_FASTEST) for (k = 0; k < 3; k++) speed[k] *= FALL_FASTEST / fast;
    fast = fminf(fast, FALL_FASTEST);
    for (k = 0; k < 3; k++) step[k] = speed[k] * seconds;
    high = do_height(at) - falling[i].half;
    for (k = 0; k < 3; k++) ball[k] = at[k] + (fast > 0 ? speed[k] / fast : 0) * falling[i].half * 0.7f;
    ball[3] = 5;
    if (!(high > -step[1])) end = "the ground";
    else if (falling[i].seconds > 0.3f && do_buildings(ball, found, COUNT(found))) end = "a building";
    else if (falling[i].seconds > FALL_LASTS) end = "nothing";
    if (travelling) end = "nothing";        /* the city it fell on is going away right now */
    if (!end && falling[i].big) {
        for (k = 0; k < 3; k++) falling[i].at[k] = at[k] += step[k];
        do_move(ufo, at, (float *)(ufo + UFO_SPIN));
        if ((falling[i].fire -= seconds) <= 0) {
            falling[i].fire = FALL_FIRE;
            for (k = 0; k < 3; k++) inside[k] = at[k] + chance(-0.6f, 0.6f) * falling[i].half;
            do_play(BUILDING_BLAST, inside, BLAST_SIZE * 1.5f, 0, 0);
        }
        return 1;
    }
    if (end) {
        memset(step, 0, sizeof step);
        *(float *)(ufo + UFO_LASTS) = 0;
    }
    memcpy(ufo + UFO_SPEED, step, sizeof step);
    answer = real_ufo_states(ufo + UFO_STATE, 0, state, more, most);
    if (!end && ufo[UFO_GONE]) end = "something";
    if (!end) {     /* it may have bounced off something */
        for (k = 0; k < 3; k++) speed[k] = ((float *)(ufo + UFO_SPEED))[k] / seconds;
        return answer;
    }
    for (k = 0; k < 3; k++) inside[k] = ball[k] + (fast > 0 ? speed[k] / fast : 0) * 5;
    mega->log("enemy %p hits %s after %.1f s, at %.0f m/s", ufo, end, falling[i].seconds, fast);
    if (*end != 'n') {
        ball[3] = fminf(fmaxf(falling[i].half + 10, 18), 45);
        quiet++;
        do_crash(ball, inside, 0.7f);
        quiet--;
        do_play(BUILDING_BLAST, ball, fminf(fmaxf(falling[i].half / 5, 4), 10), 0, 0);
        if (end[4] == 'g') land_hard(GLOBAL(BYTE *, PLAYER), ufo, at, falling[i].half * 1.1f, fast);
    }
    falling[i].ufo = NULL;
    return answer;
}

static char __attribute__((fastcall, force_align_arg_pointer)) my_ufo_states(BYTE *states, void *unused, int what, int state, void *more, void *most)
{
    BYTE *ufo = states - UFO_STATE;
    char answer;
    unsigned i;
    (void)unused;
    for (i = 0; i < COUNT(falling) && falling[i].ufo != ufo; i++) {}
    if (state != UFO_DYING) {
        if (what == 1 && i < COUNT(falling)) falling[i].ufo = NULL;
        return real_ufo_states(states, what, state, more, most);
    }
    if (what == 0 && i < COUNT(falling)) return fall_down(i, state, more, most);
    if (i < COUNT(falling) && what == 1) falling[i].ufo = NULL;     /* there are other calls too while it falls, 3 is that it touched something. It falls on */
    answer = real_ufo_states(states, what, state, more, most);
    if (what == 1 && in_free_mode() && !doomed()) start_fall(ufo);
    return answer;
}

/* ---- the enemies that come after you. The game's own only care about cities, so the mod steers these itself: they fly after you
 * and ram you. The ones with a ray stay at a distance and fire at you, and the Shooter stops there and shoots quickly. The game's own ray
 * is part of how that enemy moves, so the mod draws one of its own. */
#define KILL_ENEMY       0x6dc460       /* thiscall(ufo, place, way, 0, effect) */
#define UFO_STATE_NOW    0x1b0
#define LASER_KIND       0              /* in enemies[] */
#define SHOOTER_KIND     1
#define HUNT_LOST        15000.0f       /* m. Too far behind; another one comes */
#define HUNT_LEAVES      8.0f           /* s, straight up, and then it's gone */
#define LASER_REACH      900.0f         /* over the ground */
#define LASER_STAYS      250.0f         /* how close those come, over the ground */
#define LASER_STANDS     185.0f         /* m from the ground to its middle. It walks on long legs, so it must not fly after him */
#define LASER_WALKS      45.0f          /* m/s */
#define LASER_HURRIES    130.0f         /* when it's too far to fire */
#define LASER_AIMS       1.1f           /* s, a thin line first, so you can get away */
#define LASER_FIRES      4.0f
#define LASER_BURNS      15.0f          /* health a second, for as long as it's on him */
#define LASER_RESTS      3.0f
#define LASER_TURNS      2.2f           /* how fast the end of the ray follows you */
#define BOLT_FAR         600.0f         /* a Shooter comes this close */
#define BOLT_NEAR        300.0f         /* and backs away from here */
#define BOLT_BACKS       80.0f          /* m/s */
#define BOLT_REACH       1000.0f
#define BOLT_GLOWS       0.7f           /* s, before the first shot */
#define BOLT_RESTS       2.0f           /* between two bursts, with the glow */
#define BOLT_BURST       4
#define BOLT_EVERY       0.22f
#define BOLT_SPEED       750.0f         /* m/s */
#define BOLT_LEADS       0.5f           /* how much it aims ahead of him. 1 would hit everybody who flies straight on */
#define BOLT_TURNS       0.35f          /* radians a second. Just enough that a step aside at the last moment is too late */
#define BOLT_LASTS       2.0f
#define BOLT_WIDE        6.0f           /* m from him that still hits */
#define BOLT_HURTS       7.0f
#define BOLT_LONG        40.0f          /* m, how it looks */
#define SPIN_RESTS       3.0f           /* a Crown: a ray that goes all the way round, once. Go over or under it */
#define SPIN_AIMS        1.3f           /* s, a thin ring shows where it'll go */
#define SPIN_LASTS       3.0f
#define SPIN_REACH       900.0f
#define SPIN_WIDE        14.0f          /* m over or under it that still hits */
#define SPIN_HURTS       20.0f
#define MAGNET_RESTS       4.0f           /* a Magnet: pulls you to it, and comes at you */
#define MAGNET_AIMS        1.0f
#define MAGNET_COMES       3.0f
#define MAGNET_REACH       900.0f
#define MAGNET_PUSH        4.0f
#define FAN_SHOTS        5              /* a Delusion: that many at once, side by side, and then it's somewhere else */
#define FAN_WIDE         0.07f          /* radians between two */
#define GUARD_REACH      350.0f         /* a Burger: nothing can hurt the others that are this close to it, so it has to go first */
#define GUARD_BEHIND     90.0f          /* it hides behind them */
#define ARMOR_LIVES      3              /* a Burger has hardly any place to hit, so a hit anywhere counts */
#define GUARD_CALLS      2              /* so many come when a boss has half its hits left, and those shield only the boss */
#define GUARD_WAIT       12.0f          /* s, the shield is already there when they aren't yet */
#define GUARD_SIDE       120.0f         /* m, they go around it */
#define KEEPS_FAR        500.0f         /* these stay between here */
#define KEEPS_NEAR       250.0f         /* and here */
#define BOSS_NEAR        6.0f           /* m from it that still hits it */
#define BOSS_BURNS       0.4f           /* s between two hits by heat vision */
#define BOSS_RESTS       3.0f           /* s after it touched him */
#define SLAM_HIGH        350.0f         /* a Drop: goes over him, hangs there, and falls */
#define SLAM_HANGS       0.9f
#define SLAM_FALLS       500.0f         /* m/s */
#define SLAM_WIDE        150.0f
#define SLAM_HURTS       30.0f
#define WORM_DEEP        70.0f          /* a Drill: a sand worm. Under the ground it comes after him, this deep */
#define WORM_THICK       18.0f          /* m, from the middle of its head. The game says less */
#define WORM_STARTS      1100.0f        /* m from him */
#define WORM_SPEED       330.0f         /* m/s */
#define WORM_NEAR        260.0f         /* over the ground, from where it jumps */
#define WORM_RESTS       2.0f           /* s under the ground, at least */
#define WORM_WARNS       0.9f           /* s, the ground shakes where it will come out */
#define WORM_PULL        75.0f          /* m/s each second, all that moves it in the air */
#define WORM_HIGHEST     1400.0f        /* m, as high as it can jump */
#define WORM_ACROSS      320.0f         /* m/s */
#define WORM_HURTS       30.0f
#define RAM_PUSH         5.0f           /* the game's own megaton pushes you as hard */
#define SMASH_SPEED      200.0f         /* m/s. When you fly at least this fast, you go through them */
enum { RAMS, WALKS, SHOOTS, SPINS, PULLS, BLINKS, GUARDS, CHARGES, BEAMS, SLAMS, BURROWS, HOVERS };      /* the last five are bosses */
static int job_of(int kind)
{
    switch (kind) {
    case LASER_KIND: return WALKS;
    case SHOOTER_KIND: return SHOOTS;
    case 7: return SPINS;
    case 8: return PULLS;
    case 13: return BLINKS;
    case 9: return GUARDS;
    case 17: return CHARGES;
    case 14: return BEAMS;
    case 10: return SLAMS;
    case 6: return BURROWS;
    case SHIP_KIND: return HOVERS;
    }
    return RAMS;
}
static struct { BYTE *ufo, *charge, *ward; int links; float minds; int guard, calls, called; float told, waits, round, struck_at, shell; int kind, job, boss, soft, jumped, slices; float rest; int laser, shoots, burst, chases, on, steered, pulled, dazed; float age, leaves, place[3], speed[3], half, time, end[3], burnt, turn[4], hit_at; int faces, tough, lives, struck, doses, team, foe, fell, tries, launched, raids; float hp, thinks, firing; float poison, out[3]; BYTE *dot, *petals; } hunters[24];
static struct { float place[3], speed[3], left; int team; float hurts, blast; } bolts[48];
static struct { BYTE *was[64]; int count, kind; float left; } spawned = {.kind = -1};

/* 8 and 9 are dying. The ones above are not: a hit that doesn't kill it puts it in 10 for a moment, and then it goes on. */
static int is_dying(BYTE *ufo) { int state = *(int *)(ufo + UFO_STATE_NOW); return state == UFO_DYING || state == UFO_DYING + 1; }
static int is_dazed(BYTE *ufo) { return *(int *)(ufo + UFO_STATE_NOW) > UFO_DYING + 1; }

static List *enemies_here(BYTE *player)
{
    BYTE *scene = *(BYTE **)(player + 0x610);
    return scene ? objects(scene, TYPE_UFO) : NULL;
}

#define SHIP_POINTS      64
#define SHIP_GUNS        5              /* the last two are cannons */
static struct {
    int points, launched;
    float wait;
    float way[SHIP_POINTS][3], out[SHIP_POINTS];            /* its hull is inside all of these planes */
    struct { float at[3], own[3], time, firing, end[3], line[6]; int foe, slices; } gun[SHIP_GUNS];
} ships[COUNT(hunters)];                             /* of the Motherships in hunters[] */
/* The game doesn't say which enemy it made, so the mod remembers the ones that were there. */
#define RAID_KIND        (COUNT(enemies) + 1)       /* a Mothership that's after the city, and what it launches */
#define RAIDER_KIND      (COUNT(enemies) + 2)
static void before_spawn(int kind)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    List *list = player ? enemies_here(player) : NULL;
    unsigned i;
    spawned.kind = -1;
    if (kind < 0) { war.next = war.launches = 0; next_raider = -1; }       /* one of yours came before the one that was still on its way, or the war would wait for that one forever */
    if (kind < 0 && enemy != LASER_KIND && !(enemy == SHIP_KIND && tweaked && !rogue.on)) return;
    if (list && list->count > COUNT(spawned.was)) return;
    for (i = 0; list && i < list->count; i++) spawned.was[i] = list->items[i];
    spawned.count = list ? list->count : 0;
    spawned.kind = next_raider >= 0 ? RAIDER_KIND : kind < 0 ? enemy == SHIP_KIND ? RAID_KIND : COUNT(enemies) : kind;        /* one you made yourself fires at you, but goes its own way */
    spawned.left = 2;
}

/* The others of its wave come out of a Mothership, on his side of it. */
#define SHIP_HOLLOW      20.0f          /* this far below its middle, there's room to fly under the Mothership */
static int is_ship_boss(int i);
static float he_was[3], he_goes[3];     /* where he is, and how fast */
static void come_out(int k, int ship)
{
    const float *middle = place_of(hunters[ship].ufo), *best = ships[ship].gun[0].at;
    float way[3], most = -1e30f, out[3];
    int g, j;
    for (j = 0; j < 3; j++) way[j] = he_was[j] - middle[j];
    for (g = 0; g < SHIP_GUNS; g++) if (dot(way, ships[ship].gun[g].at) > most) { most = dot(way, ships[ship].gun[g].at); best = ships[ship].gun[g].at; }
    memcpy(out, best, 12);
    if (!make_unit(out)) out[1] = -1;
    for (j = 0; j < 3; j++) { hunters[k].place[j] = middle[j] + best[j] + out[j] * 15; hunters[k].speed[j] = out[j] * 200; }
    hunters[k].steered = 1;
    hunters[k].age = 1;
    mega->log("the Mothership launches it");
}
#define GONE_BOSS        ((BYTE *)1)     /* no enemy has this address */
static void find_spawned(List *list, float seconds)
{
    unsigned i;
    int k, n;
    if (spawned.kind < 0) return;
    for (i = 0; list && i < list->count; i++) {
        BYTE *ufo = list->items[i];
        for (k = 0; k < spawned.count && spawned.was[k] != ufo; k++) {}
        if (k < spawned.count || spawned.count == COUNT(spawned.was)) continue;
        spawned.was[spawned.count++] = ufo;
        for (k = 0; k < COUNT(hunters); k++) {      /* a dead one was at the same address, and this one would die for it, or get its Burgers */
            if (hunters[k].ufo == ufo) {
                if (hunters[k].chases && !hunters[k].team && !hunters[k].fell && !hunters[k].leaves) earn(hunters[k].boss ? HIT_BOSS : hunters[k].laser ? HIT_WALKER : HIT_ENEMY);
                hunters[k].ufo = NULL;
            }
            if (hunters[k].ward == ufo) hunters[k].ward = NULL;
            if (hunters[k].charge == ufo) hunters[k].charge = GONE_BOSS;
        }
        for (k = 0; k < COUNT(hunters) && hunters[k].ufo; k++) {}
        if (k == COUNT(hunters)) return;
        memset(&hunters[k], 0, sizeof hunters[k]);
        memset(&ships[k], 0, sizeof ships[k]);
        hunters[k].ufo = ufo;
        if (spawned.kind == RAID_KIND || spawned.kind == RAIDER_KIND) {
            hunters[k].kind = spawned.kind == RAID_KIND ? SHIP_KIND : -1;
            hunters[k].job = WALKS;
            hunters[k].raids = 1;
            hunters[k].foe = next_raider;
            if (next_raider >= 0) { next_raider = -1; spawned.left = 0.2f; }
            mega->log("enemy %p %s", ufo, hunters[k].kind == SHIP_KIND ? "is a Mothership with weapons of its own" : "comes out of a Mothership");
            continue;
        }
        hunters[k].chases = spawned.kind < COUNT(enemies);
        hunters[k].laser = !hunters[k].chases || spawned.kind == LASER_KIND;
        hunters[k].shoots = spawned.kind == SHOOTER_KIND;
        hunters[k].kind = spawned.kind;
        hunters[k].job = hunters[k].chases ? job_of(spawned.kind) : WALKS;
        hunters[k].boss = hunters[k].job >= CHARGES;
        for (n = 0; n < COUNT(boss_kinds); n++) if (boss_kinds[n] == spawned.kind) waves.bosses &= ~(1 << n);
        if (war.next && hunters[k].chases) {
            hunters[k].team = war.next;
            hunters[k].job = RAMS;
            hunters[k].laser = hunters[k].shoots = hunters[k].boss = 0;
            hunters[k].foe = -1;
            hunters[k].launched = war.launches;
            if (!war.on && !(war.over > 0)) hunters[k].leaves = 0.001f;
            war.next = war.launches = 0;
            spawned.left = 0.2f;
            mega->log("enemy %p, a %s, fights for %s", ufo, enemies[spawned.kind].name, teams[hunters[k].team - 1]);
            continue;
        }
        if (hunters[k].chases && waves.to_come > 0) waves.to_come--;
        for (n = 0; n < COUNT(hunters) && hunters[k].job == GUARDS && !hunters[k].charge; n++) if (hunters[n].ufo && hunters[n].calls > 0) {
            hunters[k].charge = hunters[n].ufo;
            hunters[k].round = --hunters[n].calls * 6.2831853f / GUARD_CALLS;
            mega->log("enemy %p shields the boss %p", ufo, hunters[n].ufo);
        }
        for (n = 0; n < COUNT(hunters) && hunters[k].chases && !hunters[k].boss && !hunters[k].laser && !hunters[k].charge; n++) if (is_ship_boss(n) && !hunters[n].leaves && !is_dying(hunters[n].ufo)) {
            come_out(k, n);
            break;
        }
        mega->log("enemy %p %s", ufo, !hunters[k].chases ? "fires at you" : hunters[k].laser ? "comes to fire at you" : hunters[k].shoots ? "comes to shoot at you" : hunters[k].boss ? "is a boss" : hunters[k].job == RAMS ? "comes to ram you" : "comes after you its own way");
    }
    if ((spawned.left -= seconds) <= 0) { spawned.kind = -1; war.next = war.launches = 0; next_raider = -1; }
}

static void forget_enemies(void)
{
    if (rogue.on) waves.alive = 0;
    if (health.beaten > 0) mega->flash(0);
    health.left = full_health();
    health.calm = health.beaten = health.safe = health.shield = 0;
    memset(hunters, 0, sizeof hunters);
    memset(bolts, 0, sizeof bolts);
    spawned.kind = next_raider = -1;
    next_kind = -1;
    if (seen_before) unseen = seen_before = 0;
    memset(&war, 0, sizeof war);
}

static void game_kill(BYTE *ufo, const float *at)
{
    ((void (__thiscall *)(BYTE *, const float *, const void *, int, const void *))AT(KILL_ENEMY))(ufo, at, AT(0x9ebf70), 0, AT(0xa09ac4));
}
static void (*do_kill)(BYTE *, const float *) = game_kill;

/* The game has no health for the player, so this is the mod's own. When it's empty the run is over, and they leave. */
static int hurt(float points)
{
    if (health.beaten > 0 || health.safe > 0) return 0;
    if (rogue.on && gives(BUY_SHIELD) && health.shield <= 0) {
        health.shield = (float)gives(BUY_SHIELD);
        health.safe = SHIELD_SAFE;
        say("Your shield blocked it");
        mega->log("the shield blocks a hit");
        return 1;
    }
    if (rogue.on) points *= gives(BUY_ARMOR) / 100.0f;
    health.left -= rogue.on && waves.harder > 0 ? points * waves.harder : points;
    health.calm = 0;
    if (health.left > 0) return 0;
    if (rogue.on && gives(BUY_CHANCE)) {
        rogue.level[BUY_CHANCE] = 0;
        health.left = full_health() / 2;
        health.safe = CHANCE_SAFE;
        show_banner("SECOND CHANCE", "You're back with half your health", BANNER_LASTS);
        mega->log("a second chance is used");
        return 1;
    }
    health.left = 0;
    health.beaten = BEATEN_LASTS;
    if (rogue.on) {
        char text[96];
        snprintf(text, sizeof text, "You got to wave %d with %d points", waves.number, score.all);
        mega->log("the run ends at wave %d with %d points", waves.number, score.all);
        new_run();
        pick_arena(4);
        start_wave(1);                      /* the old enemies need a moment to leave */
        waves.wait = 9;
        show_banner("THEY BEAT YOU", text, 4500);
    } else say("They beat you!");
    return 1;
}

static void run_health(float seconds)
{
    if (health.beaten > 0) {
        health.beaten -= seconds;
        mega->flash(health.beaten > 0 ? fminf(health.beaten, 1) : 0);
        if (health.beaten <= 0) { health.beaten = 0; health.left = full_health(); }
        return;
    }
    health.calm += seconds;
    if (health.safe > 0) health.safe -= seconds;
    if (health.shield > 0 && (health.shield -= seconds) <= 0 && rogue.on && gives(BUY_SHIELD)) say("Your shield is back");
    {
        int fast = rogue.on ? gives(BUY_REST) : 1;
        if (health.calm > HEALTH_RESTS / fast && health.left < full_health()) health.left = fminf(health.left + HEALTH_GROWS * fast * seconds, full_health());
    }
}

/* Away from that place. A megaton you were charging is lost. */
static void knock(BYTE *player, const float *from, float strength, float points, const char *what)
{
    const float *at = (float *)(player + 0x194);
    float way[3], *hold = charge_of(player);
    int k, lost = *hold > 0.3f;
    for (k = 0; k < 3; k++) way[k] = at[k] - from[k];
    if (!make_unit(way)) { way[0] = way[2] = 0; way[1] = 1; }
    if (way[1] < 0.2f) way[1] = 0.2f;
    if (GLOBAL(BYTE *, GAME)[0x1880]) strength *= 0.3f;     /* being thrown around in VR makes you sick */
    for (k = 0; k < 3; k++) way[k] *= strength;
    do_set_speed(player, way);
    if (lost) *hold = charge = 0;
    if (!hurt(points)) keep_quiet("%s%s", what, lost ? " You lost your megaton charge" : "");
    mega->log("%s%s Health %.0f", what, lost ? " The charge is gone." : "", health.left);
}

/* How far a place is from the line between two others. */
static float off_line(const float *at, const float *from, const float *to)
{
    float line[3], way[3], length, along;
    int k;
    for (k = 0; k < 3; k++) { line[k] = to[k] - from[k]; way[k] = at[k] - from[k]; }
    length = dot(line, line);
    along = length > 0 ? dot(way, line) / length : 0;
    along = along < 0 ? 0 : along > 1 ? 1 : along;
    for (k = 0; k < 3; k++) way[k] -= line[k] * along;
    return sqrtf(dot(way, way));
}

/* It can't leave the ground, so only how far he is over the ground counts, or he'd be safe high up. */
static void run_laser(BYTE *player, int i, const float *from, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float step, end[3], away = sqrtf((at[0] - from[0]) * (at[0] - from[0]) + (at[2] - from[2]) * (at[2] - from[2]));
    int k;
    hunters[i].time += seconds;
    if (!hunters[i].on) {
        if (hunters[i].time < LASER_RESTS || away > LASER_REACH) return;
        hunters[i].on = 1;
        hunters[i].time = hunters[i].burnt = 0;
        memcpy(hunters[i].end, at, 12);
        return;
    }
    if (away > LASER_REACH * 1.5f || hunters[i].time > LASER_AIMS + LASER_FIRES) { if (hunters[i].burnt > 0) mega->log("the laser stops, it was on him for %.1f s, health %.0f", hunters[i].burnt, health.left); hunters[i].on = 0; hunters[i].time = 0; return; }
    step = 1 - expf(-LASER_TURNS * seconds);
    for (k = 0; k < 3; k++) hunters[i].end[k] += (at[k] - hunters[i].end[k]) * step;
    if (hunters[i].time < LASER_AIMS) return;
    for (k = 0; k < 3; k++) end[k] = from[k] + (hunters[i].end[k] - from[k]) * 3;      /* it doesn't stop at you */
    if (health.beaten > 0 || off_line(at, from, end) > 5) return;
    if (hunters[i].burnt == 0) {            /* no push, that would throw him out of the ray */
        float *hold = charge_of(player);
        int lost = *hold > 0.3f;
        if (lost) *hold = charge = 0;
        keep_quiet("A laser is burning you!%s", lost ? " You lost your megaton charge" : "");
        mega->log("a laser is on him, health %.0f", health.left);
    }
    hunters[i].burnt += seconds;
    hurt(LASER_BURNS * seconds);
}

/* A burst of quick shots at where he'll be in a moment. They turn after him a little, so he has to move in time. */
static void run_shooter(BYTE *player, int i, const float *from, float away, const float *his_speed, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float way[3];
    int k, b;
    hunters[i].time += seconds;
    if (!hunters[i].burst && (away > BOLT_REACH || health.beaten > 0)) hunters[i].time = fminf(hunters[i].time, BOLT_RESTS - BOLT_GLOWS);
    if (hunters[i].time < BOLT_RESTS + hunters[i].burst * BOLT_EVERY) return;
    for (b = 0; b < COUNT(bolts) && bolts[b].left > 0; b++) {}
    if (b < COUNT(bolts)) {
        for (k = 0; k < 3; k++) way[k] = at[k] + his_speed[k] * (away / BOLT_SPEED) * BOLT_LEADS - from[k];
        if (make_unit(way)) {
            memcpy(bolts[b].place, from, 12);
            for (k = 0; k < 3; k++) bolts[b].speed[k] = way[k] * BOLT_SPEED;
            bolts[b].left = BOLT_LASTS;
        bolts[b].team = 0;
        bolts[b].blast = 0;
        }
    }
    if (!hunters[i].burst) mega->log("enemy %p shoots from %.0f m", hunters[i].ufo, away);
    if (++hunters[i].burst >= BOLT_BURST) { hunters[i].burst = 0; hunters[i].time = 0; }
}

/* Turns a direction towards another one, so many radians at most. Not when that's behind it. Both get as long as 1. */
static int turn_to(float *way, float *want, float most)
{
    float side[3], turn;
    int k;
    if (!make_unit(way) || !make_unit(want) || dot(way, want) <= 0) return 0;
    for (k = 0; k < 3; k++) side[k] = want[k] - way[k] * dot(way, want);
    if (!make_unit(side)) return 0;
    turn = fminf(acosf(fminf(dot(way, want), 1)), most);
    for (k = 0; k < 3; k++) way[k] = way[k] * cosf(turn) + side[k] * sinf(turn);
    return 1;
}
/* Turns a shot a little towards him, until it's past him. */
static void turn_bolt(int b, const float *at, float seconds)
{
    float way[3], want[3];
    int k;
    for (k = 0; k < 3; k++) { way[k] = bolts[b].speed[k] / BOLT_SPEED; want[k] = at[k] - bolts[b].place[k]; }
    if (turn_to(way, want, BOLT_TURNS * seconds)) for (k = 0; k < 3; k++) bolts[b].speed[k] = way[k] * BOLT_SPEED;
}

/* Both he and the shots go many meters in a frame, so what counts is how they passed each other. */
static void war_bolt(int b, const float *was, const float *at, float seconds);
static void run_bolts(const float *was, const float *at, float seconds)
{
    static const float he[3];
    int b, k;
    for (b = 0; b < COUNT(bolts); b++) {
        float before[3], after[3];
        if (bolts[b].left <= 0) continue;
        bolts[b].left -= seconds;
        if (bolts[b].team) { war_bolt(b, was, at, seconds); continue; }
        turn_bolt(b, was, seconds);
        for (k = 0; k < 3; k++) {
            before[k] = bolts[b].place[k] - was[k];
            bolts[b].place[k] += bolts[b].speed[k] * seconds;
            after[k] = bolts[b].place[k] - at[k];
        }
        if (health.beaten > 0 || off_line(he, before, after) > BOLT_WIDE) continue;
        bolts[b].left = 0;
        if (!hurt(BOLT_HURTS)) keep_quiet("You were shot!");
        mega->log("a shot hit him, health %.0f", health.left);
    }
}

/* What glows and burns on an enemy goes with it. The charge of the biggest one is an effect of its own. */
#define STOP_EFFECTS_ON  0x892560       /* cdecl(object) */
#define STOP_EFFECT      0x4f3260       /* cdecl(name, on an object or 0, 1) */
#define HUGE_ENEMY       700.0f         /* m wide */
static void stop_effects(BYTE *object, int deep)
{
    BYTE *child;
    int many = 0;
    const float *box = box_of(object);
    if (!deep && box[3] - box[0] > HUGE_ENEMY) ((void (__cdecl *)(const char *, BYTE *, int))AT(STOP_EFFECT))("charge_runes", NULL, 1);
    ((void (__cdecl *)(BYTE *))AT(STOP_EFFECTS_ON))(object);
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) stop_effects(child, deep + 1);
}
static void game_remove(BYTE *scene, BYTE *ufo)
{
    List *list = objects(scene, TYPE_UFO);
    unsigned i;
    for (i = 0; list && i < list->count; i++) {
        if (list->items[i] != ufo || (ufo[0x1c] & 8)) continue;
        stop_effects(ufo, 0);
        ufo[0x1c] |= 8;
        ((RemoveFn)AT(0x873db0))(scene, GLOBAL(int, TYPE_UFO), i);
        return;
    }
}
static void (*do_remove)(BYTE *, BYTE *) = game_remove;

/* What an enemy does to a city is a part of its own, that the game runs every frame. The ones after you are after you only, so
 * the game doesn't get to run it for them. */
typedef char (__thiscall *AttackFn)(BYTE *part, float seconds);
static const DWORD attack_tables[] = {0xa03944, 0xa030c4, 0xa02f6c, 0xa03284, 0xa06564, 0xa03a24, 0xa04b64, 0xa0343c, 0xa03844, 0xa038d4, 0xa03304, 0xa03594, 0xa0351c, 0xa036bc, 0xa033cc, 0xa0372c, 0xa053cc};     /* of the kinds in wave_kinds, boss_kinds and war_kinds */
#define ATTACK_RUNS      0x10           /* in those */
#define ATTACK_OF        4              /* in the part: the enemy */
static AttackFn real_attacks[COUNT(attack_tables)];
static char real_attack(BYTE *part, float seconds)
{
    int i;
    for (i = 0; i < COUNT(attack_tables); i++) if (*(BYTE **)part == AT(attack_tables[i])) return real_attacks[i](part, seconds);
    return 0;
}
/* A Disintegrator shoots out of the hole under its body, and its petals open for that. The same part of the game moves them as
 * runs its attack, so it gets to run with a state of ours, and nothing to do in it. */
#define PETALS_KIND      14             /* in enemies[] */
#define PETALS_RUN       0x5f2f50
#define PETALS_TABLE     0xa038b8       /* what it does in each state: 4 functions */
#define PETALS_STATES    0x28           /* in the part */
#define PETALS_STATE     0x44
#define PETALS_CHANGES   0x58
#define PETALS_HOLE      0x68           /* the ring around the hole */
#define PETALS_OPEN      0xa0           /* 0 to 1 */
#define WAR_RESTS        1.6f           /* s between two shots or rays */
#define PETALS_EARLY     0.8f           /* s before a ray in a war */
#define SHAKES           0xf2c          /* in the player */
static char __attribute__((thiscall)) no_state(void *states, int what, int state, void *with, float seconds)
{
    (void)states; (void)what; (void)state; (void)with; (void)seconds;
    return 1;
}
static int petals_open(int i)
{
    if (hunters[i].leaves) return 0;
    return hunters[i].on || hunters[i].firing > 0 || (hunters[i].team && hunters[i].foe && hunters[i].time > WAR_RESTS - PETALS_EARLY);
}
static void move_petals(int i, BYTE *part, float seconds)
{
    static void *table[4];
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    void *was = *(void **)(part + PETALS_STATES);
    int state = *(int *)(part + PETALS_STATE), k;
    BYTE changes = part[PETALS_CHANGES], shakes[0x18];
    hunters[i].petals = part;
    for (k = 1; k < 4; k++) table[k] = ((void **)AT(PETALS_TABLE))[k];
    table[0] = (void *)no_state;
    if (player) memcpy(shakes, player + SHAKES, sizeof shakes);
    *(void **)(part + PETALS_STATES) = table;
    *(int *)(part + PETALS_STATE) = petals_open(i) ? 4 : 0;
    part[PETALS_CHANGES] = 0;
    real_attack(part, seconds);
    *(void **)(part + PETALS_STATES) = was;
    *(int *)(part + PETALS_STATE) = state;
    part[PETALS_CHANGES] = changes;
    if (player) memcpy(player + SHAKES, shakes, sizeof shakes);        /* the game shakes the picture for as long as they're open */
}
/* Where its rays start. */
static const float *hole_of(int i)
{
    BYTE *ring = hunters[i].kind == PETALS_KIND && hunters[i].petals ? *(BYTE **)(hunters[i].petals + PETALS_HOLE) : NULL;
    return place_of(ring ? ring : hunters[i].ufo);
}

static char __attribute__((thiscall, force_align_arg_pointer)) my_attack(BYTE *part, float seconds)
{
    BYTE *ufo = *(BYTE **)(part + ATTACK_OF);
    int i;
    for (i = 0; ufo && i < COUNT(hunters); i++) if (hunters[i].ufo == ufo && (hunters[i].chases || hunters[i].raids) && !is_dying(ufo)) {
        if (hunters[i].kind == PETALS_KIND) { move_petals(i, part, seconds); return 0; }
        return *(BYTE **)part == AT(0xa053cc) || hunters[i].chases ? 0 : real_attack(part, seconds);
    }
    return real_attack(part, seconds);
}

static void connect_attacks(void)
{
    static const DWORD was[] = {0x5cf980, 0x49f590, 0x49f590, 0x49f590, 0x4f6570, 0x4a7050, 0x49f590, 0x49f590, 0x536090, 0x5f2f50, 0x49f590, 0x49f590, 0x49f590, 0x49f590, 0x49f590, 0x49f590, 0x616910};
    DWORD old;
    int i;
    for (i = 0; i < COUNT(attack_tables); i++) {
        void **slot = (void **)AT(attack_tables[i] + ATTACK_RUNS);
        if (*slot != AT(was[i]) || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) { mega->log("enemies of kind %d still attack the city when they're after you", i); continue; }
        real_attacks[i] = (AttackFn)*slot;
        *slot = (void *)my_attack;
        VirtualProtect(slot, sizeof *slot, old, &old);
    }
}

/* ---- the red dots. Each is a part of its own on the enemy or on something that hangs on it, and has its own hit points: 1 of 1
 * at first, and a hit takes 1. The enemy dies when all of its dots have none left. */
#define DOT_TABLE        0xa00ae4       /* CUfoWeakPoint */
#define DOT_OBJECT       0x14
#define DOT_YELLOW       0x18           /* two bytes: these need more than an ordinary shot */
#define DOT_LEFT         0x20
#define DOT_FULL         0x24
#define WALKER_LIVES     6              /* hits */
#define TURNS_TO_YOU     5.0f
static int find_dots(BYTE *object, BYTE **out, int room, int n, int deep)
{
    BYTE **parts = *(BYTE ***)(object + 0x20), *child;
    unsigned i, count = *(unsigned *)(object + 0x24);
    int many = 0;
    for (i = 0; parts && count <= 64 && i < count && n < room; i++) if (parts[i] && *(BYTE **)parts[i] == AT(DOT_TABLE) && *(BYTE **)(parts[i] + DOT_OBJECT)) out[n++] = parts[i];
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) n = find_dots(child, out, room, n, deep + 1);
    return n;
}
static float dots_left(BYTE **dots, int n)
{
    float left = 0;
    while (n--) left += fmaxf(*(float *)(dots[n] + DOT_LEFT), 0);
    return left;
}

/* The one with the ray takes more hits than the others, and a boss even more. */
static int is_armored(int i) { return hunters[i].job == GUARDS; }
static int lives_of(int i)
{
    int lives = waves.number == LAST_WAVE ? 10 : smaller(8 + 2 * (waves.number / 5), 20);
    return is_armored(i) ? ARMOR_LIVES : hunters[i].boss ? hunters[i].kind == SHIP_KIND ? lives * 3 / 2 : lives : hunters[i].laser ? WALKER_LIVES : 1;
}
static float from_hull(int i, const float *at, int *plane);
static int is_ship_boss(int i)
{
    return hunters[i].ufo && hunters[i].job == HOVERS && ships[i].points;
}
static void say_lives(int i)
{
    say("The %s takes %d more hit%s", hunters[i].boss || is_armored(i) ? enemies[hunters[i].kind].name : "laser walker", hunters[i].lives, hunters[i].lives == 1 ? "" : "s");
}
static void run_tough(int i)
{
    BYTE *dots[16];
    int n = find_dots(hunters[i].ufo, dots, COUNT(dots), 0, 0), k, left;
    if (!hunters[i].tough) {
        if (!hunters[i].lives) hunters[i].lives = lives_of(i);
        if (!n) return;
        for (k = 0; k < n; k++) { *(float *)(dots[k] + DOT_LEFT) *= (float)hunters[i].lives / n; *(float *)(dots[k] + DOT_FULL) *= (float)hunters[i].lives / n; }
        hunters[i].tough = 1;
        mega->log("enemy %p has %d red dots and takes %d hits", hunters[i].ufo, n, hunters[i].lives);
    }
    left = (int)ceilf(dots_left(dots, n) - 0.01f);
    if (left <= 0 || left >= hunters[i].lives) return;
    hunters[i].lives = left;
    say_lives(i);
    mega->log("enemy %p was hit on a red dot, %d to go", hunters[i].ufo, left);
}

static float shield_wide(int i)         /* all of it has to fit inside, also when it opens up or turns */
{
    float now = apart(box_of(hunters[i].ufo), box_of(hunters[i].ufo) + 3) / 2;
    if (now > hunters[i].shell && now < 400 && hunters[i].kind != SHIP_KIND) hunters[i].shell = now;
    return fmaxf(hunters[i].shell, hunters[i].half) * (hunters[i].kind == SHIP_KIND ? 1.12f : 1.04f) + 3;
}
/* A Mothership is flat, so the field around it is too. */
static float shield_high(int i)
{
    const float *box = box_of(hunters[i].ufo);
    return hunters[i].kind == SHIP_KIND ? fmaxf((box[4] - box[1]) * 0.8f, 30) : shield_wide(i);
}
/* From its middle to the field, this way. */
static float shield_edge(int i, const float *way)
{
    float wide = shield_wide(i), high = shield_high(i);
    return 1 / sqrtf((way[0] * way[0] + way[2] * way[2]) / (wide * wide) + way[1] * way[1] / (high * high) + 1e-12f);
}
/* Whether a Burger keeps this one from being hurt. A megaton goes through that. */
static int is_guarded(int i)
{
    if (!hunters[i].guard || (int)(megaton_until - GetTickCount()) > 0) return 0;
    hunters[i].struck_at = hunters[i].age;
    if (hunters[i].age - hunters[i].told > 1) { hunters[i].told = hunters[i].age; say("A Burger shields it! Destroy the Burger first"); mega->log("enemy %p is shielded", hunters[i].ufo); }
    return 1;
}
static int slice_kill(BYTE *ufo);
void *kill_go;
__attribute__((naked)) void game_kills(void)
{
    __asm__("pushl %ebp\n\tmovl %esp, %ebp\n\tandl $-16, %esp\n\tjmp *_kill_go");
}
static void (__thiscall *kill_it)(BYTE *, const float *, const void *, int, const void *);

/* Whatever kills an enemy ends up here. */
static void __attribute__((thiscall, force_align_arg_pointer)) my_kill(BYTE *ufo, const float *at, const void *way, int hard, const void *effect)
{
    int i, k, n, was = is_dying(ufo), known = 0;
    BYTE *dots[16];
    if (slice_kill(ufo)) return;
    for (i = 0; i < COUNT(hunters); i++) known |= hunters[i].ufo == ufo;
    for (i = 0; i < COUNT(hunters); i++) {
        if (hunters[i].ufo != ufo || is_dying(ufo)) continue;
        if (is_guarded(i)) return;
        if (hunters[i].lives <= 1) continue;
        n = find_dots(ufo, dots, COUNT(dots), 0, 0);
        if (n && dots_left(dots, n) <= 0) break;
        if (hunters[i].hit_at && hunters[i].age - hunters[i].hit_at < 0.4f) return;         /* still the same hit */
        hunters[i].hit_at = hunters[i].age;
        hunters[i].lives -= (int)(megaton_until - GetTickCount()) > 0 ? 3 : 1;
        if (hunters[i].lives <= 0) break;
        for (k = 0; k < n; k++) *(float *)(dots[k] + DOT_LEFT) = (float)hunters[i].lives / n;
        say_lives(i);
        mega->log("enemy %p was hit, %d to go", ufo, hunters[i].lives);
        return;
    }
    kill_it(ufo, at, way, hard, effect);
    if (!known && !was && is_dying(ufo)) earn(HIT_ENEMY);       /* the ones the mod follows are counted in run_enemies */
}

/* A boss has no red dots, or hides them, and the game thinks nothing of a shot anywhere else. So the mod counts those itself. */
static int worm_body(BYTE *ufo, BYTE ***pieces);
static void hit_boss(int i, int many)
{
    BYTE *dots[16];
    int n, k;
    if (!hunters[i].ufo || !(hunters[i].boss || is_armored(i)) || hunters[i].leaves || is_dying(hunters[i].ufo) || !hunters[i].lives || is_guarded(i)) return;
    hunters[i].hit_at = hunters[i].age;
    if ((hunters[i].lives -= many) <= 0) {
        hunters[i].lives = 1;
        mega->log("%s %p is beaten", hunters[i].boss ? "boss" : "Burger", hunters[i].ufo);
        do_kill(hunters[i].ufo, place_of(hunters[i].ufo));
        return;
    }
    n = find_dots(hunters[i].ufo, dots, COUNT(dots), 0, 0);
    for (k = 0; k < n; k++) *(float *)(dots[k] + DOT_LEFT) = (float)hunters[i].lives / n;
    say_lives(i);
    mega->log("%s %p was hit, %d to go", hunters[i].boss ? "boss" : "Burger", hunters[i].ufo, hunters[i].lives);
}
/* What takes health off a red dot: 1 for a shot that hits it, less for one that lands next to it. With the last step of the
 * curve that's a third less. */
#define DOT_HURT         0x4f3390
#define BY_SHOT          0x9ff824       /* "shoot" */
#define BY_BLAST         0xa09ac4       /* "gigaton", what lands next to it */
#define SOFTER           (2 / 3.0f)
void *hurt_go;
__attribute__((naked)) void game_hurts(void)
{
    __asm__("subl $0x30, %esp\n\tpushl %ebx\n\tpushl %ebp\n\tpushl %esi\n\tjmp *_hurt_go");
}
static int (__thiscall *hurt_it)(BYTE *, const float *, const float *, float, int, const char *);
static int __attribute__((thiscall, force_align_arg_pointer)) my_hurt(BYTE *dot, const float *at, const float *way, float much, int simple, const char *by)
{
    int i, k;
    for (i = 0; i < COUNT(hunters); i++) {
        BYTE *dots[16];
        if (!hunters[i].ufo || !hunters[i].guard) continue;
        for (k = find_dots(hunters[i].ufo, dots, COUNT(dots), 0, 0); k-- > 0;) if (dots[k] == dot && is_guarded(i)) return 0;
    }
    if (soft_blast() && (by == (char *)AT(BY_SHOT) || by == (char *)AT(BY_BLAST)) && (int)(megaton_until - GetTickCount()) <= 0) {
        much *= SOFTER;
        mega->log("a soft blast takes %.2f off a red dot that has %.2f", much, *(float *)(dot + DOT_LEFT));
    }
    return hurt_it(dot, at, way, much, simple, by);
}
/* A boss counts whole hits: two of every three. */
static int soft_hit(int i)
{
    hunters[i].soft = (hunters[i].soft + 1) % 3;
    return hunters[i].soft != 1;
}
static void shot_landed(BYTE *shot) { if (*(int *)(shot + SHOT_KIND) == 1 || !did_strike(shot)) shot_struck(shot, (float *)(shot + SHOT_AT)); }
static void shot_struck(BYTE *shot, const float *there)
{
    const float *at = (float *)(shot + SHOT_HIT_AT);
    int i, k, in, in_there;
    if (!rogue.on) return;
    for (i = 0; i < COUNT(hunters); i++) {
        const float *box;
        if (!hunters[i].ufo || !(hunters[i].boss || is_armored(i))) continue;
        box = box_of(hunters[i].ufo);
        for (in = in_there = 1, k = 0; k < 3; k++) {
            if (!(at[k] >= box[k] - BOSS_NEAR && at[k] <= box[k + 3] + BOSS_NEAR)) in = 0;         /* it isn't a number when it hit nothing */
            if (there[k] < box[k] - BOSS_NEAR || there[k] > box[k + 3] + BOSS_NEAR) in_there = 0;
        }
        if (is_ship_boss(i)) { in = at[0] == at[0] && from_hull(i, at, &k) < BOSS_NEAR; in_there = from_hull(i, there, &k) < BOSS_NEAR; }        /* its box is mostly air */
        if (!in && !in_there && hunters[i].job == BURROWS) {        /* its body counts too */
            BYTE **body;
            int n = worm_body(hunters[i].ufo, &body), b;
            for (b = 0; b < n && !in; b++) if (body[b]) for (box = box_of(body[b]), in = 1, k = 0; k < 3; k++) if (!(there[k] >= box[k] - BOSS_NEAR && there[k] <= box[k + 3] + BOSS_NEAR)) in = 0;
        }
        if (in || in_there) { hit_boss(i, *(int *)(shot + SHOT_KIND) == 1 ? 3 : soft_blast() ? soft_hit(i) : 1); return; }
    }
}
/* The game misses a boss or a Burger that moves fast, and lets the shot go through. So the mod looks where it went since the
 * last frame, and ends it there. */
static int goes_through(BYTE *shot)
{
    const float *now = (float *)(shot + SHOT_AT), *was, *box;
    int i, k, n, in, b = blast_of(shot);
    float at[3];
    if (b < 0 || *(float *)(shot + SHOT_GONE) == 0) return 0;
    was = flown[b].at;
    for (i = 0; i < COUNT(hunters); i++) {
        if (!hunters[i].ufo || !(hunters[i].boss || is_armored(i)) || hunters[i].job == BURROWS || hunters[i].job == HOVERS || hunters[i].leaves || is_dying(hunters[i].ufo)) continue;
        box = box_of(hunters[i].ufo);
        for (n = 0; n < 4; n++) {
            for (in = 1, k = 0; k < 3; k++) { at[k] = was[k] + (now[k] - was[k]) * n / 3; if (!(at[k] >= box[k] && at[k] <= box[k + 3])) in = 0; }
            if (!in) continue;
            flown[b].struck = 1;
            do_play(BUILDING_BLAST, at, 3, 0, 0);
            hit_boss(i, soft_blast() ? soft_hit(i) : 1);
            shot[SHOT_LANDED] = 1;
            shot[0x1c] |= 8;
            return 1;
        }
    }
    return 0;
}
/* What you bought for the basic blast. It flies 400 m/s for 2.5 s in the game. */
static const float curve_sees[] = {1, 0.985f, 0.94f, 0.5f};      /* it goes for the nearest one that's within 10, 20 or 60 degrees of its way, so the first two only help when you nearly hit */
#define POISON_DOSES     3
#define POISON_EVERY     2.0f           /* s */
/* Its red dot that still works, the one it shows him if it can, or else its middle. */
static void weak_spot(int i, float *spot)
{
    BYTE *dots[16];
    int n = find_dots(hunters[i].ufo, dots, COUNT(dots), 0, 0), k, best = -1;
    const float *box;
    for (k = 0; k < n; k++) if (*(float *)(dots[k] + DOT_LEFT) > 0 && (best < 0 || dots[k] == hunters[i].dot)) best = k;
    memcpy(spot, place_of(hunters[i].ufo), 12);
    if (best < 0) return;
    box = box_of(*(BYTE **)(dots[best] + DOT_OBJECT));
    for (k = 0; k < 3; k++) spot[k] = (box[k] + box[k + 3]) / 2;
}
static void better_blast(BYTE *shot, float seconds)
{
    float *at = (float *)(shot + SHOT_AT), *way = (float *)(shot + SHOT_WAY), *speed = (float *)(shot + SHOT_SPEED), want[3], best = 1e30f;
    int i, k, to = -1;
    if (*(float *)(shot + SHOT_GONE) == 0 && gives(BUY_FAST) != 100) {
        *speed *= gives(BUY_FAST) / 100.0f;
        *(float *)(shot + SHOT_RANGE) *= gives(BUY_FAST) / 100.0f;
        for (k = 0; k < 3; k++) ((float *)(shot + SHOT_VELOCITY))[k] *= gives(BUY_FAST) / 100.0f;
    }
    if (!gives(BUY_CURVE) && !gives(BUY_POISON)) return;
    for (i = 0; i < COUNT(hunters); i++) {
        float away, next[3];
        if (!hunters[i].ufo || !hunters[i].chases || hunters[i].leaves || is_dying(hunters[i].ufo)) continue;
        for (k = 0; k < 3; k++) { want[k] = place_of(hunters[i].ufo)[k] - at[k]; next[k] = at[k] + way[k] * *speed * seconds; }
        if (gives(BUY_POISON) && !hunters[i].doses && (is_ship_boss(i) ? from_hull(i, next, &k) : off_line(place_of(hunters[i].ufo), at, next) - hunters[i].half) < gives(BUY_POISON)) {
            hunters[i].doses = POISON_DOSES;
            hunters[i].poison = POISON_EVERY;
            mega->log("enemy %p is poisoned", hunters[i].ufo);
        }
        away = sqrtf(dot(want, want));
        if (away >= best || away > *(float *)(shot + SHOT_RANGE) || !make_unit(want) || dot(want, way) < curve_sees[rogue.level[BUY_CURVE]]) continue;
        best = away;
        to = i;
    }
    if (to < 0 || !gives(BUY_CURVE)) return;
    weak_spot(to, want);
    for (k = 0; k < 3; k++) want[k] -= at[k];
    if (turn_to(way, want, gives(BUY_CURVE) * 0.01745329f * seconds)) for (k = 0; k < 3; k++) ((float *)(shot + SHOT_VELOCITY))[k] = way[k] * *speed;
}
static void strike(int i)
{
    if (hunters[i].boss || is_armored(i)) hit_boss(i, 1);
    else do_kill(hunters[i].ufo, place_of(hunters[i].ufo));
}
static void run_poison(int i, float seconds)
{
    if (!hunters[i].doses || hunters[i].leaves || (hunters[i].poison -= seconds) > 0) return;
    hunters[i].poison = POISON_EVERY;
    hunters[i].doses--;
    mega->log("the poison hits enemy %p, %d to go", hunters[i].ufo, hunters[i].doses);
    strike(i);
}

/* Heat vision takes one for every moment it's on it. */
static void burn_boss(BYTE *player, int i)
{
    if (!(*(float *)(player + BEAM_ON) > 0) || hunters[i].age - hunters[i].hit_at < BOSS_BURNS) return;
    if (is_ship_boss(i)) {                  /* somewhere along the ray it goes into the hull */
        const float *from = (float *)(player + 0x194), *to = (float *)(player + BEAM_END);
        float spot[3];
        int n, k, plane;
        for (n = 1; n <= 64; n++) {
            for (k = 0; k < 3; k++) spot[k] = from[k] + (to[k] - from[k]) * n / 64;
            if (from_hull(i, spot, &plane) < BOSS_NEAR) { hit_boss(i, 1); return; }
        }
        return;
    }
    if (off_line(place_of(hunters[i].ufo), (float *)(player + 0x194), (float *)(player + BEAM_END)) < hunters[i].half * 0.8f) hit_boss(i, 1);
}

static void rows_of(const float *ahead, float rows[3][3])       /* sideways, up, ahead */
{
    static const float ups[2][3] = {{0, 1, 0}, {0, 0, 1}};
    memcpy(rows[2], ahead, 12);
    cross(rows[0], ups[fabsf(ahead[1]) > 0.95f], ahead);
    make_unit(rows[0]);
    cross(rows[1], ahead, rows[0]);
}
/* The turn that makes one direction into another one without rolling over, as the game keeps turns. */
static void turn_between(const float *from, const float *to, float *turn)
{
    float a[3][3], b[3][3], m[3][3], s;
    int i, j, k;
    rows_of(from, a);
    rows_of(to, b);
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) for (m[i][j] = 0, k = 0; k < 3; k++) m[i][j] += a[k][i] * b[k][j];
    s = m[0][0] + m[1][1] + m[2][2];
    if (s > 0) {
        s = sqrtf(s + 1) * 2;
        turn[3] = s / 4;
        for (i = 0; i < 3; i++) turn[i] = (m[(i + 1) % 3][(i + 2) % 3] - m[(i + 2) % 3][(i + 1) % 3]) / s;
        return;
    }
    i = m[1][1] > m[0][0] ? 1 : 0;
    if (m[2][2] > m[i][i]) i = 2;
    j = (i + 1) % 3; k = (i + 2) % 3;
    s = sqrtf(fmaxf(1 + m[i][i] - m[j][j] - m[k][k], 1e-6f)) * 2;
    turn[i] = s / 4;
    turn[j] = (m[i][j] + m[j][i]) / s;
    turn[k] = (m[i][k] + m[k][i]) / s;
    turn[3] = (m[j][k] - m[k][j]) / s;
}

/* Turns one that rams so its red dot is on his side. Where the dot is comes from the game each time, so it doesn't matter how the
 * enemy is built or what moves on it. */
static void face_him(int i, const float *place, const float *at, float seconds)
{
    BYTE *ufo = hunters[i].ufo, *dots[16];
    int n = find_dots(ufo, dots, COUNT(dots), 0, 0), k, best = -1;
    const float *m = (float *)(ufo + 0x70), *box;
    float way[3], out[3], here[3], turn[4], size, side, step;
    if (hunters[i].petals) {                /* the hole under it, at the end of its ray */
        const float *to = hunters[i].on || hunters[i].firing > 0 ? hunters[i].end : at;
        for (k = 0; k < 3; k++) { way[k] = to[k] - place[k]; out[k] = -m[4 + k]; here[k] = -(k == 1); }
        if (!make_unit(way)) return;
        size = 50;
        turn_between(here, way, turn);
    } else {
    for (k = 0; k < n; k++) {
        if (*(float *)(dots[k] + DOT_LEFT) <= 0) continue;
        if (dots[k] == hunters[i].dot) { best = k; break; }
        if (best < 0 || (*(WORD *)(dots[best] + DOT_YELLOW) && !*(WORD *)(dots[k] + DOT_YELLOW))) best = k;
    }
    if (best < 0) return;
    if (*(int *)(ufo + 0x70) == -1) ((void (__thiscall *)(BYTE *))AT(0x80a030))(ufo);
    box = box_of(*(BYTE **)(dots[best] + DOT_OBJECT));
    for (k = 0; k < 3; k++) { out[k] = (box[k] + box[k + 3]) / 2 - m[12 + k]; way[k] = at[k] - place[k]; }
    size = sqrtf(dot(out, out));
    if (!(size > 0.3f && size < 500) || !make_unit(way)) return;
    for (k = 0; k < 3; k++) here[k] = dot(out, m + k * 4) / (dot(m + k * 4, m + k * 4) + 1e-9f);
    if (!make_unit(here)) return;
    turn_between(here, way, turn);
    if (hunters[i].dot != dots[best]) mega->log("enemy %p shows him its red dot, %d of %d, %.1f m from its middle, at %.2f %.2f %.2f", ufo, best + 1, n, size, here[0], here[1], here[2]);
    hunters[i].dot = dots[best];
    }
    if (!hunters[i].faces) { memset(hunters[i].turn, 0, 16); hunters[i].turn[3] = 1; hunters[i].faces = 1; }
    side = 0;
    for (k = 0; k < 4; k++) side += turn[k] * hunters[i].turn[k];
    step = 1 - expf(-TURNS_TO_YOU * seconds);
    for (size = 0, k = 0; k < 4; k++) { hunters[i].turn[k] += ((side < 0 ? -turn[k] : turn[k]) - hunters[i].turn[k]) * step; size += hunters[i].turn[k] * hunters[i].turn[k]; }
    size = sqrtf(size);
    for (k = 0; k < 4; k++) hunters[i].turn[k] = size > 0.01f ? hunters[i].turn[k] / size : k == 3;
    if ((int)hunters[i].age / 5 != (int)(hunters[i].age - seconds) / 5) mega->log("enemy %p: the red dot is %.0f degrees away from him", ufo, acosf(fmaxf(fminf(dot(out, way) / sqrtf(dot(out, out)), 1), -1)) * 57.29578f);
}

/* The ray of a Crown turns in the plane it and he were in when it started to aim. */
static void spin_plane(int i, float *ahead, float *side)
{
    static const float up[3] = {0, 1, 0};
    memcpy(ahead, hunters[i].end, 12);
    cross(side, up, ahead);
    if (!make_unit(side)) { side[0] = 1; side[1] = side[2] = 0; }
}
static float spin_angle(float time) { return 3.1415927f * (1 + 2 * (time - SPIN_RESTS - SPIN_AIMS) / SPIN_LASTS); }     /* it starts behind it, so he has half a turn */
static void run_spin(BYTE *player, int i, const float *from, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float way[3], ahead[3], side[3], was = hunters[i].time, a, b, off, he;
    int k;
    if (was < SPIN_RESTS) {
        if (apart(at, from) > SPIN_REACH || health.beaten > 0) return;
        if ((hunters[i].time += seconds) < SPIN_RESTS) return;
        for (k = 0; k < 3; k++) way[k] = at[k] - from[k];
        if (!make_unit(way)) { hunters[i].time = 0; return; }
        memcpy(hunters[i].end, way, 12);
        return;
    }
    hunters[i].time += seconds;
    if (hunters[i].time > SPIN_RESTS + SPIN_AIMS + SPIN_LASTS) { hunters[i].time = 0; return; }
    if (hunters[i].time < SPIN_RESTS + SPIN_AIMS || health.beaten > 0) return;
    was = fmaxf(was, SPIN_RESTS + SPIN_AIMS);
    spin_plane(i, ahead, side);
    for (k = 0; k < 3; k++) way[k] = at[k] - from[k];
    a = dot(way, ahead);
    b = dot(way, side);
    for (off = 0, k = 0; k < 3; k++) off += (way[k] - ahead[k] * a - side[k] * b) * (way[k] - ahead[k] * a - side[k] * b);
    he = atan2f(b, a);
    if (he < 0) he += 6.2831853f;
    if (he < 3.1415927f) he += 6.2831853f;
    if (he < spin_angle(was) || he >= spin_angle(hunters[i].time) || sqrtf(off) > SPIN_WIDE || a * a + b * b > SPIN_REACH * SPIN_REACH) return;
    if (!hurt(SPIN_HURTS)) keep_quiet("The %s's ray hit you! Go over or under it", enemies[hunters[i].kind].name);
    mega->log("a turning ray hit him, health %.0f", health.left);
}

/* Pulls him to it, and then it rams him. */
static void run_pull(BYTE *player, int i, const float *from, float away, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float way[3], strength = GLOBAL(BYTE *, GAME)[0x1880] ? MAGNET_PUSH * 0.3f : MAGNET_PUSH;
    int k;
    if (hunters[i].time < MAGNET_RESTS && (away > MAGNET_REACH || health.beaten > 0)) return;
    hunters[i].time += seconds;
    if (hunters[i].burst) { if (hunters[i].time > MAGNET_RESTS + MAGNET_AIMS + MAGNET_COMES) hunters[i].time = hunters[i].burst = 0; return; }
    if (hunters[i].time < MAGNET_RESTS + MAGNET_AIMS) return;
    hunters[i].burst = 1;
    if (away > MAGNET_REACH || health.beaten > 0) return;
    for (k = 0; k < 3; k++) way[k] = from[k] - at[k];
    if (!make_unit(way)) return;
    for (k = 0; k < 3; k++) way[k] *= strength;
    do_set_speed(player, way);
    keep_quiet("The %s pulls you in!", enemies[hunters[i].kind].name);
    mega->log("enemy %p pulls him in from %.0f m", hunters[i].ufo, away);
}

/* Shoots a fan, and is on another side of him after that. */
static void run_blinker(BYTE *player, int i, float *place, float away, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float way[3], side[3], turn, far_off;
    static const float up[3] = {0, 1, 0};
    int k, b, n;
    if (away > BOLT_REACH || health.beaten > 0) { hunters[i].time = fminf(hunters[i].time + seconds, BOLT_RESTS - BOLT_GLOWS); return; }
    if ((hunters[i].time += seconds) < BOLT_RESTS) return;
    hunters[i].time = 0;
    for (k = 0; k < 3; k++) way[k] = at[k] - place[k];
    if (!make_unit(way)) return;
    cross(side, up, way);
    if (!make_unit(side)) { side[0] = 1; side[1] = side[2] = 0; }
    for (n = 0, b = 0; b < COUNT(bolts) && n < FAN_SHOTS; b++) {
        if (bolts[b].left > 0) continue;
        turn = (n++ - (FAN_SHOTS - 1) / 2) * FAN_WIDE;
        memcpy(bolts[b].place, place, 12);
        for (k = 0; k < 3; k++) bolts[b].speed[k] = (way[k] * cosf(turn) + side[k] * sinf(turn)) * BOLT_SPEED;
        bolts[b].left = BOLT_LASTS;
        bolts[b].team = 0;
        bolts[b].blast = 0;
    }
    turn = atan2f(place[2] - at[2], place[0] - at[0]) + 1.6f + rand() % 100 * 0.031f;
    far_off = 350 + rand() % 100;
    place[0] = at[0] + cosf(turn) * far_off;
    place[1] = at[1] + 40 + rand() % 80;
    place[2] = at[2] + sinf(turn) * far_off;
    memset(hunters[i].speed, 0, sizeof hunters[i].speed);
    mega->log("enemy %p shot %d at once and is on another side now", hunters[i].ufo, n);
}

/* Where a Drop goes: over him, then straight down to where he was. Gives how fast. */
static float run_slam(BYTE *player, int i, const float *place, float *way, float seconds)
{
    const float *at = (float *)(player + 0x194);
    float half = hunters[i].half, over[3];
    int k;
    hunters[i].time += seconds;
    if (hunters[i].burst == 0) {
        memcpy(over, at, 12);
        over[1] += SLAM_HIGH;
        for (k = 0; k < 3; k++) way[k] = over[k] - place[k];
        if (apart(over, place) > 40 || health.beaten > 0) return fmaxf(250, apart(over, place));
        hunters[i].burst = 1;
        hunters[i].time = 0;
        hunters[i].end[1] = at[1];
    }
    way[0] = way[2] = 0;
    way[1] = -1;
    if (hunters[i].burst == 1) {
        if (hunters[i].time < SLAM_HANGS) return 0;
        hunters[i].burst = 2;
        hunters[i].time = 0;
    }
    if (hunters[i].burst == 2) {
        if (place[1] > hunters[i].end[1] && do_height(place) - half > 8 && hunters[i].time < 3) return SLAM_FALLS;
        hunters[i].burst = 3;
        hunters[i].time = 0;
        do_play(BUILDING_BLAST, place, 5, 0, 0);
        mega->log("enemy %p slams down, %.0f m from him", hunters[i].ufo, apart(at, place));
        hunters[i].rest = BOSS_RESTS;
        if (apart(at, place) < SLAM_WIDE + half && !(health.beaten > 0)) { char text[64]; snprintf(text, sizeof text, "The %s slammed down on you!", enemies[hunters[i].kind].name); knock(player, place, RAM_PUSH, SLAM_HURTS, text); }
    }
    if (hunters[i].time > BOSS_RESTS) hunters[i].burst = 0;
    return 0;
}

/* A Drill's body follows its head by itself, that's a part of the game's own. */
#define WORM_TABLE       0xa03204       /* CUfoDrill */
#define WORM_BODY        0x14           /* in it: the pieces, and how many */
static int worm_body(BYTE *ufo, BYTE ***pieces)
{
    BYTE **parts = *(BYTE ***)(ufo + 0x20);
    unsigned i, count = *(unsigned *)(ufo + 0x24), n;
    for (i = 0; parts && count <= 64 && i < count; i++) if (parts[i] && *(BYTE **)parts[i] == AT(WORM_TABLE)) {
        *pieces = *(BYTE ***)(parts[i] + WORM_BODY);
        n = *(unsigned *)(parts[i] + WORM_BODY + 4);
        return *pieces && n <= 64 ? n : 0;
    }
    return 0;
}

/* How fast it has to jump to go through him, with nothing but its weight after that. It aims at where he will be, but not all of the way. */
static void aim_jump(const float *place, const float *at, const float *his_speed, float *speed)
{
    float up = fminf(fmaxf(at[1] - place[1], 60), WORM_HIGHEST), time, side;
    speed[1] = sqrtf(2 * WORM_PULL * (up + 25));
    time = (speed[1] - sqrtf(speed[1] * speed[1] - 2 * WORM_PULL * up)) / WORM_PULL;
    speed[0] = (at[0] + his_speed[0] * time * BOLT_LEADS - place[0]) / time;
    speed[2] = (at[2] + his_speed[2] * time * BOLT_LEADS - place[2]) / time;
    side = sqrtf(speed[0] * speed[0] + speed[2] * speed[2]);
    if (side > WORM_ACROSS) { speed[0] *= WORM_ACROSS / side; speed[2] *= WORM_ACROSS / side; }
}

/* What it breaks where it comes out or goes in isn't his work. Nor is what a Mothership cuts off: that breaks some more when it lands. */
static struct { float at[3]; DWORD time; } ship_hits[64];
static void ship_hit(const float *at)
{
    static unsigned next;
    memcpy(ship_hits[next % COUNT(ship_hits)].at, at, 12);
    ship_hits[next++ % COUNT(ship_hits)].time = GetTickCount() | 1;
}
static int worm_did_it(const float *at)
{
    int i;
    for (i = 0; i < COUNT(ship_hits); i++) if (ship_hits[i].time && (int)(GetTickCount() - ship_hits[i].time) < 10000 && apart(ship_hits[i].at, at) < 90) return 1;
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].job == BURROWS && hunters[i].steered && hunters[i].time < 1.5f && hunters[i].burst != 1 && apart(hunters[i].out, at) < 90) return 1;
    return 0;
}

/* burst: 0 under the ground, 1 about to jump, 2 in the air */
static void run_worm(BYTE *player, int i, float *place, const float *at, const float *his_speed, float seconds)
{
    static const float nose[3] = {0, 1, 0};
    float *speed = hunters[i].speed, high = do_height(place), was, way[3], want[3], away, fast = WORM_SPEED, top[3];
    int k;
    hunters[i].half = fmaxf(hunters[i].half, WORM_THICK);
    if (!hunters[i].steered) {              /* the game puts it kilometres away in the air. It's under the ground from the start */
        float turn = rand() % 628 * 0.01f;
        place[0] = at[0] + cosf(turn) * WORM_STARTS;
        place[1] = at[1];
        place[2] = at[2] + sinf(turn) * WORM_STARTS;
        place[1] -= do_height(place) + WORM_DEEP + hunters[i].half;
        high = -(WORM_DEEP + hunters[i].half);
        mega->log("the worm %p starts under the ground, %.0f m thick", hunters[i].ufo, hunters[i].half * 2);
    }
    was = hunters[i].time;
    hunters[i].time += seconds;
    memcpy(top, place, 12);
    top[1] -= high;                         /* on the ground above it */
    for (k = 0; k < 3; k++) way[k] = at[k] - place[k];
    away = sqrtf(way[0] * way[0] + way[2] * way[2]);
    if (hunters[i].burst == 2) {
        speed[1] -= WORM_PULL * seconds;
        if (high < 0 && speed[1] < 0) {
            hunters[i].burst = 0;
            hunters[i].time = 0;
            memcpy(hunters[i].out, place, 12);
            land_hard(player, hunters[i].ufo, place, fmaxf(hunters[i].half, 25), sqrtf(dot(speed, speed)));
            mega->log("the worm %p goes into the ground at %.0f m/s, %.0f m from him", hunters[i].ufo, sqrtf(dot(speed, speed)), away);
        }
    } else {
        if (rogue.on && away < FIELD_REACH) fast *= gives(BUY_SLOW) / 100.0f;
        if (hunters[i].leaves || health.beaten > 0) fast = 0;
        want[0] = away > 1 ? way[0] / away * fminf(fast, away * 2) : 0;
        want[2] = away > 1 ? way[2] / away * fminf(fast, away * 2) : 0;
        if (hunters[i].jumped && hunters[i].time < WORM_RESTS && fast > 0) {       /* on the way it went in, or it would come straight up under him */
            float side = sqrtf(speed[0] * speed[0] + speed[2] * speed[2]);
            if (side < 5) { want[0] = fast; want[2] = 0; }
            else { want[0] = speed[0] / side * fast; want[2] = speed[2] / side * fast; }
        }
        want[1] = fminf(fmaxf((-(WORM_DEEP + hunters[i].half) * (hunters[i].leaves ? 6 : 1) - high) * 2, -200), 200);
        if (hunters[i].burst == 1) want[0] = want[2] = 0;
        for (k = 0; k < 3; k++) speed[k] += (want[k] - speed[k]) * (1 - expf(-3 * seconds));
        if (high < 0 && high > -400 && (int)(hunters[i].time * 5) != (int)(was * 5)) do_play(DUST_FLIES, top, hunters[i].burst ? 0.5f : 0.25f, 0, 0);       /* you can see where it is */
        if (!hunters[i].leaves && !(health.beaten > 0)) {
            if (hunters[i].burst == 0 && hunters[i].time > WORM_RESTS && away < WORM_NEAR && high < 0) {
                hunters[i].burst = 1;
                hunters[i].time = 0;
                shake_view(player, SHAKE_MOST / 3);
                mega->log("the worm %p is about to jump, %.0f m from him", hunters[i].ufo, away);
            } else if (hunters[i].burst == 1 && hunters[i].time > WORM_WARNS) {
                hunters[i].burst = 2;
                hunters[i].jumped = 1;
                hunters[i].time = 0;
                memcpy(hunters[i].out, top, 12);
                aim_jump(place, at, his_speed, speed);
                land_hard(player, hunters[i].ufo, top, fmaxf(hunters[i].half, 25), sqrtf(dot(speed, speed)));
                mega->log("the worm %p jumps at %.0f m/s, he is %.0f m up and %.0f m away", hunters[i].ufo, sqrtf(dot(speed, speed)), at[1] - top[1], away);
            }
        }
    }
    for (k = 0; k < 3; k++) place[k] += speed[k] * seconds;
    memcpy(way, speed, 12);
    if (make_unit(way)) { turn_between(nose, way, hunters[i].turn); hunters[i].faces = 1; }
}

static int hunter_of(const BYTE *ufo) { int i; for (i = 0; ufo && i < COUNT(hunters); i++) if (hunters[i].ufo == ufo) return i; return -1; }
/* ---- a Burger does what its side needs most. It shields the heaviest one that doesn't have enough Burgers yet. When they all
 * have enough, it helps the one with the fewest. With nobody left to shield it rams. */
#define MINDS            1.0f           /* s between two looks at who needs it */
#define MINDS_STAYS      400.0f         /* it doesn't leave one for another that's hardly heavier */
#define CROWN_CHASES     220.0f         /* m, a Crown stays that close with its laser */
static float fighter_hp(int kind);
static int is_burger(int i) { return hunters[i].ufo && hunters[i].kind == 9 && !hunters[i].raids && !hunters[i].fell && !hunters[i].leaves && hunters[i].chases && !is_dying(hunters[i].ufo); }
static int is_ally(int i, int k)
{
    if (k == i || !hunters[k].ufo || hunters[k].raids || !hunters[k].chases || hunters[k].leaves || hunters[k].fell || hunters[k].kind == 9 || is_dying(hunters[k].ufo)) return 0;
    return hunters[k].team == hunters[i].team && (!hunters[k].team || hunters[k].hp > 0);
}
static int burgers_for(int i)
{
    if (hunters[i].boss) return hunters[i].called ? GUARD_CALLS - hunters[i].calls : 0;     /* not before it has half its hits left */
    switch (hunters[i].kind) {
    case SHIP_KIND: return 3;
    case 6: case 10: case 14: case 17: return 2;
    case 0: case 7: case 8: case 12: case 13: return 1;
    }
    return 0;
}
static void choose_ward(int i, float seconds)
{
    float best = -1e30f, much;
    int k, n, have, now = hunter_of(hunters[i].ward), who = -1;
    if (now >= 0 && !is_ally(i, now)) now = -1;
    if ((k = hunter_of(hunters[i].charge)) >= 0 && is_ally(i, k)) { hunters[i].ward = hunters[i].charge; return; }
    if ((hunters[i].minds -= seconds) > 0 && (now >= 0 || !hunters[i].ward)) return;
    hunters[i].minds = MINDS;
    for (k = 0; k < COUNT(hunters); k++) {
        if (!is_ally(i, k) || !burgers_for(k)) continue;
        for (n = have = 0; n < COUNT(hunters); n++) have += n != i && is_burger(n) && hunters[n].ward == hunters[k].ufo;
        if (have >= burgers_for(k)) continue;
        much = burgers_for(k) * 1000 + fighter_hp(hunters[k].kind) - apart(place_of(hunters[k].ufo), place_of(hunters[i].ufo)) * 0.1f + (k == now ? MINDS_STAYS : 0);
        if (much > best) { best = much; who = k; }
    }
    if (who < 0) for (k = 0; k < COUNT(hunters); k++) {         /* the small ones. A boss calls its own */
        if (!is_ally(i, k) || hunters[k].boss) continue;
        for (n = have = 0; n < COUNT(hunters); n++) have += n != i && is_burger(n) && hunters[n].ward == hunters[k].ufo;
        much = have * -1000 + fighter_hp(hunters[k].kind) - apart(place_of(hunters[k].ufo), place_of(hunters[i].ufo)) * 0.1f + (k == now ? MINDS_STAYS : 0);
        if (much > best) { best = much; who = k; }
    }
    if (who != now || (who < 0 && hunters[i].ward)) {
        if (who >= 0) mega->log("Burger %p shields %p, a %s", hunters[i].ufo, hunters[who].ufo, enemies[hunters[who].kind].name);
        else mega->log("Burger %p has nobody left to shield and rams", hunters[i].ufo);
        hunters[i].firing = 0;
        hunters[i].on = 0;
        hunters[i].time = 0;
    }
    hunters[i].ward = who >= 0 ? hunters[who].ufo : NULL;
}
static int guards_who(int i) { int k = hunter_of(hunters[i].ward); return k >= 0 && is_ally(i, k) ? k : -1; }
/* Where it goes: around the one it shields, behind it, or in a row in front of a Mothership. */
static void guard_post(int i, int who, const float *from, float seconds, float *to)
{
    const float *front = place_of(hunters[who].ufo);
    float out[3] = {0, 0.25f, 0}, turn;
    int k, n = 0;
    if (hunters[who].kind == SHIP_KIND) {
        for (k = 0; k < i; k++) n += is_burger(k) && hunters[k].ward == hunters[who].ufo;
        turn = atan2f(from[2] - front[2], from[0] - front[0]) + (n % 3 - 1) * 0.5f;
        out[1] = 0;
    } else turn = hunters[i].round += 0.35f * seconds;
    out[0] = cosf(turn);
    out[2] = sinf(turn);
    if (!hunters[i].team && !hunters[i].charge) for (k = 0; k < 3; k++) out[k] = front[k] - from[k];
    if (!make_unit(out)) out[1] = 1;
    for (k = 0; k < 3; k++) to[k] = front[k] + out[k] * (shield_edge(who, out) + hunters[i].half + (hunters[i].team ? 50 : hunters[i].charge ? GUARD_SIDE : GUARD_BEHIND));
}
static void run_guards(float seconds)
{
    int i, k;
    for (i = 0; i < COUNT(hunters); i++) {
        float way[3], away;
        hunters[i].links = 0;
        if (!is_burger(i) || !(rogue.on || hunters[i].team)) continue;
        choose_ward(i, seconds);
        if ((k = guards_who(i)) < 0) continue;
        for (int n = 0; n < 3; n++) way[n] = place_of(hunters[i].ufo)[n] - place_of(hunters[k].ufo)[n];
        away = sqrtf(dot(way, way));
        if (make_unit(way) && (hunters[i].charge == hunters[k].ufo || (hunters[i].age >= 1 && away - shield_edge(k, way) < GUARD_REACH))) hunters[i].links = k + 1;
    }
    for (i = 0; i < COUNT(hunters); i++) {
        int was = hunters[i].guard;
        hunters[i].guard = 0;
        if (!(rogue.on || hunters[i].team) || !hunters[i].ufo || !hunters[i].chases || hunters[i].kind == 9 || hunters[i].leaves || hunters[i].fell || is_dying(hunters[i].ufo)) continue;
        if (hunters[i].boss) {
            if (!hunters[i].called && hunters[i].lives > 0 && hunters[i].lives <= lives_of(i) / 2 && wave_runs()) {
                hunters[i].called = 1;
                hunters[i].calls = GUARD_CALLS;
                hunters[i].waits = GUARD_WAIT;
                waves.to_come += GUARD_CALLS;
                waves.wait = fminf(waves.wait, 0.5f);
                show_banner("SHIELDED", "Destroy the Burgers that shield the boss", BANNER_LASTS);
                mega->log("the boss %p has %d hits left and calls %d Burgers", hunters[i].ufo, hunters[i].lives, GUARD_CALLS);
            }
            if (hunters[i].calls > 0 && (hunters[i].waits -= seconds) > 0) hunters[i].guard = -1;
        }
        for (k = 0; k < COUNT(hunters); k++) if (is_burger(k) && hunters[k].links == i + 1) hunters[i].guard = k + 1;
        if (hunters[i].guard && !was) { hunters[i].told = -9; mega->log("enemy %p is behind a shield, %.0f m from its middle, it was %.0f m when it came", hunters[i].ufo, shield_wide(i), hunters[i].half); }
        if (!hunters[i].guard && was) { mega->log("the shield of enemy %p is gone", hunters[i].ufo); if (hunters[i].boss) say("The shield is down!"); }
    }
}

/* It's gone without being beaten, so another one comes. */
static void comes_again(int i)
{
    int k = hunter_of(hunters[i].charge);
    if (hunters[i].charge && k < 0) return;     /* its boss is gone, and calls new ones when it's back */
    if (k >= 0) { hunters[k].calls++; hunters[k].waits = GUARD_WAIT; }
    waves.to_come++;
    for (k = 0; k < COUNT(boss_kinds); k++) if (hunters[i].boss && boss_kinds[k] == hunters[i].kind) waves.bosses |= 1 << k;
}

#define BOSS_COMES       900.0f         /* m from its hull to you when it comes down */
#define SHIP_NEAR        450.0f         /* m from the middle to its hull. It drifts that close */
#define SHIP_APART       900.0f         /* m between the hulls of the two in a war, at least */
#define SHIP_HIGH        260.0f         /* m from the ground to its bottom */
static void run_ship(BYTE *player, int i, float seconds);
/* The Mothership as a boss: it comes down out of the sky in front of him, and drifts after him. */
static void run_ship_boss(BYTE *player, int i, float *place, const float *at, float seconds)
{
    const float *box = box_of(hunters[i].ufo);
    float way[3] = {at[0] - place[0], 0, at[2] - place[2]}, away, want, high, *speed = hunters[i].speed;
    int k, plane;
    if (!ships[i].launched) {
        ships[i].launched = 1;
        way[0] = -at[0]; way[2] = -at[2];       /* over the middle of the city, or past it */
        if (sqrtf(dot(way, way)) < 100 || !make_unit(way)) { way[0] = 1; way[2] = 0; }
        for (k = 0; k < 3; k += 2) place[k] = at[k] + way[k] * (hunters[i].half + BOSS_COMES);
        place[1] = at[1];
        place[1] += 2500 - do_height(place);
        memset(speed, 0, 12);
        mega->log("the Mothership comes down, it's %.0f x %.0f x %.0f m", box[3] - box[0], box[4] - box[1], box[5] - box[2]);
        for (k = 0; k < 3; k += 2) way[k] = at[k] - place[k];
    }
    away = (ships[i].points ? from_hull(i, at, &plane) : sqrtf(dot(way, way)) - hunters[i].half) - SHIP_NEAR;
    make_unit(way);
    want = fmaxf(fminf(away / 4, away > 1000 ? 250 : 60), 0) * (rogue.on && gives(BUY_SLOW) ? gives(BUY_SLOW) / 100.0f : 1);
    for (k = 0; k < 3; k += 2) speed[k] += (way[k] * want - speed[k]) * (1 - expf(-seconds));
    high = SHIP_HIGH + fminf(box[4] - box[1], 1500) / 2 - do_height(place);
    speed[1] += (fmaxf(fminf(high * 0.8f, 100), -450) - speed[1]) * (1 - expf(-3 * seconds));
    for (k = 0; k < 3; k++) place[k] += speed[k] * seconds;
    if (hunters[i].age > 5 || fabsf(high) < 60) run_ship(player, i, seconds);
}
/* Nobody flies through it. */
static void around_ship(int i, float *place, float seconds)
{
    int n, k, plane;
    float room;
    for (n = 0; n < COUNT(hunters); n++) {
        if (n == i || !is_ship_boss(n) || is_dying(hunters[n].ufo) || (room = from_hull(n, place, &plane) - hunters[i].half - 20) > 0 || plane < 0) continue;
        for (k = 0; k < 3; k++) place[k] += ships[n].way[plane][k] * fminf(-room, 400 * seconds);
    }
}

/* Gives 0 when it's over for this one. */
static int run_hunter(BYTE *player, int i, float fast, const float *his_speed, float seconds)
{
    static const float still[4] = {0, 0, 0, 1};
    const float *at = (float *)(player + 0x194);
    BYTE *ufo = hunters[i].ufo;
    float place[3], way[3], away, want, high, low, half;
    int k, walks, job = hunters[i].job, keeps = job == SHOOTS || job == SPINS || job == PULLS || job == BLINKS || job == BEAMS, who = job == GUARDS && !hunters[i].leaves ? guards_who(i) : -1;
    keeps |= who >= 0;
    if (who >= 0) hunters[i].on = 0;
    if (hunters[i].steered) memcpy(place, hunters[i].place, 12);
    else memcpy(place, place_of(ufo), 12);
    if (!hunters[i].half) {
        const float *box = box_of(ufo);
        half = fmaxf(fmaxf(box[3] - box[0], box[4] - box[1]), box[5] - box[2]) / 2;
        hunters[i].half = half > 1 && (half < 200 || hunters[i].kind == SHIP_KIND) ? half : 10;
    }
    half = hunters[i].half;
    hunters[i].age += seconds;
    if (hunters[i].laser || hunters[i].boss || is_armored(i)) run_tough(i);
    if ((hunters[i].boss || is_armored(i)) && hunters[i].chases) burn_boss(player, i);
    for (k = 0; k < 3; k++) way[k] = at[k] - place[k];
    away = sqrtf(dot(way, way));
    if (!hunters[i].chases && !(away < HUNT_LOST)) return 0;
    if (!hunters[i].leaves && hunters[i].chases && ((!wave_runs() && !goal_fights) || !(away < HUNT_LOST || (job == HOVERS && !ships[i].launched)))) {
        if (wave_runs()) comes_again(i);     /* you flew away from it */
        hunters[i].leaves = 0.001f;
        hunters[i].on = 0;
        mega->log("enemy %p flies away", ufo);
    }
    if (hunters[i].leaves) {
        hunters[i].leaves += seconds;
        if (hunters[i].leaves > HUNT_LEAVES) { do_remove(*(BYTE **)(player + 0x610), ufo); return 0; }
    } else if (hunters[i].laser && hidden()) hunters[i].on = 0;
    else if (hunters[i].laser) run_laser(player, i, place, seconds);
    else if (hunters[i].age >= 1) {
        if (hunters[i].shoots) run_shooter(player, i, place, away, his_speed, seconds);
        else if (job == SPINS && !hunters[i].burst) {           /* a Crown: its laser and its ring, in turns */
            int was = hunters[i].on;
            run_laser(player, i, place, seconds);
            if (was && !hunters[i].on) hunters[i].burst = 1;
        } else if (job == SPINS) {
            float was = hunters[i].time;
            run_spin(player, i, place, seconds);
            if (was > 0 && hunters[i].time == 0) hunters[i].burst = 0;
        }
        else if (job == PULLS) run_pull(player, i, place, away, seconds);
        else if (job == BLINKS) run_blinker(player, i, place, away, seconds);
        else if (job == BEAMS) run_laser(player, i, hole_of(i), seconds);
    }
    if (!hunters[i].chases || hunters[i].age < 1) return 1;
    if (hunters[i].rest > 0) hunters[i].rest -= seconds;
    if (hunters[i].boss) {                  /* flying through one is a hit, but it hurts you too */
        if (!hunters[i].leaves && (is_ship_boss(i) ? from_hull(i, at, &k) < 6 && at[1] > place[1] - SHIP_HOLLOW : job != HOVERS && away < half + 6) && hunters[i].rest <= 0 && !(job == SLAMS && hunters[i].burst == 2) && !(health.beaten > 0)) {
            char text[64];
            snprintf(text, sizeof text, "The %s rammed you!", enemies[hunters[i].kind].name);
            hunters[i].rest = BOSS_RESTS;
            if (fast >= SMASH_SPEED) do_kill(ufo, place);
            knock(player, place, RAM_PUSH, job == CHARGES ? 30 : job == BURROWS ? WORM_HURTS : 15, text);
            return 1;
        }
    } else if (!hunters[i].laser && !hunters[i].leaves && away < half + 6 && (!keeps || job == PULLS || fast >= SMASH_SPEED)) {
        if (fast < SMASH_SPEED) knock(player, place, RAM_PUSH, 25, "An enemy rammed you!");
        else { mega->log("he flew through enemy %p at %.0f m/s", ufo, fast); earn(HIT_ENEMY); }
        do_play(BUILDING_BLAST, place, 5, 0, 0);
        hunters[i].lives = hunters[i].guard = 0;        /* nothing saves it from that */
        do_kill(ufo, place);
        return 0;
    }
    if (job == HOVERS && !hunters[i].leaves) {
        run_ship_boss(player, i, place, at, seconds);
        memcpy(ufo + UFO_PLACE, place, 12);
        for (k = 0; k < 3; k++) ((float *)(ufo + UFO_SPEED))[k] = hunters[i].speed[k] * seconds;
        memcpy(hunters[i].place, place, 12);
        hunters[i].steered = 1;
        do_move(ufo, place, still);
        return 1;
    }
    if (job == BURROWS) {
        static const float down[4] = {0, 0, 0, 1};
        run_worm(player, i, place, at, his_speed, seconds);
        memcpy(ufo + UFO_PLACE, place, 12);
        for (k = 0; k < 3; k++) ((float *)(ufo + UFO_SPEED))[k] = hunters[i].speed[k] * seconds;
        memcpy(hunters[i].place, place, 12);
        hunters[i].steered = 1;
        do_move(ufo, place, hunters[i].faces ? hunters[i].turn : down);
        return 1;
    }
    want = fmaxf(wave_speed(waves.number), fminf(away / 3, 1500));
    if (hunters[i].shoots) want = away > BOLT_FAR ? want : away < BOLT_NEAR ? -BOLT_BACKS : 0;
    else if (who >= 0) {
        float to[3];
        guard_post(i, who, at, seconds, to);
        for (k = 0; k < 3; k++) way[k] = to[k] - place[k];
        away = sqrtf(dot(way, way));
        want = fminf(away * 1.5f, wave_speed(waves.number) * 1.5f + away / 3);
    } else if (job == SPINS && !hunters[i].burst) want = away > CROWN_CHASES + half ? want : away < CROWN_CHASES / 2 + half ? -BOLT_BACKS : 0;       /* closer than the others */
    else if (keeps && !(job == PULLS && hunters[i].burst)) want = away > KEEPS_FAR + half ? want : away < KEEPS_NEAR + half ? -BOLT_BACKS : 0;
    if (job == SPINS && hunters[i].burst && hunters[i].time >= SPIN_RESTS) want = 0;       /* it stands still, so the ring shows where the ray goes */
    if (job == CHARGES) want = hunters[i].rest > 0 ? away < 350 + half ? -200 : 0 : want * 1.2f;
    if (job == SLAMS && !hunters[i].leaves) { want = run_slam(player, i, place, way, seconds); away = sqrtf(dot(way, way)); }
    if (rogue.on && want > 0 && job != SLAMS && away < FIELD_REACH + half) want *= gives(BUY_SLOW) / 100.0f;
    walks = hunters[i].laser && !hunters[i].leaves;
    if (walks) {
        way[1] = 0;
        away = sqrtf(dot(way, way));
        want = away > LASER_REACH ? LASER_HURRIES : away > LASER_STAYS ? LASER_WALKS : 0;
        if (rogue.on && away < FIELD_REACH) want *= gives(BUY_SLOW) / 100.0f;
    }
    for (k = 0; k < 3; k++) {
        hunters[i].speed[k] += ((away > 0 ? way[k] / away * want : 0) - hunters[i].speed[k]) * (1 - expf((job == SLAMS ? -12 : -3) * seconds));
        if (hunters[i].leaves) hunters[i].speed[k] = k == 1 ? hunters[i].leaves * 100 : hunters[i].speed[k] * expf(-seconds);
        place[k] += hunters[i].speed[k] * seconds;
    }
    if (!walks && !hunters[i].leaves) around_ship(i, place, seconds);
    if (walks) {                            /* up and down with the ground, gently */
        hunters[i].speed[1] = 0;
        place[1] += (LASER_STANDS - do_height(place)) * (1 - expf(-1.5f * seconds));
    }
    high = do_height(place) - half;
    low = walks ? -1e9f : job == SLAMS ? 5 : away > 300 || keeps ? 90 : 5;          /* over the buildings until it's close */
    if (high < low) { place[1] += fminf(low - high, 60 * seconds + (high < 0 ? -high : 0)); if (hunters[i].speed[1] < 0) hunters[i].speed[1] = 0; }
    memcpy(ufo + UFO_PLACE, place, 12);
    for (k = 0; k < 3; k++) ((float *)(ufo + UFO_SPEED))[k] = hunters[i].speed[k] * seconds;    /* it goes on like this when it dies */
    memcpy(hunters[i].place, place, 12);
    hunters[i].steered = 1;
    if (!hunters[i].laser && !hunters[i].leaves && job != SLAMS && job != HOVERS) face_him(i, place, at, seconds);
    do_move(ufo, place, hunters[i].faces ? hunters[i].turn : still);
    if ((int)hunters[i].age / 5 != (int)(hunters[i].age - seconds) / 5) mega->log("enemy %p is %.0f m from him, going %.0f m/s. The game pulled at it %d times", ufo, away, sqrtf(dot(hunters[i].speed, hunters[i].speed)), hunters[i].pulled);
    return 1;
}

/* ---- a war between two teams of enemies. Each goes for the closest one of the other team, or for you when you aren't invisible. */
enum { FIGHTS_CLOSE, FIGHTS_FAR, FIGHTS_RAY, FIGHTS_WORM, FIGHTS_SLAM, FIGHTS_SHIP };
#define WAR_AT_ONCE      6              /* of each team, the others come when there's room */
#define WAR_MIXED        8              /* the same in a random war, */
#define WAR_OPEN         9              /* and when he sends them himself */
#define WAR_MORE         2.5f           /* s between two new ones of a team, in a random war */
#define WAR_MORE_SHIPS   75.0f          /* s until it thinks about new Motherships */
#define WAR_LEFT         8000.0f        /* m. He went to another city, and a random war goes on there */
#define WAR_FAR          1500.0f        /* m. When he sends some this far from the others, they all come here */
#define WAR_GATHERS      9.0f           /* s at most, until both are lined up and it begins */
#define WAR_APART        440.0f         /* m between the teams at the start */
#define WAR_AHEAD        420.0f         /* m in front of you */
#define WAR_ROOM         350.0f         /* m from the middle. Farther out they turn back */
#define WAR_ENDS         6.0f           /* s that the winners stay */
#define WAR_REACH        700.0f
#define WAR_RAY          1.4f           /* s */
#define WAR_YOU          -2             /* foe: you */
static const struct { int kind, style; float hp, hurts, speed; } fighters[] = {        /* tuned by letting all of them fight each other, WARS=4 in the tests */
    {5, FIGHTS_CLOSE, 90, 55, 420}, {4, FIGHTS_CLOSE, 110, 50, 360}, {1, FIGHTS_FAR, 90, 9, 160}, {0, FIGHTS_RAY, 170, 14, 60}, {7, FIGHTS_RAY, 110, 14, 260},
    {13, FIGHTS_FAR, 90, 7, 220}, {12, FIGHTS_CLOSE, 160, 55, 260}, {11, FIGHTS_CLOSE, 130, 60, 300}, {8, FIGHTS_CLOSE, 165, 60, 240}, {9, FIGHTS_CLOSE, 170, 75, 280},
    {2, FIGHTS_CLOSE, 145, 60, 260}, {3, FIGHTS_FAR, 75, 8, 280}, {15, FIGHTS_FAR, 120, 8, 140}, {10, FIGHTS_SLAM, 260, 100, 300}, {6, FIGHTS_WORM, 300, 110, 330},
    {17, FIGHTS_CLOSE, 330, 80, 220}, {14, FIGHTS_RAY, 210, 15, 120}, {SHIP_KIND, FIGHTS_SHIP, 1300, 0, 60}};
static int fighter_of(int kind) { int k; for (k = 0; k < COUNT(fighters) - 1 && fighters[k].kind != kind; k++) {} return k; }
static float fighter_hp(int kind) { return fighters[fighter_of(kind)].hp; }
static int can_fight(int i) { return hunters[i].ufo && hunters[i].team && hunters[i].hp > 0 && !hunters[i].leaves && !is_dying(hunters[i].ufo); }

static void game_box(BYTE *object, float *m)
{
    if (*(int *)(object + 0x70) == -1) ((void (__thiscall *)(BYTE *))AT(0x80a030))(object);
    memcpy(m, object + 0x70, 64);
    m[3] = m[7] = m[11] = 0;
    m[15] = 1;
}
static void (*do_read_matrix)(BYTE *, float *) = game_box;
/* ---- the Mothership in a war: 3 lasers and 2 cannons on its hull, and it launches more of its team */
#define SHIP_LASERS      3
#define SHIP_REACH       2500.0f        /* m */
#define SHIP_BURNS       9.0f           /* a second, each laser */
#define SHIP_LASTS       1.8f           /* s, a ray */
#define SHIP_RESTS       1.6f
#define SHIP_CUTS        20             /* %, of the rays: cuts what it hits in half */
#define WALKER_CUTS      10             /* %, the same for the laser walker's. With 20 it wins 85% of its wars */
#define SHIP_LOADS       4.0f           /* s between two shells of a cannon */
#define SHIP_CHARGES     1.3f           /* of those it glows */
#define SHELL_SPEED      480.0f
#define SHELL_LASTS      6.0f
#define SHELL_BLAST      90.0f          /* m */
#define SHELL_HURTS      45.0f
#define SHIP_LAUNCHES    2.5f           /* s between two */
#define BOSS_TEAM        4              /* of the shells that are for you */
#define BOSS_SHELL       15.0f
#define BOSS_BURSTS      45.0f          /* m. They go off this close to you */
#define RAID_TEAM        3              /* of the shells that are for the city */
#define RAID_BLAST       45.0f          /* m */
#define RAID_CUTS        20.0f          /* m, along a laser */
#define RAID_EVERY       0.15f          /* s between two of those */
#define RAID_SLICES      1.1f           /* s for a line through a house */
#define RAID_LINE        14.0f          /* m, so far past both sides of it */
#define RAID_SWEEPS      130.0f         /* m/s */
#define RAID_REACH       900.0f         /* m from the hull, on the ground */
#define RAID_LAUNCHES    5.0f           /* s between two */
#define RAID_HOLDS       2.5f           /* s that it flies out of the Mothership, before the game takes over */
#define RAID_AT_ONCE     8

/* How far a place is outside of the hull, and which plane is the closest. Less than 0: in it. */
static float from_hull(int i, const float *at, int *plane)
{
    const float *middle = place_of(hunters[i].ufo);
    float off[3], most = -1e30f, d;
    int k;
    for (k = 0; k < 3; k++) off[k] = at[k] - middle[k];
    if (!ships[i].points) { *plane = -1; return sqrtf(dot(off, off)) - hunters[i].half; }
    for (k = 0; k < SHIP_POINTS; k++) if ((d = dot(off, ships[i].way[k]) - ships[i].out[k]) > most) { most = d; *plane = k; }
    return most;
}
/* Where to aim at one: its middle, or the closest part of the hull of a Mothership. Gives how big that is. */
static float spot_on(int i, const float *from, float *to)
{
    int k, n, plane;
    float d;
    memcpy(to, place_of(hunters[i].ufo), 12);
    if (hunters[i].kind != SHIP_KIND || !ships[i].points) return hunters[i].half;
    memcpy(to, from, 12);
    for (n = 0; n < 24 && (d = from_hull(i, to, &plane)) > 0.5f; n++) for (k = 0; k < 3; k++) to[k] -= d * ships[i].way[plane][k];
    return 12;
}

static void add_hull(BYTE *object, const float *middle, int who, int deep)
{
    BYTE *child, *model = *(BYTE **)(object + 0x110);
    const float *at = model ? *(const float **)(model + 0x1c) : NULL;
    unsigned count = at ? *(unsigned *)(model + 0x20) : 0, step = count / 4000 + 1, n;
    int i, j, many = 0;
    if (count && !(object[0x1c] & 8)) {
        float m[16], p[3];
        do_read_matrix(object, m);
        for (n = 0; n < count; n += step) {
            for (j = 0; j < 3; j++) p[j] = at[n * 3] * m[j] + at[n * 3 + 1] * m[4 + j] + at[n * 3 + 2] * m[8 + j] + m[12 + j] - middle[j];
            for (i = 0; i < SHIP_POINTS; i++) ships[who].out[i] = fmaxf(ships[who].out[i], dot(p, ships[who].way[i]));
        }
    }
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) add_hull(child, middle, who, deep + 1);
}
/* Measures the hull once and puts the weapons on the side of the battle. */
static void arm_ship(int i)
{
    static const float where[SHIP_GUNS][2] = {{-0.9f, -0.25f}, {0, -0.35f}, {0.9f, -0.25f}, {-0.45f, 0.2f}, {0.45f, 0.2f}};     /* radians to the side, and up */
    const float *middle = place_of(hunters[i].ufo);
    const float *front = hunters[i].boss ? he_was : war.middle, ahead = atan2f(front[2] - middle[2], front[0] - middle[0]);
    float from[3], far_out = 0, m[16];
    int g, k;
    do_read_matrix(hunters[i].ufo, m);
    for (k = 0; k < SHIP_POINTS; k++) {
        float up = 1 - (k + 0.5f) * 2 / SHIP_POINTS, flat = sqrtf(1 - up * up), turn = k * 2.399963f;
        ships[i].way[k][0] = flat * cosf(turn); ships[i].way[k][1] = up; ships[i].way[k][2] = flat * sinf(turn);
        ships[i].out[k] = -1e30f;
    }
    add_hull(hunters[i].ufo, middle, i, 0);
    ships[i].points = SHIP_POINTS;
    for (k = 0; k < SHIP_POINTS; k++) if (!(ships[i].out[k] > -1e29f)) ships[i].out[k] = hunters[i].half; else far_out = fmaxf(far_out, ships[i].out[k]);
    for (g = 0; g < SHIP_GUNS; g++) {
        const float turn = ahead + (hunters[i].boss && g >= SHIP_LASERS ? 0.7f + (g - SHIP_LASERS) * 3.14159f : hunters[i].raids || hunters[i].boss ? g < SHIP_LASERS ? where[g][0] * 2.3f : where[g][0] * 3.5f : where[g][0]), up = where[g][1];       /* all around for a city */
        float d, way[3] = {cosf(up) * cosf(turn), sinf(up), cosf(up) * sinf(turn)}, reach = 1e30f;
        for (k = 0; k < SHIP_POINTS; k++) if ((d = dot(way, ships[i].way[k])) > 0.05f) reach = fminf(reach, ships[i].out[k] / d);     /* where a line from the middle comes out */
        for (k = 0; k < 3; k++) ships[i].gun[g].at[k] = way[k] * reach;
        for (k = 0; k < 3; k++) ships[i].gun[g].own[k] = dot(ships[i].gun[g].at, m + k * 4) / (dot(m + k * 4, m + k * 4) + 1e-9f);
        ships[i].gun[g].time = g * -0.5f;
        ships[i].gun[g].foe = -1;
        memcpy(from, ships[i].gun[g].at, 12);
        mega->log("the Mothership's %s %d sits at %.0f %.0f %.0f", g < SHIP_LASERS ? "laser" : "cannon", g, from[0], from[1], from[2]);
    }
    mega->log("the Mothership's hull reaches %.0f m, its bottom is %.0f m below the middle", far_out, ships[i].out[SHIP_POINTS - 1]);
}

/* Who still has to come waits in a line, one for each team. */
static int line_up(int side, int kind, int many)
{
    if (war.to_come[side] + many > COUNT(war.line[side])) return 0;
    memmove(war.line[side], war.line[side] + war.used[side], war.to_come[side]);
    war.used[side] = 0;
    memset(war.line[side] + war.to_come[side], kind, many);
    war.to_come[side] += many;
    return 1;
}
/* The one that's on its way: 1 when he's being made already, and otherwise he isn't made any more. */
static int on_his_way(void)
{
    if (!war.next) return 0;
    if (want_spawn && next_kind >= 0) { want_spawn = 0; next_kind = -1; return 0; }
    return spawned.kind >= 0;
}
static void place_war(const BYTE *player)
{
    const float *at = (const float *)(player + 0x194), *look = (const float *)(player + LOOKS_AT);
    int k;
    war.ahead[0] = look[0];
    war.ahead[1] = 0;
    war.ahead[2] = look[2];
    if (!make_unit(war.ahead)) { war.ahead[0] = 1; war.ahead[1] = war.ahead[2] = 0; }
    for (k = 0; k < 3; k++) war.middle[k] = at[k] + war.ahead[k] * WAR_AHEAD;
}
static void new_war(BYTE *player, int crowd)
{
    int k, next = on_his_way() ? war.next : 0;
    for (k = 0; k < COUNT(hunters); k++) if (hunters[k].ufo && hunters[k].team && !hunters[k].leaves) { hunters[k].leaves = 0.001f; hunters[k].firing = 0; }     /* of the war before */
    if (seen_before) unseen = seen_before = 0;
    memset(&war, 0, sizeof war);
    war.next = next;                        /* he fights in this one */
    place_war(player);
    war.on = 1;
    war.crowd = crowd;
    for (k = 0; k < 2; k++) war.small[k] = war_kinds[war_team[k]];
    seen_before = !unseen;
    unseen = 1;
}
static void bring_ships(int ships)
{
    int k;
    war.ships |= ships;
    for (k = 0; k < 2; k++) if (ships >> k & 1) war.to_launch[k] = war_sizes[war_launches];
}
static void start_war(BYTE *player)
{
    int k;
    new_war(player, WAR_AT_ONCE + war_helpers[war_burgers]);
    for (k = 0; k < 2; k++) {
        line_up(k, war.small[k], 1);
        line_up(k, 9, war_helpers[war_burgers]);        /* its Burgers come after the first one */
        line_up(k, war.small[k], war_sizes[war_size] - 1);
    }
    bring_ships(ship_teams[war_ships]);
    mega->log("a war starts, %d x %s against %d x %s", war_sizes[war_size], enemies[war.small[0]].name, war_sizes[war_size], enemies[war.small[1]].name);
    show_banner("WAR", "You're invisible to them. Turn that off in the menu to join the fight", 4000);
}
/* Any kind, but Burgers only help: with nobody else around, two teams of them would never beat each other. */
static int count_kinds(int side, int *many);
static int any_kind(int side)
{
    int many[COUNT(enemies)], i, others = 0, kind;
    count_kinds(side, many);
    for (i = 0; i < COUNT(enemies); i++) if (i != 9) others += many[i];
    do kind = war_kinds[rand() % COUNT(war_kinds)]; while (kind == 9 && (others < 2 || many[9] >= others));
    return kind;
}
/* As many on each side as the menu says, but of kinds nobody picked: 2 or 3 for each team at first, then any. Now and then both get
 * a Mothership. It goes on until he stops it. */
static void random_war(BYTE *player)
{
    int side, k, n, kinds[3], many;
    new_war(player, WAR_MIXED);
    for (side = 0; side < 2; side++) {
        many = 2 + rand() % 2;
        for (k = 0; k < many; k++) {
            kinds[k] = any_kind(side);
            for (n = 0; n < k; n++) if (kinds[n] == kinds[k]) { k--; break; }
        }
        for (k = 0; k < war_sizes[war_size]; k++) line_up(side, kinds[k < many ? k : rand() % many], 1);
        war.small[side] = kinds[rand() % many];
    }
    if (rand() % 3 == 0) bring_ships(3);
    war.endless = 1;
    war.ship_wait = WAR_MORE_SHIPS;
    mega->log("a random war starts, %d on each side%s", war_sizes[war_size], war.ships ? ", with Motherships" : "");
    show_banner("RANDOM WAR", "It goes on until you stop it. You're invisible to them", 4000);
}
/* The ones that are beaten get replaced. */
static void keep_going(BYTE *player, const int *has_ship, float seconds)
{
    int side, missing = 0;
    if (apart(war.middle, (float *)(player + 0x194)) > WAR_LEFT) place_war(player);
    for (side = 0; side < 2; side++) {
        if (war.more_wait[side] > 0) war.more_wait[side] -= seconds;
        if (war.more_wait[side] > 0 || war.alive[side] + war.to_come[side] + (war.next == side + 1) >= war_sizes[war_size]) continue;
        war.small[side] = any_kind(side);
        line_up(side, war.small[side], 1);
        war.more_wait[side] = war.to_come[side] > 1 ? 0 : WAR_MORE;       /* at once while others still wait in front of him */
    }
    if ((war.ship_wait -= seconds) > 0) return;
    war.ship_wait = WAR_MORE_SHIPS;
    for (side = 0; side < 2; side++) if (!has_ship[side] && !(war.ships >> side & 1)) missing |= 1 << side;
    if (missing && (missing != 3 || rand() % 3 == 0)) bring_ships(missing);         /* one alone gets an opponent */
}
static int ship_of(int team);
/* He picks one and its team. Without a war going on this starts one that doesn't end when a team is beaten, so he can send more. */
static void send_fighters(BYTE *player, int side, int kind, int many)
{
    if (!war.on) { new_war(player, WAR_OPEN); war.open = war.begun = 1; }
    else if (war.open && apart(war.middle, (float *)(player + 0x194)) > WAR_FAR) place_war(player);
    if (kind == SHIP_KIND) {
        if (ship_of(side + 1) >= 0 || war.ships >> side & 1 || (war.next == side + 1 && (next_kind == SHIP_KIND || spawned.kind == SHIP_KIND))) { say("%s already has a Mothership", teams[side]); return; }
        many = 1;
        war.small[side] = war_kinds[war_team[side]];
        bring_ships(1 << side);
    } else if (!line_up(side, kind, many)) { say("%s has too many waiting already", teams[side]); return; }
    say("%d %s%s for the %s team", many, enemies[kind].name, many == 1 ? "" : "s", side ? "blue" : "red");
    mega->log("he sends %d x %s to %s", many, enemies[kind].name, teams[side]);
}
/* How many of each kind a team has here and in its line. Gives how many kinds. */
static int count_kinds(int side, int *many)
{
    int i, kinds = 0;
    memset(many, 0, COUNT(enemies) * sizeof *many);
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].team == side + 1 && hunters[i].kind != SHIP_KIND && !hunters[i].leaves && !hunters[i].fell && !is_dying(hunters[i].ufo)) many[hunters[i].kind]++;
    for (i = 0; i < war.to_come[side]; i++) many[war.line[side][war.used[side] + i]]++;
    if (war.next == side + 1 && spawned.kind >= 0 && spawned.kind < COUNT(enemies) && spawned.kind != SHIP_KIND) many[spawned.kind]++;
    for (i = 0; i < COUNT(enemies); i++) kinds += many[i] > 0;
    return kinds;
}
/* They fly off, and what still has to come doesn't. */
static void stop_war(const char *why)
{
    int i;
    if (!war.on) return;
    if (!on_his_way()) war.next = 0;        /* or he leaves as soon as he's there */
    war.on = 0;
    war.to_come[0] = war.to_come[1] = war.to_launch[0] = war.to_launch[1] = war.ships = war.open = war.endless = 0;
    if (seen_before) unseen = seen_before = 0;
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].team && !hunters[i].leaves) { hunters[i].leaves = 0.001f; hunters[i].firing = 0; }
    mega->log("the war ends: %s", why);
}

/* How far a place is from the outside of an enemy. 0 is in it. */
static float from_box(int i, const float *at)
{
    const float *box = box_of(hunters[i].ufo);
    float d, all = 0;
    int k;
    if (hunters[i].kind == SHIP_KIND) return fmaxf(from_hull(i, at, &k), 0);
    for (k = 0; k < 3; k++) { d = fmaxf(fmaxf(box[k] - at[k], at[k] - box[k + 3]), 0); all += d * d; }
    return fminf(sqrtf(all), fmaxf(apart(at, place_of(hunters[i].ufo)) - hunters[i].half * 0.5f, 0));
}

static void wound(int i, float much, int by)
{
    if (!can_fight(i)) return;
    if (by ? hunters[i].guard : is_guarded(i)) { hunters[i].struck_at = hunters[i].age; return; }
    hunters[i].hp -= much * (0.6f + rand() % 81 * 0.01f);       /* so the same war doesn't always end the same */
    if (hunters[i].hp > 0) return;
    hunters[i].fell = 1;
    mega->log("%s's %s is beaten by %s", teams[hunters[i].team - 1], enemies[hunters[i].kind].name, by == 0 ? "you" : teams[by - 1]);
    do_kill(hunters[i].ufo, place_of(hunters[i].ufo));
}

/* A shell of a cannon hits everybody around it. */
/* Only what's above the street breaks. */
static void break_city(const float *where)
{
    float ball[4];
    int was = quiet;
    memcpy(ball, where, 16);
    ball[1] += fmaxf(22 - do_height(where), 0);
    ship_hit(ball);
    quiet = 1;                              /* not his work, so no points */
    do_crash(ball, NULL, 0.7f);
    quiet = was;
}
/* What heat vision does at the end of a line: the plane goes through the eye, or here the gun, and both ends of the line, and
 * everything within 25 m of the middle is cut there. What's above the plane comes off and falls. */
#define SLICE_FORCE      0.1f
#define SLICE_FLAGS      0x1071
#define PLAYER_EYE       0xb3c          /* the game doesn't cut what looks small from here */
#define SLICE_SEEN       150.0f         /* m */
static void game_slice_city(const float *plane, const float *ball)
{
    static const float none[3];
    float kept[4], eye[3], *looks_from = (float *)(GLOBAL(BYTE *, PLAYER) + PLAYER_EYE);
    int k;
    memcpy(kept, &GLOBAL(float, CUT_PLANE), 16);
    memcpy(eye, looks_from, 12);
    if (apart(eye, ball) > SLICE_SEEN) for (k = 0; k < 3; k++) looks_from[k] = ball[k] + (k == 1) * SLICE_SEEN;
    memcpy(&GLOBAL(float, CUT_PLANE), plane, 16);
    ((void (__cdecl *)(const char *, const float *, float, float, int, const float *))AT(DAMAGE))("Villain Sandbox", ball, SLICE_FORCE, 1, SLICE_FLAGS, none);
    memcpy(&GLOBAL(float, CUT_PLANE), kept, 16);
    memcpy(looks_from, eye, 12);
}
static void (*do_slice_city)(const float *, const float *) = game_slice_city;
static int slice_city(const float *gun, const float *from, const float *to)
{
    float a[3], b[3], plane[4], ball[4];
    int k, was = quiet;
    for (k = 0; k < 3; k++) { a[k] = from[k] - gun[k]; b[k] = to[k] - gun[k]; ball[k] = (from[k] + to[k]) / 2; }
    cross(plane, a, b);
    if (!make_unit(plane)) return 0;
    if (plane[1] < 0) for (k = 0; k < 3; k++) plane[k] = -plane[k];
    plane[3] = -dot(plane, ball);
    ball[3] = fminf(fmaxf(SLICE_REACH, apart(from, to) / 2 - 8), 45);
    ship_hit(ball);
    quiet = 1;
    do_slice_city(plane, ball);
    quiet = was;
    return 1;
}
/* How high to cut the house at this place on the street: a bit over halfway up, or 0 when there's none high enough. */
static float slice_height(const float *street)
{
    static const float tries[] = {180, 130, 95, 70, 50, 36, 26};
    unsigned i, house[4];
    for (i = 0; i < COUNT(tries); i++) {
        float ball[4] = {street[0], street[1] + tries[i], street[2], 12};
        if (do_buildings(ball, house, COUNT(house))) return tries[i] * 0.6f;
    }
    return 0;
}
/* The middle of the house at this place and height, and how far it goes to the side. */
static float slice_middle(float *at, const float *side)
{
    float sum[2] = {0}, wide = 0, spots[81][2];
    unsigned house[4], mine;
    int i, k, n, count = 0;
    float ball[4] = {at[0], at[1], at[2], 12};
    if (!do_buildings(ball, &mine, 1)) return 0;
    for (i = 0; i < 81; i++) {
        ball[0] = at[0] + (i % 9 - 4) * 10; ball[2] = at[2] + (i / 9 - 4) * 10; ball[3] = 6;
        n = do_buildings(ball, house, COUNT(house));
        for (k = 0; k < n && house[k] != mine; k++) {}
        if (k == n) continue;
        spots[count][0] = ball[0]; spots[count++][1] = ball[2];
        sum[0] += ball[0]; sum[1] += ball[2];
    }
    if (!count) return 0;
    at[0] = sum[0] / count; at[2] = sum[1] / count;
    for (i = 0; i < count; i++) wide = fmaxf(wide, fabsf((spots[i][0] - at[0]) * side[0] + (spots[i][1] - at[2]) * side[2]));
    return wide;
}
static void shell_bursts(int b, const float *at)
{
    float ball[4];
    int i;
    bolts[b].left = 0;
    memcpy(ball, bolts[b].place, 12);
    ball[3] = 30;
    do_play(BUILDING_BLAST, ball, bolts[b].team == BOSS_TEAM ? 4 : 12, 0, 0);      /* one that goes off next to you shouldn't blind you */
    if (bolts[b].team == RAID_TEAM) ball[3] = RAID_BLAST;
    if (do_height(ball) < 40 && bolts[b].team != BOSS_TEAM) break_city(ball);
    if (bolts[b].team == RAID_TEAM) return;
    for (i = 0; i < COUNT(hunters); i++) if (can_fight(i) && hunters[i].team != bolts[b].team && from_box(i, ball) < SHELL_BLAST) wound(i, bolts[b].hurts * (hunters[i].kind == SHIP_KIND ? 2 : 1), bolts[b].team);
    if (!hidden() && !(health.beaten > 0) && apart(at, ball) < SHELL_BLAST && !hurt(bolts[b].team == BOSS_TEAM ? BOSS_SHELL : 25)) keep_quiet("A cannon hit you!");
}
static void war_bolt(int b, const float *was, const float *at, float seconds)
{
    float before[3];
    int i, k;
    memcpy(before, bolts[b].place, 12);
    for (k = 0; k < 3; k++) bolts[b].place[k] += bolts[b].speed[k] * seconds;
    if (bolts[b].blast > 0 && (bolts[b].left <= 0 || do_height(bolts[b].place) < 3)) { shell_bursts(b, at); return; }
    if (bolts[b].team == RAID_TEAM) return;
    for (i = 0; i < COUNT(hunters); i++) {
        if (!can_fight(i) || hunters[i].team == bolts[b].team) continue;
        if (hunters[i].kind == SHIP_KIND ? from_hull(i, bolts[b].place, &k) > 0 : off_line(place_of(hunters[i].ufo), before, bolts[b].place) > hunters[i].half + BOLT_WIDE) continue;
        if (bolts[b].blast > 0) { shell_bursts(b, at); return; }
        bolts[b].left = 0;
        wound(i, bolts[b].hurts, bolts[b].team);
        return;
    }
    if (hidden() || health.beaten > 0 || off_line(at, before, bolts[b].place) > (bolts[b].team == BOSS_TEAM ? BOSS_BURSTS : BOLT_WIDE)) return;
    if (bolts[b].blast > 0) { shell_bursts(b, at); return; }
    (void)was;
    bolts[b].left = 0;
    if (!hurt(BOLT_HURTS)) keep_quiet("You were shot!");
}
static void fire_bolt(int i, const float *from, const float *to, float turn)
{
    static const float up[3] = {0, 1, 0};
    float way[3], side[3];
    int b, k;
    for (b = 0; b < COUNT(bolts) && bolts[b].left > 0; b++) {}
    if (b == COUNT(bolts)) return;
    for (k = 0; k < 3; k++) way[k] = to[k] - from[k];
    if (!make_unit(way)) return;
    cross(side, up, way);
    if (!make_unit(side)) { side[0] = 1; side[1] = side[2] = 0; }
    memcpy(bolts[b].place, from, 12);
    for (k = 0; k < 3; k++) bolts[b].speed[k] = (way[k] * cosf(turn) + side[k] * sinf(turn)) * BOLT_SPEED;
    bolts[b].left = BOLT_LASTS;
    bolts[b].team = hunters[i].team;
    bolts[b].blast = 0;
    bolts[b].hurts = fighters[fighter_of(hunters[i].kind)].hurts;
}

/* The closest one it can fight. Gives where that is, and how big. */
static int find_foe(BYTE *player, int i, const float *place, float *to, float *wide)
{
    float best = 1e30f, away, spot[3];
    int k, was = hunters[i].foe;
    if (hunters[i].thinks <= 0 || (was >= 0 ? !can_fight(was) || hunters[was].team == hunters[i].team || hunters[was].guard : was != WAR_YOU || hidden() || health.beaten > 0)) {
        hunters[i].thinks = 2 + rand() % 100 * 0.01f;
        hunters[i].foe = -1;
        for (k = 0; k < COUNT(hunters); k++) if (can_fight(k) && hunters[k].team != hunters[i].team) {
            spot_on(k, place, spot);
            away = apart(place, spot) + (hunters[k].kind == SHIP_KIND ? 300 : 0) + (hunters[k].guard ? 5000 : 0);           /* the small ones first, and not what a Burger shields */
            if (away < best) { best = away; hunters[i].foe = k; }
        }
        if (!hidden() && !(health.beaten > 0) && apart(place, (float *)(player + 0x194)) < fminf(best, 3000)) hunters[i].foe = WAR_YOU;
    }
    if (hunters[i].foe == -1) return 0;
    if (hunters[i].foe == WAR_YOU) { memcpy(to, player + 0x194, 12); *wide = 3; }
    else *wide = spot_on(hunters[i].foe, place, to);
    return 1;
}
static void hit_foe(BYTE *player, int i, const float *place, float much, int push)
{
    if (hunters[i].foe >= 0) wound(hunters[i].foe, much, hunters[i].team);
    else if (hunters[i].foe != WAR_YOU || hidden() || health.beaten > 0) return;
    else if (push) knock(player, place, RAM_PUSH, 20, "You were rammed!");
    else hurt(much * 0.3f);
}

static struct { BYTE *ufo; int by; float from[3], way[3]; } ship_cut;       /* done after all enemies had their turn */
static int laser_cuts(int foe, int team, const float *from, const float *to)
{
    int k;
    if (foe < 0 || hunters[foe].kind == SHIP_KIND || hunters[foe].guard || ship_cut.ufo) return 0;        /* a Mothership is too big for that */
    ship_cut.ufo = hunters[foe].ufo;
    ship_cut.by = team;
    for (k = 0; k < 3; k++) { ship_cut.from[k] = from[k]; ship_cut.way[k] = to[k] - from[k]; }
    return 1;
}
static void run_ship(BYTE *player, int i, float seconds)
{
    const int side = hunters[i].team - 1;
    const float *middle = place_of(hunters[i].ufo);
    int g, k, n, h, foe;
    if (!ships[i].points && hunters[i].age > 0.5f) arm_ship(i);
    if (!(war.begun || hunters[i].boss) || !ships[i].points) return;
    for (g = 0; g < SHIP_GUNS; g++) {
        const int laser = g < SHIP_LASERS;
        float from[3], to[3], way[3], away, wide, best = 1e30f, *time = &ships[i].gun[g].time, *end = ships[i].gun[g].end;
        for (k = 0; k < 3; k++) from[k] = middle[k] + ships[i].gun[g].at[k];
        foe = ships[i].gun[g].foe;
        *time += seconds;
        if (foe >= 0 ? !can_fight(foe) || hunters[foe].team == side + 1 : foe == WAR_YOU && (hidden() || health.beaten > 0)) foe = -1;
        if (foe == -1 || (laser && ships[i].gun[g].firing <= 0 && *time > SHIP_RESTS)) {        /* each picks its own */
            foe = -1;
            for (n = 0; n <= COUNT(hunters); n++) {
                if (n == COUNT(hunters)) { if (hidden() || health.beaten > 0) break; memcpy(to, player + 0x194, 12); }
                else { if (!can_fight(n) || hunters[n].team == side + 1) continue; spot_on(n, from, to); }
                for (k = 0; k < 3; k++) way[k] = to[k] - from[k];
                away = sqrtf(dot(way, way));
                if (away > SHIP_REACH || dot(way, ships[i].gun[g].at) < (n < COUNT(hunters) && hunters[n].kind == SHIP_KIND ? -0.8f : 0) * away * sqrtf(dot(ships[i].gun[g].at, ships[i].gun[g].at)) || do_height(to) < 0) continue;     /* not through itself, nor into the ground */
                for (h = 0; h < SHIP_GUNS; h++) if (h != g && ships[i].gun[h].foe == (n == COUNT(hunters) ? WAR_YOU : n)) away += 500;
                if (n < COUNT(hunters) && hunters[n].guard) away += 5000;
                if (away < best) { best = away; foe = n == COUNT(hunters) ? WAR_YOU : n; }
            }
        }
        ships[i].gun[g].foe = foe;
        if (foe == -1) { ships[i].gun[g].firing = 0; *time = fminf(*time, laser ? SHIP_RESTS : SHIP_LOADS - SHIP_CHARGES); continue; }
        if (foe == WAR_YOU) { memcpy(to, player + 0x194, 12); wide = 3; }
        else wide = spot_on(foe, from, to);
        if (laser) {
            float step = 1 - expf(-5 * seconds);
            if (ships[i].gun[g].firing > 0) {
                ships[i].gun[g].firing -= seconds;
                *time = rand() % 60 * -0.01f;
                for (k = 0; k < 3; k++) end[k] += (foe >= 0 ? hunters[foe].speed[k] * seconds : 0) + (to[k] - end[k]) * step;
                if (apart(end, to) > wide + 8) continue;
                if (ships[i].gun[g].slices && laser_cuts(foe, side + 1, from, to)) ships[i].gun[g].slices = 0;      /* one for each ray */
                else if (foe >= 0) wound(foe, SHIP_BURNS * (hunters[foe].kind == SHIP_KIND ? 3 : 1) * seconds, side + 1);
                else if (!hurt(8 * seconds) && hunters[i].boss) keep_quiet("The Mothership's laser hits you! Fly fast");
            } else if (*time > SHIP_RESTS) {
                ships[i].gun[g].firing = SHIP_LASTS;
                ships[i].gun[g].slices = rand() % 100 < SHIP_CUTS;
                for (k = 0; k < 3; k++) end[k] = to[k] + rand() % 100 - 50;
            }
        } else if (*time > SHIP_LOADS) {
            *time = rand() % 100 * -0.01f;
            for (n = 0; n < COUNT(bolts) && bolts[n].left > 0; n++) {}
            if (n == COUNT(bolts)) continue;
            for (away = apart(from, to), k = 0; k < 3; k++) way[k] = to[k] + (foe >= 0 ? hunters[foe].speed[k] : hunters[i].boss ? he_goes[k] : 0) * away / SHELL_SPEED * 0.8f - from[k];
            if (!make_unit(way)) continue;
            memcpy(bolts[n].place, from, 12);
            for (k = 0; k < 3; k++) bolts[n].speed[k] = way[k] * SHELL_SPEED;
            bolts[n].left = SHELL_LASTS;
            bolts[n].team = hunters[i].boss ? BOSS_TEAM : side + 1;
            bolts[n].hurts = SHELL_HURTS;
            bolts[n].blast = SHELL_BLAST;
            do_play(ERUPTION, from, 12, 3, 2 | 4);       /* only its sound, a deep boom */
        }
    }
}
/* One that you spawned yourself, with the city as its target. The game flies it, and the mod fires. */
static void run_raid(BYTE *player, int i, List *list, float seconds)
{
    static const float still[4] = {0, 0, 0, 1};
    static const int small_ones[] = {5, 4, 1, 7, 13, 2, 3};
    BYTE *ufo = hunters[i].ufo;
    const float *middle = place_of(ufo);
    float m[16];
    int g, j, k, n;
    hunters[i].age += seconds;
    if (hunters[i].kind != SHIP_KIND) {             /* it was launched: straight out, and then it's an enemy like any other */
        const int from = hunters[i].foe;
        if (!hunters[i].steered) {
            if (from < 0 || hunters[from].kind != SHIP_KIND || !hunters[from].ufo || !ships[from].points || is_dying(hunters[from].ufo)) { hunters[i].ufo = NULL; return; }
            g = rand() % SHIP_LASERS;
            for (k = 0; k < 3; k++) { hunters[i].place[k] = place_of(hunters[from].ufo)[k] + ships[from].gun[g].at[k]; hunters[i].speed[k] = ships[from].gun[g].at[k]; }
            if (make_unit(hunters[i].speed)) for (k = 0; k < 3; k++) hunters[i].speed[k] *= 120;
            hunters[i].steered = 1;
        }
        for (k = 0; k < 3; k++) hunters[i].place[k] += hunters[i].speed[k] * seconds;
        if (do_height(hunters[i].place) < 80) hunters[i].speed[1] = 40;
        memcpy(ufo + UFO_PLACE, hunters[i].place, 12);
        for (k = 0; k < 3; k++) ((float *)(ufo + UFO_SPEED))[k] = hunters[i].speed[k] * seconds;
        do_move(ufo, hunters[i].place, still);
        if (hunters[i].age > RAID_HOLDS && (*(int *)(ufo + UFO_STATE_NOW) == 0 || hunters[i].age > 4 * RAID_HOLDS)) { mega->log("enemy %p is on its own now, state %d", ufo, *(int *)(ufo + UFO_STATE_NOW)); hunters[i].ufo = NULL; }
        return;
    }
    if (do_height(middle) > 6000 || *(int *)(ufo + UFO_STATE_NOW) == 3) { hunters[i].time = 0; return; }        /* still on its way */
    if ((hunters[i].time += seconds) < 1) return;
    if (!ships[i].points) { const float *box = box_of(ufo); hunters[i].half = fmaxf(box[3] - box[0], box[5] - box[2]) / 2; arm_ship(i); ships[i].launched = war_sizes[war_launches]; }
    do_read_matrix(ufo, m);
    for (g = 0; g < SHIP_GUNS; g++) {
        float *at = ships[i].gun[g].at, *end = ships[i].gun[g].end, *time = &ships[i].gun[g].time, from[3], way[3], tall[3], high, best, was = *time;
        for (k = 0; k < 3; k++) at[k] = ships[i].gun[g].own[0] * m[k] + ships[i].gun[g].own[1] * m[4 + k] + ships[i].gun[g].own[2] * m[8 + k];
        for (k = 0; k < 3; k++) from[k] = middle[k] + at[k];
        *time += seconds;
        if (ships[i].gun[g].firing > 0) {           /* the ray goes over the city */
            float ball[4];
            ships[i].gun[g].firing -= seconds;
            if (ships[i].gun[g].slices) {           /* along a line through a house, and at the end of it the house is cut */
                float *line = ships[i].gun[g].line, part = fminf(*time / RAID_SLICES, 1);
                for (k = 0; k < 3; k++) end[k] = line[k] + (line[3 + k] - line[k]) * part;
                if (part >= 1) { slice_city(from, line, line + 3); ships[i].gun[g].firing = 0; *time = rand() % 100 * -0.01f; }
                continue;
            }
            for (k = 0; k < 3; k++) end[k] += hunters[i].out[k] * (g & 1 ? 1 : -1) * RAID_SWEEPS * seconds;
            if ((int)(*time / RAID_EVERY) != (int)(was / RAID_EVERY)) {
                end[1] -= do_height(end);
                memcpy(ball, end, 12);
                ball[3] = RAID_CUTS;
                break_city(ball);
            }
            if (ships[i].gun[g].firing <= 0) *time = rand() % 100 * -0.01f;
            continue;
        }
        if (*time < (g < SHIP_LASERS ? SHIP_RESTS : SHIP_LOADS)) continue;
        best = 0;
        for (j = 0; j < 12; j++) {                  /* a place in front of the weapon, best one with a house */
            const float turn = atan2f(at[2], at[0]) + (rand() % 200 - 100) * 0.008f, far_off = 100 + rand() % 800 * (RAID_REACH / 900);
            float ball[4];
            unsigned house[4];
            ball[0] = from[0] + cosf(turn) * far_off; ball[1] = from[1]; ball[2] = from[2] + sinf(turn) * far_off;
            ball[1] -= do_height(ball);
            ball[3] = 30;
            if (g < SHIP_LASERS && (high = slice_height(ball)) > best) { best = high; memcpy(tall, ball, 12); }     /* a laser wants a high one */
            memcpy(way, ball, 12);
            if (g >= SHIP_LASERS && do_buildings(ball, house, COUNT(house))) break;
        }
        if (g < SHIP_LASERS) {
            float turn = rand() % 628 * 0.01f;
            ships[i].gun[g].slices = best > 0;
            if (best > 0) {                         /* from one side of it to the other, as seen from the gun */
                float *line = ships[i].gun[g].line, side[3] = {from[2] - tall[2], 0, tall[0] - from[0]};
                if (!make_unit(side)) side[0] = 1;
                tall[1] += best;
                high = slice_middle(tall, side) + RAID_LINE;
                for (k = 0; k < 3; k++) { line[k] = tall[k] - side[k] * high; line[3 + k] = tall[k] + side[k] * high; }
                memcpy(end, line, 12);
                ships[i].gun[g].firing = 2 * RAID_SLICES;
                *time = 0;
                continue;
            }
            memcpy(end, way, 12);
            hunters[i].out[0] = cosf(turn); hunters[i].out[1] = 0; hunters[i].out[2] = sinf(turn);
            ships[i].gun[g].firing = SHIP_LASTS;
            *time = 0;
            continue;
        }
        *time = rand() % 100 * -0.01f;
        for (n = 0; n < COUNT(bolts) && bolts[n].left > 0; n++) {}
        for (k = 0; k < 3; k++) way[k] -= from[k];
        if (n == COUNT(bolts) || !make_unit(way)) continue;
        memcpy(bolts[n].place, from, 12);
        for (k = 0; k < 3; k++) bolts[n].speed[k] = way[k] * SHELL_SPEED;
        bolts[n].left = SHELL_LASTS;
        bolts[n].team = RAID_TEAM;
        bolts[n].hurts = 0;
        bolts[n].blast = SHELL_BLAST;
        do_play(ERUPTION, from, 12, 3, 2 | 4);       /* only its sound, a deep boom */
    }
    if ((ships[i].wait += seconds) < RAID_LAUNCHES || !ships[i].launched || war.on || want_spawn || spawned.kind >= 0 || !list || list->count >= RAID_AT_ONCE) return;
    ships[i].wait = 0;
    ships[i].launched--;
    next_raider = i;
    next_kind = small_ones[rand() % COUNT(small_ones)];
    want_spawn = 1;
    (void)player;
    mega->log("the Mothership launches a %s against the city, %d left", enemies[next_kind].name, ships[i].launched);
}
static int ship_of(int team) { int i; for (i = 0; i < COUNT(hunters); i++) if (can_fight(i) && hunters[i].kind == SHIP_KIND && hunters[i].team == team) return i; return -1; }

/* The lit panels under a Mothership are one model that all of them share. The game paints it again for every one that attacks a city,
 * and leaves it the way it was then: gray, or not there at all. In a war it doesn't paint it. So each team has a copy in its own
 * colour, and while its ship is drawn, that stands in for the model. */
#define RUNES_DRAW_SLOT  0xa053e0       /* CUfoRunes draws: thiscall(runes) */
#define RUNES_MODEL      0xa8bc84
#define COPY_MODEL       0x861fa0       /* thiscall(model, from, 1, 1, -1) */
#define MODEL_COLOURS    0x40           /* 4 bytes for each point, and how many */
#define MODEL_CARD       0x124          /* the video card's copy of those */
#define FILL_CARD        0x8ab8f0       /* thiscall(card, from, bytes, 1) */
static void (__thiscall *real_runes_draw)(BYTE *);
static struct { BYTE *model, *of, *ship; } runes_of[2];        /* for each team the copy, the model it was made from, and its last ship */

/* The team of a Mothership, or 0. */
static int panel_team(BYTE *ufo)
{
    int i, k;
    for (i = 0; ufo && i < COUNT(hunters); i++) {
        if (hunters[i].ufo != ufo) continue;
        for (k = 0; k < 2; k++) if (hunters[i].team == k + 1) runes_of[k].ship = ufo; else if (runes_of[k].ship == ufo) runes_of[k].ship = NULL;
        return hunters[i].team;
    }
    for (k = 0; ufo && k < 2; k++) if (runes_of[k].ship == ufo && is_dying(ufo)) return k + 1;     /* one that's falling keeps its colour */
    return 0;
}

static BYTE *game_copy_runes(BYTE *from, unsigned colour)
{
    BYTE *model = NULL;
    unsigned *colours, count = *(unsigned *)(from + MODEL_COLOURS + 4), i;
    ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(&model, (const char *)AT(0xa5c66b));
    if (!model) return NULL;
    ((void (__thiscall *)(BYTE *, BYTE *, int, int, int))AT(COPY_MODEL))(model, from, 1, 1, -1);
    colours = *(unsigned **)(model + MODEL_COLOURS);
    if (!colours || *(unsigned *)(model + MODEL_COLOURS + 4) != count) { drop_model(&model); return NULL; }
    for (i = 0; i < count; i++) colours[i] = colour;
    ((void (__thiscall *)(BYTE *, const void *, unsigned, int))AT(FILL_CARD))(model + MODEL_CARD, colours, 4 * count, 1);
    *(int *)(model + MODEL_CARD + 0x28) = -1;
    *(int *)(model + MODEL_CARD + 0x2c) = 4;
    mega->log("a Mothership gets panels of its own, %u points in %08x", count, colour);
    return model;
}
static BYTE *(*do_copy_runes)(BYTE *, unsigned) = game_copy_runes;

static BYTE *team_runes(int team)
{
    static const unsigned colours[2] = {0xfff80c0c, 0xff3f3ff8};
    BYTE *from = GLOBAL(BYTE *, RUNES_MODEL);
    int k = team - 1;
    if (!from || !*(unsigned *)(from + MODEL_COLOURS + 4)) return NULL;
    if (runes_of[k].of == from) return runes_of[k].model;
    if (runes_of[k].model) drop_model(&runes_of[k].model);
    runes_of[k].of = from;
    return runes_of[k].model = do_copy_runes(from, colours[k]);
}

static void __attribute__((thiscall, force_align_arg_pointer)) my_runes_draw(BYTE *runes)
{
    BYTE *shared = GLOBAL(BYTE *, RUNES_MODEL), *own = NULL;
    int team = panel_team(*(BYTE **)(runes + ATTACK_OF));
    if (team) own = team_runes(team);
    if (own) GLOBAL(BYTE *, RUNES_MODEL) = own;
    real_runes_draw(runes);
    GLOBAL(BYTE *, RUNES_MODEL) = shared;
}

static int connect_runes(void)
{
    void **slot = (void **)AT(RUNES_DRAW_SLOT);
    DWORD old;
    if (*slot != (void *)AT(0x651e40) || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return 0;
    real_runes_draw = (void (__thiscall *)(BYTE *))*slot;
    *slot = (void *)my_runes_draw;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return 1;
}

/* How much room there is between this Mothership and the other team's, more than there has to be, and the way from there to here. */
static float ship_room(int i, const float *place, float *way)
{
    int n = ship_of(3 - hunters[i].team);
    float away;
    if (n < 0 || !hunters[n].steered) return 1e30f;
    way[0] = place[0] - hunters[n].place[0];
    way[1] = 0;
    way[2] = place[2] - hunters[n].place[2];
    away = sqrtf(dot(way, way));
    if (!make_unit(way)) { way[0] = -war.ahead[2]; way[2] = war.ahead[0]; }
    return away - hunters[i].half - hunters[n].half - SHIP_APART;
}

/* Gives 0 when it's over for this one. */
static int run_fighter(BYTE *player, int i, const float *his_speed, float seconds)
{
    static const float still[4] = {0, 0, 0, 1};
    const int f = fighter_of(hunters[i].kind), style = fighters[f].style;
    BYTE *ufo = hunters[i].ufo;
    float place[3], to[3], way[3], want[3] = {0}, away = 0, wide = 0, low, high, half, touch, *speed = hunters[i].speed;
    const float *goes = still;              /* how fast its foe is */
    int k, n, has;
    hunters[i].age += seconds;
    hunters[i].thinks -= seconds;
    if (hunters[i].rest > 0) hunters[i].rest -= seconds;
    if (!hunters[i].hp && !hunters[i].fell) {       /* a new one: in the line of its team */
        const float *box = box_of(ufo), side = hunters[i].team == 1 ? -0.5f : 0.5f, along = rand() % 400 - 150.0f;
        half = fmaxf(fmaxf(box[3] - box[0], box[4] - box[1]), box[5] - box[2]) / 2;
        hunters[i].half = half > 1 && (half < 200 || hunters[i].kind == SHIP_KIND) ? half : 10;
        if (style == FIGHTS_WORM) hunters[i].half = fmaxf(hunters[i].half, WORM_THICK);
        hunters[i].hp = fighters[f].hp;
        hunters[i].time = rand() % 100 * -0.01f;
        place[0] = war.middle[0] - war.ahead[2] * side * WAR_APART + war.ahead[0] * along;
        place[1] = war.middle[1];
        place[2] = war.middle[2] + war.ahead[0] * side * WAR_APART + war.ahead[2] * along;
        place[1] += (style == FIGHTS_WORM ? -WORM_DEEP - hunters[i].half : hunters[i].kind == LASER_KIND ? LASER_STANDS : 200 + rand() % 200 + hunters[i].half) - do_height(place);
        if (style == FIGHTS_SHIP) {
            for (k = 0; k < 3; k += 2) place[k] = war.middle[k] + war.ahead[k] * (hunters[i].half * 0.8f + 900) + (k ? war.ahead[0] : -war.ahead[2]) * side * 2 * (hunters[i].half + SHIP_APART * 0.6f);
            if ((touch = ship_room(i, place, way)) < 0) for (k = 0; k < 3; k += 2) place[k] -= way[k] * touch;
            place[1] = war.middle[1];
            place[1] += SHIP_HIGH + fminf(box[4] - box[1], 1500) / 2 - do_height(place);
            mega->log("the Mothership is %.0f x %.0f x %.0f m", box[3] - box[0], box[4] - box[1], box[5] - box[2]);
        } else if (hunters[i].launched && (n = ship_of(hunters[i].team)) >= 0 && ships[n].points) {
            const float *out = ships[n].gun[rand() % SHIP_LASERS].at;
            for (k = 0; k < 3; k++) { way[k] = war.middle[k] - (place_of(hunters[n].ufo)[k] + out[k]); }
            if (!make_unit(way)) way[1] = -1;
            for (k = 0; k < 3; k++) { place[k] = place_of(hunters[n].ufo)[k] + out[k] + way[k] * (hunters[i].half + 10); speed[k] = way[k] * 250; }
            mega->log("the Mothership launches a %s", enemies[hunters[i].kind].name);
        }
        memcpy(hunters[i].place, place, 12);
        hunters[i].steered = 1;
    }
    if (hunters[i].steered) memcpy(place, hunters[i].place, 12);
    else memcpy(place, place_of(ufo), 12);
    half = hunters[i].half;
    if (hunters[i].fell) {                  /* it should be dying now */
        if (++hunters[i].tries < 30) { if (hunters[i].tries % 10 == 0) do_kill(ufo, place); return 1; }
        do_remove(*(BYTE **)(player + 0x610), ufo);
        return 0;
    }
    if (hunters[i].leaves) {
        hunters[i].leaves += seconds;
        if (hunters[i].leaves > HUNT_LEAVES) { do_remove(*(BYTE **)(player + 0x610), ufo); return 0; }
        for (k = 0; k < 3; k++) speed[k] = k == 1 ? hunters[i].leaves * (style == FIGHTS_WORM ? -100 : 100) : speed[k] * expf(-seconds);
    } else if (style == FIGHTS_SHIP) {
        int plane;
        for (k = 0; k < 3; k++) way[k] = k == 1 ? 0 : war.middle[k] - place[k];
        away = from_hull(i, war.middle, &plane);
        make_unit(way);
        away = war.begun ? fmaxf(fminf((away - SHIP_NEAR) / 4, fighters[f].speed), 0) : 0;
        if ((touch = ship_room(i, place, to)) < 0) { memcpy(way, to, sizeof way); away = fminf(-touch / 4, fighters[f].speed); }
        else away = fminf(away, touch / 4);
        for (k = 0; k < 3; k++) speed[k] += (way[k] * away - speed[k]) * (1 - expf(-seconds));
        run_ship(player, i, seconds);
    } else {
        has = war.begun && find_foe(player, i, place, to, &wide);
        if (has) goes = hunters[i].foe == WAR_YOU ? his_speed : hunters[hunters[i].foe].speed;
        if (!has) {                         /* the others aren't there yet: it faces them */
            for (k = 0; k < 3; k++) to[k] = war.middle[k] + (place[k] - war.middle[k]) * -0.01f;
            to[1] = place[1];
            hunters[i].firing = 0;
        }
        for (k = 0; k < 3; k++) way[k] = to[k] - place[k];
        away = sqrtf(dot(way, way));
        touch = !has ? 1e9f : hunters[i].foe == WAR_YOU ? away - half : fmaxf(from_box(hunters[i].foe, place) - half * 0.8f, 0);
        if (style == FIGHTS_WORM) {
            hunters[i].age = fmaxf(hunters[i].age, 1);
            if (!has && !war.begun) hunters[i].time = 0;       /* it waits under the ground */
            run_worm(player, i, place, to, goes, seconds);
            if (has && touch < 12 && hunters[i].rest <= 0) { hunters[i].rest = 2; do_play(BUILDING_BLAST, to, 5, 0, 0); hit_foe(player, i, place, fighters[f].hurts, 1); }
        } else {
            if (away > 0.1f) for (k = 0; k < 3; k++) way[k] /= away;
            if (hunters[i].kind == 9 && (n = guards_who(i)) >= 0) {
                float post[3];
                guard_post(i, n, war.middle, seconds, post);
                for (k = 0; k < 3; k++) want[k] = post[k] - place[k];
                float far_off = sqrtf(dot(want, want));
                for (k = 0; k < 3; k++) want[k] *= fminf(1.5f, fighters[f].speed * 1.4f / (far_off + 0.1f));
                hunters[i].firing = 0;
            } else if (!has) for (k = 0; k < 3; k++) want[k] = war.begun ? way[k] * fminf(away, fighters[f].speed) : 0;
            else if (style == FIGHTS_CLOSE) {
                if (hunters[i].rest > 0.6f) memcpy(want, speed, 12);        /* it bounced off */
                else for (k = 0; k < 3; k++) want[k] = way[k] * fighters[f].speed;
                if (has && touch < 6 && hunters[i].rest <= 0.3f) {
                    hunters[i].rest = 1.4f;
                    do_play(BUILDING_BLAST, to, 3, 0, 0);
                    hit_foe(player, i, place, fighters[f].hurts, 1);
                    for (k = 0; k < 3; k++) want[k] = speed[k] = -way[k] * fighters[f].speed * 0.6f + (rand() % 100 - 50) + (k == 1 ? 60 : 0);
                }
            } else if (style == FIGHTS_SLAM) {
                float side = sqrtf((to[0] - place[0]) * (to[0] - place[0]) + (to[2] - place[2]) * (to[2] - place[2]));
                hunters[i].time += seconds;
                if (hunters[i].burst) {     /* down it goes */
                    want[1] = -SLAM_FALLS;
                    if ((has && touch < 10) || do_height(place) - half < 10 || hunters[i].time > 3) {
                        do_play(BUILDING_BLAST, place, 6, 0, 0);
                        for (k = 0; k < COUNT(hunters); k++) if (can_fight(k) && hunters[k].team != hunters[i].team && from_box(k, place) < half + 60) wound(k, fighters[f].hurts, hunters[i].team);
                        if (hunters[i].foe == WAR_YOU && away < half + 60) hit_foe(player, i, place, 0, 1);
                        hunters[i].burst = 0;
                        hunters[i].time = 0;
                        memset(speed, 0, 12);
                    }
                } else {
                    to[1] += SLAM_HIGH;
                    for (k = 0; k < 3; k++) want[k] = to[k] - place[k];
                    if (make_unit(want)) for (k = 0; k < 3; k++) want[k] *= fighters[f].speed;
                    if (has && side < 50 && place[1] > to[1] - SLAM_HIGH / 2 && hunters[i].time > 1.5f) { hunters[i].burst = 1; hunters[i].time = 0; }
                }
            } else {                        /* it stays at a distance and goes around it */
                float reach = hunters[i].kind == 7 ? CROWN_CHASES : style == FIGHTS_RAY ? 450 : 400, in = has ? fmaxf(fminf((away - wide - reach) / 100, 1), -1) : 0, round = i & 1 ? 0.6f : -0.6f;
                want[0] = (way[0] * in - way[2] * round) * fighters[f].speed;
                want[1] = way[1] * in * fighters[f].speed;
                want[2] = (way[2] * in + way[0] * round) * fighters[f].speed;
                hunters[i].time += seconds;
                if (hunters[i].firing > 0) {
                    float step = 1 - expf(-4 * seconds);
                    hunters[i].firing -= seconds;
                    for (k = 0; k < 3; k++) hunters[i].end[k] += goes[k] * seconds + (to[k] - hunters[i].end[k]) * step;
                    if (has && apart(hunters[i].end, to) < wide + 8) {
                        if (hunters[i].slices && laser_cuts(hunters[i].foe, hunters[i].team, place, to)) hunters[i].slices = 0;
                        else hit_foe(player, i, place, fighters[f].hurts * seconds, 0);
                    }
                } else if (has && hunters[i].time > WAR_RESTS && away < WAR_REACH + wide) {
                    hunters[i].time = 0;
                    if (style == FIGHTS_RAY) { hunters[i].firing = WAR_RAY; hunters[i].slices = hunters[i].kind == LASER_KIND && rand() % 100 < WALKER_CUTS; for (k = 0; k < 3; k++) hunters[i].end[k] = to[k] + rand() % 80 - 40; }
                    else for (k = 0; k < 3; k++) to[k] += goes[k] * (away / BOLT_SPEED) * (0.5f + rand() % 60 * 0.01f);       /* some of them miss */
                    if (style == FIGHTS_FAR) for (n = hunters[i].kind == 13 ? 2 : 1, k = -n; k <= n; k++) fire_bolt(i, place, to, k * 0.03f);
                }
            }
            for (k = 0; k < COUNT(hunters); k++) {          /* not through its own team */
                float off[3], room;
                if (k == i || !can_fight(k)) continue;
                if (hunters[k].kind == SHIP_KIND) {         /* around a Mothership, not through it */
                    if (hunters[i].kind == LASER_KIND || !ships[k].points || (style == FIGHTS_CLOSE && k == hunters[i].foe)) continue;
                    room = from_hull(k, place, &n);
                    if (room < half + 40 && n >= 0) for (has = n, n = 0; n < 3; n++) want[n] += ships[k].way[has][n] * 300;
                    continue;
                }
                if (hunters[k].team != hunters[i].team) continue;
                for (n = 0; n < 3; n++) off[n] = place[n] - place_of(hunters[k].ufo)[n];
                room = sqrtf(dot(off, off));
                if (room > half + hunters[k].half + 40 || !make_unit(off)) continue;
                for (n = 0; n < 3; n++) want[n] += off[n] * 120;
            }
            {                               /* the battle stays about where it started, so you can watch it */
                float off[3] = {war.middle[0] - place[0], 0, war.middle[2] - place[2]}, far_off = sqrtf(dot(off, off));
                if (far_off > WAR_ROOM && !(hunters[i].kind == 9 && hunters[i].ward) && (style == FIGHTS_FAR || style == FIGHTS_RAY || hunters[i].foe == -1)) for (k = 0; k < 3; k++) want[k] += off[k] / far_off * fighters[f].speed * fminf((far_off - WAR_ROOM) / 200, 1.5f);
            }
            for (k = 0; k < 3; k++) speed[k] += (want[k] - speed[k]) * (1 - expf((hunters[i].burst ? -8 : -2.5f) * seconds));
            if (hunters[i].kind == LASER_KIND) speed[1] = 0;
        }
    }
    if (style != FIGHTS_WORM || hunters[i].leaves) for (k = 0; k < 3; k++) place[k] += speed[k] * seconds;
    if (!hunters[i].leaves && style != FIGHTS_WORM && style != FIGHTS_SHIP) {
        if (hunters[i].kind == LASER_KIND) place[1] += (LASER_STANDS - do_height(place)) * (1 - expf(-1.5f * seconds));
        else {
            high = do_height(place) - half;
            low = style == FIGHTS_SLAM && hunters[i].burst ? 0 : 60;
            if (high < low) { place[1] += fminf(low - high, 90 * seconds + (high < 0 ? -high : 0)); if (speed[1] < 0) speed[1] = 0; }
        }
        if (hunters[i].kind != LASER_KIND && hunters[i].kind != 10 && away > 1) face_him(i, place, to, seconds);
    }
    memcpy(ufo + UFO_PLACE, place, 12);
    for (k = 0; k < 3; k++) ((float *)(ufo + UFO_SPEED))[k] = speed[k] * seconds;
    memcpy(hunters[i].place, place, 12);
    hunters[i].steered = 1;
    do_move(ufo, place, hunters[i].faces ? hunters[i].turn : still);
    return 1;
}

/* Who is left, who comes next, and who won. */
static void run_war(List *list, float seconds)
{
    char big[32], small[96];
    int i, side, left[2], has_ship[2], room[2];
    if (rogue.on || (!war.on && !(war.over > 0))) return;
    if (war.over > 0) { if ((war.over -= seconds) <= 0) { war.on = 1; stop_war("the winners had their moment"); } return; }
    war.alive[0] = war.alive[1] = 0;
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].team && !hunters[i].leaves && !is_dying(hunters[i].ufo) && !hunters[i].fell && hunters[i].kind != SHIP_KIND) war.alive[hunters[i].team - 1]++;
    for (i = 0; i < 2; i++) {
        has_ship[i] = ship_of(i + 1) >= 0;
        if (!has_ship[i] && !(war.ships >> i & 1) && war.next != i + 1 && war.to_launch[i]) { mega->log("%s's Mothership is gone, %d stay on board", teams[i], war.to_launch[i]); war.to_launch[i] = 0; }
        left[i] = war.alive[i] + war.to_come[i] + (war.next == i + 1) + has_ship[i] + (war.ships >> i & 1);
        war.launch_wait[i] -= seconds;
        room[i] = war.alive[i] < war.crowd + (ship_of(2 - i) < 0 ? 2 : 0);
    }
    if (!war.next || want_spawn || spawned.kind >= 0) war.lost = 0;
    else if ((war.lost += seconds) > 1) {   /* the game was paused just then, and he never came: once more */
        if (war.asked == SHIP_KIND) war.ships |= 1 << (war.next - 1);
        else if (war.launches) war.to_launch[war.next - 1]++;
        else line_up(war.next - 1, war.asked, 1);
        war.next = war.launches = 0;
        war.lost = 0;
    }
    if (war.endless) keep_going(GLOBAL(BYTE *, PLAYER), has_ship, seconds);
    else if (left[0] && left[1]) war.met = 1;
    else if (war.met || !war.open) {
        int many[COUNT(enemies)], kinds, n = 0;
        side = left[0] ? 0 : 1;
        if (!left[0] && !left[1]) { strcpy(big, "NOBODY WINS"); strcpy(small, "They beat each other"); }
        else {
            for (kinds = count_kinds(side, many), i = 0; i < COUNT(enemies); i++) if (many[i]) n = i;
            i = war.alive[side] + war.to_come[side];
            snprintf(big, sizeof big, "%s TEAM WINS", side ? "BLUE" : "RED");
            snprintf(small, sizeof small, "%d %s%s%s left", i, kinds == 1 ? enemies[n].name : "fighter", i == 1 ? "" : "s", has_ship[side] ? " and the Mothership" : "");
            if (!i) strcpy(small, "Only the Mothership is left");
        }
        show_banner(big, small, 5000);
        mega->log("%s, %s", big, small);
        war.met = 0;
        if (!war.open) { war.on = 0; war.over = WAR_ENDS; return; }
    }
    if (!war.endless && !left[0] && !left[1]) { stop_war("nobody is left"); return; }
    if (!war.begun) {
        const int all = smaller(war.crowd, smaller(war.alive[0] + war.to_come[0], war.alive[1] + war.to_come[1]));
        war.time += seconds;
        if ((war.alive[0] >= all && war.alive[1] >= all && !war.ships && !war.next && war.time > 3) || (war.time > WAR_GATHERS && war.alive[0] && war.alive[1])) { war.begun = 1; mega->log("both teams are there, the fight begins"); }
    }
    if ((war.wait -= seconds) > 0 || want_spawn || spawned.kind >= 0 || war.next || !list || list->count >= COUNT(hunters) - 1) return;
    if (war.ships) {                        /* those come first */
        side = !(war.ships & 1);
        war.ships &= ~(1 << side);
        war.next = side + 1;
        war.wait = 0.4f;
        next_kind = war.asked = SHIP_KIND;
        want_spawn = 1;
        return;
    }
    for (side = 0; side < 2; side++) {
        if (!war.begun || !war.to_launch[side] || !has_ship[side] || !room[side] || war.launch_wait[side] > 0) continue;
        war.launch_wait[side] = SHIP_LAUNCHES;
        war.to_launch[side]--;
        war.launches = 1;
        war.next = side + 1;
        next_kind = war.asked = war.small[side];
        want_spawn = 1;
        return;
    }
    side = war.alive[0] > war.alive[1] || !war.to_come[0];
    if (!war.to_come[side] || war.alive[side] >= war.crowd) side = !side;
    if (!war.to_come[side] || war.alive[side] >= war.crowd) return;
    war.wait = 0.2f;
    war.to_come[side]--;
    war.next = side + 1;
    next_kind = war.asked = war.line[side][war.used[side]++];
    want_spawn = 1;
}


/* Every enemy has a place it wants to be, and the game moves it there each frame, whatever the mod did. So for one that's after
 * you, only the turn of that move counts. */
void *move_go;
__attribute__((naked)) void game_moves(void)
{
    __asm__("pushl %ebp\n\tmovl %esp, %ebp\n\tandl $-16, %esp\n\tjmp *_move_go");
}

static void (__thiscall *move_it)(BYTE *, const float *, const float *);
static void __attribute__((thiscall, force_align_arg_pointer)) my_move_object(BYTE *object, const float *place, const float *turn)
{
    int i;
    for (i = 0; i < COUNT(hunters); i++) {
        if (hunters[i].ufo != object || !hunters[i].steered || is_dying(object) || is_dazed(object)) continue;
        if (place != hunters[i].place && apart(place, hunters[i].place) > 0.01f) { hunters[i].pulled++; place = hunters[i].place; }
        if (hunters[i].faces) turn = hunters[i].turn;
        break;
    }
    move_it(object, place, turn);
}

/* ---- enemies cut in half by heat vision. An enemy is a few objects that hang on each other, each with a model. The ones that are
 * all on one side of the cut go to that half as they are, the others go through the plane, like a planet does, with a glowing side
 * where they were cut. The game's own enemy is taken away, and the halves fall and blow up where they land. */
#define HALF_PARTS       96
#define SLICE_ENOUGH     0.8f           /* how far the ray has to go over it. 2 is from edge to edge */
#define SLICE_LEAST      0.25f          /* and when it leaves it */
#define SLICE_MOST       0.35f          /* this turn is enough for one that fills the view */
#define SLICE_WAITS      0.35f          /* s, that a dead one waits for the ray to go over it, for the way of the cut */
#define HALVES_PART      9.0f           /* m/s, from each other */
#define HALVES_PULL      26.0f          /* m/s each second */
#define HALVES_FASTEST   105.0f
#define HULL_THICK       0.07f          /* of the way to the middle, how thick its shell is where it was cut */
#define HULL_DEEP        0.08f          /* of its size, how far the inside lies behind that */
#define HULL_DECKS       11             /* rooms along its longest side */
#define HULL_HOT         0.05f          /* like HULL_THICK, how far the edge glows */
#define HALVES_HUGE      100.0f         /* m from its middle. Where a bigger one lands, the game would cut the half itself into pieces, for up to 27 s */
#define HALVES_POINTS    64             /* the outermost points of each, for when they touch */
#define HALVES_BOUNCE    0.15f
#define HALVES_GRIP      0.35f          /* how much they slow each other down where they slide */
#define HALVES_TURN      1.2f           /* radians/s at most */
#define HALVES_LIGHT     30.0f          /* m from its middle. Bigger ones turn slower */
#define HALVES_OPEN      2.5f           /* times as fast when cut from top to bottom: they fall open like a book */
#define HALVES_FLASH     "planetary_explosion"  /* a glow that gets brighter for 6 s, then a flash */
#define HALVES_LIE       6.0f           /* s, that a huge one lies on the ground before it blows up */
#define HALVES_CRUSH     0.25f          /* s, between the places it crushes */
#define HALVES_PIT       1.05f          /* of its size: the crater of a huge one, or it would hide it */
#define HALVES_PIT_SIDE  0.72f          /* when it was cut from top to bottom: they land next to each other and both make one */
#define HALVES_DIG       0.09f          /* of its size, how deep a huge one goes into the ground */
#define HALVES_WAIT      0.35f          /* s, before they really fall */
typedef struct { BYTE *object; float m[16]; } HalfPart;
typedef struct { HalfPart part[HALF_PARTS]; int parts; float middle[3], move[3], speed[3], half, seconds, fire;
    float way[3], turn[16], swing[3];       /* out of the side where it was cut, how it's turned, and how fast it turns around what */
    float point[HALVES_POINTS][3], reach, mass, landed, crush, dug; int points; } EnemyHalf;       /* the points are from its middle, before it turned */
static EnemyHalf halves[12];
static BYTE *halves_scene, *hot_look;
static struct { BYTE *ufo, *killed; float first[3], last[3], wide, waits; int letting; } slice;


/* The floors and walls inside: on straight lines over the cut, from where a line goes into the shape to where it comes out. */
static int put_decks(const float (*edge)[4], int count, const float *over, const float *up, const float *way, float off, float back, float fine, Heap *to)
{
    float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f}, step, thick;
    int i, k, n, across;
    for (i = 0; i < count; i++) for (k = 0; k < 4; k++) { low[k & 1] = fminf(low[k & 1], edge[i][k]); high[k & 1] = fmaxf(high[k & 1], edge[i][k]); }
    step = fmaxf(high[0] - low[0], high[1] - low[1]) / HULL_DECKS;
    thick = step * 0.05f;
    if (!(step > 0)) return 1;
    for (across = 0; across < 2; across++) {
        float gap = across ? step * 1.7f : step, line = low[!across] + gap / 2;
        for (; line < high[!across]; line += gap) {
            float hit[32], t;
            for (n = i = 0; i < count && n < COUNT(hit); i++) {
                float a = edge[i][!across] - line, b = edge[i][2 + !across] - line;
                if ((a < 0) == (b < 0)) continue;
                t = edge[i][across] + (edge[i][2 + across] - edge[i][across]) * a / (a - b);
                for (k = n++; k > 0 && hit[k - 1] > t; k--) hit[k] = hit[k - 1];
                hit[k] = t;
            }
            if (n & 1) continue;
            for (i = 0; i < n; i += 2) {
                /* around the end of a plate: at the back, at the front, over its thickness, and to the back again */
                static const float round[4][2] = {{0, 1}, {0, 0.12f}, {1, 0.12f}, {1, 1}};
                Corner c[2][4];
                int j, x;
                if (hit[i + 1] - hit[i] < step * 0.2f) continue;
                memset(c, 0, sizeof c);
                for (j = 0; j < 2; j++) for (k = 0; k < 4; k++) {
                    float place[2];
                    place[across] = hit[i + j]; place[!across] = line + thick * round[k][0];
                    for (x = 0; x < 3; x++) {
                        c[j][k].at[x] = way[x] * (off + back * round[k][1]) + over[x] * place[0] + up[x] * place[1];
                        c[j][k].face[x] = (across ? over[x] : up[x]) * (round[k][0] * 2 - 1);
                    }
                    c[j][k].uv[0] = place[across] * fine;
                    c[j][k].uv[1] = (fabsf(back) * round[k][1] + thick * round[k][0]) * fine;
                }
                for (k = 0; k < 3; k++) if (!put_triangle(to, &c[0][k], &c[1][k], &c[1][k + 1]) || !put_triangle(to, &c[0][k], &c[1][k + 1], &c[1][k]) ||
                    !put_triangle(to, &c[0][k], &c[1][k + 1], &c[0][k + 1]) || !put_triangle(to, &c[0][k], &c[0][k + 1], &c[1][k + 1])) return 0;
            }
        }
    }
    return 1;
}

/* Where it was cut it's a metal shell with an inside that lies a little deeper, and the edge glows. All of it is made from the
 * edges that lie in the plane, each with the middle of them all. */
static int close_cut(const Heap *shells, int count, const float *way, float off, float side, float size, float fine, Heap *to, Heap *rim)
{
    Corner middle, c[2][5];                 /* on both ends of an edge: outside, inside of the shell, that but deeper, the middle, the end of the glow */
    float over[3] = {way[1], -way[0], 0}, up[3], (*edge)[4] = NULL;
    int s, k, j, i, n = 0, edges = 0, ok, round;
    unsigned t;
    if (!make_unit(over)) { over[0] = 1; over[1] = over[2] = 0; }
    for (i = 0; i < 3; i++) up[i] = way[(i + 1) % 3] * over[(i + 2) % 3] - way[(i + 2) % 3] * over[(i + 1) % 3];
    memset(&middle, 0, sizeof middle);
    for (round = 0; round < 2; round++) {
        for (s = 0; s < count; s++) for (t = 0; t + 2 < shells[s].count; t += 3) for (k = 0; k < 3; k++) {
            const Corner *a = &shells[s].corner[t + k], *b = &shells[s].corner[t + (k + 1) % 3];
            if (fabsf(dot(a->at, way) - off) > size * 1e-4f || fabsf(dot(b->at, way) - off) > size * 1e-4f) continue;
            if (!round) { for (j = 0; j < 3; j++) middle.at[j] += (a->at[j] + b->at[j]) / 2; n++; continue; }
            edge[edges][0] = dot(a->at, over); edge[edges][1] = dot(a->at, up); edge[edges][2] = dot(b->at, over); edge[edges++][3] = dot(b->at, up);
            for (i = 0; i < 2; i++) for (j = 0; j < 5; j++) {
                static const float in[5] = {0, HULL_THICK, HULL_THICK, 1, HULL_HOT};
                Corner *d = &c[i][j];
                *d = i ? *b : *a;
                for (int x = 0; x < 3; x++) {
                    d->at[x] += (middle.at[x] - d->at[x]) * in[j] + (j == 2 || j == 3 ? side * way[x] * size * HULL_DEEP : 0);
                    d->face[x] = -side * way[x];
                }
                d->uv[0] = dot(d->at, over) * fine;
                d->uv[1] = dot(d->at, up) * fine;
                d->deep = j == 0;
                d->from = 0;
            }
            for (i = 0; i < 3; i++) {       /* the shell, the step down and the inside, to be seen from both sides */
                Corner *p = &c[0][i], *q = &c[1][i], *u = &c[1][i + 1], *v = &c[0][i + 1];
                if (!put_triangle(to, p, q, u) || !put_triangle(to, p, u, q)) { free(edge); return 0; }
                if (i < 2 && (!put_triangle(to, p, u, v) || !put_triangle(to, p, v, u))) { free(edge); return 0; }
            }
            for (i = 0; i < 2; i++) { c[i][0].uv[0] = c[i][0].uv[1] = c[i][4].uv[0] = c[i][4].uv[1] = 0.5f; }
            if (!put_triangle(rim, &c[0][0], &c[1][0], &c[1][4]) || !put_triangle(rim, &c[0][0], &c[1][4], &c[1][0]) ||
                !put_triangle(rim, &c[0][0], &c[1][4], &c[0][4]) || !put_triangle(rim, &c[0][0], &c[0][4], &c[1][4])) { free(edge); return 0; }
        }
        if (!n) return 1;
        if (!round) { for (j = 0; j < 3; j++) middle.at[j] /= n; if (!(edge = malloc(n * sizeof *edge))) return 0; }
    }
    ok = put_decks((const float (*)[4])edge, edges, over, up, way, off, side * size * HULL_DEEP, fine, to);
    free(edge);
    return ok;
}
static float rim_light(float deep) { return deep * deep; }

/* How much of its picture goes on a metre of it, so the inside gets metal of the same grain. */
static float grain_of(const Heap *shell, float size)
{
    float metres = 0, wide = 0;
    unsigned t;
    int k;
    for (t = 0; t + 2 < shell->count; t += 3) for (k = 0; k < 3; k++) {
        const Corner *a = &shell->corner[t + k], *b = &shell->corner[t + (k + 1) % 3];
        metres += apart(a->at, b->at);
        wide += hypotf(a->uv[0] - b->uv[0], a->uv[1] - b->uv[1]);
    }
    return fminf(fmaxf(metres > 0 ? wide / metres : 0, 1 / size), 8 / size);
}

static BYTE *cut_model(BYTE *like, const float *way, float off, float side, float size)
{
    BYTE *parts = *(BYTE **)(like + 0x294), *model = NULL, *object = NULL;
    Heap shell[MAX_PARTS] = {{0}}, metal = {0}, rim = {0};
    Ball ball;
    float middle[3];
    int k, ok, most = 0;
    memset(&ball, 0, sizeof ball);
    ball.at = *(float **)(like + 0x1c); ball.count = *(unsigned *)(like + 0x20); ball.uv = *(DWORD **)(like + 0x4c);
    ball.index = *(unsigned **)(like + 0x7c); ball.corners = *(unsigned *)(like + 0x80);
    if (*(unsigned *)(like + 0x2c) >= ball.count) ball.facing = *(DWORD **)(like + 0x28);
    ball.parts = *(unsigned *)(like + 0x298);
    if (!ball.index || !ball.corners || *(unsigned *)(like + 0x50) < ball.count || !parts || !ball.parts || ball.parts > MAX_PARTS) return NULL;
    for (k = 0; k < (int)ball.parts; k++) ball.end[k] = *(unsigned *)(parts + k * 20 + 4) + *(unsigned *)(parts + k * 20 + 12);
    ok = cut_shell(&ball, way, off, side, shell);
    for (k = 1; k < (int)ball.parts; k++) if (shell[k].count > shell[most].count) most = k;
    ok = ok && close_cut(shell, ball.parts, way, off, side, size, grain_of(&shell[most], size), &metal, &rim);
    if (ok) ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(&model, (const char *)AT(0xa5c66b));
    light_above = 0;
    for (k = 0; k < (int)ball.parts; k++) {
        if (model) { weld(&shell[k]); add_to_model(&model, &shell[k], *(BYTE **)(parts + k * 20), like, 1, NULL); }
        drop_heap(&shell[k]);
    }
    if (model) { weld(&metal); add_to_model(&model, &metal, *(BYTE **)(parts + most * 20), like, 0, NULL); }      /* the metal it's made of */
    if (model && hot_look) {
        weld(&rim);
        light_above = size * 0.002f;
        add_to_model(&model, &rim, hot_look, like, 0, rim_light);
        light_above = 0;
    }
    drop_heap(&metal);
    drop_heap(&rim);
    if (!model) return NULL;
    if (model_size(model, middle)) { finish_shape(&model, 0); object = new_city_object(&model); }      /* its shape for bumps takes 50 ms, and a half needs none */
    drop_model(&model);
    return object;
}
static BYTE *whole_model(BYTE *like) { BYTE *model = like; return new_city_object(&model); }
static BYTE *(*do_cut_model)(BYTE *, const float *, float, float, float) = cut_model;
static BYTE *(*do_whole_model)(BYTE *) = whole_model;

static void add_half_part(EnemyHalf *h, BYTE *object, const float *m)
{
    if (!object || h->parts >= HALF_PARTS) return;
    h->part[h->parts].object = object;
    memcpy(h->part[h->parts++].m, m, 64);
}

/* An object of the enemy, and what hangs on it. The plane: way, through a place. */
static void cut_parts(BYTE *object, const float *way, const float *through, EnemyHalf *two, int deep)
{
    BYTE *child, *model = *(BYTE **)(object + 0x110);
    int many = 0, i, k;
    const float *at = model ? *(const float **)(model + 0x1c) : NULL;
    unsigned count = at ? *(unsigned *)(model + 0x20) : 0, n;
    if (count && !(object[0x1c] & 8)) {
        float m[16], here[3], off = 0, low = 1e30f, high = -1e30f, length;
        do_read_matrix(object, m);
        for (i = 0; i < 3; i++) here[i] = dot(way, m + i * 4);
        for (k = 0; k < 3; k++) off += way[k] * (through[k] - m[12 + k]);
        length = sqrtf(dot(here, here));
        if (length > 1e-6f) {
            for (i = 0; i < 3; i++) here[i] /= length;
            off /= length;
            for (n = 0; n < count; n++) { float d = dot(at + n * 3, here) - off; low = fminf(low, d); high = fmaxf(high, d); }
            if (low >= 0 || high <= 0) add_half_part(&two[low >= 0], do_whole_model(model), m);
            else for (i = 0; i < 2; i++) add_half_part(&two[i], do_cut_model(model, here, off, i ? 1.0f : -1.0f, high - low), m);
        }
    }
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) cut_parts(child, way, through, two, deep + 1);
}

static void drop_half(EnemyHalf *h, int there)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    int k;
    if (there && h->parts) {
        step_in(step, halves_scene);
        for (k = 0; k < h->parts; k++) remove_piece(halves_scene, h->part[k].object);
        step_out(step);
    }
    h->parts = 0;
}

/* The points of a half that lie farthest in every direction, and from those its middle and its weight. */
static void weigh_half(EnemyHalf *h)
{
    float best[HALVES_POINTS], low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f}, way[HALVES_POINTS][3];
    int i, j, k;
    unsigned n;
    h->points = 0;
    for (i = 0; i < HALVES_POINTS; i++) {
        float up = 1 - (i + 0.5f) * 2 / HALVES_POINTS, flat = sqrtf(1 - up * up), turn = i * 2.399963f;
        way[i][0] = flat * cosf(turn); way[i][1] = up; way[i][2] = flat * sinf(turn);
        best[i] = -1e30f;
    }
    for (k = 0; k < h->parts; k++) {
        const BYTE *model = *(BYTE **)(h->part[k].object + 0x110);
        const float *at = model ? *(const float **)(model + 0x1c) : NULL, *m = h->part[k].m;
        unsigned count = at ? *(unsigned *)(model + 0x20) : 0, step = count / 4000 + 1;
        for (n = 0; n < count; n += step) {
            float p[3];
            for (j = 0; j < 3; j++) p[j] = at[n * 3] * m[j] + at[n * 3 + 1] * m[4 + j] + at[n * 3 + 2] * m[8 + j] + m[12 + j];
            for (i = 0; i < HALVES_POINTS; i++) {
                float most = dot(p, way[i]);
                if (most > best[i]) { best[i] = most; memcpy(h->point[i], p, 12); }
            }
        }
    }
    if (!(best[0] > -1e29f)) return;
    for (i = 0; i < HALVES_POINTS; i++) for (j = 0; j < 3; j++) { low[j] = fminf(low[j], h->point[i][j]); high[j] = fmaxf(high[j], h->point[i][j]); }
    for (h->mass = 1, j = 0; j < 3; j++) { h->middle[j] = (low[j] + high[j]) / 2; h->mass *= fmaxf(high[j] - low[j], 1); }
    for (h->reach = 1, i = 0; i < HALVES_POINTS; i++) {
        for (j = 0; j < 3; j++) h->point[i][j] -= h->middle[j];
        h->reach = fmaxf(h->reach, sqrtf(dot(h->point[i], h->point[i])));
    }
    h->points = HALVES_POINTS;
}

static void turned(const EnemyHalf *h, const float *from, float *to)
{
    int j;
    for (j = 0; j < 3; j++) to[j] = from[0] * h->turn[j] + from[1] * h->turn[4 + j] + from[2] * h->turn[8 + j];
}

static void across(const float *a, const float *b, float *out)
{
    int i;
    for (i = 0; i < 3; i++) out[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
}

/* How deep two of them are in each other, or 0. The way is from a to b, spot[0] and spot[1] go from their middles to where they touch. */
static float halves_touch(const EnemyHalf *a, const EnemyHalf *b, float *way, float spot[2][3])
{
    static float place[2][HALVES_POINTS][3];
    const EnemyHalf *both[2] = {a, b};
    float gap[3], line[3][3], least = 1e30f, edge[2] = {0};
    int i, j, k, t, many[2] = {0};
    for (k = 0; k < 3; k++) gap[k] = b->middle[k] + b->move[k] - a->middle[k] - a->move[k];
    if (!a->points || !b->points || dot(gap, gap) >= (a->reach + b->reach) * (a->reach + b->reach)) return 0;
    for (j = 0; j < 2; j++) for (i = 0; i < HALVES_POINTS; i++) {
        turned(both[j], both[j]->point[i], place[j][i]);
        if (j) for (k = 0; k < 3; k++) place[1][i][k] += gap[k];           /* all from the middle of a */
    }
    turned(a, a->way, line[0]); turned(b, b->way, line[1]); memcpy(line[2], gap, 12);
    for (t = 0; t < 3; t++) {
        float most = -1e30f, low = 1e30f;
        if (!make_unit(line[t])) continue;
        if (dot(line[t], gap) < 0) for (k = 0; k < 3; k++) line[t][k] = -line[t][k];
        for (i = 0; i < HALVES_POINTS; i++) { most = fmaxf(most, dot(place[0][i], line[t])); low = fminf(low, dot(place[1][i], line[t])); }
        if (most <= low) return 0;                                         /* there's a plane between them */
        if (most - low < least) { least = most - low; memcpy(way, line[t], 12); edge[0] = most; edge[1] = low; }
    }
    if (least > 1e29f) return 0;
    memset(spot, 0, 24);
    for (j = 0; j < 2; j++) {
        float slack = both[j]->reach * 0.02f;
        for (i = 0; i < HALVES_POINTS; i++) if (fabsf(dot(place[j][i], way) - edge[j]) <= slack) { many[j]++; for (k = 0; k < 3; k++) spot[j][k] += place[j][i][k]; }
    }
    t = many[1] < many[0];                                                  /* the corner of one on the side of the other */
    for (k = 0; k < 3; k++) { float at = spot[t][k] / many[t]; spot[0][k] = at; spot[1][k] = at - gap[k]; }
    return least;
}

static void push_half(EnemyHalf *h, const float *spot, const float *push)
{
    float twist[3], fast;
    int k;
    across(spot, push, twist);
    for (k = 0; k < 3; k++) { h->speed[k] += push[k] / h->mass; h->swing[k] += twist[k] / (h->mass * h->reach * h->reach * 0.3f); }
    fast = sqrtf(dot(h->swing, h->swing));
    if (fast > HALVES_TURN) for (k = 0; k < 3; k++) h->swing[k] *= HALVES_TURN / fast;
}

/* How much a push of 1 this way at that spot moves the spot. */
static float spot_gives(const EnemyHalf *h, const float *spot, const float *way)
{
    float twist[3];
    across(spot, way, twist);
    return 1 / h->mass + dot(twist, twist) / (h->mass * h->reach * h->reach * 0.3f);
}

static void bump_halves(void)
{
    int i, j, k;
    for (i = 0; i < COUNT(halves); i++) for (j = i + 1; j < COUNT(halves); j++) {
        EnemyHalf *a = &halves[i], *b = &halves[j];
        float way[3], spot[2][3], turn[2][3], slip[3], push[3], deep, into, hit, slide;
        if (!a->parts || !b->parts || !((deep = halves_touch(a, b, way, spot)) > 0)) continue;
        if (a->landed > 0 && !(b->landed > 0)) b->landed = 0.01f;          /* on top of one that lies there already */
        if (b->landed > 0 && !(a->landed > 0)) a->landed = 0.01f;
        for (k = 0; k < 3; k++) {           /* out of each other, the lighter one the most */
            a->move[k] -= way[k] * deep * 0.6f * b->mass / (a->mass + b->mass);
            b->move[k] += way[k] * deep * 0.6f * a->mass / (a->mass + b->mass);
        }
        across(a->swing, spot[0], turn[0]); across(b->swing, spot[1], turn[1]);
        for (k = 0; k < 3; k++) slip[k] = b->speed[k] + turn[1][k] - a->speed[k] - turn[0][k];
        into = -dot(slip, way);
        if (!(into > 0)) continue;
        hit = into * (1 + HALVES_BOUNCE) / (spot_gives(a, spot[0], way) + spot_gives(b, spot[1], way));
        for (k = 0; k < 3; k++) { slip[k] += way[k] * into; push[k] = way[k] * hit; }
        slide = sqrtf(dot(slip, slip));
        if (make_unit(slip)) {
            slide = fminf(hit * HALVES_GRIP, slide / (spot_gives(a, spot[0], slip) + spot_gives(b, spot[1], slip)));
            for (k = 0; k < 3; k++) push[k] -= slip[k] * slide;
        }
        push_half(b, spot[1], push);
        for (k = 0; k < 3; k++) push[k] = -push[k];
        push_half(a, spot[0], push);
        if (into > 3 && (int)(a->seconds * 4) != (int)(a->seconds * 4 - 0.1f)) mega->log("two halves bump into each other at %.0f m/s, %.1f m deep", into, deep);
        if (into > 8 && a->reach > HALVES_HUGE && b->reach > HALVES_HUGE && GLOBAL(BYTE *, PLAYER)) {
            float at[3] = {a->middle[0] + a->move[0], a->middle[1] + a->move[1], a->middle[2] + a->move[2]};
            shake_view(GLOBAL(BYTE *, PLAYER), 0.7f * shake_of(a->reach * 0.5f, into * 2, apart((float *)(GLOBAL(BYTE *, PLAYER) + 0x194), at)));
        }
    }
}

/* A huge one comes down on the ground and lies there for a while, on the buildings, before it blows up. Leaves 1 when that's over. */
static int lie_down(BYTE *player, EnemyHalf *h, const float *at, float seconds)
{
    static const float up[3] = {0, 1, 0};
    float ground = -do_height(at) - h->dug, least = 1e30f, place[HALVES_POINTS][3], spot[3] = {0}, turn[3], slip[3], push[3], hit, into, slide, wide;
    int i, k, many = 0, low[HALVES_POINTS], lows = 0;
    for (i = 0; i < HALVES_POINTS; i++) { turned(h, h->point[i], place[i]); least = fminf(least, place[i][1]); }
    if (least < ground) {
        for (i = 0; i < HALVES_POINTS; i++) if (place[i][1] <= least + h->reach * 0.02f) { many++; for (k = 0; k < 3; k++) spot[k] += place[i][k]; }
        for (k = 0; k < 3; k++) spot[k] /= many;
        h->move[1] += (ground - least) * 0.8f;
        across(h->swing, spot, turn);
        for (k = 0; k < 3; k++) slip[k] = h->speed[k] + turn[k];
        into = -slip[1];
        if (!(h->landed > 0)) { h->landed = 0.01f; h->crush = 0;
            mega->log("half an enemy comes down after %.1f s, at %.0f m/s, and lies there", h->seconds, into);
            for (i = 0; i < COUNT(halves) && (&halves[i] == h || !halves[i].parts || !(halves[i].landed > 0)); i++) {}
            if (i == COUNT(halves)) do_play(HALVES_FLASH, at, 1, 0, 0);        /* one for both */
            wide = h->reach * (fabsf(h->way[1]) < 0.6f ? HALVES_PIT_SIDE : HALVES_PIT);
            if (i == COUNT(halves) || hypotf(halves[i].middle[0] + halves[i].move[0] - at[0], halves[i].middle[2] + halves[i].move[2] - at[2]) > wide * 0.6f)
                land_hard(player, h->part[0].object, at, wide, into);          /* not when it lands on the other one */
        }
        if (into > 0) {
            hit = into * 1.05f / spot_gives(h, spot, up);
            slip[1] = 0;
            for (k = 0; k < 3; k++) push[k] = up[k] * hit;
            slide = sqrtf(dot(slip, slip));
            if (make_unit(slip)) { slide = fminf(hit * 0.6f, slide / spot_gives(h, spot, slip)); for (k = 0; k < 3; k++) push[k] -= slip[k] * slide; }
            push_half(h, spot, push);
        }
        for (k = 0; k < 3; k++) h->swing[k] *= expf(-2 * seconds);
    }
    if (!(h->landed > 0)) return 0;
    h->landed += seconds;
    h->crush -= seconds;
    h->dug += (h->reach * HALVES_DIG - h->dug) * (1 - expf(-3 * seconds));
    ground = -do_height(at);
    if (h->crush <= 0) {                    /* what's under it breaks, one place after the other */
        for (i = 0; i < HALVES_POINTS; i++) if (place[i][1] < ground + h->reach * 0.15f) low[lows++] = i;
        h->crush = h->landed < 1 ? HALVES_CRUSH / 3 : HALVES_CRUSH;
        shake_view(player, 0.2f * shake_of(h->reach * 0.5f, 70, apart((float *)(player + 0x194), at)));
        if (lows) {
            const float *p = place[low[rand() % lows]];
            float ball[4] = {at[0] + p[0] * chance(0.3f, 1), at[1] + ground + 15, at[2] + p[2] * chance(0.3f, 1), 45};
            quiet++;
            do_crash(ball, NULL, 0.7f);
            quiet--;
            for (k = 0; k < 3; k++) ball[k] = at[k] + p[k];
            ball[1] = at[1] + ground + 10;
            do_play(BUILDING_BLAST, ball, 10, 0, 0);
        }
    }
    if (h->landed < HALVES_LIE) return 0;
    for (i = 0; i < 16; i++) {              /* a blast is always about as big, so a lot of them */
        const float *p = place[rand() % HALVES_POINTS];
        float ball[3], out = chance(0.2f, 1);
        for (k = 0; k < 3; k++) ball[k] = at[k] + p[k] * out;
        do_play(BUILDING_BLAST, ball, 10, 0, 0);
    }
    do_play(DUST_FLIES, at, fminf(h->reach / 200, 5), 0, 0);
    shake_view(player, shake_of(h->reach * 0.5f, 70, apart((float *)(player + 0x194), at)));
    mega->log("half an enemy blows up where it lies");
    return 1;
}

static float cut_blast = 1;
static int cut_enemy(BYTE *player, BYTE *ufo, const float *way, const float *through)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    static BYTE *glow;
    static EnemyHalf two[2];
    BYTE *scene = *(BYTE **)(player + 0x610);
    const float *box = box_of(ufo);
    float middle[3], size[3], spin = chance(0.5f, 1.1f);
    int i, k, n;
    DWORD start = GetTickCount();
    if (!scene) return 0;
    if (halves_scene != scene) { for (i = 0; i < COUNT(halves); i++) halves[i].parts = 0; halves_scene = scene; }
    memset(two, 0, sizeof two);
    for (k = 0; k < 3; k++) { middle[k] = (box[k] + box[k + 3]) / 2; size[k] = box[k + 3] - box[k]; }
    step_in(step, scene);
    if (!hot_look && (hot_look = light_look("VillainEnemyCut", &glow, "CircleGalaxyCore"))) colour_look(hot_look, 3, 0.9f, 0.2f, 1);
    cut_parts(ufo, way, through, two, 0);
    if (!two[0].parts || !two[1].parts) {           /* it moved, and the ray went past it: then through its middle */
        for (i = 0; i < 2; i++) { for (k = 0; k < two[i].parts; k++) remove_piece(scene, two[i].part[k].object); two[i].parts = 0; }
        cut_parts(ufo, way, middle, two, 0);
    }
    step_out(step);
    mega->log("enemy %p cut in half, %.0f x %.0f x %.0f m, %d and %d parts, in %lu ms", ufo, size[0], size[1], size[2], two[0].parts, two[1].parts, GetTickCount() - start);
    if (!two[0].parts || !two[1].parts) { mega->log("that isn't two halves"); drop_half(&two[0], 1); drop_half(&two[1], 1); return 0; }
    for (i = 0; i < 2; i++) {
        EnemyHalf *h = &two[i];
        float side = i ? 1.0f : -1.0f;
        for (k = 0; k < 3; k++) {
            h->middle[k] = middle[k] + way[k] * side * fabsf(dot(size, size)) / (sqrtf(dot(size, size)) + 0.01f) * 0.12f;
            h->speed[k] = way[k] * side * HALVES_PART;
        }
        for (k = 0; k < 3; k++) h->way[k] = -way[k] * side;
        memset(h->turn, 0, sizeof h->turn);
        h->turn[0] = h->turn[5] = h->turn[10] = h->turn[15] = 1;
        h->reach = h->mass = 1;
        weigh_half(h);
        h->swing[0] = way[2] * side; h->swing[1] = 0; h->swing[2] = -way[0] * side;     /* they tip over, away from each other */
        if (!make_unit(h->swing)) { h->swing[0] = 1; h->swing[2] = 0; }
        for (k = 0; k < 3; k++) h->swing[k] *= spin * fminf(1, HALVES_LIGHT * (fabsf(way[1]) < 0.6f ? HALVES_OPEN : 1) / h->reach);
        h->half = size[1] / 2;
        for (n = 0; n < COUNT(halves) - 1 && halves[n].parts; n++) {}
        drop_half(&halves[n], 1);
        halves[n] = *h;
    }
    halves_going = 1;
    for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo == ufo) hunters[i].ufo = NULL;
    do_play(BUILDING_BLAST, middle, fminf(fmaxf(size[1] / 40, 0.7f), 2.5f) * cut_blast, 0, 0);      /* small, or it hides the halves */
    do_remove(scene, ufo);
    return 1;
}

static void run_halves(BYTE *player, float seconds)
{
    BYTE *scene = *(BYTE **)(player + 0x610);
    List *pieces;
    unsigned found[8], j;
    int i, k, n, left = 0;
    if (!halves_going || !(seconds > 0) || travelling) return;
    pieces = scene ? objects(scene, TYPE_PIECE) : NULL;
    for (i = 0; i < COUNT(halves); i++) {
        EnemyHalf *h = &halves[i];
        float turn[16], axis[3], was[16], fast;
        if (!h->parts) continue;
        for (n = 0; n < h->parts; n++) {
            for (j = 0; pieces && j < pieces->count && pieces->items[j] != h->part[n].object; j++) {}
            if (!pieces || j == pieces->count) break;
        }
        if (scene != halves_scene || n < h->parts) { mega->log("a half is gone, he's somewhere else"); if (scene == halves_scene) drop_half(h, 1); h->parts = 0; continue; }
        h->seconds += seconds;
        h->speed[1] -= HALVES_PULL * seconds * fminf(h->seconds / HALVES_WAIT, 1);
        fast = sqrtf(dot(h->speed, h->speed));
        if (fast > HALVES_FASTEST) for (k = 0; k < 3; k++) h->speed[k] *= HALVES_FASTEST / fast;
        for (k = 0; k < 3; k++) h->move[k] += h->speed[k] * seconds;
        memcpy(axis, h->swing, 12);
        fast = sqrtf(dot(axis, axis));
        if (make_unit(axis)) {
            turn_matrix(axis, fast * seconds, turn);
            memcpy(was, h->turn, sizeof was);
            times(was, turn, h->turn);
            make_unit(h->turn);             /* it stays a turn, however often that happens */
            across(h->turn, h->turn + 4, h->turn + 8); make_unit(h->turn + 8);
            across(h->turn + 8, h->turn, h->turn + 4);
        }
    }
    bump_halves();
    for (i = 0; i < COUNT(halves); i++) {
        EnemyHalf *h = &halves[i];
        float __attribute__((aligned(16))) turn[16], matrix[16];
        float at[4], inside[3], high, fast = sqrtf(dot(h->speed, h->speed));
        const char *end = NULL;
        if (!h->parts) continue;
        for (k = 0; k < 3; k++) at[k] = h->middle[k] + h->move[k];
        memcpy(turn, h->turn, sizeof turn);
        around(turn, h->middle, h->move);
        for (n = 0; n < h->parts; n++) { times(h->part[n].m, turn, matrix); do_place_prop(h->part[n].object, matrix); }
        if (h->points && h->reach > HALVES_HUGE && h->seconds < FALL_LASTS * 2) {
            left++;
            if (lie_down(player, h, at, seconds)) { drop_half(h, 1); left--; continue; }
            if ((h->fire -= seconds) <= 0) {
                h->fire = FALL_FIRE * 2.5f;
                for (k = 0; k < 3; k++) inside[k] = at[k] + chance(-0.4f, 0.4f) * h->reach;
                do_play(BUILDING_BLAST, inside, 8, 0, 0);
            }
            continue;
        }
        high = do_height(at) - h->half * 0.4f;
        at[3] = 5;
        if (!(high > 0)) end = "the ground";
        else if (h->seconds > 0.6f && do_buildings(at, found, COUNT(found))) end = "a building";
        else if (h->seconds > FALL_LASTS * 2) end = "nothing";
        left++;
        if (!end) {
            if ((h->fire -= seconds) <= 0) {
                h->fire = FALL_FIRE * 2.5f;
                for (k = 0; k < 3; k++) inside[k] = at[k] + chance(-0.4f, 0.4f) * h->half;
                do_play(BUILDING_BLAST, inside, fminf(fmaxf(h->half / 25, 0.5f), 2), 0, 0);
            }
            continue;
        }
        mega->log("half an enemy hits %s after %.1f s, at %.0f m/s", end, h->seconds, fminf(fast, HALVES_FASTEST));
        if (*end != 'n') {
            for (k = 0; k < 3; k++) inside[k] = at[k] + (fast > 0 ? h->speed[k] / fast : 0) * 5;
            at[3] = fminf(fmaxf(h->half * 0.8f + 8, 14), 45);
            quiet++;
            DWORD took = GetTickCount();
            do_crash(at, h->half < HALVES_HUGE ? inside : NULL, 0.7f);
            took = GetTickCount() - took;
            if (took > 100) mega->log("that landing took %lu ms", took);
            quiet--;
            do_play(BUILDING_BLAST, at, fminf(fmaxf(h->half / 5, 4), 10), 0, 0);
            if (end[4] == 'g') land_hard(player, h->part[0].object, at, fminf(h->points ? h->reach * 0.8f : h->half, HALVES_HUGE), fast);
        }
        drop_half(h, 1);
        left--;
    }
    if (!left) halves_going = 0;
}

/* ---- the force field around what a Burger shields: a ball of six-sided cells, bright where they meet. It's made once, 1 m from
 * its middle to its side, and every shield is that one but bigger. */
#define SHIELD_FINE      5              /* so many cells along an edge of the 20 triangles it starts as */
#define SHIELD_FAINT     0.10f          /* how bright the inside of a cell is */
#define SHIELD_LINE      0.80f          /* where the bright part starts, from the middle of a cell to its side */
#define SHIELD_GROWS     0.5f           /* s */
static BYTE *shield_models[4], *shield_look, *shields_scene;         /* the ball, and the beam: 1 m long and wide, the game's own rays are always white */
static struct { BYTE *object, *of; float age, wide, turn; } shields[COUNT(hunters)];
static BYTE *guard_beams[COUNT(hunters)], *beam_of_ufo[COUNT(hunters)];
static float shield_light(float deep) { return deep; }
static void shield_corner(Corner *c, const float *at, float light)
{
    int k;
    memset(c, 0, sizeof *c);
    memcpy(c->at, at, 12);
    make_unit(c->at);
    memcpy(c->face, c->at, 12);
    for (k = 0; k < 3; k++) c->q[k] = c->at[k];
    c->uv[0] = c->uv[1] = 0.5f;
    c->deep = light;
}
static int shield_side(Heap *heap, const Corner *a, const Corner *b, const Corner *c)       /* only to be seen from outside, or the far side makes a mess of it */
{
    float u[3], v[3], n[3];
    int k;
    for (k = 0; k < 3; k++) { u[k] = b->at[k] - a->at[k]; v[k] = c->at[k] - a->at[k]; }
    cross(n, u, v);
    return dot(n, a->at) > 0 ? put_triangle(heap, a, b, c) : put_triangle(heap, a, c, b);
}
static int shield_cells(Heap *heap)
{
    static const float g = 1.618034f;
    const float tip[12][3] = {{-1, g, 0}, {1, g, 0}, {-1, -g, 0}, {1, -g, 0}, {0, -1, g}, {0, 1, g}, {0, -1, -g}, {0, 1, -g}, {g, 0, -1}, {g, 0, 1}, {-g, 0, -1}, {-g, 0, 1}};
    static const BYTE side[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    int t, x, y, half, k, n, m;
    for (t = 0; t < 20; t++) for (x = 0; x < SHIELD_FINE; x++) for (y = 0; x + y < SHIELD_FINE; y++) for (half = 0; half < 2; half++) {
        float p[3][3], middle[3] = {0};
        if (half && x + y + 1 >= SHIELD_FINE) continue;
        for (n = 0; n < 3; n++) {                       /* the corners are the middles of three cells, and the middle is where they meet */
            float u = (float)(x + (half ? n != 1 : n == 1)), v = (float)(y + (half ? n != 0 : n == 2)), w = SHIELD_FINE - u - v;
            for (k = 0; k < 3; k++) p[n][k] = tip[side[t][0]][k] * w + tip[side[t][1]][k] * u + tip[side[t][2]][k] * v;
            make_unit(p[n]);
            for (k = 0; k < 3; k++) middle[k] += p[n][k] / 3;
        }
        make_unit(middle);
        for (n = 0; n < 3; n++) for (m = 1; m < 3; m++) {
            Corner in, edge[2], line[2];
            float between[3], to[3];
            for (k = 0; k < 3; k++) between[k] = p[n][k] + p[(n + m) % 3][k];
            make_unit(between);
            shield_corner(&in, p[n], SHIELD_FAINT);
            shield_corner(&edge[0], middle, 1);
            shield_corner(&edge[1], between, 1);
            for (k = 0; k < 3; k++) to[k] = p[n][k] + (middle[k] - p[n][k]) * SHIELD_LINE;
            shield_corner(&line[0], to, SHIELD_FAINT);
            for (k = 0; k < 3; k++) to[k] = p[n][k] + (between[k] - p[n][k]) * SHIELD_LINE;
            shield_corner(&line[1], to, SHIELD_FAINT);
            if (!shield_side(heap, &in, &line[0], &line[1]) || !shield_side(heap, &line[0], &edge[0], &edge[1]) || !shield_side(heap, &line[0], &edge[1], &line[1])) return 0;
        }
    }
    return 1;
}
/* A model of the game, for which lists ours needs. */
static BYTE *any_model(BYTE *object, int deep)
{
    BYTE *model = *(BYTE **)(object + 0x110), *child;
    int many = 0;
    if (model && *(BYTE **)(model + 0x1c) && *(unsigned *)(model + 0x20) && *(unsigned *)(model + 0x50) >= *(unsigned *)(model + 0x20)) return model;
    for (child = *(BYTE **)(object + FIRST_CHILD); child && deep < 6 && many++ < 100; child = *(BYTE **)(child + NEXT_CHILD)) if ((model = any_model(child, deep + 1))) return model;
    return NULL;
}
static int beam_shape(Heap *heap)
{
    int k, n, in;
    for (in = 0; in < 2; in++) for (n = 0; n < 8; n++) {
        Corner c[4];
        for (k = 0; k < 4; k++) {
            float turn = (n + (k & 1)) * 0.7853982f, wide = in ? 0.45f : 1, at[3] = {cosf(turn) * wide, (float)(k >> 1), sinf(turn) * wide};
            shield_corner(&c[k], (float[3]){at[0], 0, at[2]}, in ? 1 : 0.35f);
            memcpy(c[k].at, at, 12);
            memcpy(c[k].q, at, 12);
        }
        if (!put_triangle(heap, &c[0], &c[1], &c[2]) || !put_triangle(heap, &c[0], &c[2], &c[1]) || !put_triangle(heap, &c[1], &c[3], &c[2]) || !put_triangle(heap, &c[1], &c[2], &c[3])) return 0;
    }
    return 1;
}
static BYTE *make_shield(BYTE *scene, BYTE *ufo, int which)         /* 1: the beam, 2: blue */
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    static int failed;
    BYTE *object = NULL, *like, **model = &shield_models[which];
    const int beam = which & 1;
    if (failed) return NULL;
    step_in(step, scene);
    if (!*model && (like = any_model(ufo, 0))) {
        Heap heap = {0};
        float middle[3];
        DWORD start = GetTickCount();
        if ((shield_look || (shield_look = copy_look("ufo_icoshield", "VillainShield"))) && (beam ? beam_shape(&heap) : shield_cells(&heap))) {
            ((BYTE **(__thiscall *)(BYTE **, const char *))AT(0x464cc0))(model, (const char *)AT(0xa5c66b));
            weld(&heap);
            light_above = 0;
            if (*model) add_to_model(model, &heap, shield_look, like, 0, shield_light);
            for (unsigned n = 0; *model && n < *(unsigned *)(*model + 0x44); n++) {        /* its look has no colour of its own */
                DWORD *c = *(DWORD **)(*model + 0x40) + n, lit = *c & 255;
                if (which & 2) *c = 0xff000000 | lit * (beam ? 10 : 20) / 255 << 16 | lit * (beam ? 60 : 85) / 255 << 8 | lit;
                else *c = 0xff000000 | lit << 16 | lit * (beam ? 14 : 30) / 255 << 8 | lit * (beam ? 8 : 18) / 255;
            }
            if (*model && model_size(*model, middle)) finish_shape(model, 0);
            mega->log("the %s has %u corners, made in %lu ms", beam ? "beam" : "force field", heap.count, GetTickCount() - start);
        }
        drop_heap(&heap);
        if (!*model) { failed = 1; mega->log("there's no force field to see"); }
    }
    if (*model) object = new_city_object(model);
    step_out(step);
    return object;
}
static void drop_shield(BYTE *scene, BYTE *object)
{
    static BYTE __attribute__((aligned(16))) step[0x1000];
    step_in(step, scene);
    remove_piece(scene, object);
    step_out(step);
}
/* The game draws clouds over everything you can see through, also when they're behind it. Its rays come after the clouds, so this
 * goes on their list. The game doesn't draw the object itself then. */
#define LATE_LIST        0x52c
#define NOT_DRAWN        0x1000
static void draw_late(BYTE *object)
{
    BYTE *lists = GLOBAL(BYTE *, 0xa8b844);
    if (!object || !lists) return;
    *(DWORD *)(object + 0x10c) |= NOT_DRAWN;
    ((void *(__thiscall *)(BYTE *, BYTE *, BYTE *, float, int, void *, int))AT(0x4cde60))(lists + LATE_LIST, object + 0x110, object, 1, 0, NULL, 0);
}
static void (*do_draw_late)(BYTE *) = draw_late;
static void draw_shields(void)
{
    int i;
    if (!GLOBAL(BYTE *, PLAYER) || shields_scene != *(BYTE **)(GLOBAL(BYTE *, PLAYER) + 0x610)) return;
    for (i = 0; i < COUNT(hunters); i++) { do_draw_late(shields[i].object); do_draw_late(guard_beams[i]); }
}
static BYTE *(*do_make_shield)(BYTE *, BYTE *, int) = make_shield;
static void (*do_drop_shield)(BYTE *, BYTE *) = drop_shield;
/* The beam of Burger i to enemy n, or nothing when there's none. */
static void run_guard_beam(BYTE *scene, List *pieces, BYTE **beam, int i, int n)
{
    float __attribute__((aligned(16))) m[16] = {0};
    const float *from;
    float way[3], up[3] = {0, 1, 0}, side[3], over[3], away, wide;
    int k;
    if (*beam && !is_listed(pieces, *beam)) *beam = NULL;
    if (i < 0) { if (*beam) do_drop_shield(scene, *beam); *beam = NULL; return; }
    from = place_of(hunters[i].ufo);
    for (k = 0; k < 3; k++) way[k] = place_of(hunters[n].ufo)[k] - from[k];
    away = fmaxf(sqrtf(dot(way, way)) , 0.1f);
    if (!make_unit(way)) way[1] = 1;
    away = fmaxf(away - shield_edge(n, way), 0.1f);
    if (fabsf(way[1]) > 0.9f) { up[1] = 0; up[0] = 1; }
    cross(side, way, up);
    make_unit(side);
    cross(over, side, way);
    if (!*beam && !(*beam = do_make_shield(scene, hunters[i].ufo, hunters[i].team == 2 ? 3 : 1))) return;
    wide = (hunters[n].kind == SHIP_KIND ? 4 : hunters[n].boss ? 1.6f : hunters[n].team ? 1.1f : 0.7f) * (1 + 0.15f * sinf(hunters[i].age * 25));
    for (k = 0; k < 3; k++) { m[k] = side[k] * wide; m[4 + k] = way[k] * away; m[8 + k] = over[k] * wide; m[12 + k] = from[k]; }
    m[15] = 1;
    do_place_prop(*beam, m);
}
static void run_shields(BYTE *player, float seconds)
{
    BYTE *scene = player ? *(BYTE **)(player + 0x610) : NULL;
    List *pieces;
    int i, k, any = 0;
    if (!scene || !(seconds > 0)) return;
    if (shields_scene != scene) { memset(shields, 0, sizeof shields); memset(guard_beams, 0, sizeof guard_beams); shields_scene = scene; }
    for (i = 0; i < COUNT(hunters); i++) any |= shields[i].object || guard_beams[i] || (hunters[i].ufo && hunters[i].guard);
    if (!any) return;
    pieces = objects(scene, TYPE_PIECE);
    for (i = 0; i < COUNT(hunters); i++) {
        float __attribute__((aligned(16))) matrix[16];
        float wide;
        int needs = hunters[i].ufo && hunters[i].guard && !is_dying(hunters[i].ufo);
        if (shields[i].object && !is_listed(pieces, shields[i].object)) shields[i].object = NULL;       /* the game dropped it */
        if (!needs || shields[i].of != hunters[i].ufo) {
            if (shields[i].object) { do_drop_shield(scene, shields[i].object); shields[i].object = NULL; }
            shields[i].of = hunters[i].ufo;
            if (!needs) continue;
        }
        if (!shields[i].object) {
            shields[i].age = shields[i].wide = 0;
            if (!(shields[i].object = do_make_shield(scene, hunters[i].ufo, hunters[i].team == 2 ? 2 : 0))) continue;
            do_play("Icoshield", place_of(hunters[i].ufo), 1, 0, 0);
            pieces = objects(scene, TYPE_PIECE);
        }
        shields[i].age += seconds;
        shields[i].turn += seconds * 0.35f;
        wide = shield_wide(i) * fminf(shields[i].age / SHIELD_GROWS, 1) * (1 + 0.08f * fmaxf(1 - (hunters[i].age - hunters[i].struck_at) * 4, 0));       /* it jumps a little when it stops a hit */
        if (hunters[i].kind == SHIP_KIND) turn_matrix((float[3]){0, 1, 0}, shields[i].turn * 0.15f, matrix);
        else turn_matrix((float[3]){0.28f, 0.96f, 0}, shields[i].turn, matrix);
        for (k = 0; k < 12; k++) matrix[k] *= fmaxf(k / 4 == 1 ? wide * shield_high(i) / shield_wide(i) : wide, 0.1f);
        memcpy(matrix + 12, place_of(hunters[i].ufo), 12);
        matrix[15] = 1;
        do_place_prop(shields[i].object, matrix);
    }
    pieces = objects(scene, TYPE_PIECE);
    for (i = 0; i < COUNT(hunters); i++) {
        int n = is_burger(i) ? hunters[i].links - 1 : -1;
        if (guard_beams[i] && beam_of_ufo[i] != hunters[i].ufo) run_guard_beam(scene, pieces, &guard_beams[i], -1, 0);
        beam_of_ufo[i] = hunters[i].ufo;
        run_guard_beam(scene, pieces, &guard_beams[i], n >= 0 && hunters[n].ufo ? i : -1, n);
    }
}

/* Where a ray goes into a box, or -1. */
static float meets_box(const float *from, const float *way, const float *box, float wider)
{
    float in = 0, out = 1e30f;
    int k;
    for (k = 0; k < 3; k++) {
        float low = box[k] - wider - from[k], high = box[k + 3] + wider - from[k], a, b;
        if (fabsf(way[k]) < 1e-6f) { if (low > 0 || high < 0) return -1; continue; }
        a = low / way[k]; b = high / way[k];
        in = fmaxf(in, fminf(a, b));
        out = fminf(out, fmaxf(a, b));
    }
    return in <= out ? in : -1;
}

static int may_slice(BYTE *player) { return cut_enemies && !rogue.on && player && !player[IN_SPACE] && in_free_mode() && !doomed(); }

static void do_slice(BYTE *player, BYTE *ufo)
{
    float way[3], up[3] = {chance(-1, 1), chance(0.3f, 1), chance(-1, 1)};
    cross(way, slice.first, slice.last);
    if (slice.wide < 0.04f || !make_unit(way)) { cross(way, slice.last, up); if (!make_unit(way)) { way[0] = way[2] = 0; way[1] = 1; } }     /* it hardly moved, so any way will do */
    if (cut_enemy(player, ufo, way, (float *)(player + 0x194))) { say("You cut it in half"); earn(HIT_ENEMY); did(DID_SLICED, 1); }
    else if (slice.killed) { slice.letting = 1; do_kill(ufo, place_of(ufo)); slice.letting = 0; }
    slice.ufo = slice.killed = NULL;
}

/* While the ray is on an enemy, it isn't killed but cut. That's done in the next frame, not in the middle of the game's own work. */
static int slice_kill(BYTE *ufo)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    if (slice.letting || !may_slice(player) || !(*(float *)(player + BEAM_ON) > 0) || slice.ufo != ufo) return 0;
    slice.killed = ufo;
    return 1;
}

/* The ray ends after 500 m when nothing is in its way, so it reaches further on something so big that it still looks close. */
#define BEAM_FREE 495.0f
static void run_slice(BYTE *player, float seconds)
{
    const float *eye = (float *)(player + 0x194);
    float way[3], best = 1e30f, most;
    BYTE *hit = NULL;
    List *list;
    unsigned i;
    run_halves(player, seconds);
    if (seconds > 0 && !travelling) run_pits(player, seconds);
    if (!may_slice(player) || !(seconds > 0) || !(list = enemies_here(player))) { slice.ufo = slice.killed = NULL; return; }
    if (slice.ufo && !is_listed(list, slice.ufo)) slice.ufo = slice.killed = NULL;
    if (*(float *)(player + BEAM_ON) > 0) {
        memcpy(way, player + BEAM_WAY, sizeof way);
        if (!make_unit(way)) return;
        most = apart(eye, (float *)(player + BEAM_END));
        for (i = 0; i < list->count; i++) {
            const float *box = box_of(list->items[i]);
            float far_ = meets_box(eye, way, box, 1);
            if (far_ < 0 || far_ >= best || far_ > most + apart(box, box + 3) * (most < BEAM_FREE ? 0.5f : 1) || *(int *)(list->items[i] + UFO_STATE_NOW) == UFO_DYING + 1) continue;
            best = far_;
            hit = list->items[i];
        }
    }
    if (slice.killed) slice.waits += seconds;
    if (slice.ufo && (hit != slice.ufo || slice.waits > SLICE_WAITS)) {
        if (slice.killed || slice.wide >= SLICE_LEAST) { do_slice(player, slice.ufo); return; }
        slice.ufo = NULL;
    }
    if (!hit) return;
    if (!slice.ufo) { slice.ufo = hit; slice.wide = slice.waits = 0; memcpy(slice.first, way, sizeof way); }
    memcpy(slice.last, way, sizeof way);
    {
        const float *box = box_of(hit);
        slice.wide = acosf(fmaxf(fminf(dot(slice.first, way), 1), -1)) / fminf(atan2f(apart(box, box + 3) / 2 * 0.6f, apart(eye, place_of(hit))), SLICE_MOST);
    }
    if (slice.wide >= SLICE_ENOUGH) do_slice(player, hit);
}

static int guards_called(void) { int i, n = 0; for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].calls > 0) n += hunters[i].calls; return n; }
/* What a boss calls comes first, then a boss, then a kind that's new in this wave, then anything. */
static int pick_kind(const int *here)
{
    int k, n = waves.number;
    if (guards_called()) return 9;
    for (k = 0; k < COUNT(boss_kinds); k++) if (waves.bosses & 1 << k) return boss_kinds[k];
    for (k = 0; k < COUNT(wave_kinds) && !waves.debut; k++) if (n > 1 && wave_kinds[k].from == n) { waves.debut = 1; return wave_kinds[k].kind; }
    do k = rand() % COUNT(wave_kinds); while (wave_kinds[k].from > n);
    k = wave_kinds[k].kind;
    if (job_of(k) != RAMS && here[k] > n / (job_of(k) <= SHOOTS ? 4 : 8)) return wave_kinds[0].kind;
    return k;
}

/* "Kills hit the next enemy": the closest one around takes a hit too. That one doesn't pass it on, or a wave is gone at once. */
static void jump_on(int from)
{
    float best = rogue.on ? (float)gives(BUY_JUMP) : 0;
    int i, next = -1;
    if (!(best > 0) || hunters[from].struck) return;
    for (i = 0; i < COUNT(hunters); i++) {
        BYTE *ufo = hunters[i].ufo;
        float away;
        if (i == from || !ufo || !hunters[i].chases || hunters[i].leaves || is_dying(ufo) || is_dazed(ufo)) continue;
        if ((away = apart(place_of(ufo), place_of(hunters[from].ufo))) < best) { best = away; next = i; }
    }
    if (next < 0) return;
    mega->log("it jumps on to enemy %p, %.0f m away", hunters[next].ufo, best);
    hunters[next].struck = 1;
    do_play(BUILDING_BLAST, place_of(hunters[next].ufo), 5, 0, 0);
    strike(next);
    if (!is_dying(hunters[next].ufo)) hunters[next].struck = 0;     /* it lives on, and its end is his own work */
}

/* A laser of a Mothership cuts an enemy of the other team in half. */
static int (*do_cut_enemy)(BYTE *, BYTE *, const float *, const float *) = cut_enemy;
static void run_ship_cut(BYTE *player)
{
    BYTE *ufo = ship_cut.ufo;
    float normal[3], up[3] = {chance(-1, 1), chance(0.3f, 1), chance(-1, 1)};
    int i;
    ship_cut.ufo = NULL;
    for (i = 0; ufo && i < COUNT(hunters) && hunters[i].ufo != ufo; i++) {}
    if (!ufo || i == COUNT(hunters) || !can_fight(i) || !is_listed(enemies_here(player), ufo)) return;
    if (!make_unit(ship_cut.way)) return;
    cross(normal, ship_cut.way, up);
    if (!make_unit(normal)) return;
    cut_blast = 0.35f;                      /* in a war there's enough fire already, and you should see the halves */
    i = do_cut_enemy(player, ufo, normal, ship_cut.from) ? i : i - COUNT(hunters);
    cut_blast = 1;
    if (i >= 0) { mega->log("a laser of %s cuts a %s in half", teams[ship_cut.by - 1], enemies[hunters[i].kind].name); hunters[i].ufo = NULL; }
    else wound(i + COUNT(hunters), 1e6f, ship_cut.by);
}

/* ---- what a Mothership's weapons sound like: the game's own ray while a laser is on, and its cannon warning while a cannon
 * loads. Both go on until they're stopped. A laser is heard from the closest place along the ray. */
#define RAY_HUM          "sweep_ray"
#define CANNON_HUM       "CannonWarningLoop"
#define EFFECT_KIND      0x19c          /* which effect it was made from */
#define EFFECT_PARTS     0x190
static struct { BYTE *object; void *kind; const char *name; } hums[COUNT(ships)][SHIP_GUNS];

static BYTE *game_hum(const char *name, const float *at)
{
    return start_effect(name, at, 1, name[0] == 's' ? 2 : 1, name[0] == 's' ? 2 : 0);      /* the ray's second part is a light */
}
/* Moves it, or stops it when there's no place. The game may have thrown it away already. */
static int game_move_hum(BYTE *object, void *kind, const float *at)
{
    BYTE *scene = GLOBAL(BYTE *, CURRENT_SCENE);
    List *all = scene ? objects(scene, TYPE_EFFECT) : NULL;
    unsigned i, count;
    for (i = 0; all && i < all->count && all->items[i] != object; i++) {}
    if (!all || i == all->count || object[0x1c] & 8 || *(void **)(object + EFFECT_KIND) != kind) return 0;
    if (at) { ((void (__thiscall *)(BYTE *, const float *))AT(0x5d8d50))(object, at); return 1; }
    count = *(unsigned *)(object + EFFECT_PARTS + 4);
    for (i = 0; i < count; i++) {
        void **part = (*(void ****)(object + EFFECT_PARTS))[i];
        ((void (__thiscall *)(void *))((void **)*part)[1])(part);
    }
    return 1;
}
static BYTE *(*do_hum)(const char *, const float *) = game_hum;
static int (*do_move_hum)(BYTE *, void *, const float *) = game_move_hum;

static void run_ship_sounds(BYTE *player)
{
    int i, g, k;
    for (i = 0; i < COUNT(ships); i++) for (g = 0; g < SHIP_GUNS; g++) {
        const char *name = NULL;
        float at[3];
        if (hunters[i].ufo && hunters[i].kind == SHIP_KIND && ships[i].points && !is_dying(hunters[i].ufo)) {
            const float *middle = place_of(hunters[i].ufo);
            for (k = 0; k < 3; k++) at[k] = middle[k] + ships[i].gun[g].at[k];
            if (g >= SHIP_LASERS) { if (ships[i].gun[g].time > SHIP_LOADS - SHIP_CHARGES) name = CANNON_HUM; }
            else if (ships[i].gun[g].firing > 0) {
                float along[3], to[3], part;
                for (k = 0; k < 3; k++) { along[k] = ships[i].gun[g].end[k] - at[k]; to[k] = ((float *)(player + 0x194))[k] - at[k]; }
                part = dot(along, along) > 1 ? fminf(fmaxf(dot(to, along) / dot(along, along), 0), 1) : 0;
                for (k = 0; k < 3; k++) at[k] += along[k] * part;
                name = RAY_HUM;
            }
        }
        if (hums[i][g].object && (hums[i][g].name != name || !do_move_hum(hums[i][g].object, hums[i][g].kind, at))) {
            if (hums[i][g].name != name) do_move_hum(hums[i][g].object, hums[i][g].kind, NULL);
            hums[i][g].object = NULL;
        }
        if (!name || hums[i][g].object) continue;
        hums[i][g].object = do_hum(name, at);
        hums[i][g].name = name;
        if (hums[i][g].object) hums[i][g].kind = *(void **)(hums[i][g].object + EFFECT_KIND);
    }
}

static void run_enemies(BYTE *player, float seconds)
{
    static float was[3];
    const float *at = (float *)(player + 0x194);
    BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
    float moved, fast, before[3], his_speed[3];
    int i, chasing = 0, here[COUNT(enemies)] = {0}, home;
    List *list;
    if (!(seconds > 0)) return;
    run_health(seconds);
    moved = apart(was, at);
    fast = moved / seconds;
    memcpy(before, was, sizeof was);
    for (i = 0; i < 3; i++) his_speed[i] = fast < 3000 ? (at[i] - was[i]) / seconds : 0;     /* a trip isn't flying */
    memcpy(was, at, sizeof was);
    memcpy(he_was, at, 12);
    memcpy(he_goes, his_speed, 12);
    home = planet && planet == GLOBAL(BYTE *, EARTH) && !player[IN_SPACE] && fabsf(at[1]) < 20000 && !*(BYTE **)(player + GOING_TO) && !doomed();
    list = home ? enemies_here(player) : NULL;
    if (!home) {                            /* they are still there when you get back */
        memset(bolts, 0, sizeof bolts);
        for (i = 0; i < COUNT(hunters); i++) hunters[i].on = 0;
        if (war.on && (!GLOBAL(BYTE *, EARTH) || doomed())) stop_war("the Earth is gone");
        if (!wave_runs() || (waves.away -= seconds) > 0) return;
        waves.away = 20;
        if (!GLOBAL(BYTE *, EARTH) || doomed()) say("The Earth is gone, so no more waves come. Start a new run in the main menu");
        return;
    }
    waves.away = 6;
    run_bolts(before, at, seconds);
    find_spawned(list, seconds);
    for (i = 0; i < COUNT(hunters); i++) {
        if (!hunters[i].ufo) continue;
        if ((!list || !list->count) && hunters[i].team && war.on && !war.endless) stop_war("they are all gone, he left or cleared them");
        if (!list || !is_listed(list, hunters[i].ufo)) { if (hunters[i].chases && !hunters[i].leaves && wave_runs()) comes_again(i); hunters[i].ufo = NULL; continue; }     /* a trip to another city */
        if (is_dazed(hunters[i].ufo)) {         /* the game throws it around, and it comes after him again when that's over */
            if (!hunters[i].dazed) mega->log("enemy %p is hit but not dead", hunters[i].ufo);
            hunters[i].dazed = 1;
            hunters[i].steered = hunters[i].on = 0;
            hunters[i].time = hunters[i].burst = 0;
            memset(hunters[i].speed, 0, sizeof hunters[i].speed);
            chasing += hunters[i].chases;
            continue;
        }
        if (hunters[i].dazed) { hunters[i].dazed = 0; mega->log("enemy %p goes on after the hit, state %d", hunters[i].ufo, *(int *)(hunters[i].ufo + UFO_STATE_NOW)); }
        if (!is_dying(hunters[i].ufo)) run_poison(i, seconds);
        if (is_dying(hunters[i].ufo)) {
            mega->log("the enemy after you is done for");
            if (!hunters[i].fell && !hunters[i].raids) earn(hunters[i].boss ? HIT_BOSS : hunters[i].laser ? HIT_WALKER : HIT_ENEMY);
            jump_on(i);
            hunters[i].ufo = NULL;
            continue;
        }
        if (hunters[i].raids) { run_raid(player, i, list, seconds); continue; }
        if (!(hunters[i].team ? run_fighter(player, i, his_speed, seconds) : run_hunter(player, i, fast, his_speed, seconds))) { hunters[i].ufo = NULL; continue; }
        chasing += hunters[i].chases && !hunters[i].leaves && !hunters[i].team;
        if (hunters[i].chases && !hunters[i].leaves) here[hunters[i].kind]++;
    }
    run_guards(seconds);
    waves.alive = chasing;
    run_war(list, seconds);
    if (!wave_runs() || !arena.there || (waves.wait -= seconds) > 0 || want_spawn || spawned.kind >= 0) return;
    if (!enemies_left()) { end_wave(); return; }
    if (!waves.to_come || (chasing >= wave_at_once(waves.number) && !guards_called()) || !list || list->count >= 14) return;
    waves.wait = guards_called() ? 0.5f : fmaxf(3 - 0.3f * waves.number, 1);
    next_kind = pick_kind(here);
    want_spawn = 1;
}

/* From the middle, as if the dome was as high as it's wide. */
static float wall_distance(const float *at)
{
    float up = at[1] * (arena.wide / arena.high);
    return sqrtf(at[0] * at[0] + up * up + at[2] * at[2]);
}

/* Takes him to the city of this run, and keeps him in it. */
static void run_wall(BYTE *player, float seconds)
{
    float *at = (float *)(player + 0x194), far_out, to[3];
    int k, home;
    if (!rogue.on || trip_fake || want_city[0] || go_on.city[0] || *(BYTE **)(player + GOING_TO) || !GLOBAL(BYTE *, EARTH) || doomed()) return;
    if (!arena.there) {
        if (health.beaten > 0 || (arena.wait -= seconds) > -1) return;
        arena.wait = 6;                     /* until the next try */
        if (++arena.tries > 2) pick_arena(6);
        strcpy(want_city, arenas[arena.city].name);
        return;
    }
    if ((arena.grace -= seconds) > 0) return;
    far_out = wall_distance(at);
    home = *(BYTE **)(player + NEAR_PLANET) == GLOBAL(BYTE *, EARTH) && !player[IN_SPACE];
    if (!home || !(far_out < arena.wide + 2000)) {
        if ((arena.out += seconds) < 1.5f) return;
        mega->log("he got out of %s, to %.0f %.0f %.0f. Taking him back", arenas[arena.city].shown, at[0], at[1], at[2]);
        arena.there = arena.tries = 0;
        arena.wait = 0;
        return;
    }
    arena.out = 0;
    if (far_out < arena.wide * 0.8f) arena.told = 0;
    if (far_out <= arena.wide - WALL_STOPS) return;
    for (k = 0; k < 3; k++) to[k] = at[k] * ((arena.wide - WALL_STOPS) / far_out);
    move_player(player, to);
    if (!arena.told++) { say("This is the edge of %s", arenas[arena.city].shown); mega->log("at the wall, %.0f %.0f %.0f", at[0], at[1], at[2]); }
}

/* Called from the player's drawing, below. */
static void draw_ray(BYTE *player, const float *from, const float *to, float width, float *color);
static void game_glow_at(const float *at, const float *color, float size) { ((void (__cdecl *)(const float *, const float *, float, int, int))AT(0x640140))(at, color, size, 0, 1); }
static void (*do_shine)(const float *, const float *, float) = game_glow_at;
static int rays_drawn;
#define RING_PARTS       32
static void draw_spin(BYTE *player, int i)
{
    static const float glow[4] = {1, 0.15f, 0.08f, 1};
    float red[4] = {1, 0.12f, 0.06f, 1}, hot[4] = {1, 0.8f, 0.7f, 1}, from[3], ahead[3], side[3], end[3], last[3], turn, time = hunters[i].time;
    int k, n;
    if (time < SPIN_RESTS) return;
    memcpy(from, place_of(hunters[i].ufo), 12);
    spin_plane(i, ahead, side);
    if (time < SPIN_RESTS + SPIN_AIMS) {
        red[3] = 0.5f;
        for (n = 0; n <= RING_PARTS; n++) {
            turn = n * 6.2831853f / RING_PARTS;
            for (k = 0; k < 3; k++) end[k] = from[k] + (ahead[k] * cosf(turn) + side[k] * sinf(turn)) * SPIN_REACH / 2;
            if (n) draw_ray(player, last, end, 0.5f, red);
            memcpy(last, end, 12);
        }
        do_shine(from, glow, (time - SPIN_RESTS) / SPIN_AIMS);
        return;
    }
    turn = spin_angle(time);
    for (k = 0; k < 3; k++) end[k] = from[k] + (ahead[k] * cosf(turn) + side[k] * sinf(turn)) * SPIN_REACH;
    draw_ray(player, from, end, 3, red);
    draw_ray(player, from, end, 1, hot);
    do_shine(from, glow, 0.6f);
}
static void draw_war(BYTE *player)
{
    static const float glows[2][4] = {{1, 0.08f, 0.04f, 1}, {0.05f, 0.25f, 1, 1}};
    int i;
    for (i = 0; i < COUNT(hunters); i++) {
        float color[4], hot[4] = {1, 0.45f, 0.35f, 1};
        if (hunters[i].team == 2) { hot[0] = 0.35f; hot[1] = 0.6f; hot[2] = 1; }
        if (!hunters[i].ufo || !(hunters[i].team || ((hunters[i].raids || hunters[i].boss) && hunters[i].kind == SHIP_KIND)) || hunters[i].fell || is_dying(hunters[i].ufo)) continue;
        memcpy(color, glows[hunters[i].team == 2], sizeof color);
        if (hunters[i].kind == SHIP_KIND) {
            const int side = hunters[i].team == 2;
            int g, k;
            for (g = 0; ships[i].points && g < SHIP_GUNS; g++) {
                float from[3], load = (ships[i].gun[g].time - SHIP_LOADS + SHIP_CHARGES) / SHIP_CHARGES;
                for (k = 0; k < 3; k++) from[k] = place_of(hunters[i].ufo)[k] + ships[i].gun[g].at[k];
                do_shine(from, glows[side], g < SHIP_LASERS ? ships[i].gun[g].firing > 0 ? 0.15f : 0.05f : 0.05f + 0.3f * fmaxf(fminf(load, 1), 0));
                if (g >= SHIP_LASERS || !(ships[i].gun[g].firing > 0) || hunters[i].leaves) continue;
                draw_ray(player, from, ships[i].gun[g].end, 6, color);
                draw_ray(player, from, ships[i].gun[g].end, 1.5f, hot);
                do_shine(ships[i].gun[g].end, glows[side], 0.12f);
            }
            continue;
        }
        do_shine(place_of(hunters[i].ufo), glows[hunters[i].team - 1], 0.08f);        /* it's as big on the screen from far away */
        if (!(hunters[i].firing > 0) || hunters[i].leaves) continue;
        draw_ray(player, hole_of(i), hunters[i].end, 3.5f, color);
        draw_ray(player, hole_of(i), hunters[i].end, 0.6f, hot);
        do_shine(hunters[i].end, glows[hunters[i].team - 1], 0.1f);
    }
}

static void draw_old_lasers(BYTE *player);
static void draw_lasers(BYTE *player)
{
    draw_war(player);
    draw_old_lasers(player);
}
static void draw_old_lasers(BYTE *player)
{
    static const float blue_glow[4] = {0.08f, 0.25f, 1, 1};
    static const float glow[4] = {1, 0.15f, 0.08f, 1};
    int i, k;
    for (i = 0; i < COUNT(hunters); i++) {
        float red[4] = {1, 0.12f, 0.06f, 1}, hot[4] = {1, 0.8f, 0.7f, 1}, from[3], end[3];
        int fires = hunters[i].time >= LASER_AIMS;
        if (!hunters[i].ufo || !hunters[i].on) continue;
        memcpy(from, hole_of(i), 12);
        for (k = 0; k < 3; k++) end[k] = from[k] + (hunters[i].end[k] - from[k]) * (fires ? 3 : 1);
        if (!fires) red[3] = 0.5f;
        draw_ray(player, from, end, fires ? 1.6f : 0.15f, red);
        if (fires) draw_ray(player, from, end, 0.5f, hot);
        do_shine(from, glow, fires ? 1.2f : 0.5f * hunters[i].time);        /* the game stretches it: 12 turns the whole screen red */
        if (!rays_drawn++) mega->log("the first laser is drawn, %.0f m long", apart(from, end));
    }
    for (i = 0; i < COUNT(hunters); i++) {              /* it lights up before it shoots */
        float lit = (hunters[i].time - BOLT_RESTS) / BOLT_GLOWS + 1;
        if (!hunters[i].ufo || hunters[i].leaves) continue;
        if (hunters[i].doses) {
            static const float green[4] = {0.2f, 1, 0.1f, 1};
            do_shine(place_of(hunters[i].ufo), green, 0.5f + 0.2f * sinf(hunters[i].poison * 9));
        }
        if ((hunters[i].shoots || hunters[i].job == BLINKS) && lit > 0) do_shine(place_of(hunters[i].ufo), glow, 0.9f * fminf(lit, 1));
        if (hunters[i].job == BURROWS && hunters[i].burst == 1) {       /* there it comes out */
            static const float amber[4] = {1, 0.5f, 0.1f, 1};
            float top[3];
            memcpy(top, place_of(hunters[i].ufo), 12);
            top[1] += 8 - do_height(top);
            do_shine(top, amber, hunters[i].time / WORM_WARNS);
        }
        if (hunters[i].job == SPINS && hunters[i].burst) draw_spin(player, i);
        if (hunters[i].job == PULLS && hunters[i].time > MAGNET_RESTS && !hunters[i].burst) {
            static const float blue[4] = {0.15f, 0.4f, 1, 1};
            float line[4] = {0.3f, 0.6f, 1, 0.8f};
            lit = (hunters[i].time - MAGNET_RESTS) / MAGNET_AIMS;
            do_shine(place_of(hunters[i].ufo), blue, lit);
            draw_ray(player, place_of(hunters[i].ufo), (float *)(player + 0x194), 0.2f + 0.6f * lit, line);
        }
    }
    for (i = 0; i < COUNT(hunters); i++) {              /* both ends of a Burger's beam. The beam is an object, see run_shields */
        const float *color = hunters[i].team == 2 ? blue_glow : glow;
        float end[3], way[3];
        int n = hunters[i].links - 1;
        if (!is_burger(i) || n < 0 || !hunters[n].ufo) continue;
        do_shine(place_of(hunters[i].ufo), color, hunters[i].charge ? 0.35f : 0.15f);
        for (k = 0; k < 3; k++) way[k] = place_of(hunters[i].ufo)[k] - place_of(hunters[n].ufo)[k];
        if (!make_unit(way)) continue;
        for (k = 0; k < 3; k++) end[k] = place_of(hunters[n].ufo)[k] + way[k] * shield_edge(n, way);
        do_shine(end, color, hunters[n].boss ? 0.25f : 0.06f);
    }
    for (i = 0; i < COUNT(bolts); i++) {
        float red[4] = {1, 0.25f, 0.08f, 1}, hot[4] = {1, 0.85f, 0.7f, 1}, tail[3];
        if (bolts[i].left <= 0) continue;
        if (bolts[i].team == 2) { red[0] = 0.08f; red[1] = 0.35f; red[2] = 1; hot[0] = 0.7f; hot[2] = 1; }
        if (bolts[i].team && bolts[i].blast > 0) {
            for (k = 0; k < 3; k++) tail[k] = bolts[i].place[k] - bolts[i].speed[k] * fminf(0.25f, SHELL_LASTS - bolts[i].left);
            draw_ray(player, tail, bolts[i].place, 8, red);
            draw_ray(player, tail, bolts[i].place, 3, hot);
            do_shine(bolts[i].place, bolts[i].team == 2 ? blue_glow : glow, 0.25f);
            continue;
        }
        for (k = 0; k < 3; k++) tail[k] = bolts[i].place[k] - bolts[i].speed[k] / BOLT_SPEED * fminf(BOLT_LONG, (BOLT_LASTS - bolts[i].left) * BOLT_SPEED);
        draw_ray(player, tail, bolts[i].place, 1.8f, red);
        draw_ray(player, tail, bolts[i].place, 0.6f, hot);
        do_shine(bolts[i].place, bolts[i].team == 2 ? blue_glow : glow, bolts[i].team ? 0.08f : 0.3f);
    }
}

static void on_wall(float up, float turn, float *to)
{
    to[0] = cosf(up) * cosf(turn) * arena.wide; to[1] = sinf(up) * arena.high; to[2] = cosf(up) * sinf(turn) * arena.wide;
}
static float wall_row(int i) { return i < 0 ? -wall_rows[-i] : i < wall_count ? wall_rows[i] : 1.5708f; }
/* The part of the wall close to him, as rows of bricks. The rows get fewer bricks towards the top. */
static void draw_wall(BYTE *player)
{
    const float *at = (float *)(player + 0x194), full = 6.2831853f;
    float far_out, up, turn;
    int i, j, k, row, reach = (int)(WALL_SEEN / WALL_CELL) + 1;
    if (!rogue.on || !arena.there || arena.grace > 0) return;
    far_out = wall_distance(at);
    if (far_out < arena.wide - WALL_SEEN * arena.wide / arena.high || far_out > arena.wide * 1.5f) return;
    up = asinf(fmaxf(fminf(at[1] * (arena.wide / arena.high) / far_out, 1), -1));
    turn = atan2f(at[2], at[0]);
    for (row = 0; row + 1 < wall_count && wall_rows[row + 1] <= up; row++) {}
    for (i = row - reach; i <= row + reach; i++) {
        float low, next, wide;
        int bricks, middle;
        if (i < -reach || i >= wall_count) continue;
        low = wall_row(i);
        next = wall_row(i + 1);
        bricks = (int)(cosf((low + next) / 2) * full * arena.wide / WALL_CELL);
        if (bricks < 6) continue;
        wide = full / bricks;
        middle = (int)floorf(turn / wide);
        for (j = middle - reach; j <= middle + reach; j++) {
            float corner[3][3], left = (j + (i & 1) * 0.5f) * wide;
            on_wall(low, left, corner[0]);
            on_wall(low, left + wide, corner[1]);
            on_wall(next, left, corner[2]);
            for (k = 1; k < 3; k++) {
                float half[3] = {(corner[0][0] + corner[k][0]) / 2, (corner[0][1] + corner[k][1]) / 2, (corner[0][2] + corner[k][2]) / 2};
                float shows = 1 - apart(half, at) / WALL_SEEN, purple[4] = {0.55f, 0.1f, 1, 0};
                if (shows < 0.03f) continue;
                purple[3] = shows;
                draw_ray(player, corner[0], corner[k], 0.4f + shows * 0.4f, purple);
            }
        }
    }
}

/* ---- what everything costs, for the log. One look at the clock after each part. */
enum { T_GAME, T_PLANETS, T_TRIPS, T_PIECES, T_THROWN, T_FLYING, T_SMOKE, T_REST, T_PARTS };
static struct { LONGLONG last, frame_at, part[T_PARTS], most[T_PARTS], longest; unsigned frames, slow; float per_ms; } costs;
static LONGLONG clock_now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static void lap(int part)
{
    LONGLONG now = clock_now(), took = now - costs.last;
    costs.part[part] += took;
    if (took > costs.most[part]) costs.most[part] = took;
    costs.last = now;
}
static void tell_costs(void)
{
    static const char *const names[T_PARTS] = {"the game", "planets", "trips", "pieces", "thrown", "flying", "smoke", "rest"};
    char text[400];
    int i, n = 0;
    LONGLONG all = 0;
    if (costs.frames > 100) {
        for (i = 0; i < T_PARTS; i++) {
            if (i) all += costs.part[i];
            n += snprintf(text + n, sizeof text - n, ", %s %.3f (most %.1f)", names[i], costs.part[i] / costs.per_ms / costs.frames, costs.most[i] / costs.per_ms);
        }
        mega->log("speed: %u frames, %u slower than 25 ms, longest %.0f ms. The mod's own work takes %.3f ms a frame%s", costs.frames, costs.slow, costs.longest / costs.per_ms, all / costs.per_ms / costs.frames, text);
    }
    memset(&costs, 0, sizeof costs);
    costs.last = costs.frame_at = clock_now();
}
static void next_frame(void)
{
    LARGE_INTEGER f;
    LONGLONG now = clock_now(), took = now - costs.frame_at;
    if (!costs.per_ms) { QueryPerformanceFrequency(&f); costs.per_ms = f.QuadPart / 1000.0f; }
    if (costs.frame_at && took < costs.per_ms * 2000) {         /* not a pause */
        costs.frames++;
        if (took > costs.per_ms * 25) costs.slow++;
        if (took > costs.longest) costs.longest = took;
    }
    costs.frame_at = costs.last = now;
    if (costs.frames >= 3600) { tell_costs(); }
}

/* In a run you have to buy the megaton. Until then it never charges, and the game thinks it's still reloading. */
static void lock_megaton(BYTE *player, float held, float seconds)
{
    static int locked;
    static float tries;
    float *left = (float *)(player + RELOAD_LEFT);
    if (may_blast()) {
        if (locked) *left = 0;
        locked = 0;
        return;
    }
    locked = 1;
    *left = reloads[reload[0]];
    *charge_of(player) = charge = 0;
    tries = held > 0 ? tries + seconds : 0;
    if (tries > 0.6f && tries - seconds <= 0.6f) say("The megaton is locked. You can buy it in the shop");
}

#ifdef TEST_LINK
static void test_before(BYTE *player, float seconds), test_frame(void), test_item(BYTE *item), test_start(void);
#endif

/* ---- landing shockwave: when he hits the ground fast, everything around him gets knocked down, from the middle out */
#define SHOCK_FROM       90.0f          /* m/s, straight down */
#define SHOCK_NEAR       15.0f          /* m above the ground */
#define SHOCK_WIDE       0.45f          /* m for each m/s, */
#define SHOCK_LEAST      45.0f          /* between these */
#define SHOCK_MOST       160.0f
#define SHOCK_GOES       260.0f         /* m/s */
#define SHOCK_BALL       36.0f          /* m: takes the lower floors, and most of a house */
#define SHOCK_HUGE       150.0f         /* m: a Mothership doesn't mind */
static struct { float at[3], wide, front, dust; int next, all, going, houses, hit; BYTE *struck[32]; } shock;
static struct { float was[3], fell, since; int known; } dive;
#define LOW_FLIGHT       50.0f          /* m above the ground, for the goal */

static void start_shock(BYTE *player, const float *at, float fell)
{
    BYTE *scene = *(BYTE **)(player + 0x610);
    List *city = scene ? objects(scene, TYPE_CITY) : NULL;
    memset(&shock, 0, sizeof shock);
    memcpy(shock.at, at, sizeof shock.at);
    shock.at[1] -= do_height(at);
    shock.wide = fminf(fmaxf(fell * SHOCK_WIDE, SHOCK_LEAST), SHOCK_MOST);
    shock.all = (int)(shock.wide * shock.wide / 600) + 1;
    shock.going = 1;
    did(DID_SHOCKS, 1);
    mega->log("he lands at %.0f m/s, a shockwave of %.0f m at %.0f %.0f %.0f", fell, shock.wide, at[0], shock.at[1], at[2]);
    land_hard(player, city && city->count ? city->items[0] : NULL, at, shock.wide * 0.25f, fell);
    shake_view(player, SHAKE_MOST * (0.5f + 0.5f * shock.wide / SHOCK_MOST));
}

/* He comes down fast, and then he's at the ground and hardly comes down any more. */
static void watch_flight(BYTE *player, float seconds)
{
    const float *at = (float *)(player + 0x194);
    BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
    float down, fast;
    if (!(seconds > 0)) return;
    if (!planet || planet != GLOBAL(BYTE *, EARTH) || player[IN_SPACE] || travelling || doomed()) { dive.known = 0; return; }
    fast = apart(dive.was, at) / seconds;
    down = (dive.was[1] - at[1]) / seconds;
    memcpy(dive.was, at, sizeof dive.was);
    if (!dive.known || fast > 3000) { dive.known = 1; dive.fell = 0; return; }
    did(DID_METERS, fast * seconds);
    if (fast > 30 && !player[UNDER_WATER] && do_height(at) < LOW_FLIGHT) {
        static float low;
        for (low += fast * seconds; low >= 1000; low -= 1000) did(DID_LOW, 1);
    }
    if (down >= dive.fell) { dive.fell = down; dive.since = 0; }
    else if ((dive.since += seconds) > 0.25f) { dive.fell = fmaxf(down, 0); dive.since = 0; }
    if (!landing || rogue.on || shock.going || player[UNDER_WATER] || dive.fell < SHOCK_FROM || down > dive.fell * 0.35f || do_height(at) > SHOCK_NEAR) return;
    start_shock(player, at, dive.fell);
    dive.fell = 0;
}

static void run_shock(BYTE *player, float seconds)
{
    unsigned found[8], j;
    int i, k, n, now = 0;
    List *list;
    if (!shock.going || !(seconds > 0)) return;
    if (!dive.known) { shock.going = 0; return; }
    shock.front += SHOCK_GOES * seconds;
    for (; shock.next < shock.all && now < 3; shock.next++, now++) {
        float turn = shock.next * 2.399963f, out = sqrtf((shock.next + 0.5f) / shock.all) * shock.wide;
        float ball[4] = {shock.at[0] + cosf(turn) * out, shock.at[1] + 22, shock.at[2] + sinf(turn) * out, SHOCK_BALL};
        if (out > shock.front) break;
        n = do_buildings(ball, found, COUNT(found));
        for (i = 0; i < n; i++) if (note_hit_on(ball, SHOCK_BALL, SHOCK_BALL / 2, found[i])) { shock.houses++; if (!city_gone) did(DID_SHOCKED, 1); }
        if (n) { quiet++; do_crash(ball, NULL, 0.7f); quiet--; }
    }
    if (shock.front > shock.dust && shock.dust < shock.wide) {        /* rings of dust that run away from him */
        float spot[3];
        shock.dust += shock.wide / 4;
        for (n = 10, i = 0; i < n; i++) {
            float turn = (i + shock.dust / shock.wide * 2) * 6.2831853f / n;
            spot[0] = shock.at[0] + cosf(turn) * shock.dust; spot[1] = shock.at[1] + 2; spot[2] = shock.at[2] + sinf(turn) * shock.dust;
            do_play(DUST_FLIES, spot, 0.25f + 0.25f * shock.dust / SHOCK_MOST, 0, 0);
        }
    }
    list = enemies_here(player);
    for (j = 0; list && j < list->count && shock.hit < COUNT(shock.struck); j++) {
        BYTE *ufo = list->items[j];
        const float *box = box_of(ufo);
        for (k = 0; k < shock.hit && shock.struck[k] != ufo; k++) {}
        if (k < shock.hit || is_dying(ufo) || apart(box, box + 3) > SHOCK_HUGE || apart(place_of(ufo), shock.at) > fminf(shock.front, shock.wide)) continue;
        shock.struck[shock.hit++] = ufo;
        do_kill(ufo, place_of(ufo));
        list = enemies_here(player);
    }
    if (shock.next >= shock.all && shock.front >= shock.wide) {
        shock.going = 0;
        mega->log("the shockwave hit %d buildings and %d enemies", shock.houses, shock.hit);
    }
}

/* ---- villain goals in Free Mode: one after the other, each with a time limit, for points */
#define GOAL_RESTS       6.0f           /* s between two of them */
static const struct { int what, many, time, points, from; const char *one, *text; } goal_kinds[] = {
    {DID_HOUSES, 40, 90, 500, 0, "", "Destroy %d buildings, no megaton"},
    {DID_ENEMIES, 3, 120, 800, 0, "", "Destroy %d enemies"},
    {DID_THROWS, 5, 90, 500, 0, "", "Throw %d cars or pieces"},
    {DID_FLOWN, 20, 60, 500, 0, "", "Fly through %d buildings"},
    {DID_SHOCKS, 3, 60, 600, 0, "", "Make %d landing shockwaves"},
    {DID_SHOCKED, 15, 60, 600, 0, "", "Hit %d buildings with shockwaves"},
    {DID_THROWN_AT, 6, 90, 700, 0, "", "Hit %d buildings with thrown things"},
    {DID_SLOWED, 10, 60, 600, 0, "", "Destroy %d buildings in slow motion"},
    {DID_LOW, 5, 60, 600, 0, "", "Fly %d km below 50 m"},
    {DID_PLACES, 3, 180, 800, 1, "", "Destroy a building in %d cities"},
    {DID_SLICED, 3, 120, 1000, 1, "", "Cut %d enemies in half"},
    {DID_CITIES, 1, 180, 1500, 2, "Flatten a city with a megaton", ""},
    {DID_PLANETS, 1, 300, 3000, 3, "Destroy a planet or moon", ""},
    {DID_STARS, 1, 300, 4000, 4, "Destroy a star", ""}};
static int away_from_home(int what) { return what == DID_PLANETS || what == DID_STARS; }
static int needs_enemies(int what) { return what == DID_ENEMIES || what == DID_SLICED; }
static int on_buildings(int what) { return what == DID_CITIES || what == DID_HOUSES || what == DID_FLOWN || what == DID_SHOCKED || what == DID_THROWN_AT || what == DID_SLOWED; }
static struct { int on, kind, many, level, last, send, got; float left, wait, next; double seen; } goal;
static int goal_many(int kind) { return goal_kinds[kind].many == 1 ? 1 : (int)(goal_kinds[kind].many * fminf(1 + 0.25f * goal.level, 3) + 0.5f); }
static int goal_pays(void) { return goal_kinds[goal.kind].points + 100 * goal.level; }
static void goal_text(char *out, size_t size)
{
    if (goal_kinds[goal.kind].many == 1) snprintf(out, size, "%s", goal_kinds[goal.kind].one);
    else snprintf(out, size, goal_kinds[goal.kind].text, goal.many);
}
static int goal_got(void) { return smaller(goal.got, goal.many); }
static int no_megaton(int what) { return what == DID_HOUSES || what == DID_FLOWN; }        /* one of them would do it all */
static void pick_goal(int at_home)
{
    int fits[COUNT(goal_kinds)], n = 0, i;
    char text[64];
    for (i = 0; i < COUNT(goal_kinds); i++) {
        int what = goal_kinds[i].what;
        if (away_from_home(what) ? at_home && goal.level < goal_kinds[i].from : !at_home || goal.level < goal_kinds[i].from) continue;
        if (((what == DID_SHOCKS || what == DID_SHOCKED) && !landing) || (needs_enemies(what) && unseen) || (what == DID_SLICED && !cut_enemies) || (on_buildings(what) && city_gone) || (at_home && i + 1 == goal.last)) continue;
        fits[n++] = i;
    }
    if (!n) { goal.wait = GOAL_RESTS; return; }
    goal.kind = fits[lucky(n)];
    goal.last = goal.kind + 1;
    goal.many = goal_many(goal.kind);
    goal.left = (float)goal_kinds[goal.kind].time;
    goal.seen = done[goal_kinds[goal.kind].what];
    goal.got = 0;
    goal.send = needs_enemies(goal_kinds[goal.kind].what) ? goal.many : 0;
    goal.next = 0;
    goal.on = 1;
    goal_text(text, sizeof text);
    show_banner("NEW GOAL", text, 3000);
    mega->log("goal: %s in %.0f s", text, goal.left);
}
static void run_goals(BYTE *player, float seconds)
{
    static const int sent[] = {5, 1, 11, 0};
    BYTE *planet = *(BYTE **)(player + NEAR_PLANET);
    int home = planet && planet == GLOBAL(BYTE *, EARTH) && !player[IN_SPACE];
    char text[64];
    goal_fights = goals && !rogue.on && goal.on && needs_enemies(goal_kinds[goal.kind].what);
    if (!goals || rogue.on) { goal.on = goal.level = 0; goal.wait = 2; return; }
    if (!(seconds > 0) || war.on || war.over > 0 || travelling || menu_open || typing || doomed() || *(BYTE **)(player + GOING_TO)) return;       /* the clock waits for you */
    if (!goal.on) { if ((goal.wait -= seconds) <= 0) pick_goal(home); return; }
    if (goal_fights && !goal.send && goal.got + enemy_count < goal.many) goal.send = 1;       /* one rammed you, or you flew away from it */
    if (goal.send && home && (goal.next -= seconds) <= 0 && next_kind < 0 && !want_spawn && spawned.kind < 0) {
        next_kind = sent[lucky(COUNT(sent))];
        want_spawn = 1;
        goal.send--;
        goal.next = 2.5f;
    }
    {
        int what = goal_kinds[goal.kind].what;
        if (!no_megaton(what) || (!city_gone && !flat.going)) goal.got += (int)(done[what] - goal.seen + 0.5);
        goal.seen = done[what];
    }
    if (goal_got() >= goal.many) {
        int pays = goal_pays();
        score.points += pays;
        score.all += pays;
        did(DID_GOALS, 1);
        snprintf(text, sizeof text, "+%d points", pays);
        show_banner("GOAL DONE", text, 3500);
        mega->log("goal done, %s", text);
        goal.level++;
    } else if ((goal.left -= seconds) <= 0) {
        snprintf(text, sizeof text, "You got %d of %d", goal_got(), goal.many);
        show_banner("TIME'S UP", text, 3500);
        mega->log("goal missed: %s", text);
    } else return;
    goal.on = goal.send = 0;
    goal.wait = GOAL_RESTS;
}

/* ---- the goal of the day: one from a list with a number from a range, picked by the date. No clock: you have until midnight, and it's kept
 * with the statistics. Every kind comes once in as many days as there are kinds. */
static const struct { int what, low, high, step, pays; const char *one, *text; } daily_kinds[] = {
    {DID_HOUSES, 50, 200, 10, 1000, "", "Destroy %d buildings, no megaton"},
    {DID_ENEMIES, 10, 30, 10, 1500, "", "Destroy %d enemies"},
    {DID_THROWS, 10, 50, 10, 1000, "", "Throw %d cars or pieces"},
    {DID_FLOWN, 20, 100, 10, 1000, "", "Fly through %d buildings"},
    {DID_SHOCKS, 10, 30, 10, 1000, "", "Make %d landing shockwaves"},
    {DID_SHOCKED, 50, 150, 10, 1000, "", "Hit %d buildings with shockwaves"},
    {DID_THROWN_AT, 10, 50, 10, 1000, "", "Hit %d buildings with thrown things"},
    {DID_SLOWED, 20, 60, 10, 1000, "", "Destroy %d buildings in slow motion"},
    {DID_LOW, 10, 50, 10, 1000, "", "Fly %d km below 50 m"},
    {DID_PLACES, 3, 10, 1, 1000, "", "Destroy a building in %d cities"},
    {DID_CITIES, 1, 3, 1, 1500, "Flatten a city with a megaton", "Flatten %d cities with megatons"},
    {DID_PLANETS, 1, 3, 1, 2000, "Destroy a planet or moon", "Destroy %d planets or moons"},
    {DID_STARS, 1, 3, 1, 2000, "Destroy a star", "Destroy %d stars"},
    {DID_GALAXIES, 1, 2, 1, 2500, "Destroy a galaxy", "Destroy %d galaxies"}};
static struct { int day, kind, many, got, over, told; int kept_day, kept_got, kept_what, kept_many; float since; double seen; } daily;
static unsigned day_dice(unsigned n) { n = (n ^ n >> 16) * 0x45d9f3b; n = (n ^ n >> 16) * 0x45d9f3b; return n ^ n >> 16; }
static int today(void)
{
    SYSTEMTIME now;
    FILETIME f;
    GetLocalTime(&now);
    if (!SystemTimeToFileTime(&now, &f)) return 1;
    return (int)((((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime) / 864000000000ULL);
}
static void shuffle_days(int turn, int *order)
{
    int i;
    for (i = 0; i < COUNT(daily_kinds); i++) order[i] = i;
    for (i = COUNT(daily_kinds) - 1; i > 0; i--) { int k = day_dice(turn * 64 + i) % (i + 1), was = order[i]; order[i] = order[k]; order[k] = was; }
}
static void daily_of(int day, int *kind, int *many)
{
    int order[COUNT(daily_kinds)], before[COUNT(daily_kinds)], turn = day / COUNT(daily_kinds);
    shuffle_days(turn, order);
    shuffle_days(turn - 1, before);
    if (order[0] == before[COUNT(daily_kinds) - 1]) { order[0] = order[1]; order[1] = before[COUNT(daily_kinds) - 1]; }      /* not the same two days in a row */
    *kind = order[day % COUNT(daily_kinds)];
    *many = daily_kinds[*kind].low + daily_kinds[*kind].step * (day_dice(day + 0x5000000) % ((daily_kinds[*kind].high - daily_kinds[*kind].low) / daily_kinds[*kind].step + 1));
}
static void daily_text(char *out, size_t size)
{
    if (daily.many == 1) snprintf(out, size, "%s", daily_kinds[daily.kind].one);
    else snprintf(out, size, daily_kinds[daily.kind].text, daily.many);
}
/* Twice as much for the highest number as for the lowest. */
static int daily_pays(void)
{
    int low = daily_kinds[daily.kind].low, high = daily_kinds[daily.kind].high;
    return daily_kinds[daily.kind].pays * (100 + 100 * (daily.many - low) / (high - low)) / 100;
}
static void new_day(int day)
{
    char text[64];
    memset(&daily.day, 0, (BYTE *)&daily.kept_day - (BYTE *)&daily.day);
    daily.day = day;
    daily_of(day, &daily.kind, &daily.many);
    if (daily.kept_day == day && daily.kept_what == daily_kinds[daily.kind].what && daily.kept_many == daily.many) daily.got = daily.kept_got;
    daily.over = daily.got >= daily.many;
    daily.seen = done[daily_kinds[daily.kind].what];
    daily_text(text, sizeof text);
    mega->log("today's goal: %s, %d so far", text, daily.got);
}
static void run_daily(float seconds)
{
    char text[64];
    int what, day = today();
    if (daily.day != day) new_day(day);
    what = daily_kinds[daily.kind].what;
    if (dailies && !rogue.on && !daily.over && (!no_megaton(what) || (!city_gone && !flat.going))) daily.got += (int)(done[what] - daily.seen + 0.5);
    daily.seen = done[what];
    if (!dailies || rogue.on || daily.over) return;
    if (daily.got >= daily.many) {
        int pays = daily_pays();
        daily.got = daily.many;
        daily.over = 1;
        score.points += pays;
        score.all += pays;
        did(DID_DAILIES, 1);
        snprintf(text, sizeof text, "+%d points. A new one tomorrow", pays);
        show_banner("DAILY GOAL DONE", text, 4000);
        mega->log("daily goal done, +%d points", pays);
    } else if (!daily.told && !travelling && !menu_open && !typing && (daily.since += seconds) > 4 && (int)(banner.until - GetTickCount()) <= 0) {
        daily.told = 1;
        daily_text(text, sizeof text);
        show_banner("TODAY'S GOAL", text, 4000);
    }
}
static int daily_shows(void) { return dailies && !rogue.on && daily.many && !daily.over; }

/* A new ray of heat vision, however long it lasts. */
static void count_lasers(BYTE *player)
{
    static int was;
    int on = *(float *)(player + BEAM_ON) > 0;
    if (on && !was) did(DID_LASERS, shot_counts[shots]);
    was = on;
}

static void __attribute__((fastcall, force_align_arg_pointer)) my_update(BYTE *player, void *unused, float seconds)
{
    static float left_before[COUNT(powers)];
    float *hold = charge_of(player), before = *hold, after, was_at[3];
    BYTE *was_in;
    int i;
    (void)unused;
    if (!in_free_mode()) leave_free_mode();
    if (trip_fake) fill_new_places("before an update");
    if (player == GLOBAL(BYTE *, PLAYER)) next_frame();
#ifdef TEST_LINK
    if (player == GLOBAL(BYTE *, PLAYER) && in_free_mode()) test_before(player, seconds);
#endif
    memcpy(was_at, player + 0x194, sizeof was_at);
    was_in = *(BYTE **)(player + PLAYER_SCENE);
    real_update(player, player == GLOBAL(BYTE *, PLAYER) ? own_time(seconds) : seconds);
    if (player != GLOBAL(BYTE *, PLAYER)) return;
    if (!in_free_mode()) return;
    if (was_in == *(BYTE **)(player + PLAYER_SCENE)) no_recoil(player, was_at);
    lap(T_GAME);
    if (seconds > 0) last_update = GetTickCount();
    if (!push.planet[0]) drop_built();          /* nothing came of the last one */
    prepare_cut();
    if (!reloads_changed) {
        memcpy(normal_reloads, &GLOBAL(float, POWER_RELOADS), sizeof normal_reloads);
        reloads_changed = 1;
    }
    if (rogue.picked && !rogue.on) start_run();
    after = *hold;
    *hold = charged(before, after, speeds[speed]);
    if (!may_break() && *hold > PLANET_HOLD - 1) *hold = PLANET_HOLD - 1;
    for (i = 0; i < COUNT(powers); i++) {
        float *left = (float *)(player + RELOAD_LEFT) + i, most = reloads[reload[i]];
        (&GLOBAL(float, POWER_RELOADS))[i] = most;
        if (*left > most) *left = most;
        if (i && *left > left_before[i] + 0.05f) { mega->log("%s used, cooldown %.1f s", powers[i], *left); if (i == 2) did(DID_PARALYZES, 1); }
        left_before[i] = *left;
    }
    lock_megaton(player, after, seconds);
    count_lasers(player);
    if (rogue.on && waves.number > done[DID_WAVE]) done[DID_WAVE] = waves.number;
    watch_town();
    watch_restart(player);
    lap(T_REST);
    follow_map();
    run_nova(seconds);
    run_rock(seconds);
    run_chunks(seconds);
    run_ruin(player, seconds);
    run_props(seconds);
    run_remains(seconds);
    lap(T_PLANETS);
    do_jobs();
    run_push(player);
    watch_cut(player, seconds);
    run_space_shot(seconds);
    run_trip(player);
    watch_galaxies(player, seconds);
    lap(T_TRIPS);
    lift_pieces();
    pull_pieces(player, seconds);
    watch_held_car(player);
    let_go(player);
    lap(T_PIECES);
    follow_thrown(seconds);
    lap(T_THROWN);
    fly_through((float *)(player + 0x194), own_time(seconds));
    lap(T_FLYING);
    run_smoke((float *)(player + 0x194), seconds);
    lap(T_SMOKE);
    run_enemies(player, seconds);
    run_ship_cut(player);
    run_shields(player, seconds);
    run_ship_sounds(player);
    run_slice(player, seconds);
    run_flat();
    watch_flight(player, own_time(seconds));
    run_shock(player, seconds);
    run_goals(player, own_time(seconds));
    run_daily(own_time(seconds));
    run_wall(player, seconds);
    watch_game(player, before);
    run_photo(player);          /* last: until here, seconds goes with the old speed */
    lap(T_REST);
}

/* ------------------------------------------------------------- settings */
/* What you pick in the menu is kept in Mods\\villain_sandbox.ini. It's only ever used in Free Mode: everything that
 * reads these checks for that, and leave_free_mode gives the game its own cooldowns back. The file has the
 * real numbers, so the lists in the menu can change without mixing them up. */
static char settings_path[MAX_PATH];
static int help_seen;
typedef struct { const char *name; const float *from; const int *whole; int count, *to; } Setting;
static const Setting settings[] = {
    {"charge_speed", speeds, NULL, COUNT(speeds), &speed},
    {"megaton_cooldown", reloads, NULL, COUNT(reloads), &reload[0]},
    {"heat_vision_cooldown", reloads, NULL, COUNT(reloads), &reload[1]},
    {"paralyze_cooldown", reloads, NULL, COUNT(reloads), &reload[2]},
    {"multishot", NULL, shot_counts, COUNT(shot_counts), &shots},
    {"multishot_spread", spreads, NULL, COUNT(spreads), &spread},
    {"heat_vision_cuts_planets", NULL, off_on, COUNT(off_on), &cut_planets},
    {"heat_vision_cuts_enemies", NULL, off_on, COUNT(off_on), &cut_enemies},
    {"war_red", NULL, war_kinds, COUNT(war_kinds), &war_team[0]},
    {"war_blue", NULL, war_kinds, COUNT(war_kinds), &war_team[1]},
    {"war_size", NULL, war_sizes, COUNT(war_sizes), &war_size},
    {"tweaked_mothership", NULL, off_on, COUNT(off_on), &tweaked},
    {"war_burgers", NULL, war_helpers, COUNT(war_helpers), &war_burgers},
    {"war_mothership", NULL, ship_teams, COUNT(ship_teams), &war_ships},
    {"war_launches", NULL, war_sizes, COUNT(war_sizes), &war_launches},
    {"invisible", NULL, off_on, COUNT(off_on), &unseen},
    {"landing_shockwave", NULL, off_on, COUNT(off_on), &landing},
    {"villain_goals", NULL, off_on, COUNT(off_on), &goals},
    {"daily_goal", NULL, off_on, COUNT(off_on), &dailies},
};
static float setting_value(const Setting *s, int i) { return s->whole ? s->whole[i] : s->from[i]; }

static void settings_text(char *out, int room)
{
    int i, n = snprintf(out, room, "; Villain Sandbox. Only used in Free Mode. Delete this file to go back to normal.\n");
    for (i = 0; i < COUNT(settings); i++) n += snprintf(out + n, room - n, "%s=%g\n", settings[i].name, setting_value(&settings[i], settings[i].to == &unseen && seen_before ? 0 : *settings[i].to));      /* a war makes you invisible for a while, that isn't your setting */
    snprintf(out + n, room - n, "enemy=%s\nkeys_shown=%d\n", enemies[enemy].name, help_seen);
}

/* One line of the file. Anything it doesn't know is left alone, and a number that isn't in the menu becomes the closest one. */
static void read_setting(char *line)
{
    char *value = strchr(line, '='), *end;
    int i, k;
    if (*line == ';' || !value) return;
    *value++ = 0;
    value[strcspn(value, "\r\n")] = 0;
    if (!strcmp(line, "keys_shown")) { help_seen = *value == '1'; return; }
    if (!strcmp(line, "enemy")) { for (i = 0; i < COUNT(enemies); i++) if (!strcmp(value, enemies[i].name)) enemy = i; return; }
    for (i = 0; i < COUNT(settings); i++) if (!strcmp(line, settings[i].name)) {
        float wanted = strtof(value, &end);
        int best = 0;
        if (end == value || !(wanted >= 0 && wanted < 1e6f)) return;
        for (k = 1; k < settings[i].count; k++) if (fabsf(setting_value(&settings[i], k) - wanted) < fabsf(setting_value(&settings[i], best) - wanted)) best = k;
        *settings[i].to = best;
    }
}

#define SETTINGS_ROOM    1024
static char settings_saved[SETTINGS_ROOM];
static void load_settings(void)
{
    char line[128];
    FILE *file = *settings_path ? fopen(settings_path, "r") : NULL;
    if (file) {
        while (fgets(line, sizeof line, file)) read_setting(line);
        fclose(file);
        mega->log("your settings are back");
    }
    settings_text(settings_saved, sizeof settings_saved);
}

/* Called every frame. Writes the file a second after the last change, not for every step on the way. */
static void save_settings(int now)
{
    static char last[SETTINGS_ROOM];
    static DWORD changed;
    char text[SETTINGS_ROOM];
    FILE *file;
    if (!*settings_path || rogue.on) return;
    settings_text(text, sizeof text);
    if (strcmp(text, last)) { strcpy(last, text); changed = GetTickCount(); }
    if (!strcmp(text, settings_saved) || (!now && GetTickCount() - changed < 1000)) return;
    strcpy(settings_saved, text);           /* also when it fails, so it isn't tried every frame */
    if (!(file = fopen(settings_path, "w"))) { mega->log("couldn't save your settings"); return; }
    fputs(text, file);
    mega->log(fclose(file) ? "couldn't save your settings" : "your settings are saved");
}

/* The game can stop at any moment, so what you've done is written every now and then, and first to another file. */
#define STATS_EVERY      15000
static char stats_path[MAX_PATH + 32];
static double stats_saved;              /* all of them together, to see that something changed */
static double stats_sum(void) { double sum = 0; int i; for (i = 0; i < DIDS; i++) sum += done[i]; return sum + daily.day * 1000.0 + daily.got; }
static void load_stats(void)
{
    char line[128], *value, *end;
    FILE *file = *stats_path ? fopen(stats_path, "r") : NULL;
    int i;
    if (!file) return;
    while (fgets(line, sizeof line, file)) {
        double n;
        if (*line == ';' || !(value = strchr(line, '='))) continue;
        *value++ = 0;
        n = strtod(value, &end);
        if (end == value || !(n >= 0 && n < 1e15)) continue;
        for (i = 0; i < DIDS; i++) if (!strcmp(line, deeds[i].name)) done_before[i] = n;
        if (!strcmp(line, "daily_day") && n < 1e9) daily.kept_day = (int)n;
        if (!strcmp(line, "daily_so_far") && n < 1e9) daily.kept_got = (int)n;
        if (!strcmp(line, "daily_what") && n < 1e9) daily.kept_what = (int)n;       /* another version may have another goal for the same day */
        if (!strcmp(line, "daily_many") && n < 1e9) daily.kept_many = (int)n;
    }
    fclose(file);
}
static void save_stats(int now)
{
    static DWORD last;
    char other[sizeof stats_path + 4];
    double sum = stats_sum();
    FILE *file;
    int i;
    if (!*stats_path || sum == stats_saved || (!now && GetTickCount() - last < STATS_EVERY)) return;
    last = GetTickCount();
    stats_saved = sum;
    snprintf(other, sizeof other, "%s.new", stats_path);
    if (!(file = fopen(other, "w"))) { mega->log("couldn't save the statistics"); return; }
    fputs("; Statistics of Villain Sandbox. Delete this file to start from 0.\n", file);
    for (i = 0; i < DIDS; i++) fprintf(file, "%s=%.0f\n", deeds[i].name, done_ever(i));
    if (daily.day) fprintf(file, "daily_day=%d\ndaily_what=%d\ndaily_many=%d\ndaily_so_far=%d\n", daily.day, daily_kinds[daily.kind].what, daily.many, daily.got);
    if (fclose(file) || !MoveFileExA(other, stats_path, MOVEFILE_REPLACE_EXISTING)) mega->log("couldn't save the statistics");
}

static void find_settings(void)
{
    HMODULE me;
    char *name;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (const char *)find_settings, &me)) return;
    if (GetModuleFileNameA(me, settings_path, sizeof settings_path) >= sizeof settings_path - 24 || !(name = strrchr(settings_path, '\\'))) { *settings_path = 0; return; }
    strcpy(name + 1, "villain_sandbox.ini");
    snprintf(stats_path, sizeof stats_path, "%.*s", (int)(name + 1 - settings_path), settings_path);
    strcat(stats_path, "villain_sandbox_stats.ini");
}

/* --------------------------------------------------------- menu and keys */
#define HELP_TIME 30000                 /* thousandths of a second */
static DWORD help_since;
static int menu_open, closing, stats_open, war_open;
static DWORD held_since[256], last_repeat[256];

/* In VR the controllers stand in for a few of the keys: which ones depends on what's open. Both sticks pressed in is the menu. */
static unsigned vr_now, vr_new;
static int vr_seen;                     /* there are controllers, so it's worth telling about them */
static void read_vr(int playing)
{
    unsigned now = mega->version >= 4 && playing ? mega->vr_buttons() : 0;
    vr_new = now & ~vr_now;
    vr_now = now;
    if (now) vr_seen = 1;
}
static unsigned vr_button(int key)
{
    int open = menu_open || typing;
    switch (key) {
        case PAD0: return VR_BOTH_STICKS | (typing ? VR_UPPER : 0);
        case PAD_DOT: return menu_open ? VR_UPPER : 0;
        case PAD8: return menu_open ? VR_LOWER : 0;
        case ENTER: return typing || ((rogue.on || war_open) && menu_open) ? VR_TRIGGER : 0;
        case UP: return open ? VR_UP : 0;
        case DOWN: return open ? VR_DOWN : 0;
        case LEFT: return menu_open ? VR_LEFT : 0;
        case RIGHT: return menu_open ? VR_RIGHT : 0;
    }
    return 0;
}
static int pressed(int key) { return mega->key_pressed(key) || (vr_new & vr_button(key)); }
static int held(int key) { return mega->key_held(key) || (vr_now & vr_button(key)); }

/* True when a key goes down, and again while it's held. */
static int repeats(int key)
{
    DWORD now = GetTickCount();
    if (pressed(key)) { held_since[key] = last_repeat[key] = now; return 1; }
    if (held(key) && held_since[key] && now - held_since[key] > 400 && now - last_repeat[key] > 60) {
        last_repeat[key] = now;
        return 1;
    }
    return 0;
}

/* ---- the health bar, the points and the shop, drawn as pictures here and shown by the loader in the corners of the screen. */
#define PANEL_W          420
#define PANEL_H          190            /* room for both teams, two Motherships, the points and the news */
#define BAR_W            400
#define BAR_H            36
#define HUD_SCALE        (1 / 1300.0f)  /* a pixel, as a part of the screen's height */
/* Puts a color over what's there. Everything is multiplied by its alpha. */
static void dab(float *p, float r, float g, float b, float a)
{
    float under = 1 - a;
    p[0] = r * a + p[0] * under; p[1] = g * a + p[1] * under; p[2] = b * a + p[2] * under; p[3] = a + p[3] * under;
}
static unsigned pixel_of(const float *p)
{
    unsigned c[4];
    int k;
    for (k = 0; k < 4; k++) c[k] = (unsigned)(fminf(fmaxf(p[k], 0), 1) * 255 + 0.5f);
    return c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
}

/* A line of text at the right side of that picture, white with a black edge. Windows draws the letters. */
static void write_line(unsigned *out, const char *text, int top, int high)
{
    static unsigned *drawn;
    static HDC to;
    static BYTE wide[PANEL_W * 40];
    const RECT all = {0, 0, PANEL_W, 40};
    HFONT font;
    HGDIOBJ was;
    int x, y, i, j;
    if (!to) {
        BITMAPINFO info = {{sizeof info.bmiHeader, PANEL_W, -40, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0}}};
        HBITMAP picture;
        to = CreateCompatibleDC(NULL);
        picture = CreateDIBSection(to, &info, DIB_RGB_COLORS, (void **)&drawn, NULL, 0);
        if (!picture) drawn = NULL;
        else SelectObject(to, picture);
        SetTextColor(to, RGB(255, 255, 255));
        SetBkMode(to, TRANSPARENT);
        SetTextAlign(to, TA_RIGHT);
    }
    if (!drawn) return;
    FillRect(to, &all, GetStockObject(BLACK_BRUSH));
    font = CreateFontA(-high, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
    was = SelectObject(to, font);
    {                                       /* too long for the picture: smaller letters */
        struct tagSIZE size;
        while (high > 8 && GetTextExtentPoint32A(to, text, (int)strlen(text), &size) && size.cx > PANEL_W - 8) {
            SelectObject(to, was);
            DeleteObject(font);
            font = CreateFontA(-(high = smaller(high - 1, (int)(high * (PANEL_W - 8.0f) / size.cx))), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
            was = SelectObject(to, font);
        }
    }
    TextOutA(to, PANEL_W - 12, 3, text, strlen(text));
    GdiFlush();
    DeleteObject(SelectObject(to, was));
    memset(wide, 0, sizeof wide);
    for (y = 2; y < 38; y++) for (x = 2; x < PANEL_W - 2; x++) {
        BYTE v = drawn[y * PANEL_W + x] >> 8;
        if (!v) continue;
        for (j = -2; j <= 2; j++) for (i = -2; i <= 2; i++) if (i * i + j * j < 7 && wide[(y + j) * PANEL_W + x + i] < v) wide[(y + j) * PANEL_W + x + i] = v;
    }
    for (y = 0; y < 40 && top + y < PANEL_H; y++) for (x = 0; x < PANEL_W; x++) {
        float p[4] = {0};
        if (!wide[y * PANEL_W + x]) continue;
        dab(p, 0, 0, 0, wide[y * PANEL_W + x] / 255.0f);
        dab(p, 1, 1, 1, (drawn[y * PANEL_W + x] >> 8 & 255) / 255.0f);
        out[(top + y) * PANEL_W + x] = pixel_of(p);
    }
}

/* Full is 0 to 1. Sharp corners, white at the top that is all purple from halfway down, so a quarter white in all, and black where health is gone. */
static void paint_bar(unsigned *out, float full)
{
    const int edge = 3, end = edge + (int)((BAR_W - 2 * edge) * full + 0.5f);
    int x, y;
    for (y = 0; y < BAR_H; y++) for (x = 0; x < BAR_W; x++) {
        float p[4] = {0, 0, 0, 1}, down = fminf((y - edge) / (float)(BAR_H - 2 * edge - 1) * 2, 1);
        if (x >= edge && x < end && y >= edge && y < BAR_H - edge) { p[0] = 1 - 0.55f * down; p[1] = 1 - down; p[2] = 1 - 0.15f * down; }
        out[y * BAR_W + x] = pixel_of(p);
    }
}

/* ---- the shop, and the big words at the start of a wave: only letters, so you still see the game. Windows draws them twice as
 * big as they get, which makes the edges smooth. */
#define SHOP_W           820
#define SHOP_H           520
#define SHOP_SIZE        0.513f         /* of the screen's height */
#define WHITE            0xffffff
#define SHOP_LINE        61
#define PURPLE           0xb478ff       /* the line you're on */
#define GRAY             0xa0a0a0       /* too expensive */
static HDC ink;
static unsigned *inked, shop_pixels[SHOP_W * SHOP_H];
static int row_colors[SHOP_H];         /* the letters are drawn white, and each row of the picture has its own color */
static int start_ink(void)
{
    BITMAPINFO info = {{sizeof info.bmiHeader, SHOP_W * 2, -SHOP_H * 2, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0}}};
    HBITMAP picture;
    if (ink) return inked != NULL;
    ink = CreateCompatibleDC(NULL);
    picture = CreateDIBSection(ink, &info, DIB_RGB_COLORS, (void **)&inked, NULL, 0);
    if (!picture) { inked = NULL; mega->log("the shop can't be drawn"); return 0; }
    SelectObject(ink, picture);
    SetBkMode(ink, TRANSPARENT);
    return 1;
}
static void clear_ink(void)
{
    GdiFlush();
    memset(inked, 0, SHOP_W * SHOP_H * 16);
}
static void words(const char *text, int x, int y, int high, int color, UINT where)
{
    WCHAR wide[128];
    HFONT font = CreateFontA(-high * 2, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
    HGDIOBJ was = SelectObject(ink, font);
    int k, n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, COUNT(wide));
    for (k = y; k < y + high + 6 && k < SHOP_H; k++) row_colors[k] = color;
    SetTextColor(ink, RGB(255, 255, 255));
    SetTextAlign(ink, where | TA_TOP);
    if (n > 1) TextOutW(ink, x * 2, y * 2, wide, n - 1);
    DeleteObject(SelectObject(ink, was));
}

/* Nothing behind the letters, only a black edge around them. */
static void finish_ink(int w, int h)
{
    static BYTE letter[SHOP_W * SHOP_H], edge[SHOP_W * SHOP_H];
    int x, y, i, j;
    GdiFlush();
    memset(edge, 0, sizeof edge);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        const unsigned *four = inked + y * 2 * SHOP_W * 2 + x * 2;
        BYTE v = ((four[0] & 255) + (four[1] & 255) + (four[SHOP_W * 2] & 255) + (four[SHOP_W * 2 + 1] & 255) + 2) / 4;
        letter[y * w + x] = v;
        if (!v || x < 2 || y < 2 || x >= w - 2 || y >= h - 2) continue;
        for (j = -2; j <= 2; j++) for (i = -2; i <= 2; i++) if (i * i + j * j < 7 && edge[(y + j) * w + x + i] < v) edge[(y + j) * w + x + i] = v;
    }
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        float p[4] = {0}, v = letter[y * w + x] / 255.0f;
        int c = row_colors[y];
        if (edge[y * w + x]) {
            dab(p, 0, 0, 0, edge[y * w + x] / 255.0f);
            dab(p, (c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f, v);
        }
        shop_pixels[y * w + x] = pixel_of(p);
    }
}

static void paint_shop(const char *told)
{
    char text[160];
    int i;
    clear_ink();
    words("SHOP", 10, 4, 40, WHITE, TA_LEFT);
    snprintf(text, sizeof text, "%d points", score.points);
    words(text, SHOP_W - 10, 4, 40, WHITE, TA_RIGHT);
    for (i = 0; i < COUNT(waves.offer); i++) {
        int what = waves.offer[i], y = 66 + i * SHOP_LINE, costs = what < 0 ? 0 : price(what), color = i == rogue.row ? PURPLE : costs && score.points >= costs ? WHITE : GRAY;
        if (!costs) { words("Sold", 10, y, 26, color, TA_LEFT); continue; }
        words(shop[what].name, 10, y, 26, color, TA_LEFT);
        words(about(what), 10, y + 32, 18, 0xd0d0d0, TA_LEFT);
        snprintf(text, sizeof text, "%s \xe2\x86\x92 %s", shop[what].step[rogue.level[what]], shop[what].step[rogue.level[what] + 1]);
        words(text, 420, y, 26, color, TA_LEFT);
        snprintf(text, sizeof text, "%d", costs);
        words(text, SHOP_W - 10, y, 26, color, TA_RIGHT);
    }
    {
        int y = 66 + SWAP_ROW * SHOP_LINE + 6, color = rogue.row == SWAP_ROW ? PURPLE : score.points >= swap_price() ? WHITE : GRAY;
        words("Swap for 4 others", 10, y, 26, color, TA_LEFT);
        snprintf(text, sizeof text, "%d", swap_price());
        words(text, SHOP_W - 10, y, 26, color, TA_RIGHT);
    }
    snprintf(text, sizeof text, waves.number >= LAST_WAVE ? "Go on to wave %d (endless)" : "Start wave %d", waves.number + 1);
    words(text, 10, 66 + SWAP_ROW * SHOP_LINE + 54, 30, rogue.row == NEXT_WAVE ? PURPLE : WHITE, TA_LEFT);
    words("Harder wave, double points", 10, 66 + SWAP_ROW * SHOP_LINE + 94, 30, rogue.row == RISK_ROW ? PURPLE : WHITE, TA_LEFT);
    words("50% more enemies, and hits hurt 40% more", 10, 66 + SWAP_ROW * SHOP_LINE + 128, 18, 0xd0d0d0, TA_LEFT);
    words(*told ? told : vr_seen ? "Stick: choose     Trigger: buy     Both sticks in: next wave" : "Up / Down: choose     Enter: buy     Keypad 0: next wave", 10, SHOP_H - 38, 20, WHITE, TA_LEFT);
    finish_ink(SHOP_W, SHOP_H);
}

static void deed_text(int what, double n, char *out, size_t size)
{
    if (what == DID_METERS) snprintf(out, size, "%.1f km", n / 1000);
    else snprintf(out, size, "%.0f", n);
}
static void paint_stats(void)
{
    char text[40];
    int i;
    clear_ink();
    words("STATISTICS", 10, 2, 32, WHITE, TA_LEFT);
    words("Now", 610, 14, 20, WHITE, TA_RIGHT);
    words("All time", SHOP_W - 10, 14, 20, WHITE, TA_RIGHT);
    for (i = 0; i < DIDS; i++) {
        int y = 46 + i * 24;
        words(deeds[i].shown, 10, y, 20, WHITE, TA_LEFT);
        deed_text(i, done[i], text, sizeof text);
        words(text, 610, y, 20, WHITE, TA_RIGHT);
        deed_text(i, done_ever(i), text, sizeof text);
        words(text, SHOP_W - 10, y, 20, WHITE, TA_RIGHT);
    }
    words(vr_seen ? "Stick left or right: back" : "Left or Right: back     Keypad 0: close", 10, SHOP_H - 24, 18, PURPLE, TA_LEFT);
    finish_ink(SHOP_W, SHOP_H);
}

#define BANNER_W         800
#define BANNER_H         130
static void paint_banner(void)
{
    clear_ink();
    words(banner.big, BANNER_W / 2, 4, 72, WHITE, TA_CENTER);
    words(banner.small, BANNER_W / 2, 92, 26, WHITE, TA_CENTER);
    finish_ink(BANNER_W, BANNER_H);
}

static int step(int index, int by, int count)
{
    index += by;
    return index < 0 ? 0 : index >= count ? count - 1 : index;
}

/* ---- the war menu, at the right side. */
enum { WAR_KIND, WAR_TEAM, WAR_MANY, WAR_SEND, WAR_RED, WAR_BLUE, WAR_SIZE, WAR_BURGERS, WAR_SHIPS, WAR_LAUNCHES, WAR_START, WAR_RANDOM, WAR_ROWS };
#define WAR_W            440
#define WAR_H            500
static const int send_counts[] = {1, 3, 5, 10};
static int war_row, send_kind, send_team, send_many;       /* the kind in war_kinds, and the Mothership after those */
static int kind_to_send(void) { return send_kind < COUNT(war_kinds) ? war_kinds[send_kind] : SHIP_KIND; }
static const char *war_name(int r)
{
    static const char *const names[] = {"Enemy", "Team", "How many", "Spawn", "Red team", "Blue team", "Enemies on each team", "Burgers on each team", "Mothership for", "Allies it launches", "Start this war", "Start an endless random war"};
    return r == WAR_START && war.on ? "Stop the war" : names[r];
}
static const char *war_value(int r)
{
    static char number[16];
    int n;
    switch (r) {
        case WAR_KIND: return enemies[kind_to_send()].name;
        case WAR_TEAM: return send_team ? "blue" : "red";
        case WAR_RED: case WAR_BLUE: return enemies[war_kinds[war_team[r - WAR_RED]]].name;
        case WAR_SHIPS: return ship_names[war_ships];
        case WAR_MANY: n = kind_to_send() == SHIP_KIND ? 1 : send_counts[send_many]; break;
        case WAR_SIZE: n = war_sizes[war_size]; break;
        case WAR_BURGERS: n = war_helpers[war_burgers]; break;
        case WAR_LAUNCHES: n = war_sizes[war_launches]; break;
        default: return "";
    }
    snprintf(number, sizeof number, "%d", n);
    return number;
}
static void paint_war(void)
{
    char text[48];
    int r, y = 46;
    clear_ink();
    words("WAR MENU", 10, 2, 32, WHITE, TA_LEFT);
    for (r = 0; r < WAR_ROWS; r++, y += 31) {
        const int color = r == war_row ? PURPLE : WHITE;
        if (r == WAR_RED || r == WAR_START) y += 12;
        words(war_name(r), 10, y, 21, color, TA_LEFT);
        if (*war_value(r)) { snprintf(text, sizeof text, "< %s >", war_value(r)); words(text, WAR_W - 10, y, 21, color, TA_RIGHT); }
    }
    words(vr_seen ? "Stick: choose and change" : "Arrow keys: choose and change", 10, y + 8, 16, 0xd0d0d0, TA_LEFT);
    words(vr_seen ? "Trigger: spawn or start     Both sticks in: close" : "Enter: spawn or start     Keypad 6: close", 10, y + 30, 16, 0xd0d0d0, TA_LEFT);
    finish_ink(WAR_W, WAR_H);
}
static void show_right(int on)
{
    static char last[320];
    char now[320] = "";
    int r, n;
    if (mega->version < 6) return;
    if (on && war_open) for (n = snprintf(now, sizeof now, "%d %d", war_row, vr_seen), r = 0; r < WAR_ROWS; r++) n += snprintf(now + n, sizeof now - n, "|%s%s", r == WAR_START ? war_name(r) : "", war_value(r));
    if (!strcmp(now, last)) return;
    strcpy(last, now);
    if (!*now || !start_ink()) { mega->show_picture(RIGHT_SIDE, NULL, 0, 0, 0); return; }
    paint_war();
    mega->show_picture(RIGHT_SIDE, shop_pixels, WAR_W, WAR_H, SHOP_SIZE * WAR_H / SHOP_H);
}
/* The arrow keys and Enter in there. */
static void war_keys(int down, int by, int enter)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    war_row = (war_row + down + WAR_ROWS) % WAR_ROWS;
    if (war_row == WAR_SEND || war_row == WAR_START || war_row == WAR_RANDOM) {
        if (!by && !enter) return;
        if (war_row == WAR_START && war.on) stop_war("he turned it off");
        else if (!player || player[IN_SPACE] || *(BYTE **)(player + NEAR_PLANET) != GLOBAL(BYTE *, EARTH) || !GLOBAL(BYTE *, EARTH) || doomed()) say("A war needs the Earth. Go to a city first");
        else if (war_row == WAR_SEND) send_fighters(player, send_team, kind_to_send(), send_counts[send_many]);
        else if (war_row == WAR_START) start_war(player);
        else random_war(player);
        return;
    }
    if (!by) return;
    if (war_row == WAR_KIND) send_kind = (send_kind + (by > 0 ? 1 : COUNT(war_kinds))) % (COUNT(war_kinds) + 1);
    else if (war_row == WAR_TEAM) send_team = !send_team;
    else if (war_row == WAR_MANY) send_many = step(send_many, by, COUNT(send_counts));
    else if (war.on && !war.open) say("Stop the war first");
    else if (war_row == WAR_RED || war_row == WAR_BLUE) war_team[war_row - WAR_RED] = (war_team[war_row - WAR_RED] + (by > 0 ? 1 : COUNT(war_kinds) - 1)) % COUNT(war_kinds);
    else if (war_row == WAR_SIZE) war_size = step(war_size, by, COUNT(war_sizes));
    else if (war_row == WAR_BURGERS) war_burgers = step(war_burgers, by, COUNT(war_helpers));
    else if (war_row == WAR_SHIPS) war_ships = (war_ships + (by > 0 ? 1 : COUNT(ship_teams) - 1)) % COUNT(ship_teams);
    else war_launches = step(war_launches, by, COUNT(war_sizes));
}

/* These only draw when something changed. */
static void show_middle(int on)
{
    static char last[900];
    static DWORD painted;
    char now[900] = "", text[40];
    int i, n;
    const char *told = message_until && (int)(message_until - GetTickCount()) > 0 ? message : "";
    if (mega->version < 5) return;
    if (on && waves.shop && menu_open) {
        n = snprintf(now, sizeof now, "shop %d %d %d %d %d %d ", waves.swaps, rogue.row, score.points, score.all, waves.number, vr_seen);
        for (i = 0; i < COUNT(waves.offer); i++) n += snprintf(now + n, sizeof now - n, "%d ", waves.offer[i]);
        snprintf(now + n, sizeof now - n, " %s", told);
    } else if (on && stats_open) {
        for (n = snprintf(now, sizeof now, "done %d", vr_seen), i = 0; i < DIDS; i++) { deed_text(i, done[i], text, sizeof text); n += snprintf(now + n, sizeof now - n, " %s", text); }
        if (*last == 'd' && GetTickCount() - painted < 500) return;         /* while things still fall down */
    } else if (on && banner.until && (int)(banner.until - GetTickCount()) > 0) snprintf(now, sizeof now, "banner %s %s", banner.big, banner.small);
    if (!strcmp(now, last)) return;
    strcpy(last, now);
    painted = GetTickCount();
    if (!*now || !start_ink()) { mega->show_picture(MIDDLE, NULL, 0, 0, 0); return; }
    if (*now == 'd') { paint_stats(); mega->show_picture(MIDDLE, shop_pixels, SHOP_W, SHOP_H, SHOP_SIZE); }
    else if (*now == 's') { paint_shop(told); mega->show_picture(MIDDLE, shop_pixels, SHOP_W, SHOP_H, SHOP_SIZE); }
    else { paint_banner(); mega->show_picture(MIDDLE, shop_pixels, BANNER_W, BANNER_H, SHOP_SIZE * BANNER_H / SHOP_H); }
}

/* "Red: 3 Shooters, 2 Burgers" */
static void team_text(int side, char *text, size_t size)
{
    int many[COUNT(enemies)], kinds, i, k, all = 0, n = snprintf(text, size, "%s: ", side ? "Blue" : "Red");
    kinds = count_kinds(side, many);
    if (war.to_launch[side]) { kinds += !many[war.small[side]]; many[war.small[side]] += war.to_launch[side]; }
    for (i = 0; i < COUNT(enemies); i++) all += many[i];
    if (!all) { snprintf(text + n, size - n, "nobody"); return; }
    if (kinds > 3) { snprintf(text + n, size - n, "%d fighters", all); return; }
    for (k = 0; k < kinds; k++) {           /* Burgers last */
        int most = -1;
        for (i = 0; i < COUNT(enemies); i++) if (many[i] && (most < 0 || most == 9 || (i != 9 && many[i] > many[most]))) most = i;
        n += snprintf(text + n, size - n, "%s%d %s%s", k ? ", " : "", many[most], enemies[most].name, many[most] == 1 ? "" : "s");
        many[most] = 0;
    }
}

static const char *ship_line(int side)
{
    static char text[2][32];
    int i = ship_of(side + 1);
    if (i < 0) return "";
    snprintf(text[side], sizeof text[side], "%s Mothership: %d%%", teams[side], hunters[i].hp > 0 ? (int)ceilf(hunters[i].hp * 100 / fighters[fighter_of(SHIP_KIND)].hp) : 100);
    return text[side];
}
static void show_hud(int on)
{
    static int bar = -1;
    static char last[440];
    static unsigned pixels[PANEL_W * PANEL_H];
    char now[440] = "", wave_text[100], left_text[100], points_text[40], news[80] = "", goal_line[64] = "", goal_left[48] = "";
    int want;
    if (mega->version < 5) return;
    want = on && (rogue.on || health.left < full_health()) ? (int)ceilf(fminf(health.left / full_health(), 1) * 50 - 0.01f) : -1;
    if (want != bar) {
        bar = want;
        if (bar >= 0) paint_bar(pixels, bar / 50.0f);
        mega->show_picture(TOP_LEFT, bar >= 0 ? pixels : NULL, BAR_W, BAR_H, BAR_H * HUD_SCALE);
    }
    on = on && (rogue.on || score.all || war.on || war.over > 0 || goal.on || daily_shows());
    if (on) {
        int top = 0;
        if (score.many && (int)(score.until - GetTickCount()) > 0)
            snprintf(news, sizeof news, "+%d  %d %s", score.many * worth(score.kind), score.many, score.many == 1 ? destroyed[score.kind].one : destroyed[score.kind].many);
        int i, bosses = 0, lives = 0, fights = !rogue.on && (war.on || war.over > 0);
        for (i = 0; i < COUNT(hunters); i++) if (hunters[i].ufo && hunters[i].boss && !hunters[i].leaves) { bosses++; lives += hunters[i].lives; }
        snprintf(wave_text, sizeof wave_text, waves.number > LAST_WAVE ? "WAVE %d" : "WAVE %d / %d", waves.number, LAST_WAVE);
        snprintf(left_text, sizeof left_text, waves.shop ? "done" : enemies_left() == 1 ? "1 enemy left" : "%d enemies left", enemies_left());
        if (bosses) snprintf(left_text, sizeof left_text, "%s: %d hit%s left", bosses > 1 ? "Bosses" : "Boss", lives, lives == 1 ? "" : "s");
        if (fights) {
            team_text(0, wave_text, sizeof wave_text);
            team_text(1, left_text, sizeof left_text);
        }
        snprintf(points_text, sizeof points_text, "%d points", score.points);
        if (goal.on && !fights && !rogue.on) {
            int s = (int)ceilf(goal.left);
            goal_text(goal_line, sizeof goal_line);
            snprintf(goal_left, sizeof goal_left, "%d / %d     %d:%02d", goal_got(), goal.many, s / 60, s % 60);
        } else if (daily_shows() && !fights) {
            daily_text(goal_line, sizeof goal_line);
            snprintf(goal_left, sizeof goal_left, "%d / %d     today", daily.got, daily.many);
        }
        snprintf(now, sizeof now, "%d|%d|%s|%s|%s|%s|%s|%s|%s|%s", rogue.on, fights, ship_line(0), ship_line(1), wave_text, left_text, points_text, news, goal_line, goal_left);
        if (!strcmp(now, last)) return;
        memset(pixels, 0, sizeof pixels);
        if (rogue.on) { write_line(pixels, wave_text, 0, 32); write_line(pixels, left_text, 38, 20); top = 66; }
        if (fights) {
            write_line(pixels, wave_text, 0, 28);
            write_line(pixels, left_text, 34, 28);
            for (top = 66, i = 0; i < 2; i++) if (*ship_line(i)) { write_line(pixels, ship_line(i), top, 20); top += 24; }
        }
        if (rogue.on || score.all) write_line(pixels, points_text, top, 28);
        write_line(pixels, news, top + 36, 20);
        if (*goal_line) { write_line(pixels, goal_line, top + 70, 26); write_line(pixels, goal_left, top + 102, 26); }
    }
    if (!strcmp(now, last)) return;
    strcpy(last, now);
    mega->show_picture(TOP_RIGHT, on ? pixels : NULL, PANEL_W, PANEL_H, PANEL_H * HUD_SCALE);
}

static void draw(int playing)
{
    char text[2048], a[128], b[16];
    int n = 0, i;
#define ADD(...) (n += snprintf(text + n, n < (int)sizeof text ? sizeof text - n : 0, __VA_ARGS__))
    text[0] = 0;
    if (!playing) {
        BYTE *scene = first_scene();
        List *title = scene ? objects(scene, TYPE_TITLE) : NULL;
        if (title && title->count) ADD("Villain Sandbox is ready. Choose Free Mode or Roguelike to play it.\n");
    } else if (typing) {
        ADD("GO TO A CITY, PLANET OR GALAXY\nType a name: %s_\n\n", typed);
        for (i = 0; i < found_count; i++)
            {
                part(found[i], 1, a, sizeof a);
                part(found[i], 2, b, sizeof b);
                ADD(*b ? "%s%s (%s)\n" : "%s%s\n", i == choice ? ">  " : "    ", a, b);
            }
        if (!found_count) ADD("Nothing found\n");
        ADD("\nUp / Down or Keypad 7 / 9: choose     Enter: go     Keypad 0: close\n");
        if (vr_seen) ADD("VR: stick up / down, trigger: go, B or Y: close\n");
    } else if (menu_open) {
        const char *mark;
        if (rogue.on && mega->version >= 5) {}       /* it's a picture */
        else if (stats_open) {
            if (mega->version < 5) for (i = 0; i < DIDS; i++) { deed_text(i, done[i], a, sizeof a); ADD("%s: %s\n", deeds[i].shown, a); }
        } else if (rogue.on) {
            ADD("ROGUELIKE SHOP\nYou have %d points\n\n", score.points);
            for (i = 0; i < COUNT(waves.offer); i++) {
                int what = waves.offer[i], costs = what < 0 ? 0 : price(what);
                mark = i == rogue.row ? ">  " : "    ";
                if (costs) ADD("%s%s:  %s   next: %s for %d%s\n", mark, shop[what].name, shop[what].step[rogue.level[what]], shop[what].step[rogue.level[what] + 1], costs, score.points >= costs ? "  (you can buy it)" : "");
                else ADD("%sSold\n", mark);
                if (costs && i == rogue.row) ADD("        %s\n", about(what));
            }
            ADD("%sSwap for 4 others: %d\n%sStart wave %d\n%sHarder wave, double points\n", rogue.row == SWAP_ROW ? ">  " : "    ", swap_price(), rogue.row == NEXT_WAVE ? ">  " : "    ", waves.number + 1, rogue.row == RISK_ROW ? ">  " : "    ");
            ADD("\nUp / Down: select     Enter: buy     Keypad 0: next wave\n");
            if (vr_seen) ADD("VR: sticks to select, trigger to buy, both sticks in: next wave\n");
        } else if (war_open) {
            if (mega->version < 6) for (ADD("WAR MENU\n"), i = 0; i < WAR_ROWS; i++) ADD(*war_value(i) ? "%s%s:  < %s >\n" : "%s%s\n", i == war_row ? ">  " : "    ", war_name(i), war_value(i));
        } else
        if (!stats_open) ADD("VILLAIN SANDBOX\nKeypad 0: open or close this menu\nKeypad 6: war menu\nKeypad . : go to a city, planet, moon or galaxy\n\n");
        if (!rogue.on && !stats_open && !war_open) {
#define ARROW(n) ((n) == row ? ">  " : "    ")
        ADD("%sMegaton charge speed:  < x%g >%s\n", ARROW(ROW_SPEED), speeds[speed], speeds[speed] == 1 ? "  (normal)" : "");
        for (i = 0; i < COUNT(powers); i++)
            ADD("%s%s cooldown:  < %g s >%s\n", ARROW(ROW_RELOADS + i), powers[i], reloads[reload[i]], reloads[reload[i]] == 45 ? "  (normal)" : "");
        ADD("%sMultishot:  < %d >%s\n", ARROW(ROW_SHOTS), shot_counts[shots], shots ? "" : "  (normal)");
        ADD("%sMultishot spread:  < %g degree%s >\n", ARROW(ROW_SPREAD), spreads[spread], spreads[spread] == 1 ? "" : "s");
        ADD("%sHeat vision cuts planets in half:  < %s >%s\n", ARROW(ROW_CUT), cut_planets ? "on" : "off", cut_planets ? "" : "  (normal)");
        ADD("%sHeat vision cuts enemies in half:  < %s >%s\n", ARROW(ROW_SLICE), cut_enemies ? "on" : "off", cut_enemies ? "" : "  (normal)");
        ADD("%sEnemy:  < %s >  (%d/%d)\n", ARROW(ROW_ENEMY), enemies[enemy].name, enemy + 1, COUNT(enemies));
        ADD("%sTweaked Mothership:  < %s >\n\n", ARROW(ROW_TWEAKED), tweaked ? "on" : "off");
        ADD("%sWar menu:  < open >\n", ARROW(ROW_WAR));
        ADD("%sInvisible to enemies:  < %s >\n\n", ARROW(ROW_UNSEEN), unseen ? "on" : "off");
        ADD("%sLanding shockwave:  < %s >\n", ARROW(ROW_LANDING), landing ? "on" : "off");
        ADD("%sVillain goals:  < %s >\n", ARROW(ROW_GOALS), goals ? "on" : "off");
        ADD("%sDaily goal:  < %s >", ARROW(ROW_DAILY), dailies ? "on" : "off");
        if (dailies && daily.over) ADD("  (done, a new one tomorrow)");
        else if (dailies && daily.many) ADD("  (%d of %d)", daily.got, daily.many);
        ADD("\n");
        ADD("%sStatistics:  < show >\n\n", ARROW(ROW_STATS));
#undef ARROW
        ADD("Up / Down: select     Left / Right: change\n");
        ADD("Keypad 8: spawn 1     Keypad 5: spawn %d     K: remove all\nKeypad 7 / 9: change enemy without the menu\nKeypad 1: hide the hands and all text     Keypad 3: slow motion\nEnemies here now: %d\n", WAVE, enemy_count);
        if (vr_seen) ADD("VR: sticks to select and change, B or Y: go somewhere, A or X: spawn 1, both sticks in: close\n");
        }
        if (score.all && !rogue.on && !stats_open && !war_open) {
            ADD("\nDestroyed:");
            for (i = 0; i < HIT_KINDS; i++) if (score.count[i]) ADD("  %d %s", score.count[i], score.count[i] == 1 ? destroyed[i].one : destroyed[i].many);
            ADD("\n%d points in all\n", score.all);
        }
    } else if (photo) {
        if ((int)(photo_told - GetTickCount()) <= 0) { mega->show_text(""); return; }
    } else if (!help_seen) {
        ADD("VILLAIN SANDBOX\n\n"
            "Keypad 0:  menu, for charge speed, cooldowns and multishot\n"
            "Keypad 6:  war menu, to let two teams of enemies fight\n"
            "Keypad . :  go to a city, planet or galaxy\n"
            "Keypad 8:  spawn an enemy  (Keypad 7 / 9 picks which)\n"
            "Keypad 1 and 3:  hide the hands and text, and slow motion, for videos\n\n"
            "Break a planet: fly close to it and hold the left mouse button until it says\n\"Planet breaker ready\". Then aim at the planet and let go.\n"
            "Throw things: hold the right mouse button on a car or a loose piece of a building,\nthen left click. The middle button drops it.\n\n"
            "In VR: press both thumbsticks in to open the menu. To charge, hold a trigger with\nboth hands close together. To fire, push them forward.\nThe right stick up and down looks up and down.\n\n"
            "This goes away by itself. Keypad 0 shows the menu.\n");
    }
    if (mega->version < 5 && playing && rogue.on && !typing && !photo) ADD("%sWave %d   Enemies left: %d   Points: %d   Health: %.0f\n", n ? "\n" : "", waves.number, enemies_left(), score.points, health.left);     /* an older loader */
    if (playing && !(waves.shop && menu_open && mega->version >= 5) && message_until && (int)(message_until - GetTickCount()) > 0) ADD("%s%s\n", n ? "\n" : "", message);
    if (n >= (int)sizeof text) n = sizeof text - 1;
    if (n && text[n - 1] == '\n') text[n - 1] = 0;
    mega->show_text(text);
#undef ADD
}

static void stop_typing(void)
{
    if (typing) mega->log("city picker closed, typed \"%s\"", typed);
    typing = 0;
    closing = 1;
}

/* The list starts with the biggest city. Gives a line of it, or NULL. */
static const char *random_city(void)
{
    static unsigned last;
    const char *lines = city_lines(), *at;
    unsigned count = 0, n;
    for (at = lines; count < BIG_CITIES && (at = strchr(at, '\n')) != NULL; at++) count++;
    if (!count) return NULL;
    n = (rand() * 32768u + rand() + GetTickCount() * 2654435761u) % count;
    if (n + 1 == last) n = (n + 1) % count;             /* not the same one again */
    last = n + 1;
    for (at = lines; n; n--) at = strchr(at, '\n') + 1;
    return at;
}

static void type_keys(void)
{
    int key, changed = 0, length = strlen(typed);
    for (key = 0; key < (int)sizeof letters - 1; key++)
        if (letters[key] && mega->key_pressed(key) && length < MAX_TYPED) {
            typed[length++] = letters[key];
            typed[length] = 0;
            changed = 1;
        }
    if (repeats(BACKSPACE) && length) { typed[--length] = 0; changed = 1; }
    if (changed) search();
    if (found_count) {
        int up = repeats(UP), pad_up = repeats(PAD7), down = repeats(DOWN), pad_down = repeats(PAD9);
        if (up || pad_up) choice = (choice + found_count - 1) % found_count;
        if (down || pad_down) choice = (choice + 1) % found_count;
        if (pressed(ENTER) || mega->key_pressed(PAD_ENTER)) {
            char name[128], country[16];
            const char *line = found[choice];
            if (!strncmp(line, ANY_CITY "|", sizeof ANY_CITY) && !(line = random_city())) {
                say("The game has no cities right now");
                stop_typing();
                return;
            }
            part(line, 0, want_city, sizeof want_city);
            part(line, 1, name, sizeof name);
            part(line, 2, country, sizeof country);
            if (!strcmp(want_city, GALAXY)) say("Off to a random galaxy");
            else if (!strcmp(want_city, ANY_PLANET)) say("Off to a random planet");
            else if (!strcmp(want_city, ANY_RINGED)) say("Looking for a planet with rings");
            else say(*country ? "Welcome to %s (%s)" : "Welcome to %s", name, country);
            stop_typing();
        }
    }
}

static void next_wave(void)
{
    menu_open = 0;
    message_until = 0;
    start_wave(waves.number + 1);
}

/* The arrow keys in the menu. Returns which way to change the enemy, if that's
 * the row they were used on. */
static int menu_arrows(void)
{
    int down = repeats(DOWN), up = repeats(UP), right = repeats(RIGHT), left = repeats(LEFT), by = right - left;
    if (rogue.on) {
        rogue.row = (rogue.row + down - up + RISK_ROW + 1) % (RISK_ROW + 1);
        if (pressed(ENTER) || mega->key_pressed(PAD_ENTER)) {
            if (rogue.row == NEXT_WAVE || rogue.row == RISK_ROW) { rogue.risk = rogue.row == RISK_ROW; next_wave(); }
            else if (rogue.row == SWAP_ROW) swap_shop();
            else buy_offer(rogue.row);
        }
        return 0;
    }
    if (stats_open) { if (by) stats_open = 0; return 0; }
    if (war_open) { war_keys(down - up, by, pressed(ENTER) || mega->key_pressed(PAD_ENTER)); return 0; }
    row = (row + down - up + ROWS) % ROWS;
    if (!by || row == ROW_ENEMY) return by;
    if (row == ROW_SPEED) {
        speed = step(speed, by, COUNT(speeds));
        mega->log("megaton charge speed x%g", speeds[speed]);
    } else if (row == ROW_SHOTS) {
        shots = step(shots, by, COUNT(shot_counts));
        mega->log("multishot %d", shot_counts[shots]);
    } else if (row == ROW_SPREAD) {
        spread = step(spread, by, COUNT(spreads));
        mega->log("multishot spread %g degrees", spreads[spread]);
    } else if (row == ROW_CUT) {
        cut_planets = step(cut_planets, by, COUNT(off_on));
        mega->log("heat vision cuts planets: %s", cut_planets ? "on" : "off");
    } else if (row == ROW_SLICE) {
        cut_enemies = step(cut_enemies, by, COUNT(off_on));
        mega->log("heat vision cuts enemies: %s", cut_enemies ? "on" : "off");
    } else if (row == ROW_TWEAKED) {
        tweaked = step(tweaked, by, COUNT(off_on));
        mega->log("tweaked Mothership: %s", tweaked ? "on" : "off");
    } else if (row == ROW_WAR) {
        war_open = 1;
    } else if (row == ROW_UNSEEN) {
        unseen = step(unseen, by, COUNT(off_on));
        mega->log("invisible: %s", unseen ? "on" : "off");
    } else if (row == ROW_LANDING) {
        landing = step(landing, by, COUNT(off_on));
        mega->log("landing shockwave: %s", landing ? "on" : "off");
    } else if (row == ROW_GOALS) {
        goals = step(goals, by, COUNT(off_on));
        mega->log("villain goals: %s", goals ? "on" : "off");
    } else if (row == ROW_DAILY) {
        dailies = step(dailies, by, COUNT(off_on));
        mega->log("daily goal: %s", dailies ? "on" : "off");
    } else if (row == ROW_STATS) {
        stats_open = 1;
    } else {
        int i = row - ROW_RELOADS;
        reload[i] = step(reload[i], by, COUNT(reloads));
        mega->log("%s cooldown %g s", powers[i], reloads[reload[i]]);
    }
    return 0;
}

static void frame(void)
{
    static int arrows_taken, vr_taken, enter_taken;
    int playing, i;
    GLOBAL(BYTE, FREE_UNLOCKED) = 1;
#ifdef TEST_LINK
    test_frame();
#endif
    playing = last_update && GetTickCount() - last_update < 300 && in_free_mode();
    if (!in_free_mode()) {                  /* not for a pause, that only delays things */
        push.planet[0] = 0;
        leave_free_mode();
    }
    if (playing != was_playing) {
        was_playing = playing;
        if (!playing) mega->flash(0);       /* a supernova carries on after a pause */
        mega->log(playing ? "playing Free Mode" : "not playing (menu, loading or another mode)");
        for (i = 0; i < COUNT(own_keys); i++) mega->hide_key(own_keys[i], playing);
        if (!playing) { stop_typing(); want_spawn = want_clear = 0; next_kind = -1; want_city[0] = go_on.city[0] = 0; }
    }
    read_vr(playing);
    if (closing && !typing) {               /* the keys come back once all are up */
        for (i = 0; i < 256 && !mega->key_held(i); i++) {}
        if (i == 256 || !playing) { closing = 0; mega->block_game_keys(0); }
    }
    if (playing && !closing) {
        if (pressed(PAD0)) {
            if (typing) stop_typing();
            else if (rogue.on && !waves.shop) say("The shop opens when this wave is over");
            else if (rogue.on && menu_open) next_wave();
            else { menu_open = !menu_open; mega->log(menu_open ? "menu opened" : "menu closed"); }
        } else if (!typing && pressed(PAD6)) {
            if (rogue.on) say("Not in Roguelike");
            else { menu_open = war_open = !war_open; stats_open = 0; mega->log(war_open ? "war menu opened" : "war menu closed"); }
        } else if (typing) {
            type_keys();
        } else if (rogue.on && pressed(PAD_DOT)) {
            say("Not in Roguelike. A run stays in one city");
        } else if (pressed(PAD_DOT)) {
            typing = 1;
            mega->log("city picker opened");
            menu_open = 0;
            typed[0] = 0;
            search();
            mega->block_game_keys(1);
        } else {
            int turn = rogue.on ? 0 : repeats(PAD9) - repeats(PAD7);
            if (menu_open) turn += menu_arrows();
            if (turn) {
                enemy = (enemy + (turn > 0 ? 1 : COUNT(enemies) - 1)) % COUNT(enemies);
                mega->log("enemy chosen: %s", enemies[enemy].name);
                if (!menu_open) say("Enemy: %s (%d/%d). Keypad 8 spawns it", enemies[enemy].name, enemy + 1, COUNT(enemies));
            }
            if (rogue.on) {                   /* no help from the sandbox */
                if (pressed(PAD8) || mega->key_pressed(PAD5) || mega->key_pressed(KEY_K)) say("Not in Roguelike. They come by themselves");
            } else {
            if (pressed(PAD8)) { want_spawn = 1; say("Spawned %s", enemies[enemy].name); }
            if (mega->key_pressed(PAD5)) { want_spawn = WAVE; say("Spawned %d x %s", WAVE, enemies[enemy].name); }
            if (mega->key_pressed(KEY_K)) { want_clear = 1; if (war.endless) stop_war("he cleared the enemies"); }
            }
            photo_keys();
        }
    }
    if (rogue.on) menu_open = playing && waves.shop && !typing && !closing;
    if (enter_taken != (playing && (rogue.on || war_open) && menu_open)) {
        enter_taken = !enter_taken;
        mega->hide_key(ENTER, enter_taken);
        mega->hide_key(PAD_ENTER, enter_taken);
    }
    if (arrows_taken != (playing && menu_open)) {
        arrows_taken = !arrows_taken;
        for (i = 0; i < COUNT(menu_keys); i++) mega->hide_key(menu_keys[i], arrows_taken);
    }
    if (playing && !help_seen) {            /* until a key of the mod is used, or it was up long enough */
        if (!help_since) help_since = GetTickCount() | 1;
        if (menu_open || typing || (int)(GetTickCount() - help_since) > HELP_TIME) help_seen = 1;
    } else help_since = 0;
    if (mega->version >= 4 && vr_taken != (playing && (menu_open || typing))) {
        vr_taken = !vr_taken;
        mega->block_vr(vr_taken);
    }
    save_settings(!playing);
    save_stats(!playing);
    if (!menu_open) stats_open = war_open = 0;
    show_hud(playing && !photo);
    show_middle(playing && !photo);
    show_right(playing && !photo);
    draw(playing);
}

/* ------------------------------------------------------------------ start */
/* ------------------------------------------------------------ multishot
 * The game makes one shot object per simple blast and sets it up with a position and
 * a direction. The mod steps in at that one call and makes more the same way, evenly
 * spaced in a level row. With an odd number the game's own shot is the middle one;
 * with an even number there is none in the middle, so that one is turned as well.
 * The megaton works the same way, unless it's charged enough to break a planet: then
 * there is only one. */
#define CAMERA        0xa9ce48          /* its matrix: +0x1d0 right, +0x1e0 up, +0x1f0 forward, +0x200 where it is */
#define TYPE_SHOT     0xa737a4
#define NEW_OBJECT    0x44c670          /* cdecl(type) */
#define ADD_OBJECT    0x4740b0          /* thiscall(scene, object) */
#define SET_UP_SHOT   0x6de5f0          /* thiscall(shot, at, way, owner, kind, size) */
#define MEGATON_FIRES 0x4d8a07          /* the same for the megaton */
#define BLAST_FIRES   0x5c0a83          /* in the player's code: the call that sets up the simple blast */
typedef void (__thiscall *SetUpFn)(BYTE *shot, const float *at, const float *way, void *owner, int kind, float size);
static int told;
static struct { int count; float way[9][3]; } volley;       /* where the last megatons went, for drawing them */
const float *megaton_held;              /* the game's own count of how long the megaton was held */

static void set_up_shot(BYTE *shot, const float *at, const float *way, void *owner, int kind, float size)
{
    ((SetUpFn)AT(SET_UP_SHOT))(shot, at, way, owner, kind, size);
}
static BYTE *new_shot(void)
{
    BYTE *shot = ((BYTE *(*)(int))AT(NEW_OBJECT))(GLOBAL(int, TYPE_SHOT));
    if (shot) ((void (__thiscall *)(void *, void *))AT(ADD_OBJECT))(GLOBAL(void *, CURRENT_SCENE), shot);
    return shot;
}
/* tests replace these */
static void (*do_set_up_shot)(BYTE *, const float *, const float *, void *, int, float) = set_up_shot;
static BYTE *(*do_new_shot)(void) = new_shot;

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross(float *out, const float *a, const float *b)
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
static int make_unit(float *v)
{
    float size = sqrtf(dot(v, v));
    int i;
    if (!(size > 1e-4f && size < 1e6f)) return 0;
    for (i = 0; i < 3; i++) v[i] /= size;
    return 1;
}

/* What is sideways on the screen for a shot that goes this way (a unit direction). */
static int sideways(const float *way, float *side)
{
    static const float up[3] = {0, 1, 0}, ahead[3] = {0, 0, 1};
    const BYTE *camera = GLOBAL(const BYTE *, CAMERA);
    float along;
    int i;
    if (camera) {
        memcpy(side, camera + 0x1d0, 12);
        if (make_unit(side) && fabsf(along = dot(side, way)) < 0.5f) {
            for (i = 0; i < 3; i++) side[i] -= along * way[i];
            return make_unit(side);
        }
    }
    cross(side, fabsf(way[1]) < 0.95f ? up : ahead, way);
    return make_unit(side);
}

static void turn(float *out, const float *way, const float *side, float degrees)
{
    int i;
    for (i = 0; i < 3; i++) out[i] = way[i] * cosf(degrees * 0.01745329f) + side[i] * sinf(degrees * 0.01745329f);
}

static void set_up_all(BYTE *shot, const float *at, const float *way, void *owner, int kind, float size)
{
    float from[3], middle[3], side[3], turned[3], gap = spreads[spread];
    int count = shot_counts[shots], own, i;
    memcpy(from, at, sizeof from);
    memcpy(middle, way, sizeof middle);
    if (kind == 1 && (charge > PLANET_HOLD || (megaton_held && *megaton_held > PLANET_HOLD))) count = 1;
    own = (count - 1) / 2;
    if (kind == 0 || kind == 1) did(kind ? DID_MEGATONS : DID_BLASTS, count);
    if (kind == 1) volley.count = 0;
    if (count == 1 || (kind != 0 && kind != 1) || GLOBAL(BYTE, FREE_MODE) != 1 || !make_unit(middle) || !sideways(middle, side)) {
        do_set_up_shot(shot, at, way, owner, kind, size);
        return;
    }
    if (count & 1) {
        do_set_up_shot(shot, at, way, owner, kind, size);
        memcpy(middle, shot + SHOT_WAY, sizeof middle);     /* after the game's own aim help */
        if (!make_unit(middle) || !sideways(middle, side)) return;
    } else {
        turn(turned, middle, side, -gap / 2);
        do_set_up_shot(shot, from, turned, owner, kind, size);
    }
    if (kind == 1) memcpy(volley.way[volley.count++], shot + SHOT_WAY, sizeof turned);
    for (i = 0; i < count; i++) {
        BYTE *extra;
        if (i == own) continue;
        extra = do_new_shot();
        if (!extra) return;
        turn(turned, middle, side, (i - (count - 1) / 2.0f) * gap);
        do_set_up_shot(extra, from, turned, owner, kind, size);
        if (kind == 1) {
            memcpy(volley.way[volley.count++], extra + SHOT_WAY, sizeof turned);
            extra[SHOT_BREAKER] = 0;
            extra_megatons[next_extra++ % COUNT(extra_megatons)] = *(int *)(extra + SHOT_NUMBER) + 1;
            if (outside_galaxies(owner) || in_open_space(owner)) extra[0x1c] |= 8;
        }
    }
    if (told < 20) { told++; mega->log("multishot: %d %s, %g degrees apart", count, kind ? "megatons" : "shots", gap); }
}

static void __attribute__((fastcall, force_align_arg_pointer)) my_set_up(BYTE *shot, void *unused, const float *at, const float *way, void *owner, int kind, float size)
{
    float one[1][3];
    int ready = charge > PLANET_HOLD || (kind == 1 && megaton_held && *megaton_held > PLANET_HOLD);
    (void)unused;
    memcpy(one[0], way, sizeof one[0]);
    set_up_all(shot, at, way, owner, kind, size);
    if (kind != 1 || (!outside_galaxies(owner) && !in_open_space(owner))) return;
    shot[0x1c] |= 8;
    charge = 0;
    *(float *)((BYTE *)owner + HANDS_FULL) = -1000;     /* one push, one shot */
    if (in_open_space(owner)) { throw_at_planet(owner, ready); return; }
    throw_at_galaxy(owner, volley.count ? volley.way : one, volley.count ? volley.count : 1, ready);
}

/* The megaton's code has that count at edi. */
__attribute__((naked)) void my_megaton_set_up(void)
{
    __asm__("movl %%edi, _megaton_held\n\t"
            "jmp %P0" : : "i"(my_set_up));
}

static int change_call(DWORD where, DWORD from, void *to)
{
    BYTE *call = AT(where);
    DWORD old;
    if (call[0] != 0xe8 || call + 5 + *(int *)(call + 1) != AT(from)) return 0;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *(int *)(call + 1) = (int)((BYTE *)to - (call + 5));
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return 1;
}

static int connect_blast(void)
{
    if (!change_call(KICKS, SET_SPEED, my_kick)) mega->log("a megaton between the galaxies throws you far back");
    return change_call(BLAST_FIRES, SET_UP_SHOT, my_set_up) && change_call(MEGATON_FIRES, SET_UP_SHOT, my_megaton_set_up);
}

/* ------------------------------------------------------------ more heat rays
 * Heat vision isn't a shot. One stretch of the player's code (BEAM_IN to BEAM_OUT) looks
 * along the ray every frame, hurts what it hits and remembers the line it burns, so it
 * can cut a building. For each extra ray the mod runs that stretch again, with the
 * direction turned and with that ray's own memory in place. The game's own ray goes
 * last, on an untouched stack frame, so the code after it sees what it always did. */
#define BEAM_IN     0x5c3512            /* movss xmm0, [ebx+0x8ec] */
#define BEAM_OUT    0x5c44a8            /* cmp byte [ebx+0x6b4], 0 */
#define BEAM_DRAW   0x4f1920            /* thiscall(this, from, to, width, look, color, int, float) */
#define TRAIL_IN    0x54156f            /* mov eax, [esi+0x9ac]: here the game draws the glowing line that's being burnt */
#define DRAW_TRAIL  0x535360            /* cdecl(object, points, their ways out, look, color, 10, 1) */
#define ADD_GLOW    0x640140            /* cdecl(place, color, size, 0, 1) */
#define TRAIL_LOOK  0xa80b00
#define TRAIL_COLOR 0xa8b468
#define BEAM_FROM   0x194
#define TRAIL       0x910               /* the ray's memory: lists of points and what they are on */
#define TRAIL_SIZE  0x84
#define TRAIL_ON    0x9ac               /* the object being burnt, and which part */
#define BEAM_TIMES  0x83c               /* two times and an object, set when a ray hits something */
typedef struct { BYTE trail[TRAIL_SIZE]; int on[2], type; } Beam;      /* type: of the object it's on */
typedef void (__thiscall *DrawBeamFn)(void *list, const float *from, const float *to, float width, void *look, void *color, int a, float b);
static Beam beams[8];
static struct {
    BYTE *player;                       /* whose rays they are */
    unsigned color;
    int count, spread, running, main;   /* running: which ray is going now, or -1 */
    float way[3], times[3];
    DWORD size;
    BYTE frame[0x4000];
} beam = {.running = -1};
static DrawBeamFn do_draw_beam;
void *beam_go, *beam_end;

/* The way of ray i, and whether there is more than one. */
static int beam_way(BYTE *player, const float *straight, int i, float *out)
{
    float middle[3], side[3];
    int count = shot_counts[shots];
    (void)player;
    memcpy(middle, straight, sizeof middle);
    if (count < 2 || GLOBAL(BYTE, FREE_MODE) != 1 || !make_unit(middle) || !sideways(middle, side)) return 0;
    turn(out, middle, side, (i - (count - 1) / 2.0f) * spreads[spread]);
    return 1;
}

static void forget_beam(Beam *b)        /* what the game does when a ray stops */
{
    *(int *)(b->trail + 0x914 - TRAIL) = 0;
    *(int *)(b->trail + 0x968 - TRAIL) = 0;
    *(int *)(b->trail + 0x974 - TRAIL) = 0;
    memset(b->trail + 0x988 - TRAIL, 0, 12);
    b->on[0] = 0;
    b->on[1] = -1;
}

static void swap_beam(BYTE *player, Beam *b)
{
    Beam now;
    memcpy(now.trail, player + TRAIL, TRAIL_SIZE);
    memcpy(now.on, player + TRAIL_ON, sizeof now.on);
    memcpy(player + TRAIL, b->trail, TRAIL_SIZE);
    memcpy(player + TRAIL_ON, b->on, sizeof b->on);
    *b = now;
}

static Beam *beam_of(int i) { return &beams[i < beam.main ? i : i - 1]; }

static void start_beam(BYTE *player, int i)
{
    beam.running = i;
    beam_way(player, beam.way, i, (float *)(player + BEAM_WAY));
    if (i != beam.main) swap_beam(player, beam_of(i));
}

static int beam_after(int i)            /* the game's own ray is the last */
{
    if (i == beam.main) return -1;
    i++;
    if (i == beam.main) i++;
    return i < beam.count ? i : beam.main;
}

__attribute__((cdecl, force_align_arg_pointer)) void beams_in(BYTE *player, BYTE *frame, BYTE *top)
{
    float way[3];
    int i, count = shot_counts[shots], many = *(float *)(player + BEAM_ON) > 0 && top > frame &&
        top - frame <= (int)sizeof beam.frame && beam_way(player, (float *)(player + BEAM_WAY), 0, way);
    beam.running = -1;
    if (!many || player != beam.player || count != beam.count || spread != beam.spread) {
        for (i = 0; i < COUNT(beams); i++) forget_beam(&beams[i]);
        if (many) mega->log("multishot: %d heat rays, %g degrees apart", count, spreads[spread]);
    }
    beam.player = many ? player : NULL;
    if (!many) return;
    beam.count = count;
    beam.spread = spread;
    beam.main = (count - 1) / 2;
    beam.size = top - frame;
    memcpy(beam.frame, frame, beam.size);
    memcpy(beam.way, player + BEAM_WAY, sizeof beam.way);
    memcpy(beam.times, player + BEAM_TIMES, sizeof beam.times);
    start_beam(player, beam.main ? 0 : 1);
}

/* Returns 1 to go round again. */
__attribute__((cdecl, force_align_arg_pointer)) int beams_out(BYTE *player, BYTE *frame)
{
    int i = beam.running;
    if (i < 0) return 0;
    memcpy(player + BEAM_WAY, beam.way, sizeof beam.way);
    beam.running = -1;
    if (i == beam.main) return 0;
    swap_beam(player, beam_of(i));
    beam_of(i)->type = beam_of(i)->on[0] ? *(int *)(beam_of(i)->on[0] + 0x14) : -1;
    memcpy(player + BEAM_TIMES, beam.times, sizeof beam.times);
    memcpy(frame, beam.frame, beam.size);
    start_beam(player, beam_after(i));
    return 1;
}

__attribute__((naked)) void my_beam_in(void)
{
    __asm__("pushal\n\t"
            "leal 32(%esp), %eax\n\t"
            "pushl %ebp\n\t"
            "pushl %eax\n\t"
            "pushl %ebx\n\t"
            "call _beams_in\n\t"
            "addl $12, %esp\n\t"
            "popal\n\t"
            "movss 0x8ec(%ebx), %xmm0\n\t"
            "jmp *_beam_go");
}

__attribute__((naked)) void my_beam_out(void)
{
    __asm__("pushal\n\t"
            "leal 32(%esp), %eax\n\t"
            "pushl %eax\n\t"
            "pushl %ebx\n\t"
            "call _beams_out\n\t"
            "addl $8, %esp\n\t"
            "testl %eax, %eax\n\t"
            "popal\n\t"
            "jnz 1f\n\t"
            "cmpb $0, 0x6b4(%ebx)\n\t"
            "jmp *_beam_end\n"
            "1:\tmovss 0x8ec(%ebx), %xmm0\n\t"
            "jmp *_beam_go");
}

/* Where a ray that hits nothing is drawn to: the same 500 as in the game. */
static void beam_far(BYTE *player, const float *way, float *end)
{
    int i;
    for (i = 0; i < 3; i++) end[i] = ((float *)(player + BEAM_FROM))[i] + way[i] * 500;
}

static void __attribute__((fastcall, force_align_arg_pointer)) my_draw_beam(void *list, void *unused, const float *from, const float *to, float width, void *look, void *color, int a, float b)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    float way[3], end[3];
    int i;
    (void)unused;
    if (!player || player != beam.player || to != (float *)(player + BEAM_END)) { do_draw_beam(list, from, to, width, look, color, a, b); return; }
    if (width > 0.05f) beam.color = a;
    for (i = 0; i < beam.count; i++) {
        const float *there = end;
        const BYTE *trail = i == beam.main ? player + TRAIL : beam_of(i)->trail;
        int on = i == beam.main ? *(int *)(player + TRAIL_ON) : beam_of(i)->on[0];
        if (!beam_way(player, (float *)(player + BEAM_WAY), i, way)) { do_draw_beam(list, from, to, width, look, color, a, b); return; }
        if (on && *(int *)(trail + 0x968 - TRAIL)) there = (float *)(trail + 0x97c - TRAIL);
        else if (i == beam.main && (beam.count & 1)) there = to;
        else beam_far(player, way, end);
        do_draw_beam(list, from, there, width, look, color, a, b);
    }
}

/* The same way the game draws the player's heat ray. */
#define RAY_LISTS   0xa8b844
#define RAY_LOOK    0x810               /* in the player */
static void draw_ray(BYTE *player, const float *from, const float *to, float width, float *color)
{
    BYTE *lists = GLOBAL(BYTE *, RAY_LISTS);
    if (do_draw_beam && lists && *(void **)(player + RAY_LOOK)) do_draw_beam(lists + 0x52c, from, to, width, player + RAY_LOOK, color, -1, -1);
}

/* The line is 10 wide. That's metres in a city, but in space 1 is 1000 km, and then it covers the whole screen. */
#define TRAIL_WIDE  0.012f              /* of a planet's radius */
static float trail_width(BYTE *object, float width)
{
    BYTE *player = GLOBAL(BYTE *, PLAYER);
    float size;
    if (!object || !player || !player[IN_SPACE] || !in_free_mode()) return width;
    size = *(int *)(object + 0x14) == GLOBAL(int, TYPE_PLANET) ? *(float *)(object + SIZE) : 0;
    return size > 0 ? width / 10 * size * TRAIL_WIDE : 0;
}
static void __cdecl my_draw_trail(BYTE *object, BYTE *points, BYTE *ways, void *look, void *color, float width, float most)
{
    width = trail_width(object, width);
    if (width > 0) ((void (__cdecl *)(BYTE *, BYTE *, BYTE *, void *, void *, float, float))AT(DRAW_TRAIL))(object, points, ways, look, color, width, most);
}
static void game_draw_trail(int object, BYTE *points, BYTE *ways)
{
    ((void (__cdecl *)(int, BYTE *, BYTE *, void *, void *, float, float))AT(DRAW_TRAIL))(object, points, ways, AT(TRAIL_LOOK), AT(TRAIL_COLOR), trail_width((BYTE *)object, 10), 1);
}
static void game_ray_glow(const float *at, const float *color, float size)
{
    ((void (__cdecl *)(const float *, const float *, float, int, int))AT(ADD_GLOW))(at, color, size, 0, 1);
}
static void (*do_draw_trail)(int, BYTE *, BYTE *) = game_draw_trail;
static void (*do_ray_glow)(const float *, const float *, float) = game_ray_glow;
void *trail_go;

/* The game draws the glowing line and the glow at its end only for its own ray. This does the same for the others. */
__attribute__((cdecl, force_align_arg_pointer)) void trails(BYTE *player)
{
    static const float white[4] = {1, 1, 1, 1};
    static int seen;
    float color[4] = {(beam.color >> 16 & 255) / 255.0f, (beam.color >> 8 & 255) / 255.0f, (beam.color & 255) / 255.0f, (beam.color >> 24) / 255.0f};
    int i, drawn = 0;
    if (player && player == GLOBAL(BYTE *, PLAYER) && in_free_mode()) { draw_lasers(player); draw_shields(); draw_wall(player); }
    if (!player || player != beam.player || player != GLOBAL(BYTE *, PLAYER)) return;
    for (i = 0; i < beam.count; i++) {
        Beam *b;
        if (i == beam.main) continue;
        b = beam_of(i);
        if (!b->on[0] || !*(int *)(b->trail + 0x968 - TRAIL) || !is_there((BYTE *)b->on[0], b->type, 1)) continue;
        do_ray_glow((float *)(b->trail + 0x97c - TRAIL), color, 0.5f);
        do_ray_glow((float *)(b->trail + 0x97c - TRAIL), white, 0.25f);
        do_draw_trail(b->on[0], b->trail + 0x964 - TRAIL, b->trail + 0x970 - TRAIL);
        drawn++;
    }
    if (drawn > seen) { seen = drawn; mega->log("%d more heat rays glow and leave a trail", drawn); }
}

__attribute__((naked)) void my_trails(void)
{
    __asm__("pushal\n\t"
            "subl $240, %esp\n\t"
            "fnsave (%esp)\n\t"
            "movups %xmm0, 112(%esp)\n\t"
            "movups %xmm1, 128(%esp)\n\t"
            "movups %xmm2, 144(%esp)\n\t"
            "movups %xmm3, 160(%esp)\n\t"
            "movups %xmm4, 176(%esp)\n\t"
            "movups %xmm5, 192(%esp)\n\t"
            "movups %xmm6, 208(%esp)\n\t"
            "movups %xmm7, 224(%esp)\n\t"
            "fldcw (%esp)\n\t"
            "pushl %esi\n\t"
            "call _trails\n\t"
            "addl $4, %esp\n\t"
            "movups 112(%esp), %xmm0\n\t"
            "movups 128(%esp), %xmm1\n\t"
            "movups 144(%esp), %xmm2\n\t"
            "movups 160(%esp), %xmm3\n\t"
            "movups 176(%esp), %xmm4\n\t"
            "movups 192(%esp), %xmm5\n\t"
            "movups 208(%esp), %xmm6\n\t"
            "movups 224(%esp), %xmm7\n\t"
            "frstor (%esp)\n\t"
            "addl $240, %esp\n\t"
            "popal\n\t"
            "movl 0x9ac(%esi), %eax\n\t"
            "jmp *_trail_go");
}

static int change_code(DWORD where, const BYTE *was, int size, void *to)
{
    BYTE *code = AT(where);
    DWORD old;
    if (memcmp(code, was, size) || !VirtualProtect(code, size, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memset(code, 0x90, size);
    code[0] = 0xe9;
    *(int *)(code + 1) = (int)((BYTE *)to - (code + 5));
    VirtualProtect(code, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, size);
    return 1;
}

static int connect_beams(void)
{
    static const BYTE in[] = {0xf3, 0x0f, 0x10, 0x83, 0xec, 0x08, 0, 0}, out[] = {0x80, 0xbb, 0xb4, 0x06, 0, 0, 0}, trail[] = {0x8b, 0x86, 0xac, 0x09, 0, 0};
    if (memcmp(AT(BEAM_IN), in, sizeof in) || memcmp(AT(BEAM_OUT), out, sizeof out)) return 0;
    beam_go = AT(BEAM_IN + sizeof in);
    beam_end = AT(BEAM_OUT + sizeof out);
    do_draw_beam = (DrawBeamFn)AT(BEAM_DRAW);
    trail_go = AT(TRAIL_IN + sizeof trail);
    if (!change_code(TRAIL_IN, trail, sizeof trail, my_trails)) mega->log("only the middle heat ray glows");
    if (!change_call(0x5415be, DRAW_TRAIL, my_draw_trail) || !change_call(0x541751, DRAW_TRAIL, my_draw_trail)) mega->log("the ray's trail stays too wide in space");
    /* the way out first: on its own it does nothing */
    return change_code(BEAM_OUT, out, sizeof out, my_beam_out) && change_code(BEAM_IN, in, sizeof in, my_beam_in) &&
           change_call(0x54133b, BEAM_DRAW, my_draw_beam) && change_call(0x5413a7, BEAM_DRAW, my_draw_beam);
}

/* ------------------------------------------------------ more megaton balls
 * The ball of light a megaton flies as isn't drawn by the shot. For its first second the
 * player's drawing code (BALL_IN to BALL_OUT) draws one, going the way that was aimed. The
 * mod runs that stretch once for each megaton, with that megaton's own direction in place. */
#define BALL_IN     0x5418cd            /* cmp dword [esi+0xe0], 0 */
#define BALL_OUT    0x541d3d            /* xorps xmm0, xmm0; jmp BALL_END */
#define BALL_END    0x541d4a
#define BALL_WAY    0xd04
static struct { int running; float way[3]; DWORD size; BYTE frame[0x800]; } ball = {.running = -1};
void *ball_go, *ball_end;

__attribute__((cdecl, force_align_arg_pointer)) void balls_in(BYTE *player, BYTE *frame, BYTE *top)
{
    ball.running = -1;
    if (volley.count < 2 || player != GLOBAL(BYTE *, PLAYER) || GLOBAL(BYTE, FREE_MODE) != 1 || top <= frame || top - frame > (int)sizeof ball.frame) return;
    ball.running = 0;
    ball.size = top - frame;
    memcpy(ball.frame, frame, ball.size);
    memcpy(ball.way, player + BALL_WAY, sizeof ball.way);
    memcpy(player + BALL_WAY, volley.way[0], sizeof ball.way);
}

/* Returns 1 to go round again. */
__attribute__((cdecl, force_align_arg_pointer)) int balls_out(BYTE *player, BYTE *frame)
{
    if (ball.running < 0) return 0;
    if (++ball.running >= volley.count) {
        ball.running = -1;
        memcpy(player + BALL_WAY, ball.way, sizeof ball.way);
        return 0;
    }
    memcpy(frame, ball.frame, ball.size);
    memcpy(player + BALL_WAY, volley.way[ball.running], sizeof ball.way);
    return 1;
}

__attribute__((naked)) void my_ball_in(void)
{
    __asm__("pushal\n\t"
            "leal 32(%esp), %eax\n\t"
            "pushl %ebp\n\t"
            "pushl %eax\n\t"
            "pushl %esi\n\t"
            "call _balls_in\n\t"
            "addl $12, %esp\n\t"
            "popal\n\t"
            "cmpl $0, 0xe0(%esi)\n\t"
            "jmp *_ball_go");
}

__attribute__((naked)) void my_ball_out(void)
{
    __asm__("pushal\n\t"
            "leal 32(%esp), %eax\n\t"
            "pushl %eax\n\t"
            "pushl %esi\n\t"
            "call _balls_out\n\t"
            "addl $8, %esp\n\t"
            "testl %eax, %eax\n\t"
            "popal\n\t"
            "jnz 1f\n\t"
            "xorps %xmm0, %xmm0\n\t"
            "jmp *_ball_end\n"
            "1:\tcmpl $0, 0xe0(%esi)\n\t"
            "jmp *_ball_go");
}

static int connect_buttons(void)
{
    static const BYTE was[] = {0xc6, 0x83, 0xb8, 0x06, 0, 0, 0};
    buttons_off = AT(BUTTONS_OFF + sizeof was);
    buttons_go = AT(BUTTONS_ON);
    buttons_game = (BYTE **)AT(GAME);
    return change_code(BUTTONS_OFF, was, sizeof was, my_buttons);
}

static int connect_balls(void)
{
    static const BYTE in[] = {0x83, 0xbe, 0xe0, 0, 0, 0, 0}, out[] = {0x0f, 0x57, 0xc0, 0xeb, 0x08};
    if (memcmp(AT(BALL_IN), in, sizeof in) || memcmp(AT(BALL_OUT), out, sizeof out)) return 0;
    ball_go = AT(BALL_IN + sizeof in);
    ball_end = AT(BALL_END);
    return change_code(BALL_OUT, out, sizeof out, my_ball_out) && change_code(BALL_IN, in, sizeof in, my_ball_in);
}

static int right_game(void)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    return nt->FileHeader.TimeDateStamp == EXE_TIMESTAMP && nt->OptionalHeader.SizeOfImage == EXE_SIZE &&
           GLOBAL(BYTE *, PLAYER_UPDATE_SLOT) == AT(PLAYER_UPDATE);
}

/* The main menu decides which entries can be chosen while it is being built, and
 * the first one is built before frame() ever runs. So every call that builds a
 * menu goes through here, which unlocks Free Mode first. */
static const DWORD build_menu_calls[] = {0x4589cc, 0x5afecc, 0x5aff35, 0x5c797e};
#define BUILD_MENU 0x5af030             /* CMenu's constructor */
void *real_build_menu;
BYTE *free_unlocked;

__attribute__((naked)) void my_build_menu(void)
{
    __asm__("pushl %eax\n\t"
            "movl _free_unlocked, %eax\n\t"
            "movb $1, (%eax)\n\t"
            "popl %eax\n\t"
            "jmp *_real_build_menu");
}

/* Roguelike goes right under Free Mode. It is Free Mode; the mod only remembers which of the two was picked. */
#define ADDS_FREE        0x5af43b       /* the call that makes that item */
#define ADD_ITEM         0x54b3f0
#define ITEM_ON          0x44ced0       /* thiscall(item, on) */
#define PICKS_FREE       0x553d90
void *picks_free;
__attribute__((used)) void pick_free(void) { rogue.picked = 0; }
__attribute__((used)) void pick_run(void) { rogue.picked = 1; }
__attribute__((naked)) void my_pick_free(void) { __asm__("pushal\n\tcall _pick_free\n\tpopal\n\tjmp *_picks_free"); }
__attribute__((naked)) void my_pick_run(void) { __asm__("pushal\n\tcall _pick_run\n\tpopal\n\tjmp *_picks_free"); }
typedef BYTE *(__cdecl *AddItemFn)(void *menu, const WCHAR *text, DWORD x, float *y, void *picked, void *owner, DWORD a, DWORD b, DWORD c);
static AddItemFn add_item;
static void game_item_on(BYTE *item) { ((void (__thiscall *)(BYTE *, int))AT(ITEM_ON))(item, 1); }
static void (*do_item_on)(BYTE *) = game_item_on;
static BYTE *__attribute__((cdecl, force_align_arg_pointer)) my_add_free(void *menu, const WCHAR *text, DWORD x, float *y, void *picked, void *owner, DWORD a, DWORD b, DWORD c)
{
    BYTE *item, *own;
    (void)picked;
    picks_free = AT(PICKS_FREE);
    item = add_item(menu, text, x, y, (void *)my_pick_free, owner, a, b, c);
    own = add_item(menu, L"Roguelike", x, y, (void *)my_pick_run, owner, a, b, c);
    if (own) do_item_on(own);
#ifdef TEST_LINK
    test_item(item);
#endif
    mega->log("Roguelike is in the main menu");
    return item;
}

static int connect_menu(void)
{
    DWORD old;
    int i;
    for (i = 0; i < COUNT(build_menu_calls); i++) {
        BYTE *call = AT(build_menu_calls[i]);
        if (call[0] != 0xe8 || call + 5 + *(int *)(call + 1) != (BYTE *)AT(BUILD_MENU)) return 0;
    }
    real_build_menu = AT(BUILD_MENU);
    free_unlocked = AT(FREE_UNLOCKED);
    for (i = 0; i < COUNT(build_menu_calls); i++) {
        BYTE *call = AT(build_menu_calls[i]);
        if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
        *(int *)(call + 1) = (int)((BYTE *)my_build_menu - (call + 5));
        VirtualProtect(call, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), call, 5);
    }
    return 1;
}

/* ------------------------------------------------------------ looking up and down with the stick in VR
 * The game only turns left and right there. Every frame it puts together which way the body faces: first the turn, then
 * the tilt of the ground. That sum is made here instead, with one more rotation in front. The camera, the hands and
 * flying all follow from it. It uses the game's own setting: steps of 45 degrees, or smooth at the game's speed. */
#define MULTIPLY       0x91a3ae         /* D3DXQuaternionMultiply(out, first, then) */
#define BODY_TURNS     0x5b466d         /* the player's own update; the stick is read here */
#define BODY_TURNS_2   0x5b1ba2         /* the same sum in other states */
#define BODY_TURNS_3   0x4bafbf
#define HEAD_TURNS     0x59984e         /* on arriving somewhere else: the head on top of the body */
#define TILT           0xa10            /* CPlayer: float[4], the tilt of the ground */
#define HEAD           0xa30            /* CPlayer: float[4], the headset */
#define STICK_RIGHT_Y  0x6c0            /* CPlayer: up is positive with VR controllers */
#define STICK_RIGHT_X  0x6bc
#define VR_ON          0x1880           /* in the game */
#define TURN_STEPS     0x11b            /* in the game: turns go in steps */
#define TURN_MODE      0xcc             /* in the game: vr_rotate_mode, 0 is steps too */
#define TURN_FAST      0x11c
#define INVERTED       0xe0             /* in the game: gamepad_invert */
#define QUARTER        1.5707964f
static struct { float now, goal, axis[2]; int pushed, wait; LONGLONG before; BYTE *player; } pitch;

static void multiply(float *out, const float *a, const float *b)       /* a first, then b */
{
    float q[4] = {b[3] * a[0] + b[0] * a[3] + b[1] * a[2] - b[2] * a[1],
                  b[3] * a[1] - b[0] * a[2] + b[1] * a[3] + b[2] * a[0],
                  b[3] * a[2] + b[0] * a[1] - b[1] * a[0] + b[2] * a[3],
                  b[3] * a[3] - b[0] * a[0] - b[1] * a[1] - b[2] * a[2]};
    memcpy(out, q, sizeof q);
}

static void add_pitch(float *out, const float *then)
{
    float half = -pitch.now / 2, q[4] = {pitch.axis[0] * sinf(half), 0, pitch.axis[1] * sinf(half), cosf(half)};
    multiply(out, q, then);
}

/* Up and down are measured from where the head looked when it left level. */
static void find_pitch_axis(const float *head)
{
    float x = 2 * (head[0] * head[2] + head[3] * head[1]), z = 1 - 2 * (head[0] * head[0] + head[1] * head[1]), size = sqrtf(x * x + z * z);
    if (size < 0.1f) { x = 0; z = size = 1; }
    pitch.axis[0] = z / size;
    pitch.axis[1] = -x / size;
}

static void move_pitch(BYTE *player, float seconds)
{
    BYTE *game = GLOBAL(BYTE *, GAME);
    float y = *(float *)(player + STICK_RIGHT_Y), x = *(float *)(player + STICK_RIGHT_X), was = pitch.now, step;
    int far_out = fabsf(y) > 0.5f && fabsf(y) > fabsf(x);
    if (game[INVERTED]) y = -y;
    if (pitch.now == 0 && pitch.goal == 0) find_pitch_axis((float *)(player + HEAD));
    if (game[TURN_STEPS] || !*(int *)(game + TURN_MODE)) {
        if (far_out && !pitch.pushed) {
            pitch.goal = (roundf(pitch.goal / (QUARTER / 2)) + (y > 0 ? 1 : -1)) * (QUARTER / 2);
            pitch.goal = fmaxf(-QUARTER, fminf(QUARTER, pitch.goal));
            mega->log("looking %.0f degrees up", pitch.goal * 90 / QUARTER);
        }
        if (far_out || fabsf(y) < 0.4f) pitch.pushed = far_out;
        step = (game[TURN_FAST] ? 6.28f : 12.56f) * seconds;
        pitch.now += fmaxf(-step, fminf(step, pitch.goal - pitch.now));
        return;
    }
    if (fabsf(y) < 0.2f) pitch.wait = 0;
    if (fabsf(y) < 0.2f || fabsf(y) < fabsf(x) || pitch.wait) return;
    pitch.now = fmaxf(-QUARTER, fminf(QUARTER, pitch.now + 1.366f * y * seconds));
    if (was * pitch.now < 0) { pitch.now = 0; pitch.wait = 1; }         /* it stops at level until he lets go of the stick */
    pitch.goal = pitch.now;
}

static int may_pitch(BYTE *player)
{
    BYTE *game = GLOBAL(BYTE *, GAME);
    if (game && game[VR_ON] && player == GLOBAL(BYTE *, PLAYER) && in_free_mode()) {
        if (player == pitch.player) return 1;
        memset(&pitch, 0, sizeof pitch);
        pitch.player = player;
        return 1;
    }
    memset(&pitch, 0, sizeof pitch);
    return 0;
}

static float *__attribute__((stdcall, force_align_arg_pointer)) my_body(float *out, const float *turn, const float *tilt)
{
    float body[4];
    memcpy(body, turn, sizeof body);
    if (may_pitch((BYTE *)tilt - TILT) && pitch.now != 0) add_pitch(body, turn);
    multiply(out, body, tilt);
    return out;
}

static float *__attribute__((stdcall, force_align_arg_pointer)) my_body_and_stick(float *out, const float *turn, const float *tilt)
{
    BYTE *player = (BYTE *)tilt - TILT;
    if (may_pitch(player)) {
        LARGE_INTEGER often;
        LONGLONG now = clock_now();
        QueryPerformanceFrequency(&often);
        if (pitch.before) move_pitch(player, fminf(0.05f, (float)(now - pitch.before) / often.QuadPart));
        pitch.before = now;
    }
    return my_body(out, turn, tilt);
}

static float *__attribute__((stdcall, force_align_arg_pointer)) my_head(float *out, const float *head, const float *body)
{
    float all[4];
    memcpy(all, body, sizeof all);
    if (may_pitch((BYTE *)head - HEAD) && pitch.now != 0) {
        /* here the body has the turn and the tilt in one, and the extra rotation goes in front of both */
        add_pitch(all, body);
    }
    multiply(out, head, all);
    return out;
}

static int connect_pitch(void)
{
    return change_call(BODY_TURNS, MULTIPLY, my_body_and_stick) && change_call(BODY_TURNS_2, MULTIPLY, my_body) &&
           change_call(BODY_TURNS_3, MULTIPLY, my_body) && change_call(HEAD_TURNS, MULTIPLY, my_head);
}

/* With a headset the game leaves Free Mode out of the main menu: one jump skips that entry. */
#define VR_SKIPS_FREE 0x5af40f
static int show_free_in_vr(void)
{
    static const BYTE check[] = {0x80, 0xba, 0x80, 0x18, 0, 0, 0, 0x75, 0x41};
    BYTE *jump = AT(VR_SKIPS_FREE);
    DWORD old;
    if (memcmp(jump - 7, check, sizeof check) || !VirtualProtect(jump, 2, PAGE_EXECUTE_READWRITE, &old)) return 0;
    jump[0] = jump[1] = 0x90;
    VirtualProtect(jump, 2, old, &old);
    FlushInstructionCache(GetCurrentProcess(), jump, 2);
    return 1;
}

#ifdef TEST_LINK
#include "test_link.c"
#endif

__declspec(dllexport) int mod_start(const MegaApi *api)
{
    void **slot;
    DWORD old;
    if (api->version < 3) return 0;
    mega = api;
    base = (BYTE *)GetModuleHandleA(NULL);
    add_place = (AddPlaceFn)AT(0x4ca280);
    if (!right_game()) { mega->log("Villain Sandbox: this is a different version of the game"); return 0; }
    slot = (void **)AT(PLAYER_UPDATE_SLOT);
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return 0;
    real_update = (UpdateFn)*slot;
    *slot = (void *)my_update;
    VirtualProtect(slot, sizeof *slot, old, &old);
    connect_steps();
    slot = (void **)AT(SHOT_UPDATE_SLOT);
    if (VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
        real_shot_update = (UpdateFn)*slot;
        *slot = (void *)my_shot_update;
        VirtualProtect(slot, sizeof *slot, old, &old);
    }
    slot = (void **)AT(UFO_STATES_SLOT);
    if (VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
        real_ufo_states = (StatesFn)*slot;
        *slot = (void *)my_ufo_states;
        VirtualProtect(slot, sizeof *slot, old, &old);
    }
    {
        static const BYTE moves[] = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf0};
        move_go = AT(MOVE_OBJECT + sizeof moves);
        move_it = (void *)game_moves;
        if (!change_code(MOVE_OBJECT, moves, sizeof moves, my_move_object)) mega->log("enemies won't come after you");
    }
    connect_attacks();
    {
        static const BYTE kills[] = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf0};
        static const BYTE hurts[] = {0x83, 0xec, 0x30, 0x53, 0x55, 0x56};
        kill_go = AT(KILL_ENEMY + sizeof kills);
        kill_it = (void *)game_kills;
        if (!change_code(KILL_ENEMY, kills, sizeof kills, my_kill)) mega->log("the laser walkers aren't tougher");
        hurt_go = AT(DOT_HURT + sizeof hurts);
        hurt_it = (void *)game_hurts;
        if (!change_code(DOT_HURT, hurts, sizeof hurts, my_hurt)) mega->log("curved blasts do full damage");
    }
    add_item = (AddItemFn)AT(ADD_ITEM);
    if (!change_call(ADDS_FREE, ADD_ITEM, my_add_free)) mega->log("Roguelike isn't in the main menu");
    if (!connect_menu()) mega->log("Free Mode may stay locked until a menu is opened and closed");
    if (!show_free_in_vr()) mega->log("Free Mode stays out of the menu in VR");
    if (!connect_pitch()) mega->log("the stick doesn't look up and down in VR");
    if (!connect_runes()) mega->log("both Motherships have blue panels");
    if (!connect_light()) mega->log("planets stay dark when their star is gone");
    real_travel_step = (void (__thiscall *)(BYTE *, float))AT(UPDATE_SCENE);
    find_cars = (void (__thiscall *)(BYTE *, void *, void *, void *, int, unsigned, int))AT(FIND_CARS);
    if (!change_call(FINDS_CARS, FIND_CARS, my_find_cars)) mega->log("building pieces can't be pulled");
    draw_arrow = (void (__thiscall *)(BYTE *, void *, const float *, const float *, const float *, float, float, const float *))AT(DRAW_ARROW);
    if (!change_call(DRAWS_ARROW, DRAW_ARROW, my_draw_arrow)) mega->log("building pieces get a small arrow");
    if (!change_call(THROWS, LAUNCH, my_launch)) mega->log("building pieces are thrown slowly");
    real_cut = (char (__cdecl *)(const float *, float *, int))AT(CUT);
    if (!change_call(0x743b5d, CUT, my_cut) || !change_call(0x743919, CUT, my_cut) || !change_call(0x7bec46, CUT, my_cut)) mega->log("damaged buildings don't smoke");
    connect_touch();
    if (!connect_enemy_hits()) mega->log("you can get points for what enemies break");
    real_slice = (void *)AT(SLICE);
    for (int i = 0; i < COUNT(slices); i++) if (!change_call(slices[i], SLICE, my_slice)) mega->log("cuts at %lx don't smoke", slices[i]);
    compare_name = (void *)AT(COMPARE_NAME);
    find_inside = (void *)AT(FIND_INSIDE);
    if (!change_call(COMPARES_NAME, COMPARE_NAME, my_compare_name) || !change_call(FINDS_INSIDE, FIND_INSIDE, my_find_inside)) mega->log("travelling from another galaxy can crash");
    if (!change_call(TRAVEL_STEP, UPDATE_SCENE, my_travel_step)) mega->log("a trip that never ends can still hang the game");
    if (!connect_blast()) mega->log("multishot doesn't work for the blasts");
    if (!connect_beams()) mega->log("multishot doesn't work for heat vision");
    if (!change_call(SKIN_PEELS, PEELS_SKIN, my_peel)) mega->log("rocky planets won't break into chunks");
    if (!change_call(GROUND_BREAKS, BREAKS_ROCK, my_break_rock)) mega->log("the Earth explodes the way it always did");
    if (!connect_buttons()) mega->log("galaxies can't be destroyed");
    if (!connect_balls()) mega->log("several megatons will look like one in the air");
    find_settings();
    load_settings();
    load_stats();
#ifdef TEST_LINK
    test_start();
#endif
    mega->on_frame(frame);
    return 1;
}
