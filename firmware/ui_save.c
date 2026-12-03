/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p SAVE: the destination, the name and the write (interaction.md, SAVE). */
#include "ui_save.h"

/* ---- SAVE's destination: where it writes, the patch's user slots or the pattern's slots. The flow below
 * (the name, the questions, the wait for silence, the banners) asks its destination for what differs
 * and never which of the two it has. ---- */
typedef struct {
    uint32_t slots;                             /* its slots: 0..slots-1 */
    uint32_t draft;                             /* its bit in save_draft_prog, beside the slot */
    const char *word;                           /* after SAVED and DELETED: "", " PATTERN" */
    const char *what;                           /* in SAVE's header: PATCH, PATTERN */
    /* SAVE opens: what it saves, its name (STORE_NAME_LEN + 1 chars) into name; -> the slot SAVE starts on */
    uint32_t (*open)(play *p, char *name);
    uint32_t (*current)(const play *p);         /* the slot what SAVE saves plays from */
    uint32_t (*edited)(const play *p);          /* "+ EDITS": it differs from that slot's */
    /* slot s holds one: 1, and into name (or NULL) its name, when the slot reads (else name as it was);
     * 0: none, name as it was */
    int (*used)(const play *p, uint32_t s, char *name);
    char *(*label)(uint32_t slot, char *s);     /* slot as SAVE names it into s; -> past it */
    void (*take)(const play *p, const char *name);   /* the confirming tap: the snapshot, under name */
    int (*write)(play *p, uint32_t s);          /* the snapshot into slot s: 0, or not 0 (failed) */
    int (*erase)(play *p, uint32_t s);          /* slot s emptied (#303): 0, or not 0 (failed) */
} destination;

/* -- the patch's: user slots A11..B48. What plays is asked each time (a program change in SAVE counts).
 * (play_prog, play_edited and play_delete go in the table through one-line functions of this file: on the
 * host at -O2, the address of another file's function makes the object reference _GLOBAL_OFFSET_TABLE_,
 * which tools/check-engine.sh does not allow. The device's object has no such table.) -- */

static store_patch snap;                        /* the patch a confirming tap took (main loop) */

static uint32_t current_patch(const play *p)
{
    return play_prog(p);
}

static uint32_t edited_patch(const play *p)
{
    return play_edited(p);
}

static int used_patch(const play *p, uint32_t s, char *name)
{
    static store_patch there;                   /* main loop */
    uint32_t i;
    if (!p->lib || !store_slot_used(p->lib, s))
        return 0;
    if (name && store_slot_read(p->lib, s, &there) == 0)
        for (i = 0; i <= STORE_NAME_LEN; i++)
            name[i] = there.name[i];
    return 1;
}

/* the slot it came from; a P patch (never a destination): the first empty user slot, or with none A11 */
static uint32_t open_patch(play *p, char *name)
{
    uint32_t s = play_prog(p);
    play_prog_name(p, name);
    if (s < PLAY_PROG_P)
        return s;
    for (s = 0; s < STORE_USER_SLOTS && used_patch(p, s, NULL); s++)
        ;
    return s < STORE_USER_SLOTS ? s : 0u;
}

/* a patch's A23 / B12 (ui_prog_number) */
static char *label_patch(uint32_t slot, char *s)
{
    ui_prog_number(slot, s);
    return s + (s[2] ? 3 : 2);                  /* "A23": 3 (2 is "P5", never a destination; a scan here is
                                                   strlen to clang) */
}

/* the edit buffer, under name */
static void take_patch(const play *p, const char *name)
{
    play_snapshot(p, name, &snap);
}

static int write_patch(play *p, uint32_t s)
{
    return play_save(p, s, &snap);
}

static int erase_patch(play *p, uint32_t s)
{
    return play_delete(p, s);
}

/* -- the pattern's: slots 11..88. The pattern is the one SAVE opened on: its slot and edited are as that
 * look saw them (Eric on #324: a takeover while SAVE is open doesn't change what it saves) -- */

static seq_pattern psnap;                       /* the pattern, as SAVE opened on it (main loop) */
static pattern_seen psnap_seen;                 /* its slot, name and edited, from the same look */
static uint32_t psnap_token;                    /* pattern_snapshot's: a takeover since keeps what runs */
static char psnap_name[STORE_NAME_LEN + 1u];    /* the name a confirming tap gave it */

/* the pattern, its slot, name and edited: one look; the slot is the one playing (always one: 11..88) */
static uint32_t open_pattern(play *p, char *name)
{
    uint32_t i;
    psnap_token = pattern_snapshot(play_patterns(p), &psnap, &psnap_seen);
    for (i = 0; i <= STORE_NAME_LEN; i++)
        name[i] = psnap_seen.name[i];
    return psnap_seen.running;
}

static uint32_t current_pattern(const play *p)
{
    (void)p;
    return psnap_seen.running;
}

static uint32_t edited_pattern(const play *p)
{
    (void)p;
    return psnap_seen.edited;
}

static int used_pattern(const play *p, uint32_t s, char *name)
{
    static seq_pattern pat;                     /* main loop */
    if (!p->plib || !pat_slot_used(p->plib, s))
        return 0;
    if (name)
        (void)pat_slot_read(p->plib, s, &pat, name);
    return 1;
}

/* a pattern's 23 */
static char *label_pattern(uint32_t slot, char *s)
{
    *s++ = (char)('1' + slot / 8u % 8u);
    *s++ = (char)('1' + slot % 8u);
    *s = 0;
    return s;
}

/* the name only: the pattern is the one SAVE opened on */
static void take_pattern(const play *p, const char *name)
{
    uint32_t i;
    (void)p;
    for (i = 0; i <= STORE_NAME_LEN; i++)
        psnap_name[i] = name[i];
}

static int write_pattern(play *p, uint32_t s)
{
    return pattern_save(play_patterns(p), s, &psnap, psnap_name, psnap_token);
}

static int erase_pattern(play *p, uint32_t s)
{
    if (pattern_delete(play_patterns(p), s) != 0)
        return -1;
    if (s == psnap_seen.running)                /* its own slot: + EDITS against EMPTY */
        psnap_seen.edited = !seq_pattern_is_empty(&psnap);
    return 0;
}

static const destination TO_PATCH = {
    .slots = STORE_USER_SLOTS, .draft = 0u, .word = "", .what = "PATCH",
    .open = open_patch, .current = current_patch, .edited = edited_patch, .used = used_patch,
    .label = label_patch, .take = take_patch, .write = write_patch, .erase = erase_patch
};
static const destination TO_PATTERN = {
    .slots = PAT_SLOTS, .draft = UI_SAVE_PATTERN_DRAFT, .word = " PATTERN", .what = "PATTERN",
    .open = open_pattern, .current = current_pattern, .edited = edited_pattern, .used = used_pattern,
    .label = label_pattern, .take = take_pattern, .write = write_pattern, .erase = erase_pattern
};

/* ---- the flow ---- */

/* the destination SAVE opened for: the one place that asks which */
static const destination *save_to(const ui *u)
{
    return u->save_pattern ? &TO_PATTERN : &TO_PATCH;
}

/* the slot playing: the patch's, or the pattern's SAVE opened on */
static uint32_t current(const ui *u)
{
    return save_to(u)->current(u->p);
}

/* the draft's key for the slot playing (a pattern's has UI_SAVE_PATTERN_DRAFT on) */
static uint32_t draft_key(const ui *u)
{
    return current(u) | save_to(u)->draft;
}

/* whether SAVE's slot s (a user slot, or a pattern slot: the destination's) holds something, and with
 * name (STORE_NAME_LEN + 1 chars, or NULL) its name; "" when empty */
static int slot_used(const ui *u, uint32_t s, char *name)
{
    if (name)
        name[0] = 0;
    return save_to(u)->used(u->p, s, name);
}

/* what SAVE writes is edited: the patch's edit buffer, or the pattern */
static uint32_t edited(const ui *u)
{
    return save_to(u)->edited(u->p);
}

void ui_save_open(ui *u, uint32_t ms)
{
    uint32_t s;
    u->save_open_ms = ms;
    u->save_from = u->state;
    u->save_pattern = u->state == UI_SEQ;       /* SEQ view's SAVE is the pattern's (save_to) */
    u->save_dest = save_to(u)->open(u->p, u->save_name);
    if (u->save_draft_prog == draft_key(u))     /* a canceled SAVE of this patch (pattern): its name again */
        for (s = 0; s <= STORE_NAME_LEN; s++)
            u->save_name[s] = u->save_draft[s];
    for (s = 0; s < STORE_NAME_LEN; s++)        /* all 12 places editable: spaces past the end */
        if (!u->save_name[s])
            u->save_name[s] = ' ';
    u->save_name[STORE_NAME_LEN] = 0;
    u->save_cursor = 0;
    u->save_step = UI_SAVE_EDITING;
    u->state = UI_SAVE;
    u->dirty |= UI_D_FULL;
}

/* the characters a name takes (interaction.md, SAVE: KNOB1) */
static const char CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
#define N_CHARS (sizeof CHARS - 1u)

/* what into u->save_msg, as the banner: "SAVE FAILED"; with at, the destination after it: "SAVED A23",
 * "SAVED PATTERN 23" */
static void say(ui *u, const char *what, uint32_t at, uint32_t ms)
{
    const destination *d = save_to(u);
    char *s = u->save_msg;
    const char *w = d->word;
    while (*what)
        *s++ = *what++;
    if (at) {
        while (*w)
            *s++ = *w++;
        *s++ = ' ';
        (void)d->label(u->save_dest, s);
    } else {
        *s = 0;
    }
    u->banner = u->save_msg;
    u->banner_ms = ms;
    u->dirty |= UI_D_FOOT;
}

/* "REPLACE 23 NAME?" (or, `what` "DELETE ", "DELETE 23 NAME?") into u->save_msg: the screen asks it, at
 * step `step` */
static void ask(ui *u, const char *what, uint32_t step)
{
    char there[STORE_NAME_LEN + 1u];
    const char *w = what;
    char *s = u->save_msg;
    uint32_t i;
    while (*w)                                  /* (no PATTERN: SEQ's SAVE says it, and 30 characters fit) */
        *s++ = *w++;
    s = save_to(u)->label(u->save_dest, s);
    (void)slot_used(u, u->save_dest, there);
    if (there[0])                               /* no name: no gap before the "?" (#418) */
        *s++ = ' ';
    for (i = 0; i < STORE_NAME_LEN && there[i]; i++)
        *s++ = there[i];
    *s++ = '?';
    *s = 0;
    u->save_step = step;
    u->dirty |= UI_D_ALL & ~UI_D_FULL;
}

static void replace_prompt(ui *u)
{
    ask(u, "REPLACE ", UI_SAVE_CONFIRM);
}

/* the destination's snapshot, under the name with its trailing spaces trimmed */
static void take_snapshot(ui *u)
{
    char name[STORE_NAME_LEN + 1u];
    int32_t i;
    for (i = 0; i <= (int32_t)STORE_NAME_LEN; i++)
        name[i] = u->save_name[i];
    for (i = (int32_t)STORE_NAME_LEN - 1; i >= 0 && name[i] == ' '; i--)
        name[i] = 0;
    save_to(u)->take(u->p, name);
}

/* writes the snapshot to its slot (or empties the slot) and says how it went */
static void write_slot(ui *u, uint32_t ms)
{
    const destination *d = save_to(u);
    u->save_waiting = 0;
    u->save_home_armed = 0;
    if (u->save_delete) {                       /* a delete (#303) */
        u->save_delete = 0;
        if (d->erase(u->p, u->save_dest) == 0)
            say(u, "DELETED", 1, ms);
        else
            say(u, "DELETE FAILED", 0, ms);
        return;
    }
    if (d->write(u->p, u->save_dest) == 0) {
        u->save_draft_prog = UI_SAVE_NO_DRAFT;  /* written: no draft to offer */
        say(u, "SAVED", 1, ms);
    } else
        say(u, "SAVE FAILED", 0, ms);
}

/* the longest wait message, with its NUL, fits save_wait_msg (Codex P3 on #314: a longer verb would
 * overflow it) */
#define WAIT_SAVING "SAVING "
#define WAIT_DELETING "DELETING "
#define WAIT_WHEN " WHEN SILENT"
typedef char ui_require_wait_msg_fits[sizeof WAIT_DELETING "A23" WAIT_WHEN <= sizeof ((ui *)0)->save_wait_msg &&
                                      sizeof WAIT_SAVING "A23" WAIT_WHEN <= sizeof ((ui *)0)->save_wait_msg ? 1 : -1];

/* "SAVING 23 WHEN SILENT" (or DELETING) into u->save_wait_msg: the verbs are SAVING and DELETING only */
static void wait_msg(ui *u, const char *what)
{
    char *w = u->save_wait_msg;
    const char *t = what;
    while (*t)
        *w++ = *t++;
    w = save_to(u)->label(u->save_dest, w);
    for (t = WAIT_WHEN; *t; )
        *w++ = *t++;
    *w = 0;
}

static const char HOLD[] = "HOLD SAVE: NOW";
static const char HOME_AGAIN[] = "HOME AGAIN TO CANCEL SAVE";
static const char HOME_AGAIN_DELETE[] = "HOME AGAIN TO CANCEL DELETE";   /* a waiting delete's (#303) */

void ui_save_home(ui *u, uint32_t ms)
{
    if (u->save_home_armed && ms - u->save_home_ms < UI_BANNER_MS) {
        say(u, u->save_delete ? "DELETE CANCELED" : "SAVE CANCELED", 0, ms);
        u->save_waiting = 0;
        u->save_delete = 0;                     /* (a waiting delete too, #303) */
        u->save_home_armed = 0;
        return;
    }
    u->save_home_armed = 1;                     /* the first tap only asks */
    u->save_home_ms = ms;
    u->banner = u->save_delete ? HOME_AGAIN_DELETE : HOME_AGAIN;
    u->banner_ms = ms;
    u->dirty |= UI_D_FOOT;
}

void ui_save_tick(ui *u, uint32_t ms)
{
    const char *b;
    if (!u->save_waiting)
        return;
    if (play_silent(u->p) ||
        (u->held >> UI_BTN_SAVE & 1u && ms - u->down_ms[UI_BTN_SAVE] >= UI_FORCE_MS)) {
        write_slot(u, ms);                      /* silent, or forced: SAVE held (the sound stalls) */
        return;
    }
    if (!(!*u->banner || u->banner == u->save_wait_msg || u->banner == HOLD ||
          ms - u->banner_ms >= UI_BANNER_MS))
        return;                                 /* another banner shows first */
    b = (ms - u->save_wait_ms) / UI_BANNER_MS & 1u ? HOLD : u->save_wait_msg;   /* by turns */
    if (b != u->banner)
        u->dirty |= UI_D_FOOT;
    u->banner = b;
    u->banner_ms = ms;
}

/* the slots SAVE's destination goes through: the patches' 96, or the patterns' 64 */
static uint32_t dest_slots(const ui *u) { return save_to(u)->slots; }

void ui_save_event(ui *u, uint32_t ev, int32_t arg, uint32_t ms)
{
    uint32_t id = ev & 0xFFu;
    uint32_t tap = (ev & 0xFF000000u) == UI_EV_BTN_UP && id < UI_BUTTONS &&
                   ms - u->down_ms[id] < UI_TAP_MS;
    if (ev == (UI_EV_ENC | UI_ENC_PRESETS) && arg) {   /* the destination: a user slot, wrapping */
        int32_t clicks = arg >= 3 || arg <= -3 ? (arg > 0 ? 8 : -8) : arg;   /* fast: a row, 11 to 21 */
        u->save_dest = (uint32_t)((int32_t)u->save_dest + clicks + (int32_t)dest_slots(u)) % dest_slots(u);
        u->save_step = UI_SAVE_EDITING;
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
    }
    if (ev == (UI_EV_ENC | UI_ENC_ALGORITHM) && arg) {   /* the next (previous) empty slot, a click */
        int32_t way = arg > 0 ? 1 : -1, clicks = arg;
        uint32_t q = u->save_dest, n;
        for (; clicks; clicks -= way) {
            for (n = 0; n < dest_slots(u); n++) {
                q = (q + (way > 0 ? 1u : dest_slots(u) - 1u)) % dest_slots(u);
                if (!slot_used(u, q, NULL))
                    break;
            }
            if (n == dest_slots(u))             /* every slot used: stay */
                return;
            u->save_dest = q;
        }
        u->save_step = UI_SAVE_EDITING;
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
    }
    if (ev == (UI_EV_ENC | UI_ENC_SELECT) || ev == (UI_EV_ENC | UI_ENC_KNOB2)) {   /* the cursor, clamped */
        int32_t c = (int32_t)u->save_cursor + arg;
        u->save_cursor = c < 0 ? 0u : c > (int32_t)STORE_NAME_LEN - 1 ? STORE_NAME_LEN - 1u : (uint32_t)c;
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
    } else if (ev == (UI_EV_ENC | UI_ENC_KNOB1)) {   /* the character at the cursor */
        char *c = &u->save_name[u->save_cursor];
        uint32_t i;
        for (i = 0; i < N_CHARS && CHARS[i] != *c; i++)
            ;
        if (i == N_CHARS)                       /* one SAVE can't type ('.' in E. BASS): from space */
            i = 0;
        *c = CHARS[(uint32_t)((int32_t)i + arg % (int32_t)N_CHARS + (int32_t)N_CHARS) % N_CHARS];
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
    } else if (ev == (UI_EV_ENC | UI_ENC_KNOB3) && arg) {   /* a space inserted, or one deleted, a click */
        uint32_t i, n = (uint32_t)(arg < 0 ? -arg : arg);
        if (n > STORE_NAME_LEN - u->save_cursor)  /* (more is the same: all past the cursor) */
            n = STORE_NAME_LEN - u->save_cursor;
        for (; n; n--) {
            if (arg > 0) {
                for (i = STORE_NAME_LEN - 1u; i > u->save_cursor; i--)
                    u->save_name[i] = u->save_name[i - 1u];
                u->save_name[u->save_cursor] = ' ';
            } else {
                for (i = u->save_cursor; i < STORE_NAME_LEN - 1u; i++)
                    u->save_name[i] = u->save_name[i + 1u];
                u->save_name[STORE_NAME_LEN - 1u] = ' ';
            }
        }
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
    }
    if (ev == (UI_EV_BTN_UP | UI_BTN_HOME) && tap && u->save_step == UI_SAVE_DELETE) {   /* #303: the question only */
        u->save_step = UI_SAVE_EDITING;
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
        return;
    }
    if (ev == (UI_EV_BTN_UP | UI_BTN_HOME) && tap) {   /* canceled: nothing written, the name kept */
        uint32_t i;
        for (i = 0; i <= STORE_NAME_LEN; i++)
            u->save_draft[i] = u->save_name[i];
        u->save_draft_prog = draft_key(u);
        u->state = u->save_from;
        u->dirty |= UI_D_FULL;
        say(u, "SAVE CANCELED", 0, ms);
        return;
    }
    if (ev == (UI_EV_BTN_UP | UI_BTN_SEL) && tap && u->save_step == UI_SAVE_DELETE) {   /* the delete (#303) */
        u->save_step = UI_SAVE_EDITING;
        u->save_delete = 1;
        u->dirty |= UI_D_ALL & ~UI_D_FULL;
        if (play_silent(u->p)) {                /* now: SAVE stays, on the slot now EMPTY */
            write_slot(u, ms);
            return;
        }
        u->state = u->save_from;                /* or when silent, as a save waits */
        u->dirty |= UI_D_FULL;
        u->save_waiting = 1;
        u->save_wait_ms = ms;
        u->save_home_armed = 0;
        wait_msg(u, WAIT_DELETING);
        ui_save_tick(u, ms);
        return;
    }
    if (ev == (UI_EV_BTN_UP | UI_BTN_SEL) && ms - u->down_ms[UI_BTN_SEL] >= UI_DELETE_MS &&
        u->down_ms[UI_BTN_SEL] - u->save_open_ms < 0x80000000u &&   /* pressed in SAVE (wrap-safe) */
        slot_used(u, u->save_dest, NULL)) {   /* held, on a slot that holds one: ask (#303) */
        ask(u, "DELETE ", UI_SAVE_DELETE);
        return;
    }
    if (ev == (UI_EV_BTN_UP | UI_BTN_SAVE) && tap) {
        if (u->save_step != UI_SAVE_CONFIRM && u->save_dest != current(u) &&
            slot_used(u, u->save_dest, NULL)) {   /* another patch (pattern) is there: ask first */
            replace_prompt(u);
            return;
        }
        take_snapshot(u);                       /* what is written, whatever happens next */
        u->state = u->save_from;
        u->dirty |= UI_D_FULL;
        u->save_waiting = 1;
        u->save_wait_ms = ms;
        u->save_home_armed = 0;
        wait_msg(u, WAIT_SAVING);
        ui_save_tick(u, ms);                    /* silent now: written now */
    }
}

/* ---------------------------------------------------------------- what SAVE shows, a band at a time */
void ui_save_view_header(const ui *u, ui_save_header *h)
{
    h->chip = "SAVE";
    h->what = save_to(u)->what;
}

/* a slot as SAVE names it (label: "A23"; ui_prog_number's longest, P and a uint32_t's ten digits, for a
 * destination no key reaches), and EMPTY, fit the destination row's texts */
static const char EMPTY[] = "EMPTY";
typedef char ui_require_dest_texts_fit[sizeof "P4294967295" <= sizeof ((ui_save_dest *)0)->to &&
                                       sizeof EMPTY <= sizeof ((ui_save_dest *)0)->there ? 1 : -1];

void ui_save_view_dest(const ui *u, ui_save_dest *d)
{
    uint32_t i;
    d->label = "TO";
    d->edits = edited(u) ? "+ EDITS" : "";      /* a rename saves the edits too: say so */
    (void)save_to(u)->label(u->save_dest, d->to);   /* A23 / B12, a pattern's 23 */
    if (!slot_used(u, u->save_dest, d->there))  /* what is there now: its name, or EMPTY */
        for (i = 0; i < sizeof EMPTY; i++)
            d->there[i] = EMPTY[i];
}

void ui_save_view_name(const ui *u, ui_save_name *n)
{
    uint32_t i;
    for (i = 0; i <= STORE_NAME_LEN; i++)       /* (all 12 places, spaces past the end: ui_save_open) */
        n->cell[i] = u->save_name[i];
    n->cursor = (uint8_t)u->save_cursor;
}

void ui_save_view_lines(const ui *u, ui_save_lines *l)
{
    l->asking = u->save_step == UI_SAVE_CONFIRM || u->save_step == UI_SAVE_DELETE;
    if (l->asking) {                            /* the question (ask), what does it, and the ways out */
        l->line[0] = u->save_msg;
        l->line[1] = u->save_step == UI_SAVE_DELETE ? "SEL AGAIN TO DELETE" : "SAVE AGAIN TO REPLACE";
        l->line[2] = "HOME CANCELS";
        l->line[3] = "PRESETS: OTHER SLOT";
        return;
    }
    l->line[0] = "PRESETS SLOT  ALGO EMPTY";
    l->line[1] = "K1 LETTER  K2 CURSOR";
    l->line[2] = "K3 INSERT/DELETE";
    l->line[3] = "SAVE WRITES  HOME CANCELS";
}
