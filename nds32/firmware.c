/* NAM A2-Lite capture player, control-processor UI. The bank and the switching are in a2.c (nam.h).
 *
 * The sound is always one of 8 presets (1.6; the platform's, firmware.json "presets": 8): a capture or none, a cab IR
 * or none, and its own gate, EQ, input and output level (../params.h). Any change, on the pedal or from a computer,
 * goes into the preset playing and is saved 2 s later. Captures and IRs are only files in their banks. A preset is on
 * or off: the foot switch steps through the ones that are on; choosing a capture or an IR for one turns it on.
 *
 *   turn PARA     in the tabs: move PRESET -> NAM -> IR -> TONE and show that page; on a focused page: return to tabs
 *   push PARA     in the tabs: focus the displayed page's settings; on NAM/IR/PRESET: open its bank; in a bank: choose;
 *                 on TONE: BACK returns to tabs, a setting push toggles adjustment
 *   hold PARA     in the preset bank: turn the highlighted preset on or off
 *   foot switch   tap (on release): the next preset that is on; hold 0.5 s: bypass, with the tuner shown (OpenGP5
 *                 1.1), the guitar dry or muted (the BYPASS parameter); a press of either control ends it. In the
 *                 tuner, turn PARA: clockwise the guitar (THRU), anticlockwise muted (OpenGP5 1.2 fw_tuner_turn)
 *   volume knob   output level
 * A preset without a capture plays the guitar straight through its gate, IR, EQ and levels (a2.c): a tuner and gate
 * preset, or an IR for an amp elsewhere in the chain.
 *
 * Screen (160 x 80, yellow on near-black, the platform's sans font):
 *   header  PRESET / NAM / IR / TONE tabs (the active tab filled); temporary states show LOADING, NAMS, IRS,
 *           PRESETS, BYPASS or save status
 *   name    the capture's name (NAM), the IR's (CAB) or the preset's (PRESET: its own, else "Preset n"), large; a
 *           name wider than the screen slides to its end and back
 *   footer  the page's status; while switching, a progress bar. The PRESET page uses it for the capture and IR */
#include "gp5_firmware.h"
#include "gp5_params.h"
#include "gp5_fmt.h"
#include "gp5_font.h"
#include "fonts/sans_12.h"
#include "fonts/sans_16.h"
#include "fonts/sans_32.h"
#include "sans_36.h"                                /* the PRESET page's name (make_font.py, 36 px) */
#include "nam.h"

/* the platform's (gp5_params.c, not in its headers): a preset's record id; a preset record rewritten here */
unsigned gp5_preset_record_id(unsigned n);
int gp5_params_store_changed(uint32_t id);

#define EDIT_TICKS 1000u                             /* 10 s untouched: back */
#define VOLUME_TICKS 100u                            /* 1 s after the last knob change */
#define SAVE_TICKS 200u                              /* a change is saved into the preset 2 s after the last one */
#define W GP5_SCREEN_W
#define HEAD_H 16
#define NAME_Y HEAD_H
#define NAME_H 44
#define FOOT_Y (NAME_Y + NAME_H)
#define FOOT_H (GP5_SCREEN_H - FOOT_Y)
#define ROW_H 21
#define BROWSE_TICKS 500u                            /* 5 s */
#define LOADING_MIN 30u                              /* show "loading" at least 0.3 s */
#define PAUSE_TICKS 150u                             /* scrolling name: 1.5 s at each end */
#define SCROLL_TICKS_PER_PX 5u                       /* 20 px a second */
#define MARGIN 6
#define NP 8u                                        /* presets (firmware.json) */

typedef struct { uint8_t r, g, b; } rgb_t;
static const rgb_t BG = { 12, 11, 8 }, YELLOW = { 255, 199, 44 }, WHITE = { 255, 255, 255 }, BLACK = { 0, 0, 0 }, INK = { 244, 242, 236 }, DIM = { 144, 142, 134 },
                   GHOST = { 78, 76, 72 }, TRACK = { 40, 38, 34 }, ONYEL = { 28, 22, 4 },
                   GREEN = { 132, 236, 137 }, RED = { 244, 112, 96 };   /* yellow's chroma (OKLCH 0.165) */
static uint32_t rgb(rgb_t c) { return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b; }

/* ---- controls ---- */
static unsigned ticks, browsing, browse_until, loading_until, show_empty_until, volume_until;
static int cursor;
static unsigned save_due, editing, edit_row, adjusting, edit_until;
static unsigned page;                                /* 0 NAM, 1 CAB, 2 PRESET */
static unsigned active_tab = 1u, nav_focus = 1u;     /* PRESET, NAM, IR, TONE; start focused on NAM */
static unsigned blist;                               /* the list being browsed: 0 captures, 1 IRs (row 0: NONE in both), 2 presets */
static unsigned note_until;                          /* a message in the header ("P3 ON") */
static char note[12];
static int asked = -2;                               /* the slot last asked of a2.c (-1 none) */

/* ---- the preset playing's tone: its parameters ---- */
#define TN 6u                                        /* gate, bass, mid, treble, output, input */
#define LV_OUT0 24u
#define LV_IN0 24u
static const uint8_t tid[TN] = { GP5_P_GATE, GP5_P_BASS, GP5_P_MID, GP5_P_TREBLE, GP5_P_OUTPUT, GP5_P_INPUT };
static const uint8_t tmax[TN] = { NAM_GATE_MAX, NAM_EQ_MAX, NAM_EQ_MAX, NAM_EQ_MAX, 48, 36 };
static const uint8_t trow[TN] = { 5, 0, 1, 2, 3, 4 };   /* the TONE page's rows, in signal order: input .. output */
static void tone_get(uint8_t v[TN]) { for (unsigned i = 0; i < TN; i++) v[i] = (uint8_t)gp5_param(tid[i]); }
static void bypass_apply(void);
static void sound_apply(void)                        /* the gate, EQ and output level to the audio (INPUT: the platform sends it to the DSP) */
{
    bypass_apply();                                  /* (its input level is relative to the preset's) */
    nam_tone((uint8_t)gp5_param(GP5_P_GATE), (uint8_t)gp5_param(GP5_P_BASS), (uint8_t)gp5_param(GP5_P_MID), (uint8_t)gp5_param(GP5_P_TREBLE));
    nam_out_level((uint8_t)gp5_param(GP5_P_OUTPUT));
}
static void bypass_apply(void)                       /* the bypass sound's settings (1.6); its input relative to the preset's */
{
    nam_bypass_tone((uint8_t)gp5_param(GP5_P_BGATE), (uint8_t)gp5_param(GP5_P_BBASS), (uint8_t)gp5_param(GP5_P_BMID),
                    (uint8_t)gp5_param(GP5_P_BTREBLE), (uint8_t)gp5_param(GP5_P_BOUTPUT),
                    (int)gp5_param(GP5_P_BINPUT) - (int)gp5_param(GP5_P_INPUT));
}
static void save_soon(void) { save_due = ticks + SAVE_TICKS; if (!save_due) save_due = 1; }
static void tone_change(unsigned k, unsigned value)
{
    value = value > tmax[k] ? tmax[k] : value;
    if (gp5_param_set(tid[k], (int32_t)value)) { sound_apply(); save_soon(); }
}
static int slot_want(void) { int s = (int)gp5_param(GP5_P_SLOT) - 1; return nam_slot_ok(s) ? s : -1; }   /* (an empty slot: none, until a capture lands there) */
static int ir_want(void) { int i = (int)gp5_param(GP5_P_IR) - 1; return nam_ir_ok(i) ? i : -1; }
static unsigned page_tab(void) { return page == 2u ? 0u : page == 1u ? 2u : 1u; }
static void select_tab(unsigned tab)
{
    active_tab = tab;
    if (tab < 3u) page = tab == 0u ? 2u : tab == 1u ? 0u : 1u;
}
static void focus_tabs(void) { nav_focus = 1u; select_tab(page_tab()); }

/* ---- the presets: what each holds, read from its record (gp5_params.c's format) ---- */
#define REC_MAGIC 0x31565047u                        /* "GPV1" */
static struct { uint8_t on, slot, ir; } pin[NP];     /* slot / ir as the parameters (0 none) */
static uint16_t key_on, key_slot, key_ir;
static uint16_t key_of(const char *name)
{
    uint32_t h = 2166136261u;
    while (*name) { h ^= (uint8_t)*name++; h *= 16777619u; }
    return (uint16_t)(h ^ (h >> 16));
}
static uint32_t rec[32];                             /* one record: 20 bytes + 4 per pair */
static unsigned rec_read(unsigned n)                 /* its length, 0 when there is none */
{
    unsigned len = gp5_store_load(gp5_preset_record_id(n), rec, sizeof rec), np;
    if (len < 20u || rec[0] != REC_MAGIC) return 0;
    np = rec[4] >> 16;                               /* (bytes 18..19: the pair count) */
    return 20u + 4u * np <= len && np <= 26u ? 20u + 4u * np : 0;
}
static int rec_get(unsigned len, uint16_t key, int dflt)
{
    for (unsigned i = 20u; i + 4u <= len; i += 4u) {
        uint32_t w = rec[i / 4u];
        if ((w & 0xFFFFu) == key) return (int16_t)(w >> 16);
    }
    return dflt;
}
static void preset_scan(unsigned n)
{
    unsigned len = n < NP ? rec_read(n) : 0;
    if (n >= NP) return;
    if (!len) { pin[n].on = pin[n].slot = pin[n].ir = 0; return; }
    pin[n].on = rec_get(len, key_on, 1) != 0;        /* (no On: saved before 1.6, when every saved preset was in the round) */
    pin[n].slot = (uint8_t)rec_get(len, key_slot, 0); pin[n].ir = (uint8_t)rec_get(len, key_ir, 0);
}
static void presets_scan(void) { for (unsigned n = 0; n < NP; n++) preset_scan(n); }
static int pcur(void) { int c = gp5_preset_current(); return c < 0 || c >= (int)NP ? 0 : c; }
/* A preset that is not playing turned on or off: its record changed here (one with none yet: a blank one, on) */
static void preset_set_on(unsigned n, int on)
{
    unsigned len = rec_read(n), i, k;
    if (!len) {                                      /* blank: every preset parameter at its default */
        uint8_t *b = (uint8_t *)rec;
        for (i = 0; i < 20u; i++) b[i] = 0;
        rec[0] = REC_MAGIC; len = 20u;
        for (k = 0; k < GP5_NPARAMS; k++)
            if (gp5_param_table[k].flags & GP5_P_PRESET) { rec[len / 4u] = key_of(gp5_param_table[k].name) | (uint32_t)(uint16_t)gp5_param_table[k].def << 16; len += 4u; }
    }
    for (i = 20u; i < len; i += 4u) if ((rec[i / 4u] & 0xFFFFu) == key_on) break;
    if (i >= len) { if (len >= sizeof rec) return; len += 4u; }   /* (saved before 1.6: the pair added) */
    rec[i / 4u] = key_on | (uint32_t)(on ? 1u : 0u) << 16;
    rec[4] = (rec[4] & 0xFFFFu) | (uint32_t)((len - 20u) / 4u) << 16;
    if (!gp5_store_save(gp5_preset_record_id(n), rec, len)) gp5_params_store_changed(gp5_preset_record_id(n));
    preset_scan(n);
}
static void set_on(int on)                           /* the preset playing */
{
    if (gp5_param_set(GP5_P_ON, on)) { pin[pcur()].on = (uint8_t)(on != 0); save_soon(); }
}
/* a preset's name: its own, else "Preset 1" .. "Preset 8" (1.6; the capture's name had been the default, and went
 * stale once another capture was chosen for the preset) */
static const char *preset_label(unsigned n)
{
    static char dflt[NP][9];
    const char *nm = gp5_preset_name(n);
    if (nm[0]) return nm;
    if (!dflt[n][0]) { const char *t = "Preset "; unsigned i; for (i = 0; t[i]; i++) dflt[n][i] = t[i]; dflt[n][i] = (char)('1' + n); dflt[n][i + 1] = 0; }
    return dflt[n];
}
static void note_show(const char *t) { unsigned i; for (i = 0; i < sizeof note - 1u && t[i]; i++) note[i] = t[i]; note[i] = 0; note_until = ticks + 150u; }

/* switch to preset n: its record, or a blank one (every parameter at its default, off) saved there */
static void preset_go(unsigned n)
{
    editing = adjusting = 0; browsing = 0;
    if (save_due && gp5_preset_dirty() && gp5_preset_current() >= 0) {   /* the one left: its changes kept first */
        unsigned c = (unsigned)gp5_preset_current();
        gp5_preset_save(c); preset_scan(c);
    }
    save_due = 0;
    if (gp5_preset_used(n)) gp5_preset_load(n);      /* (its parameters reach fw_param_changed) */
    else {
        for (unsigned k = 0; k < GP5_NPARAMS; k++)
            if (gp5_param_table[k].flags & GP5_P_PRESET) gp5_param_set(k, gp5_param_table[k].def);
        sound_apply();
        gp5_preset_save(n);
        preset_scan(n);
    }
}

void fw_init(void)
{
    ticks = 0; browsing = 0; nam_bypass = 0;
    page = 0u; active_tab = 1u; nav_focus = 1u;
    save_due = editing = adjusting = 0;
    key_on = key_of("On"); key_slot = key_of("Capture"); key_ir = key_of("IR");
    gp5_led(GP5_LED_RGB(32, 10, 0));                 /* yellow; dim red in bypass */
    presets_scan();
    nam_start((int)gp5_param(GP5_P_SLOT) - 1);
    asked = nam_current();
    if (gp5_preset_current() < 0) {                  /* none playing (a new pedal, or NAM Loader 1.5 with the sound
                                                      * not in a preset): the sound becomes the first free preset */
        unsigned n;
        for (n = 0; n < NP && gp5_preset_used(n); n++) {}
        if (n < NP) { gp5_param_set(GP5_P_ON, gp5_param(GP5_P_SLOT) || gp5_param(GP5_P_IR)); gp5_preset_save(n); preset_scan(n); }
        else preset_go(0);
    }
    sound_apply();
    cursor = 0;
}
/* The foot switch: a tap acts when it is let go (the next preset that is on), so that holding it can bypass instead.
 * Bypassed, the tuner is shown (the platform's) and the guitar plays through the bypass's own gate, EQ and levels
 * (1.6: this firmware keeps playing and the tuner listens, OpenGP5 1.2), or not at all (BYPASS); a press ends it. */
#define BYPASS_HOLD_TICKS 50u                        /* 0.5 s */
static uint32_t foot_t0;
static uint8_t foot_down, foot_held;
static void bypass_sound(void)                       /* what is heard while the tuner is shown */
{   /* (always this firmware's sound, muted by fading its own: switching between it and the platform's silence while
     * the tuner is shown would hand the sound between the processors, which isn't smooth) */
    int guitar = gp5_param(GP5_P_BYPASS) == 0;
    gp5_tuner_sound(guitar ? GP5_TUNER_FIRMWARE : GP5_TUNER_FIRMWARE_MUTED);
    nam_bypass_sound(guitar ? 1 : 2);
}
void fw_tuner_turn(int detents)                     /* (OpenGP5 1.2) PARA in the tuner: clockwise the guitar, back muted */
{
    if (detents && gp5_param_set(GP5_P_BYPASS, detents > 0 ? 0 : 1)) bypass_sound();   /* (saved by the platform) */
}
static void bypass(void)
{
    bypass_sound();
    if (gp5_tuner_show()) return;
    nam_bypass_sound(0);
    nam_bypass ^= 1u; gp5_led(nam_bypass ? GP5_LED_BYPASS : GP5_LED_RGB(32, 10, 0));   /* (no tuner: a plain bypass) */
}
static void next_preset(void)
{
    int c = pcur();
    page = 2; active_tab = 0u; nav_focus = 1u;       /* the PRESET page shows which */
    for (unsigned i = 1; i <= NP; i++) {
        unsigned k = (unsigned)(c + (int)i) % NP;
        if (pin[k].on) { if (k != (unsigned)c) preset_go(k); return; }
    }
    editing = adjusting = browsing = 0; note_show("none on");
}
void fw_foot_down(void) { foot_down = 1; foot_held = 0; foot_t0 = ticks; }
void fw_foot_up(void)
{
    if (foot_down && !foot_held) next_preset();
    foot_down = 0;
}
void fw_storage_changed(void) { presets_scan(); }    /* a preset record from the computer (or a backup); files: nam_poll */
/* a parameter changed from the computer, or by a preset loading (gp5_params.h; ids as Launchpad has used them since 1.1) */
void fw_param_changed(unsigned id)
{
    if (id == GP5_P_CAB) nam_cab(gp5_param(GP5_P_CAB) != 0);
    if (id == GP5_P_TAPS) nam_cab_limit((unsigned)gp5_param(GP5_P_TAPS));
    if ((id >= GP5_P_GATE && id <= GP5_P_TREBLE) || id == GP5_P_OUTPUT) sound_apply();
    if ((id >= GP5_P_BGATE && id <= GP5_P_BINPUT) || id == GP5_P_INPUT) bypass_apply();   /* (INPUT: the bypass's is relative) */
    if (gp5_param_table[id].flags & GP5_P_PRESET) save_soon();   /* (SLOT and IR: fw_tick follows them) */
}
/* steps of 0.5 dB -> "-3.5 dB", "+12.0 dB", "0.0 dB" */
static void half_db(char *t, int steps)
{
    unsigned n = 0, a = (unsigned)(steps < 0 ? -steps : steps), w = a / 2u;
    if (steps) t[n++] = steps < 0 ? '-' : '+';
    if (w >= 10u) t[n++] = (char)('0' + w / 10u);
    t[n++] = (char)('0' + w % 10u);
    t[n++] = '.';
    t[n++] = (char)('0' + (a & 1u ? 5u : 0u));
    t[n++] = ' '; t[n++] = 'd'; t[n++] = 'B'; t[n] = 0;
}
int fw_param_text(unsigned id, int32_t v, char *t)  /* "Off", "-55 dB", "+3.0 dB", "all", "512 taps" */
{
    unsigned n = 0, a;
    int d;
    if (id == GP5_P_TAPS) {
        if (!v) { t[0] = 'a'; t[1] = 'l'; t[2] = 'l'; t[3] = 0; return 1; }
        gp5_fmt(t, 16, "%ld taps", (long)v); return 1;
    }
    if (id == GP5_P_SLOT) {                          /* "none", or the capture's name (15 characters at most) */
        const char *s = v > 0 && nam_slot_ok((int)v - 1) ? nam_slot_name((int)v - 1) : v > 0 ? "empty" : "none";
        for (n = 0; n < 15 && s[n]; n++) t[n] = s[n];
        t[n] = 0; return 1;
    }
    if (id == GP5_P_IR) {                            /* "none", or the IR's name (15 characters at most) */
        const char *s = v > 0 && nam_ir_ok((int)v - 1) ? nam_ir_name((int)v - 1) : "none";
        for (n = 0; n < 15 && s[n]; n++) t[n] = s[n];
        t[n] = 0; return 1;
    }
    if (id == GP5_P_OUTPUT || id == GP5_P_INPUT) { half_db(t, (int)v - (int)(id == GP5_P_OUTPUT ? LV_OUT0 : LV_IN0)); return 1; }
    if (id == GP5_P_GATE && !v) { t[0] = 'O'; t[1] = 'f'; t[2] = 'f'; t[3] = 0; return 1; }
    if (id < GP5_P_GATE || id > GP5_P_TREBLE) return 0;
    d = id == GP5_P_GATE ? -(91 - (int)v) : (int)v - (int)NAM_EQ_FLAT;
    a = (unsigned)(d < 0 ? -d : d);
    if (d) t[n++] = d < 0 ? '-' : '+';
    if (a >= 10) t[n++] = (char)('0' + a / 10);
    t[n++] = (char)('0' + a % 10); t[n++] = ' '; t[n++] = 'd'; t[n++] = 'B'; t[n] = 0;
    return 1;
}

/* PARA: the tab strip leads to a page; on a page, a push opens its bank (or adjusts TONE). */
static int list_len(void) { return blist == 2u ? (int)NP : blist ? (int)NAM_IRS + 1 : (int)NAM_SLOTS + 1; }
static void open_bank(void)
{
    browsing = 1u; blist = page;
    cursor = blist == 2u ? pcur() : blist ? nam_ir_current() + 1 : (int)gp5_param(GP5_P_SLOT);
    if (blist == 0u && cursor > 0 && !nam_slot_ok(cursor - 1)) cursor = nam_current() + 1;
    browse_until = ticks + BROWSE_TICKS;
}
static void choose_for_preset(unsigned id, int value)   /* a capture or an IR (0: none) for the preset playing */
{
    if (gp5_param_set(id, value)) save_soon();
    if (value && !gp5_param(GP5_P_ON)) set_on(1);    /* something chosen for it: in the foot switch's round */
}
void fw_para_click(void)
{
    if (nav_focus) {
        nav_focus = 0u;
        if (active_tab == 3u) {
            editing = 1u; adjusting = 0u; edit_row = 0u; edit_until = ticks + EDIT_TICKS;
        } else { select_tab(active_tab); open_bank(); }
        return;
    }
    if (editing) {
        if (edit_row == 0u) { editing = adjusting = 0u; edit_row = 0u; nav_focus = 1u; active_tab = 3u; return; }
        adjusting ^= 1u; edit_until = ticks + EDIT_TICKS; return;
    }
    if (!browsing) { open_bank(); return; }
    if (blist == 2u) { preset_go((unsigned)cursor); focus_tabs(); return; }   /* a preset (a blank one too) */
    if (cursor > 0 && !(blist ? nam_ir_ok(cursor - 1) : nam_slot_ok(cursor - 1))) {
        show_empty_until = ticks + 100u; browse_until = ticks + BROWSE_TICKS; return;
    }
    if (blist) {                                     /* row 0: NONE; row r: IR r */
        choose_for_preset(GP5_P_IR, cursor);
        if (cursor > 0 && !nam_cab_is_on()) { nam_cab(1); gp5_param_set(GP5_P_CAB, 1); }   /* an IR picked: heard */
    } else choose_for_preset(GP5_P_SLOT, cursor);    /* row 0: NONE; row r: slot r */
    browsing = 0; focus_tabs();
}
void fw_para_hold(void)
{
    if (browsing && blist == 2u) {                   /* in the presets: the highlighted one on / off */
        unsigned n = (unsigned)cursor;
        char t[8] = "P0 ON";
        int on = !pin[n].on;
        if ((int)n == pcur()) set_on(on); else preset_set_on(n, on);
        t[1] = (char)('1' + n); if (!pin[n].on) { t[4] = 'F'; t[5] = 'F'; t[6] = 0; t[3] = 'O'; }
        note_show(t);
        browse_until = ticks + BROWSE_TICKS;
        return;
    }
    if (browsing) return;
}
void fw_para_turn(int detents)
{
    if (editing) {
        edit_until = ticks + EDIT_TICKS;
        if (adjusting) {
            uint8_t v[TN]; int x;
            unsigned k = trow[edit_row - 1u];
            tone_get(v);
            x = (int)v[k] + detents;
            tone_change(k, x < 0 ? 0u : (unsigned)x);
        } else edit_row = (unsigned)(((int)edit_row + detents) % (int)(TN + 1u) + (int)(TN + 1u)) % (TN + 1u);
        return;
    }
    if (!browsing) {
        int tab = nav_focus ? (int)active_tab : (int)page_tab();
        nav_focus = 1u;
        select_tab((unsigned)((tab + detents) % 4 + 4) % 4u);
        return;
    }
    cursor = ((cursor + detents) % list_len() + list_len()) % list_len();
    browse_until = ticks + BROWSE_TICKS;
}
void fw_tick(void)                                   /* every 10 ms: the clock for this file */
{
    static int seen_preset = -2;
    static unsigned seen_knob, last_knob;
    int got, s;
    ticks++;
    if (!seen_knob) { seen_knob = 1u; last_knob = gp5_knob(); }
    else if (gp5_knob() != last_knob) {
        last_knob = gp5_knob();
        volume_until = ticks + VOLUME_TICKS;
        if (!volume_until) volume_until = 1u;
    }
    if (foot_down && !foot_held && ticks - foot_t0 >= BYPASS_HOLD_TICKS) { foot_held = 1; bypass(); }
    if (gp5_tuner_shown()) bypass_sound();          /* (BYPASS changed from the computer meanwhile) */
    else nam_bypass_sound(0);                       /* the tuner closed (or never opened): the preset */
    if (browsing && (int)(ticks - browse_until) >= 0) { browsing = 0; focus_tabs(); }
    if (gp5_param(GP5_P_CAB) != nam_cab_is_on()) gp5_param_set(GP5_P_CAB, nam_cab_is_on());   /* (the IR may switch itself off) */
    if (editing && (int)(ticks - edit_until) >= 0) { editing = 0; adjusting = 0; edit_row = 0u; nav_focus = 1u; active_tab = 3u; }
    if (gp5_preset_current() != seen_preset) {      /* another preset (from here, or the computer's 7E 17) */
        seen_preset = gp5_preset_current();
        if (seen_preset >= 0) {                      /* (one saved before 1.6 has no On: on, and saved so) */
            preset_scan((unsigned)seen_preset);
            if (gp5_param_set(GP5_P_ON, pin[seen_preset].on)) save_soon();
        }
    }
    if (seen_preset >= 0) pin[seen_preset].on = (uint8_t)(gp5_param(GP5_P_ON) != 0);   /* (on / off from the computer) */
    got = nam_poll();
    s = slot_want();                                 /* the preset's capture, or none */
    if (s != asked || (got >= 0 && got == s)) {      /* another one, or a new capture landed in its slot */
        nam_select(s); asked = s; loading_until = ticks + LOADING_MIN;
    }
    if (!nam_busy() && ir_want() != nam_ir_current()) nam_ir_select(ir_want());   /* its IR (or one just uploaded) */
    if (save_due && (int)(ticks - save_due) >= 0) {  /* changes into the preset playing */
        save_due = 0;
        if (gp5_preset_dirty() && gp5_preset_current() >= 0) { gp5_preset_save((unsigned)gp5_preset_current()); preset_scan((unsigned)gp5_preset_current()); }
    }
}

/* ---- drawing ---- */
static uint16_t band[W * GP5_SCREEN_H];
static unsigned bh;                                  /* rows of the band in use */

static void fill(rgb_t c) { unsigned i; uint16_t p = gp5_color(rgb(c)); for (i = 0; i < W * bh; i++) band[i] = p; }
static void box(int x, int y, int w, int h, rgb_t c)
{
    int i, j; uint16_t p = gp5_color(rgb(c));
    for (j = y; j < y + h; j++) for (i = x; i < x + w; i++)
        if (i >= 0 && i < W && j >= 0 && j < (int)bh) band[j * W + i] = p;
}
static int text(int x, int baseline, const gp5_font_t *f, const char *s, rgb_t c)
{
    return gp5_draw_text(band, W, bh, x, baseline - (int)f->base, f, s, rgb(c));
}
static void num2(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); }

static void draw_tabs(void)
{
    static const char *const labels[4] = { "PRESET", "NAM", "IR", "TONE" };
    const gp5_font_t *f = &gp5_font_sans_12;
    const int outer = 3;
    int widths[4], total = 0;
    for (unsigned i = 0; i < 4u; i++) { widths[i] = gp5_text_width(f, labels[i]) + 6; total += widths[i]; }
    int gap = (W - 2 * outer - total) / 3;
    int x = outer;
    for (unsigned i = 0; i < 4u; i++) {
        int active = i == active_tab;
        rgb_t color = active ? ONYEL : DIM;
        if (active) {
            box(x, 0, widths[i], HEAD_H - 1, YELLOW);
            box(x, HEAD_H - 2, 1, 1, BG);
            box(x + widths[i] - 1, HEAD_H - 2, 1, 1, BG);
        }
        text(x + 3, 12, f, labels[i], color);
        x += widths[i] + gap;
    }
}

static void draw_head(unsigned mode)                 /* mode: 0 play, 1 bypass, 2 loading, 3 browse, 4 tone, 5 a note */
{
    char l[12] = "LOADING 00";
    const gp5_font_t *f = &gp5_font_sans_12;
    bh = HEAD_H; fill(BG);
    if (mode == 4 && editing) {
        text(MARGIN, 12, f, "TONE", YELLOW);
    } else if (mode == 0 || mode == 4 || mode == 6) {
        draw_tabs();
    } else if (mode == 5) {                          /* "P3 ON", "none on" */
        text(MARGIN, 12, f, note, YELLOW);
    } else if (mode == 3) {
        const char *h = blist == 2u ? "hold: on / off" : "push to choose";
        text(MARGIN, 12, f, blist == 2u ? "PRESETS" : blist ? "IRS" : "NAMS", YELLOW);
        text(W - MARGIN - gp5_text_width(f, h), 12, f, h, DIM);
    } else {
        if (mode == 2) { num2(l + 8, nam_current() + 1); text(MARGIN, 12, f, nam_current() < 0 ? "LOADING" : l, YELLOW); }
        else text(MARGIN, 12, f, "BYPASS", DIM);
    }
    gp5_blit(0, 0, W, HEAD_H, band);
}

/* the name, large, at offset `off` pixels to the left (scrolling). Drawn and sent in NAME_STRIPS strips, one per
 * main-loop pass: the whole area at once (14 KB to the screen) made passes of 13-18 ms, during which USB waited.
 * A frame (name, offset, colour) is finished before the next one starts, so a strip never shows another offset. */
#define NAME_STRIPS 4u
#define STRIP_ROWS (NAME_H / NAME_STRIPS)
/* The PRESET page uses the whole area below the header (64 rows, 4 strips of 16): the name in 36 px, the capture and
 * the IR in 12 px. Baselines from the top of the area; gaps of 6, 5, 5 and 6 px from the tab box to the bottom. */
#define P_ROWS 16
#define P_NAME_BASE 29
#define P_CAPT_BASE 44
#define P_IR_BASE 58
static struct { const char *s, *capt, *ir; int off; rgb_t c, sc, ic; unsigned next; } nf = { 0, 0, 0, 0, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, NAME_STRIPS };
static void name_frame(const char *s, int off, rgb_t c) { nf.s = s; nf.capt = nf.ir = 0; nf.off = off; nf.c = c; nf.next = 0; }
static const gp5_font_t *name_font(void) { return page == 2u ? &gp5_font_sans_36 : &gp5_font_sans_32; }
static int name_strip(void)                          /* the next strip of the frame; 1 while more are left */
{
    unsigned k = nf.next;
    if (k >= NAME_STRIPS) return 0;
    const gp5_font_t *f = nf.capt ? &gp5_font_sans_36 : &gp5_font_sans_32;
    unsigned rows = nf.capt ? P_ROWS : STRIP_ROWS;
    int top = (int)(k * rows);
    bh = rows; fill(BG);
    gp5_draw_text(band, W, rows, MARGIN - nf.off, (nf.capt ? P_NAME_BASE : 34) - (int)f->base - top, f, nf.s, rgb(nf.c));
    if (nf.capt) {
        gp5_draw_text(band, W, rows, MARGIN, P_CAPT_BASE - (int)gp5_font_sans_12.base - top, &gp5_font_sans_12, nf.capt, rgb(nf.sc));
        gp5_draw_text(band, W, rows, MARGIN, P_IR_BASE - (int)gp5_font_sans_12.base - top, &gp5_font_sans_12, nf.ir, rgb(nf.ic));
    }
    box(0, 0, MARGIN, rows, BG); box(W - MARGIN, 0, MARGIN, rows, BG);   /* framed by the margins */
    gp5_blit(0, NAME_Y + top, W, rows, band);
    return ++nf.next < NAME_STRIPS;
}

/* where a scrolling name is: pause, slide (eased), pause, slide back; 0 when it fits */
static int scroll_off(const char *s, unsigned t)
{
    int d = gp5_text_width(name_font(), s) - (W - 2 * MARGIN);
    unsigned mv, per, p, x;
    if (d <= 0) return 0;
    mv = (unsigned)d * SCROLL_TICKS_PER_PX; per = 2u * (PAUSE_TICKS + mv); p = t % per;
    if (p < PAUSE_TICKS) return 0;
    if (p < PAUSE_TICKS + mv) x = p - PAUSE_TICKS;
    else if (p < 2u * PAUSE_TICKS + mv) return d;
    else x = mv - (p - 2u * PAUSE_TICKS - mv);
    {   /* smoothstep: 3x^2 - 2x^3, x = 0..1 in 1/4096 */
        uint32_t u = (uint32_t)((uint64_t)x * 4096u / mv), e = (u * u >> 12) * (3u * 4096u - 2u * u) >> 12;
        return (int)(((uint32_t)d * e + 2048u) >> 12);
    }
}

static void draw_page_status(void)
{
    char status[12];
    {
        int selected = page ? nam_ir_current() : nam_current();
        if (selected < 0) {
            status[0] = 'N'; status[1] = 'O'; status[2] = 'N'; status[3] = 'E'; status[4] = 0;
        } else {
            num2(status, selected + 1); status[2] = ' '; status[3] = '/'; status[4] = ' ';
            num2(status + 5, page ? (int)NAM_IRS : (int)NAM_SLOTS); status[7] = 0;
        }
    }
    text(MARGIN, 12, &gp5_font_sans_12, status, nav_focus ? DIM : YELLOW);
}
static void draw_foot(unsigned mode)
{
    unsigned w, y = FOOT_H - 4u;
    if (page == 2u) return;                          /* the PRESET page's name frame covers the footer */
    bh = FOOT_H; fill(BG);
    draw_page_status();
    if (mode == 2) {                                 /* a capture loading: its progress */
        w = (W - 2u * MARGIN) * nam_progress() / 255u;
        box(MARGIN, (int)y, W - 2 * MARGIN, 4, TRACK); box(MARGIN, (int)y, (int)w, 4, YELLOW);
    }
    gp5_blit(0, FOOT_Y, W, FOOT_H, band);
}

/* the bank: three rows around the cursor, the highlighted one filled */
/* the bank: three rows (the one picked in the middle) and the row of background below them, drawn and sent one per
 * main-loop pass (all at once was 20 KB to the screen in one pass). A frame is drawn for the cursor it started with. */
static struct { int cursor; unsigned next; } bf = { 0, 4u };
static void row_cap(int r, const char **name, int *ok, int *playing)   /* row 0: NONE; row r: slot r */
{
    *ok = r == 0 || nam_slot_ok(r - 1);
    *name = r == 0 ? "none" : *ok ? nam_slot_name(r - 1) : "empty";
    *playing = r == nam_current() + 1;
}
static void row_ir(int r, const char **name, int *ok, int *playing)   /* row 0: NONE; row r: IR r */
{
    *ok = r == 0 || nam_ir_ok(r - 1);
    *name = r == 0 ? "none" : *ok ? nam_ir_name(r - 1) : "empty";
    *playing = r == nam_ir_current() + 1;
}
static void row_preset(int n, const char **name, int *ok, int *playing)   /* ok: on */
{
    *ok = pin[n].on; *name = preset_label((unsigned)n); *playing = n == pcur();
}
static int bank_row(void)                            /* the next row of the frame; 1 while more are left */
{
    unsigned k = bf.next;
    if (k >= 4u) return 0;
    if (k < 3u) {
        int len = list_len(), s = (bf.cursor + (int)k - 1 + len) % len, hl = browsing && k == 1u, ok, playing;
        int preview = !browsing && blist != 2u && k == 1u && s > 0;
        char n[4] = "00 ";
        const char *name;
        if (blist == 2u) row_preset(s, &name, &ok, &playing); else if (blist) row_ir(s, &name, &ok, &playing); else row_cap(s, &name, &ok, &playing);
        if (!ok && hl && blist != 2u && (int)(ticks - show_empty_until) < 0) name = "nothing there";
        bh = ROW_H; fill(hl ? YELLOW : BG);
        if (blist != 2u && s == 0) { n[0] = '-'; n[1] = '-'; } else num2(n, blist == 2u ? s + 1 : s);
        text(MARGIN, 16, &gp5_font_sans_16, n, hl ? ONYEL : DIM);
        text(MARGIN + 26, 16, &gp5_font_sans_16, name, hl ? ONYEL : (ok ? INK : blist == 2u ? DIM : GHOST));
        if (blist == 2u && !ok) {                    /* a preset that is off: says so, before the dot */
            int ow = gp5_text_width(&gp5_font_sans_12, "off"), ox = W - MARGIN - 12 - ow;
            box(ox - 4, 0, W - (ox - 4), ROW_H, hl ? YELLOW : BG);
            text(ox, 15, &gp5_font_sans_12, "off", hl ? ONYEL : DIM);
        }
        box(W - MARGIN - 12, 0, MARGIN + 12, ROW_H, hl ? YELLOW : BG);           /* long names end before the dot */
        if (playing) box(W - MARGIN - 5, 8, 5, 5, hl ? ONYEL : YELLOW);   /* the one playing */
        if (preview && playing && ok) {
            box(1, 0, W - 2, 1, YELLOW); box(1, ROW_H - 1, W - 2, 1, YELLOW);
            box(1, 0, 1, ROW_H, YELLOW); box(W - 2, 0, 1, ROW_H, YELLOW);
        }
        gp5_blit(0, HEAD_H + k * ROW_H, W, ROW_H, band);
    } else {                                                                      /* the row left at the bottom */
        bh = GP5_SCREEN_H - HEAD_H - 3u * ROW_H; fill(BG);
        gp5_blit(0, HEAD_H + 3u * ROW_H, W, bh, band);
    }
    return ++bf.next < 4u;
}

#define TROW_H 16
static void tone_text(char *b, unsigned k, unsigned v)   /* "OFF", "-55 dB", "+3 dB", "0 dB" */
{
    if (k >= 4u) {
        half_db(b, (int)v - (int)(k == 4u ? LV_OUT0 : LV_IN0));
        for (unsigned i = 0; b[i]; i++) if (b[i] == ' ') { b[i] = 'd'; b[i + 1] = 'B'; b[i + 2] = 0; break; }
        return;
    }
    int d = k == 0 ? -(91 - (int)v) : (int)v - (int)NAM_EQ_FLAT, a = d < 0 ? -d : d, n = 0;
    if (k == 0 && v == 0) { b[0] = 'O'; b[1] = 'F'; b[2] = 'F'; b[3] = 0; return; }
    if (d) b[n++] = d < 0 ? '-' : '+';
    if (a >= 10) b[n++] = (char)('0' + a / 10);
    b[n++] = (char)('0' + a % 10); b[n++] = ' '; b[n++] = 'd'; b[n++] = 'B'; b[n] = 0;
}
static unsigned tone_top(void) { return edit_row < 4u ? 0u : edit_row - 3u; }   /* the first row shown (4 fit) */
static void draw_volume_overlay(void)
{
    char val[8];
    unsigned pct = (gp5_knob() * 100u + 127u) / 255u;
    unsigned n = 0u;

    if (pct >= 100u) val[n++] = '1', val[n++] = '0', val[n++] = '0';
    else {
        if (pct >= 10u) val[n++] = (char)('0' + pct / 10u);
        val[n++] = (char)('0' + pct % 10u);
    }
    val[n++] = '%'; val[n] = 0;

    bh = GP5_SCREEN_H;
    fill(BG);
    text((W - gp5_text_width(&gp5_font_sans_12, "VOLUME")) / 2, 12, &gp5_font_sans_12, "VOLUME", YELLOW);
    text((W - gp5_text_width(&gp5_font_sans_32, val)) / 2, 58, &gp5_font_sans_32, val, INK);
    gp5_blit(0, 0, W, GP5_SCREEN_H, band);
}
static void tone_round_box(int x, int y, int w, int h, rgb_t color)
{
    box(x + 2, y, w - 4, h, color);
    box(x + 1, y + 1, w - 2, h - 2, color);
    box(x, y + 2, w, h - 4, color);
}
static void tone_blend(int x, int y, rgb_t color, unsigned alpha)
{
    uint16_t pixel;
    unsigned red, green, blue;
    if (x < 0 || x >= W || y < 0 || y >= (int)bh || !alpha) return;
    if (alpha >= 255u) { band[y * W + x] = gp5_color(rgb(color)); return; }
    pixel = band[y * W + x];
#ifdef UI_PANEL
    pixel = (uint16_t)((pixel >> 8) | (pixel << 8));
    blue = (pixel >> 11) & 31u; green = (pixel >> 5) & 63u; red = pixel & 31u;
#else
    red = (pixel >> 11) & 31u; green = (pixel >> 5) & 63u; blue = pixel & 31u;
#endif
    red = (red << 3) | (red >> 2); green = (green << 2) | (green >> 4); blue = (blue << 3) | (blue >> 2);
    color.r = (uint8_t)((red * (255u - alpha) + color.r * alpha) / 255u);
    color.g = (uint8_t)((green * (255u - alpha) + color.g * alpha) / 255u);
    color.b = (uint8_t)((blue * (255u - alpha) + color.b * alpha) / 255u);
    band[y * W + x] = gp5_color(rgb(color));
}
static void tone_knob(int x, int y, int value, int min, int max, int neutral)
{
    static const int8_t dx[25] = { -8, -10, -11, -12, -12, -12, -11, -10, -8, -7, -5, -2, 0,
                                    2, 5, 7, 8, 10, 11, 12, 12, 12, 11, 10, 8 };
    static const int8_t dy[25] = { 8, 7, 5, 2, 0, -2, -5, -7, -8, -10, -11, -12, -12,
                                   -12, -11, -10, -8, -7, -5, -2, 0, 2, 5, 7, 8 };
    int p16 = value <= neutral ? (value - min) * 192 / (neutral - min)
                               : 192 + (value - neutral) * 192 / (max - neutral);
    int p = p16 >> 4, frac = p < 24 ? p16 & 15 : 0;
    int tx = dx[p] * 16 + (p < 24 ? (dx[p + 1] - dx[p]) * frac : 0);   /* the pointer's direction, 1/16 table units */
    int ty = dy[p] * 16 + (p < 24 ? (dy[p + 1] - dy[p]) * frac : 0);
    rgb_t progress = value > neutral ? GREEN : RED;
    for (int row = -16; row <= 16; row++) {
        int pixel_y = 16 + row - y;
        if (pixel_y < 0 || pixel_y >= (int)bh) continue;
        for (int col = -16; col <= 16; col++) {
            unsigned lit = 0, unlit = 0, glow = 0;
            int distance = col * col + row * row;
            if (x + col < 0 || x + col >= W || distance <= 121 || distance >= 289) continue;
            for (int sub_y = -1; sub_y <= 1; sub_y += 2)
                for (int sub_x = -1; sub_x <= 1; sub_x += 2) {
                    int sample_x = col * 4 + sub_x, sample_y = row * 4 + sub_y;
                    int radius = sample_x * sample_x + sample_y * sample_y;
                    int cross, filled;
                    if (radius < 2116 || radius > 4356 ||
                        (sample_y > 0 && sample_x < sample_y && sample_x > -sample_y)) continue;
                    cross = tx * sample_y - ty * sample_x;
                    filled = p16 < 192 ? sample_x <= 0 && cross >= 0
                                       : p16 > 192 && sample_x >= 0 && cross <= 0;
                    if (radius >= 2500 && radius <= 3844) { if (filled) lit++; else unlit++; }
                    else if (filled && radius >= 2116 && radius <= 4356) glow++;
                }
            if (glow) tone_blend(x + col, pixel_y, progress, glow * 12u);
            if (unlit) tone_blend(x + col, pixel_y, DIM, unlit * 255u / (4u - lit));
            if (lit) tone_blend(x + col, pixel_y, progress, lit * 255u / 4u);
        }
    }
    for (int row = -10; row <= 10; row++) {
        int pixel_y = 18 + row - y;
        if (pixel_y < 0 || pixel_y >= (int)bh) continue;
        for (int col = -10; col <= 10; col++) {
            int coverage = 110 - col * col - row * row;
            if (coverage > 0) tone_blend(x + col + 1, pixel_y, BLACK, (unsigned)(coverage < 20 ? coverage * 8 : 160));
        }
    }
    for (int row = -10; row <= 10; row++) {
        int pixel_y = 16 + row - y;
        if (pixel_y < 0 || pixel_y >= (int)bh) continue;
        for (int col = -10; col <= 10; col++) {
            int coverage = 110 - col * col - row * row;
            unsigned shade = (unsigned)(250 - (row + 10) * 2 - (col + 10) / 2);
            rgb_t face = { (uint8_t)shade, (uint8_t)shade, (uint8_t)shade };
            if (coverage > 0) tone_blend(x + col, pixel_y, face, (unsigned)(coverage < 20 ? coverage * 255 / 20 : 255));
        }
    }
    {                                                /* the pointer: 8 px long, 1.5 px wide, 16 samples a pixel */
        int tip_x = tx / 3, tip_y = ty / 3;          /* 1/8 px */
        int length = tip_x * tip_x + tip_y * tip_y;
        for (int row = -9; row <= 9; row++) {
            int pixel_y = 16 + row - y;
            if (pixel_y < 0 || pixel_y >= (int)bh) continue;
            for (int col = -9; col <= 9; col++) {
                unsigned coverage = 0;
                for (int sub_y = -3; sub_y <= 3; sub_y += 2)
                    for (int sub_x = -3; sub_x <= 3; sub_x += 2) {
                        int sample_x = col * 8 + sub_x, sample_y = row * 8 + sub_y;
                        int dot = sample_x * tip_x + sample_y * tip_y;
                        int cross = sample_x * tip_y - sample_y * tip_x;
                        if (dot < 0) coverage += sample_x * sample_x + sample_y * sample_y <= 36;
                        else if (dot > length) {
                            int end_x = sample_x - tip_x, end_y = sample_y - tip_y;
                            coverage += end_x * end_x + end_y * end_y <= 36;
                        } else coverage += cross * cross <= 36 * length;
                    }
                if (coverage) tone_blend(x + col, pixel_y, BLACK, coverage * 255u / 16u);
            }
        }
    }
}
#define BACK_N 26
static const uint8_t back_icon[BACK_N * BACK_N] = {   /* IconPark Solid "back" by ByteDance, Apache-2.0 */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 49, 34, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 91, 252, 233, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 78, 251, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 78, 249, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 68, 249, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 66, 245, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 60, 245, 255, 255, 255, 255, 255, 255, 179, 141, 81, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 55, 240, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 243, 151, 31, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 53, 240, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 245, 109, 1, 0, 0, 0, 0, 0, 0,
    0, 47, 234, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 172, 9, 0, 0, 0, 0, 0,
    0, 221, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 180, 5, 0, 0, 0, 0,
    0, 154, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 146, 0, 0, 0, 0,
    0, 6, 180, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 79, 0, 0, 0,
    0, 0, 10, 194, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 229, 9, 0, 0,
    0, 0, 0, 15, 207, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 111, 0, 0,
    0, 0, 0, 0, 22, 219, 255, 255, 255, 255, 255, 255, 98, 89, 104, 132, 183, 244, 255, 255, 255, 255, 255, 222, 2, 0,
    0, 0, 0, 0, 0, 32, 227, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 16, 146, 254, 255, 255, 255, 255, 63, 0,
    0, 0, 0, 0, 0, 0, 43, 235, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 76, 240, 255, 255, 255, 129, 0,
    0, 0, 0, 0, 0, 0, 0, 55, 243, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 45, 234, 255, 255, 185, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 67, 249, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 51, 242, 255, 222, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 82, 252, 234, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 74, 252, 211, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 49, 34, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 40, 20, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
static void draw_tone_row(unsigned strip, const uint8_t v[TN])
{
    static const char *const lab[TN] = { "GATE", "BASS", "MID", "TREBLE", "OUT", "INPUT" };
    const gp5_font_t *f = &gp5_font_sans_12;
    int y = (int)strip * TROW_H;
    bh = TROW_H; fill(BG);
    for (unsigned col = 0; col < 4u && tone_top() + col <= TN; col++) {
        unsigned row = tone_top() + col;
        int x = 23 + (int)col * 46, sel = editing && row == edit_row;
        int label_w = 46, label_x = x - label_w / 2;
        const char *label;
        if (!row) {                                  /* BACK: the icon in place of a knob */
            int ix = x - BACK_N / 2, iy = 19 - BACK_N / 2;   /* the arrow's mass sits high: lowered */
            label = "BACK";
            for (int j = 0; j < BACK_N; j++) {
                if (iy + j - y < 0 || iy + j - y >= (int)bh) continue;
                for (int i = 0; i < BACK_N; i++) tone_blend(ix + i, iy + j - y, sel ? YELLOW : INK, back_icon[j * BACK_N + i]);
            }
        } else {
            unsigned k = trow[row - 1u];
            int min = gp5_param_table[tid[k]].min, max = gp5_param_table[tid[k]].max;
            int neutral = gp5_param_table[tid[k]].def;
            char val[12];
            label = lab[k];
            tone_text(val, k, v[k]);
            text(x - gp5_text_width(f, val) / 2, 45 - y, f, val, INK);
            if (strip < 2u && k != 0u) {
                tone_knob(x, y - 1, v[k], min, max, neutral);
            } else if (strip < 2u) {
                int pos = 30 - ((int)v[k] - min) * 28 / (max - min);
                int def = 30 - (neutral - min) * 28 / (max - min);
                int start = pos < def ? pos : def, end = pos > def ? pos : def;
                int bipolar = min < neutral && neutral < max;
                rgb_t progress = bipolar ? ((int)v[k] > neutral ? GREEN : RED) : YELLOW;
                box(x - 2, 1 - y, 5, 30, DIM); box(x - 3, 2 - y, 7, 28, DIM);
                tone_blend(x - 3, 1 - y, DIM, 80); tone_blend(x + 3, 1 - y, DIM, 80);
                tone_blend(x - 3, 30 - y, DIM, 80); tone_blend(x + 3, 30 - y, DIM, 80);
                if (!bipolar || (int)v[k] != neutral) {
                    for (int level = start; level <= end; level++) {
                        tone_blend(x - 4, level - y, progress, 60); tone_blend(x + 4, level - y, progress, 60);
                    }
                    box(x - 3, start - y, 7, end - start + (end < 30), progress);
                    if (end == 30) {
                        box(x - 2, 30 - y, 5, 1, progress);
                        tone_blend(x - 3, 30 - y, progress, 80); tone_blend(x + 3, 30 - y, progress, 80);
                    }
                }
                box(x - 3, pos - y, 9, 4, TRACK); box(x - 4, pos + 1 - y, 11, 2, TRACK);
                box(x - 4, pos - 2 - y, 9, 4, sel && adjusting ? YELLOW : INK);
                box(x - 5, pos - 1 - y, 11, 2, sel && adjusting ? YELLOW : INK);
                box(x - 3, pos - 2 - y, 7, 1, sel && adjusting ? YELLOW : WHITE);
                box(x - 3, pos + 1 - y, 7, 1, sel && adjusting ? ONYEL : DIM);
            }
        }
        if (sel && !adjusting) {
            box(label_x + 1, -y, label_w - 2, 1, YELLOW); box(label_x + 1, 63 - y, label_w - 2, 1, YELLOW);
            box(label_x, 1 - y, 1, 62, YELLOW); box(label_x + label_w - 1, 1 - y, 1, 62, YELLOW);
        }
        if (sel && adjusting) tone_round_box(label_x, 50 - y, label_w, 14, YELLOW);
        text(x - gp5_text_width(f, label) / 2, 61 - y, f, label, sel && adjusting ? ONYEL : DIM);
    }
    if (editing && tone_top()) box(0, 30 - y, 2, 5, DIM);
    gp5_blit(0, HEAD_H + (int)strip * TROW_H, W, TROW_H, band);
}

int fw_draw(int force)
{
    static unsigned sh_mode = 99, sh_cur = 99, sh_cursor = 99, sh_emp, sh_foot, part, sh_on = 999, sh_volume = 256u;
    static int sh_off = -1;
    static unsigned name_t0;                         /* a new name starts its scrolling from the start */
    static uint32_t sh_tone = 0xFFFFFFFFu;
    if (nav_focus && !browsing && (active_tab == 1u || active_tab == 2u)) {
        blist = active_tab == 1u ? 0u : 1u;
        cursor = blist ? nam_ir_current() + 1 : (int)gp5_param(GP5_P_SLOT);
        if (!blist && cursor > 0 && !nam_slot_ok(cursor - 1)) cursor = nam_current() + 1;
    }
    unsigned noted = (int)(ticks - note_until) < 0, on = noted << 8, k;
    unsigned volume_active = volume_until && (int)(ticks - volume_until) < 0;
    unsigned mode = volume_active ? 8u : editing ? 4u : browsing ? 3u : noted ? 5u : active_tab == 3u ? 4u
                  : (nam_busy() || (int)(ticks - loading_until) < 0) ? 2u : nam_bypass ? 1u
                  : nav_focus && (active_tab == 1u || active_tab == 2u) ? 6u : 0u;
    unsigned cur = (unsigned)(nam_current() + 1) | (unsigned)(nam_ir_current() + 1) << 8 | page << 16 | blist << 18
                 | (unsigned)nam_cab_is_on() << 20 | (unsigned)(gp5_preset_current() + 1) << 21
                 | active_tab << 25 | nav_focus << 27,
             emp = (int)(ticks - show_empty_until) < 0;
    for (k = 0; k < NP; k++) on |= (unsigned)pin[k].on << k;   /* (and a note in the header) */
    if (mode == 8u) {
        if (force || mode != sh_mode || gp5_knob() != sh_volume) {
            sh_mode = mode; sh_cur = cur; sh_on = on; sh_volume = gp5_knob();
            draw_volume_overlay();
            return 1;
        }
        return 0;
    }
    if (force || mode != sh_mode || cur != sh_cur || on != sh_on) {
        if (cur != sh_cur || mode == 2) name_t0 = ticks;
        draw_head(mode == 3u && noted ? 5u : mode); sh_mode = mode; sh_cur = cur; sh_on = on;
        sh_off = -1; sh_cursor = 99; sh_tone = 0xFFFFFFFFu;   /* the rest follows on the next passes */
        nf.next = NAME_STRIPS;                       /* (a name frame half sent is started again) */
        bf.next = 4u;                                /* (and a bank frame) */
        return 1;
    }
    if (mode == 4) {
        static unsigned sh_adj = 99, next;
        uint8_t v[TN]; uint32_t key;
        tone_get(v);
        key = 2166136261u;
        for (k = 0; k < TN; k++) key = (key ^ v[k]) * 16777619u;
        key ^= tone_top() << 28 ^ editing << 27;
        if (key != sh_tone || adjusting != sh_adj || edit_row != sh_cursor) {
            sh_adj = adjusting; sh_tone = key; sh_cursor = edit_row; next = 0;
        }
        for (k = next; k < 4; k++) { draw_tone_row(k, v); next = k + 1; return 0; }
        return 0;
    }
    if (mode == 3 || mode == 6) {
        if (bf.next < 4u) return bank_row();         /* the frame on its way first */
        if ((unsigned)cursor != sh_cursor || emp != sh_emp) { bf.cursor = cursor; bf.next = 0; sh_cursor = (unsigned)cursor; sh_emp = emp; return bank_row(); }
        return 0;
    }
    if (part++ & 1u) {                               /* name and footer take turns */
        const char *n = page == 2u ? preset_label((unsigned)pcur())
                      : page ? (nam_ir_current() >= 0 ? nam_ir_name(nam_ir_current()) : "no IR") : nam_current() >= 0 ? nam_name() : "no capture";
        int off = scroll_off(n, ticks - name_t0);
        rgb_t c = mode == 1 || (page == 2u && !pin[pcur()].on) || (page == 1u && (nam_ir_current() < 0 || !nam_cab_is_on())) || (page == 0u && nam_current() < 0) ? GHOST : INK;   /* not heard: grey */
        if (nf.next < NAME_STRIPS) return name_strip();   /* the frame on its way first (more to do: say so) */
        if (off != sh_off) {
            name_frame(n, off, c); sh_off = off;
            if (page == 2u) {                        /* off or bypassed: all grey */
                int ir = nam_ir_current(), dim = mode == 1 || !pin[pcur()].on;
                nf.capt = nam_current() >= 0 ? nam_name() : "no capture";
                nf.ir = ir >= 0 ? nam_ir_name(ir) : "no IR";
                nf.sc = dim || nam_current() < 0 ? GHOST : INK;
                nf.ic = dim || ir < 0 || !nam_cab_is_on() ? GHOST : INK;
            }
            return name_strip();
        }
    } else if (ticks - sh_foot >= 3u) {              /* ~30 times a second */
        draw_foot(mode); sh_foot = ticks;
    }
    return 0;
}
