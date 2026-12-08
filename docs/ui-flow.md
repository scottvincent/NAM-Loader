# NAM Loader pedal UI flow

This maps the NAM Loader firmware's on-pedal screens and controls. OpenGP5 Launchpad is not included.

Regenerate the simulator screenshots with `python3 tools/generate_ui_flow.py`. The command refreshes the linked PNGs; update this Mermaid flow manually when the controls or navigation change.

```mermaid
flowchart LR
    START[Power on<br/>restore last capture] --> PRESET

    subgraph PAGES[Main pages]
        direction LR
        PRESET[PRESET<br/>current preset name<br/>capture and IR details]
        NAM[NAMs list<br/>capture rows + active dot]
        CAB[IRS list<br/>IR rows + active dot]
        TONE[TONE<br/>input, gate, EQ, output]
        PRESET -->|turn PARA forward| NAM
        NAM -->|turn PARA forward| CAB
        CAB -->|turn PARA forward| TONE
        TONE -->|turn PARA forward| PRESET
        PRESET -->|turn PARA backward| TONE
        TONE -->|turn PARA backward| CAB
        CAB -->|turn PARA backward| NAM
        NAM -->|turn PARA backward| PRESET
    end

    subgraph BROWSE[Push PARA: browse lists]
        direction TB
        NAMS[NAMS list<br/>built-in + 30 NAM captures]
        IRS[IRS list<br/>NONE + 12 IR slots]
        PRESETS[PRESETS list<br/>8 presets]
        MOVE[Turn PARA<br/>move highlight]
        NAMS --> MOVE
        IRS --> MOVE
        PRESETS --> MOVE
        MOVE -->|push valid item| LOAD
        MOVE -->|push empty item| EMPTY[Show nothing to load<br/>list stays open]
        EMPTY -->|turn PARA| MOVE
        MOVE -->|hold PARA in PRESETS| SAVE[Save current sound<br/>to highlighted preset]
        MOVE -->|5 seconds without turning| CLOSE[Close list<br/>return to its page]
    end

    NAM -->|push PARA| NAMS
    CAB -->|push PARA| IRS
    PRESET -->|push PARA| PRESETS

    LOAD{Selected item}
    LOAD -->|capture| CAPLOAD[Load capture<br/>apply its saved tone and IR]
    LOAD -->|IR NONE| IRNONE[Remove IR from this capture]
    LOAD -->|IR slot| IRLOAD[Load IR<br/>enable cab processing]
    LOAD -->|saved preset| PRELOAD[Load preset<br/>capture first, then tone and IR]
    CAPLOAD --> NAM
    IRNONE --> CAB
    IRLOAD --> CAB
    PRELOAD --> PRESET
    SAVE --> PRESET
    CLOSE --> PRESET
    CLOSE --> NAM
    CLOSE --> CAB

    subgraph TONE_EDIT[TONE page: push PARA to edit]
        direction TB
        TEDIT[Row selection]
        BACKROW[BACK]
        INPUT[INPUT level]
        GATE[GATE]
        BASS[BASS]
        MID[MID]
        TREBLE[TREBLE]
        OUTPUT[OUTPUT level]
        ADJUST[Full-screen value overlay<br/>turn PARA changes value]
        TONE -->|push PARA| TEDIT
        TEDIT -->|turn PARA| BACKROW
        BACKROW -->|turn PARA| INPUT
        INPUT -->|turn PARA| GATE
        GATE -->|turn PARA| BASS
        BASS -->|turn PARA| MID
        MID -->|turn PARA| TREBLE
        TREBLE -->|turn PARA| OUTPUT
        OUTPUT -->|turn PARA| BACKROW
        TEDIT -->|push on BACK| TONE
        TEDIT -->|push on setting| ADJUST
        ADJUST -->|turn PARA| ADJUST
        ADJUST -->|push PARA| TEDIT
        TEDIT -->|10 seconds idle| TONE
    end

    subgraph RESET[Hold PARA]
        direction TB
        RESETMENU[PRESET settings]
        BACKCHOICE[BACK]
        PRESETNAME[NAME bank<br/>Launchpad name / Preset N / common names]
        PRESETCOLOR[COLOR swatch<br/>push for full-screen color overlay]
        CLEARPRESET[CLEAR PRESET<br/>clear selected preset and name]
        PRESET -->|hold PARA| RESETMENU
        RESETMENU -->|turn PARA| BACKCHOICE
        BACKCHOICE -->|turn PARA| PRESETNAME
        RESETMENU -->|push on NAME| PRESETNAME
        PRESETNAME -->|turn PARA| PRESETNAME
        PRESETNAME -->|push PARA| RESETMENU
        PRESETCOLOR -->|turn PARA while adjusting| PRESETCOLOR
        PRESETCOLOR -->|turn PARA| CLEARPRESET
        CLEARPRESET -->|turn PARA| BACKCHOICE
        RESETMENU -->|push on BACK| PRESET
        RESETMENU -->|push on CLEAR PRESET| CLEARPRESET
        RESETMENU -->|push on COLOR| PRESETCOLOR
        PRESETCOLOR -->|push PARA| RESETMENU
        CLEARPRESET --> PRESET
        NAM -->|hold PARA| CLEARNAM[Disable NAM processing]
        CAB -->|hold PARA| CLEARIR[Set this capture's IR to NONE]
        TONE -->|hold PARA| RESETTONE[Reset gate, EQ and levels]
        CLEARNAM --> NAM
        CLEARIR --> CAB
        RESETTONE --> TONE
    end

    subgraph FOOT[Foot switch and volume]
        direction TB
        FOOTUP[Tap foot switch<br/>action occurs on release]
        NEXT[Load next saved preset<br/>skip empty slots]
        NOPRESET[No saved presets<br/>show none saved]
        TUNER[Tuner + bypass<br/>hold foot switch 0.5 s]
        DRY[Play guitar dry]
        MUTE[Play no guitar signal]
        ENDTUNER[Press foot switch or PARA<br/>to leave tuner/bypass]
        RESUME[Return to previous page]
        KNOB[Turn volume knob<br/>output level]
        VOL[Temporary volume display]
        FOOTUP --> NEXT
        NEXT --> PRESET
        FOOTUP -->|no used presets| NOPRESET
        NOPRESET --> PRESET
        PRESET -.->|hold foot 0.5 s| TUNER
        NAM -.->|hold foot 0.5 s| TUNER
        CAB -.->|hold foot 0.5 s| TUNER
        TONE -.->|hold foot 0.5 s| TUNER
        TUNER -->|BYPASS sound = Guitar| DRY
        TUNER -->|BYPASS sound = Muted| MUTE
        DRY --> ENDTUNER
        MUTE --> ENDTUNER
        ENDTUNER --> RESUME
        KNOB --> VOL
        VOL -->|display fades back| RESUME
    end

    click PRESET "screens/ui-flow/preset-main.png" "Open PRESET page screenshot"
    click NAM "screens/ui-flow/nam-page.png" "Open NAM page screenshot"
    click CAB "screens/ui-flow/cab-page.png" "Open CAB page screenshot"
    click TONE "screens/ui-flow/tone-page.png" "Open TONE page screenshot"
    click PRESETS "screens/ui-flow/preset-list.png" "Open preset list screenshot"
    click NAMS "screens/ui-flow/capture-list.png" "Open NAMs screenshot"
    click IRS "screens/ui-flow/ir-list.png" "Open IR list screenshot"
    click TEDIT "screens/ui-flow/tone-edit.png" "Open TONE row selection screenshot"
    click ADJUST "screens/ui-flow/tone-adjust.png" "Open TONE value adjustment screenshot"
    click RESETMENU "screens/ui-flow/reset-menu.png" "Open preset settings screenshot"
    click PRESETNAME "screens/ui-flow/preset-name-adjust.png" "Open preset name adjustment screenshot"
    click PRESETCOLOR "screens/ui-flow/preset-color-adjust.png" "Open preset color adjustment screenshot"
    click TUNER "screens/ui-flow/tuner-bypass.png" "Open tuner and bypass screenshot"
    click VOL "screens/ui-flow/volume.png" "Open volume overlay screenshot"
```

## Simulator screenshots

These are captures from the simulator using the built-in A2 demo as a dummy capture, a synthetic `Marshall 4x12 Greenbacks` IR, non-default tone settings, and a saved preset. Click a corresponding screen node in the diagram to open its image.

| Main screen                                                                                                                                                         | Browse state                                                                                                                                                   | Detail state                                                                                                                                                                  |
| ------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **PRESET**<br><img src="screens/ui-flow/preset-main.png" width="240" alt="PRESET screen showing Preset 1, Marshall JCM 800 - Crunch, and Marshall 4x12 Greenbacks"> | **Preset list**<br><img src="screens/ui-flow/preset-list.png" width="240" alt="Preset list with Preset 1 highlighted">                                         | **NAM list**<br><img src="screens/ui-flow/nam-page.png" width="240" alt="NAM list with the active capture selected">                                                          |
| **NAMs**<br><img src="screens/ui-flow/capture-list.png" width="240" alt="NAM list with Marshall JCM 800 - Crunch highlighted">                                      | **IR list**<br><img src="screens/ui-flow/cab-page.png" width="240" alt="IR list with the active IR selected">                                                  | **IR list**<br><img src="screens/ui-flow/ir-list.png" width="240" alt="IR list with Marshall 4x12 Greenbacks highlighted">                                                    |
| **TONE**<br><img src="screens/ui-flow/tone-page.png" width="240" alt="TONE page showing input, gate, bass, and other settings">                                     | **TONE row selection**<br><img src="screens/ui-flow/tone-edit.png" width="240" alt="TONE page with BACK row selected">                                         | **TONE adjustment**<br><img src="screens/ui-flow/tone-adjust.png" width="240" alt="Gate value being adjusted">                                                                |
| **Preset settings: BACK**<br><img src="screens/ui-flow/reset-menu.png" width="240" alt="Preset settings menu with BACK selected">                                   | **Preset settings: COLOR**<br><img src="screens/ui-flow/reset-menu-color.png" width="240" alt="Preset settings menu with COLOR selected">                      | **Preset color adjustment**<br><img src="screens/ui-flow/preset-color-adjust.png" width="240" alt="Four by two grid of eight preset colors with the selected color outlined"> |
| **Preset settings: NAME**<br><img src="screens/ui-flow/reset-menu-name.png" width="240" alt="Preset settings menu with NAME selected">                              | **Preset name adjustment**<br><img src="screens/ui-flow/preset-name-adjust.png" width="240" alt="Preset name choice with Launchpad, Preset, and common terms"> | **Preset settings: CLEAR**<br><img src="screens/ui-flow/reset-menu-clear.png" width="240" alt="Preset settings menu with CLEAR PRESET selected">                              |
| **Tuner and bypass**<br><img src="screens/ui-flow/tuner-bypass.png" width="240" alt="Tuner screen during bypass">                                                   | **Volume overlay**<br><img src="screens/ui-flow/volume.png" width="240" alt="Temporary volume display at 71 percent">                                          |                                                                                                                                                                               |

## Display and persistence notes

- The active page is outlined in the header. The footer shows the input meter, or a load progress bar while a capture is switching.
- Lists keep the current sound playing while browsing. An unavailable capture, IR, or preset cannot be loaded.
- Tone edits and IR selection are stored per capture. The loaded preset is saved automatically after changes settle; manual list save writes the current sound to the highlighted preset.
- Preset NAME and COLOR settings persist per preset; NAME uses the Launchpad name when set, otherwise `Preset N`, plus the common-name bank.
- PRESET Settings fills the full screen. Bank previews mark the active item with a dot; PUSH enters focused-row highlighting.
- The volume display is temporary. Loading, browsing, saved status, and bypass/tuner replace or overlay the normal page display.
