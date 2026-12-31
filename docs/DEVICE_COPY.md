# Device copy

Every line the KINO D4 body says on its own screen, and when. Source of truth is `firmware/p4/main/ui.c`, `conditions.h` and `capture.c`. `npm run copy:check` reads those three files both ways. It fails when a line they can draw is not in this table, when a line in the Text, Title, Detail, Question, Line or Buttons columns below is one no source can draw any more, and when a toast runs to 40 characters or more. The sentence above is a check rather than a promise.

How to read the table: `N`, `12` or `4571` stands for a number the camera fills in, `<version>` for the firmware version, and a network or look name for itself. Case is not compared: rows, facts and condition titles are set in capitals when they are drawn.

## The rule

The person holding the camera has read nothing and will not phone anyone. Each line names what happened and, when there is one, what to do about it. Under 40 characters for a toast, one short line for a banner, two for a dialog. Plain words: lens, photo, card, cells. No codes, no camera numbers, no contract names on the glass; those go to the log and the KDP reply. Known exceptions still on the glass: the ABOUT lens rows (#235), and the update banner's camera number (#242). The LOOK TARGET band names each lens by the four-mark with its cell lit. Values on a band or in a reading are in capitals: `15 S`, `2 MIN`, `MEDIUM`.

## Header chip

The chip names the worst open condition when it is a PROBLEM or a CHECK, red on a PROBLEM. A NOTE never reaches the header; STATUS lists it. No chip when nothing is worse than a NOTE. A tap on the chip opens STATUS.

| Text | When |
|---|---|
| `1 LENS DOWN` / `2 LENSES DOWN` | A lens is not answering, or several are. |
| `NO CARD` / `CARD OUT` / `CARD UNREADABLE` | No card in the slot, the card pulled while running, or a card in the slot that would not mount. |
| `CARD FULL` / `CARD NEARLY FULL` | The card is full, or under 50 photographs left. |
| `BAD CARD` | The card failed the boot write test. |
| `SLOW CARD` | The card passed the write test, slowly. |
| `UPDATE LENSES` | The four lenses are not on one firmware. |
| `DATE NOT SET` | The clock has never been set. |
| `NO WI-FI` | Safe mode: three crashes in a row left the radio out. |
| `WARM` | The camera is warm and the finder is slowed. |
| `LENS HOT` / `N LENSES HOT` | A lens is at or over `body.lensHotC` (65 C unless set). |
| `POWER LOST` | This boot follows a brownout. |
| `NO SERVER` | A Roll is joined and no Roll server is set. |
| `PROBLEM` / `CHECK` | A condition with no short name. None today. |

Beside the chip, the readings. The card reading is on the header and the SHOOT bar only when the card is short or missing: under `COND_CARD_LOW_SHOTS` (50) photographs left, full, or not mounted. A healthy card says nothing there.

| Text | When |
|---|---|
| `31 LEFT` | Card mounted and under 50 left, at 6 MB a photograph. |
| `LAST 5` .. `LAST 1` | Five or fewer left. |
| `CARD FULL` | None left. |
| `NO CARD` / `CARD OUT` / `CARD UNREADABLE` | No card mounted: none in the slot, pulled while running, or in the slot and not mounted. Not shown while the chip names the card. |
| `STUDIO` | Studio is talking: a KDP message in the last 5 s. Nothing when it is not. The board cannot tell a charger from the cells, so no reading says what the camera runs on. |

On SHOOT the bar has no card panel while the card pill says it: the pill counts at capture.c's reserve, the bar at 6 MB a photograph, and the two read LAST 1 beside CARD FULL. During the self-timer count, which hides the pill, the bar keeps the card.

## Screen titles

| Text | When |
|---|---|
| `LOOK` / `GALLERY` / `PHOTO` / `ROLL` / `SETTINGS` / `POWER` | The header of each screen the menu opens. MENU and SHOOT have no header. |
| `DISPLAY` / `SOUND` / `CONNECTION` / `STORAGE` / `ABOUT` / `STATUS` | The header of each screen SETTINGS opens. |
| `12 PHOTOS` / `1 PHOTO` | GALLERY's header: how many photographs the card holds. |
| `2 / 3` | GALLERY's header, beside the page buttons: the page shown, of how many. Only with more than one page. |
| `READING CARD 120` / `READING CARD` | GALLERY's header while the card is still being counted, with the count once there is one. |

## STATUS rows

Severity words: PROBLEM stops photographs, CHECK does not yet, NOTE is information.

| Title | Detail | Severity |
|---|---|---|
| No card | Put a card in. Photos cannot be saved. | PROBLEM |
| The card was taken out | Put it back. Photos cannot be saved. | PROBLEM |
| The card cannot be read | Not a format KINO reads. Use a card up to 32 GB, or format it. | PROBLEM |
| This card failed a write | Copy your photos off it and change the card. | PROBLEM |
| This card is slow | Photos take longer to save. A faster card helps. | CHECK |
| The card is full | Delete photos or change the card. | PROBLEM |
| Card nearly full | Room for about N more photos. | CHECK |
| A lens is not answering | The second from the left. Try RESTART THE CAMERAS below. | PROBLEM, with the four cells |
| Lenses are not answering | 2 of 4. Try RESTART THE CAMERAS below. | PROBLEM, with the four cells |
| The cameras need an update | Connect to Studio to update them. | CHECK |
| The date is not set | Wi-Fi or Studio sets it once. | CHECK |
| Cameras not measured | The first photograph measures them. | NOTE |
| The camera lost power while running | Charge or replace the cells. | CHECK |
| Running without Wi-Fi | It crashed 3 times in a row. Restart to try again. | PROBLEM |
| The camera is warm | 78 C inside. The finder slows until it cools. | CHECK |
| A lens is hot | 67 C in the third from the left. Let it rest. | CHECK, with the four cells |
| Lenses are hot | 68 C in 2 of 4. Let the camera rest. | CHECK, with the four cells |
| The clock is on UTC | Set the time zone in CONNECTION. | NOTE |
| Uploads have no server | Set the Roll server in Studio. Photos stay on the card. | CHECK |

The lens word in "A lens is not answering" is one of `first` / `second` / `third` / `fourth`, counted from the left as the camera is held.

The actions under the list on STATUS, each a framed button:

| Title | Detail | When |
|---|---|---|
| Restart the cameras | Switches the four lenses off and on | Always. |
| Measure cameras again | The next photograph measures them | Once the cameras are measured. |

| Text | When |
|---|---|
| `NOTHING TO REPORT` | No open condition. |
| `The camera has no complaints.` | With it, in a sentence rather than a state. |

## SHOOT

| Text | When |
|---|---|
| `MENU` | The way out, on the back button beside the picture. |
| `WIGGLE` / `QUAD` | The mode, on the decisions bar. Tapping the bar opens LOOK. |
| `AUTO` / `ON` / `OFF` | The flash, beside the bolt on the decisions bar. Only on a body with a flash fitted (`capture_has_flash()`); D4-V1 has none since ECN-0003, so its bar has no flash panel. |
| `TIMER OFF` / `TIMER 10 S` | The self-timer's own panel, at the hand's end of the bar, a rule between it and the mode. TIMER 10 S is a filled panel in the selection colour, TIMER OFF quiet words on the bar. A tap switches it and says nothing. With TIMER 10 S the next shutter press starts the count. Off at boot and at the sleep. |
| `NO PICTURE` | A finder pane with no pixels: the lens reported an error, its frames stopped, or it is not linked. One word for all three; the pane's place says which lens. Said once the first 1.5 s of SHOOT have passed. |
| `RESTART THE CAMERAS` | The button under it, on that pane. The same action as the STATUS row, with no confirm. Not offered while a photograph is being taken or the self-timer counts: NO PICTURE alone then, and a tap on the pane during the count cancels it. |
| `STARTING` | Instead of both, on a pane with no picture for 7 s after a restart from either place, while the lenses boot. No button then. |
| `SHOW 4` / `SHOW 1` | The VIEW button beside MENU, in the hand's corner: what a tap does, the finder's view it goes to (`shoot.finder`). A tap swaps 1 LENS and 4 LENSES and says nothing else. 1 LENS is the aiming lens the width of the glass; 4 LENSES the four panes. LIVE is not on the button: it is the bench view, set with `shoot.finder=live` from Studio or KDP, and VIEW leaves it for 1 LENS (SHOW 1). LIVE is the four lenses played as a wigglegram off the live measurement, with one reading at the top for the bench: the box's move and the far plane's move in tile pixels for one lens pitch, how many lenses matched, and the pass's time (`NEAR +4  FAR +31  3/4  180 MS`; numbers, so the check script lists it under NOT_COPY). |
| `SHOOT` | With DISPLAY's ATTACHED LIGHT on: the shutter on the glass, a square under MENU at the hand's edge. A tap does what the key does: a photograph, or with TIMER 10 S the count, and during the count the cancel. The key works either way. |
| `GOOD DEPTH` / `FLAT. STEP CLOSER` / `TOO CLOSE. STEP BACK` | 1 LENS and LIVE: under the pin box, the depth between the box's plane and the far plane, measured between the aiming lens and its neighbour every half second. Under 3 tile pixels a lens is flat, over 24 is too close. The box is the face when one is found, else the middle of the frame: what the next photograph will be pinned on. |
| `NOTHING TO PIN. AIM AT A FACE` | The same place, when the box's plane did not match between the two lenses: a wall, a lens cap, the dark. |

## SHOOT banner

| Text | When |
|---|---|
| `SHOOTING` | The shutter has fired and the lenses are exposing. The four cells are the four lenses in slot order: empty for a lens asked, an outline for one left out. |
| `TAKEN. SAVING` | The frames are crossing to the card. Each lens's cell fills as its frame arrives. |
| `TAKEN. NEXT ONE QUEUED` | The same, after a second shutter press; the next photo fires when this one is saved. |
| `TAKE THE LENS COVER OFF` | On SHOOT, every pane was lit and then all went dark for a second: the cover went on. A body switched on facing the desk says nothing. |
| `NO CARD. PUT ONE IN` | On SHOOT, the card pill: the slot was empty from boot. Outranks the first-use hint and the lens hint; the self-timer outranks it. |
| `PRESS THE SHUTTER ON TOP` | On SHOOT, an ink pill in the same slot until the first photograph exists: the card holds none and none was taken this boot. Below the card pill, above the lens hint. |
| `CARD OUT. PUT IT BACK` | The card pill: the card was pulled while running. |
| `CARD CANNOT BE READ` | The card pill: a card is in the slot and did not mount. |
| `CARD FAILED. CHANGE THE CARD` | The card pill: the card failed its write test. |
| `CARD FULL. DELETE PHOTOS OR CHANGE THE CARD` | The card pill: less room than capture.c reserves for one photograph. The shutter is refused there, and the pill pulses. The same words as the strip's line after that shutter. |
| `CHECK THE SECOND LENS` | On SHOOT, one pane was lit and then went a third as bright as the rest for a second while the others stayed lit. The word is one of `FIRST` / `SECOND` / `THIRD` / `FOURTH`. |
| `10` .. `1`, `SELF-TIMER.  PRESS TO CANCEL` | The self-timer counting down over a ring of ten dots, after a shutter press with TIMER 10 S. Either key or a tap that lands on the picture cancels it. A thumb already resting there does not. |
| `SAVED` | Every lens that answered is on the card. Its cells land in the shade; a lens left out stays an outline. |
| `SAVED, 1 CAMERA MISSED` | A partial photograph; the red cell is the lens that lost its frame. |
| `No card. Put one in.` | Shutter with no card. |
| `Card full. Delete photos or change the card.` | Shutter with no room. The card pill's words. |
| `No lens answered. Try a restart.` | No camera node answered the probe. |
| `The lenses did not wake. Try a restart.` | The camera bank did not come back after a cycle. |
| `Card error. Photo not saved.` | The capture folder could not be made, or META.JSON would not commit and the half-made folder was removed. Both end with nothing on the card, so both say so; the log and the KDP reply separate the causes. |
| `Out of memory. Photo not saved.` | The photograph's record could not be built; the half-made folder was removed. |
| `Camera busy. Press again.` | A press landed while a bench command or a probe sweep held the capture. |
| `NO PHOTO` | A failed capture that carried no line at all. No failure path does this today. |

## Working banners

| Text | When |
|---|---|
| `FORMATTING THE CARD` | FORMAT confirmed; the card is locked for the seconds it takes. |
| `RESTARTING THE CAMERAS` | RESTART THE CAMERAS pressed; three seconds. |
| `UPDATING 42%` | A firmware update for the body itself is being received; the whole percent so far. Over every screen until the session closes. |
| `UPDATING CAMERA 2 42%` | The same, for a lens: the number is its slot, 1 to 4. |
| `UPDATING` | Studio has set the camera aside for an update (maintenance) and no image is crossing yet, or one has landed and the next has not started. Ends when Studio lets go, or 600 s after it last said anything. |
| `RESTARTING` | The whole screen, between RESTART or FACTORY RESET confirmed and the panel going dark. |

## Cool-down

The whole screen in red, over every screen, while two or more lenses are at or over `body.lensHotC`. The lens bank's power is off, no key or touch does anything, and a key gets the warning sound. It leaves by itself.

| Text | When |
|---|---|
| `TOO HOT` | The heading, for as long as the screen is up. |
| `PUT THE CAMERA DOWN` | Under it, the same size. |
| `68 C in 3 of 4 lenses. They are off to cool.` | The hottest lens and how many were over the line at the last reading. |
| `BACK IN` | On the blue block, over the seconds, while the lenses are off. |
| `45 S` | The seconds left of this 60 s rest, with a bar that empties. |
| `CHECKING` | On the blue block when the rest is over and the lenses are being woken and read, up to 10 s. Any lens within 5 C of the line starts another rest. |
| `The shutter and the screen are off until then.` | Always. |
| `The camera comes back by itself.` | Always. |

## Toasts

| Text | When |
|---|---|
| Paired. Start a roll | PAIR: the code was approved and the credential is stored. The screen goes back to ROLL. |
| Busy with Studio. Try again | START A ROLL: Studio is using the network worker. |
| No Wi-Fi or clock yet. Try again | START A ROLL: the network went, or the clock is not set. |
| The roll server did not answer | START A ROLL: no reply. |
| The server refused this camera | START A ROLL: the server answered 401 or 403 to this camera's credential. |
| The roll could not be started | START A ROLL: any other failure; the log has the status. |
| The camera is on this network | WI-FI: the row of the network it is already on was pressed. |
| The radio is not ready. Try again | WI-FI: a network was pressed and the radio did not take the join. |
| A password is 8 to 63 characters | PASSWORD: JOIN pressed with fewer than 8 typed. |
| A password is 63 characters at most | PASSWORD: a key pressed with 63 typed. |
| 8 networks saved. Remove one in Studio | PASSWORD: JOIN pressed and the camera's 8 places are taken. |
| The network could not be saved | PASSWORD: the store refused the write; the log has the reason. |
| Card ready, 4571 left | A card was put in while running and mounted. |
| Card full. Delete photos | The same, and the card has no room. |
| Card taken out. Photos cannot be saved | The card was pulled while running. |
| Card busy. Try again | The card lock was held for two seconds by a capture or an upload, or SEND TO ROLL waited 200 ms for it while a capture was writing. |
| Card formatted | FORMAT finished. |
| The card could not be formatted | FORMAT failed; the log has the reason. |
| Deleted.  TAP TO UNDO | One photograph moved to the trash; the toast stays thirty seconds, or until the next photograph, and a tap restores it. Deleted from the review after a shot, it shows on the finder. |
| Deleted | One photograph deleted outright, because the trash folder could not take it. |
| Restored | UNDO tapped in time. |
| Could not restore it | The folder would not move back. |
| Timer cancelled | Either key or a tap that lands on the picture during the self-timer, TIMER turned off during it, or SHOOT left while it counts. |
| Press the shutter on top. | A tap on a pane with a picture while `PRESS THE SHUTTER ON TOP` is up. The tap presses nothing else. |
| Deleting photos | DELETE ALL started on the gallery task. |
| No photos on the card | DELETE ALL with nothing to delete. |
| No card in the slot | FORMAT with nothing in the slot. |
| Cameras measured | The first photograph's measurement stored. |
| Not measured. Aim at a busier scene | The measurement found a flat scene. |
| The next photo measures the cameras | MEASURE AGAIN pressed. |
| The cameras are starting | RESTART THE CAMERAS on STATUS within 7 s of the last restart. Nothing is switched. |
| Wait for the photo to save | RESTART THE CAMERAS while a photograph is being taken or one is queued. Nothing is switched: the cycle would lose that photograph. Also RESTART or FACTORY RESET confirmed then, or while a bench command holds the capture: the question closes and the camera does not restart. |
| Sent to the roll | SEND TO ROLL queued the photograph. |
| Could not send. Try again later | SEND TO ROLL could not queue it. |
| No active roll | SEND TO ROLL with no Roll joined. |
| No pictures on the card to send | SEND TO ROLL on a photograph with no frames left. |
| Could not save the change | The favourite flag could not be written. |
| Still reading the card | A tile tapped before the gallery had its id. |
| No looks on this camera | LOOK with no recipes. |
| Hold the power slide to switch off | SHUT DOWN row, which has no soft power-off. |
| Updating. Keep the camera on. | The shutter, RESTART THE CAMERAS, or POWER's RESTART or FACTORY RESET confirmed, while a firmware update runs: a session open or the camera in maintenance. No photograph is taken until the update ends; an abandoned one ends by itself, the session after 60 s without data, maintenance after 600 s without a command. |
| Cameras did not start. Restart KINO | The shutter, on a body whose capture pipeline failed to come up at boot. Said instead of blaming a capture that is not running. |
| Favourite / Not favourite | FAVOURITE pressed on PHOTO; the mark went on or came off. |
| Pinned here | A tap on the photograph on PHOTO: the wigglegram is pinned on that point. The frames are measured again round it (about three seconds, the still meanwhile with the pin's square on it) and the pin is written to the capture. A tap on the far wall pins the wall. |
| Pin removed | A second tap on the pin: the face, else the centre, is the pivot again. |
| First photo / Last photo | PREV or a rightward swipe on the newest photograph on the card, or NEXT or a leftward swipe on the oldest. Anywhere else a step crosses gallery pages and says nothing. |
| WIGGLE / QUAD | The mode band on LOOK was pressed. |
| COLOUR / B&W | The colour band on LOOK was pressed. |

The look's own name is also toasted when a look is picked.

## Dialogs

A question has two rows: the action on top, the safe answer under it, where the thumb reaches first. The safe answer is CANCEL, and KEEP on DELETE, which names what it does to the photograph. FIRST START and UPDATED are notes: one row, and it closes the note. A sleep closes an open question with its safe answer, the lower row. Nothing is said: the camera wakes without the question. FIRST START and UPDATED stay up over a sleep: they ask nothing and show once, so a note put down unread is still there at the wake.

| Title | Question | Line | Buttons | When |
|---|---|---|---|---|
| FIRST START | Take a photograph first. | It measures the cameras. See STATUS. | GOT IT | The first boot, once. |
| UPDATED | KINO has been updated. | Now on <version>. Nothing to do. | OK | The first boot on a new version, once. |
| RESTART | Restart the camera? | KINO restarts and opens the menu. | RESTART / CANCEL | POWER > RESTART |
| FACTORY RESET | Reset the camera? | Settings, networks and roll are erased. | RESET / CANCEL | POWER > FACTORY RESET |
| DELETE | Delete this photo? | N frame(s). Undo for 30 s after. | DELETE / KEEP | PHOTO > DELETE. The photograph itself sits between the title and the question, its gallery tile at half size, when that tile is in memory as the question opens. The room is fixed at the open: a tile dropped while it is up leaves an empty grey box. The toast after it offers UNDO for those 30 s. |
| DELETE ALL | Delete every photo? | This cannot be undone. | DELETE ALL / CANCEL | STORAGE > DELETE ALL PHOTOS. The count it takes, `14 PHOTOS`, large under the title. The room is fixed at the open, and the count line is kept empty until the card is counted. |
| FORMAT CARD | Erase the card? | Every photo on it is deleted. | FORMAT / CANCEL | STORAGE > FORMAT CARD. The same count large under the title. The room is fixed at the open, and the count line is kept empty until the card is counted. |

## Screen rows and labels

What each screen puts on itself, beyond the chip, the banner and the toasts
above. Every one of these is drawn by `ui.c`; the check script walks the same
calls and fails when one of them is not in this table.

### Main menu

| Text | When |
|---|---|
| `SHOOT` / `LOOK` / `GALLERY` / `ROLL` / `SETTINGS` / `POWER` | The six items. SHOOT is the plate across the top, set at 150 px; the other five are full-width rows under it. |
| The look's name in capitals / `14` / `0.4.74` | The right edge of the LOOK, GALLERY and SETTINGS rows: the look in use, the photo count, the firmware version. ROLL and POWER carry nothing. |
| `<-` / `<` / `>` / `*` / `F` | The marks on every screen since #280: back, previous, next, favourite, flash. Characters in the label face, not drawings. |
| `ON` / `OFF` | A switch, as a word in a box: filled in the selection colour when on, outlined when off. |
| `01` .. `05` | The index before each menu row's word, and before every numbered list row on the other screens. |
| `CAMERA  4571 LEFT` | The plate's top line when nothing is wrong: the card in the header's words. The worst condition's title takes its place when there is one, over two lines when one is too short: after CHECK or NOTE, and alone for a PROBLEM. The plate never says PROBLEM: one of its four start colours is red. A toast on the menu stands on this line while it is up. |

### LOOK

| Text | When |
|---|---|
| `MIXED` | The four lenses carry different looks. |
| `NONE` | No look is set. |
| `MODE` / `FLASH` / `COLOUR` | The legends over the bands: three with a flash fitted, `MODE` and `COLOUR` only on D4-V1. |
| `WIGGLE` / `QUAD` | The mode band. |
| `AUTO` / `ON` / `OFF` | The flash band. Not drawn and not pressable with no flash fitted. |
| `COLOUR` / `B&W` | The colour band. |
| `TARGET` | The band that picks which lens the next look lands on. QUAD only. |
| `ALL` | The target band's one word, at the hand's end. The four lenses beside it are the four-mark with that lens's cell lit, no words. |
| `Four cameras, four looks. Pick one to see it.` | QUAD, under the card: what the mode does. |
| `AT CAPTURE` | The look is applied when the photograph is taken, not to the finder. |
| `Sets nothing on the sensor.` | A look that carries no sensor settings of its own. |
| `+1.5 EV` / `-0.5 EV` | The exposure bias a look carries, when it has one. |
| `DENOISE 2` / `SHARP 3` | The denoise and sharpness a look carries, when it has them, on the same line. |

### GALLERY

| Text | When |
|---|---|
| `NO CARD` | No card mounted. |
| `Insert a microSD card to store photos.` | Under it. |
| `READING CARD` / `READING CARD 120` | The card is still being counted. |
| `Looking through the captures on the card.` | Under it. |
| `NO PHOTOS YET` | The card holds no photographs. |
| `Press the shutter to take one.` | Under it. |
| `NO IMAGE` | A tile whose frames could not be decoded. |
| `SENT` | The badge on a tile the Roll holds every frame of. |

### PHOTO

| Text | When |
|---|---|
| `FAVOURITE` | The button; the star fills when it is on. |
| `SEND TO ROLL` | The button that queues the photograph for the Roll. |
| `DELETE` | The button that opens the DELETE dialog. |
| `SENT` | After the mode, once the Roll holds every frame. |
| `TODAY 18:01` | The column's first line: when it was taken, in the clock's zone; `21 SEP 18:01` on any other day. |
| `NO DATE` | The first line instead, for a photograph taken before the clock was ever set. |
| `PHOTO 37` | The third line, under the mode: its place in the gallery, 1 the newest. Not shown on the review after a shot until the gallery's page holds it. |
| `JAN` / `FEB` / `MAR` / `APR` / `MAY` / `JUN` / `JUL` / `AUG` / `SEP` / `OCT` / `NOV` / `DEC` | The month in that date. |
| `2 MISSING` | A photo whose capture lost frames: how many lenses that were asked have no file on the card. The red cells under CAMERAS say which. The card does not record which were asked, so in the gallery every lens counts. |
| `1 DAMAGED` | A frame is on the card and would not open. Shown when no lens is missing. The red cell under CAMERAS says which. |
| `MISSING` / `DAMAGED` | A quad's empty quarter: the four cells with that lens red, and why. |
| `NO IMAGE` | The photograph's frames could not be decoded. |

### ROLL

| Text | When |
|---|---|
| `SCAN TO JOIN` | Over the QR, when a Roll is active. |
| `Code` / `Enter this code to join` | The short code under the QR, for someone who cannot scan. |
| `Status` | The row naming what the Roll is doing. |
| `Online` / `Offline` / `Paused` / `No server` / `KINO not answering` | Its value: uploading normally, no network, halted by the server, no Roll server set (`COND_ROLL_NO_SERVER`), or the Roll server not answering. |
| `Photos` | The count of photographs on the card. |
| `Uploaded` | The count of photographs the Roll already holds. Parked uploads are not counted. |
| `12 of 40` / `counting` | Its value, or `counting` while the card is still being read. |
| `3 waiting, saved on the camera.` | Photographs not yet sent. |
| `Check the roll in Studio.` | Under it, when the server halted uploads. |
| `14 saved on the camera.` | No Roll server set: every photograph not on the Roll, parked ones included. Said before any `All uploaded` line. |
| `Set the Roll server in Studio.` | Under it. |
| `They go when KINO answers.` / `They go when Wi-Fi returns.` | Under it, when there is no route to send them. |
| `Uploading, 12 to go.` / `Starting, 12 to go.` | Uploads running, over the progress bar. |
| `Counting the card.` | The upload queue has not finished reading the card. |
| `All uploaded, 12s ago.` / `All uploaded, 5m ago.` / `All uploaded, 2h ago.` | Nothing waiting, and when the last one went. |
| `All uploaded.` | Nothing waiting, and nothing has gone since boot. |
| `Nothing waiting.` | Nothing waiting and no route to send. |
| `Uploads resume when Wi-Fi returns.` | Under it, offline. |
| `NO ACTIVE ROLL` | No Roll joined. |
| `Make a roll in Studio over USB-C.` | With it: how to get one, on a body with no radio or no Roll server address. |
| `Join Wi-Fi to start a roll here.` / `SETTINGS, then CONNECTION.` | With it, in place of the Studio lines: the body has a server address and is not on a network, or its clock is not set yet. |
| `Pair once. Then rolls start here.` | With it: the server is in reach and this camera has no credential. |
| `PAIR THIS CAMERA` | The button under that line. Opens PAIR. |
| `Guests scan its code to see the photos.` | With it: the camera is paired and the server is in reach. |
| `START A ROLL` / `STARTING` | The button under that line; `STARTING` and dead while the server is asked. The roll's QR replaces the screen when it answers. |
| `It appears here with a code guests scan.` | What will be on this screen once there is one. |
| `12 PHOTOS ON THE CARD` / `1 PHOTO ON THE CARD` | No Roll joined: the card's count, in a well at the foot. |
| `They import over USB-C, and upload if a roll is assigned later.` | Under it: the photographs are not stranded. |
| `NO PHOTOS ON THE CARD` | No Roll joined and nothing on the card. |
| `Press the shutter to take one.` | Under it. |
| `The join link is too long to encode.` | The Roll's URL will not fit a QR; the code above it still works. |

### SETTINGS

| Text | When |
|---|---|
| `Display` / `Sound` / `Connection` / `Storage` / `About` / `Status` | The six rows. Status only when a condition is open. |
| `1 MIN` / `2 MIN` / `5 MIN` | Display's value: the sleep time, in the DISPLAY band's words. |
| `OFF` / `LOW` / `MEDIUM` / `HIGH` | Sound's value: OFF when both sounds are off, else the volume in the SOUND band's words. |
| `Not connected` | Connection's value with no network; otherwise the network's name. |
| `4571 LEFT` / `NO CARD` | Storage's value, in the header's words, always shown. About's value is the firmware version. |
| `The card is full, and 2 more` | Status's value: the worst condition, and how many others. |

### SETTINGS > DISPLAY

| Text | Choices, or when |
|---|---|
| `DIM AFTER` | `15 S` / `30 S` / `60 S` |
| `SLEEP AFTER` | `1 MIN` / `2 MIN` / `5 MIN`. Beside DIM AFTER, at the hand's end. |
| `MOTION LIMIT` | `OFF` / `1/12 S` / `1/25 S` / `1/50 S`: the longest exposure a photograph may take (`body.shutterMaxMs` 0, 80, 40, 20). A shorter one stops a moving person and gives a darker picture in a dim room. A value set from a host that is none of the four lights nothing. |
| `AFTER SHOT` | `OFF` / `1 S` / `2 S` / `3 S` / `HOLD` |
| `LENSES OFF AFTER` | `1 MIN` / `5 MIN` / `NEVER`: how long the camera sits unused before the four lenses are switched off. |
| `ATTACHED LIGHT` | `OFF` / `ON`. ON puts a SHOOT button on the finder, for a light on the body that covers the shutter key. Beside LENSES OFF AFTER, at the hand's end. |
| `BRIGHTNESS AND POWER` | The box over the note under the bands. |
| `On or off, not dimmable. Tap the screen to wake. Hold the slide to switch off.` | Under BRIGHTNESS AND POWER: the backlight is a switch, not a dimmer. |

### SETTINGS > SOUND

| Text | When |
|---|---|
| `Shutter sound` | The picker row naming the chosen sound, with its two buttons at the hand's end. |
| `CLICK` / `CHEAP DIGI` / `TINY BEEP` / `MECHANICAL` / `SILENT` | The five built-in sounds; a clip from the card shows its own name. |
| `Play shutter sound` / `Play button sound` | The two toggles. |
| `VOLUME` | The three-segment band. |
| `LOW` / `MEDIUM` / `HIGH` | Its three segments. |
| `5 built-in sounds, and 2 clips from the card.` / `5 built-in sounds. No clips on the card.` | Under the band: where the picker's list comes from. |
| `No audio output on this body` | The amplifier did not start; the controls above do nothing until it does. |
| `The settings above are stored, and nothing plays until the amplifier starts.` | With it: the settings are not lost. |
| `Upload your own in Studio over USB-C.` | Where the sounds beyond the built-in five come from. |

### ROLL > PAIR

The code this camera pairs with. Leaving the screen ends the pairing.

| Text | When |
|---|---|
| `PAIR` | The header. |
| `Asking the roll server for a code.` | The first call is on the air. |
| `CODE` | Over the code, six boxed characters, `K7QM2X`. |
| `Scan with a phone to approve.` | Under the QR of the pairing page's link. |
| `Open the pairing page on a phone.` | In its place when the link did not encode as a QR. |
| `The page asks for this code` / `and the server's setup code.` | Beside the QR: what the page wants. |
| `Runs out in %d min.` | Whole minutes left, rounded up. |
| `Paired.` | For the half second before the screen goes back to ROLL. |
| `The code ran out.` | 10 minutes passed, or the server no longer knows the code. |
| `The roll server did not answer.` | No reply to the first call, or to six polls in a row. |
| `No Wi-Fi or no clock yet.` | The network went between ROLL and here. |
| `The camera is busy with Studio.` | Studio is using the network worker. |
| `The server already holds this camera.` | 409: this serial has a live credential on the server. Revoke it there, then pair again. |
| `The server refused this camera.` | 401 or 403. |
| `The camera could not save the pairing.` | The credential did not store. |
| `The roll server gave an answer the camera does not know.` | Any other reply. |
| `TRY AGAIN` | Under each of those eight: ask for a new code. |

### SETTINGS > CONNECTION > WI-FI

The networks the radio hears, five at most: the one the camera is on, then saved ones, then by signal. A name the panel cannot set shows `?` for each such character. Hidden networks are not listed.

| Text | When |
|---|---|
| `JOINED` | On the row of the network the camera is on. |
| `JOINING` | On the row just pressed, until the network answers. |
| `WRONG PASSWORD` | The network refused the password. Press the row to type it again. |
| `DID NOT JOIN` | The join failed for another reason. Press the row to try again. |
| `SAVED` | Its password is on the camera. A press joins. |
| `OPEN` | No password. A press joins. |
| `NEEDS PASSWORD` | A press opens PASSWORD. |
| `LOOK AGAIN` / `LOOKING` | The bottom row: scan again; `LOOKING` and dead while the radio scans. |
| `Looking for networks.` | No rows yet, radio scanning. |
| `No networks found. Press LOOK AGAIN.` | The scan heard nothing. |
| `The radio is not ready. Press LOOK AGAIN.` | The radio did not take the scan. |

### SETTINGS > CONNECTION > WI-FI > PASSWORD

The keyboard for one network's password. What is typed shows in the clear and is wiped on JOIN, on back and on sleep.

| Text | When |
|---|---|
| `PASSWORD` | The header. |
| `Password for %s` | In the empty field, with the network's name. |
| `SHIFT` | Capitals for the next keys; dead on the symbols layer. |
| `#+=` / `ABC` | To the symbols and back. |
| `SPACE` / `DELETE` | A space; the last character off, dead when empty. |
| `JOIN` | At the hand's end: save and join. Dead under 8 characters. |

### SETTINGS > CONNECTION

| Text | When |
|---|---|
| `Radio` | `Ready` / `Starting` / `Not answering` / `Not working`, or `None` on a body without one. The chip's name and why it is not working go to the log and KDP. |
| `Wi-Fi` | The network's name, `studio-net`, when on one, else `Getting address` / `Connecting` / `Scanning` / `Disconnected` / `Unavailable`, or `Wrong password` when the network refused the saved one. |
| `Signal` | `STRONG` / `OK` / `WEAK` on a network (-60 dBm and better, down to -72, under that), else a dash. The dBm and the channel go to KDP. |
| `Address` | The IP address, or a dash. |
| `Saved networks` | How many. |
| `Studio` | `Connected` / `Not connected`: whether Studio has talked in the last 5 s. |
| `CHOOSE A WI-FI NETWORK` | The button under the zone band, on a body with a working radio and not on a network. Opens WI-FI. |
| `CHANGE WI-FI NETWORK` | The same button, on a network. |
| `No radio on this body. Photos leave over USB-C.` | The no-radio build. |
| `The radio is not working. Photos leave over USB-C.` | The radio build on a body whose radio the firmware cannot reach. |
| `TIME ZONE   UTC+01:00` | The TIME ZONE band, in quiet ink until the zone is set. On the far side from the hand. |
| `+` / `-` | Its two buttons, half an hour a press: a framed pair at the hand's end, `-` on the left. |

### SETTINGS > STORAGE

| Text | When |
|---|---|
| `Card` | `29.7 GB`, `Unreadable` with a card in the slot that did not mount, or `None`. |
| `Free space` | `12.3 GB` or `850 MB`, in whole units, with `12.3 GB  LOW` under 5 % free. |
| `Photos` | `120`, or `DELETING 120 OF 500` while DELETE ALL runs. A dash with no card mounted. |
| `Delete all photos` | The row that opens DELETE ALL. In the fault ink, like every row that erases. |
| `Format card` | The row that opens FORMAT CARD, with `Erases every photo`, `Erases the card so KINO can read it` when a card is in the slot and not mounted, or `No card in the slot` when the slot is empty. In the fault ink. |
| `17.4 GB used` | Under the gauge. |
| `Saves photos fine` / `Failed a write. Change it` / `Not checked yet` | At its right: what the boot write test found. The file system and the test's own word go to KDP. |
| `The card cannot be read` / `No card in the slot` | No card mounted: a card is in the slot, or none is. |
| `Cards over 32 GB come in a format KINO does not read. FORMAT CARD fixes it.` | Under it, for a card with no FAT file system. |
| `Put a microSD card in. KINO finds it.` | Under it, when the slot is empty or the card was pulled. The slot is tried again every 10 s. |
| `Tried 3 times. Take the card out and put it back.` | Under it, when a card is in the slot and will not mount. The error code goes to the log and the KDP status. |
| `Take the card out and put it back.` | Under it, when a card is in the slot and has not mounted yet. The attempt count goes to the log and the KDP status. |

### SETTINGS > ABOUT

| Text | When |
|---|---|
| `Name` | The body's name, only when one is set. |
| `Model` | `KINO D4`. |
| `Hardware` / `Firmware` / `Serial` | The board revision, the firmware version and the serial. |
| `Protocol` | `KDP 3`: the protocol Studio speaks to it. |
| `Card` | `12.3 GB free of 29.7 GB`, `Unreadable`, or `None`. |
| `Uptime` | `3h 12m`, or `4m` under the hour. |
| `CAMERAS` | The heading over the four lenses. |
| `CAM1` / `CAM2` / `CAM3` / `CAM4` | One row per lens: its firmware and sensor, `0.3.1  no sensor` when the sensor did not answer, or `No answer`. |
| `SCAN FOR HELP` | Under the QR that opens a new issue with the serial and firmware filled in. |
| `MADE BY` / `ODD JOBS` | Left of the QR, over and under the ODD JOBS symbol: who made the camera. |

### POWER

| Text | When |
|---|---|
| `Restart` | The row that opens RESTART, with `Opens the menu after`. |
| `Shut down` | The row; it toasts, because the slide is the only way off. With `Hold the power slide`. |
| `Factory reset` | The row that opens the confirm. In the fault ink. |
| `Settings, networks, roll` | Under it: what a reset erases. Photographs are not on the list. |

## The start

The start says nothing in words. The ODD JOBS mark comes up from black with four outlines under it, one per lens in position, the top-left lens first. A cell fills when its lens answers. A cell that stays an outline at about 1.6 s is the lens in that position not answering: its outline turns solid and stays hollow. The cells then become the SHOOT card's four-mark, and the card says the rest in words: `A LENS IS NOT ANSWERING`, with the same cell hollow. A tap shortens the start and presses nothing. After a tap the card can land before every lens is up: a lens still starting is an outline with no line about it, and its cell fills when it answers. Only a lens still silent at about 1.6 s gets `A LENS IS NOT ANSWERING`.

## Dim and sleep

At the dim time the screen darkens under a scrim on an eased ramp over 1.6 s and stays readable; a touch lifts it. On SHOOT the scrim waits until 10 s before the sleep time, or the dim time if that is later, and never comes with sleep off: the finder keeps its contrast while you frame. 
At the sleep time the dimmed picture darkens to the ground over half a second, the ODD JOBS mark and `GOING TO SLEEP.  TAP TO WAKE` fade in from the dark, hold half a second, fade out, and then the backlight drops: two seconds, no cut. DISPLAY says the same under BRIGHTNESS AND POWER: on or off, not dimmable; tap the screen to wake; hold the slide to switch off.
The camera wakes somewhere safe: an open dialog is gone, answered with its safe answer, and SETTINGS and everything under it, POWER and LOOK wake on the menu. SHOOT, the menu, GALLERY, a photograph and ROLL wake where they were. No line says so.

## After a shot

Every photograph opens as the wiggle for the AFTER SHOT time (at least one loop, about three seconds; HOLD stays until a finger moves it), then the screen returns to SHOOT on its own. PHOTO shows the date as `TODAY 18:01` or `21 SEP 18:01` and `SENT` once the Roll holds every frame; gallery tiles carry the same `SENT` badge.

## Help

ABOUT carries a QR under SCAN FOR HELP that opens a new issue with the serial and firmware version filled in. CONNECTION has the TIME ZONE band; the clock is on UTC until it is set there or by Studio.

## Field log

Every 30 s the log ring is appended to `/KINO/LOGS/BOOT-nnnnn.TXT` on the card; the twenty newest boots are kept. A person can copy the file from a card reader and send it. The ring holds 600 entries and carries evidence only: per-frame and per-poll numbers are telemetry and are dropped unless `body.log.telemetry` is set, which is a bench setting Studio can turn on. Clearing the logs from Studio hides what came before and does not stop the file.
