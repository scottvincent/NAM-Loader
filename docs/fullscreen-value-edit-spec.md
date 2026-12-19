# Full-screen value editing overlay specification

## Purpose

Recreate the NAM Loader's full-screen value editor on another branch or implementation. The editor replaces the normal page UI while a value is being adjusted, provides immediate visual and DSP feedback, and returns to focused TONE row editing when adjustment finishes.

This specification describes behavior and layout, not a required source layout or function names. Preserve the existing control conventions unless the target branch already defines incompatible versions.

## Platform assumptions

- Display: 128 x 128 pixels.
- Firmware tick: 10 ms per tick.
- PARA encoder:
  - `turn` reports signed detents.
  - `click` is a short press.
  - `hold` is a separate event.
- The active tone has six editable values: Gate, Bass, Mid, Treble, Output, and Input.
- Values must clamp to each setting's declared minimum and maximum.
- A changed setting may update the live DSP immediately and schedule persistence rather than requiring a separate Save action.

## Reference implementation

The existing behavior is implemented in:

- State and constants: [nds32/firmware.c](nds32/firmware.c#L50)
- PARA click and row/overlay entry: [nds32/firmware.c](nds32/firmware.c#L349)
- PARA turn behavior: [nds32/firmware.c](nds32/firmware.c#L482)
- Full-screen adjustment renderer: [nds32/firmware.c](nds32/firmware.c#L763)
- UI mode precedence and cached redraw: [nds32/firmware.c](nds32/firmware.c#L928)
- User-flow summary and screenshots: [docs/ui-flow.md](docs/ui-flow.md)

## User-visible behavior

### Enter row editing

When on the TONE page and PARA is clicked, enter row-selection mode:

- No normal TONE page remains visible as the primary layout.
- Selection starts on the `BACK` row.
- Turning PARA moves the highlight in a circular, bounded list:
  `BACK -> GATE -> BASS -> MID -> TREBLE -> OUTPUT -> INPUT -> BACK`.
- Clicking:
  - `BACK`: exits row editing and returns to the normal TONE page.
  - A setting: enters full-screen adjustment for that setting.

### Enter full-screen adjustment

The first time a setting is clicked while row editing:

1. Stop rendering the normal TONE header, value rows, and footer.
2. Fill the entire 128 x 128 display with the page background color.
3. Render the setting label centered horizontally near the top.
4. Render the current formatted value centered horizontally in the large value font, centered in the lower/central region of the overlay.
5. Mark the UI mode as `ADJUST` so subsequent render passes do not accidentally use the normal TONE layout.
6. Reset the 10-second adjustment inactivity timer.

No prompt, confirmation, card border, or other normal page chrome may remain visible.

### Adjust a value

While the full-screen overlay is active:

- Turning PARA changes the selected value by one detent, positive or negative.
- Apply the change immediately to the active tone/DSP.
- Format and redraw the large value immediately.
- Reset the inactivity timer after every turn.
- Clamp out-of-range values.
- Schedule persistence 2 seconds after the last change. This is a debounce, not a save on every detent.
- Do not navigate pages or move the selected row while adjusting.

Clicking PARA exits the full-screen overlay and returns to TONE row-selection mode with the same setting selected.

### Stop row editing

If row-selection mode remains open after adjustment, it expires after 10 seconds without encoder interaction and returns to the normal TONE page.

The 10-second timer should cover:

- Entering row selection.
- Clicking a setting.
- Turning or clicking while in adjustment.

Turning while merely moving the selected row should not accidentally leave the timer extended; clicking or adjustment turns should restart it.

## Overlay layout

Use the existing app's font, color, and spacing conventions. The recreation must match the surrounding UI's visual language rather than introducing a generic modal style.

The existing implementation is a 128-pixel-wide surface with these positions:

| Element | Existing layout |
|---|---|
| Full-screen background | Entire 128 x 128 surface |
| Setting label | Sans 12px font, vertically near y=12, horizontally centered |
| Formatted value | Barlow Condensed 32px font, vertically near y=55, horizontally centered |

The label and value must remain one line and be horizontally and vertically contained at all supported values and screen sizes. Prefer title/value exact-width centering over fixed left positions.

Use the active preset or interface accent color for the setting label. Use the primary ink color for the large value.

## Formatting

Format values consistently with the rest of the TONE UI:

- Gate at 0: `OFF`.
- Gate otherwise: signed dB value, for example `+3 dB` or `-12 dB`.
- Bass, Mid, and Treble: signed dB values relative to flat.
- Output and Input: half-dB steps and signed/decimal dB text with the tenth always shown, for example `+2.0 dB`, `-0.5 dB`, or `0.0 dB`.

Keep the formatting function shared with the normal TONE row and parameter-text export so text cannot drift between views.

## Drawing and update behavior

Use one explicit UI state/mode for full-screen adjustment. The renderer must give this mode precedence over:

1. Normal TONE and other page layouts.
2. Browse/list overlays.
3. Settings menus.
4. Saved, loading, bypass, tuner, and status rendering.

During active adjustment, draw the overlay only when needed:

- Entering adjustment.
- The selected setting or backing value changes.
- `force` redraw or display reset is requested.

Do not redraw continuously while the displayed value is unchanged. Preserve smooth live updates when a value changes.

Blit one complete 128 x 128 frame for entry and redraw. The renderer must not compose the normal TONE header/footer beneath the overlay.

On exit, invalidate cached display mode state so the normal TONE row-selection frame is redrawn and cannot retain stale overlay data.

## State rules

Maintain separate state for:

- Whether row editing is active.
- Which row is selected.
- Whether the selected setting is currently adjusting.
- The adjustment inactivity deadline.

A row-edit state must be independent from ordinary list browsing. Entering adjustment must set:

- `editing = true`.
- `adjusting = true`.
- `selected_row = setting row`.
- `edit_deadline = now + 100 ticks`.

Leaving adjustment to row selection sets `adjusting = false`, retains `editing = true`, retains the selected row, and refreshes the deadline.

Leaving row editing sets:

- `editing = false`.
- `adjusting = false`.
- clears the adjustment deadline.

When the deadline expires, return to the normal page as row editing ends.

## Input rules

| State | PARA turn | PARA click |
|---|---|---|
| Normal TONE page | Move between normal pages | Enter TONE row-selection mode |
| TONE row selection | Move highlight through `BACK` and settings | `BACK`: exit; setting: enter full-screen adjustment |
| Full-screen adjustment | Change the selected value and refresh timeout | Exit adjustment to row selection |
| Any unrelated overlay/menu/list | Preserve existing state and control behavior | Do not accidentally enter TONE editing |

Ignore PARA hold as a normal adjustment action. Hold behavior belongs to the existing page/menu system and must not launch adjustment.

## Value ownership and persistence

Changing a value in the overlay must:

- Read the tone record owned by the currently active capture.
- Update the in-memory value.
- Update Gate/EQ live processing immediately.
- Update Output/Input live processing immediately.
- Update exported GP5 parameter values as applicable.
- Associate the tone with the active capture if it did not already have an owned record.
- Schedule the tone preset/save debounce.

A 2-second quiet period after the last change is the existing save/debounce interval. Do not show a full-screen status screen for successful save during adjustment.

## Volume knob overlay

The Volume knob also uses a temporary full-screen overlay:

- Any change to `gp5_knob()` activates the overlay immediately.
- It fills the complete display and shows `VOLUME` above the knob percentage.
- The percentage is formatted as `0%` through `100%`, with no leading zero: one digit below 10, two digits through 99, and three digits at 100.
- Every knob change resets the timeout to 1 second.
- At timeout, the overlay disappears and the exact prior UI mode is restored, including browsing, row editing, active adjustment, pages, or temporary status states.
- The Volume overlay has rendering precedence only while active; it must not change underlying state or navigation.
- Turning the knob in row editing or full-screen PARA adjustment may temporarily replace the adjustment view, then return to it after 1 second.

## Integration and regression checks

The recreated branch must pass these checks:

1. From TONE, click PARA: `BACK` is selected.
2. Turn PARA until a setting is selected and click: the normal TONE UI disappears completely.
3. The full-screen screen shows the setting label and current value.
4. Turn PARA positively and negatively: the value changes immediately and stays clamped at limits.
5. Click PARA while adjusting: return to row selection, with the same setting selected.
6. Leave row selection idle for 10 seconds: return to the normal TONE page.
7. Rapid turns: display updates during editing and only one debounced save is scheduled after the edit stops changing.
8. Change settings in the overlay, switch captures/presets, or load external values: active values and ownership remain associated with the correct capture.
9. Reset/hold, browse, and tuner/bypass events do not remain hidden behind a stale full-screen overlay.
10. Rotating the page or changing display state outside adjustment produces no stale full-screen frame.
11. Moving the Volume knob shows a full-screen percentage and resets the 1-second timeout on every change.
12. After Volume timeout, the previous browse, page, row-edit, or adjustment screen is restored without stale overlay data.

## Acceptance output

On completion, provide:

- The changed state machine and entry/exit points.
- The complete-screen renderer implementation.
- Shared value formatting between normal rows and the overlay.
- Tests or a deterministic simulator script covering entry, turn, click, timeout, clamp, persistence, and capture switching.
- A simulator or emulator screenshot of the Gate or a comparable setting while adjusted.
