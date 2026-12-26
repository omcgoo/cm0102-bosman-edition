/* Player actions in the Action menu of a profile of your own player (option player_actions): pick him at his best
 * place in the active tactic, make him the taker of free kicks, corners or penalties, and move him to the training
 * schedule that suits his place. finding.c adds the items to the menu and runs them.
 *
 * Every action uses only what the manager's screens show: the shown attributes, the position ratings that the
 * game's own picks use, the tactic, the schedules and the coaches. */
#include "win.h"
#include "options.h"
#include "position_keys.h"

#include <stdio.h>
#include <string.h>

#define STORE 0xde1d08u
#define RECORD_INDEX 0x8982b0u      /* thiscall on the store (club, team): the record index, s16 */
#define RECORDS 0x601u
#define RECORD_SIZE 0x91u
#define RECORD_SLOTS 0x2u           /* record: s32 staff id of each of the 20 slots, -1 empty */
#define TAKERS 0x5eu                /* record: s32 [5][2], kind (free kick left, right, corner left, right, playmaker)
                                     * then taker and backup (getter 0x897990) */
#define PENS 0x86u                  /* record: u8 [11], the penalty order as selection slots (setter 0x898150) */
#define PUT_REMOVE 0x896c60u        /* (club, staff, team, 0): the player out of every slot */
#define PUT_SET 0x896a90u           /* (club, slot, staff, team) */
#define SWAP 0x8973e0u              /* (club, slot a, slot b, team) */
#define SLOTS 11
#define ALL_SLOTS 20

#define SCREENS 0xb74450u
#define SCREEN_DEPTH 0x382au        /* s16: the current screen node (0x7ff010) */
#define SCREEN_NODES 0x7e2u
#define SCREEN_STRIDE 0x300u
#define SLOT0 0x14u
/* The tactics screen's copy (0x8a7c1e takes it, its Ok writes it back, 0x8a81af..0x8a8257): the club at +0, the team
 * at +8, and the record's captain, kinds, takers and penalty order 0x49ce bytes on. */
#define COPY_SHIFT 0x49ceu
/* The Training screen's copy (0x8b0a00 builds it, Ok writes it back with 0x8b0b40): 50 entries of (u32 staff,
 * u8 schedule), the club at +0x806. */
#define SESSION_ENTRIES 50
#define SESSION_CLUB 0x806u

#define TM 0xde1f44u                /* the training manager */
#define TM_ROWS 0x651du             /* TM: u32, the players' rows, 6 bytes each by player record id; +0 the schedule */
#define TM_COACHES 0x652du          /* TM: per human manager, 6 coaches of 9 bytes: s32 staff, a value per area */
#define SCHEDULE_SIZE 0x9bu         /* TM + 0x9b x (10 h + k + 7): +4 an intensity per area, +9 the name, +0x15 the type */
#define SCHEDULES 10
#define OVERVIEW 0xffu
#define UNUSED 7

#define SQUAD 0xd7u
#define CLUB 0x39u                  /* staff: the club */
#define PLAYER_DATA 0x61u
#define STAFF_COUNT 0xae2364u

enum { ACT_PICK = 1, ACT_FREE_KICKS, ACT_CORNERS, ACT_PENALTIES, ACT_TRAINING = 0x100 };

static uint32_t call_this(uint32_t fn, uint32_t self, int n, const uint32_t *args)
{
    Cpu saved = cpu;
    cpu.ecx = self;
    uint32_t r = rt_callback(fn, n, args);
    if (!rt_unwinding) cpu = saved;
    return r;
}

/* The club of the manager if the player is in its squad, else 0. */
static uint32_t own_club(uint32_t staff, uint32_t manager)
{
    uint32_t club = manager ? rd32(g_mem, manager + CLUB) : 0;
    if (!club || !staff || !rd32(g_mem, staff + PLAYER_DATA)) return 0;
    if (rd32(g_mem, staff) >= rd32(g_mem, STAFF_COUNT)) return 0;     /* a virtual player */
    for (uint32_t i = 0; i < 50; i++)
        if (rd32(g_mem, club + SQUAD + 4 * i) == staff) return club;
    return 0;
}

static uint32_t record(uint32_t club)
{
    uint32_t store = rd32(g_mem, STORE), a[2] = {club, 0};
    if (!store) return 0;
    int32_t index = (int16_t)call_this(RECORD_INDEX, store, 2, a);
    return index < 0 ? 0 : rd32(g_mem, store + RECORDS) + (uint32_t)index * RECORD_SIZE;
}

static int slot_of(uint32_t rec, uint32_t staff)
{
    for (int s = 0; s < ALL_SLOTS; s++)
        if ((int32_t)rd32(g_mem, rec + RECORD_SLOTS + 4 * (uint32_t)s) == (int32_t)rd32(g_mem, staff)) return s;
    return -1;
}

/* The tactics screen's copy for the club's first team anywhere in the screen stack, or 0. */
static uint32_t tactics_copy(uint32_t club)
{
    int depth = (int16_t)rd16(g_mem, SCREENS + SCREEN_DEPTH);
    for (int i = 0; i <= depth && i < 64; i++) {
        uint32_t node = rd32(g_mem, SCREENS + SCREEN_NODES + SCREEN_STRIDE * (uint32_t)i);
        uint32_t t = node ? rd32(g_mem, node + SLOT0) : 0;
        if (!t || rd32(g_mem, t) != club || rd32(g_mem, t + 8) != 0) continue;
        int seen = 0;
        for (uint32_t k = 0; k < SLOTS; k++) {
            uint8_t v = rd8(g_mem, t + COPY_SHIFT + PENS + k);
            if (v >= SLOTS || (seen & (1 << v))) { seen = -1; break; }
            seen |= 1 << v;
        }
        if (seen == (1 << SLOTS) - 1) return t;
    }
    return 0;
}

/* --- Pick at his best place --- */

static const char *place_label(uint16_t m)
{
    static char out[8];
    if (m & 0x1) return "GK";
    if (m & 0x2) return "SW";
    if (m & 0x40) return "FC";
    const char *pos = m & 0x4 ? "D" : m & 0x8 ? "DM" : m & 0x10 ? "M" : "AM";
    char side = m & 0x80 ? 'L' : m & 0x800 ? 'R' : 'C';
    if (!strcmp(pos, "DM") && side == 'C') return "DM";
    snprintf(out, sizeof out, "%s%c", pos, side);
    return out;
}

static void pick(uint32_t club, uint32_t staff)
{
    uint32_t rec = record(club), store = rd32(g_mem, STORE);
    uint16_t mask;
    int role, from = rec ? slot_of(rec, staff) : -1, to = picker_place(club, staff, -1, &mask, &role);
    if (!rec || to < 0 || from == to) return;
    if (from >= 0) {
        uint32_t a[4] = {club, (uint32_t)to, (uint32_t)from, 0};
        call_this(SWAP, store, 4, a);
        uint32_t t = tactics_copy(club);      /* the copy's penalty order follows the swap, as tactics_pick.c does */
        for (uint32_t k = 0; t && k < SLOTS; k++) {
            uint8_t v = rd8(g_mem, t + COPY_SHIFT + PENS + k);
            if (v == to) wr8(g_mem, t + COPY_SHIFT + PENS + k, (uint8_t)from);
            else if (v == from) wr8(g_mem, t + COPY_SHIFT + PENS + k, (uint8_t)to);
        }
    } else {
        uint32_t r[4] = {club, staff, 0, 0}, a[4] = {club, (uint32_t)to, staff, 0};
        call_this(PUT_REMOVE, store, 4, r);
        call_this(PUT_SET, store, 4, a);
    }
    fprintf(stderr, "recomp: player actions: staff %u picked at %s (place %d)\n", rd32(g_mem, staff),
            place_label(mask), to + 1);
}

/* --- Set pieces --- */

/* Makes him the taker of kinds a and b (free kicks or corners, left and right); the taker before him becomes the
 * backup. In the record and in the tactics screen's copy when it is open. */
static void take(uint32_t at, int32_t id, int a, int b)
{
    for (int kind = a; kind <= b; kind++) {
        uint32_t t = at + TAKERS + 8 * (uint32_t)kind;
        int32_t was = (int32_t)rd32(g_mem, t);
        if (was == id) continue;
        wr32(g_mem, t, (uint32_t)id);
        wr32(g_mem, t + 4, (uint32_t)was);
    }
}

static void first_penalty(uint32_t at, int slot)
{
    uint8_t order[SLOTS];
    for (uint32_t k = 0; k < SLOTS; k++) order[k] = rd8(g_mem, at + PENS + k);
    int n = 1;
    wr8(g_mem, at + PENS, (uint8_t)slot);
    for (int k = 0; k < SLOTS; k++)
        if (order[k] != slot) wr8(g_mem, at + PENS + (uint32_t)n++, order[k]);
}

static int is_taker(uint32_t rec, int32_t id, int a, int b)
{
    for (int kind = a; kind <= b; kind++)
        if ((int32_t)rd32(g_mem, rec + TAKERS + 8 * (uint32_t)kind) != id) return 0;
    return 1;
}

static void set_piece(uint32_t club, uint32_t staff, int act)
{
    uint32_t rec = record(club), copy = tactics_copy(club);
    int slot = rec ? slot_of(rec, staff) : -1;
    if (slot < 0 || slot >= SLOTS) return;
    int32_t id = (int32_t)rd32(g_mem, staff);
    for (int i = 0; i < 2; i++) {
        uint32_t at = i ? (copy ? copy + COPY_SHIFT : 0) : rec;
        if (!at) continue;
        if (act == ACT_FREE_KICKS) take(at, id, 0, 1);
        else if (act == ACT_CORNERS) take(at, id, 2, 3);
        else first_penalty(at, slot);
    }
    fprintf(stderr, "recomp: player actions: staff %d takes %s%s\n", id,
            act == ACT_FREE_KICKS ? "free kicks" : act == ACT_CORNERS ? "corners" : "penalties first",
            copy ? " (and the open tactics screen)" : "");
}

/* --- Training --- */

/* The areas of a schedule (0x8b2be0) and the attributes each trains that the screens show. */
enum { AREAS = 5 };
static const uint8_t trains[AREAS][8] = {
    {ACCELERATION, AGILITY, JUMPING, PACE, REFLEXES, STAMINA, STRENGTH},    /* Fitness */
    {DECISIONS, MARKING, OFF_THE_BALL, TEAMWORK, POSITIONING},             /* Tactics */
    {FINISHING, LONG_SHOTS},                                               /* Shooting */
    {CROSSING, DRIBBLING, SET_PIECES, HEADING, PASSING, TACKLING, TECHNIQUE}, /* Skill */
    {HANDLING},                                                            /* Goalkeeping */
};

/* The coaching of an area (0x8b41d0): the values of the coaches who have one, summed and divided by 1, 1.45, 1.7,
 * 1.9, 2.05 or 2.2 by how many, x 5.714, at least 50. */
static int coaching(uint32_t tm, int h, int area)
{
    static const double divide[6] = {1.0, 1.45, 1.7, 1.9, 2.05, 2.2};
    int total = 0, n = 0;
    for (uint32_t c = 0; c < 6; c++) {
        uint32_t at = tm + TM_COACHES + 54u * (uint32_t)h + 9u * c;
        int q = rd8(g_mem, at + 4 + (uint32_t)area);
        if ((int32_t)rd32(g_mem, at) != -1 && q) { total += q; n++; }
    }
    if (n) total = (int)(total / divide[n - 1]);
    int v = (int)(total * 5.714285714285714);
    return v < 50 ? 50 : v;
}

/* How much a schedule does for a player in a role, per step: over the areas, the chance of a rise less the chance of
 * a fall, times what the area trains of the role's key attributes (1 each, 0.1 for each other shown one). The update
 * (0x8b1750): an area with effectiveness E = 2 x intensity + 60 + (coaching - 100) / 5 above 100 may rise one,
 * random(210 - E) under 20, his bonus under Determination / 3, then random(2|b| + 14) under 10; else under 110 it may
 * fall, random(E + 60) under 20, then the same draw. How far training has moved him already, and the floor it may not
 * fall below, are not on any screen, so the advice takes him as he starts. A keeper rated over 18 in goal skips an
 * outfield area three steps in four, his own one in two. */
static double schedule_gain(uint32_t tm, int h, uint32_t schedule, int role, int determination, int keeper)
{
    double gain = 0;
    for (int a = 0; a < AREAS; a++) {
        double w = 0;
        for (const uint8_t *k = trains[a]; *k; k++) {
            int key = 0;
            for (const uint8_t *p = pk_keys[role]; *p; p++) key |= *p == *k;
            w += key ? 1 : 0.1;
        }
        int e = 2 * rd8(g_mem, schedule + 4 + (uint32_t)a) + 60 + (coaching(tm, h, a) - 100) / 5;
        e = e < 0 ? 0 : e > 200 ? 200 : e;
        double last = 10.0 / 14, up = 0, down = 0;
        double first = e > 100 && determination / 3 > 0 ? 20.0 / (210 - e) : 0;
        if (first > 1) first = 1;
        up = first * last;
        if (e < 110) {
            double fall = 20.0 / (e + 60);
            down = (1 - first) * (fall > 1 ? 1 : fall) * last;
        }
        double go = keeper ? (a == AREAS - 1 ? 0.5 : 0.25) : 1;
        gain += go * (up - down) * w;
    }
    return gain;
}

/* The schedule that suits him best and the one he is on, or -1; the name in name. */
static int advised(uint32_t club, uint32_t staff, uint32_t manager, int *now, char *name, size_t size)
{
    uint32_t tm = rd32(g_mem, TM), rec = record(club);
    int h = (int)rd32(g_mem, STAFF_COUNT) - (int)rd32(g_mem, manager) - 1;
    uint32_t data = rd32(g_mem, staff + PLAYER_DATA);
    if (!tm || h < 0 || h >= 16 || !data || !rd32(g_mem, tm + TM_ROWS)) return -1;
    uint32_t row = rd32(g_mem, tm + TM_ROWS) + 6 * rd32(g_mem, data);
    *now = rd8(g_mem, row);
    uint16_t mask;
    int role, slot = rec ? slot_of(rec, staff) : -1;
    if (picker_place(club, staff, slot, &mask, &role) < 0) return -1;
    int determination = picker_shown_attribute(0, staff, DETERMINATION), keeper = rd8(g_mem, data + 0x0f) > 18;
    int best = -1;
    double best_gain = 0;
    for (int k = 0; k < SCHEDULES; k++) {
        uint32_t s = tm + SCHEDULE_SIZE * (uint32_t)(10 * h + k + 7);
        uint8_t type = rd8(g_mem, s + 0x15);
        if (type == OVERVIEW || type == UNUSED) continue;
        double g = schedule_gain(tm, h, s, role, determination, keeper);
        /* rounded, as the FM Manager advice; on a tie the schedule he is on */
        long long r = (long long)(g * 1e6 + (g < 0 ? -0.5 : 0.5)), b = (long long)(best_gain * 1e6 +
                      (best_gain < 0 ? -0.5 : 0.5));
        if (best < 0 || r > b || (r == b && k == *now)) {
            best = k;
            best_gain = g;
        }
    }
    if (best >= 0) {
        uint32_t s = tm + SCHEDULE_SIZE * (uint32_t)(10 * h + best + 7);
        size_t i = 0;
        for (; i + 1 < size && i < 12 && rd8(g_mem, s + 9 + (uint32_t)i); i++) name[i] = (char)rd8(g_mem, s + 9 + (uint32_t)i);
        name[i] = 0;
    }
    return best;
}

static void train(uint32_t club, uint32_t staff, uint32_t manager, int k)
{
    uint32_t tm = rd32(g_mem, TM), data = rd32(g_mem, staff + PLAYER_DATA);
    if (!tm || !data || k < 0 || k >= SCHEDULES) return;
    wr8(g_mem, rd32(g_mem, tm + TM_ROWS) + 6 * rd32(g_mem, data), (uint8_t)k);
    /* The Training screen's copy, wherever it is in the stack: else its Ok writes the old schedule back. */
    int depth = (int16_t)rd16(g_mem, SCREENS + SCREEN_DEPTH), copies = 0;
    for (int i = 0; i <= depth && i < 64; i++) {
        uint32_t node = rd32(g_mem, SCREENS + SCREEN_NODES + SCREEN_STRIDE * (uint32_t)i);
        uint32_t t = node ? rd32(g_mem, node + SLOT0) : 0;
        if (!t || rd32(g_mem, t + SESSION_CLUB) != club) continue;
        for (uint32_t e = 0; e < SESSION_ENTRIES; e++)
            if (rd32(g_mem, t + 5 * e) == staff) { wr8(g_mem, t + 5 * e + 4, (uint8_t)k); copies++; }
    }
    (void)manager;
    fprintf(stderr, "recomp: player actions: staff %u to schedule %d%s\n", rd32(g_mem, staff), k,
            copies ? " (and the open Training screen)" : "");
}

/* --- The menu --- */

int player_actions_list(uint32_t staff, uint32_t manager, const char **label, uint32_t *data, int max)
{
    static char pick_text[32], train_text[48];
    uint32_t club = options_bool(OPT_PLAYER_ACTIONS) ? own_club(staff, manager) : 0;
    if (!club || max < 5) return 0;
    uint32_t rec = record(club);
    int n = 0, slot = rec ? slot_of(rec, staff) : -1, role;
    uint16_t mask;
    int best = picker_place(club, staff, -1, &mask, &role);
    if (best >= 0 && best != slot) {
        snprintf(pick_text, sizeof pick_text, "Pick at %s", place_label(mask));
        label[n] = pick_text;
        data[n++] = ACT_PICK;
    }
    if (rec && slot >= 0 && slot < SLOTS) {
        int32_t id = (int32_t)rd32(g_mem, staff);
        if (!is_taker(rec, id, 0, 1)) { label[n] = "Take free kicks"; data[n++] = ACT_FREE_KICKS; }
        if (!is_taker(rec, id, 2, 3)) { label[n] = "Take corners"; data[n++] = ACT_CORNERS; }
        if (rd8(g_mem, rec + PENS) != slot) { label[n] = "Take penalties first"; data[n++] = ACT_PENALTIES; }
    }
    char name[16];
    int now, k = advised(club, staff, manager, &now, name, sizeof name);
    if (k >= 0 && k != now) {
        snprintf(train_text, sizeof train_text, "Train on %s", name);
        label[n] = train_text;
        data[n++] = ACT_TRAINING + (uint32_t)k;
    }
    return n;
}

void player_actions_run(uint32_t staff, uint32_t manager, uint32_t act)
{
    uint32_t club = own_club(staff, manager);
    if (!club) return;
    if (act == ACT_PICK) pick(club, staff);
    else if (act >= ACT_FREE_KICKS && act <= ACT_PENALTIES) set_piece(club, staff, (int)act);
    else if (act >= ACT_TRAINING && act < ACT_TRAINING + SCHEDULES) train(club, staff, manager, (int)(act - ACT_TRAINING));
}
