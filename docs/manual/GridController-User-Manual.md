# 1. Getting started

## What Grid Controller is

Grid Controller is a standalone, touch-only beatmaking app for the Galaxy Z Fold7 and for Windows 11. It has pads, a drum and melodic program editor, a step sequencer, a mixer with built-in effects, clips and arrangement capture, audio tracks with regions, a sample library with microphone capture, and WAV export. Everything is on the device: no accounts, no cloud, no MIDI, no external controllers.

The app saves its work automatically. There is no Save button.

## The screen: seven tabs, the transport strip, the pane

The bottom of the screen has a fixed tab bar with seven tabs, always in this order: Perform, Steps, Mix, Program, Session, Arrange, Library. A tab swaps the whole pane above it. The tab bar never scrolls and never moves.

Just above the tab bar is the transport strip. It is always visible: a 24 px status line at its top, then **Play**, **Stop**, **Rec**, **Q**, **Undo**, **Click**, the tempo cell, and the data readouts (position, sample rate, output name, touch latency, record phase, and the message line).

The status line runs the full width at every screen size and shows five readouts in one row, left to right: the position in minutes, seconds and tenths, the sample rate, the voice count (active out of 64), the output cell, and the save state. The output cell reads **BT route** when Bluetooth playback-only mode is on; otherwise it reads buf followed by one device buffer in milliseconds (for example buf 80.0ms). That number is one audio buffer, not the total delay through the device. The save state is one of SAVED, AUTOSAVED, UNSAVED or READ ONLY; chapter 2 explains each word.

Below the status line, on wide screens, the data lines show the position with milliseconds, the sample rate, the output device name at the right, the touch latency, the record or count-in phase, and the message line where a refusal reason or a notice appears. The latency readout shows the measured touch-to-audio delay, or **BT route** when Bluetooth playback-only mode is on. On the cover screen only the status line is shown (see chapter 12).

The top of the pane belongs to the tab you picked. Some panes also open cards, drawers or overlays over their own area: the clip editor, the region card, the export card, the preset chooser, the tag editor, and this manual.

## Touch gestures: tap, hold, drag, pinch

- A tap selects, toggles or launches, depending on the control.
- A hold (about a third of a second) opens the secondary action: in Session, hold an empty slot to capture a clip and hold a filled slot to open its editor; on the transport strip, hold **Undo** to redo the last undone step.
- A drag sets a value: drag a mixer cell up or down, drag the step editor cells, drag a trim or fade handle. The value commits when you lift your finger. An unchanged drag commits nothing.
- A pinch on the Steps grid zooms it; drag the beat header to pan a zoomed grid.
- A vertical flick scrolls a list. Lists scroll vertically only; nothing scrolls sideways.

## Opening and closing this manual

Open the Library tab. In the top band, immediately left of **PROJECTS**, tap **?**. The manual opens over the whole pane, the transport strip and the tab bar. Its header reads USER MANUAL with the app version. Playback keeps running while you read; only input to the app underneath is paused.

The manual opens on its contents list. Tap a chapter to read it. The **CONTENTS** cell at the top left returns to the list. The **CLOSE** cell at the top right closes the manual and returns you to the tab you were on before.

While Bluetooth playback-only mode is on, its warning band stays visible above the transport strip even with the manual open.

## Finding a control by name

Every control name in this manual is written the way it appears on screen, in capitals where the app uses capitals. If the manual says tap **PRESET**, look for the cell labelled PRESET in the Steps record row. The Controls glossary in chapter 15 lists the names by tab.

# 2. Ideas and words

## Project, banks and pads

A project holds all of your work: pad assignments and programs, patterns, tracks and mixer settings, clips, arrangement and regions. Its own undo history travels with it.

There are 8 banks of 16 pads, 128 pads in all. The Perform pane's bank buttons read **Bank 0** to **Bank 7**; after a kit pack import a bank can carry the kit's name instead. The Steps pane's bank row labels the same banks **B0** to **B7**.

## Drum pads and melodic pads

A drum pad stacks up to four sample layers, each with its own level, pan, tune, filter, envelope, velocity band and choke or mute group. A drum pad plays every sounding layer on each hit.

A melodic pad is an instrument: up to eight zones, each mapping a key range and a velocity band to one sample, plus a shared filter and envelope. In Play mode a melodic pad plays one note at its mapped pitch. In Note mode the whole grid becomes a keyboard for the selected melodic pad.

An unassigned pad is silent by design. It never makes a sound.

## Patterns, steps and the step lane

A pattern is a grid of steps. Each step is one sixteenth note. A pattern holds records: a drum record lives on a bank, a pad and a step; a melodic record adds a note number, so several notes on one step form a chord.

A record carries a velocity, a probability, a ratchet count, an on/off flag and a length. Length 0 is natural: the sound rings out on its own, or for a held melodic note, for as long as it was held when recorded. A set length is a percentage of one sixteenth; it can run past 100 percent across the bar line.

A pattern is up to 64 steps long. Swing shifts the off-beat sixteenths. The pattern also carries the count-in bars and quantise strength used by recording.

## Clips, tracks and regions

There are 8 tracks. A track is a mixer strip with a name and a colour, and it receives pads routed to it.

A clip is a snapshot of one track's part of the pattern, taken when you capture it. Clips live in the Session grid and are placed on the Arrange timeline as spans.

A region is an audio file playing from a track's strip, placed on the Arrange timeline at a bar. Regions have trim, fades, a loop flag and a name. Unlike clips, regions play whenever the transport plays.

## The sample library

The sample library is the shared store of every audio file the app knows: imported WAV, AIFF and MP3 files, kit pack samples, and recordings made with the microphone. Each entry has a name, its rate and duration, optional tags and a recorded-origin chip if it came from the microphone.

Trimming or normalising a library entry never edits it in place. It creates a new entry; the original stays in the library.

## Undo

Every change you make to project state is one undoable step: a step programmed, a value dragged, a pad muted or assigned, a clip captured, a region moved, a take committed, a preset applied, a project reset. Tap **Undo** on the transport strip to undo the last step.

Undo steps are one per gesture, not one per change inside a drag. A gesture that changes nothing adds no step. The undo history is part of the project and survives save and reload. To redo a step you undid, press and hold **Undo** for about a third of a second. Each hold redoes one step. While a hold fires the button label reads **Redo**; the Undo label and the **hold: Redo** hint under it are dimmed when there is nothing to undo or redo respectively.

## Save and autosave

The app autosaves while you work: about every 30 seconds when no change is in flight. On launch it restores the most recent autosaved or saved project. Project reset, take recording and export briefly hold the autosave so a half-finished change is never written. Switching to another project autosaves the one you leave.

The transport strip's status line shows the save state as one word:

- SAVED: the project file holds everything; nothing is waiting to be written.
- AUTOSAVED: your latest changes are in the autosave; they reach the project file at the next explicit save.
- UNSAVED: there are changes made since the last save or autosave. They reach the autosave within about 30 seconds while the app is idle.
- READ ONLY: the project is open for viewing only; nothing is written.

UNSAVED and READ ONLY are shown in amber. A dash -- appears when no project is open.

# 3. Perform

## The pad grid and the banks

The Perform tab shows the current bank's 16 pads in a 4 by 4 grid. Above the pads are the mode row (**Play**, **Assign**, **Mute**, **Note**), the bank row (**Bank 0** to **Bank 7**, or a kit's name), and the velocity tier row (**Soft 50**, **Medium 90**, **Hard 120**).

Tap a bank button to switch banks. The bank choice is not saved with the project. Tap a pad in Play mode to play it. A held pad keeps sounding for looped melodic notes and is the input for note repeat.

## Assign mode

Tap **Assign**, then tap the pad you want to fill. A chooser lists the library entries. Tap a sample to assign it to that pad, or **Cancel** to leave it alone. Assigning a sample that is not yet in the project adds it to it. Assigning the sample that is already on that pad changes nothing and shows a short amber notice instead.

Assigning to a pad that already has a program replaces its program. A pad's routing to a track is set in the Program tab's output selector or in the Mix tab.

## Mute mode

Tap **Mute**, then tap a pad to mute or unmute it. A muted pad refuses new hits and cuts any voices it is already sounding. A muted pad shows MUTED on its face. Pad mutes are performance state: they are not saved and cannot be undone.

## Note mode

Note mode turns the grid into a keyboard for the selected melodic pad. Select a melodic pad first, then tap **Note**. The grid's pads now play the selected instrument's notes: the lowest mapped key sits on bank 0 pad 0, each pad up one semitone, banks continuing upward. Notes beyond note 127 are clamped to 127.

The selected instrument does not change when you touch keys; tapping keys only plays notes. If the selected pad is not melodic, the NOTE segment is dimmed and tapping it names why, without changing the mode.

## Velocity tiers: Soft 50, Medium 90, Hard 120

The tier row sets the velocity used for new pad hits and for new recorded steps. **Soft 50** = velocity 50, **Medium 90** = velocity 90, **Hard 120** = velocity 120. Medium is the default.

Changing the tier never changes notes or steps you have already recorded; it is the capture default only. Each tier tap is one undoable step.

## What a muted or melodic pad looks like

An assigned pad is filled with the assigned colour. An unassigned pad is dark and reads unassigned. A muted pad shows MUTED. A melodic pad shows its zone count, for example MEL 2Z, and its face uses the melodic styling rather than the drum look.

# 4. Steps

## Choosing a bank

The Steps tab shows one bank's pattern: 16 rows (the bank's pads) against the pattern's steps. Tap a bank button in the bank row at the top to pick which bank to edit. Banks are edited independently; all banks share the one pattern length, swing and tempo.

## The grid, the beat header, zoom and pan

Above the grid is a beat header showing the absolute beat number over each group of four steps, with brighter bar starts. At the right of the row a readout such as x1.5 shows the current zoom.

By default every step column fits the width, all the way to 64 steps. Pinch on the grid to zoom in; the column under your fingers stays put. While zoomed, drag the beat header sideways to pan, or use the horizontal wheel on Windows (Shift with the wheel). Zoom never goes out past fit, and a column is at most 72 px wide. While playing, the playhead scrolls into view; a manual pan you are holding is not overridden.

A tap on an empty grid cell programs a step with the defaults: the current tier's velocity, probability 100 percent, ratchet 1, length natural. The tap commits on release, and a pinch or drag starting on the cell programs nothing. Tap a filled cell to select its record for the editor below.

A step with a probability, ratchet or length other than the default shows a letter badge with its value at the top of its cell (for example P50, R3, L200) once the cell is at least 26 px wide. When the cell is narrower, from 6 px to 25 px wide, three small amber marks along the top edge stand for the same three things: probability at the left, ratchet in the middle, length at the right. On a melodic row, a slot that holds recorded notes and no drum step shows a bar along its bottom edge; once the cell is at least 26 px wide the note count is drawn inside the cell above the bar at the right, as N followed by the count.

## The velocity lane

Below the grid, each programmed step has a bar in the velocity lane. Drag a bar up or down to set that step's velocity. The bar is absent for empty steps and does not drag.

## The step editor: VEL, PROB, RATCH, LEN, STEP, DEL

Select a step in the grid and the editor row shows its values in six cells: **VEL**, **PROB**, **RATCH**, **LEN**, **STEP** and **DEL**.

- **VEL** is the step's velocity, 1 to 127. Drag up or down.
- **PROB** is the probability the step fires, 0 to 100 percent. A lower value makes the step fire only sometimes.
- **RATCH** is the ratchet count: the step fires that many times inside its slot.
- **LEN** is the step's length. LEN FULL means natural (the sound decides). A percentage sets how long the step sounds relative to one sixteenth, up to 6400 percent. Drag up for a longer step: the first 100 percent moves in 1 percent steps, above that the drag moves in whole sixteenths up to one bar, then in whole beats up to 6400 percent. A tap toggles between FULL and the last set length.
- **STEP** is the step's on/off switch. Turning a step OFF silences it but keeps its settings, so you can bring it back with its values intact.
- **DEL** removes the record for good. Undo restores every field.

Every gesture commits exactly one undoable step on release. An unchanged gesture commits nothing.

## The NOTE lane

For a melodic pad's row, a NOTE strip appears under the velocity lane: steps run left to right, and the vertical axis is the note number. Each recorded note is a cell showing its note number and filled to its velocity; the selected record has an amber outline.

Tap a note cell to select it. Drag a note cell up or down to move it to another note; the commit is one undoable move. If the target key already holds a note at that step, the move is refused, the selection stays on the original note, and the transport strip's message line names the reason for three seconds. Drag the empty strip vertically to scroll the note axis (it spans notes 0 to 127). The velocity lane follows the selected note when you drag it, and the step editor edits the selected note record, note-qualified.

## Pattern settings: LEN and SWING

At the top of the Steps pane the settings row shows LEN with the pattern length in steps and SWING with the swing percentage. Drag either cell up or down and release to commit one command. The pattern length is 1 to 64 steps; swing is a 50 percent and upward shift of the off-beat sixteenths.

Two stepper cells sit right of SWING: tap **-** or **+** to move the length through 4, 8, 16, 32 and 64 steps. Each tap is one undoable step. A stepper that cannot move further is dimmed.

## The record row: IN, Q, REPEAT, Q>NOW

The record row mirrors the transport's Q drawer. It shows IN with the count-in bars (0 to 2), Q with the quantise strength (0 to 100 percent), the REPEAT toggle, and Q>NOW.

- IN sets how many bars of count-in clicks play before recording starts.
- Q sets the quantise strength: 100 percent snaps recorded notes exactly to the grid, 50 percent halves the distance to it, 0 percent leaves timing alone.
- REPEAT turns note repeat on or off. While it is on and the transport is playing, a held pad re-fires on every sixteenth of the grid until you let go.
- Q>NOW applies the current quantise strength to the recorded timing already in the pattern. One undoable step.

Drag the IN and Q cells; tap REPEAT and Q>NOW.

## PRESET: starting patterns

The **PRESET** cell opens a chooser of 13 built-in drum patterns in three families: Drum & Bass (6, including Halftime), House (3) and Hardstyle (4). Each preset is one bar long and carries its own tempo and swing.

A preset matches the pads of the selected bank by the names of the samples assigned to them: kick, snare, clap, closed hat, open hat, percussion and bass. It applies to the selected bank only. A role the bank cannot match is left silent and named in the result; a bank with no matching roles refuses and changes nothing.

If the bank already contains pattern records, a confirmation asks before replacing it. Choose **OVERWRITE** to replace the bank's records (drum and note records both) or **CANCEL** to leave everything alone. Applying a preset that already matches the bank changes nothing and says so. One undo restores the bank.

The first chooser card also has two rows for your own patterns: **SAVE FILE** and **LOAD FILE**.

## Saving and loading a pattern file

Tap **PRESET**, then **SAVE FILE**, type a name and tap **DONE**. A name is 1 to 32 letters, digits, - or _; the default is Pattern-1, Pattern-2 and so on. **CANCEL** leaves the card without saving. If a stored pattern already has that name, ignoring case, an OVERWRITE confirmation asks before replacing it. A save is not a project change. The card reports Saved with the step count, or Not saved with the reason.

The file holds the selected bank's steps and the pattern length and swing; it does not hold the tempo. The steps land on the same pad numbers they were saved on.

Tap **LOAD FILE** to see the saved patterns, then tap one to load it into the selected bank. The card lists the stored files that fit above its result area. If the bank already equals the file, nothing changes and the card says Already matches; otherwise a confirmation asks before the bank's records are replaced. A file that cannot be read skips the confirmation and shows Not loaded with the reason instead. One load is one undoable step.

In the list, **EXPORT** writes the selected file to a place you choose and **IMPORT** reads a pattern file from one. Tap a stored name to select it; answering **CANCEL** on its overwrite confirmation leaves it selected so you can export it without loading it. With nothing selected EXPORT reports Not saved with the reason. A successful export reports Exported with the file name. On Windows the saved file gets the .gcpat suffix if you leave it off. IMPORT stores the picked file under the name written inside it; if a stored pattern already has that name, ignoring case, the import is refused and the stored file is kept.

# 5. Program

## Drum and melodic programs

The Program tab edits the selected pad (the last pad you touched in Perform). The header shows the pad's kind, **DRUM** or **MELODIC**, and the output selector. A drum pad has layers; a melodic pad has zones. The kind is fixed when the pad is created.

## Layers and their controls

A drum pad has up to four layers, listed as L1 to L4. Each layer row shows the assigned sample's name and a field row with **LVL**, **PAN**, **TUNE**, **FLT**, **CUT**, **RES**, **ATK**, **DEC**, **SUS** and **REL**. Drag a field up or down to change it. FLT selects the filter type: LP (low-pass), HP (high-pass) or off.

Tap a layer's name cell to open the sample picker. Tap **+ Add layer** to add a layer, and tap the small x on a row to remove it. Previewing a change is non-undoable; lifting your finger commits one undoable change.

If the card is taller than the pane, a scroll bar appears at the right; drag it to reach the lower controls.

## Velocity bands

Each layer sounds only for velocities inside its band. The band strip runs from 1 to 127; drag a band's edges to narrow or widen it, and tap inside the strip to audition the layer at that velocity. When bands overlap, the layer order decides.

## CHOKE and MUTE groups

Drum layers can join a choke group or a mute group. The CHOKE and MUTE selectors on a layer row show a group name such as G1, G2 and so on; tapping cycles the membership.

A new hit in a choke group cuts earlier voices in the same choke group. A new hit in a mute group cuts sounding voices in the same mute group. Use choke for an open hat cut off by the next hat; use mute for a tom or percussion family that should never overlap itself.

## Melodic zones

A melodic pad has up to eight zones, listed as Z1 to Z8. Each zone row has fields: **KEY LO**, **KEY HI**, **BAND LO**, **BAND HI**, **TUNE**, **LOOP IN** and **LOOP OUT**. Drag the fields to change them. Tap a zone row to select it; the source card below shows the selected zone's sample, its waveform and its loop handles.

A note is played by the first zone in document order whose key range contains the note and whose velocity band contains the hit velocity. If no zone contains the note, the nearest zone boundary is used and the note still sounds. A note outside the zone's range is played at the nearest boundary pitch.

Tap **+ Add zone (up to 8)** to add a zone and the x on a row to remove it. Overlapping zones are legal; the first containing zone wins. A single-key zone is legal.

When the card is taller than the pane it scrolls vertically, with a scrollbar when the content overflows; the shared filter, the envelope and the source card are below the zones. On the cover that starts at three zones.

## The shared filter and envelope

Melodic pads have one filter and envelope shared by all zones: **FLT**, **CUT**, **RES**, **ATK**, **DEC**, **SUS**, **REL**. Drag a control to change it. FLT selects LP (low-pass), HP (high-pass) or off. These are the same controls a drum layer has, applied to the whole instrument.

## Output routing

The Out selector in the header shows **Out: Master** or the name of a track. Tap it to cycle the pad's output through Master and the tracks. A pad routed to a track plays through that track's strip: its level, pan, sends, inserts, mute and solo all apply. The same routing can also be set from a track's routing cell in the Mix tab.

# 6. Mix

## Tracks and the MASTER strip

The Mix tab starts with **+ Track** and lists up to 8 tracks, then the MASTER strip at the bottom. **+ Track** adds a track named Track N; tap the x on a track to remove it (a confirmation is not asked; undo restores it along with the pads' routing). When all 8 tracks exist the button reads Add (8) and adds no more.

Each track strip carries its name and colour, its level, pan, four sends, four insert slots, its M and S buttons, its routing cell and its remove x. The MASTER strip has a level and two insert slots and no pan. Drag the level or pan cell up or down to change it; one undoable step per drag. The level is 0 to 1000 with 1000 as unity and the pan is -100 to 100 with 0 in the centre.

## Level and pan

Drag the level cell up or down: the number shown is the strip's level. Drag the pan cell: negative is left, positive is right. Each drag is one undoable step, and an unchanged drag adds nothing.

## Sends A, B, C, D

Each track has four send cells, labelled A, B, C and D. The line under the mixer reads **Sends: A reverb | B delay | C filter | D saturation**. Each send is fixed to its named effect: A sends to the reverb, B to the delay, C to the filter and D to the saturation.

Drag a send cell up or down to set how much of the track feeds that send. Sends are post-fader: they follow the track's level and pan. Each send return runs at unity gain and keeps ringing after its source stops; muting or soloing the track silences the track's own output and sends, but a reverb or delay tail already in the return keeps sounding.

## Inserts and the insert card

Each track has four insert slots in chain order; the master has two. An empty slot shows a dash. Tap a slot to cycle its type through the six built-in effects: **FILT** (low-pass filter), **EQ** (three-band equaliser), **CMP** (compressor), **DLY** (delay), **REV** (reverb) and **SAT** (saturation), and back to empty.

Tap an insert slot on a track to open the insert card, which edits the selected slot in detail. The card shows four slot navigation cells (**< TRK**, **TRK >**, **< SLOT**, **SLOT >**), a type header ending in tap = next type, and the slot's parameter cells. The parameter names depend on the effect:

- FILT: CUT, RES.
- EQ: LO, MID, HI, F.
- CMP: THR, RAT, ATK, REL.
- DLY: MS (10 to 1000 ms), FB, MIX.
- REV: SIZ, DMP, MIX.
- SAT: DRV, MIX.

Drag a parameter cell up or down to change it. Changing a parameter keeps the effect's tail ringing; changing the slot's type resets it and starts the new effect fresh. The master's strip opens the same card on its slots, with the header marked MASTER.

## M and S

Tap **M** to mute a track and **S** to solo it. A muted or non-soloed track's dry output and sends go silent while the send returns keep ringing. Mute and solo are performance state: they apply at once to the running engine and are not saved with the project. Every track's flag is its own; any solo silences every track that is not soloed.

## Routing pads to tracks

Each strip's routing cell shows how many pads are routed to it. Tap the routing cell to route the first pad whose output is not already this track to it (one undoable step). To pick a specific pad's route, use the Out selector in the Program tab. A pad routed to a track plays through that strip; a pad routed to Master plays through the master strip only.

# 7. Session

## The clip grid

The Session tab shows 8 track rows and 6 clip slots per row. A filled slot shows the clip's name on its track's colour. A queued clip has a dashed amber outline, a playing clip has a solid outline in the track's colour.

## CAPTURE: recording a clip

Hold an empty slot for about a third of a second to capture a clip there. The capture takes a snapshot of that track's part of the pattern (the steps of the pads routed to that track) and names it automatically Clip N. If the track has no routed pads with steps, nothing is captured.

The **CAPTURE** chip arms arrangement capture. While it is armed, launching and stopping clips while the transport plays records each change as spans on the Arrange timeline. Tap the chip again to disarm; the recorded spans commit as one undoable step. The readout next to the chip shows idle, armed or capturing.

## Launch and stop at the bar

Tap a filled but inactive slot to launch its clip. It queues and starts at the next bar line, not at the moment you tap. Tap a playing clip to stop it at the next bar line. Tap a queued clip to cancel its launch. Clip changes are bar-aligned.

## The clip editor

Hold a filled slot to open the clip editor card. The card shows:

- the clip's name, which you can edit;
- LEN with the clip's length in bars: drag the cell up or down;
- FOLLOW with its follow mode, tapped to switch between FOLLOW none and FOLLOW ->NEXT (when the clip ends, the next clip in the same track launches);
- **LOAD->LIVE**, which loads the clip's steps back into the live pattern so you can edit them in the Steps tab;
- **REMOVE**, which removes the clip from the Session grid and from every arrangement span that used it;
- **X** to close the card.

Each confirmed edit is one undoable step; an edit that changes nothing commits nothing.

# 8. Arrange

## The bar ruler and locating

The Arrange tab shows a numbered bar ruler across the top of the timeline, with bar numbers every 16 bars. The timeline fits all 256 bars across the width; nothing scrolls horizontally. Tap the bar ruler to move the playhead to that bar. The locate is one transport move with no document change and no undo step.

## Lanes, spans and regions

There are 8 track lanes. Two kinds of blocks appear in them:

- A clip span is a clip placed at a bar, coloured by its track, with the clip name. Select a clip in Session, then tap its track's lane to place it at that bar. Drag a span to move it, drag its edge to resize it, and tap its X to remove it.
- A region is an audio file placed at a bar, coloured by its track, with its name and a small waveform. A region is created from the Library's sample editor with a track target; it lands at the playhead's bar. Drag a region sideways to move it in whole bars; tap it to select it and open the region card. The selected region's X removes it.

The selected region shows an amber bar at its right edge. Drag that bar to change its length in whole bars; on the overview a short region's bar sits a little to the right of the block and is joined to it by a thin line. The X at the left of the selected region removes it.

Spans and regions cannot overlap each other on the same track. Placing, moving, resizing or removing any of them is one undoable step.

While a region, span or export card is open, the lanes end above the card. Drag a track's name cell up or down to scroll the lanes; on Windows the mouse wheel scrolls them too. Opening a region or span card brings its track into view. Tap the lane body, not the name cell, to place the selected clip.

When the lanes do not all fit, a scroll bar appears on the track-name column. Drag the track names, or the bar, to move through the tracks.

## Region and span cards

Tap a region to open the REGION card. It shows the region's name, START (BAR) and LENGTH (BARS) with - and + cells, a frame readout, a TRIM IN/OUT waveform strip, a FADE IN/OUT strip, **LOOP ON** or **LOOP OFF**, **REMOVE** and **CLOSE**. Drag the trim handles to choose which part of the source plays; drag the fade handles to set fade in and fade out. Each completed gesture commits one undoable edit. A short source with loop off plays once and then stays silent for the rest of the region; with loop on it repeats.

Tap a span to open the SPAN card. It shows SPAN with the clip's name, START (BAR), LENGTH (BARS) with - and + cells, **REMOVE** and **CLOSE**. One edit per gesture, one undo per edit.

## Stream chips: RDY, PRE, MISS, IDLE and drops

Each track lane has a small stream-state chip:

- RDY: the track's audio is ready and streaming.
- PRE: the track's audio is being prepared.
- MISS: the audio data for a region is missing. Re-assign or re-import the sample, or let the app re-mint the data from the library entry.
- IDLE: the track has no audio to stream.

If a lane ever ran out of audio while playing, it shows a count such as 3 DROP. Dropped frames are counted, never hidden.

## Arrangement playback: PLAY-ON and PLAY-OFF

The **PLAY-ON** / **PLAY-OFF** cell in the header switches arrangement playback. With PLAY-ON, the clip spans on the timeline play: at each bar the arrangement's spans decide which clips are active, and the timeline's playhead moves with the transport. With PLAY-OFF, only the live pattern plays. When the playhead lands on a bar, including after a locate, that bar's spans take effect. Audio regions play whenever the transport plays, whatever the arrangement toggle says.

The capture readout in the header shows CAP idle, ARMED or CAPTURING and counts any dropped capture events. On the cover, while the lanes scroll, the short hint replaces the idle readout; while capture is armed or capturing the readout stays visible and the short hint is not shown.

## The EXPORT card

**EXPORT** in the header opens the export card. It offers two formats and two depths and two rates. FORMAT is **MIX** (one WAV of the whole arrangement) or **STEMS** (one WAV per track: the track's own post-fader, post-insert output, without send returns or master inserts). BIT DEPTH is **16-BIT** or **24-BIT**. SAMPLE RATE is **44.1 kHz** or **48 kHz**.

The export renders from bar 0 to the end of the arrangement plus a two-bar tail. It refuses when the arrangement has nothing in it, when a capture is pending, or while a command is still being applied; the card names the reason. While rendering the card reads RENDERING with a percentage and a frame count, then shows the result, naming how many files were written and how many frames. **CANCEL** during a render cancels it and removes the partial file. On Windows you pick a save file for a mix or a folder for stems; on Android you pick a document for a mix or a tree for stems.

# 9. Library

## Search and tags

The Library tab's top band has a search field, a **?** cell that opens this manual, **PROJECTS**, and **IMPORT**. Type in the search field to filter the rows by name or tag. The search field hides while the sample editor is open and returns when you close it.

Below the band is a row of tag chips when any tags exist. Tap a chip to filter the rows to that tag; tap it again to clear the filter. On a library row the TAGS cell opens the tag editor: **TAGS:** shows the entry's name, the entry's tags each have an x to remove it, **ADD** adds the text in the field, **REMOVE ENTRY** removes the library entry (with a confirmation that names everything that references it), **DONE** saves the tags, and **CANCEL** leaves without saving.

## IMPORT: samples and kit packs

Tap **IMPORT** to open the platform file picker. You can import audio files, a kit pack folder, or a kit pack archive. Imported audio is stored once: importing the same file twice re-uses the same entry.

A kit pack brings several samples and kit definitions at once. Each kit becomes a named pad bank in the Perform tab, and a confirmation names the banks and pads that will be filled before you proceed. After the import the card shows **IMPORT SUMMARY:** with counts, or **IMPORT REFUSED:** with one line per refused file naming its reason. Tap **CLOSE** to dismiss the card.

The empty library shows the line the library is empty - tap IMPORT to add samples.

## Recording with the microphone

The capture card at the top of the rows has a **REC** cell. Tap **REC** to start recording from the microphone; it changes to **STOP** while recording and the card shows elapsed time against the 5-minute cap, frames captured at the granted rate and channel count, and the dropped-frame count. Tap **STOP** to finish; the recording joins the library as a new entry, marked with a MIC chip.

If the microphone is unavailable the cell reads **MIC X** and the card names the reason. If the project cannot yet place the finished take, the card retains the recorded audio and lets the record cell retry the commit.

## Rows and audition

Each row shows the entry's name, its rate and duration, the TAGS cell, the MIC chip if it was recorded, and a **TRIG** / **STOP** cell on the left. Tap **TRIG** to audition the entry and **STOP** to stop it. Tap the row itself to open the sample editor.

## The sample editor: TRIM, NORMALISE, ASSIGN

The editor shows the entry's name with its channel count, sample rate and duration in seconds, and its waveform. Pinch the waveform to zoom in and drag it sideways to move along the sample; pinch out to see the whole entry again. A pinch cancels an armed handle preview and restores the previous range. Drag the in and out handles to choose the range to keep; the readout shows the frame numbers. Four cells under the waveform, **IN -**, **IN +**, **OUT -** and **OUT +**, move a handle by 10 milliseconds per tap; each tap applies on release, and a pinch or drag starting on the cell changes nothing. The readout shows each handle's time and frame and the length between them. **TRIM** commits the trim as a new library entry (unchanged when the range is the whole file). **NORMALISE** raises the entry to the fixed -1 dBFS target as a new library entry. Both mint a new entry; the original is kept, and **BACK** steps back through the entries you made this session. **TRIG** / **STOP** auditions the current entry.

**ASSIGN** opens the chooser: pick a bank cell (0 to 7) and a pad cell to assign this entry to that pad, or tap a track name to place it on that track as a region (see below). Tap ASSIGN again to close the chooser.

## Placing a sample on a track

In the assign chooser, tapping a track name places the whole sample as a new region on that track at the playhead's bar, trimmed to the whole source and with loop off. Adjust it afterwards from the Arrange tab's region card: start bar, length, trim, fades and loop. The region's file is prepared automatically; its stream chip shows its state.

## RESET

Open **PROJECTS** in the Library top band, select the open project and tap **RESET**. The confirmation titled RESET PROJECT? opens. It states exactly what will be cleared: the whole project including pads, patterns, tracks, clips, arrangement, regions and mixer settings, and the undo history. It also states what is kept: the sample library with its samples, names and tags.

Tap **RESET** to confirm; **CANCEL** closes the confirmation with nothing changed. Confirming stops playback at bar 0, cuts sounding voices, clears performance state, and writes a fresh empty project. The library is untouched.

# 10. Transport and timing

## Play, Stop and rewind

Tap **Play** to start the transport from the current playhead position. Tap **Stop** to stop. Stopping keeps the playhead where it stopped. To return to the start, tap **Stop** again while already stopped: this moves the playhead to bar 0. You can also tap a bar on the Arrange ruler to move the playhead to that bar.

The playhead is the app's only clock: the position readout, the step playhead and the arrange playhead all follow it.

## Rec and the count-in

Tap **Rec** to arm recording; the cell turns amber and the readout shows REC armed. Tap **Play** to start: the count-in plays its clicks (0 to 2 bars, set with IN), then the transport starts and the readout shows REC capture with the Rec cell in teal. Play pads or keys to record them. Each hit is recorded with its velocity, its timing offset from the swung grid line and, for melodic notes, its held length. Tap **Stop** to end the take; the recorded hits commit together as one undoable step.

A hit on the same pad and step replaces the previous one's velocity and offset but keeps its authored probability, ratchet and length settings. If the pattern is full, the take refuses and names the limit.

## The Q drawer and quantise

Tap **Q** on the transport to open the Q drawer above the strip. It holds four cells also found in the Steps record row: IN (count-in bars), Q (quantise strength), REPEAT (note repeat) and Q>NOW (quantise now). Drag IN and Q up or down; tap REPEAT and Q>NOW. The drawer closes when you tap **Q** again or open the tempo drawer.

Quantise moves recorded timing toward the nearest grid line in proportion to the strength: 100 percent snaps exactly, 0 percent does nothing. Q>NOW quantises what is already recorded and is one undoable step.

## Click

Tap **Click** to turn the metronome on or off. Click ticks every beat while the transport plays. During a count-in the clicks always sound, even with Click off. The metronome is independent of the patterns and does not count as a voice.

## TEMPO

The tempo cell sits at the left of the transport strip. On wider screens it reads the tempo followed by TEMPO; on the cover screen it shows the number. Tap it to open the tempo drawer with four cells: -10, -1, +1 and +10. Each tap nudges the tempo by that many beats per minute and is one undoable step. The tempo stays within 20 to 300 BPM. A cell at the limit is dimmed and does nothing.

## The status line and the readouts

The transport strip opens with a 24 px status line. It shows five readouts in one row: position (minutes, seconds and tenths), sample rate, voice count, the output cell, and the save state.

The output cell reads BT route in Bluetooth playback-only mode. Otherwise it reads buf followed by one device buffer in milliseconds, for example buf 80.0ms on a desktop output or buf 32.0ms on a phone output. That is one granted audio buffer, not the total delay from touch to sound.

On wide screens the line below shows the position with milliseconds, the sample rate, and the output device name at the right: the device the app is playing to (for example Speakers), or wired output when a wired route reports no device name, or BT: followed by the device name for a Bluetooth output, or output unknown when the output cannot be classified. That line also shows the touch latency, the record or count-in phase, and the message line where a refusal reason or a notice appears.

On the cover screen only the status line shows these readouts; chapter 12 describes the cover layout.

The save state is the word SAVED, AUTOSAVED, UNSAVED or READ ONLY; chapter 2 explains each one.

## Undo and Redo

Tap **Undo** to undo the last undoable step. Every command from a gesture, a drag, a tap toggle, a take commit, a clip edit or a region edit is a step. Non-undoable things are performance state only: pad mute, track mute and solo, the selected tab, the selected pad or step, and previews while a drag is still in flight.

Undo acts when you release the button. Press and hold it for about a third of a second to redo the last undone step instead; one hold is one redo. While the hold fires the button label reads **Redo**; the Undo label is dimmed when there is nothing to undo, and the **hold: Redo** hint under it is dimmed when there is nothing to redo. Sliding off the button cancels an armed Undo or hold. A new edit clears the redo steps.

## Note repeat

Turn **REPEAT** on from the Q drawer or the Steps record row. While the transport plays, a held pad re-fires on every sixteenth of the grid, with swung lines respected, until you release it. Releasing stops the repeats. Repeat works on drum pads and melodic pads; in Note mode the held key's note is the pitch that repeats.

## Recording a take step by step

1. Pick the bank and (for melodic) the pad you want to record on.
2. Set the tier if you want a different velocity for new hits.
3. Set IN if you want a count-in longer than one bar.
4. Tap **Rec** to arm.
5. Tap **Play**. The count-in runs, then capture starts with the transport.
6. Play pads or keys. Hold pads to control length; hold a melodic pad for a longer note.
7. Tap **Stop**. The take commits as one undoable step.
8. Optional: set Q and tap Q>NOW to tighten the timing.
9. Tap **Undo** to reject the take and try again.

# 11. Bluetooth playback-only mode

## What changes

When the audio output is a Bluetooth device, the app switches to playback-only mode. A full-width warning band appears above the transport strip reading **BLUETOOTH: PLAYBACK ONLY - TIMING UNRELIABLE**. The latency chip is replaced by **BT route**, and the output name on the wide data line reads BT: followed by the Bluetooth device name. The Perform pad grid shows a red outline, Rec is dimmed, and the manual overlay never covers the warning band.

In this mode the app refuses live performance input and microphone capture so a late Bluetooth hop cannot split a performance hit from its recorded timing. A pad tap that is refused shows a refusal message naming Bluetooth as the reason. Tapping Rec while in this mode is refused with the reason. Arm recordings and arrangement capture are refused too.

## What still works

Transport, playhead, tempo and timing are untouched. Sequenced steps keep playing, audio regions keep streaming, audition previews still sound, and exporting works. You can mix, route, edit patterns, edit programs and change settings. Stop and play work as normal. Disconnect from the Bluetooth device, or switch to a wired or built-in output, and the app leaves playback-only mode by itself; nothing needs restarting.

# 12. Folding, the cover screen and the system bar

## Fold and unfold

On the Fold7, open or close the phone while the app is running. The app notices the display change and re-attaches its window to the new display without restarting, without reloading the project, and without stopping playback. The layout settles once the fold is done. The same project, the same tab and (where they still fit) the same scroll positions are kept.

Windows behaves the same way when its window is resized: the layout reflows and nothing restarts.

## The cover screen

The cover screen is about half the width of the unfolded display, so the app reflows to a compact layout. The seven tabs are always reachable and nothing scrolls sideways. The Mix tab switches to compact rows with a parameter card for editing effects; on the cover, and in any pane narrower than 646 px such as the Perform inspector at typical desktop widths, each Program layer or zone is shown on three lines so that every cell stays at least 44 px wide; the Steps grid still fits its columns; the Arrange timeline still fits all 256 bars. In Arrange, when the lanes scroll, the header shows a short hint, drag names to scroll, in place of the idle capture readout; while capture is armed or capturing the readout stays and the hint is dropped, and a shell hint or refusal takes the hint slot in either case. The full header hint is used only when it fits in the header band. Text in cells shrinks slightly where needed so values stay readable. On the cover the transport strip has no data lines: the status line is the only readout row (position, sample rate, voice count, the output cell and the save state), with the tempo cell and the six transport buttons below it.

## Lock screen, calls and focus loss

Playback continues when the screen locks while the transport is playing; a media notification accompanies it. When another app takes audio focus, such as an incoming call, playback stops and the playhead stays where it was; it does not start again by itself after the interruption. Return to the app and tap Play to resume.

While Grid Controller is open and you are using it, the screen stays on. The app holds the screen on while you are touching it (until the longer of 30 seconds and your screen-timeout setting after the last touch), while the transport is playing, and while a microphone take is being captured. When none of those applies the window flag is dropped and the device sleeps by its normal screen-timeout setting. The app never changes the device's screen-timeout setting, so when the app is closed your normal screen timeout applies again.

The Android system navigation bar or taskbar is never covered: the tab bar and transport strip sit above it, so every control stays reachable on both displays.

# 13. Files, backup and export

## The project file and autosave

The project is saved as a single versioned project file plus an autosave alongside it. The app writes the autosave about every 30 seconds while idle, and it never writes while a take, a capture, a preset or an export is mid-flight. On launch the most recent state is restored, preferring the autosave.

Projects live in a projects folder inside the app's own storage, one file each, each with its autosave beside it. The app opens the project you used last.

Older project files load and are migrated to the current version on save. You do not need to manage the files to use the app.

## Several projects: PROJECTS

Tap **PROJECTS** in the Library top band to open the project screen. The list shows every project with the open one highlighted. Tap a project to select it.

- **OPEN** switches to the selected project. The project you leave is autosaved first.
- **NEW** creates a project named Project-1, Project-2 and so on and opens it.
- **RENAME** shows a name field in place of the button row; type a new name and tap **DONE** to apply it, or **CANCEL** to leave it. A name is 1 to 32 letters, digits, - or _; no two projects may share a name.
- **DUPLICATE** saves a copy of the open project named with -2, -3 and so on.
- **DEL** asks first in a confirmation that names the file and what it holds; **DELETE** removes the project file and its autosave, **CANCEL** leaves it. The sample library is kept. DEL is dimmed for the open project; select another project to delete it.
- **RESET** is chapter 14: select the open project and tap RESET.
- **CLOSE** leaves the screen.

None of these is an undo step.

The result of an operation shows in a card in the Library pane: PROJECTS: with the one-line result (Opened, Created, Renamed to, Copied to, Deleted), or PROJECT REFUSED: with the reason.

The first time the app runs after this change it moves the existing project into the folder as Project-1.

## The sample library on disk

The sample library stores each audio file once, addressed by its content hash, so the same file is never duplicated. Recorded takes, trims and normalises create new entries. Removing a library entry from the tag editor removes it from the library and from every pad, program and region that used it, after naming them in a confirmation; undo restores the references.

## Export: mix and stems

Open the export card with **EXPORT** in the Arrange header. Choose mix or stems, 16-bit or 24-bit, and 44.1 kHz or 48 kHz, then **EXPORT**. The result uses the live render path, so a mix matches what you hear; the standard is sample-identical to the live engine. Stems are one file per track named Stem N - with the track's name. A mix includes send returns and master inserts; stems are each track's own post-fader, post-insert output without the send returns or master inserts, and Master-routed pads appear in the mix only.

## Backing up and moving a project

The projects folder and the sample library directory together are the full backup: copy both, and they restore on either the Fold7 or Windows. The project refers to samples by content hash, and the app relinks them on load. Exported WAV files are ordinary WAV files and can be copied anywhere. Saved pattern files live in a patterns folder inside the app's storage; copy it with the rest.

# 14. Reset project

## Starting over

To start over without losing your samples, open the Library tab, tap **PROJECTS**, select the open project and tap **RESET**. The confirmation titled RESET PROJECT? explains what is cleared and what is kept. Confirm with **RESET** or back out with **CANCEL**.

Confirming clears the whole project: pad assignments and programs, patterns and presets applied, tracks, mixer settings, clips, arrangement and regions, and the undo history. It stops playback at bar 0 and cuts any sounding voices. It writes a fresh, empty project at once and removes the superseded autosave, so the next launch opens empty too.

It keeps the sample library untouched: every sample, its name and its tags. Pad mutes, held pads, record arming and note repeat are all cleared. Export and import in progress are stopped, and an open microphone take is committed to the library first. The microphone permission state and the playback-only mode setting are kept as they are.

# 15. Controls glossary

## Transport strip

- **Play**, **Stop**, **Rec**, **Q**, **Undo**, **Click**: the six transport buttons.
- **Undo** also redoes: press and hold it for one redo. Its label reads **Redo** while the hold fires; the label is dimmed with nothing to undo and the **hold: Redo** hint under it is dimmed with nothing to redo.
- **TEMPO**: the caption of the tempo cell on wide screens; the drawer holds -10, -1, +1 and +10.
- Status line: position (mm:ss.t), sample rate, voice count (active/64), the output cell (BT route or buf followed by one device buffer in ms), and the save state (SAVED, AUTOSAVED, UNSAVED, READ ONLY).
- Readouts on the wide strip: position, rate, output device name (or BT: name, or output unknown), touch latency (or BT route), record phase (REC --, REC armed, REC count-in, REC capture), and the refusal or notice line.

## Perform

- Modes: **Play**, **Assign**, **Mute**, **Note**.
- Banks: **Bank 0** to **Bank 7**, or a kit name. (The Steps pane's bank row labels them **B0** to **B7**.)
- Tiers: **Soft 50**, **Medium 90**, **Hard 120**.
- Pad faces: unassigned, MUTED, **MEL** with a zone count.

## Steps

- Banks, settings **LEN** and **SWING**, and the length steppers **-** and **+**.
- Record row: **IN**, **Q**, **REPEAT**, **Q>NOW**, **PRESET**.
- Editor: **VEL**, **PROB**, **RATCH**, **LEN**, **STEP**, **DEL**; values ON and OFF; **LEN FULL** for a natural length.
- Preset chooser: **PRESETS**, **BACK**, **OVERWRITE**, **CANCEL**, **CLOSE**.
- Pattern files: **SAVE FILE**, **LOAD FILE**, **DONE**, **CANCEL**, **EXPORT**, **IMPORT**.
- Lane caption: **NOTE** and **VEL**.
- Cell marks: badges with values such as P50, R3 and L200 at 26 px and wider, or three top-edge marks from 6 px to 25 px; a bottom bar for notes on a melodic row, with N and the count inside the cell above the bar at 26 px and wider.

## Program

- Kind: **DRUM** or **MELODIC**.
- Drum layers: L1 to L4; fields **LVL**, **PAN**, **TUNE**, **FLT**, **CUT**, **RES**, **ATK**, **DEC**, **SUS**, **REL**; **CHOKE**, **MUTE**, groups shown as **G1** and so on; **+ Add layer**.
- Melodic zones: Z1 to Z8; fields **KEY LO**, **KEY HI**, **BAND LO**, **BAND HI**, **TUNE**, **LOOP IN**, **LOOP OUT**; **+ Add zone (up to 8)**.
- Output: **Out: Master** or **Out:** a track name.
- Scroll bar when the card is taller than the pane.

## Mix

- **+ Track** (or **Add (8)** when full), remove x, **M**, **S**.
- Sends A, B, C, D; insert types **FILT**, **EQ**, **CMP**, **DLY**, **REV**, **SAT** and a dash for empty.
- Insert card: **< TRK**, **TRK >**, **< SLOT**, **SLOT >**, and the type header with tap = next type; parameter labels CUT, RES, LO, MID, HI, F, THR, RAT, ATK, REL, MS, FB, MIX, SIZ, DMP, DRV.
- MASTER strip: level and two insert slots.

## Session

- **CAPTURE** chip; readout idle, armed or capturing.
- Clip editor: **CLIP EDIT**, **LEN** in bars, **FOLLOW ->NEXT** or **FOLLOW none**, **LOAD->LIVE**, **REMOVE**, close **X**.

## Arrange

- Lane scroll bar on the track-name column; the selected region's amber resize bar.
- **PLAY-ON** / **PLAY-OFF**; capture readout **CAP idle**, **ARMED**, **CAPTURING**; **EXPORT**.
- Stream chips: **RDY**, **PRE**, **MISS**, **IDLE**; drops shown as a count followed by **DROP**.
- Region card: **REGION**, **START (BAR)**, **LENGTH (BARS)**, **TRIM IN/OUT**, **FADE IN/OUT**, **LOOP ON** / **LOOP OFF**, **REMOVE**, **CLOSE**.
- Span card: **SPAN** with the clip name, **START (BAR)**, **LENGTH (BARS)**, **REMOVE**, **CLOSE**.
- Export card: **FORMAT**, **MIX**, **STEMS**, **BIT DEPTH**, **16-BIT**, **24-BIT**, **SAMPLE RATE**, **44.1 kHz**, **48 kHz**, **CANCEL**, **EXPORT**, **CLOSE**.

## Library

- Top band: search field, **?**, **PROJECTS**, **IMPORT**.
- Capture card: **REC** / **STOP** / **MIC X**, the elapsed and dropped readouts.
- Rows: **TRIG** / **STOP**, the tags cell (TAG or T with a count), the **MIC** chip.
- Tag editor: **TAGS:**, **ADD**, **REMOVE ENTRY**, **DONE**, **CANCEL**.
- Sample editor: **IN -**, **IN +**, **OUT -**, **OUT +**, **TRIM**, **NORMALISE**, **BACK**, **TRIG** / **STOP**, **ASSIGN**.
- Confirmations: **PROCEED**, **REMOVE**, **RESET**, **CANCEL**.
- Import and reset cards: **IMPORT SUMMARY:**, **IMPORT REFUSED:**, **CLOSE**.

## Projects

- Header: **PROJECTS**, **NEW**, **CLOSE**.
- Action row: **OPEN**, **RENAME**, **DUPLICATE**, **DEL**, **RESET**.
- Rename row: name field, **DONE**, **CANCEL**.
- Delete confirmation: **DELETE PROJECT?**, **DELETE**, **CANCEL**.
- Result cards: **PROJECTS:**, **PROJECT REFUSED:**.

## Manual

- **?** opens it from the Library top band; **CONTENTS** returns to the chapter list; **CLOSE** closes it.
