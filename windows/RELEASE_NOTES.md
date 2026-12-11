# Windows release notes

## VidDeck 1.39.5 (2026-12-11)

- One place for every message: the messages that showed under the
  playlist (SUCCESS, warnings, Yes/No questions), the redundancy banner
  (with Return to primary) and the redundancy messages (SEEK, async,
  waiting, transfer, Takeover NG) now all show in the message area of the
  status bar, between PRI/SEC and the load figures. The status bar keeps
  its height; the message bar under the playlist is gone, so the playlist
  shows more clips.
- The status bar figures have fixed widths (room for a sign and four
  digits), so a changing number no longer moves the icons and figures
  beside it. IO Δ keeps its place when hidden.
- PRI/SEC sit right of WC. Once the word clock is synced, WC shrinks to
  its lamp and PRI/SEC move up beside it; while syncing, the bar keeps its
  width.
- Every status bar item has the same pop-up (name in bold, values, a grey
  description), shown at once on hover.
- Manual (English / Japanese): the status bar figure and its description
  made again, the message bar removed from the playlist figure, and the
  PDF made again.

## VidDeck 1.39.4 (2026-12-11)

- Settings > NDI: "Enable NDI output" is back at the top (it was missing
  from 1.39.0). It switches all NDI output, whatever the other NDI
  settings are: when off, ON AIR, Preview Output, OUT 2 and OUT 3 send
  nothing over NDI and prepare nothing for it (no GPU read-back, NDI
  keystone, NDI branch of OUT 2 / OUT 3, or audio copy). The audio routed
  to NDI in Audio Channels is left out of the programme pipeline from the
  next start. Every NDI setting is kept: on again, all is as it was. On by
  default (as in 1.39.0 to 1.39.3).
- While it is off, the NDI settings cannot be changed: the destination
  list and buttons, the destination of each output (Settings > NDI,
  Multi-Output, Preview Output), the preview NDI guides, the ON AIR output
  kinds and the NDI device in Audio Channels. The NDI keystones are not
  listed.
- A destination an output uses can no longer be removed (Remove is greyed
  and the output using it is named); set that output to None first.
- ON AIR's output kinds follow its destination: with None, no kind is
  ticked and none can be changed (before, "Composite" showed ticked and
  could not be cleared); choosing a destination again ticks Composite.
  While ON AIR sends, the last ticked kind cannot be cleared.

## VidDeck 1.39.3 (2026-12-11)

- The manual PDF (Help > User Manual) is made again from the current
  manual. It had not been made since 1.36.5, so the changes of 1.36.7 to
  1.39.2 were only in the HTML source. No change to VidDeck itself.

## VidDeck 1.39.2 (2026-12-11)

- Manual (English / Japanese): Keystone and NDI sections for 1.39 (NDI
  destination of OUT 2 / OUT 3 with its own keystone, crosshatch only on
  the picture being adjusted, destination combos and the mouse wheel), the
  Multi-Output picture taken again (Display and NDI destination), and the
  version on the title.

## VidDeck 1.39.1 (2026-12-11)

- VU meter colours: green up to 0 VU (the reference level, -20 / -18
  dBFS), yellow up to the permitted maximum (-10 dBFS SMPTE / -9 dBFS EBU),
  red above, as for the dB units (before: green, then red above 0 VU).
- Settings: every list and table (NDI destinations, Test patterns,
  Shortcuts, MIDI, add-on documents) always shows its frame on a darker
  background, and the selected row stays marked without clicking (before,
  the frame showed only after clicking).
- The NDI destination combos (Settings > NDI, Multi-Output, Preview Output)
  no longer change when the page is scrolled with the mouse wheel over
  them; the wheel works only after clicking the combo.

## VidDeck 1.39.0 (2026-12-11)

- Settings > NDI manages all NDI destinations in one list (add, rename,
  remove; each is one NDI source name) and shows which output sends to
  which: ON AIR (OUT 1), Preview Output, OUT 2 and OUT 3 each choose one
  destination or None. A destination serves one output; choosing it for
  another output takes it from the first. The same choice is in Settings >
  Multi-Output and Settings > Preview Output. The names and switches of
  1.38 are moved into the list on the first start.
- OUT 2 / OUT 3 send NDI together with their display (before: one or the
  other). The display and the NDI picture each keep their own keystone. An
  output that sent only NDI keeps doing so, with display "None".

- Preview counters (Controller ON AIR preview and Preview Output): two
  columns and up to two rows at the bottom centre (Timecode | Remaining
  Time over Total Remaining | Same as REMAIN TIMER), all boxes the same
  width, caption on the left and value on the right; a row with one box
  is centred. Before, they were in one row.
- The guides and counters on the Controller's ON AIR preview no longer
  spill out of the window when it is resized in the 4-split view: they are
  cut to the part of each monitor that shows, and follow at once when the
  quadrants move.
- The preview output's NDI source writes its start, name and errors to the
  log (PREVIEW_NDI). New test network-video-preview (GPU frame -> preview
  NDI source -> found and received on the same PC; skipped without the
  add-on).

## VidDeck 1.38.0 (2026-12-11)

- New Settings > Preview Output: the ON AIR (OUT 1) picture with the
  preview counters (View > Preview Guides) goes full screen to the PC
  screens you tick, and/or to its own NDI source (default name
  VidDeck-NDI-PREVIEW), at OUT 1's frame rate and resolution. "Show
  guides" is set per screen and for NDI. The overlay is drawn into OUT 1's
  frames on the GPU after OUT 1 has been handed over, so OUT 1 is not
  changed. Screens used by the Controller or OUT 1 cannot be chosen.
  Video only (no audio on the preview NDI source). Off in Audio Only
  projects. (1.37 is skipped: that number was used by withdrawn test
  builds.)

## VidDeck 1.36.12 (2026-12-11)

- View > Preview Guides adds counters for the ON AIR preview: Timecode,
  Remaining Time, Total Remaining and Same as REMAIN TIMER. Each ticked
  counter is a small 30 % black box with white text, in one row at the
  bottom centre (no overlap, the picture stays visible). The values come
  from the same code as REMAIN TIMER (ShowTime, speed, infinity, red when
  ending soon); the total is worked out while it is shown even with the
  Total switch off.

## VidDeck 1.36.11 (2026-12-11)

- Settings > Audio OUTPUT > Level Meters: the unit list adds **VU**. The meters
  then move like a VU meter on the average (RMS) level (IEC 60268-17:
  about 300 ms to 99 %, about 1 % overshoot), with 0 VU at the reference
  level (-20 dBFS SMPTE / -18 dBFS EBU) and red above 0 VU. Because the
  needle is slow, the lamp at the top lights when a peak goes above the
  permitted maximum (-10 / -9 dBFS).

## VidDeck 1.36.10 (2026-12-11)

- While ON AIR, the playlist keeps the ON AIR clip at the top: each time
  the next clip goes ON AIR the list scrolls with it.
- While a clip is in EDIT the list stays where it was. After Apply (when
  EDIT is empty again) it moves to the ON AIR clip at once.
- While Filler Content is ON AIR the list stays at the clip it left;
  following starts again when a playlist clip is back ON AIR.

## VidDeck 1.36.9 (2026-12-11)

- Quitting VidDeck no longer risks a crash report from the graphics
  driver. After VidDeck has stopped every output and written its log, it
  now ends at once instead of letting Windows unload each DLL; the AMD
  OpenGL driver used by outputs 2 and 3 could crash during that unload
  (seen in about one exit out of ten in a test on an AMD Radeon 740M).

## VidDeck 1.36.8 (2026-12-11)

- The "press again to go OFF AIR" message after the first Esc is now a
  large message with a red frame in the middle of the Controller (the
  tooltip it replaces was hard to see against the dark background).
- Larger text and buttons in the dialogs that ask before quitting while
  ON AIR, before discarding or overwriting a project, and in the
  Projects, New Project and Save As dialogs.

## VidDeck 1.36.7 (2026-12-11)

- Esc (OFF AIR) works again when the menu bar has the keyboard focus.
  The menu item ON AIR > OFF AIR held the same key as the keyboard
  shortcut, and with the menu bar focused the two cancelled each other
  out, so Esc did nothing. Menu items now only show their keys; the same
  applies to every other shortcut shown in a menu.

## VidDeck 1.36.6 (2026-12-10)

- Updating VidDeck no longer removes an installed NDI add-on. Installers
  from 1.22.0 to 1.36.5 deleted its file on every update but kept the
  record, so Settings > Add-ons showed it as installed while NDI was
  gone, and neither Install nor Uninstall worked.
- Settings > Add-ons now says when an installed add-on's files are
  missing and lets you install it again (or uninstall it).

## VidDeck 1.36.5 (2026-12-10)

- F11 switches the Controller fullscreen on and off. Settings >
  Appearance > "Show the Controller fullscreen" starts it fullscreen
  every time.
- The redundancy footer shows a pilot lamp per PC like WC: "PRI ● SEC ●
  +3ms". Green blinking slowly = in step; yellow blinking = catching up
  (not in step, just after SEEK, takeover not ready, or more than 2
  frames (33 ms) apart); red steady = the other PC is not connected or
  the ON AIR state differs. Messages appear only while something needs
  attention. The WC and redundancy lamps blink together.

## VidDeck 1.36.4 (2026-12-10)

- The left end of the status bar now shows whether the ON AIR audio
  output is in step with the word clock of the audio device: a red band
  "WC Syncing 40%" or "WC ✖" (not synced), or a pilot lamp "WC ●" once
  synced: green blinking slowly (in step), yellow blinking (the error is
  growing), steady red (close to the 25 ms limit where it pulls in again
  and the red band is back).
  While syncing the band fills as a bar; 100% is the 3 minute limit and
  it turns green as soon as it is in step, often well before. Point at
  it for the applied rate change and the remaining error. Right after
  VidDeck starts or the audio device changes, following the device
  settles over a few minutes (it always turns green within 3 minutes),
  and a clip played in that time may have noise in its sound. Wait until
  the status turns green before the show. Once synced it stays green
  unless the device restarts.
- Shorter status bar: the load is one value pair per metric (whole PC / VidDeck, for example
  "CPU 12/3%"), and the fullscreen and preview rates are "OUT" and "PV".
  The VidDeck version, the output resolution and VidDeck's disk rate are
  in the tooltips.
- Fixed: about a minute after VidDeck started, clips decoded without the
  GPU (interlaced H.264, ProRes and other software-decoded media) could
  play in slow motion with dropped frames, or (on Intel graphics) with
  crackling sound that came closer and closer, and stayed that way until
  VidDeck restarted, also for the clips played after them. The fullscreen
  output no longer holds back the GPU work that uploads their frames.
- Fixed: the ON AIR sound could crackle for a minute or longer at a time,
  on any clip and at any place in it, while the word clock status was
  green. When the audio device ran at almost exactly the speed of the PC
  (a word clock rate change near 0 ppm), the rate change kept switching
  between exactly 0 and one small step, and every switch made a click.
  It no longer reaches exactly 0. The log also records sound that reaches
  the output late (PROGRAM_AUDIO_DELIVERY).
- Interlaced media is marked in the playlist (RES "60i ⚠"), and the
  first time such a file is loaded the message bar says that it is
  decoded without the GPU and loads the CPU more; for a show, use a
  progressive copy if you can.
- The VRAM load is right on integrated graphics (Intel Iris Xe, AMD
  Radeon 700M): the shared memory they use as video memory is counted,
  so VidDeck's own VRAM no longer reads 100%.
- Manual: notes on the firewall of security software for NDI, the 60 Hz
  output display, graphics driver features (frame generation, Anti-Lag),
  4K output on integrated graphics, and waiting for the word clock
  status after starting VidDeck.

1.36.0 to 1.36.3 were not distributed; their changes are included in 1.36.4.

## VidDeck 1.36.0 (2026-12-09)

- Audio devices are now kept in step with the PC smoothly, without the
  short clicks or crackle that could be heard about every 8 minutes during
  playback. The word clock of an audio device differs very slightly from
  the PC (about 40 parts per million on a USB interface: 20 ms in about
  8 minutes). Until now the audio output made up the difference by
  dropping or repeating 20 ms of sound at once. VidDeck now follows the
  device's word clock continuously instead: it changes the playback rate
  by a tiny, inaudible amount (on a USB interface within about 0.01 %) with
  high-quality resampling, so the sound is never cut, and every sample
  still leaves the device at its PC time (the picture stays in sync).
  Only a large offset, such as after the device restarts, is set in one
  step. This applies to the main audio output, the extra multichannel
  outputs and the audio of outputs 2/3 (onboard, USB interface, HDMI
  audio). NDI audio is timed by the PC and was not affected. The
  measured rate change is written to the log every 10 minutes.
- Starting playback after a long idle no longer makes the audio output
  resynchronise at the start of the clip. When a source starts, the audio
  mixer sends one block of silence that lies almost entirely in the past;
  it is now ignored instead of being taken as a step back in time.

Known issues of earlier versions, fixed in this version (recorded for
reference; versions 1.35.10 and earlier are no longer distributed):

- 1.35.11 and earlier: during long playback on an audio device whose word
  clock differs from the PC (typically a USB interface), a short click
  could be heard about every 8 minutes, because 20 ms of sound was dropped
  or repeated at once to stay in step. Fixed by the smooth rate change
  above.
- 1.35.10 and earlier: after VidDeck sat idle for 20 minutes or more, the
  first seconds of the next clip could crackle (the adjustment stopped
  during silence). Fixed in 1.35.11; in this version the device's word
  clock is also followed smoothly during silence.

## VidDeck 1.35.11 (2026-12-09)

- Audio crackle after a long idle is fixed. After VidDeck sat without
  playing for 20 minutes or more, the first seconds of the next clip could
  crackle. The word clock of an audio device differs very slightly from the
  PC (about 40 parts per million on a USB interface). VidDeck keeps the two
  in step by small adjustments, but these stopped while nothing played;
  the difference built up and was then made up in several 20 ms steps right
  after the clip started. The adjustment now keeps running during the
  silence while idle, where it cannot be heard. This applies to every audio
  device (onboard, USB interface, HDMI audio), to the extra multichannel
  outputs and to the audio of outputs 2/3, which now also receive silence
  while idle. NDI audio was not affected.

## VidDeck 1.35.10 (2026-12-09)

- The New Project message while ON AIR no longer mentions DSK (DSK is
  retired in VidDeck); the same in the manual.

## VidDeck 1.35.9 (2026-12-09)

- File > New Project… while a project is open: it always asks first whether
  to save the open project (Save / Don't Save / Cancel), also when nothing
  changed. While a clip is ON AIR, a new project cannot replace the
  playlist; this is now said in a message before any dialog (it used to end
  with an unrelated "before importing a playlist" notice).
- End Mode Pause: the counter stays at the end. In files whose audio track
  is a little longer than the video, the counter used to step back to where
  the video stopped (for example 00.02 left).

## VidDeck 1.35.8 (2026-12-07)

- VidDeck is now distributed at https://apps.fhs.co.jp/viddeck/. The manual,
  the installer agreement, INSTALL and the LICENSE documents point there
  instead of the GitHub Releases page; the source is on GitHub under the
  new account name (https://github.com/toshiyaaa/VidDeck).
- Help > About VidDeck has a Website button that opens the download page.

## VidDeck 1.35.7 (2026-12-06)

Fewer ways to disturb the programme by accident:
- Quitting while ON AIR (Ctrl+Q, Alt+F4, the close button, also on the
  fullscreen window) asks first; No is the default.
- The OFF AIR key (Esc) must be pressed twice within one second. The OFF AIR
  button, MIDI and Stream Deck act at once.
- ON AIR frame step (Ctrl+Alt+Left/Right) works only while paused; it no
  longer pauses a playing clip.
- While ON AIR, Shuffle, Play List Once and Repeat All are refused.
- Shift/Ctrl + mouse wheel no longer changes the volume (the keys still do).
- While ON AIR, Alt+W does not move the output to another display.

Redundancy:
- The secondary's drift correction no longer lands behind. A seek takes
  about 130 ms, so the secondary ended behind every time and corrected again
  and again ("did not hold" in the log). The shortfall is now measured and
  added to the next seek target (log: "SYNC seek landed").
## VidDeck 1.35.6 (2026-12-06)

- The arrow of the ON AIR preview background colour button is centred
  on the colour box (it sat lower).

## VidDeck 1.35.5 (2026-12-06)

- Ctrl+Shift+Delete (Delete Playlist) is no longer a shortcut, also in
  settings saved before; the Playlist menu item stays.

## VidDeck 1.35.4 (2026-12-06)

- Redundancy: the sync status in the footer is short. It shows the mode and
  the role (PRI / SEC), then "All OK" when settings, media and standby are
  in step and takeover is ready, or only what is not (for example "Media
  copying 3 (40%)", "Takeover NG"). The long line squeezed the rest of the
  status bar. Point at the footer for the full status; the Redundancy page
  still shows the full line.
- The Delete key no longer removes clips (playlist, MULTI and Filler
  Content). Remove a clip from its right-click menu; a confirmation asks
  first ("Remove" / "Cancel", Enter keeps the clip). Removal assigned to
  MIDI or Stream Deck works as before, without asking.
- While ON AIR (any clip, also paused or stopped ON AIR), clips cannot be
  moved (drag within or between playlists, MULTI rows) or removed (menu,
  MIDI / Stream Deck, Clear / Delete Playlist); a message says to go OFF
  AIR first and the menu items are greyed out. Copying (Duplicate, Add to
  Filler Content) and EDIT of clips that are not ON AIR still work.
- Redundancy footer: the offset of the secondary from the primary while both
  are ON AIR on the same clip ("Δ+35ms" = the secondary is 35 ms ahead), and
  "SEEK" (orange, about 3 seconds) when the secondary has just jumped to the
  primary's position. Both PCs show them (the secondary reports its seeks).
  The position compared is the frame the ON AIR output drew, not the
  15 fps ON AIR monitor.

## VidDeck 1.35.3 (2026-12-06)

- Fixed: on a PC with Windows 11 Smart App Control on, VidDeck did not
  start ("viddeck.exe - Bad Image ... z-1.dll ... 0xc0e90002"). Only the
  VidDeck EXEs were signed; Smart App Control refuses unsigned DLLs. Every
  unsigned binary of the package (the bundled GStreamer runtime, zlib and
  the NDI add-on DLL) is now signed with the VidDeck certificate. Files
  that already carry a signature (Qt, Microsoft) keep their own.
- Packaging: a signed package is rejected if any binary, also inside the
  bundled add-on package, is unsigned (verify-windows-package.py).

## VidDeck 1.35.2 (2026-12-06)

- Third-party source offer (LICENSE/THIRD-PARTY-SOURCES): the distributor
  is Fukuoka Shimin Hall Service, Inc. (株式会社福岡市民ホールサービス).
  The contact address and the copyright notices are unchanged.

## VidDeck 1.35.1 (2026-12-06)

- Publisher: the installer (AppPublisher, shown in Installed apps) and the
  EXE version information (CompanyName) name Fukuoka Shimin Hall Service,
  Inc., the holder of the code-signing certificate.

## VidDeck 1.35.0 (2026-12-06)

- Playlist: right after start-up (or opening a project) each clip shows
  LOADING with a moving bar until its file has been read (thumbnail and
  file details), in the list, tile and multi-row views. MEDIA OFFLINE is
  unchanged.
- Release: the installer, the uninstaller and VidDeck's own EXEs can be
  signed (Authenticode, Certum cloud certificate) with --sign-thumbprint /
  VIDDECK_SIGN_THUMBPRINT while SimplySign Desktop is logged in.

## VidDeck 1.34.3 (2026-12-06)

- AUDIO CH (EDIT): an unchecked channel is not taken in from the media at
  all, on every output. OUT 2 / OUT 3 in MULTI ignored the selection (and
  the channel trims) and played every channel; they now use the same
  input stage as OUT 1 (selection and trims right after decoding, then the
  main stereo mix), also when it is changed while the clip plays.
- Channels that are switched off are no longer read by the channel stage,
  and with every channel off the audio is passed on as silence without a
  per-sample pass (lighter audio processing). Decoding itself still reads
  the whole audio stream (the codec stores all channels together).

## VidDeck 1.34.2 (2026-12-06)

- 4-split ON AIR monitor: no gap between the quadrants; the pictures sit
  edge to edge and each is a little larger.

## VidDeck 1.34.1 (2026-12-06)

- 4-split ON AIR monitor: no marks at all on the OUT 1 / 2 / 3 pictures;
  they use their whole quadrants again. The empty fourth quadrant shows a
  small 2x2 map of where OUT 1, OUT 2 and OUT 3 are (replaces the 1.34.0
  tally strips).

## VidDeck 1.34.0 (2026-12-06)

- 4-split ON AIR monitor: the OUT 1 / OUT 2 / OUT 3 marks and the ON AIR
  badges moved from the top corners of the pictures (where the guides are)
  to a tally strip under each picture: the output's colour, red while it
  is on air (no ON AIR badges in the 4-split view). The pictures are slightly smaller (still
  16:9, centred) so the strip never covers them.

## VidDeck 1.33.0 (2026-12-06)

- Preview guides: new View > Preview Guides > Invert Lines Against the
  Picture (on by default). Each guide line takes the inverse of the picture
  under it ("difference" blend: dark on bright pictures, bright on dark
  ones, pure black or white near mid grey), refreshed 15 times a second.
  The guide windows are left out of screen captures for this. Off = the
  previous fixed colours.
- Footer: "Preview N FPS" shows the frames per second the ON AIR preview
  monitor is actually showing (15 single view, 10 in the 4-split view).
- 4-split ON AIR monitor: the file name is no longer drawn over the OUT 2 /
  OUT 3 views (the OUT 2 / OUT 3 counters below show it).

## VidDeck 1.32.1 (2026-12-06)

- Fixed: output 2 or 3 could stay on its first frame (the deck played and
  the 4-split monitor moved, but the output window did not change), a
  regression of 1.31.1. Frames that reached an output while it was still
  starting got timestamps far in the future; frames are now sent only once
  the output is running.

## VidDeck 1.32.0 (2026-12-06)

- MULTI: the OUT 2 / OUT 3 counters under the REMAIN TIMER now work like
  OUT 1's: red in the last 5 seconds, ShowTime (minus before Start, plus in
  red after End), the file's source timecode in the source TC mode, and the
  same white bold digits.
- MULTI: a clip that outputs 2 / 3 cannot play shows "ERROR | clip" (red,
  with the reason as a tooltip) instead of "Black", like OUT 1.
- FTB now fades outputs 2 and 3 (picture and deck audio) together with
  OUT 1, and their views in the 4-split ON AIR monitor darken with it.
  Before, FTB only affected OUT 1.
- The master MUTE also silences the deck audio of outputs 2 and 3.

## VidDeck 1.31.1 (2026-12-06)

- Fixed: the Controller froze (and Windows closed it) when outputs 2 / 3
  were shown on a display, typically right after TAKE with the output
  windows on the Controller's own display. Found with the 1.31.0 freeze
  recorder: the Controller waited for the output's GL video sink (a latency
  query) while that sink's threads were waiting on each other, set off by
  the mouse moving over the output windows. Starting an output, the latency
  update and the picture refresh now run off the Controller's thread, and
  the output windows no longer pass mouse and key events to the video sink.

## VidDeck 1.31.0 (2026-12-06)

- 4-split ON AIR monitor: OUT 1, OUT 2 and OUT 3 now change at the same
  moments and show the same instant. Each view keeps the first frame of the
  same 100 ms slots of the shared clock (10 fps), and OUT 2 / OUT 3 frames
  reach the screen within 20 ms instead of at the next 100 ms tick (before,
  the three views could be up to about 0.2 s apart).
- Display selectors (Settings > Video Output, Multi-Output, Keystone and
  View > Fullscreen) show readable names: number, monitor name or "Built-in
  display", the display's resolution in pixels and [Main] for the main
  display, instead of names such as `\\.\DISPLAY1`.
- Freeze recorder: when the Controller stops responding for 8 seconds, the
  call stacks of all threads are written to the log (GUI_STALL) and a dump
  file is saved in the logs folder (viddeck-stall-*.dmp, newest 5 kept), to
  find the cause of a freeze. Nothing is sent anywhere.

## VidDeck 1.30.1 (2026-12-06)

- Outputs 2 / 3 with display "None (Controller only)" keep playing without
  a window, so OUT 2 / OUT 3 of the 4-split ON AIR monitor show their clips
  (1.30.0 showed only "Output off" there).

## VidDeck 1.30.0 (2026-12-06)

- Output display "None (Controller only)": for a computer without output
  displays (preparing playlists), so the output windows no longer sit
  behind the Controller.
  - Output 1: Settings > Video Output > display, and View > Fullscreen >
    display. The fullscreen ON AIR window is hidden; the ON AIR monitor in
    the Controller works as usual. Kept after restarting (VidDeck then
    starts without showing the window). Choosing a display shows it again.
  - Outputs 2 / 3: Settings > Multi-Output display, and View > Fullscreen >
    Output 2 / 3 > display. The output stays on, so MULTI and its clips can
    be prepared, but no window opens.
  - NDI outputs are not affected.

## VidDeck 1.29.1 (2026-12-06)

- Settings opens large enough for its largest page (Multi-Output, Keystone,
  Audio Channels, Shortcut Keys, MIDI Control, Stream Deck, ...), so no page
  needs a manual resize; on a small screen it stops at the work area and the
  pages scroll. A size made larger by hand is kept until VidDeck exits.
- Multi-Output, Keystone and Audio Channels have a page title like the other
  Settings pages.
- Manual: screenshots retaken for 1.29 (Settings pages, menus, Controller).

## VidDeck 1.29.0 (2026-12-06)

- Removed: Blackmagic ATEM switcher control (the ATEM add-on, its settings
  page and runtime check), DeckLink (output 1's DeckLink output, outputs
  2 / 3 to DeckLink, SDI audio, the DeckLink add-on and settings page) and
  the virtual camera (settings page, Windows registration). Video now goes
  out only to the PC's displays (HDMI etc.) and NDI. Roland switchers are
  unchanged. Settings > Add-ons lists the NDI add-on only, and the installer
  bundles only that package. Saved ATEM / DeckLink / virtual camera settings
  are ignored and cleared; older settings exports with them still import.
  An output 2 / 3 that was set to DeckLink opens as an output that is off.
- Update from 1.28 or older: the installer unregisters the old virtual camera
  once (one UAC prompt) and removes the virtual-camera, ATEM and DeckLink
  add-on folders.
- License documents, the About window, the installer agreement, BUILDING.md,
  INSTALL.ja.md and the manual no longer mention the removed features; the
  gstdecklink and gstinterlace plug-ins are no longer in the package.
- Menus: the Tools menu is gone. Audio Channels, Keystone and Multi-Output
  are Settings pages; the test patterns have their own Test Pattern menu;
  clock sync stays in Settings > Time.
- Multi-output: outputs 2 / 3 on a display can stretch or keep 16:9 (like
  Settings > Video Output for output 1). View > Fullscreen has a submenu per
  output in multi-output mode. The "use multi-output" check box in
  Settings > Multi-Output turns outputs 2 / 3 off even when each is enabled.
  Preview load limits and preview guides apply to OUT 1, 2 and 3. The OUT 1
  quadrant of the 4-split view shows ON AIR.
- MULTI rows with clips of different lengths: per clip, END Pause keeps the
  last frame after the clip ends (END Stop: black), START Pause shows the
  first frame before it starts (START Play: black).
- Simplified (hidden or unused code removed): the hidden debug start
  options, the sync trace log and the stall minidump; the never-used update
  check and usage notice (with their hidden settings page); the upstream
  skins Studio Hardware, Material Dark and Classic and their 3D drawing
  (VidDeck Flat is the only skin; Settings keeps its Classic palette); the
  portable mode and the first-start copy of VTR-PON3 settings (settings are
  always in %APPDATA%\VidDeck\user.ini); the e-mail of the Roland operation
  check report (Save report keeps the JSON file); the upstream public-release
  scripts; code for other operating systems; about 50 unused texts. The
  Roland settings-file override is now available to tests only.
- Tests: updated for the removals (add-on package, switcher control,
  settings and add-on UI tests); the DeckLink, SDI audio, virtual camera,
  update check, report e-mail and release-record tests were removed with
  their code.

## VidDeck 1.28.0 (2026-12-06)

- Removed: the return monitor (its window, NDI / DeckLink / virtual camera
  return outputs and settings page), the return timer, the BGM player,
  the BGM playlist mode and everything tied to it (BGM fader, fades,
  BGM routing rows, shortcuts, MIDI / Stream Deck BGM volume), and
  Tools > Input Control with still capture (and the File Management page,
  which only held the still-capture folder).
- Projects saved with a BGM playlist open it as a normal playlist. Saved
  settings, shortcuts, MIDI bindings and Stream Deck keys of the removed
  features are ignored and cleared; the virtual camera always sends ON AIR.
- ON AIR deck header in MULTI: the title, OUT 1 and the remaining time no
  longer overlap. The MULTI | SINGLE switch is shown only when output 2 or 3
  is enabled in the multi-output settings (or while MULTI is on).
- Load: the ON AIR monitor (and the MULTI 4-split view) draws 15 fps at
  960 x 540 and the 4-split thumbnails 10 fps, leaving the GPU to the
  outputs.
- Tests: updated for the removed features; the compositor isolation test
  replaces the return-monitor isolation test.

## VidDeck 1.27.0 (2026-12-06)

- Redundancy in MULTI: the secondary follows the primary's MULTI / SINGLE
  mode (sent with the project), receives the OUT 2 / OUT 3 clips with the
  other media and plays OUT 2 / OUT 3 itself on the same row clock. In MULTI
  the row time (not the OUT 1 position) is compared and corrected; while the
  two PCs are on different clocks (one not in MULTI yet) nothing is seeked
  and the follower is shown as not in step.
- Redundancy, back to the primary in MULTI: the automatic return stays OFF
  AIR only. "Return to primary" while a MULTI row is ON AIR now waits for
  the next row and hands over at its start (once the primary is in step);
  OFF AIR it hands over at once. Both PCs show that the handover waits.
- Fix: switching to MULTI after starting in SINGLE (program panel button or
  the redundancy follow) did not open OUT 2 / OUT 3.
- Fix (redundancy): a recovering primary could fail to take the leader's
  ON AIR clip, because following the standby clip changed the selection
  before that TAKE had landed.
- OUT 2 / OUT 3 audio: the sound runs in its own pipeline. When the device
  disappears the sound moves to the Windows default device without
  reopening the picture (no blip), and it returns to the chosen device when
  that device is back. The "follow the Windows default device" setting is
  read when it is needed (a change applies without reopening the output);
  with it off, the sound stays silent and the picture runs.
- Output 1 keystone (DeckLink / NDI): applied only to the streams that are
  on (Fill, Key); measured GPU cost about 1.3 - 2.3 ms per frame for Fill +
  Key at 1080p on integrated graphics. The keystone window names the output
  as "Output 1 (DeckLink / NDI)".
- Tests: OUT 2 / OUT 3 prepared TAKE timing tolerates a loaded PC; the
  playlist panel test works with the NDI add-on installed; new redundancy
  tests for MULTI (mode follow, row clock, take back at the next row).
- Checked on this PC: two instances (primary + secondary) in MULTI, failover
  and return to the primary at the next row; NDI Fill / Key keystone.
  Not verified on hardware: DeckLink outputs and Stream Deck devices;
  redundancy between two separate PCs.

## VidDeck 1.26.0 (2026-12-05)

- OUT 2 / OUT 3 outputs stay open while they are enabled: the NDI sender,
  the DeckLink port and the monitor window are no longer reopened on every
  TAKE. Clips are decoded by separate source pipelines on the ON AIR clock.
  The next clip is prepared (decoded and paused) before its TAKE, so a TAKE
  starts OUT 2 / OUT 3 at once with no black, no missing start and no
  stutter. Rapid TAKEs no longer reopen or fail the outputs.
- REPEAT clips on OUT 2 / OUT 3 loop seamlessly (no seek at the wrap).
- Sync: an output that runs ahead now waits (no seek), one that falls
  behind is moved; the MULTI row clock runs continuously. OUT 2 / OUT 3 stay
  within about one frame of ON AIR.
- New (EDIT, MULTI ROW): Row length for the OUT 1 clip. LONGEST (default):
  the row lasts as long as its longest clip. OUT 1: the row ends with OUT 1
  (longer OUT 2 / OUT 3 clips are cut), so the END crossfade and OUT 1's
  Fade Out apply as usual. Saved in the project (rowLength).
- New: keystone for output 1's DeckLink and NDI outputs (Tools > Keystone,
  rows "DeckLink" / "NDI"), separate from the monitor's keystone; with a
  crosshatch while it is adjusted. Outside the picture is black (fill) or
  transparent (key).
- OUT 2 / OUT 3 audio: when the chosen audio device disappears (for example
  an HDMI monitor is unplugged), the picture keeps running and the sound
  moves to the Windows default device (when "Follow the Windows default
  device when it changes" is on in Settings). Previously the whole output stopped with an error.
- Stream Deck: key orientation, the Neo info screen and the Stream Deck +
  dials and touch strip were checked against the reference protocol; no
  change was needed.
- Licence documents: basis of the Visual C++ runtime redistribution.
- Not verified on hardware: DeckLink outputs (OUT 1 keystone, OUT 2 / 3) and
  Stream Deck devices.

## VidDeck 1.25.0 (2026-12-05)

- New (MULTI row timeline): a row lasts as long as its longest clip
  (OUT 1, OUT 2 or OUT 3). The longest clip plays from its IN; each shorter
  clip has a row timing in EDIT (MULTI ROW section, shown in MULTI only):
  ONCE plays one time from Start (time from the start of the row; black
  before and after) and REPEAT loops until the row ends. EDIT shows the row
  length, the clip length and when the clip plays. Saved in the project
  (rowTiming / rowStartMs).
- When an OUT 2 / OUT 3 clip is longer than OUT 1, OUT 1 follows its row
  timing (waits in black, loops or ends in black) and END MODE, the TOTAL
  time and the redundancy health check go by the longest clip. PLAY / PAUSE
  also work while OUT 1 waits in black. An END crossfade is not made from
  such a row (it cuts).
- OUT 2 / OUT 3 counters show the clip's own span in the row (negative
  before it starts, like ShowTime; REPEAT counts to the end of the row).
- Fixed: OUT 2 / OUT 3 to NDI or DeckLink fell behind ON AIR by up to about
  0.7 s (the 1080 colour conversion ran on the CPU, about 15 ms a frame). It
  now runs on the GPU. The decks also learn how late a TAKE and a seek land
  and aim that much ahead, so they keep within about 1-2 frames of ON AIR;
  a drift over about 2 frames is corrected. VIDDECK_SYNC_TRACE=1 writes the
  positions once a second to the log (MULTI SYNC).
- Fixed (1.24.0): an OUT 2 / OUT 3 clip never reported its end while the
  quad monitor was not reading frames; the ON AIR quad monitor now shows the
  frame actually on the output, also when paused.
- A clip that ends exactly with its row holds its last frame (END MODE).

## VidDeck 1.24.0 (2026-12-05)

- New (multi-output view): MULTI / SINGLE buttons at the top of ON AIR. In
  MULTI the playlist shows one row per clip with three cells (OUT 1, OUT 2,
  OUT 3, thumbnails only) and the row's START / END mode as two small icons
  on the right (click to change; hover for a description). ON AIR plays the
  three clips of the row together.
- The ON AIR monitor shows the three outputs (OUT 1 top left, OUT 2 top
  right, OUT 3 bottom left); OUT 2 / OUT 3 get their own time counter under
  the REMAIN TIMER. Playback speed, Filler Content (with TAKE) and the CLIP
  fader are hidden in MULTI.
- OUT 2 / OUT 3 cells are now clips of the project: double-click opens them
  in EDIT, right-click shows their details (IN / OUT / DUR / VOL / RES /
  TYPE / AUDIO / FILE), SOLO (play only this clip on its output), replace,
  "Same File as OUT 1" and "Make Empty". They are saved in the project file
  and follow undo, duplicate and remove of the row. Projects of 1.23 and
  earlier (<project>.multiout.json) are converted when opened; the old file
  is renamed to .bak at the next save.
- The output of each column (monitor, DeckLink or NDI) is set in Tools >
  Multi-Output (right-click MULTI / SINGLE).
- Playlist thumbnails are made at twice the former size.

## VidDeck 1.23.2 (2026-12-05)

- Fixed (ON AIR freeze): after a few hours of automatic playlist playback,
  the ON AIR picture could stop at the cut to the next clip (only the first
  frames of the new clip were shown). The app stayed usable, but OFF AIR and
  TAKE did not bring the picture back and the next clip failed with "Media
  offline" until VidDeck was restarted. The Program compositor no longer
  frees video frames while it holds the GPU lock, and frames are no longer
  freed while another lock is held, which removes the suspected deadlock
  between drawing the ON AIR picture and the decoders.
- New: ON AIR output watchdog. When the ON AIR clip should be playing but no
  new picture arrives for about one second, or the Program output stops
  rendering, VidDeck shows "ON AIR output stopped. Take the next clip; if it
  does not recover, restart VidDeck." and writes one PROGRAM_STALL line
  with diagnostics to the log. Pause, FTB, still images, audio-only clips,
  the end of a clip, a video track that ends before the audio and a slow
  first frame after TAKE or seek (up to 5 s) do not count. For
  troubleshooting, VIDDECK_STALL_DUMP=1 (optionally VIDDECK_STALL_DUMP_DIR)
  also saves a small diagnostic dump (viddeck-stall-*.dmp, thread
  information only); it is off by default.
- Video frames are no longer released on the Controller thread either; they
  are released on a separate worker.
- When a clip cannot be prepared in time, the message is now "The player did
  not respond in time (the file itself may be fine)." and the clip is no
  longer marked MEDIA OFFLINE. "Media offline" is shown only when the file is
  really missing.
- Redundancy: the backup PC now also takes over when the leading PC is still
  connected but its ON AIR output fails: the picture stops, does not advance
  for about a second while playing, or keeps jumping back (a repeating
  section) without an operator action. It takes over as after a lost
  connection (continues ON AIR, switches the switcher input) and both PCs
  show a notice. Before, the backup kept following the frozen position.
  The backup takes over only when it is ON AIR with the same clip and has
  the project and media; the end of a clip, a clip being prepared and a
  software-decoder restart are not judged.
- Redundancy: the PC whose output failed is demoted. It shows a red bar,
  follows the other PC, refuses project and playout operations, and no
  longer hands back automatically at OFF AIR. Restart VidDeck on it, then
  return to the primary with the usual confirmation. Until it is
  restarted, takeover readiness shows NOT READY on both PCs; if the backup
  PC restarts meanwhile, the backup leads, not the PC whose output failed.
- Redundancy: takeover readiness is shown in the footer and in Settings >
  Redundancy, also while OFF AIR: "Takeover: OK" or "Takeover: NOT READY"
  with the reasons (other PC not connected, project not applied, media still
  copying, standby clip not ready, different clip or position, switcher not
  connected, backup video output not running, backup audio output
  unavailable). The footer turns orange when it is not ready.
- Redundancy: the backup PC corrects small position differences less often
  (tolerance about 3 frames instead of 2, and repeated corrections are
  spaced further apart), so its picture jumps less. It never follows a
  leader whose output has failed.
- Redundancy: with redundancy enabled VidDeck no longer shows the project
  list at start. If the other PC is ON AIR as leader (after a failover), its
  project and ON AIR state are taken over; otherwise the last project opens.
  The list appears only when there is no last project. The leading PC
  sends its project to the other PC only after it has finished loading.
- The sync messages carry the position of the frame actually shown and a
  timeline counter for intentional jumps; older versions ignore the new
  fields and are never judged as failed.

## VidDeck 1.23.1 (2026-12-04)

- Wide monitors: the PLAYLIST panel now uses the free width of the
  Controller. EDIT and ON AIR keep their size, the playlist grows between
  them, so a maximized Controller on an ultrawide monitor (for example
  3440 x 1440) has no empty margins left and right. In a narrower window the
  playlist goes back to its former width (it never gets narrower), and the
  Controller shrinks as before when the window is too small.
- Inside the wider playlist the current-time bar, the ON AIR button, the
  playlist name, the rows (file name, IN / OUT / DUR and RES / TYPE / VOL,
  with a little more space between the columns) and the outputs 2/3
  assignment bar use the width; START / END and the other buttons keep their
  size. The tile view shows more tiles per row.
- Fixed: on a large monitor the maximized Controller could be shrunk to
  75 % of the screen (2580 px of 3440) right after start, with the whole
  window drawn smaller. It now fills the screen at its normal size.
- A restored (not maximized) Controller can now be made much smaller on a
  large monitor (it used to stop at 75 % of the maximized size); the
  Controller scales with the window height and shrinks to fit a narrow
  window.
- CURRENT TIME is no longer cut off with the large UI text size.
- Wording: playlist entries are called clips (Japanese: クリップ) instead of
  rows or items, in the app and the manual: for example Duplicate Clip,
  Rename Clip, Clip Color, "8 CLIPS", the shortcut, MIDI and settings
  names, tooltips, messages and the macro editor.
- Display changes: when a display is connected or disconnected (for example
  an HDMI cable is unplugged) or a resolution, scale or refresh rate changes,
  the Controller shows the same orange bar as after sleep or hibernation,
  recommending a restart (Restart / Later), because video outputs and
  decoders do not recover reliably. A change that belongs to a resume keeps
  the resume message. The log records the display layout before and after.
- ON AIR audio on the Windows default device (System Default) now follows a
  new default device: when the default device is unplugged (for example the
  speakers of an HDMI monitor) or Windows changes the default device, only
  the ON AIR audio output is reopened on the new default device and audio
  continues in sync with the video, which keeps playing (a short gap in the
  sound is possible). Before, ON AIR audio stayed silent after "ON AIR audio
  output is unavailable" until a restart. BGM follows too (it is mixed into
  ON AIR audio); EDIT PFL does not.
- New setting Settings > Audio OUTPUT > "Follow the Windows default device
  when it changes" (on by default). It applies only to System Default; a
  selected device is never switched to another device. With it off, or when
  no device is left, the "unavailable" message is shown as before.
- When ON AIR audio moved to another device, a message names the new
  device, and the orange restart bar recommends a restart ("The audio output
  device changed..."; "...was disconnected..." when audio could not
  continue). A deliberate change of the Windows default device while the old
  device is still connected only shows the message. The log records the old
  and new device and the reason (AUDIO_DEVICE).
- Only x64 (Intel / AMD) PCs are supported; PCs with ARM CPUs are not (the
  installer does not install there). The README, INSTALL.ja.md and the
  manual say so.
- Manual: DSK is described only as disabled (it cannot be used in VidDeck);
  the note about the leftover Toggle DSK menu item is removed.
- Licenses: English translations of the license guide and notices
  (LICENSE/README.en.html, README.en.md, THIRD-PARTY-NOTICES.en.md,
  THIRD-PARTY-SOURCES.en.md) are included; the Japanese files remain the
  originals. With the English UI, License and Notices in Help > About VidDeck
  open the English files (the Japanese ones if missing), and an English setup
  links the Start menu "Licenses and source code" to README.en.html.
- PCs with two GPUs (integrated + discrete, MUX switch, external GPU): when
  a GPU or GPU driver is added, removed or updated, VidDeck rebuilds its
  GStreamer plugin cache once at the next start. Before, the cached list of
  hardware decoders could still describe the old GPUs.
- Hardware decoders of a GPU that was not in that cache no longer keep their
  default priority; decoding stays on the GPU of the Program output (or the
  GPU chosen in Settings), as for the other decoders.
- If the GPU used for the ON AIR output is reset or removed (driver update
  or crash, external GPU unplugged), the error message now says so and asks
  for a restart, instead of a generic GPU output error. The Controller also
  checks for this every 10 seconds and after a display change or resume, and
  then shows the orange restart bar with the same explanation.
- The log lists every GPU at start (LUID, video memory, driver version,
  connected monitors), which GPU Windows treats as high performance and power
  saving, the per-app graphics preference set in Windows, and whether the
  Program output is rendered on a GPU other than its display's.
- Fixed: ProRes 4444 and other software-decoded 10/12/16-bit sources with
  alpha (for example 16-bit RGBA PNG) failed ON AIR and in EDIT with
  "Internal data stream error" (the video converter picked a format the
  crop step cannot handle). The automatic NEXT then stopped at such a clip.
- Fixed: after many quick CUE changes (scrolling through many clips, quick
  TAKEs), a deck could refuse the next clip while its previous graphs were
  still stopping; the clip stayed unprepared and an automatic NEXT / GOTO
  waited at the clip end without a warning. The CUE is now retried for about
  5 seconds before an error is shown, and the log records the refusal.
- Fixed: if the previous deck could not be released at the end of a
  crossfade, the crossfade never finished and every later CUE waited until
  OFF AIR. The crossfade now ends; the deck is released by its next CUE.
- Fixed: an operator ON AIR shortly after a TAKE could be cancelled when NEXT
  STANDBY selected the next clip a moment later (it waits up to 5 seconds for
  steady playback). The operator's TAKE now wins.
- Outputs 2/3 to DeckLink or NDI now wait, like a monitor output, until the
  previous clip's output has closed before opening the device again; quick
  TAKEs could find the DeckLink device or NDI name still in use (not yet
  checked with real DeckLink hardware or NDI receivers).
- If a GPU (hardware) video decoder fails on a clip, VidDeck now opens that
  clip again with software decoding instead of stopping with an error: while
  CUEing, the CUE simply becomes ready a little later; ON AIR, the clip
  continues from where it failed (a short black frame is possible) and keeps
  its PLAY / PAUSE state; in EDIT, the clip reloads at the same position.
  Only that clip is decoded in software, and only once (if software decoding
  fails too, the error is shown as before); the next CUE of it uses the GPU
  again. The log records "DECODE hardware failed, retrying in software".
- Development: with GST_DEBUG_DUMP_DOT_DIR set, every TAKE writes the graph
  of the incoming deck and the program audio as .dot files.
- Fixed: loading clips into EDIT one after another could freeze the whole
  Controller (also during ON AIR) while the audio waveform of the previous
  clip was still being read, for example a long file or a file on a slow
  network drive. EDIT now switches at once; the old waveform is abandoned in
  the background and never drawn over the new clip.
- Fixed: one media check that did not answer (unreachable network share,
  locked file) stopped the checks of all other clips, so missing files were
  no longer shown as MEDIA OFFLINE until it returned. Files are now checked
  a few at a time, each with its own time limit. A file that does not answer
  is shown as offline only when it is not playing (ON AIR, BGM) and was not
  found a moment ago (about 20 seconds); a missing file is shown at once.
- Fixed: when EDIT (or a CUE) could not open a file in time, every clip of
  the same file was shown as MEDIA OFFLINE, including the clip playing ON
  AIR. Now only that clip is marked when the file is playing or was found a
  moment ago; a check of the file then decides for the other clips. EDIT
  also no longer re-applies MEDIA OFFLINE 30 times a second, which kept the
  clip offline although the file was there.
- Clips of the same file (for example 60 copies of one clip) now share one
  thumbnail and media analysis instead of one each; clips with their own
  thumbnail frame still get their own. Finished thumbnails are kept in a
  limited cache (16 MB) and made again when the file changes (size or time).

## VidDeck 1.23.0 (2026-12-04)

- Audio Only projects: File > New Project and New Project in the project
  list have an "Audio Only" option (Japanese: 音声のみ（Audio Only）). It is
  chosen only when the project is created, saved in the project file
  (optional key "audioOnly") and kept by Save As; it cannot be changed
  afterwards. "Start without a project" is a normal (video) session.
- In an Audio Only project nothing is sent to external video outputs: the
  ON AIR fullscreen window is hidden, outputs 2/3 (Multi-Output), NDI and
  DeckLink outputs (program and return monitor), the virtual camera and the
  return (operator) monitor are stopped, and Roland / ATEM switchers are not
  controlled. PROGRAM audio, extra routed audio outputs, EDIT PFL and BGM
  work as usual; the "NDI" device in the audio routing cannot be chosen.
  Video files can still be added (their audio is played) and the EDIT and
  ON AIR monitors in the Controller still show the picture.
- The title bar shows "[Audio Only]", the video output button shows AUDIO,
  and the video output settings pages are disabled with a note.
- Opening a normal project again restores every output from the saved
  settings; nothing in the settings is changed by an Audio Only project.
- Redundancy works as before. The secondary follows the primary's mode (sent
  with the project; an older primary means normal); after a failover the
  secondary keeps its mode.
- Test patterns: A/V sync (lip sync) check patterns for 23.976, 24, 25,
  29.97, 30, 50, 59.94 and 60 fps (AV_Sync_Check_1080p*_60s.mp4). Once per
  second one frame flashes white together with a one-frame 1 kHz beep; a
  ruler and a clock hand show the audio lead or lag in frames and ms. If the
  test pattern list was saved before, add them with Settings > Test Patterns
  > Restore bundled patterns.
- Large monitors: the Controller no longer enlarges itself with the screen
  resolution (a 2560x1440 or 3440x1440 monitor showed no more than
  1920x1080). It now follows the Windows display scale, so a larger monitor
  shows more, and is still reduced when it does not fit. Settings >
  Appearance > "Controller size on large monitors" can restore the former
  behaviour (applied at restart).
- Redundancy: changing only the passphrase and clicking Apply now
  reconnects with the new key.
- About: long notices no longer cut off.

## VidDeck 1.22.0 (2026-12-04)

- Names: the helper programs are now viddeck-addon-manager.exe,
  viddeck-addon-runtime-probe.exe, viddeck-pfl-output.exe,
  viddeck-operator-monitor.exe and viddeck-virtual-camera.dll. An update
  removes the old vtr-pon-* files; a virtual camera registered by an older
  VidDeck is taken over.
- Add-ons are now viddeck-atem-addon, viddeck-network-video-addon and
  viddeck-decklink-addon 1.1.0 (*.viddeckaddon). Add-ons installed with the
  old names are removed by the update: install them again from Settings >
  Add-ons.
- The skin "VTR-PON Clasic" is now called "Classic".
- Switcher check reports are addressed to viddeck@fhs.fukuoka.jp and saved
  as viddeck-switcher-*.json.
- The upstream update and usage notice addresses were removed.
- Licenses: trademark notes for Stream Deck/Elgato, a patent note for the
  bundled decoders, the source code location (release/source-repository.txt
  -> LICENSE/LOCAL-BUILD.txt) and updated third-party notices.
- User manual (English / Japanese, one PDF): Help > User Manual (PDF) and
  a Start menu entry; source docs/manual/manual.html, PDF made by
  scripts/build-manual.ps1.
- README, INSTALL.ja.md and BUILDING.md rewritten for VidDeck. Contact:
  viddeck@fhs.fukuoka.jp (no GitHub issues).
- Japanese: the settings category "ショートカットキー" was misspelt.

## VidDeck 1.21.2 (2026-12-04)

- VidDeck is now stated as a fork of VTR-PON3, developed by TOSHIYA INOUE
  separately from VTR-PON3: About, LICENSE/README, the installer license
  page, the installer publisher and the EXE version information.

## VidDeck 1.21.1 (2026-12-04)

- About: removed the "Official Website" button (it opened the VTR-PON
  site). License and Notices remain.

## VidDeck 1.21.0 (2026-12-03)

- Playlist mouse operation while ON AIR (playing, paused or stopped): a
  click no longer changes the standby row, and a double-click loads the row
  into EDIT only (the standby row stays). Rows can still be dragged to
  reorder, and the right-click menu works without changing standby. Off air
  the mouse works as before. Keyboard (Tab, arrows, keypad), Stream Deck
  and MIDI still change standby while ON AIR. Filler: click selects and
  double-click loads EDIT, as before.

## VidDeck 1.20.0 (2026-12-03)

- Numeric keypad row entry: type the row number on the keypad (for example
  1, 1) and press keypad Enter to put row 11 on standby. The number is shown
  in the message bar under the playlist; a row that does not exist shows a
  warning. Keypad Enter with no number typed takes the standby row ON AIR.
  Keypad "." (Del) clears the number, and it clears itself after 3 seconds.
  The top-row keys 1-9 and the main Enter key keep their shortcuts, and
  text fields keep the keypad keys.

## VidDeck 1.19.0 (2026-12-03)

- Add-ons (ATEM, NDI, DeckLink) are included with the installer as VidDeck
  builds (version 1.0.0, built from the add-on repositories next to
  VidDeck; the DeckLink add-on contains the fix that keeps the SDI output
  in YCbCr 4:2:2 instead of RGB 4:4:4). They are not part of the app: each
  one is installed only when you click its Install button in
  Settings > Add-ons (licence agreement, then restart). Nothing is
  downloaded; "Install from package..." still installs other packages.
  An update of VidDeck replaces the included packages but keeps the
  installed add-ons.
- Add-on SDKs used for the VidDeck builds: NDI 6 SDK 6.4.0.2, DeckLink
  SDK 16.6 (the DeckLink add-on needs Desktop Video 16.6 or newer) and a
  Blackmagic Switchers SDK newer than 10.4.1 (install ATEM Switchers
  Software of the same version or newer).
- Settings > Add-ons shows the connected ATEM model and the DeckLink
  models found in this PC.
- NDI licensing: "NDI(R) is a registered trademark of Vizrt NDI AB" and a
  link to https://ndi.video/ are shown where NDI is used or selected
  (NDI settings, Add-ons, multi-output, audio routing) and in About. The
  installer licence includes the NDI SDK section 3(d) terms; the licence
  documents describe the included add-ons.

## VidDeck 1.18.1 (2026-12-03)

- Roland switcher with redundancy (primary + secondary): only the secondary
  PC connects to the Roland. Both PCs used to connect and took the single
  control session from each other (connect / reconnect over and over,
  commands that sometimes did nothing). The primary stays disconnected
  (Settings shows "Controlled by the secondary PC"). The secondary sends the
  switcher commands also while it follows: ON AIR puts the primary's input
  on Program, a Roland input change that should take VidDeck ON AIR is
  forwarded to the primary, a failover selects the secondary's input and
  the handback selects the primary's input again (once connected).
  Without the secondary, the primary does not control the Roland.
- Settings: every page scrolls and the dialog never grows beyond the
  screen's work area, so the Close button is always visible.
- Redundancy: the primary keeps its project file when it takes the
  secondary's project back after a failover, so closing VidDeck saves over
  the opened project instead of asking for a new name (Save As). Only the
  secondary forgets its own file.
- Japanese: messages that were always shown in English (ON AIR, DSK, BGM,
  playlist files, macros, redundancy, switcher, outputs and add-ons) are
  shown in Japanese. The CLIP fader label and the
  add-on restart question are corrected.

## VidDeck 1.18.0 (2026-12-03)

- VidDeck is always dark, also when Windows uses the light or automatic
  colour mode (menus, check boxes, scroll bars, title bars and dialogs no
  longer turn light with unreadable text).
- Small screens and display scale: the Controller shrinks until EDIT and the
  ON AIR deck fit the window, instead of cutting them off. At startup VidDeck
  shows a message when the operation display is below 1920 x 1080 or not at
  100 % scale, with the recommended Windows setting.
- Redundancy: the standby (selected) clip is synchronised, so the secondary
  has the same clip CUEd and starts together with the primary on TAKE
  (it used to load the clip only at TAKE and start late).
- Redundancy: the footer shows what is still being synchronised (settings,
  media copy with progress, standby). Going ON AIR on the primary while the
  secondary is not in step shows a red ASYNC banner with the reason.
- Redundancy: the heartbeat runs on its own thread. A busy Controller (window
  in the background, a dialog) no longer makes the secondary take over; a
  Controller frozen for 3 s still counts as lost.
- Redundancy: when the secondary leads after a failover, the primary asks
  (when it comes back to the foreground) whether to return to the primary;
  the banner also has a Return to primary button. Returning happens as soon
  as the primary is in step, also during ON AIR.
- VidDeck name instead of VTR-PON: helper programs (EDIT PFL audio, operator
  monitor, add-on manager and check) carry the VidDeck name in Windows,
  publisher VidDeck, log files viddeck-*.jsonl, default export / log file
  names, add-on file filter and internal GStreamer element metadata.

## VidDeck 1.17.0 (2026-12-03)

- ShowTime: EDIT has a Set Start / Set End row under IN / OUT. Start and End set
  where the counters (ON AIR remaining / elapsed time, the EDIT time display
  and the Stream Deck remaining time) count from and to. Playback itself still
  runs from IN to OUT.
- Before Start the count runs up from minus (Start 1 s after IN starts at
  -00:00:01). From End to OUT the count goes on in red (remaining time shows
  +, elapsed time keeps counting). Source TC is unchanged and turns red after
  End.
- The playlist DUR shows Start to End. Set Start / Set End take the current EDIT
  position, or type a time; an empty time follows IN / OUT. Amber ticks on the
  EDIT and ON AIR timelines mark Start / End. Saved by Apply like the other
  EDIT settings and stored in the project.
- The IN / OUT and ShowTime rows of EDIT show their names at the left.

## VidDeck 1.16.1 (2026-12-03)

- The clip on air cannot be loaded into EDIT (a warning explains why).
- Taking the clip open in EDIT on air without Apply applies it
  automatically: just before TAKE (also MAL, macro, and automatic NEXT /
  GOTO about 1 s before the end) EDIT saves its unsaved settings to the clip
  and clears, so ON AIR plays what EDIT showed. If the clip was already on
  air, the other settings are applied but In/Out stay (a warning says so).
- Double-clicking a clip no longer makes the EDIT deck jump: EDIT shows the
  new clip's settings at once and refreshes the controls, AUDIO CH and
  thumbnail row once when the file is ready, instead of passing through an
  empty, disabled state.

## VidDeck 1.16.0 (2026-12-03)

- EDIT has an Apply button at the bottom of the deck. Settings changed in
  EDIT (In / Out, start / end mode, fades, repeat, GOTO, nominal volume and
  delay, audio channels, aspect, thumbnail) are kept in EDIT and saved to the
  clip only by Apply. The button turns amber while there are unsaved
  changes. Apply saves them and clears EDIT.
- Loading another clip into EDIT or clearing EDIT without Apply discards the
  changes. Trims set in the 16CH mixer window are still saved at once.

## VidDeck 1.15.0 (2026-12-03)

- Elgato Stream Deck support. VidDeck controls the deck directly over USB;
  the Elgato Stream Deck software is not needed and should be closed (Settings
  warns while StreamDeck.exe is running). Supported: Stream Deck Mini / Mini
  MK.2, Neo, Original v2 / MK.2, XL / XL v2 and Stream Deck +.
- Settings > CONTROL & INTEGRATION > Stream Deck: turn it on, set the
  brightness, see the connected decks, and edit the key layout per model
  with pages. The grid shows the real key images, so it also previews the
  deck without hardware. Keys take the same actions as shortcuts and MIDI,
  plus Next / Previous page.
- Keys show the state: TAKE turns red ON AIR with the remaining time (READY
  when the selected item is cued), PLAY / PAUSE shows which, FTB and CLIP
  MUTE light up, and NEXT / PREV show the selected item name.
- Default layouts: Mini 3x2 TAKE, PLAY/PAUSE, OFF AIR / NEXT, FTB, CLIP
  MUTE. Neo and Stream Deck + have a second page of fades, PFL and capture;
  the Neo touch keys switch pages and its screen shows the ON AIR item and
  remaining time. The + dials set CLIP, MASTER, BGM and EDIT volume (push:
  0 dB) and the touch strip shows their values; swipe it to switch pages.
- New action "Mute the ON AIR item (toggle)" (CLIP MUTE) for Stream Deck and
  MIDI.
- Stream Deck settings are included in settings export / import.

## VidDeck 1.14.4 (2026-12-03)

- PDF and PowerPoint material was removed, together with every related
  feature: the add dialogs and conversion to video / PNG, native PDF pages
  and PowerPoint slide shows, the PREV / NEXT page controls and their
  shortcut and MIDI actions, the Pages field of the operator monitor and the
  converted-files directory setting. Playlists accept video, image and audio
  files only.
- Projects saved by older versions still open: PDF and PowerPoint items are
  skipped (a GOTO to such an item is cleared) and the other items load.
  Items already converted to video or PNG files are ordinary media and stay.
- The file dialog also lists .m4v, .ts, .mts, .m2ts, .ogg, .opus and .aif(f).
- One look for adjustment controls: every up/down step button has white
  arrows (also while disabled, e.g. EDIT DLY and the playlist CROSSFADE
  time), and spin boxes in other windows use the same stacked buttons.
- Unchecked check boxes and radio buttons show an outline everywhere
  (EDIT Fade In / Fade Out / Crossfade, CROSSFADE, Settings, Audio Channels).
- The ON AIR item fader and its controls are named CLIP (was ITEM).

## VidDeck 1.14.3 (2026-12-03)

- AUX outputs 2/3 to DeckLink can embed the deck audio in SDI: Multi-Output
  > DeckLink > "SDI audio" Off / 2 / 8 / 16 ch. Media channel n goes to SDI
  channel n (mono to 1 and 2; missing channels are silent). It replaces the
  Windows audio device of that output. The main DeckLink output (add-on)
  stays stereo.

## VidDeck 1.14.2 (2026-12-03)

- NDI audio can carry up to 16 channels: in Audio Channels > Output
  Routing, choose "NDI (main NDI output)" as the device of an extra output
  (16CH mode). Its channels and matrices replace the stereo PROGRAM mix on
  the NDI output; without such an output NDI keeps the stereo mix.
- NDI audio is no longer dropped when the NDI worker briefly holds its
  queue.
- 1080i MP4 files that store each field as a separate sample (they report
  59.94 interlaced frames per second) now play with even frame timing; the
  deinterlacer used to output frames in uneven pairs, and the status bar
  counted about 60 dropped frames per second.
- SDI (DeckLink) audio stays stereo: the DeckLink add-on opens its audio
  output with two channels and has no channel setting.

## VidDeck 1.14.1 (2026-12-02)

- Fixed a crash when an interlaced (field-coded) H.264 file was cued or
  taken ON AIR: the GPU decoder failed on some field pictures and the
  process closed. Interlaced video is now decoded in software (other files
  keep GPU decoding) and is deinterlaced on ON AIR, AUX and EDIT.
- The playlist RES field shows the scan type and rate next to the size,
  for example "1920x1080 60i" or "1920x1080 30p".
- Fixed a crash on exit (1.14.0): redundancy released its operation guard
  after the operations object was gone. Redundancy now stops at the start
  of closing, and its signals are disconnected before its parts are freed.
- New setting Settings > GPU "Prioritize playout over other apps" (on by
  default): high CPU priority, no power throttling, 1 ms timer, high GPU
  scheduling priority and a locked memory floor (1/8 of RAM, 512 MB-2 GB),
  so other applications and Windows do not take resources from playout.
  GPU memory cannot be reserved on Windows.
- AUX outputs: 1080i DeckLink modes now receive woven interlaced frames;
  a new Monitor output waits until the previous one has released the
  window (could crash on fast TAKEs).
- The package now contains the AUX DeckLink and NDI sinks, the interlace
  element, MPEG-TS, MPEG-2, HEVC (software and GPU), AC-3 and MP3
  decoders.
- Source timecode probing no longer touches a panel that is being closed,
  and a damaged MP4/MOV box size can no longer loop or read out of range.

## VidDeck 1.14.0 (2026-12-02)

- Primary / secondary redundancy (Settings > Redundancy, off by default).
  Two PCs on the local network run the same project. The secondary does
  exactly what the primary does (ON AIR, transport, volume, FTB, Filler
  Content TAKE / RETURN) and is corrected from a 100 ms UDP heartbeat, so
  both outputs stay in step.
- If the primary is lost for 0.5 s the secondary goes on by itself without
  a break, shows "PRIMARY LOST" and can be operated. With the option on,
  a connected Roland / ATEM switcher is switched to the secondary's input.
- When the primary comes back during ON AIR it first takes the
  secondary's project and ON AIR state. The moment the secondary goes
  OFF AIR, the primary leads again (and the switcher returns to it).
- While a PC follows, its own playout and playlist operations are refused
  (EDIT preview, selection and monitoring stay available) and it sends
  nothing to the switcher.
- The project and media are copied by VidDeck itself over TCP, encrypted
  (AES-256-GCM, key from a shared passphrase, kept with Windows DPAPI).
  Media goes to the sync media folder, is checked with SHA-256 and never
  replaces a file that is ON AIR. Nothing is copied while that PC is ON
  AIR unless "Also transfer during ON AIR" is on (2 MB/s).
- Taking the peer's project does not overwrite this PC's project file:
  Save asks for a name again.

## VidDeck 1.13.0 (2026-12-02)

- Live inputs are removed: USB cameras (UVC), NDI input, DeckLink input
  and audio inputs. VidDeck plays files, PowerPoint and PDF only. NDI and
  DeckLink outputs, the return monitor and the virtual camera are unchanged.
- The Input Control window keeps only still capture (PREVIEW / PROGRAM).
- Settings: the UVC Audio Mapping page and the NDI / DeckLink input
  options are gone.
- Projects saved by older versions still open; live input rows are left
  out (a GOTO to such a row is cleared). Older settings exports still
  import; their live input settings are ignored.

## VidDeck 1.12.1 (2026-12-02)

- Playlist bulk operations are used from the Playlist menu only: the
  combo and Apply button under the playlist are gone, so nothing under
  the list can change or clear a whole playlist by mistake.
- The Playlist menu again lists every operation, grouped as: Set All
  START to PLAY / Play List Once, Repeat All, Shuffle / Set BGM Mode,
  Clear BGM Mode / Clear Playlist, Delete Playlist / Undo.

## VidDeck 1.12.0 (2026-12-02)

- Playlist: the ▲ ▼ DEL buttons under the list are gone. Reorder by drag;
  remove with the Delete key or the new row right-click item "Remove from
  Playlist" (the source file is not deleted).
- Playlist Bulk Operations: new "Set All START to PLAY" (every row starts
  playing on TAKE; END modes and order are unchanged). Clear Playlist,
  Delete Playlist and Undo are no longer in the list or the Playlist menu.
- ON AIR time mode button (REMAIN / ELAPSED / SRC TC) has the same size
  and outlined look as the EDIT one; neither takes keyboard focus.

## VidDeck 1.11.1 (2026-12-02)

- EDIT thumbnail time field has the height of the buttons in its row, so
  the EDIT deck stays within 940 px at every UI scale and skin.
- edit-panel-duration-control lays out the nested layouts of the hidden
  test window before measuring (the full-width PFL was measured at Qt's
  default size, failing since 1.9.5).

## VidDeck 1.11.0 (2026-12-02)

- Restart after sleep / hibernation: when Windows resumes from sleep,
  Modern Standby or hibernation, the Controller shows an orange bar
  "Resumed from sleep or hibernation ..." with Restart and Later. Restart
  asks before stopping ON AIR / BGM and offers to save project changes,
  then starts VidDeck again and reopens the same project. Later leaves the
  reminder "Restart the application later." Detected by the Windows power
  notification and by the suspended-time gap of the system clocks; the
  bar never appears otherwise.
- EDIT THUMBNAIL section (video files): CURRENT uses the frame at the EDIT
  position as the playlist and Filler Content thumbnail; the time can also
  be typed; AUTO returns to the automatic frame. Saved in the project
  (thumbnailPositionMs).

## VidDeck 1.10.1 (2026-12-02)

- NEXT STANDBY no longer selects (and preloads) the next row at the moment
  of TAKE. It waits until the new ON AIR item plays steadily: at least
  0.3 s, crossfade finished, 0.5 s of media played and no new dropped /
  late frames for 0.4 s (at most 5 s). Paused starts and stills wait
  0.3 s. A row chosen by the operator meanwhile is kept. The log shows
  "NEXT STANDBY after N ms".

## VidDeck 1.10.0 (2026-12-02)

- EDIT / ON AIR deck titles are solid colour tags (EDIT teal, ON AIR red),
  distinct from section headings and buttons.
- ITEM / MASTER / Nominal Volume and Filler Content titles use the
  section-heading design.
- Faders: plain rectangular knob; scale figures larger (11 px), further
  from the knob and right-aligned, with a real minus sign and a larger
  infinity sign.
- Playlist and Filler Content: no scroll bar; a fade with a chevron at the
  top / bottom shows that there are more items (wheel and keys scroll).
- Filler Content thumbnails: two columns sized to the full list width.

## VidDeck 1.9.5 (2026-12-02)

- ON AIR: OFF AIR / PLAY / PAUSE closer together within the left area; FTB
  as wide as the fader strip.
- SIG / LIM larger (36 px, 10 px text) beside the fader value; the level
  meters above them are as wide and centred (EDIT and ON AIR).
- EDIT: PFL across the strip, same style as F/I and DLY; "Nominal Volume"
  title, margins and row spacing as on ON AIR.

## VidDeck 1.9.4 (2026-12-02)

- Playlist rows: even card padding (a little more at the top and right),
  IN / RES / AUDIO lines packed just under the file name, START / END pair
  close together and centred with equal room above and below.

## VidDeck 1.9.3 (2026-12-01)

- Playlist rows: each value starts right after its label (IN, RES, ...),
  and the figures keep clear of the START / END column.

## VidDeck 1.9.2 (2026-12-01)

- Playlist rows: about three characters between IN / OUT / DUR (and RES /
  TYPE / VOL), left aligned; values line up from row to row.

## VidDeck 1.9.1 (2026-12-01)

- Playlist rows: IN / OUT / DUR and RES / TYPE / VOL are closer together
  and left aligned; a little more space beside the thumbnail.
- When the standby row is the clip ON AIR, its "STANDBY = ON AIR" badge
  replaces the separate ON AIR and standby badges, so the badges stay under
  the thumbnail (they also get smaller when several are shown).

## VidDeck 1.9.0 (2026-12-01)

- Playlist rows: file name and figures (IN / OUT / DUR, RES / TYPE / VOL)
  are larger (14 px); the thumbnail top lines up with the file name; state
  badges sit under the thumbnail (overflow continues to the right of
  AUDIO); a long file name is shortened before the START / END column.
- Playlist rows show AUDIO: the channel count of the media ("4 ch", None).
- START / END: titles above narrower boxes.
- Section headings in EDIT and ON AIR (IN / OUT, START MODE, END MODE,
  AUDIO CH, REMAIN TIMER, PLAYBACK SPEED, Filler Content) use an accent
  colour with a bar and a rule so they stand apart from option labels.

## VidDeck 1.8.0 (2026-12-01)

- The 2CH / 16CH and SINGLE / MULTI buttons are shown on ON AIR only.
- EDIT has a new AUDIO CH section: the number of audio channels in the
  media and a check box per channel. Checked channels play (saved per
  item). The default follows ON AIR: 2CH mode = channels 1/2 only, 16CH
  mode = every channel of the media.
- In 2CH mode odd channels go to L and even channels to R, so a checked
  pair such as 3/4 is heard on L/R.

## VidDeck 1.7.0 (2026-12-01)

- The audio button above EDIT and ON AIR shows the routing mode: "2CH"
  (default stereo) or "16CH" (custom 16 ch routing). It updates when the
  routing is applied in Tools > Audio Channels.
- New video button next to it: "SINGLE" (ON AIR on output 1 only) or
  "MULTI" (multi-output mode with output 2 or 3 in use). Clicking it opens
  Tools > Multi-Output.

## VidDeck 1.6.2 (2026-12-01)

- Playlist rows: the name, badge, timing and format lines are spaced
  evenly, so the state badges sit cleanly between the name and IN / OUT.
- Tools windows (Audio Channels, Input Control, Multi-Output, Keystone)
  use a normal title bar with a standard close button instead of the small
  tool-window caption whose X looked misplaced.

## VidDeck 1.6.1 (2026-12-01)

- Playlist rows (list view) are laid out in four lines: number + file name
  (full width, no longer cut short by badges), state badges (ON AIR,
  STANDBY = ON AIR, Standby ready, EDIT, BGM PLAY, OUT2 / OUT3), IN / OUT /
  DUR, RES / TYPE / VOL. Rows are a little taller (112 px base).
- When the standby row is the clip already ON AIR, only the red ON AIR
  frame is drawn (no red / teal stripes); the STANDBY = ON AIR badge stays.

## VidDeck 1.6.0 (2026-12-01)

- MUTE buttons the size of FTB right above PAUSE / FTB: MASTER MUTE moved
  there, and a new ITEM MUTE silences the ON AIR item without moving the
  ITEM fader (BGM and the master are not affected). Hidden while the BGM
  fader is shown.
- The audio clip limit button is now "LIM" under the master meter (where
  MUTE was, like SIG under the ITEM meter); same behaviour and right-click
  ceiling menu.
- NEXT STANDBY check box below CROSSFADE: when on, starting ON AIR selects
  the next row at once so it is prepared as the standby. Shares the setting
  with Settings > Playlist (auto-select the next item).

## VidDeck 1.5.0 (2026-12-01)

- EQ removed entirely: the ON AIR ITEM EQ, the EDIT preview / live EQ, the
  BGM item EQ, the EQ windows and the built-in equalizer itself. Playlist
  rows no longer carry EQ; nominalEq*TenthsDb in older projects and macros
  is ignored when loading. Ctrl+Shift+E (ITEM EQ) is free again.
- Remaining VST leftovers removed (strings, skin rules, README / BUILDING /
  INSTALL mentions). The LICENSE notices about the upstream add-ons stay.
- Audio strips: DELAY rows now look like the F/I and F/O rows (DLY title,
  value, arrows) in ITEM, MASTER and EDIT; LIMIT has its own row below the
  master DLY, as wide as the other rows.

## VidDeck 1.4.0 (2026-12-01)

- VST plug-ins removed: no VST bridge / editor / scanning, no VST settings,
  no VST3 add-on in Add-ons, no VST tests. Old "audio/useVstPlugins" and
  "audio/vst/*" settings are ignored.
- EDIT EQ and master EQ removed (buttons, windows, Ctrl+Alt+E / Ctrl+Alt+M,
  MIDI entries). The master runs flat; saved master EQ values no longer
  apply. The ON AIR ITEM EQ stays.
- Audio clip limit on the master: a zero-latency peak limiter right after
  the master fader (before the meter and the output). LIMIT button in the
  master strip (where EQ was): on by default, lights amber while limiting,
  right-click sets the ceiling (0 / -0.5 / -1 / -2 / -3 / -6 dBFS, default
  -1). Saved in audio/masterClipLimit and audio/masterClipLimitCeilingDb.
  The extra 16 ch outputs are not limited.
- A/V timing: VST processing was in place and never added delay
  compensation, and the limiter adds no latency, so the A/V offset is
  unchanged (status bar estimate +35 ms, within EBU R37).

## VidDeck 1.3.0 (2026-12-01)

- Status bar: DISK load. PC shows the busiest physical disk's active time
  (as in Task Manager; 90% or more raises the PC load warning) with every
  disk's read / write rate in the tooltip; VidDeck shows its own read +
  write rate in MB/s.
- Tab / Shift+Tab select the next / previous playlist row and wrap around
  (last -> first, first -> last). In the Controller, Tab no longer moves
  the keyboard focus between controls: it always works on the playlist,
  also while a field such as the playlist name has the focus.

## VidDeck 1.2.2 (2026-12-01)

- Playlist: when the selected (standby) row is the clip already ON AIR, the
  card gets a red / teal striped frame and a "STANDBY = ON AIR" badge
  instead of a teal frame lost inside the red ON AIR glow (list and tile
  views).

## VidDeck 1.2.1 (2026-12-01)

- The MAL is renamed "Filler Content".
- Dragging between Filler Content and the playlists works in both
  directions (list and thumbnail views). QListView's static movement had
  switched dragging and drops off, and the drag offered only Copy while
  the playlist accepts item drags as Move. Dragged clips are copied with
  all of their EDIT settings (In / Out, start / end mode, fades, volume,
  EQ, delay, aspect).

## VidDeck 1.2.0 (2026-12-01)

- MAL (Media Asset Library) replaces DSK under the ON AIR status: a
  thumbnail or list view of emergency clips. Selecting a clip never plays
  it; TAKE replaces ON AIR with it (ON AIR crossfade setting) and the
  button turns into RETURN, which puts the interrupted playlist row back
  from where it was interrupted (OFF AIR if nothing was on air). TAKE /
  RETURN has no keyboard shortcut. Double-click a clip to EDIT it; drag
  clips to a playlist, drop files or playlist rows on the MAL, or use the
  row context menu "Add to MAL" (rows are copied). The MAL is saved with
  the project (a playlist marked "library", never shown as a tab).
- DSK is retired: its buttons and the Shift+D shortcut are gone; DSK
  operations from old shortcuts, MIDI or macros do nothing.
- Keystone has its own window (Tools > Keystone) instead of the
  Multi-Output window, listing every screen and DeckLink / NDI outputs.
- Keystone dialog: "Size (aspect locked)" scales the corrected picture about
  its centre without changing its aspect ratio.
- Build: the Japanese compiler ignores VSLANG, so 1.1.0 still did not record
  header dependencies. The build scripts now switch the console to UTF-8
  (chcp 65001), which makes /showIncludes match ninja's prefix.

## VidDeck 1.1.0 (2026-12-01)

- Multi-output from the main window: a bar under the playlist assigns the
  selected row's file for outputs 2 and 3 (choose, drop a file, "Same as ON
  AIR", Black) and shows each deck's state; the row context menu has the
  same entries and assigned rows carry OUT2 / OUT3 badges.
- Keystone per screen: every monitor keeps its own four-corner keystone,
  used by whichever output is on it (output 1 follows the fullscreen
  display, also in single-output mode). DeckLink / NDI outputs keep their
  own. 1.0.x keystones are moved to their screen automatically.
- A crosshatch test pattern is drawn through the keystone on that screen
  while the keystone dialog is open (outputs 2/3 run a black test source
  when nothing is loaded).
- Premiere Pro style keys: Tab / Shift+Tab next / previous row, Left /
  Right EDIT frame step (Shift: 5 frames), J / K / L, I / O set In / Out,
  Shift+I / Shift+O go to In / Out, Home / End, Ctrl+I add files, Ctrl+Q
  exit. Enter stays ON AIR. Document pages use PgUp / PgDn only.
- Settings pages are grouped: playout, video, audio, control and
  integration, system.
- Build: the local build forces English compiler messages so ninja records
  header dependencies (they were not tracked before, which could leave
  stale objects after header changes).

## VidDeck 1.0.1 (2026-12-01)

- Multi-output: the installer now ships the GStreamer OpenGL elements
  (glupload / glcolorconvert / glshader / glimagesink / gldownload). In
  1.0.0 outputs 2 and 3 failed at once with "no element glupload", so
  synced decks never played. Sync now follows the ON AIR player position
  instead of the 100 ms seek bar and only re-seeks on drifts above 150 ms.
- EDIT changes to the row that is ON AIR (volume, EQ, delay) now apply to
  the running ON AIR output immediately; before, they only took effect at
  the next TAKE, which looked like "not applied" on duplicated rows.
- OFF AIR (Esc) during FTB no longer plays a short burst of audio: the
  master stays silent until the audio queued behind the deck mutes drains.

## VidDeck 1.0.0 (2026-11-30)

VidDeck is a spin-off of VTR-PON 3.0.0-beta.3 and is versioned on its own
from here (1.0.0). Bug fixes from VTR-PON are merged when they apply; where
the two differ, VidDeck keeps its own behaviour.

- Renamed to VidDeck, installs next to VTR-PON3 (own AppId, folders,
  settings and virtual camera), update checks disabled, flat GUI.
- Projects (project folder, launcher at startup, save / save as).
- EDIT waveform, preview guides, level units (dBFS/dBu/dBV/dBm/dB SPL/
  LUFS), deck time display (remaining / elapsed / source timecode), frame
  stepping, row duplication.
- 16 channel audio with output routing, channel volume (EDIT per item and
  ON AIR master), extra audio outputs with delay alignment, EDIT preview
  on any channel pair.
- Multi-output: keystone on the ON AIR fullscreen output; outputs 2 and 3
  with their own decks (monitor / DeckLink / NDI), synced with ON AIR or
  independent.
- Status bar: A/V offset estimate, output timing spread, dropped frames.

## Local change — fullscreen aspect ratio (2026-11-29)

- Add **Settings → Video Output → Fullscreen aspect ratio**. *Stretch to the
  display* keeps the previous behavior. *Keep 16:9 (black bars)* centers the
  16:9 ON AIR canvas on 16:10, 4:3 or ultrawide displays with letterbox or
  pillarbox bars. The change applies immediately without a restart and is
  stored as `video/programFullscreenScaling` (`stretch` / `fit`).
- ON AIR monitor, virtual camera, NDI, DeckLink and return monitor outputs are
  unchanged. Verified by the user on a non-16:9 display.

## Local change — per-item aspect mode (2026-11-29)

- Add **EDIT → Aspect** for video and still image files: *Fit* (previous
  behavior, bars show the player background color), *Stretch* (fills 16:9 and
  distorts) and *Fill* (keeps the aspect ratio and crops the edges). Stored in
  playlists as `settings.aspectMode` (`stretch` / `fill`; omitted for `fit`, so
  existing playlists load unchanged). A change re-prepares the standby item; an
  item already ON AIR keeps its mode until it is taken again.
- Fill uses GStreamer `aspectratiocrop` before upload; the package element list
  now includes it. UVC/NDI/DeckLink, PDF, PowerPoint and DSK keep Fit. The EDIT
  monitor preview still shows Fit.

## Unreleased — VR-50HD MK II LAN recovery (2026-11-26)

- Wait for initial Telnet negotiation, retry the version query on the same TCP
  connection within a bounded startup period, and add CRLF on retries for peers
  that wait for a complete line. Support Suppress Go Ahead in both directions
  without repeating negotiation acknowledgements.
- Track the request and initialization state when each response frame starts.
  Discard earlier and split initialization frames instead of using them as a new
  query response or an input change that could request ON AIR. Require a valid
  model, nonempty ASCII version information and an initial input state before
  enabling control. Input and FTB setters are never retried or replayed.
- Record redacted startup receive samples, actual TCP write counts, option
  replies and parser state. The VR-50HD MK II report implementation identifier
  is `roland-vr50hd-lan-3`; identifiers for other models are unchanged.

Eight related Windows tests passed. The normal application also connected to a
loopback peer combining SGA, line buffering and split old responses, saved a JSON
report, and sent operator-requested FTB ON/OFF. Physical VR-50HD MK II operation
has not been verified, and the original reported VER timeout's direct cause is
not confirmed. These are source changes; existing installer and ZIP downloads
have not been replaced.

## VTR-PON 3.0.0-beta.3 — distribution candidate (2026-11-05)

- Add return monitor output to NDI, DeckLink and the virtual camera. NDI uses a
  separate source; DeckLink requires a separate hardware channel for concurrent
  ON AIR and return output. The virtual camera selects ON AIR or return monitor
  video and does not carry audio.
- Show add-on runtime readiness, initialization failures and operational status
  in Settings. Preserve vendor diagnostic details and warn at startup when an
  enabled feature needs an unavailable runtime.
- Fix Roland LAN authentication, acknowledgement handling, state polling,
  initial black states and delayed local-control echoes. Correct MIDI tally
  handling and treat V-8HD Program Change as memory recall rather than input state.
- Harden Windows WinMM receive-buffer handling, reject data from old connection
  generations, and avoid combining ports from different devices of the same model.

- Add optional USB MIDI control for V-160HD, V-80HD, V-1-4K, VR-6HD, and
  VR-120HD. Choose LAN or USB MIDI under **Settings → Roland integration →
  Connection**. Existing settings keep LAN selected, and switching to USB retains
  the saved LAN connection settings. USB control requires the model's MIDI input
  and output ports; additional models remain trial support pending hardware checks.
- VR-120HD FTB linking is available over LAN only. Selecting USB MIDI disables
  FTB linking and preserves the saved LAN FTB preference.

The normal Windows RelWithDebInfo build passed all 52 CTest cases and eight
Python release-source tests on 2026-11-05. The installer and ZIP are generated
as a new distribution candidate. Automated tests use simulated devices;
physical Roland, NDI and DeckLink devices, visible
media, physical audio, long-running use and clean-PC installation require
separate acceptance. The beta.2 download record below remains historical.

## VTR-PON 3.0.0-beta.2 — released 2026-10-25

- Move Windows sources to `3/windows`, alongside the Mac source in `3/mac`.
- Add Roland switcher trial profiles, including VR-50HD MK II and VR-120HD LAN
  control, separate ATEM/Roland settings, operation checks and JSON reports.
  Email preparation leaves the final sending action to the user. Additional
  models require physical-device verification; trial support is not a claim
  that every model and operation has passed hardware acceptance.
- Recover VST3 responses completed before the deadline when the host resumes
  late, and defer bridge resource cleanup away from audio processing.
- Classify PDF read-access failures correctly and report failed cleanup after
  cancelled document conversion, including the remaining output directory.
- Fix the MIDI test's source-path dependency and include its Roland profile
  sources so it builds after the directory move.

The installer and ZIP are available from the
[official Windows download page](https://pondashi.com/vtr-pon/download/windows/).
Their SHA-256 values and corresponding source commit are recorded in the
[distribution record](release/distribution-3.0.0-beta.2.json). The Windows update
catalog now points to beta.2. Package generation and automated checks do not
establish clean-PC installation, physical audio or hardware acceptance.

## VTR-PON 3.0.0-beta.1

Initial Windows 11 x64 beta.

- Prepare video, audio, timed stills, PDF, PowerPoint, UVC video, and test
  patterns in a playlist; check and adjust items in EDIT before ON AIR.
- Send items to ON AIR with cut or crossfade transitions, DSK, and fade to
  black. Use PFL, BGM, the return monitor, and Roland V-8HD control.
- Save and restore playlists and settings. The installer and ZIP editions are
  available from the [official Windows download page](https://pondashi.com/vtr-pon/download/windows/).

Native PowerPoint audio plays directly through Windows and is outside the
VTR-PON ITEM, MASTER, MUTE, and FTB controls. Virtual camera output carries
video only. Check both paths with your actual equipment before use. VTR-PON2
settings and playlists cannot be migrated. Alongside this first beta, ATEM,
Network Video (NDI®), VST3, and DeckLink **0.3.0** packages are distributed
separately for VTR-PON 3.0.0-beta.1. They are not bundled with the application.
See the [VTR-PON3 add-on guide](https://pondashi.com/vtr-pon/addon/), check each
package's requirements and SHA-256, and install it through **Settings → Add-ons**.
Read and accept its conditions and notices, then exit and restart VTR-PON as
directed. DeckLink use also requires the official
[Blackmagic Desktop Video](https://www.blackmagicdesign.com/developer/products/capture-and-playback/sdk-and-software)
Windows x64 drivers and API runtime (API 16.0 or newer for the current add-on).
The DeckLink SDK is needed only for add-on development.

See the [installation guide](INSTALL.ja.md) and [report issues](https://github.com/pondashicom/vtr-pon/issues).
