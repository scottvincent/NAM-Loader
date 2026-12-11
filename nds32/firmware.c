/* NAM A2-Lite capture player, control-processor UI. The bank and the switching are in a2.c (nam.h).
 *
 *   turn PARA     PRESET -> NAM -> CAB -> TONE; in a list or tone selection: move
 *   push PARA     the list of the page shown: the capture bank (NAM), the IRs (CAB, with NONE) or the 8 presets; in a
 *                 list: load the highlighted one (the capture playing keeps playing while you browse); after 5 s
 *                 still: back. In the presets: hold PARA to save the sound into the highlighted one
 *   hold PARA     on PRESET: open its reset menu; on NAM, CAB or TONE: clear or reset that part and save the preset
 *   TONE          push to select a row, turn to choose, push to adjust, turn to change and push again to choose;
 *                 select BACK or leave untouched for 10 s to return to page navigation
 *   foot switch   tap (on release): the next saved preset; hold 0.5 s: bypass, with the tuner shown (OpenGP5 1.1), the
 *                 guitar dry or muted (the BYPASS parameter); a press of either control ends it
 * Presets (1.5) use OpenGP5's preset module (firmware.json "presets": 8): the capture, IR and tone (GATE..INPUT, IR and
 * SLOT in ../params.h) are stored in platform records. Loading one switches the capture first; its tone and IR follow once the capture plays.
 *   volume knob   output level
 * Each tone keeps its own gate, EQ (../tone.h) and IR, saved with the capture's checksum: a new capture in a slot
 * starts with the gate off, the EQ flat and the IR of the same number if there is one (as before 1.3, when tone NN
 * always played cab-NN), none otherwise. The tone playing's values are also parameters (../params.h, OpenGP5 1.0),
 * so a computer reads and sets them (Launchpad's Gate and EQ card, gp5_link.py set Gate 30).
 *
 * Screen (160 x 80, purple on near-black, the platform's sans font):
 *   header  nn / NAM / CAB / TONE tabs (the active tab outlined); temporary states show LOADING, BANK, CABS,
 *           PRESETS, BYPASS or save status, with the current slot or preset when space allows
 *   name    the capture's name (NAM), the IR's (CAB) or the preset's (PRESET), large; a name wider than the screen slides to its end and back
 *   footer  input meter; while switching, a progress bar
 * The slot playing is remembered across power-off (the platform's store). */
#include "gp5_firmware.h"
#include "gp5_params.h"
#include "gp5_fmt.h"
#include "gp5_font.h"
#include "fonts/sans_12.h"
#include "nam_barlow_condensed_16.h"
#include "nam_barlow_condensed_32.h"
#include "nam.h"

extern void gp5_params_init(void);
extern unsigned gp5_preset_record_id(unsigned n);
extern int gp5_preset_rename(unsigned n, const char *name);
static unsigned loader_preset_count(void);
static int loader_preset_current_get(void);
static int loader_preset_used_get(unsigned n);
static int loader_preset_dirty_get(void);
static const char *loader_preset_name_get(unsigned n);
static int loader_preset_save(unsigned n);
static int loader_preset_load(unsigned n);
static int loader_preset_clear(unsigned n);

#define STORE_ID 0x42504D41u                         /* "AMPB": the slot playing */
#define STORE_PRESET_COLORS 0x4E415043u             /* "PCAN": preset color indices */
#define STORE_TONE 0x54504D41u                       /* "AMPT": each tone's gate and EQ */
#define EDIT_TICKS 1000u                             /* 10 s untouched: back */
#define SAVE_TICKS 200u                              /* a changed setting is saved 2 s after the last change */
#define W GP5_SCREEN_W
#define HEAD_H 16
#define NAME_Y HEAD_H
#define NAME_H 60
#define FOOT_Y (NAME_Y + NAME_H)
#define FOOT_H (GP5_SCREEN_H - FOOT_Y)
#define ROW_H 21
#define BROWSE_TICKS 500u                            /* 5 s */
#define LOADING_MIN 30u                              /* show "loading" at least 0.3 s */
#define PAUSE_TICKS 150u                             /* scrolling name: 1.5 s at each end */
#define SCROLL_TICKS_PER_PX 5u                       /* 20 px a second */
#define MARGIN 6

typedef struct { uint8_t r, g, b; } rgb_t;
static const rgb_t BG = { 12, 11, 8 }, BLACK = { 0, 0, 0 }, ACCENT = { 190, 130, 255 }, INK = { 244, 242, 236 }, DIM = { 112, 110, 104 },
                   GHOST = { 78, 76, 72 }, TRACK = { 40, 38, 34 }, ONACCENT = { 24, 12, 32 };
static const rgb_t preset_colors[8] = {
    { 80, 196, 120 }, { 255, 85, 75 }, { 255, 199, 44 }, { 100, 160, 255 },
    { 255, 135, 44 }, { 190, 130, 255 }, { 255, 130, 190 }, { 64, 210, 200 }
};
static uint8_t preset_color_indices[8];
static const rgb_t preset_led_colors[8] = {
    { 0, 32, 0 }, { 32, 0, 0 }, { 32, 20, 0 }, { 0, 0, 32 },
    { 32, 6, 0 }, { 20, 0, 32 }, { 32, 0, 12 }, { 0, 32, 22 }
};
static uint32_t rgb(rgb_t c) { return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b; }
static rgb_t preset_color(int preset)
{
    if (preset < 0 || preset >= 8) return ACCENT;
    unsigned index = preset_color_indices[preset];
    return index < 8u ? preset_colors[index] : preset_colors[preset];
}
static rgb_t interface_accent(void) { return preset_color(loader_preset_current_get()); }

/* ---- controls ---- */
static unsigned ticks, browsing, browse_until, loading_until, show_empty_until;
static unsigned volume_until, tuner_sound_until;
enum ui_mode {
    UI_UNKNOWN = 99,
    UI_PLAY = 0, UI_BYPASS, UI_LOADING, UI_BROWSE, UI_TONE,
    UI_SAVED, UI_SETTINGS, UI_TAB_PREVIEW, UI_ADJUST, UI_NAME_BANK
};
static unsigned reset_menu, reset_choice, reset_adjusting, reset_name_adjusting, reset_name_choice;
static const char *const preset_name_choices[] = {
    "Clean", "Clean+", "Breakup", "Crunch", "Drive", "Lead", "Warm", "Bright", "Dark",
    "Rhythm", "Solo", "Acoustic", "Bass", "Vintage", "Modern", "Low Gain", "High Gain"
};
#define PRESET_NAME_CHOICES (2u + sizeof preset_name_choices / sizeof preset_name_choices[0])
static char preset_name_default[16], preset_name_launchpad[13];
static const char *preset_name_option(unsigned choice, int target)
{
    if (choice == 0u) return preset_name_launchpad[0] ? preset_name_launchpad : preset_name_option(1u, target);
    if (choice == 1u && target >= 0) {
        gp5_fmt(preset_name_default, sizeof preset_name_default, "Preset %u", (unsigned)target + 1u);
        return preset_name_default;
    }
    return choice >= 2u ? preset_name_choices[choice - 2u] : preset_name_default;
}
static int reset_target;
static int cursor;


/* ---- each tone's gate, EQ and IR: [0..29] the slots, [30] the built-in capture; a setting belongs to a checksum ---- */
/* lv: the output and input levels (1.4) as steps from their 0 dB (int8; 0 in a record saved before 1.4) */
#define TN 6u                                        /* a tone's settings: gate, bass, mid, treble, output, input */
#define LV_OUT0 24u
#define LV_IN0 24u
typedef struct { uint32_t crc; uint8_t v[4]; uint8_t ir; int8_t lv[2]; uint8_t pad; } tone_rec_t;   /* gate, bass, mid, treble (tone.h's
                                                     ranges); ir: 0 the default (below), 1 none, 2.. IR 1.. */
typedef struct { uint32_t crc; uint8_t v[4]; } tone_rec12_t;    /* before 1.3: 12 slots + the built-in one */
static tone_rec_t trec[NAM_SLOTS + 1];
static const uint8_t tmax[TN] = { NAM_GATE_MAX, NAM_EQ_MAX, NAM_EQ_MAX, NAM_EQ_MAX, 48, 36 };
static const uint8_t tdef[TN] = { 0, NAM_EQ_FLAT, NAM_EQ_FLAT, NAM_EQ_FLAT, LV_OUT0, LV_IN0 };
static const uint8_t tid[TN] = { GP5_P_GATE, GP5_P_BASS, GP5_P_MID, GP5_P_TREBLE, GP5_P_OUTPUT, GP5_P_INPUT };
static const uint8_t trow[TN] = { 5, 0, 1, 2, 3, 4 };   /* the TONE page's rows, in signal order: input .. output */
static unsigned save_due, editing, edit_row, adjusting, edit_until;
static unsigned page = 2;                             /* 0 NAM, 1 CAB, 2 PRESET, 3 TONE */
static unsigned blist;                               /* the list being browsed: 0 captures, 1 IRs (row 0 NONE), 2 presets */
static unsigned saved_until, save_failed;            /* "SAVED P3" in the header */
static uint32_t tone_key = 1;                        /* the capture whose settings are applied (1: none yet) */

static unsigned tidx(void) { int c = nam_current(); return c < 0 ? NAM_SLOTS : (unsigned)c; }
static void tone_get(uint8_t v[TN])
{
    tone_rec_t *t = &trec[tidx()];
    unsigned i;
    if (t->crc == nam_current_crc() && t->crc) {
        for (i = 0; i < 4; i++) v[i] = t->v[i];
        v[4] = (uint8_t)((int)LV_OUT0 + t->lv[0]); v[5] = (uint8_t)((int)LV_IN0 + t->lv[1]);
        for (i = 0; i < TN; i++) if (v[i] > tmax[i]) v[i] = tdef[i];   /* (a record from elsewhere) */
    } else for (i = 0; i < TN; i++) v[i] = tdef[i];
}
static int tone_changed(void)
{
    uint8_t v[TN];
    tone_get(v);
    for (unsigned i = 0; i < TN; i++) if (v[i] != tdef[i]) return 1;
    return 0;
}
static void tone_params(const uint8_t v[TN])       /* the parameters show the tone playing's values (INPUT reaches the DSP) */
{
    for (unsigned i = 0; i < TN; i++) gp5_param_set(tid[i], v[i]);
}
static void tone_play(const uint8_t v[TN]) { nam_tone(v[0], v[1], v[2], v[3]); nam_out_level(v[4]); }
static void tone_apply(void) { uint8_t v[TN]; tone_get(v); tone_play(v); tone_params(v); tone_key = nam_current_crc(); }
static tone_rec_t *tone_own(void)                   /* the tone playing's record, started afresh for a new capture */
{
    tone_rec_t *t = &trec[tidx()];
    if (t->crc != nam_current_crc() || !t->crc) {
        uint8_t v[TN];
        tone_get(v);
        t->crc = nam_current_crc(); t->v[0] = v[0]; t->v[1] = v[1]; t->v[2] = v[2]; t->v[3] = v[3]; t->ir = 0;
        t->lv[0] = (int8_t)((int)v[4] - (int)LV_OUT0); t->lv[1] = (int8_t)((int)v[5] - (int)LV_IN0); t->pad = 0;
    }
    return t;
}
static void save_soon(void) { save_due = ticks + SAVE_TICKS; if (!save_due) save_due = 1; }
/* the IR the tone playing plays (-1: none): its choice, or by default the one of the same number */
static int ir_want(void)
{
    const tone_rec_t *t = &trec[tidx()];
    int c = nam_current();
    if (t->crc == nam_current_crc() && t->crc && t->ir) return t->ir >= 2 && nam_ir_ok(t->ir - 2) ? t->ir - 2 : -1;
    return c >= 0 && c < (int)NAM_IRS && nam_ir_ok(c) ? c : -1;
}
static void ir_choose(int i)                         /* -1: none */
{
    tone_own()->ir = (uint8_t)(i < 0 ? 1 : i + 2);
    nam_ir_select(ir_want());
    gp5_param_set(GP5_P_IR, nam_ir_current() + 1);
    save_soon();
}
static void tone_change(unsigned k, unsigned value)  /* one setting of the tone playing */
{
    uint8_t v[TN];
    tone_rec_t *t = tone_own();
    tone_get(v);
    v[k] = (uint8_t)(value > tmax[k] ? tmax[k] : value);
    for (unsigned i = 0; i < 4; i++) t->v[i] = v[i];
    t->lv[0] = (int8_t)((int)v[4] - (int)LV_OUT0); t->lv[1] = (int8_t)((int)v[5] - (int)LV_IN0);
    tone_play(v);
    tone_params(v);
    save_soon();
}
/* Settings from outside (a preset, the computer) wait for the next tick, and for the capture: a preset sets its tone
 * and IR before or after its capture (the table's order), and they belong to the capture it switches to. */
static struct { uint8_t on, has, ir_has, v[TN]; int ir; int slot; unsigned since; } pend;
static void pend_value(unsigned k, unsigned v) { pend.v[k] = (uint8_t)v; pend.has |= (uint8_t)(1u << k); pend.on = 1; pend.since = ticks; }
static void pend_apply(void)                         /* onto the capture playing */
{
    uint8_t v[TN];
    tone_rec_t *t = tone_own();
    unsigned k;
    tone_get(v);
    for (k = 0; k < TN; k++) if (pend.has & (1u << k)) v[k] = pend.v[k] > tmax[k] ? tmax[k] : pend.v[k];
    for (k = 0; k < 4; k++) t->v[k] = v[k];
    t->lv[0] = (int8_t)((int)v[4] - (int)LV_OUT0); t->lv[1] = (int8_t)((int)v[5] - (int)LV_IN0);
    if (pend.ir_has) t->ir = (uint8_t)(pend.ir < 0 ? 1 : pend.ir + 2);
    tone_play(v); tone_params(v); tone_key = nam_current_crc();
    nam_ir_select(ir_want());
    gp5_param_set(GP5_P_IR, nam_ir_current() + 1);
    pend.on = pend.has = pend.ir_has = 0; pend.slot = -2;
    save_soon();
}
static void tone_load(void)
{
    static tone_rec12_t old[13];
    unsigned i, n = gp5_store_load(STORE_TONE, trec, sizeof trec);
    if (n == sizeof trec) { tone_key = 1; return; }  /* applied on the next tick */
    for (i = 0; i <= NAM_SLOTS; i++) { trec[i].crc = 0; trec[i].ir = 0; trec[i].lv[0] = trec[i].lv[1] = 0; trec[i].pad = 0; }
    if (n == sizeof old && gp5_store_load(STORE_TONE, old, sizeof old) == sizeof old)   /* saved by 1.2: kept */
        for (i = 0; i < 13; i++) {
            tone_rec_t *t = &trec[i < 12 ? i : NAM_SLOTS];
            t->crc = old[i].crc; t->v[0] = old[i].v[0]; t->v[1] = old[i].v[1]; t->v[2] = old[i].v[2]; t->v[3] = old[i].v[3];
        }
    tone_key = 1;
}

static void save_slot(int s) { int32_t v = s; gp5_store_save(STORE_ID, &v, sizeof v); }
static void choose(int s)
{
    if (s == nam_current()) return;
    nam_select(s);
    save_slot(s);
    loading_until = ticks + LOADING_MIN;
}

void fw_init(void)
{
    int32_t v = -1;
    ticks = 0; browsing = 0; nam_bypass = 0; pend.on = 0; pend.slot = -2;
    for (unsigned i = 0; i < 8u; i++) preset_color_indices[i] = (uint8_t)i;
    gp5_store_load(STORE_PRESET_COLORS, preset_color_indices, sizeof preset_color_indices);
    for (unsigned i = 0; i < 8u; i++) if (preset_color_indices[i] >= 8u) preset_color_indices[i] = (uint8_t)i;
    if (gp5_store_load(STORE_ID, &v, sizeof v) != sizeof v) v = -1;
    save_due = editing = adjusting = 0;
    nam_enable(gp5_param(GP5_P_SLOT) != NAM_SLOTS + 1);
    gp5_led(GP5_LED_RGB(20, 0, 32));
    tone_load();
    nam_start((int)v);
    cursor = nam_current() < 0 ? 0 : nam_current();
}
/* The foot switch: a tap acts when it is let go (the next preset), so that holding it can bypass instead. Bypassed, the
 * tuner is shown (the platform's, 1.1) and the guitar plays dry or not at all (BYPASS); a press ends it. */
#define BYPASS_HOLD_TICKS 50u                        /* 0.5 s */
static uint32_t foot_t0;
static uint8_t foot_down, foot_held;
static unsigned no_presets_until;                    /* a tap with no preset saved: "no presets" in the header */
static void bypass(void)
{
    tuner_sound_until = 0;
    gp5_tuner_sound(gp5_param(GP5_P_BYPASS) == 0);
    if (gp5_tuner_show()) return;
    nam_bypass ^= 1u;
}
static void next_preset(void)
{
    unsigned n = loader_preset_count(), i;
    int c = loader_preset_current_get();
    reset_menu = 0;
    for (i = 1; i <= n; i++) {
        unsigned k = (unsigned)(c < 0 ? (int)i - 1 : c + (int)i) % n;
        if (loader_preset_used_get(k)) {
            editing = adjusting = 0; browsing = 0; page = 2;   /* the PRESET page shows which */
            if (k != (unsigned)c || loader_preset_dirty_get()) loader_preset_load(k);
            return;
        }
    }
    page = 2; browsing = editing = adjusting = 0; no_presets_until = ticks + 150u;
}
void fw_foot_down(void) { foot_down = 1; foot_held = 0; foot_t0 = ticks; }
void fw_foot_up(void)
{
    if (foot_down && !foot_held) next_preset();
    foot_down = 0;
}
void fw_storage_changed(void) { tone_load(); }       /* tone settings from a backup; tone files: nam_poll picks them up */
/* a parameter changed from the computer (gp5_params.h; ids as Launchpad has used them since 1.1) */
void fw_param_changed(unsigned id)
{
    if (id == GP5_P_CAB) nam_cab(gp5_param(GP5_P_CAB) != 0);
    if (id == GP5_P_TAPS) nam_cab_limit((unsigned)gp5_param(GP5_P_TAPS));
    if (id >= GP5_P_GATE && id <= GP5_P_TREBLE) pend_value(id - GP5_P_GATE, (unsigned)gp5_param(id));
    if (id == GP5_P_OUTPUT) pend_value(4, (unsigned)gp5_param(id));
    if (id == GP5_P_INPUT) pend_value(5, (unsigned)gp5_param(id));
    if (id == GP5_P_IR) { pend.ir = (int)gp5_param(GP5_P_IR) - 1; pend.ir_has = 1; pend.on = 1; pend.since = ticks; }
    if (id == GP5_P_SLOT) {                          /* switch, as a push in the bank does (an empty slot: no change) */
        int s = (int)gp5_param(GP5_P_SLOT) - 1;
        if (s == NAM_SLOTS) { nam_enable(0); pend.slot = -2; return; }
        if (s < 0 || nam_slot_ok(s)) { choose(s); browsing = 0; pend.slot = s; pend.on = 1; pend.since = ticks; }
        else { gp5_param_set(GP5_P_SLOT, nam_current() + 1); pend.on = pend.has = pend.ir_has = 0; }   /* a missing capture: nothing of it */
    }
}
/* steps of 0.5 dB -> "-3.5 dB", "+12 dB", "0 dB" */
static void half_db(char *t, int steps)
{
    unsigned n = 0, a = (unsigned)(steps < 0 ? -steps : steps), w = a / 2u;
    if (steps) t[n++] = steps < 0 ? '-' : '+';
    if (w >= 10u) t[n++] = (char)('0' + w / 10u);
    t[n++] = (char)('0' + w % 10u);
    if (a & 1u) { t[n++] = '.'; t[n++] = '5'; }
    t[n++] = ' '; t[n++] = 'd'; t[n++] = 'B'; t[n] = 0;
}
int fw_param_text(unsigned id, int32_t v, char *t)  /* "Off", "-55 dB", "+3 dB", "all", "512 taps" */
{
    unsigned n = 0, a;
    int d;
    if (id == GP5_P_TAPS) {
        if (!v) { t[0] = 'a'; t[1] = 'l'; t[2] = 'l'; t[3] = 0; return 1; }
        gp5_fmt(t, 16, "%ld taps", (long)v); return 1;
    }
    if (id == GP5_P_SLOT) {                          /* "built-in", or the capture's name (15 characters at most) */
        const char *s = v == NAM_SLOTS + 1 ? "none" : v > 0 && nam_slot_ok((int)v - 1) ? nam_slot_name((int)v - 1) : v > 0 ? "empty" : "built-in";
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

/* PARA: turn between pages; on TONE, click to select and adjust rows. */
static int list_len(void) { return blist == 2u ? (int)loader_preset_count() : blist ? (int)NAM_IRS + 1 : (int)NAM_SLOTS + 1; }
static void reset_preset(void);
void fw_para_click(void)
{
    if (reset_menu) {
        if (reset_name_adjusting) { reset_name_adjusting = 0; return; }
        if (reset_adjusting) { reset_adjusting = 0; return; }
        if (reset_choice == 0u) { reset_menu = 0; return; }
        if (reset_choice == 1u) {
            reset_name_choice = 0u;
            if (reset_target >= 0) {
                const char *current = loader_preset_name_get((unsigned)reset_target);
                const char *launchpad_name = gp5_preset_name((unsigned)reset_target);
                preset_name_launchpad[0] = 0;
                unsigned i;
                for (i = 0u; i < 12u && launchpad_name[i]; i++) preset_name_launchpad[i] = launchpad_name[i];
                preset_name_launchpad[i] = 0;
                if (preset_name_launchpad[0]) {
                    unsigned i2;
                    for (i2 = 0u; preset_name_launchpad[i2] && current[i2] == preset_name_launchpad[i2]; i2++) {}
                    if (!preset_name_launchpad[i2] && !current[i2]) reset_name_choice = 0u;
                }
                for (unsigned choice = 1u; choice < PRESET_NAME_CHOICES; choice++) {
                    const char *choice_name = preset_name_option(choice, reset_target);
                    unsigned i;
                    for (i = 0u; choice_name[i] && current[i] == choice_name[i]; i++) {}
                    if (!choice_name[i] && !current[i]) { reset_name_choice = choice; break; }
                }
            }
            reset_name_adjusting = 1u; return;
        }
        if (reset_choice == 2u) { reset_adjusting = 1u; return; }
        reset_menu = 0; reset_preset(); return;
        return;
    }
    if (editing) {
        if (edit_row == 0u) { editing = 0; adjusting = 0; }
        else { adjusting ^= 1u; edit_until = ticks + EDIT_TICKS; }
        return;
    }
    if (!browsing && page == 3u) { editing = 1; adjusting = 0; edit_row = 0; edit_until = ticks + EDIT_TICKS; return; }
    if (!browsing) {                                 /* the list of the page shown, at the one playing */
        browsing = 1; blist = page;
        cursor = blist == 2u ? (loader_preset_current_get() < 0 ? 0 : loader_preset_current_get())
               : blist ? nam_ir_current() + 1 : nam_current() + 1;
        browse_until = ticks + BROWSE_TICKS; return;
    }
    if (blist == 2u) {                               /* a preset */
        if (!loader_preset_used_get((unsigned)cursor)) { show_empty_until = ticks + 100u; browse_until = ticks + BROWSE_TICKS; return; }
        loader_preset_load((unsigned)cursor);
        browsing = 0;
        return;
    }
    if (blist) {                                     /* row 0: NONE; row r: IR r */
        if (cursor > 0 && !nam_ir_ok(cursor - 1)) { show_empty_until = ticks + 100u; browse_until = ticks + BROWSE_TICKS; return; }
        ir_choose(cursor - 1);
        if (cursor > 0 && !nam_cab_is_on()) { nam_cab(1); gp5_param_set(GP5_P_CAB, 1); }   /* an IR picked: heard */
        browsing = 0;
        return;
    }
    if (cursor > 0 && !nam_slot_ok(cursor - 1)) { show_empty_until = ticks + 100u; browse_until = ticks + BROWSE_TICKS; return; }
    gp5_param_set(GP5_P_SLOT, cursor);
    nam_enable(1);
    choose(cursor - 1);
    browsing = 0;
}
static unsigned loader_preset_count(void) { return gp5_preset_count(); }
static int loader_preset_current_get(void) { return gp5_preset_current(); }
static int loader_preset_used_get(unsigned n) { return gp5_preset_used(n); }
static int loader_preset_dirty_get(void) { return gp5_preset_dirty(); }
static const char *loader_preset_name_get(unsigned n) { return gp5_preset_name(n); }
static int loader_preset_save(unsigned n) { return gp5_preset_save(n); }
static int loader_preset_load(unsigned n) { return gp5_preset_load(n); }
static int loader_preset_clear(unsigned n)
{
    static uint8_t current[1024];
    uint8_t empty = 0;
    unsigned id = gp5_preset_record_id(n), base = id & 0xFFFFFF00u, len;
    if (n >= gp5_preset_count()) return 0;
    len = gp5_store_load(base | 0xFFu, current, sizeof current);
    if (len >= 5u) {
        current[4] = 0xFFu;
        if (gp5_store_save(base | 0xFFu, current, len)) return 0;
    }
    if (gp5_store_save(id, &empty, 1u)) return 0;
    gp5_params_init();
    return 1;
}
static const char *preset_title(unsigned n)
{
    static char fallback[16];
    const char *name = loader_preset_name_get(n);
    if (name[0]) return name;
    gp5_fmt(fallback, sizeof fallback, "Preset %u", n + 1u);
    return fallback;
}
static void save_preset(unsigned n)
{
    save_failed = !loader_preset_save(n);
    saved_until = ticks + 150u;
}
static void save_current_preset(void)
{
    int preset = loader_preset_current_get();
    if (preset >= 0 && !loader_preset_save((unsigned)preset)) {
        cursor = preset; save_failed = 1; saved_until = ticks + 150u;
    }
}
static void clear_nam(void)
{
    gp5_param_set(GP5_P_SLOT, NAM_SLOTS + 1);
    nam_enable(0);
}
static void reset_tone(void)
{
    for (unsigned k = 0; k < TN; k++) tone_change(k, tdef[k]);
}
static void reset_preset(void)
{
    if (reset_target < 0 || reset_target != loader_preset_current_get()) return;
    if (!loader_preset_clear((unsigned)reset_target)) {
        cursor = reset_target; save_failed = 1; saved_until = ticks + 150u; return;
    }
    clear_nam(); ir_choose(-1); reset_tone();
}
void fw_para_hold(void)
{
    if (browsing && blist == 2u) { save_preset((unsigned)cursor); browsing = 0; return; }   /* in the presets: save */
    if (browsing || reset_menu || nam_busy() || pend.on) return;
    if (page == 2u) { reset_menu = 1; reset_choice = 0; reset_adjusting = reset_name_adjusting = 0; reset_target = loader_preset_current_get(); return; }
    if (page == 0u) clear_nam();
    else if (page == 1u) ir_choose(-1);
    else { reset_tone(); adjusting = 0; }
    save_current_preset();
}
void fw_para_turn(int detents)
{
    if (reset_menu) {
        if (reset_name_adjusting) {
            if (reset_target >= 0) {
                unsigned step = detents > 0 ? 1u : PRESET_NAME_CHOICES - 1u;
                reset_name_choice = (reset_name_choice + step) % PRESET_NAME_CHOICES;
                gp5_preset_rename((unsigned)reset_target, preset_name_option(reset_name_choice, reset_target));
            }
        } else if (reset_adjusting) {
            if (reset_target >= 0) {
                int index = preset_color_indices[(unsigned)reset_target] + detents;
                preset_color_indices[(unsigned)reset_target] = (uint8_t)((index % 8 + 8) % 8);
                gp5_store_save(STORE_PRESET_COLORS, preset_color_indices, sizeof preset_color_indices);
            }
        } else reset_choice = (unsigned)(((int)reset_choice + detents) % 4 + 4) % 4;
        return;
    }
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
        static const unsigned pages[4] = { 2u, 0u, 1u, 3u };
        int tab = page == 2u ? 0 : page == 3u ? 3 : (int)page + 1;
        page = pages[((tab + detents) % 4 + 4) % 4];
        return;
    }
    cursor = ((cursor + detents) % list_len() + list_len()) % list_len();
    browse_until = ticks + BROWSE_TICKS;
}
void fw_tuner_turn(int detents)
{
    if (!detents) return;
    gp5_param_set(GP5_P_BYPASS, detents > 0 ? 1 : 0);
    gp5_tuner_sound(gp5_param(GP5_P_BYPASS) == 0);
    tuner_sound_until = ticks + 100u;
    if (!tuner_sound_until) tuner_sound_until = 1;
}
void fw_tick(void)                                   /* every 10 ms: the clock for this file */
{
    static unsigned last_knob = 256u;
    static int tracked_preset = -1;
    static uint32_t preset_key;
    static unsigned preset_due;
    int got;
    int preset = loader_preset_current_get();
    unsigned led_index = preset >= 0 && preset < 8 ? preset_color_indices[preset] : 5u;
    rgb_t led = led_index < 8u ? preset_led_colors[led_index] : preset_led_colors[5];
    ticks++;
    if (gp5_knob() != last_knob) {
        if (last_knob <= 255u) volume_until = ticks + 100u;
        last_knob = gp5_knob();
    }
    if (reset_menu && reset_target != loader_preset_current_get()) reset_menu = 0;
    nam_enable(gp5_param(GP5_P_SLOT) != NAM_SLOTS + 1);
    if (foot_down && !foot_held && ticks - foot_t0 >= BYPASS_HOLD_TICKS) { foot_held = 1; bypass(); }
    gp5_led(nam_bypass ? GP5_LED_BYPASS : GP5_LED_RGB(led.r, led.g, led.b));
    if (gp5_tuner_shown()) gp5_tuner_sound(gp5_param(GP5_P_BYPASS) == 0);   /* (changed from the computer meanwhile) */
    if (browsing && (int)(ticks - browse_until) >= 0) browsing = 0;
    if (gp5_param(GP5_P_CAB) != nam_cab_is_on()) gp5_param_set(GP5_P_CAB, nam_cab_is_on());   /* (the IR may switch itself off) */
    if (editing && (int)(ticks - edit_until) >= 0) { editing = 0; adjusting = 0; }
    got = nam_poll();
    if (got >= 0) { save_slot(got); browsing = 0; loading_until = ticks + LOADING_MIN; }   /* an upload landed */
    if (pend.on) {                                   /* a preset's (or the computer's) settings: once its capture plays */
        if (!nam_busy() && (pend.slot == -2 || pend.slot == nam_current())) pend_apply();
        else if (ticks - pend.since > 1000u) { pend.on = pend.has = pend.ir_has = 0; pend.slot = -2; }   /* (10 s: given up) */
    }
    if (!pend.on) {
        if (nam_current_crc() != tone_key && !nam_busy()) tone_apply();       /* another capture: its settings */
        if (!nam_busy() && ir_want() != nam_ir_current()) nam_ir_select(ir_want());   /* its IR (or one just uploaded) */
        if (gp5_param(GP5_P_IR) != nam_ir_current() + 1) gp5_param_set(GP5_P_IR, nam_ir_current() + 1);
        if (!nam_busy() && gp5_param(GP5_P_SLOT) != NAM_SLOTS + 1 && gp5_param(GP5_P_SLOT) != nam_current() + 1) gp5_param_set(GP5_P_SLOT, nam_current() + 1);
    }
    if (preset >= 0 && loader_preset_dirty_get()) {
        uint32_t key = 2166136261u;
        for (unsigned id = 0; id < GP5_NPARAMS; id++)
            if (gp5_param_table[id].flags & GP5_P_PRESET) key = (key ^ (uint32_t)gp5_param(id)) * 16777619u;
        if (preset != tracked_preset || key != preset_key) {
            tracked_preset = preset; preset_key = key; preset_due = ticks + SAVE_TICKS;
        }
        if (!nam_busy() && !pend.on && (int)(ticks - preset_due) >= 0) {
            save_current_preset(); preset_due = ticks + SAVE_TICKS;
        }
    } else tracked_preset = -1;
    if (save_due && (int)(ticks - save_due) >= 0) { save_due = 0; gp5_store_save(STORE_TONE, trec, sizeof trec); }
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
static void back_label(rgb_t c)
{
    box(MARGIN + 3, 3, 6, 1, c); box(MARGIN + 8, 3, 1, 5, c);
    box(MARGIN + 1, 7, 8, 1, c); box(MARGIN + 1, 6, 1, 1, c);
    box(MARGIN + 2, 5, 1, 1, c); box(MARGIN + 1, 8, 1, 1, c); box(MARGIN + 2, 9, 1, 1, c);
    text(MARGIN + 13, 12, &gp5_font_sans_12, "BACK", c);
}
static void num2(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); }
static void draw_nav(unsigned active)
{
    char preset_label[12] = " ";
    const char *labels[] = { preset_label, "NAM", "IR", "TONE" };
    const gp5_font_t *f = &gp5_font_sans_12;
    int widths[4], x = MARGIN;
    int preset = loader_preset_current_get();
    if (preset >= 0) {
        unsigned n = (unsigned)preset + 1u;
        gp5_fmt(preset_label, sizeof preset_label, "PRESET %u", n);
    }
    for (unsigned i = 0; i < 4u; i++) widths[i] = gp5_text_width(f, labels[i]);
    for (unsigned i = 0; i < 4u; i++) {
        int cell = widths[i] + 4;
        int has_item = (i == 1u && !nam_busy() && gp5_param(GP5_P_SLOT) != NAM_SLOTS + 1) ||
                       (i == 2u && nam_ir_current() >= 0 && nam_cab_is_on()) ||
                       (i == 3u && !nam_busy() && tone_key == nam_current_crc() && tone_changed());
        rgb_t c = has_item || i == active ? interface_accent() : DIM;
        if (i == 0u) {
            if (i == active) box(x + 2, 3, widths[i], 10, preset_color(preset));
            else box(x, 1, cell, 14, preset_color(preset));
        }
        if (i == active) {
            box(x, 1, cell, 1, interface_accent());
            box(x, HEAD_H - 2, cell, 1, interface_accent());
            box(x, 1, 1, HEAD_H - 2, interface_accent());
            box(x + cell - 1, 1, 1, HEAD_H - 2, interface_accent());
        }
        text(x + 2, 12, f, labels[i], i == 0u ? BLACK : c);
        x += cell + 2;
    }
}

static void draw_head(enum ui_mode mode)
{
    char r[10] = "00 / 00", l[12] = "LOADING 00";
    const gp5_font_t *f = &gp5_font_sans_12;
    bh = HEAD_H; fill(BG);
    if (mode == UI_SETTINGS) {
        text(MARGIN, 12, f, "PRESET", interface_accent());
        text(W - MARGIN - gp5_text_width(f, "SETTINGS"), 12, f, "SETTINGS", DIM);
    } else if (mode == UI_TONE) {
        draw_nav(3);
    } else if (mode == UI_TAB_PREVIEW) {
        draw_nav(page == 2u ? 0u : page + 1u);
    } else if (mode == UI_NAME_BANK) {
        text(MARGIN, 12, f, "NAME", interface_accent());
        text(W - MARGIN - gp5_text_width(f, "push to choose"), 12, f, "push to choose", DIM);
    } else if (mode == UI_SAVED) {                          /* a preset saved (or not) */
        char m[12] = "SAVED P0";
        m[7] = (char)('1' + (cursor < 0 ? 0 : cursor));
        text(MARGIN, 12, f, save_failed ? "NOT SAVED" : m, interface_accent());
    } else if (mode == UI_BROWSE) {
        const char *h = blist == 2u ? "hold to save" : "push to choose";
        text(MARGIN, 12, f, blist == 2u ? "PRESETS" : blist ? "IRS" : "NAMS", blist == 2u ? preset_color(cursor) : interface_accent());
        text(W - MARGIN - gp5_text_width(f, h), 12, f, h, DIM);
    } else {
        int s = page == 2u ? loader_preset_current_get() : page ? nam_ir_current() : nam_current();
        const char *lab = mode == UI_BYPASS ? "BYPASS" : page == 2u ? "PRESET" : page ? "IR" : "NAM";
        if (mode == UI_LOADING) { num2(l + 8, nam_current() + 1); text(MARGIN, 12, f, nam_current() < 0 ? "LOADING" : l, interface_accent()); }
        else if (mode == UI_PLAY) draw_nav(page == 2u ? 0u : page + 1u);
        else text(MARGIN, 12, f, lab, mode == UI_BYPASS ? DIM : interface_accent());
        if (mode != UI_PLAY && page == 2u) {               /* P3, P3* (changed since), or none */
            char pn[4] = "P0*";
            const char *e = (int)(ticks - no_presets_until) < 0 ? "none saved" : s < 0 ? "none" : pn;
            pn[1] = (char)('1' + (s < 0 ? 0 : s)); if (!loader_preset_dirty_get()) pn[2] = 0;
            text(W - MARGIN - gp5_text_width(f, e), 12, f, e, DIM);
        } else if (mode != UI_PLAY && s < 0) { const char *e = page ? "none" : "built-in"; text(W - MARGIN - gp5_text_width(f, e), 12, f, e, DIM); }
        else if (mode != UI_PLAY) { num2(r, s + 1); num2(r + 5, page ? (int)NAM_IRS : NAM_SLOTS); text(W - MARGIN - gp5_text_width(f, r), 12, f, r, DIM); }
    }
    gp5_blit(0, 0, W, HEAD_H, band);
}

/* the name, large, at offset `off` pixels to the left (scrolling). Drawn and sent in NAME_STRIPS strips, one per
 * main-loop pass: the whole area at once (14 KB to the screen) made passes of 13-18 ms, during which USB waited.
 * A frame (name, offset, colour) is finished before the next one starts, so a strip never shows another offset. */
#define NAME_STRIPS 3u
#define STRIP_ROWS (NAME_H / NAME_STRIPS)
static struct { const char *s; int off; rgb_t c; unsigned next; } nf = { 0, 0, { 0, 0, 0 }, NAME_STRIPS };
static void name_frame(const char *s, int off, rgb_t c) { nf.s = s; nf.off = off; nf.c = c; nf.next = 0; }
static int name_strip(void)                          /* the next strip of the frame; 1 while more are left */
{
    unsigned k = nf.next;
    int baseline = page == 2u ? 29 : 33;
    if (k >= NAME_STRIPS) return 0;
    bh = STRIP_ROWS; fill(BG);
    gp5_draw_text(band, W, STRIP_ROWS, MARGIN - nf.off, baseline - (int)nam_barlow_condensed_32.base - (int)(k * STRIP_ROWS),
                  &nam_barlow_condensed_32, nf.s, rgb(nf.c));
    if (page == 2u) {
        const gp5_font_t *small = &gp5_font_sans_12;
        int detail_baseline = 46 - (int)(k * STRIP_ROWS);
        const char *capture = gp5_param(GP5_P_SLOT) == NAM_SLOTS + 1 ? "" : nam_name();
        int ir = nam_ir_current();
        const char *ir_name = ir >= 0 ? nam_ir_name(ir) : "";
        if (capture && capture[0]) {
            text(MARGIN, detail_baseline, small, capture, INK);
            detail_baseline += 12;
        }
        if (ir_name && ir_name[0]) text(MARGIN, detail_baseline, small, ir_name, INK);
    }
    box(0, 0, MARGIN, STRIP_ROWS, BG); box(W - MARGIN, 0, MARGIN, STRIP_ROWS, BG);   /* framed by the margins */
    gp5_blit(0, NAME_Y + k * STRIP_ROWS, W, STRIP_ROWS, band);
    return ++nf.next < NAME_STRIPS;
}

/* where a scrolling name is: pause, slide (eased), pause, slide back; 0 when it fits */
static int scroll_off(const gp5_font_t *font, const char *s, unsigned t)
{
    int d = gp5_text_width(font, s) - (W - 2 * MARGIN);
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

/* input meter (-48 .. 0 dBFS) and the volume; or a progress bar while switching */
static unsigned meter;                               /* 0..128, falls slowly */
int fw_tuner_overlay(int force)
{
    static int active, shown = -1;
    int value = gp5_param(GP5_P_BYPASS);
    const char *label = value ? "MUTED" : "PASS THROUGH";
    const gp5_font_t *font = &nam_barlow_condensed_32;
    if (gp5_text_width(font, label) > W - 2 * MARGIN) font = &nam_barlow_condensed_16;
    if (!tuner_sound_until || (int)(ticks - tuner_sound_until) >= 0) { active = 0; return 0; }
    if (force || !active || shown != value) {
        bh = GP5_SCREEN_H;
        fill(BG);
        text((W - gp5_text_width(&gp5_font_sans_12, "TUNER SOUND")) / 2, 12, &gp5_font_sans_12, "TUNER SOUND", interface_accent());
        text((W - gp5_text_width(font, label)) / 2, 55, font, label, INK);
        gp5_blit(0, 0, W, GP5_SCREEN_H, band);
    }
    active = 1; shown = value;
    return 1;
}
static void draw_volume(void)
{
    char value[5];
    unsigned pct = (gp5_knob() * 100u + 127u) / 255u;
    unsigned n = 0;
    if (pct >= 100u) value[n++] = '1';
    if (pct >= 10u) value[n++] = (char)('0' + pct / 10u % 10u);
    value[n++] = (char)('0' + pct % 10u);
    value[n++] = '%';
    value[n] = 0;
    bh = HEAD_H;
    fill(BG);
    text((W - gp5_text_width(&gp5_font_sans_12, "VOLUME")) / 2, 12, &gp5_font_sans_12, "VOLUME", interface_accent());
    gp5_blit(0, 0, W, HEAD_H, band);
    bh = NAME_H;
    fill(BG);
    text((W - gp5_text_width(&nam_barlow_condensed_32, value)) / 2, 39, &nam_barlow_condensed_32, value, INK);
    gp5_blit(0, NAME_Y, W, NAME_H, band);
    bh = FOOT_H;
    fill(BG);
    gp5_blit(0, FOOT_Y, W, FOOT_H, band);
}
static void tone_text(char *b, unsigned k, unsigned v);
static void draw_adjust_overlay(void)
{
    bh = GP5_SCREEN_H;
    fill(BG);
    if (reset_adjusting) {
        text((W - gp5_text_width(&gp5_font_sans_12, "COLOR")) / 2, 12, &gp5_font_sans_12, "COLOR", interface_accent());
        if (reset_target >= 0) {
            unsigned index = preset_color_indices[(unsigned)reset_target];
            if (index >= 8u) index = (unsigned)reset_target;
            for (unsigned option = 0u; option < 8u; option++) {
                unsigned col = option & 3u, row = option >> 2u;
                int x = 8 + (int)col * 38;
                int y = 24 + (int)row * 30;
                box(x, y, 30, 22, preset_colors[option]);
                if (option == index) {
                    box(x - 3, y - 3, 36, 2, INK);
                    box(x - 3, y + 23, 36, 2, INK);
                    box(x - 3, y - 1, 2, 24, INK);
                    box(x + 31, y - 1, 2, 24, INK);
                }
            }
        }
    } else if (editing) {
        uint8_t v[TN]; char val[12];
        unsigned k = trow[edit_row - 1u];
        tone_get(v); tone_text(val, k, v[k]);
        static const char *const lab[TN] = { "GATE", "BASS", "MID", "TREBLE", "OUTPUT", "INPUT" };
        unsigned label = k;
        const char *title = lab[label];
        text((W - gp5_text_width(&gp5_font_sans_12, title)) / 2, 12, &gp5_font_sans_12, title, interface_accent());
        text((W - gp5_text_width(&nam_barlow_condensed_32, val)) / 2, 55, &nam_barlow_condensed_32, val, INK);
    }
    gp5_blit(0, 0, W, GP5_SCREEN_H, band);
}
static void draw_foot(unsigned mode)
{
    unsigned w, p = nam_take_peak(), l16 = 0, m;
    bh = FOOT_H; fill(BG);
    if (p) { unsigned b = 31u - (unsigned)__builtin_clz(p); l16 = b * 16u + (b >= 4 ? (p >> (b - 4)) & 15u : 0u); }
    m = l16 > 23u * 16u ? l16 - 23u * 16u : 0u;       /* log2 above 2^23 (-48 dB) in 1/16 */
    if (m > 128u) m = 128u;
    meter = m >= meter ? m : (meter > 3u ? meter - 3u : 0u);
    if (mode == UI_LOADING) {
        w = W * nam_progress() / 255u;
        box(0, FOOT_H - 3, W, 3, TRACK); box(0, FOOT_H - 3, (int)w, 3, interface_accent());
    } else {
        w = W * meter / 128u;
        box(0, FOOT_H - 3, W, 3, TRACK);
        box(0, FOOT_H - 3, (int)w, 3, mode == UI_BYPASS ? GHOST : interface_accent());
    }
    gp5_blit(0, FOOT_Y, W, FOOT_H, band);
}

/* the bank: three rows around the cursor, the highlighted one filled */
/* the bank: three rows (the one picked in the middle) and the row of background below them, drawn and sent one per
 * main-loop pass (all at once was 20 KB to the screen in one pass). A frame is drawn for the cursor it started with. */
static struct { int cursor; unsigned next; } bf = { 0, 4u };
static void row_cap(int s, const char **name, int *ok, int *playing)
{
    *ok = s == 0 || nam_slot_ok(s - 1);
    *name = s == 0 ? "built-in" : *ok ? nam_slot_name(s - 1) : "empty";
    *playing = gp5_param(GP5_P_SLOT) != NAM_SLOTS + 1 && s == nam_current() + 1;
}
static void row_ir(int r, const char **name, int *ok, int *playing)   /* row 0: NONE; row r: IR r */
{
    *ok = r == 0 || nam_ir_ok(r - 1);
    *name = r == 0 ? "none" : *ok ? nam_ir_name(r - 1) : "empty";
    *playing = r == nam_ir_current() + 1;
}
static void row_preset(int n, const char **name, int *ok, int *playing)
{
    *ok = loader_preset_used_get((unsigned)n);
    *name = !*ok ? "empty" : preset_title((unsigned)n);
    *playing = n == loader_preset_current_get();
}
static int bank_row(void)                            /* the next row of the frame; 1 while more are left */
{
    unsigned k = bf.next;
    if (k >= 4u) return 0;
    if (k < 3u) {
        int len = list_len(), s = (bf.cursor + (int)k - 1 + len) % len;
        int hl = browsing && k == 1u, ok, playing;
        char n[4] = "00 ";
        const char *name;
        if (blist == 2u) row_preset(s, &name, &ok, &playing); else if (blist) row_ir(s, &name, &ok, &playing); else row_cap(s, &name, &ok, &playing);
        if (!ok && hl && (int)(ticks - show_empty_until) < 0) name = "nothing to load";
        rgb_t row_accent = blist == 2u ? preset_color(s) : interface_accent();
        bh = ROW_H; fill(hl ? row_accent : BG);
        if (blist != 2u && s == 0) { n[0] = '-'; n[1] = '-'; } else num2(n, blist == 2u ? s + 1 : s);
        text(MARGIN, 16, &nam_barlow_condensed_16, n, hl ? ONACCENT : DIM);
        text(MARGIN + 26, 16, &nam_barlow_condensed_16, name, hl ? ONACCENT : (ok ? INK : GHOST));
        box(W - MARGIN - 12, 0, MARGIN + 12, ROW_H, hl ? row_accent : BG);           /* long names end before the dot */
        if (playing) box(W - MARGIN - 5, 8, 5, 5, hl ? ONACCENT : row_accent);   /* the one playing */
        gp5_blit(0, HEAD_H + k * ROW_H, W, ROW_H, band);
    } else {                                                                      /* the row left at the bottom */
        bh = GP5_SCREEN_H - HEAD_H - 3u * ROW_H; fill(BG);
        gp5_blit(0, HEAD_H + 3u * ROW_H, W, bh, band);
    }
    return ++bf.next < 4u;
}

/* the TONE page: GATE, BASS, MID, TREBLE of the capture playing, a row each (16 px), drawn one at a time */
#define TROW_H 16
static void tone_text(char *b, unsigned k, unsigned v)   /* "OFF", "-55 dB", "+3 dB", "0 dB" */
{
    if (k >= 4u) { half_db(b, (int)v - (int)(k == 4u ? LV_OUT0 : LV_IN0)); return; }
    int d = k == 0 ? -(91 - (int)v) : (int)v - (int)NAM_EQ_FLAT, a = d < 0 ? -d : d, n = 0;
    if (k == 0 && v == 0) { b[0] = 'O'; b[1] = 'F'; b[2] = 'F'; b[3] = 0; return; }
    if (d) b[n++] = d < 0 ? '-' : '+';
    if (a >= 10) b[n++] = (char)('0' + a / 10);
    b[n++] = (char)('0' + a % 10); b[n++] = ' '; b[n++] = 'd'; b[n++] = 'B'; b[n] = 0;
}
static unsigned tone_top(void) { return edit_row < 4u ? 0u : edit_row - 3u; }   /* the first row shown (4 fit) */
static void draw_tone_row(unsigned row, const uint8_t v[TN])
{
    static const char *const lab[TN] = { "GATE", "BASS", "MID", "TREBLE", "OUTPUT", "INPUT" };
    unsigned k = row ? trow[row - 1u] : 0u;
    char val[12], show[16];
    const gp5_font_t *f = &gp5_font_sans_12;
    int sel = editing && row == edit_row, adj = sel && adjusting, i = 0, j = 0;
    rgb_t fg = sel && !adj ? ONACCENT : adj ? interface_accent() : DIM, fv = sel && !adj ? ONACCENT : adj ? interface_accent() : INK;
    if (row) tone_text(val, k, v[k]); else val[0] = 0;
    if (adj) show[i++] = '<', show[i++] = ' ';
    while (val[j]) show[i++] = val[j++];
    if (adj) show[i++] = ' ', show[i++] = '>';
    show[i] = 0;
    bh = TROW_H; fill(sel && !adj ? interface_accent() : BG);
    if (adj) { box(0, 0, 3, TROW_H, interface_accent()); }
    if (row) text(MARGIN, 12, f, lab[k], fg); else back_label(fg);
    text(W - MARGIN - gp5_text_width(f, show), 12, f, show, fv);
    gp5_blit(0, HEAD_H + (int)(row - tone_top()) * TROW_H, W, TROW_H, band);
}
static void draw_reset_row(unsigned row)
{
    int selected = row < 4u && row == reset_choice;
    rgb_t row_accent = selected ? interface_accent() : BG;
    bh = TROW_H; fill(row_accent);
    if (row == 0u) back_label(selected ? ONACCENT : INK);
    else if (row == 1u) text(MARGIN, 12, &gp5_font_sans_12, "NAME", selected ? ONACCENT : INK);
    else if (row == 2u) text(MARGIN, 12, &gp5_font_sans_12, "COLOR", selected ? ONACCENT : INK);
    else text(MARGIN, 12, &gp5_font_sans_12, "CLEAR PRESET", selected ? ONACCENT : INK);
    gp5_blit(0, HEAD_H + row * TROW_H, W, TROW_H, band);
}
static void draw_preset_name_row(int row)
{
    int choice = (int)reset_name_choice + row - 1;
    choice = (choice % (int)PRESET_NAME_CHOICES + (int)PRESET_NAME_CHOICES) % (int)PRESET_NAME_CHOICES;
    const char *name = preset_name_option((unsigned)choice, reset_target);
    bh = ROW_H;
    fill(row == 1u ? interface_accent() : BG);
    text(MARGIN, 16, &nam_barlow_condensed_16, name, row == 1u ? ONACCENT : INK);
    if (row == 1u) box(W - MARGIN - 5, 8, 5, 5, ONACCENT);
    gp5_blit(0, HEAD_H + (row - 1) * ROW_H, W, ROW_H, band);
}

int fw_draw(int force)
{
    static unsigned sh_mode = UI_UNKNOWN, sh_cur = 99, sh_cursor = 99, sh_emp, sh_foot, part, sh_volume = 256u, sh_volume_active = 0, volume_was_active = 0;
    static unsigned names_at = (unsigned)-1;
    static unsigned name_next, sh_name_choice = 99u;
    static int sh_off = -1;
    static unsigned name_t0;                         /* a new name starts its scrolling from the start */
    static uint32_t sh_tone = 0xFFFFFFFFu, names_key, sh_names;
    if (!browsing && page == 0u) { blist = 0u; cursor = nam_current() + 1; }
    if (!browsing && page == 1u) { blist = 1u; cursor = nam_ir_current() + 1; }
    enum ui_mode mode = reset_name_adjusting ? UI_NAME_BANK
                  : reset_adjusting || adjusting ? UI_ADJUST
                  : reset_menu ? UI_SETTINGS : (int)(ticks - saved_until) < 0 ? UI_SAVED : browsing ? UI_BROWSE : page == 0u || page == 1u ? UI_TAB_PREVIEW : page == 3u ? UI_TONE
                  : (nam_busy() || (int)(ticks - loading_until) < 0) ? UI_LOADING : nam_bypass ? UI_BYPASS : UI_PLAY;
    unsigned cur = (unsigned)(nam_current() + 1) | (unsigned)(nam_ir_current() + 1) << 8 | page << 16 | blist << 18
                 | (unsigned)nam_cab_is_on() << 20 | (unsigned)(loader_preset_current_get() + 1) << 21 | (unsigned)loader_preset_dirty_get() << 25
                 | (unsigned)((int)(ticks - no_presets_until) < 0) << 26 | (unsigned)(gp5_param(GP5_P_SLOT) == NAM_SLOTS + 1) << 27
                 | (unsigned)(!nam_busy() && tone_key == nam_current_crc() && tone_changed()) << 28,
             emp = (int)(ticks - show_empty_until) < 0,
             volume_active = volume_until && (int)(ticks - volume_until) < 0;
    if (names_at != ticks) {
        names_at = ticks; names_key = 2166136261u;
        for (unsigned slot = 0; slot < loader_preset_count(); slot++) {
            const char *name = loader_preset_name_get(slot);
            names_key = (names_key ^ (unsigned)loader_preset_used_get(slot)) * 16777619u;
            while (*name) names_key = (names_key ^ (uint8_t)*name++) * 16777619u;
            names_key = (names_key ^ 0xffu) * 16777619u;
        }
    }
    if (volume_active) {
        static unsigned sh_volume_overlay = 256u;
        volume_was_active = 1;
        if (force || gp5_knob() != sh_volume_overlay || sh_volume_overlay == 256u) {
            draw_volume(); sh_volume_overlay = gp5_knob(); sh_volume = gp5_knob(); sh_volume_active = 1; return 1;
        }
        return 0;
    }
    if (volume_was_active) {
        volume_was_active = 0;
        bh = NAME_H;
        fill(BG);
        gp5_blit(0, 0, W, NAME_H, band);
        bh = FOOT_H;
        fill(BG);
        gp5_blit(0, FOOT_Y, W, FOOT_H, band);
        sh_mode = UI_UNKNOWN; sh_cur = 99; sh_volume = gp5_knob(); sh_volume_active = 0;
        sh_off = -1;
        nf.next = NAME_STRIPS;
        bf.next = 4u;
        return 1;
    }
    if (mode == UI_ADJUST) {
        int entering = sh_mode != UI_ADJUST;
        if (entering) { sh_mode = UI_ADJUST; sh_cur = cur; sh_volume = gp5_knob(); sh_volume_active = volume_active; }
        static uint32_t sh_adjust_key;
        uint32_t adjust_key;
        if (reset_adjusting) adjust_key = 0x10000u | preset_color_indices[(unsigned)reset_target];
        else {
            uint8_t v[TN]; tone_get(v);
            adjust_key = 0x20000u | ((uint32_t)edit_row << 8) | v[trow[edit_row - 1u]];
        }
        if (force || entering || adjust_key != sh_adjust_key) { sh_adjust_key = adjust_key; draw_adjust_overlay(); return 1; }
        return 0;
    }
    if (force || mode != sh_mode || cur != sh_cur ||
        (names_key != sh_names && ((mode == UI_BROWSE && blist == 2u) || (mode == UI_PLAY && page == 2u)))) {
        if (cur != sh_cur || mode == UI_LOADING || names_key != sh_names) name_t0 = ticks;
        draw_head(mode); sh_mode = mode; sh_cur = cur; sh_volume = gp5_knob(); sh_volume_active = volume_active; sh_names = names_key;
        sh_off = -1; sh_cursor = 99; sh_tone = 0xFFFFFFFFu;   /* the rest follows on the next passes */
        sh_name_choice = 99u;
        nf.next = NAME_STRIPS;                       /* (a name frame half sent is started again) */
        bf.next = 4u;                                /* (and a bank frame) */
        return 1;
    }
    if ((mode == UI_PLAY || mode == UI_TONE || mode == UI_SETTINGS) && (gp5_knob() != sh_volume || volume_active != sh_volume_active)) {
        draw_head(mode); sh_volume = gp5_knob(); sh_volume_active = volume_active; return 1;
    }
    if (mode == UI_NAME_BANK) {
        if (reset_name_choice != sh_name_choice) { sh_name_choice = reset_name_choice; name_next = 0u; }
        if (name_next < 3u) { draw_preset_name_row((int)name_next + 1); name_next++; return 1; }
        if (name_next == 3u) {
            bh = GP5_SCREEN_H - HEAD_H - 3u * ROW_H; fill(BG);
            gp5_blit(0, HEAD_H + 3u * ROW_H, W, bh, band);
            name_next++;
        }
        return 0;
    }
    if (mode == UI_SETTINGS) {
        static unsigned next, sh_reset_adjusting = 99u, sh_reset_name_adjusting = 99u, sh_reset_color = 99u;
        unsigned reset_color = reset_target >= 0 ? preset_color_indices[(unsigned)reset_target] : 99u;
        if (reset_choice != sh_cursor || reset_adjusting != sh_reset_adjusting || reset_name_adjusting != sh_reset_name_adjusting || reset_color != sh_reset_color) {
            sh_cursor = reset_choice; sh_reset_adjusting = reset_adjusting; sh_reset_name_adjusting = reset_name_adjusting; sh_reset_color = reset_color; next = 0;
        }
        if (next < 4u) { draw_reset_row(next++); return next < 4u; }
        return 0;
    }
    if (mode == UI_TONE) {                                 /* the TONE page: a changed row redrawn per pass */
        static unsigned sh_adj = 99, sh_editing = 99, next;
        uint8_t v[TN]; uint32_t key; unsigned k;
        tone_get(v);
        key = 2166136261u;
        for (k = 0; k < TN; k++) key = (key ^ v[k]) * 16777619u;
        key ^= tone_top() << 28;
        if (key != sh_tone || adjusting != sh_adj || editing != sh_editing || edit_row != sh_cursor) {
            if (adjusting != sh_adj) { sh_adj = adjusting; draw_head(4); return 0; }   /* its hint */
            sh_tone = key; sh_cursor = edit_row; sh_editing = editing; next = 0;
        }
        for (k = next; k < 4; k++) { draw_tone_row(tone_top() + k, v); next = k + 1; return 0; }
        return 0;
    }
    if (mode == UI_BROWSE || mode == UI_TAB_PREVIEW) {
        if (bf.next < 4u) return bank_row();         /* the frame on its way first */
        if ((unsigned)cursor != sh_cursor || emp != sh_emp) { bf.cursor = cursor; bf.next = 0; sh_cursor = (unsigned)cursor; sh_emp = emp; return bank_row(); }
        return 0;
    }
    if (part++ & 1u) {                               /* name and footer take turns */
        int pc = loader_preset_current_get();
        const char *n = page == 2u ? (pc < 0 ? "no preset" : preset_title((unsigned)pc))
                  : page ? (nam_ir_current() >= 0 ? nam_ir_name(nam_ir_current()) : "no IR")
                  : gp5_param(GP5_P_SLOT) == NAM_SLOTS + 1 ? "no NAM" : nam_name();
        const gp5_font_t *font = &nam_barlow_condensed_32;
        int off = scroll_off(font, n, ticks - name_t0);
        rgb_t c = mode == UI_BYPASS || (page == 0u && gp5_param(GP5_P_SLOT) == NAM_SLOTS + 1) || (page == 1u && (nam_ir_current() < 0 || !nam_cab_is_on())) || (page == 2u && pc < 0) ? GHOST : INK;   /* not heard: grey */
        if (nf.next < NAME_STRIPS) return name_strip();   /* the frame on its way first (more to do: say so) */
        if (off != sh_off) { name_frame(n, off, c); sh_off = off; return name_strip(); }
    } else if (ticks - sh_foot >= 3u) {              /* ~30 times a second */
        draw_foot(mode); sh_foot = ticks;
    }
    return 0;
}
