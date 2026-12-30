# KINO D4 on-device UI

The screen spec for the 4.3-inch panel on the ESP32-P4: what each screen is, how it is laid out, which colour means what, how it moves, and how to check a change. It describes `firmware/p4/main/ui.c` as it is, not a plan.

When this file and the code disagree, the code is right and this file is a bug. `npm run ui:doc:check` fails when a constant named here in backticks no longer exists, when a table row gives a constant a value the code does not hold, or when the palette and launch tables differ from `packages/design-system/kino-device-palette.json`.

The words on the glass are not here. They are in [`docs/DEVICE_COPY.md`](../docs/DEVICE_COPY.md), with the rule every line follows, and `npm run copy:check` holds the two together.

## Files

| File | What it holds |
|---|---|
| `firmware/p4/main/ui.c` | The includes, the launch shade (`ui_set_launch_index()`), and the #include list of its parts (The parts of `ui.c`, below): every screen, the hit test, the moves, the UI task. No NVS and no filesystem: the Twin compiles it to wasm. |
| `firmware/p4/main/ui.h` | `ui_start()`, `ui_set_launch_index()`, `ui_liveness()`, and the screen over KDP: `ui_shot_ask()`, `ui_tap_post()`, `ui_key_post()`, `ui_plate_post()`. |
| `firmware/p4/main/ui_theme.h` | `RGB()`, the launch shade names, the type roles and `K_PAIRS`. |
| `firmware/p4/main/ui_palette.h` | Generated from the palette JSON by `scripts/gen-device-palette.mjs`. Never edited by hand. |
| `firmware/p4/main/ui_motion.h` | Every duration and curve, and the five motion rules. |
| `firmware/p4/main/ui_font.h` | Inter and Oxanium at six sizes, 8-bit coverage. |
| `firmware/p4/main/logo_kino_d4.h` | The KINO D4 wordmark, 8-bit coverage. Reserved, not MIT. Not drawn since #245: `ui.c` does not include it, so it costs no flash. Kept because LICENSE names it. |
| `firmware/p4/main/ui_mark_odd_jobs.h` | The ODD JOBS symbol at two sizes, 8-bit coverage. Reserved, not MIT. |
| `firmware/p4/main/gfx.c` | The tile renderer and the panel-orientation moves. |
| `firmware/p4/main/kdp_ui.c` | GET_SCREEN, SCREEN_PLATE, UI_TAP and UI_KEY on the KDP task (#246). It asks `ui.c` and never draws. |
| `firmware/p4/main/conditions.h` | The conditions a screen reports, and their severity. |
| `firmware/p4/host_preview/preview.c` | Renders every screen for both hands and audits them. |

### The parts of `ui.c`

`ui.c` is one translation unit. It #includes these parts in this order, each once; a part sees everything above it and none compiles on its own. "`ui.c`" elsewhere in this file means the unit: a name is in whichever part the table says.

| Part, under `firmware/p4/main/` | What it holds |
|---|---|
| `ui_layout.inc.c` | The grid, header and button metrics, `from_hand()`, list and photo-well geometry. |
| `ui_state.inc.c` | Screen and dialog tables, canvas window helpers, per-pass caches, the display-list recorder, the UI statics. |
| `ui_draw_shape.inc.c` | Primitives: `px_set()`, `fill()`, `mix()`, contrast, severity words, `frame()`, `outline()`. |
| `ui_draw_surface.inc.c` | Surfaces, the scrim and its PIE path, the focus ring, `draw_bits()`. |
| `ui_draw_text.inc.c` | Audit hooks, glyph blend, `text()` and its fit and wrap helpers. |
| `ui_marks_controls.inc.c` | The four-mark, `mask_blit()`, marks, the shared controls (`ctl_face()`), config writes, `toast()`, flash and mode, easing. |
| `ui_start_mark.inc.c` | The start's mark drawing. |
| `ui_anim.inc.c` | Card lock, KDP block, plate, render callbacks, the move driver, cadence and ramp reports. |
| `ui_anim_start.inc.c` | The start's state machine, move starts, `anim_tick()`, power-down. |
| `ui_chrome.inc.c` | The header, its readings and its chip, rows, fact rows, toggle, segments, `human_bytes()`. |
| `ui_screen_menu.inc.c` | The menu: geometry, words, `draw_menu()`. |
| `ui_finder.inc.c` | SHOOT statics and layout, the finder views, `sh_blit()`, the finder measurement task, `draw_finder_one()`. |
| `ui_displaylist.inc.c` | `blit_rows()`, `blit_half()`, `dl_exec()`, `dl_replay()`, `dl_profile()`, `ui_render()`. |
| `ui_screen_shoot.inc.c` | `shoot_look_name()`, `sh_panel()`, `draw_shoot()`. |
| `ui_screen_look.inc.c` | LOOK: layout, look plumbing, `draw_look()`. |
| `ui_screen_gallery.inc.c` | GALLERY: the grid, `draw_gallery()`. |
| `ui_screen_photo.inc.c` | PHOTO: open and release. |
| `ui_photo_wiggle.inc.c` | PHOTO: the match task and the wiggle player. |
| `ui_photo_actions.inc.c` | PHOTO: pixels, favourite, send to Roll, pin, stepping. |
| `ui_photo_draw.inc.c` | PHOTO: `draw_photo()`. |
| `ui_screen_roll.inc.c` | ROLL: the QR, `draw_roll()`. |
| `ui_screen_settings.inc.c` | Settings tables and summaries, STATUS, SETTINGS, DISPLAY, SOUND. |
| `ui_screen_system.inc.c` | CONNECTION, STORAGE, ABOUT, POWER. |
| `ui_dialog.inc.c` | Dialogs: spec, geometry, `draw_dialog()`. |
| `ui_feedback.inc.c` | Capture strip, lens hint, card pill, self-timer state. |
| `ui_feedback_banner.inc.c` | Sleep mark, banners, landing inks, the capture banner. |
| `ui_feedback_toast.inc.c` | Toast, calibration task, `draw_screen()`. |
| `ui_nav.inc.c` | `draw_placed()`, `render_start()`, `open_frame()`, `go()` and `go_back()`, `item_count()`. |
| `ui_hit.inc.c` | Hit testing. |
| `ui_input.inc.c` | `dialog_commit()`, `activate()`, shutter and timer, the key queue. |
| `ui_task_polls.inc.c` | Liveness, `ui_boot()`, first start, undo, storage events, boot bench, sleep-safe state, polls. |
| `ui_task.inc.c` | The KDP half, `ui_touch()`, the plate and shot pass, `ui_pass()`, `ui_task()`, `ui_start()`. |

## Screen map

Logical space is `UI_W` x `UI_H`, 800 x 480 px, landscape. The panel's own long axis is vertical; `gfx.c` turns each tile on the way out.

| Screen | Opened from | Back goes to | What it does |
|---|---|---|---|
| `SCR_MENU` | Boot, and Back from the top level | stays | The SHOOT plate across the top 192 rows of the glass and five rows under it, bezel to bezel: LOOK, GALLERY, ROLL, SETTINGS, POWER. The page closes on one `MZ_RULE` px rule; POWER's face takes the 6 px above it. Each row carries its index (`01`..`05`) and, at its right edge, the look in use, the photo count or the firmware version. |
| `SCR_SHOOT` | The SHOOT plate | `SCR_MENU` | The four streams, a quarter of the panel each, edge to edge. A MENU button on the hand's side. A 34 px status bar at the foot with the look, the mode, the flash when one is fitted (`capture_has_flash()`; D4-V1 has none, so no flash panel and no gap, and the look's panel takes the room), the four (with a count such as 3/4 beside them only when one is missing), STUDIO while Studio talks, and the card only when it is missing or under `COND_CARD_LOW_SHOTS` photographs left and the card pill is not saying it (during the count, which hides the pill, the bar keeps it); a press on the decisions opens LOOK. Outermost at the bar's hand end, the TIMER panel: TIMER OFF in `K_INK_QUIET` on the bar, or TIMER 10 S in `K_SEL_INK` on a `K_SEL` fill, its own target in the same `SH_LOOK_HIT_H` band, out to the hand's edge. A 2 px `K_INK` rule stands in the `SH_PN_GAP` between it and MODE, so the timer does not read as part of the decisions. The look's panel takes what is left and cuts a long name with an ellipsis. A pane with no picture says NO PICTURE over a 248 x 52 RESTART THE CAMERAS button; the button is the target, not the pane. Beside MENU in the hand's corner, `PAIR_GAP` inward of it, the VIEW button (`SH_IT_VIEW`, `sh_view_x()`, `SH_VIEW_W` wide): its words are what a tap does, SHOW 4 or SHOW 1 (`FINDER_NAMES`), and the tap goes to that view and writes `shoot.finder` (`finder_next()`). A tap swaps 1 LENS and 4 LENSES. LIVE is the bench view and is not on the button: it is set with `shoot.finder=live` over KDP, and while it is set VIEW says SHOW 1 and leaves it. The card pill, the hints and LIVE's numbers are centred in the top band the two buttons leave (`sh_top_band()`), which is wide enough for the longest pill. 1 LENS, the default, is the aiming lens (`match_ref()`) the width of the glass above the bar, from its finer preview when it has one. 4 LENSES is the four panes. LIVE is the bench view: the four lenses stepped as the photograph would play them, each shifted by its measured correction, with one line of numbers at the top. 1 LENS and LIVE draw the pin box, the window the next photograph is pinned on: a face on the aiming lens when one is found, else the middle of the frame, a `K_INK` outline between two of `K_GROUND`. Under it (above it when the box reaches the bar) one depth line on a `K_FACE` panel: GOOD DEPTH, FLAT. STEP CLOSER under `FM_FLAT_PX` tile pixels between the box's plane and the far plane, TOO CLOSE. STEP BACK over `FM_MUCH_PX`, or NOTHING TO PIN. AIM AT A FACE when the box did not match between the aiming lens and its neighbour (`CAL_MIN_CONF`). The measurement runs on its own task every `FM_PERIOD_MS`, never while a photograph is in flight; a reading older than 2 s draws no box and no line. |
| `SCR_LOOK` | The LOOK row, or the SHOOT bar | `SCR_MENU`, or `SCR_SHOOT` when opened from it | The look picker, COLOUR or B&W, WIGGLE or QUAD, FLASH AUTO, ON or OFF only with a flash fitted (`capture_has_flash()`: with none the row is two columns, MODE nearer the hand, and no FLASH item is drawn or hit; FN steps nothing), and in QUAD which lens: ALL, or a lens as the four-mark with its cell lit (`lens_glyph()`), no camera numbers. |
| `SCR_GALLERY` | The GALLERY row | `SCR_MENU` | Three by two tiles of 252 x 189 px, the page pair in the header, `n / N` beside the title. |
| `SCR_PHOTO` | A gallery tile, and after a shot | `SCR_GALLERY`; `SCR_SHOOT` after a shot | The photograph in a 600 x 450 well, playing. A 162 px column on the hand's side: the facts, previous and next, DELETE, SEND TO ROLL, FAVOURITE. The facts lead with the date, NO DATE when the clock never was (`pure_epoch_plausible()`), then the mode, then PHOTO 37, the place in the gallery (`photo_pos()`), all in `K_TYPE_CAPTION` and no wider than `PH_FACT_W`; no capture number. Previous and next cross gallery pages: past a page's edge the page turns, the photograph stays up, and the near end of the new page opens once the gallery task has read it (`photo_seek_poll()`; the grid after `PHOTO_SEEK_MAX_US`). A page turn owed when the sleep starts waits for the wake, as the review clock after a shot does: neither paints over the wind-down. Only the roll's two ends are dead. A horizontal swipe on the well steps it too, leftwards to the next for either hand (`pure_swipe_dir()`, judged on the lift); while it is down it presses nothing. |
| `SCR_ROLL` | The ROLL row | `SCR_MENU` | The QR a guest scans, the address, the code, one word for the connection, and the counts from the card. |
| `SCR_SETTINGS` | The SETTINGS row | `SCR_MENU` | Six rows: Display, Sound, Connection, Storage, About, Status. |
| `SCR_DISPLAY` | Settings | `SCR_SETTINGS` | Dim after, sleep after, the motion limit (`body.shutterMaxMs`, #338), how long a shot stays up, how long before the lenses go off, attached light: six bands on four lines, each with one 2 px `K_INK` frame and no box round it. DIM AFTER and SLEEP AFTER share the first line, half each. LENSES OFF AFTER and ATTACHED LIGHT share the fourth line, half each (`DSP_HALF_W`), ATTACHED LIGHT at the hand's end (`dsp_band_x()`). A band's legend sits `GROUP_LEGEND_H` over its own band and `DSP_GROUP_GAP` under the band before, so its capitals are 6 px from the band they name and 16 px from the other. The brightness note is a fifth legend with one sentence where a band would be. |
| `SCR_SOUND` | Settings | `SCR_SETTINGS` | The shutter sound in a `SN_PICK_H` px row with its picker pair at the hand's end, button and shutter sound on or off, volume. No row index: none of the rows opens a screen. Frames start at `PAGE_M`; type, the band and the notes under it at `PAGE_M` + `INSET_TEXT`, the page's one left edge; the pair, the switches and the volume band end on one edge, `INSET_TEXT` inside the margin. The volume band has its own frame and no box, its legend on its left edge as on DISPLAY. |
| `SCR_CONNECTION` | Settings | `SCR_SETTINGS` | Six facts at a 42 px pitch (radio, Wi-Fi, signal as STRONG, OK or WEAK, address, saved networks, Studio; no chip name, channel or dBm), and the time-zone pair: two framed 64 x 52 buttons at the hand's end, - left of +, the zone reading on the far side. |
| `SCR_STORAGE` | Settings | `SCR_SETTINGS` | Card (Unreadable for a card in the slot that did not mount), free space, photos (a dash with no card mounted), the used bar with what the write test found, DELETE ALL PHOTOS, FORMAT CARD. Both rows are destructive rows (`ROW_DANGER`). Everything starts on the rows' type edge, `LIST_X` + `INSET_TEXT`, and ends as far in on the right. |
| `SCR_ABOUT` | Settings | `SCR_SETTINGS` | The unit's facts, each camera's firmware and sensor, MADE BY and the ODD JOBS mark, a help QR. |
| `SCR_STATUS` | Settings, and the header chip on any screen | `SCR_SETTINGS`; opened from a chip, the screen the chip was on | Every condition, worst first, as readings: no fill, a hairline between them. Directly under the last one (`sts_action_y()`), the actions as framed controls: RESTART THE CAMERAS, and MEASURE CAMERAS AGAIN under it once the four have been measured. An action the page has no room for is not drawn. |
| `SCR_POWER` | The POWER row | `SCR_MENU` | Restart, Shut down (drawn disabled: the slide is the switch), Factory reset (a destructive row). RESTART and FACTORY RESET confirmed while a photograph is in flight or anything holds the capture (`capture_busy()`) do nothing and toast Wait for the photo to save. Confirmed during a firmware update or maintenance (`fw_update_busy()`, `maint_active()`) they do nothing and toast Updating. Keep the camera on. `restart_safe_now()` is asked last (`restart_refused()`). |

Rules that hold on every screen:

- Back goes one level, to `SCREEN_PARENT`, never to a remembered screen. Three exceptions. Two go back to the finder: LOOK opened from the finder (`s_look_from_shoot`), and the review after a shot (`s_review_from_shot`). STATUS opened from a header's chip goes back to the screen the chip was on (`s_status_from`); LOOK opened from the finder still goes back to the finder after that detour. A sleep on that STATUS lands on the menu like the rest of the SETTINGS subtree.
- The shutter key takes a photograph on SHOOT and on the untouched review after a shot. On any other screen it opens the finder, and the capture strip reports a running capture over whatever is on the glass. Every key acts on its down edge, and a hold does nothing more. With TIMER 10 S on SHOOT's bar the shutter starts a `TIMER_S` second count instead (`fire_shutter()`), and the count's end is the capture (`shutter_now()`). Either key or a tap that lands on the picture while it runs cancels it, and so do turning the panel off and leaving SHOOT; each toasts Timer cancelled. A thumb already resting on the picture when the count starts is the framing grip and does not cancel it. Under HOLD a report that lands during the count does not take that press: the cancel comes first and the report waits for the next one. Under a resting thumb the report stays held and the count's end clears it. The setting is session state: off at boot and at the sleep, never written to config.
- A screen sets `s_list_top` while it draws, and the hit test reads it afterwards. A rectangle the hit test computes on its own is the bug `ui.c` kept finding.
- After a good shot on SHOOT the photograph opens for review, for the longer of `shoot.displayAfterShotS` and `MOTION_REVIEW_MIN_S`, plus `MOTION_REVIEW_TAIL_MS`, then returns to the finder as a back move. `-1` holds it until a touch. While its clock runs and nothing has touched it, the shutter fires and the finder slides back in; `shutter_now()` acknowledges the report still up first. With TIMER 10 S on, that press starts the count, which runs on the finder. A report that lands while the self-timer counts opens no review: it stays on SHOOT's banner, and the count's end acknowledges it. A touch stops the clock, and the shutter then only opens the finder. BACK and a confirmed DELETE end on SHOOT, DELETE with the undo toast; the next photograph clears that toast. The clock never carries an open dialog off. Under HOLD the first press acknowledges and the next opens the finder. PHOTO opened from GALLERY has none of this. On PHOTO the capture strip is a card inside the photo well (`PH_STRIP_Y`), clear of the column, and a toast sits above it.

ATTACHED LIGHT (`shoot.attachedLight`, DISPLAY, OFF by default) is for a light on the body's top wall that covers or crowds the shutter key. ON puts a SHOOT button on the finder: a `SH_FIRE_W` px square under MENU at the hand's edge (`sh_fire_x()`), centred in the picture above the bar (`SH_FIRE_Y`), its target reaching `HIT_SLOP` past it and out to the hand's edge (`SH_IT_FIRE`). A tap runs `fire_shutter()`, the key's own path: with TIMER 10 S it starts the count, during the count it cancels, a refusal is said as for the key, and a tap while a photograph saves queues the next one. The physical shutter works either way. OFF draws nothing and hits nothing. DISPLAY is its page because it holds AFTER SHOT, the one shoot setting in SETTINGS, and the setting changes what SHOOT draws.

Dialogs are questions, and two notes. Seven exist: `DLG_RESTART`, `DLG_DELETE`, `DLG_DELETE_ALL`, `DLG_FORMAT`, `DLG_FACTORY`, `DLG_WELCOME` and `DLG_UPDATED`. A question has two rows and focus starts on the safe action, the lower row: Cancel, or Keep on `DLG_DELETE` (`dlg_safe_word()`). The two notes, `DLG_WELCOME` and `DLG_UPDATED`, ask nothing and have one row, GOT IT or OK (`dlg_rows()`). What a question is about sits between its title and its sentence: DELETE shows the photograph, its gallery tile at half size (`photo_thumb()` through `blit_half()`, a 2 x 2 integer mean; nothing is decoded for it, and with no tile in memory at the open the question is drawn without it), and DELETE ALL and FORMAT CARD show the photographs they take in `K_TYPE_TITLE` (`dlg_count()`). The room is fixed when the question opens (`dialog_open()`) and does not change while it is up, so no row moves under a finger: a tile dropped since the open leaves its box in `K_OFF`, the one field left on a dialog, and the count line is kept empty until the card is counted. `dlg_content_poll()` repaints the question when its tile or its count changes. A sleep closes an open question with the safe action; the two notes stay. Something the camera is doing, rather than asking, is a strip or a row, never a dialog.

## The hand

The shutter sits on the body's top wall at the +X end. The right hand holds that end, and the only digit free for the glass is the right thumb, pivoting at the panel's right edge. It reaches about 45 mm, the right 400 px.

- Chrome goes on the hand's side. `body.hand` is read once per frame into `s_right_hand`, and every rectangle with a side is an inset from the hand's edge through `from_hand()`. A left-handed shooter is a config write, not a layout.
- Back is a 52 px square at the hand's edge of the header. On GALLERY the page pair sits inward of it. PREV is always the left of a pair, on GALLERY, PHOTO, LOOK and SOUND, and - the left of + on CONNECTION: the slots mirror with the hand, reading order does not. The two buttons of a pair are `PAIR_GAP` apart on every screen.
- The header chip is a target (`IT_CHIP`, `hd_chip_at()`): its words and 13 px each side, the band's height, kept inside the title's side of the bar so it never reaches Back or the page pair. It opens STATUS and inverts under a finger; Back from that STATUS returns to the screen the chip was pressed on. The rest of the band goes back. On STATUS it is a reading.
- The photo column and the finder's MENU button sit on the hand's side too. The menu has no side since #280: the plate and the rows run the panel's full width.
- `HEAD_H` is fixed at 62 px on every detail screen.
- Every touch target is at least 52 px in both directions: 6.1 mm at 8.5 px/mm. On SHOOT and PHOTO, where chrome sits on a picture, the target reaches `HIT_SLOP` past the drawn button.
- `host_preview` sweeps every hit map for both hands. It fails a target under 52 px, chrome on the wrong half or stretched to the far edge, and a pair with NEXT left of PREV.

| Constant | Value | Meaning |
|---|---|---|
| `HEAD_H` | 62 | The header band, px. |
| `BTN_SQ` | 52 | Every icon button: back, the page pair, a picker's two buttons. |
| `HIT_SLOP` | 12 | How far a target reaches past a button drawn on a picture. |
| `HAND_EDGE` | 6 | A contact that begins this close to the hand's edge is a palm, not a finger. |
| `TOUCH_DRIFT` | 40 | A contact that travels further than this is not a tap and fires nothing. |
| `PURE_TAP_MAX_MS` | 2500 | A contact held longer than this, ms, is not a tap. The pressed paint clears while the finger is still down, nothing fires on the lift, and one klog line says so. Not shorter: a slow, deliberate press runs to 2 s. |
| `PURE_SWIPE_TRAVEL_PX` | 120 | A contact on PHOTO's well that travels at least this far across is a swipe, px. |
| `PURE_SWIPE_OFF_AXIS_PX` | 60 | A swipe stays under this many px up or down, or it steps nothing. |
| `PURE_STILL_CONTACT_S` | 10 | Off SHOOT, a contact still this long, s, stops counting as activity. |
| `PURE_STILL_CONTACT_PX` | 40 | Still means within this many panel px of where the contact last moved. |
| `SH_LOOK_HIT_H` | 52 | The SHOOT bar's target, taller than the 34 px bar it covers. |

## Colour

### The rule

Since #280 the interface is square and flat. It is meant to look raw, never broken: nothing is cut by the glass, nothing overlaps by accident, every string clears its contrast floor.

- One page colour, blue, and one ink, cream. A thing is set apart by a 2 px `K_INK` rule or frame, never by a lighter field. Rows, tiles, the Roll's QR panel, the capture strip and the storage bar are the page inside a frame.
- No round corner anywhere: `round_rect()` draws every radius as 0.
- The launch shade is the SHOOT plate, and it changes with each start (The launch shade). Off the plate it appears only as `K_ACCENT_MARK`: a capture landing, a dialog's offset block, a pressed gallery tile's surround, the plate growing out of the four cells at the start.
- A control under a finger inverts: `K_ON` fill, `K_ON_INK` type. The toast is the same inversion.
- What is selected and stays (a switch that is on, the live cell of a segment row, the LOOK target) is `K_SEL`, a colour that clashes with the page on purpose, with `K_SEL_INK` on it. It is never the pressed fill: `K_SEL` is acid on every start and `K_ON` is the ink, so a control under a finger beside a selected one reads as two states. On the start whose plate is acid `K_SEL` was the ink, and the two were one colour.
- A fault is `K_FAULT`, a pale salmon; the old red did not read on blue. Fault type is `K_FAULT_INK`; a fault fill carries `K_GROUND` type, never `K_INK`.
- The base palette holds no yellow. Acid lives only in the launch tables.
- Something unavailable recedes: `dim_ink()` on its own row, no chevron. A dead control keeps a 1 px `K_RULE` frame and a mark in `dim_ink()`; a live one has a 2 px `K_INK` frame.

Retired with the MAO base: terracotta E8734A, the peach card E8A183, mint 86D6B4, the green menu ramp, the green-cast greys, the amber and green boot-field inks, and with the boot field itself (#245) its pink and grey inks. Retired with #280: the near-black ground, MAO pink as the launch shade, the neutral greys, every rounded corner and every filled card.

### The base

Since #280 the ground is blue, 1A22E0, and the ink is MAO's F1ECE2. The camera no longer shares MAO's near-black ground or its pink. The values live in `packages/design-system/kino-device-palette.json`; `npm run palette:gen` writes `ui_palette.h` and `npm run palette:check` fails when the header is stale.

<!-- ui-doc:palette -->
| Colour | sRGB | RGB565 | On `K_GROUND` | Use |
|---|---|---|---|---|
| `K_GROUND` | 1A22E0 | 0x191C | 1.00 | Every screen's face, the finder, the photograph, the start, sleep. |
| `K_SCRIM` | 000000 | 0x0000 | 2.39 | The scrim over a screen, the panel going dark. |
| `K_SURFACE` | 2028E6 | 0x215C | 1.05 | One step off the page. Little is still filled with it since #280: `K_TOAST` points at it but the toast is drawn inverted. |
| `K_ROW` | 2831F0 | 0x299E | 1.19 | Kept for the name and for `K_PAIRS`. Nothing is filled with it: STATUS's conditions and the time-zone pair were the last. |
| `K_RULE` | 4B53FF | 0x4A9F | 1.63 | The hairline between facts, the frame of a dead control, the outline of the photograph's well. |
| `K_OFF` | 3038C8 | 0x31D9 | 1.08 | An empty four-mark cell, a segment under a finger, a dialog's photograph while it is not in memory. Only `K_INK` goes on it. |
| `K_EDGE` | B9BCFF | 0xBDFF | 5.01 | The edge of a thing you can press. 3.37 on `K_OFF`. |
| `K_INK` | F1ECE2 | 0xF77C | 7.66 | Every word on the page, every rule and frame, the marks, the star, SENT, a pressed control's fill. |
| `K_INK_QUIET` | CDD0FF | 0xCE9F | 5.97 | Captions, readings, a second line. Never on `K_OFF`. |
| `K_FAULT` | FFA893 | 0xFD52 | 4.79 | The fault colour as a mark or a fill: a lost camera, a destructive press, the card pill and the lens hint. |
| `K_FAULT_INK` | FFC0B0 | 0xFE16 | 5.71 | The fault colour as type on the page. |
| `K_HOT` | FF0000 | 0xF800 | 2.20 | The cool-down screen's ground (#323), and nothing else. Only its two title lines sit on it, in `K_INK`; every other word is on a `K_GROUND` block. |

Roles point at a colour; a role changes meaning by pointing somewhere else.

| Role | Is | For |
|---|---|---|
| `K_FACE` | `K_GROUND` | The menu's and every detail screen's face. |
| `K_ON` | `K_INK` | A control under a finger, the toast. |
| `K_ON_INK` | `K_GROUND` | The label or knob on `K_ON`. |
| `K_TITLE` | `K_INK` | A screen's or a dialog's title. |
| `K_MARK` | `K_INK` | The ODD JOBS mark at the start, at sleep and power-down, and every other mark. |
| `K_TOAST` | `K_SURFACE` | Kept for the name. The toast is `K_ON` with `K_ON_INK` words. |
| `K_ACCENT` | the launch shade | The SHOOT card, a landed four-mark cell, the card growing out of the cells at the start. |
| `K_ACCENT_DOWN` | the shade, pressed | The SHOOT card under a finger. |
| `K_PRESS` | `K_ACCENT` | Kept for the name. Since #280 a control under a finger is `K_ON` with `K_ON_INK`. |
| `K_ACCENT_INK` | the row's `K_LAUNCH_INK` | Type on the launch shade: the SHOOT plate's status line and SHOOT. |
| `K_SEL` | the row's `K_LAUNCH_SEL` | What is selected: a switch that is on, the live cell of a segment row. `K_SEL_INK` (`K_GROUND`) on it. |
| `K_ACCENT_MARK` | the row's `K_LAUNCH_MARK` | The shade as a mark on the ground: a landed four-mark cell, a dialog's offset block, a pressed tile's surround. |

### The launch shade

The SHOOT plate changes colour on each start. `K_LAUNCH` holds four shades: acid D4FF00, red FF2D2D, cream F1ECE2 and black 08080A. Each row carries its own ink (`K_LAUNCH_INK`), its selection colour (`K_LAUNCH_SEL`: acid on all four) and its mark on the ground (`K_LAUNCH_MARK`: the shade, or acid where the shade is the ink or does not stand off the ground).

`main.c` owns the boot count and passes it once through `ui_set_launch_index()`; `ui.c` keeps row `boot_count % K_LAUNCH_N` in two halfwords and never reads NVS. `host_preview` passes 0, so every render is row 0. The launch shade colours the SHOOT card, a press, the capture landing and the card at the start.

Red FF2D2D is an ordinary start colour, not a fault: row 1 comes up on every fourth start whatever the camera's state. So nothing on the plate is red because of a fault, and the plate's status line never carries PROBLEM (System states, A condition).

`K_LAUNCH_N` is 4. Contrast is the row's ink on the shade, the row's mark on `K_GROUND`, and the row's ink on the pressed shade. The floors are 4.5, 3.0 and 4.5 (`firmware/p4/host_tests/test_theme.c`).

<!-- ui-doc:launch -->
| Row | Shade | Pressed | Ink on shade | Mark on ground | Ink on pressed |
|---|---|---|---|---|---|
| 0 | D4FF00 | A8CC00 | 17.29 | 7.59 | 11.05 |
| 1 | FF2D2D | FF6666 | 5.38 | 7.59 | 6.95 |
| 2 | F1ECE2 | C9C4BA | 7.66 | 7.59 | 5.20 |
| 3 | 08080A | 2A2A30 | 17.44 | 7.59 | 12.68 |

### What colour means

| Event or state | Fill | Ink |
|---|---|---|
| A list row at rest | `K_GROUND`, a 2 px `K_INK` rule under it; a page-wide row's rule, and its fill under a finger, run to both bezels | `K_INK`, its index in `dim_ink()` |
| A button at rest (Back, pager, picker, the time-zone pair, a STATUS action, MENU, VIEW, the photo column) | `K_GROUND`, a 2 px `K_INK` frame (`ctl_face()`) | `K_INK` |
| A control under a finger | `K_ON` | `K_ON_INK` |
| A dead control | `K_GROUND`, a 1 px `K_RULE` frame | `dim_ink(K_INK_QUIET, K_GROUND)` |
| Selected segment, toggle on, the LOOK target | `K_SEL` | `K_SEL_INK` |
| A segment that is not the live one | `K_GROUND`; `K_OFF` under a finger | `K_INK` |
| Disabled row | `K_GROUND`, no chevron | `dim_ink(K_INK, K_GROUND)` |
| Destructive row at rest (DELETE ALL PHOTOS, FORMAT CARD, FACTORY RESET, a dialog's erasing action) | `K_GROUND`, its rule in `K_FAULT_INK`; a `K_INK` rule when disabled | `K_FAULT_INK`; `dim_ink()` when disabled |
| Destructive row pressed, DELETE pressed | `K_FAULT` | `K_GROUND` |
| Card pill and lens hint on SHOOT | `K_FAULT` pill, centred in the top band MENU and VIEW leave (`sh_top_band()`), never closer than `GRID` to VIEW | `K_GROUND` |
| First-use hint on SHOOT | `K_INK` pill | `K_GROUND` |
| Severity on a STATUS row: PROBLEM, CHECK, NOTE | a 4 px bar beside the row | `K_FAULT_INK`, `K_INK`, `K_INK_QUIET`, always with the word |
| The header chip | none; `K_ON` under a finger | `K_FAULT_INK` on a FAULT, `K_INK` on a WARN, `K_ON_INK` under a finger; the readings beside it `K_INK_QUIET` |
| Toast | `K_ON` | `K_ON_INK` |
| Menu rows | `K_GROUND`, a `MZ_RULE` px `K_INK` rule; `K_ON` under a finger | `K_INK`; `K_ON_INK` under a finger |
| SHOOT plate | `K_ACCENT`; `K_ACCENT_DOWN` under a finger | `K_ACCENT_INK` |
| A dialog | `K_GROUND`, a 2 px `K_INK` frame, 24 px off centre (`dlg_x()`) on a block of `K_ACCENT_MARK` | `K_INK` |
| Capture working | `K_INK` bar; a lens asked `K_OFF`, its frame in easing to `K_INK` over `IN_EASE_MS`, a lens left out a `K_INK` outline. The ease is paced at 20 ms from SAVING only; while frames still cross the links it steps on the finder's own pass | `K_INK` |
| Capture landed | `K_ACCENT_MARK` cells for `MOTION_LAND_HOLD_MS`, then back to `K_INK` over `MOTION_LAND_BACK_MS` | `K_INK` |
| Capture partial or failed | `K_FAULT` on the lost cells while the strip is up | `K_INK` |
| ROLL lamp | online `K_INK`, error `K_FAULT`, offline a `K_INK_QUIET` ring | |
| Storage gauge | `K_INK` in a 2 px `K_INK` frame on `K_GROUND`; `K_FAULT` when nearly full | |
| Star, SENT | `K_INK`; the star on a `K_GROUND` square over the photograph | `K_GROUND` on SENT |
| A gallery tile with no picture yet, the tile's facts strip, a missing quarter of a quad | `K_GROUND` inside the tile's frame | `K_INK_QUIET` |
| The capture strip, the Roll's QR panel | `K_GROUND`, a 2 px `K_INK` frame; the strip's accent a 6 px bar down its edge | `K_INK` |
| QR | a `K_INK` plate | `K_GROUND` modules |
| Marks | none | `K_MARK` |

A failed capture keeps its red while the strip is up: a lost frame is a fact, not an event. That is the one departure from LAND.

`K_PAIRS` in `ui_theme.h` lists every ink-on-fill pair `ui.c` draws, with its floor: 4.5 for text, 3.0 for edges, marks and the one face over 18 pt. `firmware/p4/host_tests/test_theme.c` measures each with `rel_lum()` once per launch shade, checks the no-yellow guard over the base palette, the code neutrality of `K_SCRIM`, that no two base colours share a 565 code, and for each launch row that its ink clears 4.5 on the shade and on the pressed shade, that the two differ, and that its mark clears 3.0 on the ground. `host_preview` measures the same strings again from the pixels they land on. A pair goes into `K_PAIRS` in the same change that first draws it.

## Type

Two families. Caps are set in Oxanium, sentences in Inter. Nothing switches family to make a string fit.

| Role | Face | Line height | Family | Sets |
|---|---|---|---|---|
| `K_TYPE_CAPTION` | T | 18 px | Oxanium | Captions, readings, group labels, the toast. |
| `K_TYPE_BODY` | S | 24 px | Inter | A screen's sentences, a value in words. |
| `K_TYPE_LABEL` | R | 27 px | Oxanium | A row's name, segments, a caps value on a row. |
| `K_TYPE_BODY_L` | M | 32 px | Inter | A fact's value, a sentence that must carry. |
| `K_TYPE_TITLE` | L | 41 px | Oxanium | A screen's title, a menu row, a look's name. |
| `K_TYPE_HERO` | XL | 75 px | Oxanium | SHOOT on the plate, and nothing else. Set at twice the face by `text_big()`. |

- `ui.c` names a face by role only. `UI_FONT_*` appears in it nowhere else.
- `fit_face()` falls back from TITLE to LABEL, then cuts at LABEL with `text_fit()`. A value that arrives as data takes its face from what it is: `text_face()` sets a caps reading in the Oxanium role of the same weight.
- HERO carries S, H, O and T and no other letter (`tools/subset-font.mjs`). A new HERO word needs its letters added to the cut; `host_preview` fails until they are.
- `host_preview` fails any caps string set in Inter.
- `K_TYPE_CAPTION` is the floor. Nothing on the glass is set smaller: an 18 px line, a 12 px capital, 1.4 mm at 8.5 px/mm. The SHOOT bar, the header readings, the legends and the toast are all at it.
- `text_big()` sets a face at a whole multiple. The coverage is interpolated between samples and steepened (`glyph_blend_x()`), because each sample repeated as a block showed stairs on the glass. Type set at a multiple is outside the page-margin audit. Screen titles are not set this way: 62 px of capital does not fit the 60 px bar.
- Glyphs are 8-bit coverage, baked by `tools/mkfont.swift`. Licences are in `THIRD_PARTY_NOTICES.md`.

## Marks

Every mark is ink (`K_MARK`), drawn as coverage with `mask_blit()`, never stepped. Baked art is never redrawn.

- **The ODD JOBS symbol.** `ui_mark_odd_jobs.h`, baked by `tools/mkmask.mjs` from the supplied outline `hardware/pcb/kino-d4-carrier-a0/brand/odd-jobs-symbol.json` and never redrawn. The 50 x 40 bake is drawn on ABOUT under MADE BY. The 158 x 128 bake (`odd_mark()`) is the start's mark and the one shown at sleep, restart and power-down (`leave_mark()`), at one place, set by the symbol's own axis and not by its box: the slit that runs down from its peak, `ST_MARK_AXIS` px into the bake, stands on the panel's centre line (`ST_MARK_X`), and its coverage centroid is on the centre down (`ST_MARK_Y`). Its box's middle is 24 px left of that axis and its centroid 6 px left; both read as off centre. At the start it is cut, never faded: the shade's ink over a quarter still waiting, `K_INK` over one that is in. At sleep and power-down its fades move the ink on a straight mix from `K_GROUND` (`fade_in()`), never the coverage.
- **The KINO D4 wordmark.** `logo_kino_d4.h`, 374 x 52, baked from `docs/assets/brand/kino-d4-white-on-dark.png`. Not drawn since #245; the ODD JOBS mark took its place.
- **The four-mark.** `four_mark()`: four cells, one per camera, left to right or two by two. Cell i is always lens i, in slot order, never the i-th frame counted. On the SHOOT plate a filled cell is a camera that answers and a 3 px outline is one that does not. Everywhere else an outline, a sixth of the cell thick, is a lens that was not asked (`FM_ABSENT`). On a capture strip a cell is that lens's frame: `K_OFF` while it is out, easing to `K_INK` as it crosses in, `K_ACCENT_MARK` as it lands, `K_FAULT` lost. On a gallery tile and PHOTO the cells come from `gallery_item_t.have`, which lenses have a file on the card, and on PHOTO a file that would not decode is red as well. The card does not record which lenses were asked, so there every lens counts as asked; the review after a shot takes them from the report (`s_photo_asked`), so a lens left out stays an outline and is not counted MISSING, as on the strip beside it; a quad's empty quarter carries the mark with its lens red, and MISSING or DAMAGED. When all four lenses land, the strip's gaps close to one bar over `MOTION_LAND_HOLD_MS`, stay shut while the shade turns, and open again over the last `LAND_REOPEN_MS` (`close_gap()`), inside the same `MOTION_LAND_MS`. Nothing short of four closes. No cell is drawn under `FM_CELL_MIN` px, a CAPTION capital's height: the SHOOT bar and the gallery strip are at it, STATUS too, PHOTO and LOOK at 14. At 8 the keyline left 6 px of ink.
- **Icons.** One set, drawn, not baked: a 22 px box (`ICON_BOX`) and a 2.5 px anti-aliased stroke, sampled once into PSRAM. Back is an arrow; the pager's chevrons are the item before and after.

## Grid

One set of numbers for every screen. A stack of rows is checked against the page with a `_Static_assert` beside the screen's own constants.

| Constant | Value | Meaning |
|---|---|---|
| `GRID` | 8 | The step every gap and stack is a multiple of. |
| `PAGE_M` | 16 | The page margin: header, cards, wells, page buttons. Type stays inside it. |
| `INSET_TEXT` | 18 | Type inside a card or a well, from the card's edge. |
| `FACT_PITCH` | 46 | One fact row in a table. |
| `CN_PITCH` | 42 | CONNECTION's fact pitch, the one exception: six facts and the time-zone pair. |
| `R_CARD` | 10 | Kept for the callers. Nothing is drawn round since #280: `round_rect()` ignores the radius. |
| `R_PILL` | h / 2 | As `R_CARD`: a pill is drawn square. |
| `ROW_H` | 64 | A list row's pitch on a detail screen. |
| `ROW_GAP` | 8 | Between list rows. The row's rule sits at the top of the gap. |
| `GROUP_LEGEND_H` | 20 | A legend's line top to the band it names: DISPLAY's four, SOUND's volume. |
| `DSP_GROUP_GAP` | 14 | DISPLAY: a band's foot to the next legend's line. More than the legend's own gap, so a legend reads with the band under it. |
| `FM_CELL_MIN` | 12 | The smallest four-mark cell, px. |
| `SH_VIEW_W` | 128 | SHOOT's VIEW button. With MENU and the margins it leaves the top band 508 px, the longest card pill and its padding. |
| `PAIR_GAP` | 8 | Between the two buttons of a pair: GALLERY's pages, PHOTO, LOOK, SOUND, the time zone. |
| `SN_PICK_H` | 64 | SOUND's picker row: its 52 px buttons 6 px clear of the rule above and below. |
| `LIST_TOP_DEFAULT` | 79 | Where a list starts when it fills the body. A shorter body is centred by `body_top()`. |
| `MZ_CARD_W` | 800 | The SHOOT plate: the panel's full width, `MZ_CARD_H` tall. |
| `MZ_ROW_W` | 800 | A menu row: the panel's full width. |
| `MZ_ROW_H` | 56 | A menu row's height. Five rows hang under the plate. |
| `SH_BAR_H` | 34 | The status bar along the finder's foot. |
| `PH_W` | 600 | The photograph's well, 4:3 with `PH_H`. |
| `PH_H` | 450 | |
| `PH_COL_W` | 162 | The photograph's control column. |
| `LK_CTL_H` | 56 | A LOOK segment. |

## Motion

All of it is in `ui_motion.h`. `ui.c` asks for a move by name and never writes a duration inline.

The five rules, as `ui_motion.h` states them:

- **ANCHOR.** The thing you chose survives into the next state. A screen grows out of the row that was pressed.
- **LAND.** An outcome finishes in a stable place, with at most one colour event and one sound at the same instant. Colour arrives, does its job in `MOTION_LAND_MS` and leaves.
- **RECEDE.** Something unavailable loses presence: a quieter ink on its own ground.
- **SMOOTH.** No level changes in a step or a cut. A scrim, a fade or a move runs on a curve, one value per presented frame.
- **WIGGLE.** The exception. A wigglegram is hard cuts at its frame rate (`wiggle.fps`, `PURE_WIGGLE_FPS_DEFAULT`), one way round, the subject pinned. Its smoothness is alignment, never a crossfade.

Curves: `motion_smooth()` (smootherstep) for anything that travels on its own, `motion_ease_out()` for the screen answering a touch.

Who started a move picks its curve. A tap's release and a key run inside the `s_by_hand` bracket, and a move started there is by hand.

| Move | Started by | Curve |
|---|---|---|
| Open out of a row | A tap or a key, the shutter included | `motion_by_hand()` on the move's time. 11.0 % of the travel at 16 ms. |
| Back into the row | A tap or a key | `motion_by_hand()` on the time, flipped: it leaves fast and settles into the row. 13.5 % at 16 ms. |
| Slide beside the parent | A tap or a key | `motion_by_hand()` on the time. |
| The review opening after a shot, and closing on its clock | Nobody | `motion_smooth()`. |
| The start | Nobody; a finger shortens it | `motion_smooth()` on every beat. |

`motion_by_hand()` is cubic ease-out (`motion_ease_out()`). `MOTION_HAND_QUAD` set to 1 swaps in quadratic ease-out (`motion_ease_out_quad()`, 7.5 % at 16 ms) if the cubic reads abrupt on the panel. It is 0. The spans stay `MOTION_OPEN_MS` and `MOTION_BACK_MS` either way, and a move lands on the destination's own pixels: `lerpi()` rounds half away from zero, so no last-frame 1 px snap.

The row's wash follows the card, not the clock. By hand, on an open it is gone when the card is halfway out, over about five frames; on a back move it condenses over the card's last fifth and is whole on the frame the card lands. Untouched moves keep it on the clock: the first third of an open, the last third of a back move.

| Token | Value | What |
|---|---|---|
| `MOTION_OPEN_MS` | 420 ms | A screen opening out of the row pressed. |
| `MOTION_BACK_MS` | 340 ms | And closing back into it. |
| `MOTION_START_SLOTS_FROM_MS` | 250 ms | The start: the four quarters' lens numbers cut in. The mark is up from the first frame. |
| `MOTION_START_CELL_FROM_MS` | 500 ms | The first a quarter can cut to the page. |
| `MOTION_START_CELL_GAP_MS` | 120 ms | The least between two quarters' cuts; a tie goes in slot order. |
| `MOTION_START_CELL_IN_MS` | 180 ms | The span the build waits on after a cut, and the fill of a plate cell heard during the build. A quarter itself cuts on the first frame of it. |
| `MOTION_START_SETTLE_MS` | 150 ms | The last quarter in, then the build. |
| `MOTION_START_MIN_HOLD_MS` | 1000 ms | The build never starts before this. |
| `MOTION_START_WAIT_MS` | 1600 ms | A camera silent this long is drawn missing and the build starts without it. |
| `MOTION_START_MISSING_MS` | 200 ms | Its quarter stands in `K_FAULT` this long before the build. |
| `MOTION_START_TRAVEL_FROM_MS` | 160 ms | The build: the plate's first quarter drops from the top edge. |
| `MOTION_START_TRAVEL_MS` | 660 ms | Six steps. The plate takes a quarter of its height on each of the first four; its four-mark lands with the fourth. |
| `MOTION_START_ROWS_FROM_MS` | 300 ms | The rows' clock starts. |
| `MOTION_START_ROWS_MS` | 720 ms | Six steps. A row lands whole on each of the first five, from the top; the mark goes as the first lands. |
| `MOTION_START_WORDS_FROM_MS` | 980 ms | The plate's words cut in, in `K_ACCENT_INK`. |
| `MOTION_START_BUILD_MS` | 1050 ms | The build in all. |
| `MOTION_START_LATE_FILL_MS` | 120 ms | The shortest fill a camera heard during the build gets. Heard later than that, it lands an outline. |
| `MOTION_START_CUT_MS` | 300 ms | The rest of the build after a finger lands. |
| `MOTION_START_LATE_MS` | 5000 ms | A start still running this long had its loop stalled (a held UI task): the menu lands at once with the cameras that answer. |
| `MOTION_LAND_HOLD_MS` | 120 ms | The landed cells in the launch shade. |
| `MOTION_LAND_BACK_MS` | 180 ms | And back to ink on `motion_smooth()`. |
| `MOTION_LAND_MS` | 300 ms | LAND in all. |
| `MOTION_PILL_PULSE_UP_MS` | 140 ms | The card pill out `MOTION_PILL_PULSE_PX` a side, on a shutter capture.c refused for the card. |
| `MOTION_PILL_PULSE_BACK_MS` | 280 ms | And back, on `motion_smooth()`. |
| `MOTION_PILL_PULSE_MS` | 420 ms | PULSE in all. |
| `MOTION_TOAST_MS` | 2200 ms | A toast. |
| `MOTION_UNDO_MS` | 30000 ms | The undo toast after a delete. |
| `MOTION_DIM_MS` | 1600 ms | The dim scrim arriving. |
| `MOTION_UNDIM_MS` | 160 ms | And leaving on a touch, on `motion_ease_out()`. |
| `MOTION_WAKE_MS` | 240 ms | The screen coming back from sleep. |
| `MOTION_POWER_FADE_FRAMES` | 20 | The power-down fade as host_preview samples it. On the panel it is a frame a refresh on `motion_smooth()`. |

The moves:

- **Open.** The pressed row is the destination's header from the first frame. The card grows to the page with the destination revealed inside it; the rows above lift and the rows below drop as two rigid blocks. Back closes the card into the row you left from.
- **Slide.** A detail screen arriving beside its parent, SETTINGS to STORAGE or GALLERY to PHOTO. Both frames are prepared once and shown in panel orientation by `gfx_slide_show()`.
- **The start.** The menu builds once, out of the start: the plate drops from the top edge in steps and the rows land one a step (System states, Start).
- **Snapshot.** SHOOT and GALLERY are too costly to draw per frame of a move, so each is drawn once into the stash and travels as a picture.

## Feedback

### Sound

One sound per outcome, played at the moment the screen shows it, not when the fact was learned.

| Call | When | Gate |
|---|---|---|
| `audio_shutter()` | A capture the pipeline accepted. A refused press is a warning only; a press queued behind a save is silent until it fires. Also the SOUND screen's preview. | `body.sounds.save` |
| `audio_tick()` | A finger landing on a target; each second of the self-timer, and every 250 ms of its last 3 s. Gated where it is called, the count's ticks included. | `body.sounds.ui` |
| `audio_warning()` | Something did not work: a refused shutter, a failed capture, a failed action. Two low 220 Hz pulses, unlike any other sound. | `body.sounds.warning` |
| `audio_sync()` | The four marks closing on a point after a capture. | `body.sounds.ui` |
| `audio_done()` | Something finished: sent to the roll, restored, the card ready, the card formatted, the four measured, the cameras restarted. | `body.sounds.ui` |

### On the glass

- A press inverts the control (`K_ON`, `K_ON_INK`) on the touch-down edge, before the action runs. The SHOOT plate goes to `K_ACCENT_DOWN`.
- A control drawn dead takes no press (`press_dead()`): no shade, no tick. The lift still answers with a toast that says why. SEND TO ROLL off a Roll is the one: "No active roll".
- A remark is a toast: under 40 characters, `MOTION_TOAST_MS` on the glass, placed clear of the control that raised it. The undo after a delete stays `MOTION_UNDO_MS`.
- A toast never lies over what it is about, nor over a word, a reading or a mark where the screen has room beside them. `toast_rect()` places it by screen. The menu and GALLERY have no such room: every place on them is a row, a tile or a reading. There the toast stands in the screen's own line of readings, which yields while it is up (`toast_owns_readings()`): on the menu the plate's status line, the chip inverted on the plate (`K_ACCENT` on `K_ACCENT_INK`); on GALLERY the header's readings and chip, against the page pair, the chip's target gone until the toast is. Its undo target stays 52 px inside the band. On SHOOT above the bar; on PHOTO in the well, above the capture strip while it is up; on every other screen centred at the foot of the page. LOOK, SETTINGS, DISPLAY and SOUND fill their foot, and a toast there still lies over the last band or row for its 2.2 s.
- The camera at work is a strip along the foot: a capture's four cells and a word, UPDATING 42%, FORMATTING THE CARD, RESTARTING THE CAMERAS. A strip never blocks a touch.
- A question is a dialog. Only a question is a dialog.

## Overlay order

`draw_screen()` paints in this order, each layer over the last:

1. The screen, header included.
2. The capture strip (`draw_capture_banner()`).
3. On SHOOT only, one slot: the self-timer count, or else the card pill, or else the first-use hint, or else the lens hint.
4. The working strip: UPDATING 42% (UPDATING in maintenance between images), or else FORMATTING THE CARD, or else RESTARTING THE CAMERAS.
5. The toast.
6. The dialog.
7. The dim scrim, `DIM_SCRIM_K` at full dim, over everything.
8. A called-off sleep's mark, leaving over the scrim.

Outside `draw_screen()`, whole-panel renders replace it: the start (`render_start()`), the ODD JOBS mark at sleep and power-down, RESTARTING, black, and the test plate (`draw_plate()`).

## System states

| State | What the glass does |
|---|---|
| Power-on | The backlight stays off until the first frame (`display_first_light()`); a product boot shows no test bars (`KINO_BOOT_TEST_PATTERN` is a bench build). The orphan sweep before the panel is held to 800 ms. The boot logs `orphan sweep N ms` and `first frame lit N ms after start`. |
| Start | `ANIM_START` (`render_start()`). Every change is a cut; nothing fades or travels. The whole glass is the launch shade with the ODD JOBS mark (the 128 px bake, its slit on the panel's centre line) in `K_ACCENT_INK`. The glass is four quarters, one a lens, CAM1 top left, and from `MOTION_START_SLOTS_FROM_MS` each carries its number, `01` to `04`, in its outer corner, in `K_TYPE_TITLE` at twice the face. A quarter cuts to `K_GROUND` when its own camera answers (`camlink_online_mask()`, one atomic byte, no channel lock), within the gaps in the MOTION table, and its number and its part of the mark turn to `K_INK`: the mark is drawn once a quarter, clipped to it, so it changes ink where the quarters meet, which across the glass is inside its own slit. A camera silent at `MOTION_START_WAIT_MS` is drawn missing: its quarter cuts to `K_FAULT` with `K_GROUND` on it. Then the build, on `K_GROUND` with the mark in `K_INK`: the numbers go, the SHOOT plate drops from the top edge in four steps of a quarter of its height, the mark goes as the first row lands, the five rows land whole, one a step from the top, the plate's four-mark lands with the plate's last step (a missing camera an outline cell), and the plate's words cut in last. The last frame is the menu, pixel for pixel (`host_preview` checks it on both hands). The start tells `s_cams` and the conditions what it drew (`start_tell()`), so the card's status line is the truth it shows. All four answering: the menu in about 1.8-2.3 s (1.83 s with all four up at power-on, 2.30 s at 0.4/0.7/0.9/1.1 s). The build never starts after `MOTION_START_WAIT_MS + MOTION_START_MISSING_MS + MOTION_START_SETTLE_MS`, so a silent or late camera lands the menu by 3.00 s; a cell still filling then finishes inside the travel. A camera that answers during the build still fills, over what is left of it and never under `MOTION_START_LATE_FILL_MS`, so the four-mark lands on its true state; one that answers inside the build's last `MOTION_START_LATE_FILL_MS` lands an outline, and the menu's next `cams_refresh()` fills its cell. `cams_refresh()` reads the cameras again within 100 ms whenever `camlink_online_mask()` disagrees with `s_cams`, not on its 2 s clock, so after any start each cell on the card fills on the pass its lens answers. Until `MOTION_START_WAIT_MS` from the start's first frame a lens not yet heard is still booting, not down (`lens_grace()`, passed to `conditions_scan()`): a start cut by a finger or a key lands the card with that cell an outline and no PROBLEM line. When the wait runs out, a lens still silent is called down on that pass. No cell ever fills before its camera answers. The start carries no words, only the four lens numbers: a quarter in `K_FAULT`, and then a cell left an outline, is the lens in that position not answering, CAM1 top left, and the plate says it in words when the menu lands. A finger runs the rest of the build in `MOTION_START_CUT_MS` and presses nothing: every camera heard by then lands filled, a cell whose turn had not come filling at once. A key lands the menu at once with the cameras heard and fires on the same pass, and the first-start note waits for the next start. A loop stalled past `MOTION_START_LATE_MS` lands the menu at once the same way. The boot logs `start: N frames in M ms (F fps)` and when each lens answered. |
| First start | `DLG_WELCOME`, once (`body.firstRunSeen`), on the frame after the start lands. |
| First start after an update | `DLG_UPDATED`, once (`body.lastVersion`). |
| A condition | The worst one is the first line of the SHOOT card: its title alone for a `COND_FAULT`, after CHECK (`COND_WARN`) or NOTE (`COND_NOTE`). The plate never says PROBLEM: its shade is one of four ordinary start colours and one is red FF2D2D, and PROBLEM over red read as an alarm on every fourth start. STATUS keeps PROBLEM. On every detail screen the header chip names the worst one by its short name (`chip_words()`: 1 LENS DOWN, NO CARD, DATE NOT SET), in `K_FAULT_INK` on a FAULT and `K_INK` on a WARN. A NOTE never reaches the header. While the chip names the card, the header's card reading is left out. STATUS lists all of them. The list is `cond_id_t` in `conditions.h`; the words are in `docs/DEVICE_COPY.md`. |
| Capture | SHOOTING, then TAKEN. SAVING (TAKEN. NEXT ONE QUEUED after a second press), then SAVED, or how many cameras missed. One cell per lens throughout. Cells land in the shade, or stay red where a lens lost its frame. |
| Self-timer | On SHOOT, one scrim plate centred on the panes' cross: the digit in `K_TYPE_TITLE`, a ring of ten dots round it, and SELF-TIMER.  PRESS TO CANCEL under it. Each dot eases from `K_INK` to `K_OFF` across its second on `motion_smooth()`, clockwise from the gap at the foot; the positions are the const `TIMER_RING` table, no trigonometry at draw time. The pass runs SHOOT at 20 ms while it counts, except while a capture's frames cross the links (#158); there the ring eases on the 60 ms pass. Monochrome: a count is a state, not an event. |
| A card that will cost the next photograph | On SHOOT, a `K_FAULT` pill at the top from the pass's `sd_status()`: no card, card out, unreadable, failed its write test, or under the reserve capture.c refuses at (`pure_capture_reserve_bytes()`, four frames at `wiggle.resolution`). It states and never gates: capture.c is the one gate. A refusal for the card (an `SD_` code) pulses the pill. The pulse runs SHOOT at 20 ms, except while a capture's frames cross the links (#158); there it steps on the 60 ms pass. |
| First use | Until the first photograph exists (`sh_first_use()`: `gallery_media_count()` is 0, `capture_count()` is 0, no capture running), SHOOT's slot shows PRESS THE SHUTTER ON TOP in a `K_INK` pill, under the self-timer and the card pill, over the lens hint. A tap that lands on a pane with a picture while it is up toasts Press the shutter on top. and presses nothing. Ink, not red: nothing is wrong. |
| Delete all photos | The Photos row on STORAGE reads DELETING 120 OF 500 from `gallery_delete_progress()`, repainted while `gallery_deleting()` holds. Both destructive rows are disabled until it ends. The menu and other screens show nothing of it. |
| Updating | While a firmware update session is open (`fw_update_progress()`): UPDATING 42% on the working strip for the body's own image, UPDATING CAMERA 2 42% for a lens. In maintenance with no session open, before the first image or between two (`maint_active()`): UPDATING with no number. Ink, no shade: an update is a state. Repainted per whole percent by `update_poll()`, never per chunk, and on SHOOT by SHOOT's own clock. The shutter, RESTART THE CAMERAS, and POWER's RESTART and FACTORY RESET are refused for the whole time and toast "Updating. Keep the camera on.", the shutter and POWER's two with the warning sound. A session no chunk reaches for `PURE_FW_IDLE_MS` (60 s) is abandoned, and maintenance ends `PURE_MAINT_HOLD_MS` (600 s) after the last ENTER_MAINTENANCE or FW_* command; both are checked on kdp_server's loop, maintenance on the UI task too (`maint_poll()`). Then the shutter works again. |
| Formatting | FORMATTING THE CARD on the working strip. |
| Cameras restarting | From the STATUS row or a dead pane's button, the same action and no confirm. RESTARTING THE CAMERAS for `MOTION_CAMS_RESTART_BANNER_MS`. For `CAM_RESTART_GRACE_MS` (7 s, a guess until the node boot is timed on the bench) a pane with no picture says STARTING and has no button, and the STATUS row only toasts. Both entry points re-arm the finder's settle clock. While a capture runs or a shot is queued (`capture_in_flight()`) there is no button and no cycle: the pane says NO PICTURE alone and a press toasts. While the self-timer counts there is no button either: the pane is picture, a tap on it cancels the count, and a press that beat the repaint cancels the count and cycles nothing. |
| Dim | After `body.autoDimS` (30 s by default) the scrim arrives over `MOTION_DIM_MS` to `DIM_SCRIM_K`. A touch lifts it over `MOTION_UNDIM_MS` and is acted on: a dim screen is still readable. On SHOOT the scrim waits until `PURE_SHOOT_DIM_LEAD_S` (10 s) before `body.sleepS`, or `body.autoDimS` if that is later, and never comes with sleep off (`dim_drawn()`). The scrim saves no current: the backlight is a GPIO. `power.c` still reports DIM at `body.autoDimS`, so KDP says "dim" while SHOOT draws none. |
| A resting contact | A press held past `PURE_TAP_MAX_MS` is released under the finger and fires nothing. Off SHOOT, a contact within `PURE_STILL_CONTACT_PX` of where it last moved for `PURE_STILL_CONTACT_S` stops counting as activity until it moves or lifts (`touch.c`, `pure_still_step()`), so a water bead, a sleeve or a pocket lets the screen dim and sleep. On SHOOT a resting thumb is someone framing and counts for `PURE_REST_CONTACT_S` (120 s) before it stops, so a camera left on SHOOT in a pocket still dims and sleeps, about two minutes plus `body.sleepS` after it last moved. |
| Sleep | After `body.sleepS` (120 s by default) the picture darkens, the ODD JOBS mark and its line fade in, hold and fade out inside `SLEEP_WIND_MS`, and `power.c` cuts the backlight. A touch brings the screen back over `MOTION_WAKE_MS`; that touch presses nothing. When the panel goes dark the camera moves somewhere safe to wake to (`sleep_safe_state()`, #247): an open question closes with its safe answer, never its action, and the two notes (`DLG_WELCOME`, `DLG_UPDATED`) stay, since they are marked seen when they open; the SETTINGS subtree, POWER and LOOK go to the menu with the row that led there focused; SHOOT, MENU, GALLERY, PHOTO and ROLL stay. Done in the dark, so the wake's lift is the first frame of the new place. A sleep called off before the dark changes nothing. |
| Restart, power-down | RESTARTING for `MOTION_RESTARTING_MS`, the ODD JOBS mark, its ink down to black through the greys over `MOTION_POWER_FADE_FRAMES` frames, then black. A blocking loop: it only runs on the way to a reset. |
| Safe mode | `COND_SAFE_MODE`: three crashes in a row left the radio and uploads out. Reported as a condition. |
| A dead panel | Cannot show anything. Reported over KDP. |
| Seen and driven over KDP | GET_SCREEN renders the screen once into the canvas between two passes (`shot_pass()`), through `render_screen()`, so the picture is what the glass shows: finder panes, toast, dim scrim, a held press. The host reads it out a page at a time, `PURE_SCREEN_CHUNK_MAX` bytes a page, while the UI carries on; a page is refused once the canvas generation (`gfx_canvas_gen()`) moved. Refused while a move, the sleep's wind-down or a wake's lift runs (`ui_screen_moving()`). A body asleep is not moving: its render is the screen under the sleep's scrim, and SCREEN_PLATE wakes it and goes up; the wake's lift runs when the plate drops. A UI_TAP goes through `ui_touch()`, which every touch read in `ui_pass()` uses, `UI_TAP_Q` deep: the palm edge, the drift and hold rules and the wake that swallows a press all apply, and each tap is lifted for `UI_TAP_GAP_US` before the next lands. A UI_KEY goes on the physical keys' queue. The state lives in PSRAM. |
| Test plate | SCREEN_PLATE: a 32-step grey ramp, every palette colour, the four launch shades over their pressed steps, and a 1 px grid at a 20 px pitch, for photographs of the panel. No words. It holds the panel awake and ends on a touch, a key, SCREEN_PLATE off, a sleep asked for (the lens cover closing: `power_sleep_now()` ages the idle clock past `body.sleepS`, and the plate lets go instead of refreshing it), or after `UI_PLATE_MAX_US` (5 minutes). The press that ends it does nothing else. |


## Renderer budget

| Item | Figure |
|---|---|
| Tile | `TILE_W` x `TILE_H`, 48 x 96 px: 85 tiles a frame, 17 x 5. |
| Tile buffers | Three, 27 KB of internal SRAM in all, so two are on the engine being written out while the next is drawn. |
| Framebuffers | Three, the panel driver's, 768 KB of PSRAM each: one on the glass, one handed over and waiting for the refresh end, one being drawn. Only the hand-over waits for the refresh, so a frame that takes 18 ms borrows from the next and what has to fit in 16.4 ms is the average. |
| Motion clock | A move or a ramp is drawn at the moment its frame goes up (`gfx_due_us()`), so on a steady cadence the picture steps one refresh of motion a frame. |
| Display list | `DL_MAX` commands in PSRAM, their 10-byte boxes in internal SRAM (3.75 KB), and a `DL_STR` string arena in PSRAM. |
| A full list | The frame is drawn directly instead. Nothing is lost; the frame is slower. |
| Moves | Every frame on the next refresh for LOOK, ROLL, SETTINGS, POWER, GALLERY and the settings slides, measured on the panel (#248): gaps 16.4 ms at the median and p90, none over 20 ms in most runs. The start runs 166-169 frames in 2.76 s. SHOOT moves hold one or two frames for a refresh (12 ms of drawing a frame, the snapshot read from PSRAM); the back move out of SHOOT measured 45 fps with the finder still pumping under it, and `go()` now stops the finder as the move starts (`viewfinder_run()`), not yet measured on the panel, the slide into PHOTO four (its copy shares the bus with the photograph's decode). SHOOT and GALLERY move as snapshots: drawn per frame they ran at 30 and 25 fps. |

| Constant | Value | Meaning |
|---|---|---|
| `TILE_W` | 48 | Tile width, logical px. |
| `TILE_H` | 96 | Tile height: the run written per panel row. |
| `DL_MAX` | 384 | Display list commands. The busiest frame seen is about 230. |
| `DL_STR` | 8192 | Bytes of strings a frame may record. |

The rules a change must keep:

- A frame is recorded once (`dl_begin()`, `dl_push()`) and replayed per tile (`dl_replay()`). A draw callback must be a function of state only: it may run once per tile.
- No per-pixel float maths in a hot loop. A fixed picture that moves (a slide, a snapshot) moves in panel orientation.
- Internal SRAM is the scarce pool: about 74 KB free after boot, and the C6 recovery reserve must read 2/2. No new internal `.bss` or `.data` beyond a few hundred bytes; the third tile buffer (9 KB, #248) was measured in, and the reserve read 2/2 after it. A table goes in flash as `const`, or in PSRAM with EXT_RAM_BSS_ATTR. Nothing goes in IRAM.
- No camlink lock inside a draw. Screens read the `s_cams` snapshot `ui_pass()` refreshes; the start reads `camlink_online_mask()` between frames.
- `ui.c` touches no NVS and no filesystem. A new FreeRTOS, heap or ESP-IDF call in `ui.c` needs a stub in `firmware/p4/host_preview/shim` and `firmware/p4/host_preview/preview.c`.

## Verify a change

On the workstation:

1. Before the change, record the pictures: `make -C firmware/p4/host_preview approve`.
2. After it: `make -C firmware/p4/host_preview check`. The run fails on any audit fault: type outside `PAGE_M`, a pair under its contrast floor, a target under 52 px, chrome on the wrong side, caps in Inter, a changed scene count. Then it lists every picture that changed. Look at each one, for both hands (`out/` and `out/left/`).
3. `make -C firmware/p4/host_tests test-theme`, or `test-all` in the `espressif/idf:v5.5.1` container.
4. `npm run palette:check`, `npm run copy:check`, `npm run ui:doc:check`, `npm run license:check`.

On the bench, for a change to drawing or memory:

1. Build both images, the plain one and the radio one, and read the radio image size against the CI guard.
2. Flash, then read a move's frame rate from the log (GET_LOGS): each move logs three lines, its frames and fps, then the time per frame spent recording the display list, drawing (the replay through the tiles), writing out and waiting for the panel, then its gaps: the time between frames on the glass as min, median, p90 and max, the max with the moment it ended, and how many frames were held past 20 ms and past 34 ms (one refresh missed, two missed). The gaps come from the panel's own refresh count, so they are what the eye saw; an average fps hides a held frame and they do not. A record that waits on a lock shows in the first of the four; no draw may touch the card, the camera link or NVS (#248). The dim, an undim or wake, the sleep's three parts, a capture landing and the power-down fade log the same frames and gaps lines; the start also logs `panel refresh N us`.
3. Read internal free and "recovery reserve 2/2" from the runtime stats on the radio image.
4. Hold the glass against the render: `node scripts/kino-ui-compare.mjs --port COM8 --dir compare/`. It walks the 13 main screens with `scripts/kino-ui-walk.mjs`, saves each picture and the KDP replies read just before it, draws the same screens from those replies (`firmware/p4/host_preview/state_render.inc.c`, the body's own hand and launch shade) and prints the differing pixels per screen. The finder's tiles and the gallery's thumbnails are not state: the pixels the drawing code puts a picture on are left out and counted. What a screen draws and no reply carries is listed at the top of that file.

## Earlier documents

D4_UI.md and WORLD.md under `firmware/`, and the UI half of `firmware/docs/history/D4_INTERACTION.md` described interfaces that were built, looked at and replaced. The first two files are removed; the third points here. Their text is in git history at `acbd722`.
