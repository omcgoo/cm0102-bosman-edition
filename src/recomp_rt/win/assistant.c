/* The Assistant drop-down of the squad screen (#12). */
#include "win.h"
#include "options.h"

#include <stdio.h>

extern const uint32_t rt_site_squad_clear, rt_site_squad_filter;

#define SCREENS 0xb74450u        /* the screen stack: this of 0x8040a0 and 0x7ff010 */
#define NODE_SLOT 0x7ff010u      /* thiscall (slot): the value of a slot of the current screen node */
#define AREA_CREATE 0x55fba0u    /* thiscall on a Display, 11 args: the popup area, as for Filter */
#define WIDGET_CREATE 0x55f990u  /* thiscall on a Display, 18 args: one item of a popup */
#define DISPLAYS 0xb74c4cu       /* the Display of a player slot, 0x300 bytes apart */
#define PLAYER_SLOT 0xb77c7au    /* s16: the player slot that has the turn */
#define WIDGET_ID 0xba966u       /* Display + this + w * 0x18c: the id of widget w */
#define WIDGET_SIZE 0x18cu
#define POPUP_COLOUR 0xae31aau   /* u16 colour globals that the Filter items use (0x458b45, 0x458bb6) */
#define ITEM_HIGHLIGHT 0xaebdecu
#define ITEM_TEXT 0xaebdeau
#define CLEAR_ID 0x25u           /* the Clear Squad button and its handler (0x4680bd) */
#define PICK_ID 0x60u            /* the pick items; the squad tab does not use this id */
#define PENALTY_VIEW 0x800u      /* node slot 7: the Penalty Takers view */
#define REBUILD 0xfffffff5u      /* -0xb: the screen loop builds the screen again (0x7fd3a9) */
#define NEW_SCREEN 0xfffffffcu   /* -4: build the screen on top, after a push (as the start screen menu) */
#define VIEWS_KIND 4u            /* the data of the Team views item (views.c) */
#define CELL_BUTTON 0x8040a0u    /* the cell button create, for the Assistant button of another club */
#define BUTTON_COLOUR 0xae317eu  /* u16 colours of the Clear Squad button (0x458ad0) */
#define BUTTON_TEXT 0xae3184u
#define PLAYER_MANAGER 0xb74c26u /* the manager of a player slot, 0x300 bytes apart */
#define NAME_LINK 0x7d7u         /* the id of a name's link, its data the staff record */
#define PLAYER_ACTION_ID 0x7d85u /* the player actions (player_actions.c), data the action */
#define SQUAD_BUILD 0x454900u    /* the build of the squad screen */

static uint32_t call_this(uint32_t fn, uint32_t self, int n, const uint32_t *args)
{
    Cpu saved = cpu;
    cpu.ecx = self;
    uint32_t r = rt_callback(fn, n, args);
    cpu = saved;
    return r;
}

static uint32_t node_slot(int n)
{
    uint32_t a[1] = {(uint32_t)n};
    return call_this(NODE_SLOT, SCREENS, 1, a);
}

static uint32_t display(void)
{
    return rd32(g_mem, DISPLAYS + (uint32_t)(int32_t)(int16_t)rd16(g_mem, PLAYER_SLOT) * 0x300u);
}

/* The texts live on the game's heap: the widget create copies them (0x458a96, 0x458ad5). */
static uint32_t text(int i)
{
    static const char *const texts[] = {"Assistant", "Pick best team", "Pick most match-fit team",
                                        "Pick under-21 team", "Clear squad", "Undo clear", "Team views",
                                        "Pick best for tactic"};
    enum { TEXTS = sizeof texts / sizeof texts[0] };
    static uint32_t at[TEXTS];
    if (!at[0])
        for (int k = 0; k < TEXTS; k++) at[k] = rt_alloc_str(texts[k]);
    return at[i];
}

/* --- The player actions of a right-click on a name of your squad list (option player_actions) ---
 * The right-click presses the name as a click would (user32.c); the squad input then builds the screen again instead
 * of opening the profile, the build adds the player's actions to the Assistant drop-down, and user32.c opens it. */
static uint32_t actions_wanted;  /* the staff of the name that the right-click pressed */
static uint32_t actions_staff;   /* the staff of the actions in the drop-down */
static int actions_build;        /* the next build adds them */
static int actions_shown = -1;   /* the Assistant button of that build, for user32.c */

static uint32_t manager(void)
{
    return rd32(g_mem, PLAYER_MANAGER + (uint32_t)(int32_t)(int16_t)rd16(g_mem, PLAYER_SLOT) * 0x300u);
}

int assistant_actions_for(uint32_t staff)
{
    actions_wanted = 0;
    actions_shown = -1;
    if (!staff || waits_polled_build() != SQUAD_BUILD || !options_bool(OPT_PLAYER_ACTIONS)) return 0;
    actions_wanted = staff;     /* the squad input decides, with the game's own manager and club */
    return 1;
}

int assistant_actions_button(int *x, int *y)
{
    if (actions_shown < 0 || waits_polled_build() != SQUAD_BUILD) return 0;
    uint32_t w = keys_display + WIDGET_ID - 8 + (uint32_t)actions_shown * WIDGET_SIZE;   /* the display that polled */
    *x = ((int32_t)rd32(g_mem, w + 0x10) + (int32_t)rd32(g_mem, w + 0x18)) / 2;
    *y = ((int32_t)rd32(g_mem, w + 0x14) + (int32_t)rd32(g_mem, w + 0x1c)) / 2;
    actions_shown = -1;
    return 1;
}

static void popup_item(uint32_t popup, uint32_t t, uint32_t id, uint32_t data);
static int zone_always(void) { return 1; }

/* A text of the heap for an item: the widget create copies it. */
static uint32_t scratch_text(const char *s)
{
    static uint32_t at;
    if (!at) {
        int (*was)(void) = rt_heap_zone;
        rt_heap_zone = zone_always;
        at = rt_alloc_zero(128);
        rt_heap_zone = was;
    }
    win_put_str(at, s, 120);
    return at;
}

static void add_actions(uint32_t popup)
{
    const char *label[8];
    uint32_t data[8];
    int k = player_actions_list(actions_staff, manager(), label, data, 8);
    uint32_t common = rd32(g_mem, actions_staff + 0xc), second = rd32(g_mem, actions_staff + 0x8);
    const char *name = common && g_mem[common] ? (const char *)(g_mem + common)
                     : second ? (const char *)(g_mem + second) : "";
    for (int i = 0; i < k; i++) {
        char t[96];
        snprintf(t, sizeof t, "%s: %s", name, label[i]);
        popup_item(popup, scratch_text(t), PLAYER_ACTION_ID, data[i]);
    }
}

void o_008040a0(void);
void o_004671f0(void);
void foreign_cell_button(void);
void search_marks_cell_button(void);
void side_bar_cell_before(void);
void table_places_cell_before(int nargs);
uint32_t star_players_before(void);
void star_players_made(int widget, uint32_t person);

/* One item of a popup: an id and its data, as the Filter items (0x458b45, 0x458bb6). */
static void popup_item(uint32_t popup, uint32_t t, uint32_t id, uint32_t data)
{
    uint32_t w[18] = {2, 0, 0, 0, 0, 0, 0, 0x10, rd16(g_mem, POPUP_COLOUR), rd16(g_mem, ITEM_HIGHLIGHT), 1, 1,
                      rd16(g_mem, ITEM_TEXT), t, 0, id, data, popup};
    call_this(WIDGET_CREATE, display(), 18, w);
}

/* The popup of the button: an area as for Filter. */
static uint32_t popup_of(uint32_t button)
{
    uint32_t a[11] = {0, 0, 0, 0, 0, 0, 0, 0, 0x130, rd16(g_mem, POPUP_COLOUR), button};
    return (uint32_t)(int32_t)(int16_t)call_this(AREA_CREATE, display(), 11, a);
}

static int clear_made;  /* the squad list made its Clear Squad button in this build */

/* The cell button create, thiscall on 0xb74450, 11 args: (area, column, row, style, colour, text_flags, font,
 * text_colour, text, id, data); ret 0x2c, the widget index in ax. */
RT_WRAP(008040a0, cell_button)
{
    table_places_cell_before(11);   /* the position cell of a league table (table_places.c) */
    search_marks_cell_button(); /* the names of the player search (search_marks.c) */
    side_bar_cell_before();     /* the side bar font (side_bar.c) */
    foreign_cell_button();      /* the squad list's names (foreign.c) */
    uint32_t site = rd32(g_mem, cpu.esp);
    if (site == rt_site_squad_filter) {
        int other = !clear_made;
        clear_made = 0;
        text(0);    /* the same heap blocks with squad_views on and off (see text) */
        if (other && options_bool(OPT_SQUAD_VIEWS) && !(node_slot(7) & PENALTY_VIEW)) {
            uint32_t b[11] = {rt_arg(0), 0, 0, 0x30, rd16(g_mem, BUTTON_COLOUR), 0xc, 1, rd16(g_mem, BUTTON_TEXT),
                              text(0), 0, 0};
            uint32_t button = (uint32_t)(int32_t)(int16_t)call_this(CELL_BUTTON, SCREENS, 11, b);
            popup_item(popup_of(button), text(6), PICK_ID, VIEWS_KIND);
        }
        o_008040a0();
        return;
    }
    if (site != rt_site_squad_clear || rt_arg(9) != CLEAR_ID || (node_slot(7) & PENALTY_VIEW)) {
        if (site == rt_site_squad_clear) clear_made = 1;
        uint32_t star = star_players_before();     /* the staff record of a name that gets a star (star_players.c) */
        o_008040a0();
        if (star && !rt_unwinding) star_players_made((int16_t)cpu.eax, star);
        return;
    }
    clear_made = 1;
    uint32_t undo = rt_arg(10);
    wr32(g_mem, cpu.esp + 4 + 4 * 8, text(0));
    wr32(g_mem, cpu.esp + 4 + 4 * 9, 0);         /* id 0: the button only opens its popup (0x560490) */
    o_008040a0();
    uint32_t button = (uint32_t)(int32_t)(int16_t)cpu.eax;
    uint32_t popup = popup_of(button);
    for (int i = 1; i <= 3; i++) popup_item(popup, text(i), PICK_ID, (uint32_t)i);
    if (options_bool(OPT_PICK_FOR_TACTIC)) popup_item(popup, text(7), PICK_ID, PICK_FOR_TACTIC);
    popup_item(popup, text(undo ? 5 : 4), CLEAR_ID, undo);
    saved_teams_items(popup, node_slot(0), node_slot(1));    /* saved_teams = on (saved_teams.c, issue 67) */
    if (options_bool(OPT_SQUAD_VIEWS)) popup_item(popup, text(6), PICK_ID, VIEWS_KIND);
    if (actions_build && actions_staff) {
        add_actions(popup);
        actions_shown = (int)(int16_t)button;
    }
    actions_build = 0;
    cpu.eax = button;
}

/* The input of the club screens, cdecl (s16 widget). A pick item runs the picker. */
RT_WRAP(004671f0, squad_input)
{
    int16_t w = (int16_t)rt_arg(0);
    if (w >= 0 && actions_wanted) {
        uint32_t at = display() + WIDGET_ID + (uint32_t)w * WIDGET_SIZE;
        const char *label[8];
        uint32_t data[8];
        int name = (uint16_t)rd32(g_mem, at) == NAME_LINK && rd32(g_mem, at + 0x40) == actions_wanted &&
                   player_actions_list(actions_wanted, manager(), label, data, 8) > 0;
        if (name) {
            actions_staff = actions_wanted;
            actions_build = 1;
        }
        actions_wanted = 0;
        if (name) {
            fprintf(stderr, "recomp: player actions: the squad screen again, with the actions\n");
            rt_ret_cdecl(REBUILD);
            return;
        }
    }
    if (w >= 0 && (uint16_t)rd32(g_mem, display() + WIDGET_ID + (uint32_t)w * WIDGET_SIZE) == PLAYER_ACTION_ID) {
        player_actions_run(actions_staff, manager(),
                           rd32(g_mem, display() + WIDGET_ID + (uint32_t)w * WIDGET_SIZE + 0x40));
        rt_ret_cdecl(REBUILD);
        return;
    }
    if (w < 0 || node_slot(4) != 1) {
        o_004671f0();
        return;
    }
    uint32_t at = display() + WIDGET_ID + (uint32_t)w * WIDGET_SIZE;
    if ((uint16_t)rd32(g_mem, at) == TEAMS_ID && options_bool(OPT_SAVED_TEAMS)) {
        uint32_t r = saved_teams_clicked(rd32(g_mem, at + 0x40), node_slot(0), node_slot(1), 0);
        if (rt_unwinding) return;
        rt_ret_cdecl(r);
        return;
    }
    if ((int16_t)rd32(g_mem, at) != (int16_t)PICK_ID) {
        o_004671f0();
        return;
    }
    int kind = (int)rd32(g_mem, at + 0x40);
    uint32_t club = node_slot(0), team = node_slot(1);
    if (kind == VIEWS_KIND) {
        views_open(club, team);
        rt_ret_cdecl(NEW_SCREEN);
        return;
    }
    int n = picker_pick(club, team, kind);
    fprintf(stderr, "recomp: assistant picked %d players (kind %d) for club %#x team %u\n", n, kind, club, team);
    rt_ret_cdecl(REBUILD);
}
