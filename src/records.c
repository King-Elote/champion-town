/* Personal records are shared by the two renderers under the same Linux login. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>
#include "game.h"

typedef struct { int played, first, second; } Record;
typedef struct { int trophies; Record best[PRO + 1][NUM_GAMES]; } Hall;
static Hall hall;
static int save_error;

/* Missing is normal on the first run. Keep damaged or newer saves intact. */
static int read_hall(int dir, Hall *out)
{
    int fd = openat(dir, ".champion-town-records", O_RDONLY);
    int level, game, ok, version;
    char tag[32], extra;
    FILE *f;
    Hall loaded = {0};
    if (fd < 0) {
        if (errno != ENOENT) return -1;
        *out = loaded;
        return 0;
    }
    f = fdopen(fd, "r");
    if (!f) { close(fd); return -1; }
    ok = fscanf(f, "%31s%d%d", tag, &version, &loaded.trophies) == 3 &&
         !strcmp(tag, "CHAMPION_TOWN") && version == 1 &&
         loaded.trophies >= 0 && loaded.trophies < (1 << NUM_GAMES);
    for (level = EASY; ok && level <= PRO; level++)
        for (game = 0; ok && game < NUM_GAMES; game++) {
            Record *r = &loaded.best[level][game];
            ok = fscanf(f, "%d%d%d", &r->played, &r->first, &r->second) == 3 &&
                 (r->played == 0 || r->played == 1) &&
                 r->first >= 0 && r->second >= 0;
        }
    ok = ok && fscanf(f, " %c", &extra) == EOF && !ferror(f);
    fclose(f);
    if (!ok) { errno = EINVAL; return -1; }
    *out = loaded;
    return 0;
}

static int write_hall(int dir, const Hall *data)
{
    const char *tmp = ".champion-town-records.tmp";
    int level, game, ok, fd = openat(dir, tmp, O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW, 0600);
    FILE *f;
    if (fd < 0) return -1;
    f = fdopen(fd, "w");
    if (!f) { close(fd); return -1; }
    fprintf(f, "CHAMPION_TOWN 1 %d\n", data->trophies);
    for (level = EASY; level <= PRO; level++)
        for (game = 0; game < NUM_GAMES; game++) {
            const Record *r = &data->best[level][game];
            fprintf(f, "%d %d %d\n", r->played, r->first, r->second);
        }
    ok = !ferror(f) && fflush(f) == 0 && fsync(fd) == 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok || renameat(dir, tmp, dir, ".champion-town-records") < 0) {
        unlinkat(dir, tmp, 0);
        return -1;
    }
    return fsync(dir);
}

static int home_dir(void)
{
    const char *home = getenv("HOME");
    if (!home || !*home) { errno = ENOENT; return -1; }
    return open(home, O_RDONLY|O_DIRECTORY);
}

void records_load(void)
{
    int dir = home_dir();
    save_error = dir < 0 || read_hall(dir, &hall) < 0;
    if (save_error) perror("Hall of Fame");
    if (dir >= 0) close(dir);
    g_trophies |= hall.trophies;
}

static int better(int game, Record a, Record b)
{
    if (!b.played) return 1;
    if (game == SPORT_DASH) return a.first < b.first;
    if (game == SPORT_HOOPS)
        return a.first > b.first || (a.first == b.first && a.second < b.second);
    if (a.first - a.second != b.first - b.second)
        return a.first - a.second > b.first - b.second;
    return a.first > b.first;
}

int records_disabled;        /* benchmarks play scripted games: don't save them */

void records_finish(int game, int first, int second, int won)
{
    Hall current;
    Record result = {1, first, second};
    int dir, old_trophies, improved;
    if (records_disabled) return;
    dir = home_dir();
    if (dir < 0 || flock(dir, LOCK_EX) < 0 || read_hall(dir, &current) < 0) goto failed;
    old_trophies = current.trophies;
    if (won) current.trophies |= 1 << game;
    improved = better(game, result, current.best[difficulty][game]);
    if (improved) current.best[difficulty][game] = result;
    if ((improved || old_trophies != current.trophies) && write_hall(dir, &current) < 0) goto failed;
    hall = current;
    save_error = 0;
    close(dir);
    return;
failed:
    perror("Hall of Fame");
    save_error = 1;
    if (dir >= 0) close(dir);
}

/* Four bronzes cast in mid-play. Each pose uses the sport's equipment
 * and a different silhouette so it reads even at the board resolution. */
static void statue_limb(int x, int y, int ex, int ey)
{
    line(x + 1, y + 1, ex + 1, ey + 1, RGB(4,2,0));
    line(x, y, ex, ey, C_GOLD);
    line(x - 1, y, ex - 1, ey, RGB(7,6,2));
}

static void sport_statue(int x, int y, int sport)
{
    static const int poses[NUM_GAMES][12] = {
        {-9,2, 8,-2, -5,18, 1,20, 9,10, 18,7},     /* kicking */
        {-5,-12, 6,-17, -4,16, -8,23, 6,14, 3,22}, /* jump shot */
        {-10,0, 12,-8, -8,14, -14,20, 6,14, 9,20}, /* forehand */
        {-11,0, 12,-9, -8,13, -16,10, 9,11, 3,20}  /* sprint */
    };
    const int *p = poses[sport];
    ellipse_fill(x, y+24, 22, 3, RGB(1,1,1));
    rect(x-17, y+21, 34, 5, C_LGREY);
    rect(x-21, y+26, 42, 4, C_GREY);
    circle_fill(x+2, y-10, 4, C_GOLD);
    circle_fill(x+1, y-11, 2, RGB(7,6,2));
    statue_limb(x, y-5, x-3, y+7);
    statue_limb(x+2, y-5, x-1, y+7);
    statue_limb(x, y-4, x+p[0], y+p[1]);
    statue_limb(x+2, y-4, x+p[2], y+p[3]);
    statue_limb(x-2,y+6,x+p[4],y+p[5]);
    statue_limb(x+p[4],y+p[5],x+p[6],y+p[7]);
    statue_limb(x-1,y+6,x+p[8],y+p[9]);
    statue_limb(x+p[8],y+p[9],x+p[10],y+p[11]);
    if (sport == SPORT_SOCCER) {
        circle_fill(x+23,y+5,5,C_LGREY); circle_fill(x+23,y+5,2,C_DGREY);
        circle(x+23,y+5,5,C_GREY);
    } else if (sport == SPORT_HOOPS) {
        circle_fill(x+8,y-22,5,C_ORANGE); circle(x+8,y-22,5,C_GOLD);
        line(x+4,y-24,x+12,y-20,RGB(4,2,0));
    } else if (sport == SPORT_TENNIS) {
        statue_limb(x+12,y-8,x+16,y-13);
        ellipse_fill(x+19,y-17,5,7,C_GOLD);
        ellipse_fill(x+19,y-17,3,5,RGB(2,2,1));
        line(x+19,y-21,x+19,y-13,C_LGREY);
    } else {
        rect(x-23,y-6,8,1,C_GOLD); rect(x-25,y-2,10,1,C_GREY);
        rect(x-22,y+2,5,1,C_GOLD);
    }
}


void records_draw(int level)
{
    static const char *const names[] = {"PENALTIES", "BASKETBALL", "TENNIS", "100 M DASH"};
    char buf[64];
    int game;
    clear(RGB(0,1,1));
    rect(0, 0, SCR_W, 5, C_GOLD);
    text_center(12, "HALL OF FAME", C_GOLD, 2);
    rect(12, 36, 296, 1, C_GOLD);
    for (game = 0; game < NUM_GAMES; game++) {
        int x = 43 + 78*game;
        rect(x-32, 42, 64, 72, RGB(1,2,2));
        frame_rect(x-32, 42, 64, 72, C_GREY);
        sport_statue(x, 72, game);
        text(x-text_width(names[game],1)/2, 104, names[game], C_WHITE, 1);
    }
    panel(12, 120, 296, 92);
    snprintf(buf, sizeof(buf), "PERSONAL BESTS  < %s >", levels[level]);
    text_center(126, buf, C_GOLD, 1);
    for (game = 0; game < NUM_GAMES; game++) {
        Record r = hall.best[level][game];
        int y = 143 + 16 * game;
        draw_trophy(24, y-2, (g_trophies >> game) & 1);
        text(44, y, names[game], C_WHITE, 1);
        if (!r.played) snprintf(buf, sizeof(buf), "--");
        else if (game == SPORT_DASH) snprintf(buf, sizeof(buf), "%.2f SEC", r.first / (double)TICK_HZ);
        else if (game == SPORT_HOOPS) snprintf(buf, sizeof(buf), "%d OF %d", r.first, r.second);
        else snprintf(buf, sizeof(buf), "YOU %d - %d CPU", r.first, r.second);
        text(174, y, buf, C_YELLOW, 1);
    }
    text_center(221, save_error ? "SAVE UNAVAILABLE   X: EXIT" : "A/D: DIFFICULTY     Z/X: EXIT", C_WHITE, 1);
}
