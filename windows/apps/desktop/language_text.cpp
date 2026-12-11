#include "language_text.h"
#include "runtime_text.h"

#include <QtTranslation>

#include <array>

namespace {

constexpr auto kUiTextIds = std::to_array<const char *>({
    //% "ON AIR — Composite (with background)"
    QT_TRID_NOOP("output.on_air_composite"),
    //% "ON AIR — Fill"
    QT_TRID_NOOP("output.on_air_fill"),
    //% "ON AIR — Key"
    QT_TRID_NOOP("output.on_air_key"),
    //% "ON AIR — Alpha"
    QT_TRID_NOOP("output.on_air_alpha"),

    //% "Roland Integration"
    QT_TRID_NOOP("settings.category.roland"),
    //% "Connect VidDeck to a Roland switcher. Select your model and configure its connection. Only one switcher integration can be enabled at a time."
    QT_TRID_NOOP("settings.switcher.roland.description"),
    //% "Show attachment folder"
    QT_TRID_NOOP("switcher.check.folder"),
    //% "Could not open the folder. The report is saved at: %1"
    QT_TRID_NOOP("switcher.check.folder_failed"),
    //% "Reconnect"
    QT_TRID_NOOP("switcher.check.retry"),
    //% "Network password (%1 characters)"
    QT_TRID_NOOP("switcher.trial.password"),
    //% "COM port"
    QT_TRID_NOOP("switcher.trial.serial_port"),
    //% "Baud rate (8N1)"
    QT_TRID_NOOP("switcher.trial.baud_rate"),
    //% "MIDI SysEx device ID (hexadecimal)"
    QT_TRID_NOOP("switcher.trial.device_id"),
    //% "Trial support; physical hardware verification is pending. Record results using Operation Check."
    QT_TRID_NOOP("switcher.trial.unverified"),
    //% " — trial"
    QT_TRID_NOOP("switcher.trial.suffix"),
    //% "Set the switcher to PGM/PST mode. For V-1HD, set MIDI Rx SOURCE to USB and match the SysEx device ID to MIDI DEVICE ID (device ID minus one). For V-1SDI, assign OUTPUT FADER to VIDEO, V & A, or BLACK / A."
    QT_TRID_NOOP("switcher.trial.pgm_mode"),
    //% "Set PANEL OPERATION to PGM/PST. Source numbers refer to INPUT 1–8 after the switcher’s input assignments."
    QT_TRID_NOOP("switcher.trial.v8_pgm_mode"),
    //% "LAN FTB requires firmware %1 or later and Output Fade set to Black."
    QT_TRID_NOOP("switcher.trial.fade_firmware"),
    //% "Enable RS-232 on the switcher. Select the COM port of the RS-232 or USB–RS-232 adapter and match the baud rate. Use a crossover cable. For FTB, assign the left side of OUTPUT FADE to black."
    QT_TRID_NOOP("switcher.trial.serial_help"),
    //% "Use firmware 3.00 or later, LAN port 8023 and the four-character network password. For FTB, set Output Fade Mode to Fade to Background and set its background color to black. Source numbers refer to XPT 1–8."
    QT_TRID_NOOP("switcher.trial.v600_help"),
    //% "Use TCP port 8023 and the four-character network password. For FTB, set Output Fade Assign > Video Fade to Black and use firmware 2.10 or later (LAN/RS-232 Basic Control Commands)."
    QT_TRID_NOOP("switcher.trial.vr120_help"),
    //% "Switcher-to-ON AIR is unavailable in this trial because the input-status response format is not established by the reference used."
    QT_TRID_NOOP("switcher.trial.no_receive"),
    //% "FTB following is unavailable in this trial: the reference does not establish a command that sets the active fade state. Panel-lock settings are not used as fade commands."
    QT_TRID_NOOP("switcher.trial.no_fade"),
    //% "Operation Check"
    QT_TRID_NOOP("switcher.check.title"),
    //% "Enable the links you want to test in Roland Integration before starting. Start Recording reconnects to capture the handshake; it does not select an input or change FTB.\n1. Confirm the connection.\n2. Take a clip ON AIR in the normal controller and check the switcher input.\n3. Switch from another input to the configured input on the switcher and check ON AIR.\n4. Turn FTB on and off in the normal controller and check the output.\n5. Disconnect and reconnect, then check recovery and that old operations are not replayed.\nRecord what you observed for each item. Protocol responses are recorded separately. Stop recording, review the report, then select Save report to save it as a JSON file. Network passwords, IP addresses and media paths are excluded from the report."
    QT_TRID_NOOP("switcher.check.instructions"),
    //% "Switcher firmware (as displayed on the device)"
    QT_TRID_NOOP("switcher.check.firmware"),
    //% "Connection"
    QT_TRID_NOOP("switcher.check.connection"),
    //% "ON AIR → switcher input"
    QT_TRID_NOOP("switcher.check.send"),
    //% "Switcher input → ON AIR"
    QT_TRID_NOOP("switcher.check.receive"),
    //% "FTB ON and OFF"
    QT_TRID_NOOP("switcher.check.fade"),
    //% "Disconnect and reconnect"
    QT_TRID_NOOP("switcher.check.reconnect"),
    //% "Not tested"
    QT_TRID_NOOP("switcher.check.not_tested"),
    //% "Worked"
    QT_TRID_NOOP("switcher.check.worked"),
    //% "Did not work"
    QT_TRID_NOOP("switcher.check.failed"),
    //% "Outside this trial"
    QT_TRID_NOOP("switcher.check.unavailable"),
    //% "Observed behavior / steps / frequency"
    QT_TRID_NOOP("switcher.check.comment"),
    //% "Report contents (protocol events and operator results)"
    QT_TRID_NOOP("switcher.check.preview"),
    //% "Start recording (reconnect)"
    QT_TRID_NOOP("switcher.check.start"),
    //% "Stop recording"
    QT_TRID_NOOP("switcher.check.stop"),
    //% "Save report"
    QT_TRID_NOOP("switcher.check.save"),
    //% "Close"
    QT_TRID_NOOP("switcher.check.close"),
    //% "Recording switcher events"
    QT_TRID_NOOP("switcher.check.recording"),
    //% "Recording stopped / ready to start"
    QT_TRID_NOOP("switcher.check.stopped"),
    //% "Enable Roland switcher control in Settings first."
    QT_TRID_NOOP("switcher.check.enable_first"),
    //% "Saved: %1\nAttach this JSON file when reporting the results to the author."
    QT_TRID_NOOP("switcher.check.saved"),
    //% "Could not save the report: %1"
    QT_TRID_NOOP("switcher.check.save_failed"),
    //% "MIDI Control"
    QT_TRID_NOOP("midi.title"),
    //% "Select an input, select an action, then click MIDI Learn and operate your controller. Save to apply. MIDI actions are suspended while Settings or another modal dialog is open. Volume uses absolute or relative CC; Pickup waits for the hardware to reach the on-screen value. CC 0 is silence and CC 127 is +6 dB by default, following the on-screen fader scale."
    QT_TRID_NOOP("midi.description"),
    //% "Enable MIDI control"
    QT_TRID_NOOP("midi.enable"),
    //% "MIDI input"
    QT_TRID_NOOP("midi.device"),
    //% "Refresh"
    QT_TRID_NOOP("midi.refresh"),
    //% "MIDI Learn"
    QT_TRID_NOOP("midi.learn"),
    //% "Clear assignment"
    QT_TRID_NOOP("midi.remove"),
    //% "Unassigned"
    QT_TRID_NOOP("midi.unassigned"),
    //% "Select a MIDI input"
    QT_TRID_NOOP("midi.select_device"),
    //% "Saved input (unavailable): %1"
    QT_TRID_NOOP("midi.saved_device"),
    //% "MIDI control is disabled."
    QT_TRID_NOOP("midi.disabled"),
    //% "MIDI input connected."
    QT_TRID_NOOP("midi.connected"),
    //% "Searching for MIDI input devices..."
    QT_TRID_NOOP("midi.searching"),
    //% "MIDI input disconnected. Waiting for reconnection."
    QT_TRID_NOOP("midi.disconnected"),
    //% "Could not open MIDI input: %1"
    QT_TRID_NOOP("midi.open_failed"),
    //% "MIDI input is supported on Windows."
    QT_TRID_NOOP("midi.unsupported"),
    //% "MIDI input overflow. The pending input was discarded."
    QT_TRID_NOOP("midi.overflow"),
    //% "Received: %1 / Ch %2 / #%3 / Value %4"
    QT_TRID_NOOP("midi.received"),
    //% "Waiting for MIDI input."
    QT_TRID_NOOP("midi.waiting"),
    //% "Operate the button, knob or fader to assign."
    QT_TRID_NOOP("midi.learning"),
    //% "Press the button to detect a Note input. For a CC button, select CC before MIDI Learn."
    QT_TRID_NOOP("midi.learning_note"),
    //% "Input detected. Save to apply."
    QT_TRID_NOOP("midi.learned"),
    //% "MIDI input reassigned from %1 to %2. Save to apply."
    QT_TRID_NOOP("midi.reassigned"),
    //% "The same MIDI input is assigned to multiple actions. Not saved: %1"
    QT_TRID_NOOP("midi.duplicate"),
    //% "A volume fader requires a CC message."
    QT_TRID_NOOP("midi.cc_required"),
    //% "Assignment changed. Save to apply."
    QT_TRID_NOOP("midi.pending"),
    //% "MIDI settings saved. Control resumes when Settings closes."
    QT_TRID_NOOP("midi.saved"),
    //% "Duplicate or invalid assignment. Not saved: %1"
    QT_TRID_NOOP("midi.conflict"),
    //% "MIDI assignment"
    QT_TRID_NOOP("midi.assignment"),
    //% "MIDI message type"
    QT_TRID_NOOP("midi.type"),
    //% "MIDI channel"
    QT_TRID_NOOP("midi.channel"),
    //% "Note / CC number"
    QT_TRID_NOOP("midi.number"),
    //% "CC mode"
    QT_TRID_NOOP("midi.cc_mode"),
    //% "Absolute (0–127)"
    QT_TRID_NOOP("midi.mode.absolute"),
    //% "Relative: Twos Complement (1 / 127)"
    QT_TRID_NOOP("midi.mode.twos-complement"),
    //% "Relative: Binary Offset (65 / 63)"
    QT_TRID_NOOP("midi.mode.binary-offset"),
    //% "Relative: Signed Bit (1 / 65)"
    QT_TRID_NOOP("midi.mode.signed-bit"),
    //% "Relative: Signed Bit 2 (65 / 1)"
    QT_TRID_NOOP("midi.mode.signed-bit-2"),
    //% "Pickup"
    QT_TRID_NOOP("midi.pickup"),
    //% "When enabled, volume waits until the physical control reaches the on-screen fader position. Leave off for immediate control."
    QT_TRID_NOOP("midi.pickup.help"),
    //% "Reverse"
    QT_TRID_NOOP("midi.reverse"),
    //% "Volume range"
    QT_TRID_NOOP("midi.range"),
    //% "Minimum volume"
    QT_TRID_NOOP("midi.minimum"),
    //% "Maximum volume"
    QT_TRID_NOOP("midi.maximum"),
    //% "MASTER volume"
    QT_TRID_NOOP("midi.SetMasterVolume"),
    //% "ON AIR clip volume"
    QT_TRID_NOOP("midi.SetItemVolume"),
    //% "Nominal volume (EDIT)"
    QT_TRID_NOOP("midi.SetEditVolume"),
    //% "Select the clip above"
    QT_TRID_NOOP("midi.SelectPreviousItem"),
    //% "Select the clip below"
    QT_TRID_NOOP("midi.SelectNextItem"),
    //% "Delete the selected clip"
    QT_TRID_NOOP("midi.RemoveSelectedItem"),
    //% "Open Settings"
    QT_TRID_NOOP("midi.OpenSettings"),
    //% "Increase ON AIR clip volume by 1 dB"
    QT_TRID_NOOP("midi.IncreaseItemVolume"),
    //% "Decrease ON AIR clip volume by 1 dB"
    QT_TRID_NOOP("midi.DecreaseItemVolume"),
    //% "Increase master volume by 1 dB"
    QT_TRID_NOOP("midi.IncreaseMasterVolume"),
    //% "Decrease master volume by 1 dB"
    QT_TRID_NOOP("midi.DecreaseMasterVolume"),
    //% "Browse…"
    QT_TRID_NOOP("settings.files.browse"),

    //% "Add-ons"
    QT_TRID_NOOP("settings.addons.title"),
    //% "Install and remove add-ons for this VidDeck copy. Changes are applied after VidDeck exits; your feature settings are kept. Vendor runtimes are installed separately."
    QT_TRID_NOOP("settings.addons.description"),
    //% "NDI video and audio output"
    QT_TRID_NOOP("settings.addons.ndi"),
    //% "Check again"
    QT_TRID_NOOP("settings.addons.refresh"),
    //% "Checking the included add-ons…"
    QT_TRID_NOOP("settings.addons.checking"),
    //% "The add-ons included with VidDeck can be installed with each Install button."
    QT_TRID_NOOP("settings.addons.catalog_ready"),
    //% "No add-on packages are included with this VidDeck. Use Install from package… to install one."
    QT_TRID_NOOP("settings.addons.catalog_unavailable"),
    //% "Not installed"
    QT_TRID_NOOP("settings.addons.not_installed"),
    //% "Installed version %1"
    QT_TRID_NOOP("settings.addons.installed"),
    //% "Included version %1"
    QT_TRID_NOOP("settings.addons.available"),
    //% "Manually installed files are present. The version is unknown; only known add-on files can be removed."
    QT_TRID_NOOP("settings.addons.manual"),
    //% "Version %1 was installed, but its files are missing (an earlier VidDeck update removed them). Install it again."
    QT_TRID_NOOP("settings.addons.files_missing"),
    //% "Waiting for VidDeck to exit"
    QT_TRID_NOOP("settings.addons.waiting"),
    //% "Clip %1 (keypad Enter: standby)"
    QT_TRID_NOOP("numpad_entry.number"),
    //% "Clip %1 is on standby"
    QT_TRID_NOOP("numpad_entry.selected"),
    //% "Clip %1 is not in this playlist"
    QT_TRID_NOOP("numpad_entry.not_found"),
    //% "Install"
    QT_TRID_NOOP("settings.addons.install"),
    //% "Update"
    QT_TRID_NOOP("settings.addons.update"),
    //% "Uninstall"
    QT_TRID_NOOP("settings.addons.uninstall"),
    //% "Uninstall %1 after VidDeck exits? Its feature settings will stay."
    QT_TRID_NOOP("settings.addons.confirm_uninstall"),
    //% "Remove the manually installed %1 add-on after VidDeck exits? Only known add-on files will be removed. Other files and feature settings will stay."
    QT_TRID_NOOP("settings.addons.confirm_manual_uninstall"),
    //% "Install from package…"
    QT_TRID_NOOP("settings.addons.local"),
    //% "Preparing %1…"
    QT_TRID_NOOP("settings.addons.downloading"),
    //% "The add-on operation is ready and will take effect after restarting VidDeck."
    QT_TRID_NOOP("settings.addons.pending"),
    //% "Restart VidDeck"
    QT_TRID_NOOP("settings.addons.restart_title"),
    //% "VidDeck must restart to enable the add-on.\nRestart now?"
    QT_TRID_NOOP("settings.addons.restart_question"),
    //% "Could not complete the add-on restart: %1"
    QT_TRID_NOOP("settings.addons.restart_failed"),
    //% "Could not prepare the add-on operation: %1"
    QT_TRID_NOOP("settings.addons.operation_failed"),
    //% "Last operation failed: %1"
    QT_TRID_NOOP("settings.addons.last_error"),
    //% "VidDeck will start automatically after the add-on operation finishes. Close this notice and wait."
    QT_TRID_NOOP("settings.addons.startup_resuming"),
    //% "Add-on license agreement"
    QT_TRID_NOOP("settings.addons.agreement_title"),
    //% "Review the documents for %1, version %2. Installation is prepared only after you agree to the agreement documents."
    QT_TRID_NOOP("settings.addons.agreement_intro"),
    //% "Agreement: "
    QT_TRID_NOOP("settings.addons.agreement_tab"),
    //% "Notice: "
    QT_TRID_NOOP("settings.addons.notice_tab"),
    //% "I have read and agree to the agreement documents shown above."
    QT_TRID_NOOP("settings.addons.agreement_check"),
    //% "Agree and install"
    QT_TRID_NOOP("settings.addons.agreement_accept"),
    //% "This package has no supported agreement document. Ask for a new package."
    QT_TRID_NOOP("settings.addons.agreement_missing"),

    //% "Checking %1..."
    QT_TRID_NOOP("addons.runtime.checking"),
    //% "%1 is available."
    QT_TRID_NOOP("addons.runtime.ready"),
    //% "The add-on is installed, but %1 was not found. Install it from the official download and restart VidDeck."
    QT_TRID_NOOP("addons.runtime.missing"),
    //% "%1 could not be loaded. Check the supported version and its dependencies, then restart VidDeck."
    QT_TRID_NOOP("addons.runtime.incompatible"),
    //% "Could not check %1. See the details or try again."
    QT_TRID_NOOP("addons.runtime.error"),
    //% "Checking %1 timed out. You can continue using VidDeck and try again."
    QT_TRID_NOOP("addons.runtime.timeout"),
    //% "The add-on for %1 is not installed."
    QT_TRID_NOOP("addons.runtime.addon_missing"),
    //% "The add-on for %1 could not be loaded. Check the add-on version and installation."
    QT_TRID_NOOP("addons.runtime.addon_error"),
    //% "Runtime diagnostics for %1 are unavailable. Check that VidDeck and the add-on are up to date and correctly installed."
    QT_TRID_NOOP("addons.runtime.check_unavailable"),
    //% "Open official download"
    QT_TRID_NOOP("addons.runtime.download"),
    //% "Check again"
    QT_TRID_NOOP("addons.runtime.retry"),
    //% "Could not open the browser. Open this URL manually:"
    QT_TRID_NOOP("addons.runtime.browser_failed"),
    //% "Select the ON AIR outputs to send over NDI. Each is sent as a separate source."
    QT_TRID_NOOP("network_video.description"),
    //% "Output video"
    QT_TRID_NOOP("network_video.outputs"),
    //% "Advanced settings"
    QT_TRID_NOOP("network_video.details"),
    //% "Fill format"
    QT_TRID_NOOP("network_video.fill_format"),
    //% "FTB fades Fill/Key and Alpha outputs to transparency. Only Composite includes the player background. Audio is included in every output except Key; select one audio source at the receiver."
    QT_TRID_NOOP("network_video.alpha_help"),
    //% "No output video is selected."
    QT_TRID_NOOP("network_video.no_outputs"),
    //% "Error:"
    QT_TRID_NOOP("network_video.output_error"),
    //% "Enable NDI output"
    QT_TRID_NOOP("network_video.enable_output"),
    //% "Source name"
    QT_TRID_NOOP("network_video.source_name"),
    //% "NDI output is running."
    QT_TRID_NOOP("network_video.output_running"),
    //% "Starting NDI output..."
    QT_TRID_NOOP("network_video.output_starting"),
    //% "NDI output is disabled."
    QT_TRID_NOOP("network_video.output_disabled"),
    //% "Nominal audio delay"
    QT_TRID_NOOP("audio.delay.nominal"),
    //% "On-air clip audio delay"
    QT_TRID_NOOP("audio.delay.item"),
    //% "Master audio delay"
    QT_TRID_NOOP("audio.delay.master"),
    //% "0 = OFF; 1-6 frames at 30 fps (33.33-200 ms). Changing the value clears buffered audio. Stop/seek discards the delayed tail."
    QT_TRID_NOOP("audio.delay.tooltip"),
    //% "%1: increase"
    QT_TRID_NOOP("operator_timer.increase"),
    //% "%1: decrease"
    QT_TRID_NOOP("operator_timer.decrease"),
    //% "Roland switcher"
    QT_TRID_NOOP("settings.group.roland"),
    //% "NDI"
    QT_TRID_NOOP("settings.group.ndi"),
    //% "Time"
    QT_TRID_NOOP("settings.time.title"),
    //% "Language & Time"
    QT_TRID_NOOP("settings.category.time_language"),
    //% "Choose the language used by VidDeck and configure time displays. Changes are saved automatically."
    QT_TRID_NOOP("settings.time_language.description"),
    //% "Time zone"
    QT_TRID_NOOP("settings.time.zone"),
    //% "System time zone"
    QT_TRID_NOOP("settings.time.system"),
    //% "Synchronize time"
    QT_TRID_NOOP("settings.time.sync"),
    //% "Default remaining timer"
    QT_TRID_NOOP("settings.time.remaining"),
    //% "Single clip"
    QT_TRID_NOOP("settings.time.item"),
    //% "Total"
    QT_TRID_NOOP("settings.time.total"),
    //% "Current time font"
    QT_TRID_NOOP("settings.time.font"),
    //% "Current time font size"
    QT_TRID_NOOP("settings.time.size"),
    //% "Synchronizing time..."
    QT_TRID_NOOP("settings.time.syncing"),
    //% "Could not save time settings."
    QT_TRID_NOOP("settings.time.save_failed"),

    //% "Rendering GPU"
    QT_TRID_NOOP("settings.gpu.device"),
    //% "Automatic (ON AIR display GPU)"
    QT_TRID_NOOP("settings.gpu.auto"),
    //% "Saved GPU is unavailable (automatic fallback)"
    QT_TRID_NOOP("settings.gpu.missing_choice"),
    //% "Use software video decoding"
    QT_TRID_NOOP("settings.gpu.software"),
    //% "Give playout priority over other applications (CPU, GPU, memory)"
    QT_TRID_NOOP("settings.gpu.prioritize"),
    //% "Recommended on a dedicated playout PC. VidDeck runs at high CPU and GPU priority, is not slowed down in the background and keeps its memory from being paged out. Applies at once. Now: %1"
    QT_TRID_NOOP("settings.gpu.prioritize_note"),
    //% "Current GPU: %1\nVideo decoding: %2"
    QT_TRID_NOOP("settings.gpu.current"),
    //% "Software (GPU rendering remains enabled)"
    QT_TRID_NOOP("settings.gpu.mode_software"),
    //% "D3D11 on the selected GPU; software fallback for unsupported codecs"
    QT_TRID_NOOP("settings.gpu.mode_hardware"),
    //% "GPU output has not started."
    QT_TRID_NOOP("settings.gpu.not_started"),
    //% "The saved GPU was unavailable at startup. The ON AIR display GPU is in use."
    QT_TRID_NOOP("settings.gpu.fallback"),
    //% "Changes are saved immediately and take effect after restarting VidDeck. Playback is not interrupted. Automatic follows the ON AIR display at startup."
    QT_TRID_NOOP("settings.gpu.restart_note"),
    //% "Saved. Restart VidDeck to apply the GPU and decoding settings. Current playback keeps its existing settings."
    QT_TRID_NOOP("settings.gpu.restart_pending"),
    //% "Could not save the GPU settings."
    QT_TRID_NOOP("settings.gpu.save_failed"),
    //% "Add Files..."
    QT_TRID_NOOP("test_patterns.add"),
    //% "Remove from List"
    QT_TRID_NOOP("test_patterns.remove"),
    //% "Move Up"
    QT_TRID_NOOP("test_patterns.up"),
    //% "Move Down"
    QT_TRID_NOOP("test_patterns.down"),
    //% "Restore Bundled Items"
    QT_TRID_NOOP("test_patterns.restore"),
    //% "File names appear in the Test Pattern menu in this order. Changes are saved immediately. Files are registered by path; keep them in place. Removing an entry does not delete its file or existing playlist clips."
    QT_TRID_NOOP("test_patterns.description"),
    //% "Could not save the test pattern list."
    QT_TRID_NOOP("test_patterns.save_failed"),
    //% "Could not register: %1"
    QT_TRID_NOOP("test_patterns.rejected"),
    //% "No test patterns registered"
    QT_TRID_NOOP("test_patterns.empty"),
    //% "Media (*.mp4 *.mov *.mkv *.webm *.avi *.mxf *.m4v *.mpg *.mpeg *.ts *.png *.jpg *.jpeg *.wav *.mp3 *.flac *.aac *.m4a *.ogg *.aif *.aiff)"
    QT_TRID_NOOP("test_patterns.filter"),
    //% "Test Pattern"
    QT_TRID_NOOP("menu.tools.test_pattern"),
    //% "On Air"
    QT_TRID_NOOP("menu.on_air"),
    //% "On Air"
    QT_TRID_NOOP("menu.on_air.TakeOnAir"),
    //% "Off Air"
    QT_TRID_NOOP("menu.on_air.OffAir"),
    //% "FTB"
    QT_TRID_NOOP("menu.on_air.ToggleFtb"),
    //% "Play / Pause"
    QT_TRID_NOOP("menu.on_air.ToggleOnAirPlayback"),
    //% "Main Audio Fade In"
    QT_TRID_NOOP("menu.on_air.MasterFadeIn"),
    //% "Main Audio Fade Out"
    QT_TRID_NOOP("menu.on_air.MasterFadeOut"),
    //% "CLIP Audio Fade In"
    QT_TRID_NOOP("menu.on_air.ItemFadeIn"),
    //% "CLIP Audio Fade Out"
    QT_TRID_NOOP("menu.on_air.ItemFadeOut"),
    //% "Toggle DSK"
    QT_TRID_NOOP("menu.on_air.ToggleDsk"),
    //% "Edit"
    QT_TRID_NOOP("menu.edit"),
    //% "Toggle Start Mode: PAUSE / PLAY"
    QT_TRID_NOOP("settings.shortcuts.EditToggleStartMode"),
    //% "End Mode: Stop"
    QT_TRID_NOOP("settings.shortcuts.EditEndStop"),
    //% "End Mode: Pause"
    QT_TRID_NOOP("settings.shortcuts.EditEndPause"),
    //% "End Mode: Repeat"
    QT_TRID_NOOP("settings.shortcuts.EditEndRepeat"),
    //% "End Mode: Next"
    QT_TRID_NOOP("settings.shortcuts.EditEndNext"),
    //% "End Mode: Toggle Fade Out"
    QT_TRID_NOOP("settings.shortcuts.EditToggleFadeOut"),
    //% "Reset Edit Area"
    QT_TRID_NOOP("settings.shortcuts.EditReset"),
    //% "Set IN Point"
    QT_TRID_NOOP("settings.shortcuts.EditSetIn"),
    //% "Set OUT Point"
    QT_TRID_NOOP("settings.shortcuts.EditSetOut"),
    QT_TRID_NOOP("settings.shortcuts.NextOutputDisplay"),
    //% "EDIT: Toggle PFL"
    QT_TRID_NOOP("settings.shortcuts.TogglePfl"),
    //% "Playlist: Delete Playlist"
    QT_TRID_NOOP("settings.shortcuts.PlaylistDelete"),
    //% "EDIT: Open Nominal EQ"
    QT_TRID_NOOP("settings.shortcuts.OpenNominalEq"),
    //% "ON AIR: Open Clip EQ"
    QT_TRID_NOOP("settings.shortcuts.OpenItemEq"),
    //% "ON AIR: Open Master EQ"
    QT_TRID_NOOP("settings.shortcuts.OpenMasterEq"),
    //% "Press a key"
    QT_TRID_NOOP("settings.shortcuts.placeholder"),
    //% "Shortcut Keys"
    QT_TRID_NOOP("settings.category.shortcuts"),
    //% "Assign up to two keys per action. Clear both to disable. Save to apply. Shortcuts are suppressed during text/IME input. Ctrl+Alt+S and Ctrl/Shift+Up/Down are reserved."
    QT_TRID_NOOP("settings.shortcuts.description"),
    //% "Action"
    QT_TRID_NOOP("settings.shortcuts.action"),
    //% "Key 1"
    QT_TRID_NOOP("settings.shortcuts.key1"),
    //% "Key 2"
    QT_TRID_NOOP("settings.shortcuts.key2"),
    //% "Save and Apply"
    QT_TRID_NOOP("settings.shortcuts.save"),
    //% "Restore Defaults"
    QT_TRID_NOOP("settings.shortcuts.defaults"),
    //% "Defaults loaded. Save to apply."
    QT_TRID_NOOP("settings.shortcuts.pending"),
    //% "Duplicate, reserved or invalid key. Not saved: %1"
    QT_TRID_NOOP("settings.shortcuts.conflict"),
    //% "Shortcuts saved and applied."
    QT_TRID_NOOP("settings.shortcuts.saved"),
    //% "Add Files"
    QT_TRID_NOOP("settings.shortcuts.AddFile"),
    //% "Exit"
    QT_TRID_NOOP("settings.shortcuts.Exit"),
    //% "ON AIR selected clip"
    QT_TRID_NOOP("settings.shortcuts.TakeOnAir"),
    //% "ON AIR Play / Pause"
    QT_TRID_NOOP("settings.shortcuts.ToggleOnAirPlayback"),
    //% "Load selected clip in EDIT"
    QT_TRID_NOOP("settings.shortcuts.LoadEdit"),
    //% "Copy Start / End Mode"
    QT_TRID_NOOP("settings.shortcuts.CopyItemState"),
    //% "Paste Start / End Mode"
    QT_TRID_NOOP("settings.shortcuts.PasteItemState"),
    //% "Toggle FTB"
    QT_TRID_NOOP("settings.shortcuts.ToggleFtb"),
    //% "Toggle DSK"
    QT_TRID_NOOP("settings.shortcuts.ToggleDsk"),
    //% "OFF AIR"
    QT_TRID_NOOP("settings.shortcuts.OffAir"),
    //% "MASTER Fade In"
    QT_TRID_NOOP("settings.shortcuts.MasterFadeIn"),
    //% "MASTER Fade Out"
    QT_TRID_NOOP("settings.shortcuts.MasterFadeOut"),
    //% "CLIP Fade In"
    QT_TRID_NOOP("settings.shortcuts.ItemFadeIn"),
    //% "CLIP Fade Out"
    QT_TRID_NOOP("settings.shortcuts.ItemFadeOut"),
    //% "Playlist: Play List Once"
    QT_TRID_NOOP("settings.shortcuts.PlaylistPlayOnce"),
    //% "Playlist: Repeat All"
    QT_TRID_NOOP("settings.shortcuts.PlaylistRepeatAll"),
    //% "Playlist: Shuffle"
    QT_TRID_NOOP("settings.shortcuts.PlaylistShuffle"),
    //% "Playlist: Clear Playlist"
    QT_TRID_NOOP("settings.shortcuts.PlaylistClear"),
    //% "Playlist: Undo Bulk Operation"
    QT_TRID_NOOP("settings.shortcuts.PlaylistUndo"),
    //% "Select clip %1"
    QT_TRID_NOOP("settings.shortcuts.SelectItem"),
    //% "Activate playlist %1"
    QT_TRID_NOOP("settings.shortcuts.ActivatePlaylist"),
    //% "Updated about once per second. PC: system-wide. VidDeck: main process only, excluding helper processes. CPU: percentage of total CPU capacity. GPU: busiest engine for each scope. RAM: physical memory usage / total RAM. VRAM: local dedicated memory usage / total dedicated capacity across GPUs. PC warnings turn red at 90% and clear below 85%. --%: unavailable."
    QT_TRID_NOOP("system_load.description"),
    //% "Each value: whole PC / VidDeck %1 main process. DISK shows the whole PC; VidDeck's read and write rate is in its tooltip."
    QT_TRID_NOOP("system_load.pair_note"),
    //% "DISK: active time of the busiest physical disk (as in Task Manager). Near 100% the disk cannot keep up and playback may stutter."
    QT_TRID_NOOP("system_load.disk_tooltip"),
    //% "DISK: VidDeck's own read + write rate (files and devices)."
    QT_TRID_NOOP("system_load.process_disk_tooltip"),
    //% "Ceiling %1 dBFS"
    QT_TRID_NOOP("program.limit.ceiling"),
    //% "Audio clip limit: ON (ceiling %1 dBFS). The master output never goes above the ceiling; the button lights amber while it limits. Right-click to change the ceiling."
    QT_TRID_NOOP("program.limit.tooltip_on"),
    //% "Audio clip limit: OFF (ceiling %1 dBFS). Click to turn it on; right-click to change the ceiling."
    QT_TRID_NOOP("program.limit.tooltip_off"),
    //% "CLIP mute"
    QT_TRID_NOOP("program.item_mute.accessible"),
    //% "Mutes the ON AIR clip (the CLIP fader stays where it is). The master is not affected."
    QT_TRID_NOOP("program.item_mute.tooltip"),
    //% "OUT %1 fps"
    QT_TRID_NOOP("system_load.fullscreen"),
    //% "Updated about once per second. FPS: frames submitted to fullscreen output, including repeated frames. Resolution: output video dimensions in pixels. --: unavailable or waiting for measurement."
    QT_TRID_NOOP("system_load.fullscreen_description"),
    //% "PV %1 fps"
    QT_TRID_NOOP("system_load.preview"),
    //% "Frames per second the ON AIR preview monitor is showing (15 in the single view, 10 in the 4-split view; lower under load). --: not ON AIR."
    QT_TRID_NOOP("system_load.preview_description"),
    //% "PC"
    QT_TRID_NOOP("system_load.pc"),
    //% "PC High load"
    QT_TRID_NOOP("system_load.pc_warning"),
    //% "Playlist"
    QT_TRID_NOOP("menu.playlist"),
    //% "App clock synchronized."
    QT_TRID_NOOP("clock.sync.succeeded"),
    //% "Clock sync failed. Keeping the last synchronized time."
    QT_TRID_NOOP("clock.sync.failed_keep_time"),
    //% "Clock sync failed. Using the local computer time."
    QT_TRID_NOOP("clock.sync.failed_local_time"),
    //% "Show Log"
    QT_TRID_NOOP("logs.show"),
    //% "Debug Mode"
    QT_TRID_NOOP("logs.debug"),
    //% "Search logs"
    QT_TRID_NOOP("logs.search"),
    //% "All"
    QT_TRID_NOOP("logs.all"),
    //% "Warnings / Errors"
    QT_TRID_NOOP("logs.warnings"),
    //% "Live update"
    QT_TRID_NOOP("logs.follow"),
    //% "Save Displayed Log"
    QT_TRID_NOOP("logs.save"),
    //% "Open Log Folder"
    QT_TRID_NOOP("logs.folder"),
    //% "Latest 2,000 records shown. Automatic logs: %1 (10 MB × 10 files)."
    QT_TRID_NOOP("logs.retention"),
    //% "Log save/open failed: %1"
    QT_TRID_NOOP("logs.failed"),
    //% "Saved: %1"
    QT_TRID_NOOP("logs.saved"),

    //% "Use this color for FTB / fade-out"
    //% "Fade to the selected background color on FTB / fade-out"
    //% "Choose Color"
    QT_TRID_NOOP("settings.background.picker"),
    //% "Other Color…"
    QT_TRID_NOOP("settings.background.other"),
    //% "White"
    QT_TRID_NOOP("settings.background.white"),
    //% "Blue"
    QT_TRID_NOOP("settings.background.blue"),
    //% "Digital Green"
    QT_TRID_NOOP("settings.background.green"),
    //% "Black"
    QT_TRID_NOOP("settings.background.black"),
    //% "Background Color"
    QT_TRID_NOOP("settings.background.color"),
    //% "Player Background Color"
    QT_TRID_NOOP("settings.category.player_background"),
    //% "Video Output"
    QT_TRID_NOOP("settings.category.video_output"),
    //% "Control the ON AIR and Controller windows and fullscreen output resolution. Always on Top requires separate displays for ON AIR and Controller."
    QT_TRID_NOOP("settings.video_output.description"),
    //% "Maximum output resolution"
    QT_TRID_NOOP("settings.video_output.maximum_resolution"),
    //% "Changes are saved immediately and apply after restarting VidDeck. For 4K fullscreen, also set the output display to 3840 x 2160 in Windows. The ON AIR monitor resolution stays unchanged."
    QT_TRID_NOOP("settings.video_output.resolution_note"),
    //% "Current output: %1"
    QT_TRID_NOOP("settings.video_output.resolution_current"),
    //% "Current output: %1. Restart VidDeck to apply the saved resolution."
    QT_TRID_NOOP("settings.video_output.resolution_pending"),
    //% "Could not save the output resolution."
    QT_TRID_NOOP("settings.video_output.resolution_save_failed"),
    //% "Fullscreen aspect ratio"
    QT_TRID_NOOP("settings.video_output.scaling"),
    //% "Stretch to the display"
    QT_TRID_NOOP("settings.video_output.scaling_stretch"),
    //% "Keep 16:9 (black bars)"
    QT_TRID_NOOP("settings.video_output.scaling_fit"),
    //% "Applies immediately to the fullscreen ON AIR output when the display is not 16:9. Keep 16:9 adds black bars at the top and bottom or left and right. The ON AIR monitor and the NDI output are not affected."
    QT_TRID_NOOP("settings.video_output.scaling_note"),
    //% "Could not save the fullscreen aspect ratio."
    QT_TRID_NOOP("settings.video_output.scaling_save_failed"),
    //% "None (Controller only)"
    QT_TRID_NOOP("settings.video_output.display_none"),
    //% "Built-in display"
    QT_TRID_NOOP("display.builtin"),
    //% "Display %1"
    QT_TRID_NOOP("display.numbered"),
    //% "[Main]"
    QT_TRID_NOOP("display.main_marker"),

    //% "Save / Reset"
    QT_TRID_NOOP("settings.category.save_reset"),
    //% "Export Settings to File"
    QT_TRID_NOOP("settings.export.button"),
    //% "Restore Settings from File"
    QT_TRID_NOOP("settings.import.button"),

    //% "Export Settings"
    QT_TRID_NOOP("menu.file.export_settings"),
    //% "Import Settings"
    QT_TRID_NOOP("menu.file.import_settings"),
    //% "Save / Reset"
    QT_TRID_NOOP("settings.reset.title"),
    //% "Reset"
    QT_TRID_NOOP("settings.reset.button"),
    //% "Restore all Settings preferences to their initial values and save them."
    QT_TRID_NOOP("settings.reset.description"),
    //% "Settings have been reset."
    QT_TRID_NOOP("settings.reset.succeeded"),
    //% "Settings exported."
    QT_TRID_NOOP("settings.export.succeeded"),
    //% "Settings restored and saved."
    QT_TRID_NOOP("settings.import.succeeded"),
    //% "Could not save or restore settings. Check the file format and write permissions."
    QT_TRID_NOOP("settings.manage.failed"),
    //% "VidDeck Settings (*.json)"
    QT_TRID_NOOP("settings.manage.filter"),

    //% "Audio OUTPUT"
    QT_TRID_NOOP("settings.category.audio_output"),
    //% "Choose separate output devices for ON AIR and EDIT PFL."
    QT_TRID_NOOP("settings.output.description"),
    //% "ON AIR Output Device"
    QT_TRID_NOOP("settings.output.program_device"),
    //% "EDIT PFL Output Device"
    QT_TRID_NOOP("settings.output.pfl_device"),
    //% "System Default"
    QT_TRID_NOOP("settings.output.default"),
    //% "No Device"
    QT_TRID_NOOP("settings.output.none"),
    //% "Unavailable — %1"
    QT_TRID_NOOP("settings.output.unavailable"),
    //% "ON AIR OUTPUT DEVICE and PFL DEVICE are the same."
    QT_TRID_NOOP("settings.output.same_device"),
    //% "Current ON AIR output: %1"
    QT_TRID_NOOP("settings.output.current_program"),
    //% "Waiting until ON AIR is stopped."
    QT_TRID_NOOP("settings.output.pending"),
    //% "Applying ON AIR output device…"
    QT_TRID_NOOP("settings.output.applying"),
    //% "ON AIR output device applied."
    QT_TRID_NOOP("settings.output.applied"),
    //% "Could not apply the ON AIR output device. Select an available device and try again."
    QT_TRID_NOOP("settings.output.failed"),
    //% "Could not save the output device setting."
    QT_TRID_NOOP("settings.output.save_failed"),
    //% "Choose EDIT PFL Output Device in Settings."
    QT_TRID_NOOP("edit.pfl.no_device"),
    //% "PFL OFF — listen before nominal volume."
    QT_TRID_NOOP("edit.pfl.off"),
    //% "PFL ON — listening before nominal volume."
    QT_TRID_NOOP("edit.pfl.on"),
    //% "Opening the PFL output device…"
    QT_TRID_NOOP("edit.pfl.opening"),
    //% "PFL output is unavailable. Check the selected device, then turn PFL on again."
    QT_TRID_NOOP("edit.pfl.failed"),
    //% "The PFL output component could not be found."
    QT_TRID_NOOP("edit.pfl.helper_missing"),
    //% "Apply"
    QT_TRID_NOOP("common.apply"),
    //% "Close"
    QT_TRID_NOOP("common.close"),
    //% "Cancel"
    QT_TRID_NOOP("common.cancel"),
    //% "Add"
    QT_TRID_NOOP("common.add"),
    //% "Play"
    QT_TRID_NOOP("common.play"),
    //% "Pause"
    QT_TRID_NOOP("common.pause"),
    //% "Stop"
    QT_TRID_NOOP("common.stop"),
    //% "Repeat"
    QT_TRID_NOOP("common.repeat"),
    //% "Next"
    QT_TRID_NOOP("common.next"),
    //% "GOTO"
    QT_TRID_NOOP("common.goto"),
    //% "ON"
    QT_TRID_NOOP("common.on"),
    //% "OFF"
    QT_TRID_NOOP("common.off"),
    //% "VIDEO"
    QT_TRID_NOOP("media.video"),
    //% "AUDIO"
    QT_TRID_NOOP("media.audio"),
    //% "IMAGE"
    QT_TRID_NOOP("media.image"),
    //% "MEDIA"
    QT_TRID_NOOP("media.unknown"),
    //% "Generating…"
    QT_TRID_NOOP("media.generating"),

    //% "VidDeck Controller"
    QT_TRID_NOOP("window.controller.title"),
    //% "VidDeck Player"
    QT_TRID_NOOP("window.player.title"),
    //% "Media playout application for Windows"
    QT_TRID_NOOP("application.description"),
    //% "Switch ON AIR GPU output to 3840x2160."
    QT_TRID_NOOP("application.option.program_output_4k"),

    //% "&File"
    QT_TRID_NOOP("menu.file"),
    //% "Add File"
    QT_TRID_NOOP("menu.file.add"),
    //% "Export Playlist"
    QT_TRID_NOOP("menu.file.export_playlist"),
    //% "Import Playlist"
    QT_TRID_NOOP("menu.file.import_playlist"),
    //% "Restore Previous Session"
    QT_TRID_NOOP("menu.file.restore_previous_session"),
    //% "Settings"
    QT_TRID_NOOP("menu.file.settings"),
    //% "Exit"
    QT_TRID_NOOP("menu.file.exit"),
    //% "&Help"
    QT_TRID_NOOP("menu.help"),
    //% "User Manual (PDF)"
    QT_TRID_NOOP("menu.help.manual"),
    //% "About VidDeck"
    QT_TRID_NOOP("menu.help.about"),
    //% "Version %1"
    QT_TRID_NOOP("about.version"),
    //% "Website"
    QT_TRID_NOOP("about.website"),
    //% "License"
    QT_TRID_NOOP("about.license"),
    //% "Notices"
    QT_TRID_NOOP("about.notices"),
    //% "Could not open: %1"
    QT_TRID_NOOP("about.open_failed"),

    //% "SYSTEM"
    QT_TRID_NOOP("info.source.system"),
    //% "PLAYLIST"
    QT_TRID_NOOP("info.source.playlist"),
    //% "ON AIR"
    QT_TRID_NOOP("info.source.program"),
    //% "EDIT"
    QT_TRID_NOOP("info.source.edit"),
    //% "SUCCESS"
    QT_TRID_NOOP("info.severity.success"),
    //% "WARNING"
    QT_TRID_NOOP("info.severity.warning"),
    //% "ERROR"
    QT_TRID_NOOP("info.severity.error"),
    //% "User information: %1, %2, %3"
    QT_TRID_NOOP("info.accessible.summary"),

    //% "The GStreamer runtime could not be found."
    QT_TRID_NOOP("startup.gstreamer_runtime_missing"),
    //% "Could not create the GStreamer playbin."
    QT_TRID_NOOP("startup.playbin_creation_failed"),
    //% "ON AIR audio device not found."
    QT_TRID_NOOP("startup.program_output_missing"),
    //% "PFL audio device not found."
    QT_TRID_NOOP("startup.pfl_output_missing"),
    //% "ON AIR and PFL audio devices not found."
    QT_TRID_NOOP("startup.audio_outputs_missing"),
    //% "Open audio device settings"
    QT_TRID_NOOP("info.action.audio_settings"),
    //% "PFL audio will be sent to the on-air output. Are you sure you want to play it?"
    QT_TRID_NOOP("edit.pfl.same_device_confirm"),
    //% "No PFL audio device is configured."
    QT_TRID_NOOP("edit.pfl.device_not_configured"),
    //% "Could not check the audio devices. Please check the audio device settings."
    QT_TRID_NOOP("audio.outputs.check_failed"),
    //% "Use system default when the selected ON AIR audio device is not found (ON AIR only)"
    QT_TRID_NOOP("settings.output.fallback_default"),
    //% "Follow the Windows default device when it changes"
    QT_TRID_NOOP("settings.output.follow_default"),
    //% "Only when the ON AIR output device is System Default. Audio may then come from another device (for example the laptop speakers). For productions, choose a fixed audio interface; a device selected here is never switched to another device."
    QT_TRID_NOOP("settings.output.follow_default_description"),
    //% "%1 audio output setting changed to system default because the device was unavailable."
    QT_TRID_NOOP("audio.output.fallback_applied"),
    //% "%1 audio output setting changed to %2."
    QT_TRID_NOOP("audio.output.selection_changed"),
    //% "ON AIR audio output is unavailable. Video playout can continue. Check the audio output settings and device connection."
    QT_TRID_NOOP("audio.output.unavailable"),
    //% "ON AIR audio moved to the new default device: %1"
    QT_TRID_NOOP("audio.output.default_followed"),
    //% "ON AIR audio was opened again on the Windows default device: %1"
    QT_TRID_NOOP("audio.output.default_reopened"),
    //% "Add Files to Playlist"
    QT_TRID_NOOP("file_dialog.add_files.title"),
    //% "Media Files (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.mxf *.ts *.mts *.m2ts *.wav *.mp3 *.flac *.m4a *.aac *.ogg *.opus *.aif *.aiff *.png *.jpg *.jpeg *.bmp *.tif *.tiff *.webp *.gif);;All Files (*.*)"
    QT_TRID_NOOP("file_dialog.media.filter"),
    //% "Export Playlist"
    QT_TRID_NOOP("file_dialog.export_playlist.title"),
    //% "Import Playlist"
    QT_TRID_NOOP("file_dialog.import_playlist.title"),
    //% "VidDeck Playlist (*.json);;All Files (*.*)"
    QT_TRID_NOOP("file_dialog.playlist.filter"),
    //% "Playlist export failed."
    QT_TRID_NOOP("playlist.export.failed"),
    //% "Exported %1 playlist(s) and %2 clip(s)."
    QT_TRID_NOOP("playlist.export.succeeded"),
    //% "Playlist import failed."
    QT_TRID_NOOP("playlist.import.failed"),
    //% "Turn OFF AIR and turn DSK off before importing a playlist."
    QT_TRID_NOOP("playlist.import.playout_active"),
    //% "Imported %1 playlist(s) and %2 clip(s)."
    QT_TRID_NOOP("playlist.import.succeeded"),
    //% "Previous session restore failed."
    QT_TRID_NOOP("playlist.restore_previous.failed"),
    //% "Turn OFF AIR and turn DSK off before restoring the previous session."
    QT_TRID_NOOP("playlist.restore_previous.playout_active"),
    //% "Restored %1 playlist(s) and %2 clip(s) from the previous session."
    QT_TRID_NOOP("playlist.restore_previous.succeeded"),
    //% "Some files could not be added."
    QT_TRID_NOOP("playlist.add_media.some_failed"),
    //% "Waiting to analyze…"
    QT_TRID_NOOP("playlist.analysis.waiting"),
    //% "Analyzing media…"
    QT_TRID_NOOP("playlist.analysis.analyzing"),
    //% "This clip is being analyzed and cannot be used for %1."
    QT_TRID_NOOP("playlist.conversion.action_unavailable"),
    //% "%1 is interlaced (%2). It cannot be decoded on the GPU, so it loads the CPU more. For a show, use a progressive copy if you can."
    QT_TRID_NOOP("playlist.interlaced_warning"),
    //% "COPY"
    QT_TRID_NOOP("playlist.conversion.copy_item_action"),
    //% "%1 is unavailable while media analysis is in progress."
    QT_TRID_NOOP("playlist.conversion.playlist_action_unavailable"),
    //% "Add Image"
    QT_TRID_NOOP("image.add.title"),
    //% "Add the original PNG/JPEG file without conversion and set how long VidDeck displays it. Transparent PNG data is preserved."
    QT_TRID_NOOP("image.add.description"),
    //% "Image Settings"
    QT_TRID_NOOP("image.add.settings"),
    //% "Display duration"
    QT_TRID_NOOP("image.add.display_duration"),
    //% "Remember this display duration for this session"
    QT_TRID_NOOP("image.add.remember_session"),

    //% "Settings"
    QT_TRID_NOOP("settings.title"),
    //% "Settings categories"
    QT_TRID_NOOP("settings.categories.accessible"),
    //% "Appearance"
    QT_TRID_NOOP("settings.category.appearance"),
    //% "Accessibility"
    QT_TRID_NOOP("settings.category.accessibility"),
    //% "UI text size"
    QT_TRID_NOOP("settings.accessibility.text_size"),
    //% "Adjust UI text size. Changes are applied immediately and saved. Some compact controls, including DELAY, keep their original size."
    QT_TRID_NOOP("settings.accessibility.description"),
    //% "Playlist / Settings\nAdjust the slider to find a comfortable text size."
    QT_TRID_NOOP("settings.accessibility.preview"),
    //% "Small (current size)"
    QT_TRID_NOOP("settings.accessibility.small"),
    //% "Medium"
    QT_TRID_NOOP("settings.accessibility.medium"),
    //% "Large"
    QT_TRID_NOOP("settings.accessibility.large"),
    //% "Could not save the text size. Please try again."
    QT_TRID_NOOP("settings.accessibility.save_failed"),
    //% "Controller size on large monitors"
    QT_TRID_NOOP("settings.accessibility.controller_scale"),
    //% "Follow the Windows display scale (show more on a larger monitor)"
    QT_TRID_NOOP("settings.accessibility.controller_scale_windows"),
    //% "Enlarge with the resolution (same layout as 1920x1080)"
    QT_TRID_NOOP("settings.accessibility.controller_scale_resolution"),
    //% "Applied when VidDeck is restarted. To make everything larger, change Settings > System > Display > Scale in Windows."
    QT_TRID_NOOP("settings.accessibility.controller_scale_note"),

    //% "Playlist"
    QT_TRID_NOOP("settings.category.playlist"),
    //% "Playlist Settings"
    QT_TRID_NOOP("settings.navigation.playlist"),
    //% "ON AIR"
    QT_TRID_NOOP("settings.category.on_air"),
    //% "ON AIR Settings"
    QT_TRID_NOOP("settings.navigation.on_air"),
    //% "Language"
    QT_TRID_NOOP("settings.category.language"),
    //% "Choose the Controller's visual style and UI text size."
    QT_TRID_NOOP("settings.appearance.description"),
    //% "Controller skin"
    QT_TRID_NOOP("settings.appearance.skin"),
    //% "Apply the selected Controller skin."
    QT_TRID_NOOP("settings.appearance.apply_accessible"),
    //% "Show the Controller fullscreen (also at the next start; F11 switches it)"
    QT_TRID_NOOP("settings.appearance.controller_fullscreen"),
    //% "The Controller window covers the whole screen without the taskbar. This setting is kept for the next start. F11 switches fullscreen on and off for now without changing this setting."
    QT_TRID_NOOP("settings.appearance.controller_fullscreen.description"),
    //% "Skin status"
    QT_TRID_NOOP("settings.appearance.status_accessible"),
    //% "Current skin: %1"
    QT_TRID_NOOP("settings.appearance.current_skin"),
    //% "Skin could not be applied: %1"
    QT_TRID_NOOP("settings.appearance.apply_failed"),
    //% "Applied for this session, but the preference could not be saved: %1"
    QT_TRID_NOOP("settings.appearance.save_failed"),
    //% "Playlist"
    QT_TRID_NOOP("settings.playlist.title"),
    //% "Configure playlist selection, audio thumbnails, and what happens after ON AIR ends. Changes are saved automatically."
    QT_TRID_NOOP("settings.playlist.description"),
    //% "Open clips in EDIT"
    QT_TRID_NOOP("settings.playlist.edit_mode.field"),
    //% "Playlist EDIT activation mode"
    QT_TRID_NOOP("settings.playlist.edit_mode.accessible"),
    //% "When a clip is double-clicked"
    QT_TRID_NOOP("settings.playlist.edit_mode.button"),
    //% "When a clip is selected"
    QT_TRID_NOOP("settings.playlist.edit_mode.selection"),
    //% "Select the next clip after ON AIR ends"
    QT_TRID_NOOP("settings.playlist.auto_select_next"),
    //% "Selects the next available clip after an End Mode completes or OFF AIR is pressed."
    QT_TRID_NOOP("settings.playlist.auto_select_next.description"),
    //% "Audio file thumbnails"
    QT_TRID_NOOP("settings.playlist.audio_thumbnail.field"),
    //% "Show embedded album art when available. Otherwise, show the waveform."
    QT_TRID_NOOP("settings.playlist.audio_thumbnail.description"),
    //% "Waveform"
    QT_TRID_NOOP("settings.playlist.audio_thumbnail.waveform"),
    //% "Album art (waveform if unavailable)"
    QT_TRID_NOOP("settings.playlist.audio_thumbnail.album_art"),
    //% "Playlist settings status"
    QT_TRID_NOOP("settings.playlist.status_accessible"),
    //% "Playlist settings are saved automatically."
    QT_TRID_NOOP("settings.playlist.saved_automatically"),
    //% "Playlist settings could not be saved."
    QT_TRID_NOOP("settings.playlist.save_failed"),
    //% "ON AIR"
    QT_TRID_NOOP("settings.on_air.title"),
    //% "Configure ON AIR behavior and ON AIR controls. Changes are saved automatically."
    QT_TRID_NOOP("settings.on_air.description"),
    //% "Allow the same clip to be taken ON AIR again while it is already ON AIR"
    QT_TRID_NOOP("settings.on_air.allow_same_item_retake"),
    //% "Allows the clip currently ON AIR to be prepared and taken ON AIR again."
    QT_TRID_NOOP("settings.on_air.allow_same_item_retake.description"),
    //% "Toggle ON AIR and OFF AIR with one button"
    QT_TRID_NOOP("settings.on_air.toggle_mode"),
    //% "Show playback-rate buttons"
    QT_TRID_NOOP("settings.on_air.show_playback_rate_controls"),
    //% "Shows or hides the entire playback-rate control panel in ON AIR."
    QT_TRID_NOOP("settings.on_air.show_playback_rate_controls.description"),
    //% "Disable the FTB button"
    QT_TRID_NOOP("settings.on_air.disable_ftb_button"),
    //% "Hides the entire FTB panel and expands the OFF AIR, PLAY, and PAUSE panel to the right edge."
    QT_TRID_NOOP("settings.on_air.disable_ftb_button.description"),
    //% "ON AIR settings status"
    QT_TRID_NOOP("settings.on_air.status_accessible"),
    //% "ON AIR settings are saved automatically."
    QT_TRID_NOOP("settings.on_air.saved_automatically"),
    //% "ON AIR settings could not be saved."
    QT_TRID_NOOP("settings.on_air.save_failed"),
    //% "Choose the language used by VidDeck. The change is applied immediately and saved automatically."
    QT_TRID_NOOP("settings.language.description"),
    //% "Display language"
    QT_TRID_NOOP("settings.language.field"),
    //% "VidDeck display language"
    QT_TRID_NOOP("settings.language.combo_accessible"),
    //% "Language changed to %1."
    QT_TRID_NOOP("settings.language.changed"),
    //% "The language could not be changed: %1"
    QT_TRID_NOOP("settings.language.change_failed"),
    //% "The language was changed for this session, but the preference could not be saved."
    QT_TRID_NOOP("settings.language.save_failed"),
    //% "Unknown display language."
    QT_TRID_NOOP("settings.language.unknown"),
    //% "Could not load the language pack: %1"
    QT_TRID_NOOP("settings.language.load_failed"),
    //% "Enable Roland switcher control"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.enable"),
    //% "Model"
    QT_TRID_NOOP("settings.switcher.roland.model"),
    //% "Switcher IPv4 address"
    QT_TRID_NOOP("settings.switcher.roland.host"),
    //% "TCP port"
    QT_TRID_NOOP("settings.switcher.roland.port"),
    //% "Connect the selected model by USB MIDI. Its MIDI ports are detected by model name. A valid status reply is required before Ready."
    QT_TRID_NOOP("settings.switcher.roland.midi_help"),
    //% "VR-50HD MK II LAN control is awaiting hardware verification. Enter the device's IP address (TCP port 8023) and select INPUT 1-4. For FTB, set Output Fade Color to Black on the switcher. Initial connection and reconnection do not start ON AIR."
    QT_TRID_NOOP("settings.switcher.roland.lan_help"),
    //% "Connect using the selected Roland model and its connection settings."
    QT_TRID_NOOP("settings.switcher.roland_v8hd.enable.description"),
    //% "Roland source number"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.source"),
    //% "Roland source number"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.source.accessible"),
    //% "When VidDeck goes ON AIR, put source %1 on Program Out"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.take_program_when_on_air"),
    //% "Sends a Program select command to the Roland switcher when VidDeck takes a clip ON AIR."
    QT_TRID_NOOP("settings.switcher.roland_v8hd.take_program_when_on_air.description"),
    //% "When source %1 is switched on the Roland, take VidDeck ON AIR"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.take_on_air_when_program_selected"),
    //% "Takes the currently selected playlist clip ON AIR when the Roland reports that source as Program."
    QT_TRID_NOOP("settings.switcher.roland_v8hd.take_on_air_when_program_selected.description"),
    //% "When the FTB key is pressed, also fade the switcher to black"
    QT_TRID_NOOP("settings.switcher.roland_v8hd.ftb_follows"),
    //% "Mirrors VidDeck ON AIR FTB changes to the selected Roland switcher's Output Fade."
    QT_TRID_NOOP("settings.switcher.roland_v8hd.ftb_follows.description"),
    //% "Switcher Control settings status"
    QT_TRID_NOOP("settings.switcher.status_accessible"),
    //% "Ready"
    QT_TRID_NOOP("settings.switcher.connection.ready"),
    //% "No Connection"
    QT_TRID_NOOP("settings.switcher.connection.no_connection"),
    //% "en"
    QT_TRID_NOOP("runtime.language"),
    //% "Controlled by the secondary PC"
    QT_TRID_NOOP("settings.switcher.connection.released"),
    //% "Disabled"
    QT_TRID_NOOP("settings.switcher.connection.disabled"),
    //% "Switcher Control settings are saved automatically."
    QT_TRID_NOOP("settings.switcher.saved_automatically"),
    //% "Switcher Control settings could not be saved."
    QT_TRID_NOOP("settings.switcher.save_failed"),


    //% "Stereo audio level meter"
    QT_TRID_NOOP("audio_meter.stereo_accessible"),
    //% "Selected clip nominal volume fader"
    QT_TRID_NOOP("audio_fader.nominal_name"),
    //% "Current clip volume fader"
    QT_TRID_NOOP("audio_fader.item_name"),
    //% "ON AIR master volume fader"
    QT_TRID_NOOP("audio_fader.master_name"),
    //% "Selected clip's nominal volume: %1 dB. This becomes the CLIP reference level when ON AIR starts. Up/Down changes it by 1 dB, Page Up/Down by 5 dB, and double-click resets it to 0 dB."
    QT_TRID_NOOP("audio_fader.nominal_description"),
    //% "Selected clip's nominal volume: %1 dB\nCLIP reference level at ON AIR start\nDouble-click to reset to 0 dB"
    QT_TRID_NOOP("audio_fader.nominal_tooltip"),
    //% "Current clip volume: %1 dB. This value is not carried over to the next clip. Up/Down changes it by 1 dB, Page Up/Down by 5 dB, and double-click resets it to 0 dB."
    QT_TRID_NOOP("audio_fader.item_description"),
    //% "Current clip volume: %1 dB\nNot carried over to the next clip\nDouble-click to reset to 0 dB"
    QT_TRID_NOOP("audio_fader.item_tooltip"),
    //% "ON AIR master volume: %1 dB. Up/Down changes it by 1 dB, Page Up/Down by 5 dB, and double-click resets it to 0 dB."
    QT_TRID_NOOP("audio_fader.master_description"),
    //% "ON AIR master volume: %1 dB\nDouble-click to reset to 0 dB"
    QT_TRID_NOOP("audio_fader.master_tooltip"),

    //% "EDIT"
    QT_TRID_NOOP("edit.section"),
    //% "Independent EDIT monitor"
    QT_TRID_NOOP("edit.monitor_accessible"),
    //% "EDIT audio level meter"
    QT_TRID_NOOP("edit.meter_accessible"),
    //% "EDIT seek bar"
    QT_TRID_NOOP("edit.seek_accessible"),
    //% "Current EDIT file: none"
    QT_TRID_NOOP("edit.file.none_accessible"),
    //% "Current EDIT file: %1"
    QT_TRID_NOOP("edit.file.current_accessible"),
    //% "EDIT transport controls"
    QT_TRID_NOOP("edit.transport.accessible"),
    //% "IN / OUT / THUMBNAIL"
    QT_TRID_NOOP("edit.points.title"),
    //% "EDIT In and Out point controls"
    QT_TRID_NOOP("edit.points.accessible"),
    //% "START MODE"
    QT_TRID_NOOP("edit.start_mode.title"),
    //% "EDIT playlist clip start mode controls"
    QT_TRID_NOOP("edit.start_mode.accessible"),
    //% "END MODE"
    QT_TRID_NOOP("edit.end_mode.title"),
    //% "EDIT playlist clip end mode controls"
    QT_TRID_NOOP("edit.end_mode.accessible"),
    //% "Set In"
    QT_TRID_NOOP("edit.set_in"),
    //% "Set Out"
    QT_TRID_NOOP("edit.set_out"),
    //% "Fade In"
    QT_TRID_NOOP("edit.fade_in"),
    //% "Fade Out"
    QT_TRID_NOOP("edit.fade_out"),
    //% "Crossfade"
    QT_TRID_NOOP("edit.end_crossfade"),
    //% "GOTO Destination"
    QT_TRID_NOOP("edit.goto_target"),
    //% "Select destination"
    QT_TRID_NOOP("edit.goto_target.placeholder"),
    //% "P%1-%2  %3"
    QT_TRID_NOOP("edit.goto_target.item"),
    //% "Repeat Option"
    QT_TRID_NOOP("edit.repeat_option"),
    //% "Count"
    QT_TRID_NOOP("edit.repeat_count"),
    //% "After Repeat"
    QT_TRID_NOOP("edit.repeat_end_mode"),
    //% "Nominal Volume"
    QT_TRID_NOOP("edit.nominal_volume"),
    //% "Jump EDIT player to start"
    QT_TRID_NOOP("edit.jump_start.accessible"),
    //% "Jump EDIT player to In point"
    QT_TRID_NOOP("edit.jump_in.accessible"),
    //% "Move EDIT timeline backward while held"
    QT_TRID_NOOP("edit.rewind.accessible"),
    //% "Play EDIT player"
    QT_TRID_NOOP("edit.play.accessible"),
    //% "Pause EDIT player"
    QT_TRID_NOOP("edit.pause.accessible"),
    //% "Scan EDIT player forward while held"
    QT_TRID_NOOP("edit.forward.accessible"),
    //% "Jump EDIT player to Out point"
    QT_TRID_NOOP("edit.jump_out.accessible"),
    //% "Jump EDIT player to end"
    QT_TRID_NOOP("edit.jump_end.accessible"),
    //% "Go to start"
    QT_TRID_NOOP("edit.jump_start.tooltip"),
    //% "Go to In point"
    QT_TRID_NOOP("edit.jump_in.tooltip"),
    //% "Hold to rewind"
    QT_TRID_NOOP("edit.rewind.tooltip"),
    //% "Hold to fast-forward"
    QT_TRID_NOOP("edit.forward.tooltip"),
    //% "Go to Out point"
    QT_TRID_NOOP("edit.jump_out.tooltip"),
    //% "Go to end"
    QT_TRID_NOOP("edit.jump_end.tooltip"),
    //% "Set selected playlist clip In point"
    QT_TRID_NOOP("edit.set_in.accessible"),
    //% "Set selected playlist clip Out point"
    QT_TRID_NOOP("edit.set_out.accessible"),
    //% "Save the current EDIT position as the selected clip's In point"
    QT_TRID_NOOP("edit.set_in.tooltip"),
    //% "Save the current EDIT position as the selected clip's Out point"
    QT_TRID_NOOP("edit.set_out.tooltip"),
    //% "Selected playlist clip In point time"
    QT_TRID_NOOP("edit.in_time.accessible"),
    //% "Selected playlist clip Out point time"
    QT_TRID_NOOP("edit.out_time.accessible"),
    //% "Enter the In point as HH:MM:SS.cc, then press Enter"
    QT_TRID_NOOP("edit.in_time.tooltip"),
    //% "Enter the Out point as HH:MM:SS.cc, then press Enter"
    QT_TRID_NOOP("edit.out_time.tooltip"),
    //% "Set playlist clip start mode to pause"
    QT_TRID_NOOP("edit.start_pause.accessible"),
    //% "Set playlist clip start mode to play"
    QT_TRID_NOOP("edit.start_play.accessible"),
    //% "Set playlist clip end mode to stop"
    QT_TRID_NOOP("edit.end_stop.accessible"),
    //% "Set playlist clip end mode to pause"
    QT_TRID_NOOP("edit.end_pause.accessible"),
    //% "Set playlist clip end mode to repeat"
    QT_TRID_NOOP("edit.end_repeat.accessible"),
    //% "Set playlist clip end mode to next"
    QT_TRID_NOOP("edit.end_next.accessible"),
    //% "Set playlist clip end mode to GOTO"
    QT_TRID_NOOP("edit.end_goto.accessible"),
    //% "Pause at the In point when the clip goes ON AIR"
    QT_TRID_NOOP("edit.start_pause.tooltip"),
    //% "Play from the In point when the clip goes ON AIR"
    QT_TRID_NOOP("edit.start_play.tooltip"),
    //% "Aspect"
    QT_TRID_NOOP("edit.aspect_mode"),
    //% "Fit"
    QT_TRID_NOOP("edit.aspect_mode.fit"),
    //% "Stretch"
    QT_TRID_NOOP("edit.aspect_mode.stretch"),
    //% "Fill"
    QT_TRID_NOOP("edit.aspect_mode.fill"),
    //% "How the picture fills the 16:9 ON AIR output. Fit keeps the aspect ratio with bars, Stretch fills the output and distorts the picture, Fill keeps the aspect ratio and crops the edges. Applies to video and still image files from the next standby."
    QT_TRID_NOOP("edit.aspect_mode.tooltip"),
    //% "Switch OFF AIR at the Out point or end of media"
    QT_TRID_NOOP("edit.end_stop.tooltip"),
    //% "Pause at the Out point or end of media"
    QT_TRID_NOOP("edit.end_pause.tooltip"),
    //% "Return to the In point at the Out point or end of media, then repeat playback"
    QT_TRID_NOOP("edit.end_repeat.tooltip"),
    //% "At the Out point or end of media, take the next playlist clip on air; wrap to clip 1 and skip the current DSK clip"
    QT_TRID_NOOP("edit.end_next.tooltip"),
    //% "At the Out point or end of media, take the selected destination playlist clip on air"
    QT_TRID_NOOP("edit.end_goto.tooltip"),
    //% "Enable playlist clip fade in"
    QT_TRID_NOOP("edit.fade_in.accessible"),
    //% "Enable playlist clip fade out"
    QT_TRID_NOOP("edit.fade_out.accessible"),
    //% "Playlist clip fade in duration"
    QT_TRID_NOOP("edit.fade_in_duration.accessible"),
    //% "Playlist clip fade out duration"
    QT_TRID_NOOP("edit.fade_out_duration.accessible"),
    //% "Enable crossfade to the destination playlist clip"
    QT_TRID_NOOP("edit.end_crossfade.accessible"),
    //% "End crossfade duration"
    QT_TRID_NOOP("edit.end_crossfade_duration.accessible"),
    //% "%1: increase by 0.1 seconds"
    QT_TRID_NOOP("edit.duration.increase.accessible"),
    //% "%1: decrease by 0.1 seconds"
    QT_TRID_NOOP("edit.duration.decrease.accessible"),
    //% "Increase repeat count"
    QT_TRID_NOOP("edit.repeat_count.increase.accessible"),
    //% "Decrease repeat count"
    QT_TRID_NOOP("edit.repeat_count.decrease.accessible"),
    //% "Add a video and audio fade-in to the Start Mode action"
    QT_TRID_NOOP("edit.fade_in.tooltip"),
    //% "Fade out video and audio before the End Mode action"
    QT_TRID_NOOP("edit.fade_out.tooltip"),
    //% "Crossfade between ON AIR repeats, or when End Mode is Next or GOTO"
    QT_TRID_NOOP("edit.end_crossfade.tooltip"),
    //% "GOTO destination playlist clip"
    QT_TRID_NOOP("edit.goto_target.accessible"),
    //% "Select the playlist clip taken on air at the Out point or end of media"
    QT_TRID_NOOP("edit.goto_target.tooltip"),
    //% "Repeat count"
    QT_TRID_NOOP("edit.repeat_count.accessible"),
    //% "Set the total play count including the first play; infinity repeats without end"
    QT_TRID_NOOP("edit.repeat_count.tooltip"),
    //% "Action after repeat count"
    QT_TRID_NOOP("edit.repeat_end_mode.accessible"),
    //% "Choose what happens after the selected play count"
    QT_TRID_NOOP("edit.repeat_end_mode.tooltip"),
    //% "EDIT nominal volume fader and audio meter"
    QT_TRID_NOOP("edit.nominal_strip.accessible"),
    //% "EDIT pre-fader input signal indicator"
    QT_TRID_NOOP("edit.input_signal.accessible"),
    //% "Use HH:MM:SS.cc with minutes and seconds from 00 to 59."
    QT_TRID_NOOP("edit.time_format.tooltip"),
    //% "Enter a valid In/Out time."
    QT_TRID_NOOP("edit.time_format.invalid"),
    //% "A custom In point is set"
    QT_TRID_NOOP("edit.in_point.custom"),
    //% "In point is at the default 0 seconds"
    QT_TRID_NOOP("edit.in_point.default"),
    //% "A custom Out point is set"
    QT_TRID_NOOP("edit.out_point.custom"),
    //% "Out point is at the default media duration"
    QT_TRID_NOOP("edit.out_point.default"),
    //% "Post-nominal L %1 dB / R %2 dB%3"
    QT_TRID_NOOP("edit.audio_level.accessible"),
    //% " (clipping)"
    QT_TRID_NOOP("audio.clipping_suffix"),
    //% "Pre-fader input clipping"
    QT_TRID_NOOP("audio.input.clipping"),
    //% "Pre-fader input detected"
    QT_TRID_NOOP("audio.input.detected"),
    //% "No pre-fader input"
    QT_TRID_NOOP("audio.input.none"),

    //% "PLAYLIST"
    QT_TRID_NOOP("playlist.title"),
    //% "Playlist Name"
    QT_TRID_NOOP("playlist.name.label"),
    //% "Playlist name"
    QT_TRID_NOOP("playlist.name.accessible"),
    //% "Enter playlist name"
    QT_TRID_NOOP("playlist.name.placeholder"),
    //% "Playlists"
    QT_TRID_NOOP("playlist.tabs.accessible"),
    //% "List view"
    QT_TRID_NOOP("playlist.view.list"),
    //% "Tile view"
    QT_TRID_NOOP("playlist.view.tiles"),
    //% "Tile view\nClick a tile: ON AIR\nCtrl+Click: Select and prepare only"
    QT_TRID_NOOP("playlist.view.tiles.tooltip"),
    //% "Playlist clips"
    QT_TRID_NOOP("playlist.items.accessible"),
    //% "Copy State"
    QT_TRID_NOOP("playlist.context.copy_state"),
    //% "Paste State"
    QT_TRID_NOOP("playlist.context.paste_state"),
    //% "Rename Clip"
    QT_TRID_NOOP("playlist.context.rename"),
    //% "Clip Color"
    QT_TRID_NOOP("playlist.context.color"),
    //% "Default"
    QT_TRID_NOOP("playlist.context.color.default"),
    //% "Red"
    QT_TRID_NOOP("playlist.context.color.red"),
    //% "Yellow"
    QT_TRID_NOOP("playlist.context.color.yellow"),
    //% "Blue"
    QT_TRID_NOOP("playlist.context.color.blue"),
    //% "Green"
    QT_TRID_NOOP("playlist.context.color.green"),
    //% "Separator Below"
    QT_TRID_NOOP("playlist.context.separator_below"),
    //% "Map"
    QT_TRID_NOOP("playlist.context.map"),
    //% "Map"
    QT_TRID_NOOP("playlist.map.title"),
    //% "Playlist playback map"
    QT_TRID_NOOP("playlist.map.table.accessible"),
    //% "Play Sequence No."
    QT_TRID_NOOP("playlist.map.sequence"),
    //% "Playlist No."
    QT_TRID_NOOP("playlist.map.playlist_number"),
    //% "Clip No."
    QT_TRID_NOOP("playlist.map.item_number"),
    //% "Clip name"
    QT_TRID_NOOP("playlist.map.item_name"),
    //% "Start Mode"
    QT_TRID_NOOP("playlist.map.start_mode"),
    //% "End Mode"
    QT_TRID_NOOP("playlist.map.end_mode"),
    //% "DUR"
    QT_TRID_NOOP("playlist.map.duration"),
    //% "Total: %1"
    QT_TRID_NOOP("playlist.map.total"),
    //% "Arrival: Playlist %1 / Clip %2 — %3"
    QT_TRID_NOOP("playlist.map.endpoint"),
    //% "This is the predicted arrival point."
    QT_TRID_NOOP("playlist.map.endpoint.tooltip"),
    //% "The starting clip's Start Mode is PAUSE. Mapping stops at this clip."
    QT_TRID_NOOP("playlist.map.note.start_pause"),
    //% "The next clip's Start Mode is PAUSE. Mapping stops before that clip."
    QT_TRID_NOOP("playlist.map.note.destination_pause"),
    //% "A clip with unknown duration was found. Total is unlimited."
    QT_TRID_NOOP("playlist.map.note.live_or_unknown"),
    //% "An infinite repeat was found. Total is unlimited."
    QT_TRID_NOOP("playlist.map.note.infinite_repeat"),
    //% "A playback loop was found. Total is unlimited."
    QT_TRID_NOOP("playlist.map.note.loop"),
    //% "The NEXT or GOTO destination is unavailable. Mapping stops here."
    QT_TRID_NOOP("playlist.map.note.destination_unavailable"),
    //% "Rename Clip"
    QT_TRID_NOOP("playlist.rename.title"),
    //% "Display name:"
    QT_TRID_NOOP("playlist.rename.label"),
    //% "DEL"
    QT_TRID_NOOP("playlist.delete"),
    //% "ADD FILES"
    QT_TRID_NOOP("playlist.add_files"),
    //% "CROSSFADE"
    QT_TRID_NOOP("playlist.crossfade"),
    //% "NEXT STANDBY"
    QT_TRID_NOOP("playlist.auto_next"),
    //% "After ON AIR starts, select the next clip and prepare it as the standby (same as Settings > Playlist)."
    QT_TRID_NOOP("playlist.auto_next.tooltip"),
    //% "ON AIR"
    QT_TRID_NOOP("playlist.on_air"),
    //% "Move selected playlist clip up"
    QT_TRID_NOOP("playlist.move_up.accessible"),
    //% "Move selected playlist clip down"
    QT_TRID_NOOP("playlist.move_down.accessible"),
    //% "Move the selected clip up one position"
    QT_TRID_NOOP("playlist.move_up.tooltip"),
    //% "Move the selected clip down one position"
    QT_TRID_NOOP("playlist.move_down.tooltip"),
    //% "Remove selected playlist clip"
    QT_TRID_NOOP("playlist.delete.accessible"),
    //% "Remove the selected clip from the playlist (the source file will not be deleted)"
    QT_TRID_NOOP("playlist.delete.tooltip"),
    //% "Playlist Bulk Operations"
    //% "Redundancy (Primary / Secondary)"
    QT_TRID_NOOP("settings.sync.title"),
    //% "Two PCs on the local network play the same thing. The secondary follows the primary exactly; if the primary is lost for 0.5 s, the secondary goes on by itself without a break and can be operated. When the primary comes back during ON AIR it takes over again the moment the secondary goes OFF AIR. Media and the project are copied by VidDeck itself; nothing is copied while that PC is ON AIR. Set the same passphrase on both PCs."
    QT_TRID_NOOP("settings.sync.description"),
    //% "Use primary / secondary redundancy"
    QT_TRID_NOOP("settings.sync.enabled"),
    //% "This PC"
    QT_TRID_NOOP("settings.sync.role"),
    //% "Primary"
    QT_TRID_NOOP("settings.sync.role.primary"),
    //% "Secondary"
    QT_TRID_NOOP("settings.sync.role.secondary"),
    //% "Other PC address"
    QT_TRID_NOOP("settings.sync.peer"),
    //% "Port (UDP/TCP)"
    QT_TRID_NOOP("settings.sync.port"),
    //% "Passphrase"
    QT_TRID_NOOP("settings.sync.passphrase"),
    //% "8 characters or more, same on both PCs"
    QT_TRID_NOOP("settings.sync.passphrase_placeholder"),
    //% "Set"
    QT_TRID_NOOP("settings.sync.set_passphrase"),
    //% "Use at least 8 characters for the passphrase."
    QT_TRID_NOOP("settings.sync.passphrase_short"),
    //% "Passphrase set. Compare the key code on both PCs."
    QT_TRID_NOOP("settings.sync.passphrase_saved"),
    //% "Key %1"
    QT_TRID_NOOP("settings.sync.key_fingerprint"),
    //% "No passphrase"
    QT_TRID_NOOP("settings.sync.no_key"),
    //% "Sync media folder"
    QT_TRID_NOOP("settings.sync.root"),
    //% "Switch the connected switcher automatically"
    QT_TRID_NOOP("settings.sync.auto_switcher"),
    //% "Switcher inputs"
    QT_TRID_NOOP("settings.sync.switcher_inputs"),
    //% "Primary "
    QT_TRID_NOOP("settings.sync.primary_input_prefix"),
    //% "Secondary "
    QT_TRID_NOOP("settings.sync.secondary_input_prefix"),
    //% "Transfer speed limit"
    QT_TRID_NOOP("settings.sync.rate"),
    //% "Also transfer during ON AIR (2 MB/s)"
    QT_TRID_NOOP("settings.sync.during_on_air"),
    //% "Set the other PC's address and the passphrase first."
    QT_TRID_NOOP("settings.sync.incomplete"),
    //% "Enter a full folder path."
    QT_TRID_NOOP("settings.sync.absolute_path"),
    //% "Could not save the settings."
    QT_TRID_NOOP("settings.sync.save_failed"),
    //% "Applied. Redundancy is on."
    QT_TRID_NOOP("settings.sync.applied"),
    //% "Applied. Redundancy is off."
    QT_TRID_NOOP("settings.sync.disabled"),
    //% "Redundancy"
    QT_TRID_NOOP("settings.category.sync"),
    //% "PRIMARY LOST - this secondary is ON AIR on its own. Operate VidDeck here."
    QT_TRID_NOOP("sync.banner.primary_lost"),
    //% "SECONDARY LOST - redundancy is not available."
    QT_TRID_NOOP("sync.banner.secondary_lost"),
    //% "Following the secondary. The primary takes over when the secondary goes OFF AIR."
    QT_TRID_NOOP("sync.banner.recovering"),
    //% "Primary is back and in step. It takes over when you go OFF AIR."
    QT_TRID_NOOP("sync.banner.ready"),
    //% "This PC follows the other PC. Operate the leading PC."
    QT_TRID_NOOP("sync.locked"),
    //% "SYNC off"
    QT_TRID_NOOP("sync.status.disabled"),
    //% "SYNC alone"
    QT_TRID_NOOP("sync.status.standalone"),
    //% "SYNC lead"
    QT_TRID_NOOP("sync.status.leading"),
    //% "SYNC follow"
    QT_TRID_NOOP("sync.status.following"),
    //% "SYNC catching up"
    QT_TRID_NOOP("sync.status.recovering"),
    //% "SYNC handover"
    QT_TRID_NOOP("sync.status.handing_over"),
    //% "%1 files to copy"
    QT_TRID_NOOP("sync.status.transfer"),
    //% "ASYNC"
    QT_TRID_NOOP("sync.footer.async"),
    //% "Settings synced"
    QT_TRID_NOOP("sync.footer.project_ok"),
    //% "Settings syncing…"
    QT_TRID_NOOP("sync.footer.project_wait"),
    //% "Media synced"
    QT_TRID_NOOP("sync.footer.media_ok"),
    //% "Media copying %1 (%2%)"
    QT_TRID_NOOP("sync.footer.media_wait"),
    //% "Media copying %1"
    QT_TRID_NOOP("sync.footer.media_wait_plain"),
    //% "Standby synced"
    QT_TRID_NOOP("sync.footer.standby_ok"),
    //% "Standby preparing…"
    QT_TRID_NOOP("sync.footer.standby_wait"),
    //% "Waiting for the other PC"
    QT_TRID_NOOP("sync.footer.waiting_peer"),
    //% "PRI"
    QT_TRID_NOOP("sync.footer.role_primary"),
    //% "SEC"
    QT_TRID_NOOP("sync.footer.role_secondary"),
    //% "All OK"
    QT_TRID_NOOP("sync.footer.all_ok"),
    //% "y"
    QT_TRID_NOOP("s"),
    //% "E"
    QT_TRID_NOOP("S"),
    //% "ー"
    QT_TRID_NOOP("シ"),
    //% "Takeover NG"
    QT_TRID_NOOP("sync.footer.takeover_ng"),
    //% "ASYNC - the secondary is not in step with this ON AIR (%1). Redundancy is not guaranteed until it catches up."
    QT_TRID_NOOP("sync.banner.async"),
    //% "settings not applied"
    QT_TRID_NOOP("sync.reason.project"),
    //% "media still copying"
    QT_TRID_NOOP("sync.reason.media"),
    //% "different clip or position"
    QT_TRID_NOOP("sync.reason.on_air"),
    //% "Return to primary"
    QT_TRID_NOOP("sync.banner.take_back"),
    //% "Returning to the primary as soon as it is in step with the secondary…"
    QT_TRID_NOOP("sync.banner.take_back_pending"),
    //% "MULTI is ON AIR: returning to the primary at the start of the next row (or at OFF AIR)."
    QT_TRID_NOOP("sync.banner.take_back_row"),
    //% "The primary asked to lead again: handing over at the start of the next row (or at OFF AIR)."
    QT_TRID_NOOP("sync.banner.handover_row"),
    //% "Redundancy"
    QT_TRID_NOOP("sync.takeback.title"),
    //% "The secondary is leading (failover operation). Return control to this primary now?"
    QT_TRID_NOOP("sync.takeback.question"),
    //% "Return to primary: the primary leads again as soon as it is in step with the secondary, even during ON AIR, and the switcher returns to the primary.\nKeep secondary: the primary leads again when the secondary goes OFF AIR."
    QT_TRID_NOOP("sync.takeback.detail"),
    //% "Keep secondary"
    QT_TRID_NOOP("sync.takeback.no"),
    //% "Takeover: OK"
    QT_TRID_NOOP("sync.readiness.ok"),
    //% "Takeover: NOT READY (%1)"
    QT_TRID_NOOP("sync.readiness.not_ready"),
    //% "other PC not connected"
    QT_TRID_NOOP("sync.readiness.peer"),
    //% "standby clip not ready"
    QT_TRID_NOOP("sync.readiness.standby"),
    //% "switcher not connected"
    QT_TRID_NOOP("sync.readiness.switcher"),
    //% "backup PC video output not running"
    QT_TRID_NOOP("sync.readiness.render"),
    //% "backup PC audio output unavailable"
    QT_TRID_NOOP("sync.readiness.audio"),
    //% "backup PC output failed earlier - restart VidDeck on it"
    QT_TRID_NOOP("sync.readiness.demoted"),
    //% "output stopped"
    QT_TRID_NOOP("sync.health.stalled"),
    //% "picture not moving"
    QT_TRID_NOOP("sync.health.frozen"),
    //% "playback repeats a section"
    QT_TRID_NOOP("sync.health.jumping"),
    //% "The %1's ON AIR output is not working (%2). This PC took over and continues ON AIR. Operate VidDeck on this PC."
    QT_TRID_NOOP("sync.health.took_over"),
    //% "The %1's ON AIR output is not working (%2). This PC cannot take over, so it plays on without following the %1."
    QT_TRID_NOOP("sync.health.not_followed"),
    //% "%1 ON AIR OUTPUT FAILED (%2) - this PC took over. Operate VidDeck on this PC."
    QT_TRID_NOOP("sync.banner.leader_failed"),
    //% "The %1's ON AIR output is not working. This PC plays on without following it."
    QT_TRID_NOOP("sync.banner.leader_unhealthy"),
    //% "The secondary took over because this PC's ON AIR output stopped. Restart VidDeck on this PC, then take back as usual."
    QT_TRID_NOOP("sync.demoted.primary"),
    //% "The primary took over because this PC's ON AIR output stopped. Restart VidDeck on this PC so that it can back up the primary again."
    QT_TRID_NOOP("sync.demoted.secondary"),
    //% "The other PC leads after the takeover. Projects cannot be opened or changed on this PC."
    QT_TRID_NOOP("sync.demoted.project_locked"),
    //% "This PC's ON AIR output stopped earlier. Return only after restarting VidDeck on this PC and checking its output.\nReturn to primary: the primary leads again as soon as it is in step with the secondary, even during ON AIR, and the switcher returns to the primary.\nKeep secondary: the secondary keeps leading until you return to the primary."
    QT_TRID_NOOP("sync.takeback.detail_demoted"),
    //% "Display settings"
    QT_TRID_NOOP("display.recommend.title"),
    //% "The operation display is %1 x %2 at %3 % scale. At this setting the Controller does not fit and has been shrunk."
    QT_TRID_NOOP("display.recommend.text"),
    //% "Text and buttons are smaller than designed. Before operating, set Windows Settings > System > Display so the screen is large enough: 1920 x 1080 or higher at 100 % scale, or a higher resolution with a larger scale (for example 2560 x 1440 at 125 % or 3840 x 2160 at 150 %), then restart VidDeck."
    QT_TRID_NOOP("display.recommend.detail"),
    QT_TRID_NOOP("playlist.bulk.title"),
    //% "Play List Once"
    QT_TRID_NOOP("playlist.bulk.play_once"),
    //% "Repeat All"
    QT_TRID_NOOP("playlist.bulk.repeat_all"),
    //% "Shuffle"
    QT_TRID_NOOP("playlist.bulk.shuffle"),
    //% "Set All START to PLAY"
    QT_TRID_NOOP("playlist.bulk.start_play_all"),
    //% "Clear Playlist"
    QT_TRID_NOOP("playlist.bulk.clear"),
    //% "Delete Playlist"
    QT_TRID_NOOP("playlist.bulk.delete"),
    //% "Undo"
    QT_TRID_NOOP("playlist.bulk.undo"),
    //% "Playlist bulk operation"
    QT_TRID_NOOP("playlist.bulk.accessible"),
    //% "Select an operation for every clip in the current playlist"
    QT_TRID_NOOP("playlist.bulk.tooltip"),
    //% "Apply playlist bulk operation"
    QT_TRID_NOOP("playlist.bulk.apply.accessible"),
    //% "Apply the selected operation to the current playlist"
    QT_TRID_NOOP("playlist.bulk.apply.tooltip"),
    //% "Could not apply the playlist bulk operation."
    QT_TRID_NOOP("playlist.bulk.failed"),
    //% "Wait for media analysis to finish before applying a playlist bulk operation."
    QT_TRID_NOOP("playlist.bulk.pending_imports"),
    //% "Could not undo the playlist bulk operation."
    QT_TRID_NOOP("playlist.bulk.undo.failed"),
    //% "Undo completed. Later edits and deletions were kept."
    QT_TRID_NOOP("playlist.bulk.undo.kept_later_changes"),
    //% "Turn OFF AIR and turn DSK off before undoing a playlist bulk operation."
    QT_TRID_NOOP("playlist.bulk.undo.playout_active"),
    //% "Load selected playlist clip into EDIT"
    QT_TRID_NOOP("playlist.edit.accessible"),
    //% "Load the selected clip into EDIT"
    QT_TRID_NOOP("playlist.edit.tooltip"),
    //% "Load the selected clip into EDIT (%1)"
    QT_TRID_NOOP("playlist.edit.shortcut_tooltip"),
    //% "Add files to playlist"
    QT_TRID_NOOP("playlist.add.accessible"),
    //% "Add video, audio, or image files to the playlist"
    QT_TRID_NOOP("playlist.add.tooltip"),
    //% "Take selected playlist clip on air"
    QT_TRID_NOOP("playlist.on_air.accessible"),
    //% "Take the selected clip ON AIR"
    QT_TRID_NOOP("playlist.on_air.tooltip"),
    //% "Take the selected clip ON AIR (%1)"
    QT_TRID_NOOP("playlist.on_air.shortcut_tooltip"),
    //% "Enable manual ON AIR crossfade"
    QT_TRID_NOOP("playlist.crossfade.accessible"),
    //% "Crossfade video using the selected duration when taking the clip on air"
    QT_TRID_NOOP("playlist.crossfade.tooltip"),
    //% "Manual ON AIR crossfade duration"
    QT_TRID_NOOP("playlist.crossfade_duration.accessible"),
    //% "Playlist actions"
    QT_TRID_NOOP("playlist.actions.accessible"),
    //% "CURRENT TIME"
    QT_TRID_NOOP("playlist.current_time"),
    //% "Current time: %1"
    QT_TRID_NOOP("playlist.current_time.accessible"),
    //% "Current time synchronized with time.cloudflare.com."
    QT_TRID_NOOP("playlist.current_time.ntp_tooltip"),
    //% "Showing the local computer time because NTP is unavailable."
    QT_TRID_NOOP("playlist.current_time.local_tooltip"),
    //% "Add a new playlist"
    QT_TRID_NOOP("playlist.add_tab.tooltip"),
    //% "Playlist %1"
    QT_TRID_NOOP("playlist.default_name"),
    //% "%1 CLIPS"
    QT_TRID_NOOP("playlist.item_count"),
    //% "IN"
    QT_TRID_NOOP("playlist.item.in_label"),
    //% "OUT"
    QT_TRID_NOOP("playlist.item.out_label"),
    //% "TYPE"
    QT_TRID_NOOP("playlist.item.type_label"),
    //% "VOL"
    QT_TRID_NOOP("playlist.item.volume_label"),
    //% "START"
    QT_TRID_NOOP("playlist.item.start_label"),
    //% "END"
    QT_TRID_NOOP("playlist.item.end_label"),
    //% "Currently ON AIR"
    QT_TRID_NOOP("playlist.program.on_air"),
    //% "Currently OFF AIR"
    QT_TRID_NOOP("playlist.program.off_air"),
    //% "In %1  Out %2"
    QT_TRID_NOOP("playlist.item.points"),
    //% "Start %1  End %2  Nominal Volume %3"
    QT_TRID_NOOP("playlist.item.modes"),
    //% " + FI"
    QT_TRID_NOOP("playlist.item.fade_in"),
    //% " + FO"
    QT_TRID_NOOP("playlist.item.fade_out"),
    //% " + CF"
    QT_TRID_NOOP("playlist.item.end_crossfade"),
    //% "(%1/infinity)"
    QT_TRID_NOOP("playlist.item.repeat_infinite"),
    //% "(%1/%2)-%3"
    QT_TRID_NOOP("playlist.item.repeat_finite"),
    //% "Playlist clip currently ON AIR"
    QT_TRID_NOOP("playlist.state.on_air"),
    //% "Ready for ON AIR."
    QT_TRID_NOOP("playlist.state.cue_ready"),
    //% "Preparing for ON AIR."
    QT_TRID_NOOP("playlist.state.cue_pending"),
    //% "Could not prepare the clip for ON AIR."
    QT_TRID_NOOP("playlist.state.cue_failed"),
    //% "Click a clip to select it, then click EDIT to load it. Selection alone does not take the clip on air."
    QT_TRID_NOOP("playlist.list.description"),
    //% "Tile view. Click a tile to take it ON AIR. Ctrl+Click selects and prepares it without taking it ON AIR."
    QT_TRID_NOOP("playlist.tiles.description"),
    //% "Playlist clip. Select it, then click EDIT to load it. Selection alone does not take the clip on air."
    QT_TRID_NOOP("playlist.item.description"),
    //% " State: %1."
    QT_TRID_NOOP("playlist.item.state_suffix"),
    //% " Color: %1."
    QT_TRID_NOOP("playlist.item.color_suffix"),
    //% " Separator below."
    QT_TRID_NOOP("playlist.item.separator_below_suffix"),
    //% "ON AIR ERROR"
    QT_TRID_NOOP("playlist.error.on_air"),
    //% "PREPARATION ERROR"
    QT_TRID_NOOP("playlist.error.cue"),

    //% "ON AIR"
    QT_TRID_NOOP("program.section"),
    //% "No file selected"
    QT_TRID_NOOP("program.file.none"),
    //% "Current on-air file: none"
    QT_TRID_NOOP("program.file.none_accessible"),
    //% "Current on-air file: %1"
    QT_TRID_NOOP("program.file.current_accessible"),
    //% "ON AIR ERROR"
    QT_TRID_NOOP("program.error.label"),
    //% "ERROR | %1"
    QT_TRID_NOOP("program.error.file_label"),
    //% "ON AIR error: %1"
    QT_TRID_NOOP("program.error.accessible"),
    //% "ON AIR actions"
    QT_TRID_NOOP("program.actions.accessible"),
    //% "ON AIR effect controls"
    QT_TRID_NOOP("program.effects.accessible"),
    //% "ON AIR transport controls"
    QT_TRID_NOOP("program.transport.accessible"),
    //% "OFF AIR"
    QT_TRID_NOOP("program.off_air"),
    //% "End ON AIR output"
    QT_TRID_NOOP("program.off_air.accessible"),
    //% "Toggle fade to black"
    QT_TRID_NOOP("program.ftb.accessible"),
    //% "Pause on-air playback"
    QT_TRID_NOOP("program.pause.accessible"),
    //% "Resume on-air playback"
    QT_TRID_NOOP("program.play.accessible"),
    //% "Play the ON AIR clip"
    QT_TRID_NOOP("program.play.tooltip"),
    //% "Pause ON AIR (%1: Play/Pause)"
    QT_TRID_NOOP("program.pause.shortcut_tooltip"),
    //% "Play ON AIR (%1: Play/Pause)"
    QT_TRID_NOOP("program.play.shortcut_tooltip"),
    //% "ON AIR seek bar"
    QT_TRID_NOOP("program.seek.accessible"),
    //% "ON AIR remaining timer panel"
    QT_TRID_NOOP("program.remaining.panel_accessible"),
    //% "REMAIN TIMER"
    QT_TRID_NOOP("program.remaining.title"),
    //% "ON AIR remaining time: %1"
    QT_TRID_NOOP("program.remaining.accessible"),
    //% "Total"
    QT_TRID_NOOP("program.remaining.total_mode"),
    //% "Toggle Total remaining time mode"
    QT_TRID_NOOP("program.remaining.total_mode.accessible"),
    //% "Show the remaining time to the Map Total arrival point"
    QT_TRID_NOOP("program.remaining.total_mode.tooltip"),
    //% "ON AIR Total remaining time: %1"
    QT_TRID_NOOP("program.remaining.total_accessible"),
    //% "ON AIR end mode panel"
    QT_TRID_NOOP("program.end_mode.panel_accessible"),
    //% "ON AIR end mode: %1"
    QT_TRID_NOOP("program.end_mode.accessible"),
    //% "ON AIR playback speed panel"
    QT_TRID_NOOP("program.playback_rate.panel_accessible"),
    //% "PLAYBACK SPEED"
    QT_TRID_NOOP("program.playback_rate.title"),
    //% "Set ON AIR playback speed to %1x"
    QT_TRID_NOOP("program.playback_rate.button.accessible"),
    //% "ON AIR audio controls"
    QT_TRID_NOOP("program.audio.accessible"),
    //% "Current clip post-fader audio level meter"
    QT_TRID_NOOP("program.item_meter.accessible"),
    //% "ON AIR audio level meter"
    QT_TRID_NOOP("program.master_meter.accessible"),
    //% "Current clip pre-fader input signal indicator"
    QT_TRID_NOOP("program.input_signal.accessible"),
    //% "MUTE"
    QT_TRID_NOOP("program.mute"),
    //% "ON AIR master mute"
    QT_TRID_NOOP("program.mute.accessible"),
    //% "Mute ON AIR"
    QT_TRID_NOOP("program.mute.tooltip"),
    //% "CLIP"
    QT_TRID_NOOP("program.item"),
    //% "MASTER"
    QT_TRID_NOOP("program.master"),
    //% "%1 %2 duration"
    QT_TRID_NOOP("program.manual_fade_duration.accessible"),
    //% "Turn DSK off and return it to the In point"
    QT_TRID_NOOP("program.dsk.off_tooltip"),
    //% "DSK is active; press to turn off"
    QT_TRID_NOOP("program.dsk.on_accessible"),
    //% "DSK ON queued: %1 (click to cancel)"
    QT_TRID_NOOP("program.dsk.queued_tooltip"),
    //% "DSK is preparing to turn on; press to cancel"
    QT_TRID_NOOP("program.dsk.queued_accessible"),
    //% "Preparing DSK: %1 (click to queue ON)"
    QT_TRID_NOOP("program.dsk.preparing_tooltip"),
    //% "DSK is preparing; press to turn on when ready"
    QT_TRID_NOOP("program.dsk.preparing_accessible"),
    //% "DSK error: %1"
    QT_TRID_NOOP("program.dsk.error_tooltip"),
    //% "DSK error: %1; press to retry with the selected clip"
    QT_TRID_NOOP("program.dsk.retry_accessible"),
    //% "DSK error: %1; select a valid playlist clip"
    QT_TRID_NOOP("program.dsk.select_accessible"),
    //% "Send the selected playlist clip to DSK"
    QT_TRID_NOOP("program.dsk.send_tooltip"),
    //% "Select a playlist clip to send to DSK"
    QT_TRID_NOOP("program.dsk.select_tooltip"),
    //% "DSK is inactive; press to show the selected clip"
    QT_TRID_NOOP("program.dsk.inactive_ready_accessible"),
    //% "DSK is inactive; select a playlist clip"
    QT_TRID_NOOP("program.dsk.inactive_accessible"),
    //% "Play the DSK clip"
    QT_TRID_NOOP("program.dsk.play.tooltip"),
    //% "Pause the DSK clip"
    QT_TRID_NOOP("program.dsk.pause.tooltip"),

    //% "In and Out markers are not set"
    QT_TRID_NOOP("range_markers.none"),
    //% "In marker: %1 ms; Out marker: not set; timeline before In is inactive"
    QT_TRID_NOOP("range_markers.in_only"),
    //% "In marker: %1 ms; Out marker: %2 ms; timeline before In and after Out is inactive"
    QT_TRID_NOOP("range_markers.both"),

    //% "Could not create the EDIT player (ON AIR will continue)"
    QT_TRID_NOOP("edit.error.player_create"),
    //% "Could not unload the clip from EDIT."
    QT_TRID_NOOP("edit.error.unload"),
    //% "Could not go to the EDIT In point."
    QT_TRID_NOOP("edit.error.go_in"),
    //% "Could not go to the EDIT Out point."
    QT_TRID_NOOP("edit.error.go_out"),
    //% "Could not determine the EDIT end position."
    QT_TRID_NOOP("edit.error.end_position"),
    //% "The EDIT player is unavailable (ON AIR will continue)"
    QT_TRID_NOOP("edit.error.player_unavailable"),
    //% "The file to load into EDIT could not be found."
    QT_TRID_NOOP("edit.error.file_missing"),
    //% "Failed to load the file into EDIT."
    QT_TRID_NOOP("edit.error.load"),
    //% "The In/Out points of a clip currently on air cannot be changed."
    QT_TRID_NOOP("edit.error.points_locked"),
    //% "Could not determine the current EDIT position."
    QT_TRID_NOOP("edit.error.current_position"),
    //% "Set the In/Out point within the media duration."
    QT_TRID_NOOP("edit.error.point_outside_media"),
    //% "Set the In point before the Out point and the end of the media."
    QT_TRID_NOOP("edit.error.in_order"),
    //% "Set the Out point after the In point."
    QT_TRID_NOOP("edit.error.out_order"),
    //% "Could not save the In/Out point."
    QT_TRID_NOOP("edit.error.save_points"),
    //% "Could not save the Start Mode."
    QT_TRID_NOOP("edit.error.save_start_mode"),
    //% "Could not save the End Mode."
    QT_TRID_NOOP("edit.error.save_end_mode"),
    //% "Could not save the GOTO destination."
    QT_TRID_NOOP("edit.error.save_goto_target"),
    //% "Could not save the repeat options."
    QT_TRID_NOOP("edit.error.save_repeat_options"),
    //% "Could not save the fade-in settings."
    QT_TRID_NOOP("edit.error.save_fade_in"),
    //% "Could not save the fade-out settings."
    QT_TRID_NOOP("edit.error.save_fade_out"),
    //% "Could not save the end crossfade settings."
    QT_TRID_NOOP("edit.error.save_end_crossfade"),
    //% "Could not save the nominal volume."
    QT_TRID_NOOP("edit.error.save_nominal"),
    //% "EDIT Play failed."
    QT_TRID_NOOP("edit.error.play"),
    //% "EDIT Pause failed."
    QT_TRID_NOOP("edit.error.pause"),
    //% "Failed to stop EDIT."
    QT_TRID_NOOP("edit.error.stop"),
    //% "Could not determine the EDIT scan position."
    QT_TRID_NOOP("edit.error.scan_position"),
    //% "Failed to prepare EDIT for rewind."
    QT_TRID_NOOP("edit.error.prepare_rewind"),
    //% "EDIT scan failed."
    QT_TRID_NOOP("edit.error.scan"),
    //% "Failed to restore normal EDIT playback."
    QT_TRID_NOOP("edit.error.restore_playback"),
    //% "EDIT seek failed."
    QT_TRID_NOOP("edit.error.seek"),
    //% "Only EDIT playback was stopped"
    QT_TRID_NOOP("edit.error.playback_only_stopped"),

    //% "A clip currently ON AIR cannot be deleted."
    QT_TRID_NOOP("program.warning.delete_on_air"),
    //% "A clip currently in DSK cannot be deleted."
    QT_TRID_NOOP("program.warning.delete_dsk"),
    //% "The clip cannot be deleted because DSK could not be turned off."
    QT_TRID_NOOP("program.warning.delete_dsk_off_failed"),
    //% "The clip cannot be deleted because its preparation could not be released."
    QT_TRID_NOOP("program.warning.delete_cue_release_failed"),
    //% "Failed to switch OFF AIR. The playback state was not changed."
    QT_TRID_NOOP("program.warning.off_air_failed"),
    //% "Select a clip to take ON AIR."
    QT_TRID_NOOP("program.warning.select_on_air_item"),
    //% "Could not take the selected clip ON AIR."
    QT_TRID_NOOP("program.warning.take_cue_failed"),
    //% "Cannot go ON AIR because the ON AIR audio output device could not be opened. Check the audio output settings and device connection."
    QT_TRID_NOOP("program.warning.audio_output_unavailable"),
    //% "The ON AIR audio output device is being prepared. Wait a moment and try ON AIR again."
    QT_TRID_NOOP("program.warning.audio_output_changing"),
    //% "Could not retrieve the playlist clip to take ON AIR."
    QT_TRID_NOOP("program.warning.retrieve_on_air_item"),
    //% "Could not retrieve the latest clip information when ON AIR started."
    QT_TRID_NOOP("program.warning.retrieve_on_air_latest"),
    //% "The clip was taken ON AIR, but Start Mode \"Play\" could not be started."
    QT_TRID_NOOP("program.warning.start_play_failed"),
    //% "Select a valid playlist clip to send to DSK."
    QT_TRID_NOOP("program.warning.select_dsk_item"),
    //% "Could not prepare the DSK clip."
    QT_TRID_NOOP("program.warning.dsk_cue_failed"),
    //% "Could not display DSK."
    QT_TRID_NOOP("program.warning.dsk_display_failed"),
    //% "Could not execute DSK End Mode \"Stop\"."
    QT_TRID_NOOP("program.warning.dsk_end_stop_failed"),
    //% "Could not execute DSK End Mode \"Pause\"."
    QT_TRID_NOOP("program.warning.dsk_end_pause_failed"),
    //% "Could not execute DSK End Mode \"Repeat\"."
    QT_TRID_NOOP("program.warning.dsk_end_repeat_failed"),
    //% "Could not execute DSK End Mode \"Next\"."
    QT_TRID_NOOP("program.warning.dsk_end_next_failed"),
    //% "Could not turn DSK off."
    QT_TRID_NOOP("program.warning.dsk_off_failed"),
    //% "A playback error occurred in DSK."
    QT_TRID_NOOP("program.warning.dsk_playback_error"),
    //% "Failed to seek to the In point before playback."
    QT_TRID_NOOP("program.warning.seek_in_failed"),
    //% "Playback failed."
    QT_TRID_NOOP("program.warning.playback_failed"),
    //% "Pause failed."
    QT_TRID_NOOP("program.warning.pause_failed"),
    //% "Playback rate change failed."
    QT_TRID_NOOP("program.warning.playback_rate_failed"),
    //% "Could not retrieve the latest playlist clip information during end processing."
    QT_TRID_NOOP("program.warning.retrieve_end_item"),
    //% "Could not execute End Mode \"Repeat\"."
    QT_TRID_NOOP("program.warning.end_repeat_failed"),
    //% "Could not execute End Mode \"Stop\"."
    QT_TRID_NOOP("program.warning.end_stop_failed"),
    //% "Could not execute End Mode \"Pause\"."
    QT_TRID_NOOP("program.warning.end_pause_failed"),
    //% "Could not execute End Mode \"Next\"."
    QT_TRID_NOOP("program.warning.end_next_failed"),
    //% "ON AIR seek failed."
    QT_TRID_NOOP("program.warning.seek_failed"),
    //% "GStreamer playback error."
    QT_TRID_NOOP("program.error.gstreamer_playback"),

    //% "Load a clip into EDIT before changing its In/Out points."
    QT_TRID_NOOP("edit.error.media_not_loaded"),
    //% "This clip's settings are locked. Its In/Out points cannot be changed."
    QT_TRID_NOOP("edit.error.points_settings_locked"),

    // View menu.
    //% "&View"
    QT_TRID_NOOP("menu.view"),
    //% "Fullscreen"
    QT_TRID_NOOP("menu.view.fullscreen"),
    //% "Always on Top"
    QT_TRID_NOOP("menu.view.fullscreen.always_on_top"),
    //% "Minimize"
    QT_TRID_NOOP("menu.view.fullscreen.minimize"),
    //% "Display Destination Window"
    QT_TRID_NOOP("menu.view.fullscreen.display_target_window"),
    //% "Audio Channels"
    QT_TRID_NOOP("settings.navigation.audio_channels"),
    //% "Multi-Output"
    QT_TRID_NOOP("settings.navigation.multi_output"),
    //% "Keystone"
    QT_TRID_NOOP("settings.navigation.keystone"),
    //% "Off (turn it on in Settings > Multi-Output)"
    QT_TRID_NOOP("menu.view.fullscreen.output_off"),
    //% "Not shown on a display (NDI)"
    QT_TRID_NOOP("menu.view.fullscreen.not_display"),
    //% "Controller"
    QT_TRID_NOOP("menu.view.controller"),
    //% "Full Screen"
    QT_TRID_NOOP("menu.view.controller.fullscreen"),
    // VidDeck projects.
    //% "New Project…"
    QT_TRID_NOOP("menu.file.new_project"),
    //% "Open Project…"
    QT_TRID_NOOP("menu.file.open_project"),
    //% "Save Project"
    QT_TRID_NOOP("menu.file.save_project"),
    //% "Save Project As…"
    QT_TRID_NOOP("menu.file.save_project_as"),
    //% "Project Folder…"
    QT_TRID_NOOP("menu.file.project_folder"),
    //% "Untitled"
    QT_TRID_NOOP("project.untitled"),
    //% "REMAIN"
    QT_TRID_NOOP("deck.time.mode.remaining"),
    //% "ELAPSED"
    QT_TRID_NOOP("deck.time.mode.elapsed"),
    //% "SRC TC"
    QT_TRID_NOOP("deck.time.mode.source_tc"),
    //% "Click to switch the time display: remaining time, elapsed time, or the source timecode"
    QT_TRID_NOOP("deck.time.mode.tooltip"),
    //% "%1 %2"
    QT_TRID_NOOP("deck.time.accessible"),
    //% "Step back one frame"
    QT_TRID_NOOP("deck.frame_back.tooltip"),
    //% "Step forward one frame"
    QT_TRID_NOOP("deck.frame_forward.tooltip"),
    //% "ELAPSED TIME"
    QT_TRID_NOOP("program.time.title.elapsed"),
    //% "SOURCE TIMECODE"
    QT_TRID_NOOP("program.time.title.source_tc"),
    //% "EDIT Step Back One Frame"
    QT_TRID_NOOP("settings.shortcuts.EditFrameBack"),
    //% "EDIT Step Forward One Frame"
    QT_TRID_NOOP("settings.shortcuts.EditFrameForward"),
    //% "ON AIR Step Back One Frame"
    QT_TRID_NOOP("settings.shortcuts.OnAirFrameBack"),
    //% "ON AIR Step Forward One Frame"
    QT_TRID_NOOP("settings.shortcuts.OnAirFrameForward"),
    //% "Duplicate Selected Clip"
    QT_TRID_NOOP("settings.shortcuts.DuplicateSelectedItem"),
    //% "Select Next Clip"
    QT_TRID_NOOP("settings.shortcuts.SelectNextItemTab"),
    //% "Select Previous Clip"
    QT_TRID_NOOP("settings.shortcuts.SelectPreviousItemTab"),
    //% "EDIT Play Backward (J)"
    QT_TRID_NOOP("settings.shortcuts.EditScanBackward"),
    //% "EDIT Stop (K)"
    QT_TRID_NOOP("settings.shortcuts.EditPause"),
    //% "EDIT Play (L)"
    QT_TRID_NOOP("settings.shortcuts.EditPlay"),
    //% "EDIT Go to In"
    QT_TRID_NOOP("settings.shortcuts.EditJumpIn"),
    //% "EDIT Go to Out"
    QT_TRID_NOOP("settings.shortcuts.EditJumpOut"),
    //% "EDIT Go to Start"
    QT_TRID_NOOP("settings.shortcuts.EditJumpStart"),
    //% "EDIT Go to End"
    QT_TRID_NOOP("settings.shortcuts.EditJumpEnd"),
    //% "EDIT Step Back Five Frames"
    QT_TRID_NOOP("settings.shortcuts.EditStep5Back"),
    //% "EDIT Step Forward Five Frames"
    QT_TRID_NOOP("settings.shortcuts.EditStep5Forward"),
    //% "Duplicate Clip"
    QT_TRID_NOOP("playlist.context.duplicate"),
    //% "Remove from Playlist"
    QT_TRID_NOOP("playlist.context.remove"),
    //% "Audio Channels"
    QT_TRID_NOOP("audio_channels.window_title"),
    //% "16CH Mixer"
    QT_TRID_NOOP("audio_channels.tab.mixer"),
    //% "Output Routing"
    QT_TRID_NOOP("audio_channels.tab.routing"),
    //% "EDIT: channel volume of the clip in EDIT (saved with the clip)"
    QT_TRID_NOOP("audio_channels.edit_section"),
    //% "ON AIR master: channel volume for every clip"
    QT_TRID_NOOP("audio_channels.onair_section"),
    //% "Media channels: %1"
    QT_TRID_NOOP("audio_channels.source_channels"),
    //% "No media"
    QT_TRID_NOOP("audio_channels.no_media"),
    //% "OFF"
    QT_TRID_NOOP("audio_channels.off"),
    //% "Reset to 0 dB"
    QT_TRID_NOOP("audio_channels.reset"),
    //% "2CH stereo (default): media channels 1/2 go to the ON AIR output L/R"
    QT_TRID_NOOP("routing.mode.stereo"),
    //% "Custom: choose where each of the 16 channels goes"
    QT_TRID_NOOP("routing.mode.custom"),
    //% "ON AIR output (%1)"
    QT_TRID_NOOP("routing.main_title"),
    //% "ON AIR output"
    QT_TRID_NOOP("routing.main_short"),
    //% "Media channels mixed into the ON AIR stereo output (columns 1-16, rows L/R)."
    QT_TRID_NOOP("routing.main_hint"),
    //% "Delay"
    QT_TRID_NOOP("routing.delay"),
    //% "Extra outputs: rows are sources (media channels 1-16, PGM stereo mix), columns are the output's channels."
    QT_TRID_NOOP("routing.matrix_hint"),
    //% "Output %1"
    QT_TRID_NOOP("routing.extra_title"),
    //% "Use"
    QT_TRID_NOOP("routing.enabled"),
    //% "Device"
    QT_TRID_NOOP("routing.device"),
    //% "Channels"
    QT_TRID_NOOP("routing.channels"),
    //% "Remove"
    QT_TRID_NOOP("routing.remove"),
    //% "Add Output"
    QT_TRID_NOOP("routing.add"),
    //% "Media %1"
    QT_TRID_NOOP("routing.source.deck"),
    //% "PGM L"
    QT_TRID_NOOP("routing.source.mix_l"),
    //% "PGM R"
    QT_TRID_NOOP("routing.source.mix_r"),
    //% "Sync between outputs"
    QT_TRID_NOOP("routing.sync_title"),
    //% "%1 (%2): delay %3 ms"
    QT_TRID_NOOP("routing.sync_line"),
    //% "Largest difference between outputs: %1 ms"
    QT_TRID_NOOP("routing.sync_spread"),
    //% "Align Delays"
    QT_TRID_NOOP("routing.align"),
    //% "All outputs share one clock, so only the delays differ. Sets every output to the largest delay. To compensate a device or room, measure its latency and add it to that output's delay."
    QT_TRID_NOOP("routing.align_hint"),
    //% "Apply"
    QT_TRID_NOOP("routing.apply"),
    //% "Applied."
    QT_TRID_NOOP("routing.applied"),
    //% "Saved. Changed devices, channel counts or added outputs take effect after VidDeck restarts."
    QT_TRID_NOOP("routing.restart_needed"),
    //% "System Default"
    QT_TRID_NOOP("routing.system_default"),
    //% "NDI (main NDI output)"
    QT_TRID_NOOP("routing.device_ndi"),
    //% "A/V %1 ms"
    QT_TRID_NOOP("system_load.av"),
    //% "Estimated audio/video offset of the ON AIR output (positive = sound later than picture). Green within EBU R37 (-40 to +60 ms). Display and speaker processing are not included."
    QT_TRID_NOOP("system_load.av_tooltip"),
    //% "Audio pipeline %1 ms + delays %2 ms, video path about %3 ms"
    QT_TRID_NOOP("system_load.av_detail"),
    //% "%1 ppm, error %2 ms"
    QT_TRID_NOOP("wordclock.values"),
    //% "Word clock synced (%1)"
    QT_TRID_NOOP("wordclock.synced"),
    //% "Word clock: the error is growing (%1). Still in sync."
    QT_TRID_NOOP("wordclock.caution"),
    //% "Word clock: close to the limit (%1). Beyond 25 ms it pulls in again, and the sound may click once."
    QT_TRID_NOOP("wordclock.near_limit"),
    //% "Word clock syncing... up to 3 min (%1)"
    QT_TRID_NOOP("wordclock.syncing"),
    //% "Syncing"
    QT_TRID_NOOP("wordclock.short.syncing"),
    //% "Word clock not synced: check the audio output device"
    QT_TRID_NOOP("wordclock.not_synced"),
    //% "The ON AIR audio output follows the word clock of the audio device. Right after VidDeck starts or the device changes, it takes up to 3 minutes to settle; a clip played then may have noise in its sound. Wait until this shows green (synced) before the show."
    QT_TRID_NOOP("wordclock.tooltip"),
    //% "IO Δ %1 ms"
    QT_TRID_NOOP("system_load.io"),
    //% "Largest audio timing difference between the ON AIR output and the extra outputs (Audio Channels > Output Routing)."
    QT_TRID_NOOP("system_load.io_tooltip"),
    //% "Drop %1"
    QT_TRID_NOOP("system_load.drop"),
    //% "Frames dropped since the current clip went ON AIR: frames missing in the decoded video plus fullscreen frames shown too long. Red when any frame was dropped."
    QT_TRID_NOOP("system_load.drop_tooltip"),
    //% "Word clock"
    QT_TRID_NOOP("footer.tip.wordclock"),
    //% "Redundancy (PRI / SEC)"
    QT_TRID_NOOP("footer.tip.sync"),
    //% "Lamps: green blinking slowly = in step; yellow blinking = catching up (not in step, SEEK, takeover not ready, or more than 2 frames apart); red = not connected or ON AIR differs. The ms value is how far the secondary is from the primary (+ = ahead). Messages are shown to the right."
    QT_TRID_NOOP("footer.tip.sync_description"),
    //% "PC %1% / VidDeck %2%"
    QT_TRID_NOOP("footer.tip.pair"),
    //% "OUT - fullscreen output"
    QT_TRID_NOOP("footer.tip.out"),
    //% "PV - ON AIR preview"
    QT_TRID_NOOP("footer.tip.preview"),
    //% "A/V - audio/video offset"
    QT_TRID_NOOP("footer.tip.av"),
    //% "IO Δ - audio timing between outputs"
    QT_TRID_NOOP("footer.tip.io"),
    //% "Drop - dropped frames"
    QT_TRID_NOOP("footer.tip.drop"),
    //% "Resolution: %1"
    QT_TRID_NOOP("footer.tip.resolution"),
    //% "Opens the settings."
    QT_TRID_NOOP("footer.tip.settings"),
    //% "Channel volume and output routing of up to 16 audio channels"
    QT_TRID_NOOP("audio_channels.button_tooltip"),
    //% "AUDIO"
    QT_TRID_NOOP("playlist.item.audio_label"),
    //% "None"
    QT_TRID_NOOP("playlist.item.audio_none"),
    //% "AUDIO CH"
    QT_TRID_NOOP("edit.audio_channels.title"),
    //% "EDIT media audio channels"
    QT_TRID_NOOP("edit.audio_channels.accessible"),
    //% "Media audio: %1 ch"
    QT_TRID_NOOP("edit.audio_channels.source"),
    //% "No audio"
    QT_TRID_NOOP("edit.audio_channels.none"),
    //% "Checked channels play. Default follows ON AIR: 2CH mode = channels 1/2, 16CH mode = every channel of the media. In 2CH mode odd channels go to L and even channels to R."
    QT_TRID_NOOP("edit.audio_channels.tooltip"),
    //% "Multi-Output"
    QT_TRID_NOOP("multi_output.window_title"),
    //% "Use multi-output (outputs 2 and 3; off: both are off)"
    QT_TRID_NOOP("multi_output.mode"),
    //% "Output 1 = ON AIR (fullscreen output)"
    QT_TRID_NOOP("multi_output.main_title"),
    //% "Keystone..."
    QT_TRID_NOOP("multi_output.keystone"),
    //% "Keystone: Output %1"
    QT_TRID_NOOP("multi_output.keystone_title"),
    //% "Drag the corners (or type the positions in % of the output). The output updates live. Reset returns to the full picture."
    QT_TRID_NOOP("multi_output.keystone_hint"),
    //% "Top left"
    QT_TRID_NOOP("multi_output.corner.top_left"),
    //% "Top right"
    QT_TRID_NOOP("multi_output.corner.top_right"),
    //% "Bottom right"
    QT_TRID_NOOP("multi_output.corner.bottom_right"),
    //% "Bottom left"
    QT_TRID_NOOP("multi_output.corner.bottom_left"),
    //% "Output %1"
    QT_TRID_NOOP("multi_output.output_title"),
    //% "Output to"
    QT_TRID_NOOP("multi_output.target"),
    //% "Monitor (fullscreen)"
    QT_TRID_NOOP("multi_output.target.monitor"),
    //% "NDI"
    QT_TRID_NOOP("multi_output.target.ndi"),
    //% "Monitor %1"
    QT_TRID_NOOP("multi_output.target.monitor_named"),
    //% "NDI \"%1\""
    QT_TRID_NOOP("multi_output.target.ndi_named"),
    //% "Audio"
    QT_TRID_NOOP("multi_output.audio"),
    //% "Output the deck audio"
    QT_TRID_NOOP("multi_output.audio_enabled"),
    //% "Sync with ON AIR"
    QT_TRID_NOOP("multi_output.sync"),
    //% "On: TAKE, PLAY, PAUSE, seek and OFF AIR follow the ON AIR deck; the file of this deck assigned to the ON AIR clip plays (no file = black). Off: operate this deck with its own buttons."
    QT_TRID_NOOP("multi_output.sync_tooltip"),
    //% "ON AIR clip"
    QT_TRID_NOOP("multi_output.column.on_air"),
    //% "Output %1"
    QT_TRID_NOOP("multi_output.column.this_output"),
    //% "Assign File..."
    QT_TRID_NOOP("multi_output.assign"),
    //% "Clear Assignment"
    QT_TRID_NOOP("multi_output.clear"),
    //% "BLACK"
    QT_TRID_NOOP("multi_output.black"),
    //% "Multi-output mode is off."
    QT_TRID_NOOP("multi_output.mode_off"),
    //% "Black"
    QT_TRID_NOOP("multi_output.state.idle"),
    //% "Loading"
    QT_TRID_NOOP("multi_output.state.loading"),
    //% "Paused"
    QT_TRID_NOOP("multi_output.state.paused"),
    //% "Playing"
    QT_TRID_NOOP("multi_output.state.playing"),
    //% "Ended"
    QT_TRID_NOOP("multi_output.state.ended"),
    //% "Error"
    QT_TRID_NOOP("multi_output.state.error"),
    //% "Enter an NDI name."
    QT_TRID_NOOP("multi_output.error.ndi_name"),
    //% "The selected monitor is not connected."
    QT_TRID_NOOP("multi_output.error.screen"),
    //% "Keystone per screen"
    QT_TRID_NOOP("multi_output.screens_title"),
    //% "Each monitor keeps its own keystone, in single and multi-output mode; it is used by whichever output is on that screen. While you adjust it, a crosshatch is shown on that screen."
    QT_TRID_NOOP("multi_output.screens_hint"),
    //% "Used by: %1"
    QT_TRID_NOOP("multi_output.screen_used_by"),
    //% "No output"
    QT_TRID_NOOP("multi_output.screen_unused"),
    //% "Corrected"
    QT_TRID_NOOP("multi_output.keystone_on"),
    //% "No correction"
    QT_TRID_NOOP("multi_output.keystone_off"),
    //% "Keystone: %1"
    QT_TRID_NOOP("multi_output.keystone_screen_title"),
    //% "Keystone: output 1 to %1"
    QT_TRID_NOOP("multi_output.keystone_program_title"),
    //% "Output 1 (%1)"
    QT_TRID_NOOP("multi_output.program_output"),
    //% "Keystone"
    QT_TRID_NOOP("keystone.window_title"),
    //% "Filler Content: emergency clips. Selecting a clip does not play it; TAKE replaces ON AIR with it."
    QT_TRID_NOOP("mal.title.tooltip"),
    //% "TAKE: replace ON AIR with the selected Filler Content clip (uses the ON AIR crossfade setting). No keyboard shortcut."
    QT_TRID_NOOP("mal.take.tooltip"),
    //% "RETURN: put the interrupted playlist clip back ON AIR from where it was interrupted (OFF AIR if nothing was on air)."
    QT_TRID_NOOP("mal.return.tooltip"),
    //% "EDIT"
    QT_TRID_NOOP("mal.context.edit"),
    //% "Add files to Filler Content..."
    QT_TRID_NOOP("mal.context.add"),
    //% "Remove from Filler Content"
    QT_TRID_NOOP("mal.context.remove"),
    //% "Remove clip"
    QT_TRID_NOOP("clip_remove.title"),
    //% "Remove \"%1\" from the playlist?"
    QT_TRID_NOOP("clip_remove.question"),
    //% "Remove \"%1\" from Filler Content?"
    QT_TRID_NOOP("clip_remove.question_filler"),
    //% "The media file itself is not deleted."
    QT_TRID_NOOP("clip_remove.detail"),
    //% "Remove"
    QT_TRID_NOOP("clip_remove.remove"),
    //% "Cancel"
    QT_TRID_NOOP("clip_remove.cancel"),
    //% "Clips cannot be moved while ON AIR. Go OFF AIR first."
    QT_TRID_NOOP("playlist.on_air.no_move"),
    //% "Clips cannot be removed while ON AIR. Go OFF AIR first."
    QT_TRID_NOOP("playlist.on_air.no_remove"),
    //% "Press again within 1 second to go OFF AIR."
    QT_TRID_NOOP("shortcut.off_air.press_again"),
    //% "Playlist-wide playback settings cannot be changed while ON AIR. Go OFF AIR first."
    QT_TRID_NOOP("playlist.on_air.no_bulk"),
    //% "Quit VidDeck"
    QT_TRID_NOOP("quit.on_air.title"),
    //% "A clip is ON AIR. Quit VidDeck anyway?"
    QT_TRID_NOOP("quit.on_air.question"),
    //% "The video and audio output stops."
    QT_TRID_NOOP("quit.on_air.detail"),
    //% "The output cannot be moved to another display while ON AIR."
    QT_TRID_NOOP("output.on_air.no_display_change"),
    //% "Add to Filler Content"
    QT_TRID_NOOP("mal.context.add_row"),
    //% "STANDBY = ON AIR"
    QT_TRID_NOOP("playlist.badge.same_standby"),
    //% "Thumbnails"
    QT_TRID_NOOP("mal.view.thumbnails"),
    //% "List"
    QT_TRID_NOOP("mal.view.list"),
    //% "Drop files or playlist clips here.\nDouble-click a clip to EDIT it."
    QT_TRID_NOOP("mal.empty"),
    //% "Size (aspect locked)"
    QT_TRID_NOOP("multi_output.keystone_size"),
    //% "Scales the corrected picture about its centre without changing its aspect ratio. 100% = the current shape."
    QT_TRID_NOOP("multi_output.keystone_size_tooltip"),
    //% "Output 1 is the ON AIR fullscreen output. Keystone: Settings > Keystone."
    QT_TRID_NOOP("multi_output.main_hint_window"),
    //% "Fullscreen output is on: %1"
    QT_TRID_NOOP("multi_output.main_screen"),
    //% "Multi-output · clip %1"
    QT_TRID_NOOP("multi_output.bar_title"),
    //% "Select a clip to assign files to outputs 2 and 3."
    QT_TRID_NOOP("multi_output.bar_no_row"),
    //% "Choose file… (or drop a file here)"
    QT_TRID_NOOP("multi_output.bar_choose"),
    //% "Same as ON AIR"
    QT_TRID_NOOP("multi_output.bar_same"),
    //% "Black"
    QT_TRID_NOOP("multi_output.bar_black"),
    //% "Multi-Output"
    QT_TRID_NOOP("multi_output.context_menu"),
    //% "Output %1: Choose File…"
    QT_TRID_NOOP("multi_output.context_assign"),
    //% "Output %1: Same File as ON AIR"
    QT_TRID_NOOP("multi_output.context_same"),
    //% "Output %1: Black (Clear)"
    QT_TRID_NOOP("multi_output.context_clear"),
    //% "— Empty —"
    QT_TRID_NOOP("multi_output.cell.empty"),
    //% "NO CLIP (black)"
    QT_TRID_NOOP("multi_output.monitor.no_clip"),
    //% "No clip (black)"
    QT_TRID_NOOP("multi_output.timer.black"),
    //% "Output off (turn it on in Multi-Output)"
    QT_TRID_NOOP("multi_output.timer.off"),
    //% "Double-click: EDIT\nRight-click: details, SOLO, replace"
    QT_TRID_NOOP("multi_output.tip.cell"),
    //% "OUT %1: empty (black)\nDouble-click or right-click to choose a file"
    QT_TRID_NOOP("multi_output.tip.empty_cell"),
    //% "START MODE: %1\n%2\nClick to switch (PLAY / PAUSE)"
    QT_TRID_NOOP("multi_output.tip.start"),
    //% "The row starts playing at ON AIR."
    QT_TRID_NOOP("multi_output.tip.start_play"),
    //% "The row waits paused at ON AIR."
    QT_TRID_NOOP("multi_output.tip.start_pause"),
    //% "END MODE: %1\n%2\nClick to change (STOP / PAUSE / REPEAT / NEXT)"
    QT_TRID_NOOP("multi_output.tip.end"),
    //% "Stops at the end of the row (black)."
    QT_TRID_NOOP("multi_output.tip.end_stop"),
    //% "Pauses at the end of the row."
    QT_TRID_NOOP("multi_output.tip.end_pause"),
    //% "Plays the row again from the start."
    QT_TRID_NOOP("multi_output.tip.end_repeat"),
    //% "Goes on with the next row."
    QT_TRID_NOOP("multi_output.tip.end_next"),
    //% "Jumps to the GOTO destination (set in EDIT)."
    QT_TRID_NOOP("multi_output.tip.end_goto"),
    //% "MULTI: outputs 1-3 play the three columns of each row together.\nRight-click: Multi-Output settings."
    QT_TRID_NOOP("video_output.multi_tooltip"),
    //% "SINGLE: ON AIR on output 1 only.\nRight-click: Multi-Output settings."
    QT_TRID_NOOP("video_output.single_tooltip"),
    //% "OUT %1 · %2  %3"
    QT_TRID_NOOP("multi_output.menu.title"),
    //% "Open in EDIT	Double-click"
    QT_TRID_NOOP("multi_output.menu.edit"),
    //% "Play Only This Clip (SOLO)"
    QT_TRID_NOOP("multi_output.menu.solo"),
    //% "ON AIR Only This Clip (OUT 2 / OUT 3 keep playing)"
    QT_TRID_NOOP("multi_output.menu.solo_out1"),
    //% "Stop SOLO"
    QT_TRID_NOOP("multi_output.menu.solo_stop"),
    //% "Choose File..."
    QT_TRID_NOOP("multi_output.menu.replace"),
    //% "Same File as OUT 1"
    QT_TRID_NOOP("multi_output.menu.same"),
    //% "Make Empty (black)"
    QT_TRID_NOOP("multi_output.menu.clear"),
    //% "Duplicate Row	Ctrl+D"
    QT_TRID_NOOP("multi_output.menu.duplicate_row"),
    //% "Remove Row	Delete"
    QT_TRID_NOOP("multi_output.menu.remove_row"),
    //% "OUT %1 is off (turn it on in Multi-Output)"
    QT_TRID_NOOP("multi_output.menu.output_off"),
    //% "How this clip plays in its MULTI row"
    QT_TRID_NOOP("edit.row.accessible"),
    //% "Start"
    QT_TRID_NOOP("edit.row.start"),
    //% "Row %1 / this clip %2"
    QT_TRID_NOOP("edit.row.info"),
    //% "(longest: sets the row length)"
    QT_TRID_NOOP("edit.row.longest"),
    //% "plays %1 - %2, black before and after"
    QT_TRID_NOOP("edit.row.span"),
    //% "repeats until the row ends"
    QT_TRID_NOOP("edit.row.repeat"),
    //% "ONCE: plays one time from Start (time from the start of the row). Black before and after."
    QT_TRID_NOOP("edit.row.once_tooltip"),
    //% "REPEAT: plays again and again until the longest clip of the row ends."
    QT_TRID_NOOP("edit.row.repeat_tooltip"),
    //% "Time from the start of the row (the longest clip's IN) at which this clip starts. Empty = 0."
    QT_TRID_NOOP("edit.row.start_tooltip"),
    //% "Row length"
    QT_TRID_NOOP("edit.row.length"),
    //% "LONGEST: the row runs until its longest clip ends. When OUT 2 / OUT 3 is longer, OUT 1 follows ONCE / REPEAT, END MODE runs at the end of the row and the row cuts to the next (no Fade Out / Crossfade)."
    QT_TRID_NOOP("edit.row.length_longest_tooltip"),
    //% "OUT 1: the row ends with this clip. Longer OUT 2 / OUT 3 clips are cut there; END MODE, Fade Out and Crossfade work as in a normal row."
    QT_TRID_NOOP("edit.row.length_out1_tooltip"),
    //% "(the row ends with OUT 1)"
    QT_TRID_NOOP("edit.row.out1_ends"),
    //% "plays %1 - %2, cut at the end of the row"
    QT_TRID_NOOP("edit.row.cut"),
    //% "PLAYOUT"
    QT_TRID_NOOP("settings.nav_group.basic"),
    //% "VIDEO"
    QT_TRID_NOOP("settings.nav_group.video"),
    //% "AUDIO"
    QT_TRID_NOOP("settings.nav_group.audio"),
    //% "CONTROL & INTEGRATION"
    QT_TRID_NOOP("settings.nav_group.control"),
    //% "SYSTEM"
    QT_TRID_NOOP("settings.nav_group.system"),
    //% "EDIT preview (PFL) channels on the PFL device:"
    QT_TRID_NOOP("routing.pfl_pair"),
    //% "The PFL device is chosen in Settings > Audio OUTPUT. Pairs above 1/2 need a multichannel device; the pair is limited to the device's channels."
    QT_TRID_NOOP("routing.pfl_pair_tooltip"),
    //% "Project name"
    QT_TRID_NOOP("project.name_prompt"),
    //% "The name is empty or contains characters that cannot be used in a file name ( < > : \" / \\ | ? * )."
    QT_TRID_NOOP("project.name_invalid"),
    //% "Choose the Project Folder"
    QT_TRID_NOOP("project.choose_folder"),
    //% "Could not use the folder: %1"
    QT_TRID_NOOP("project.folder_failed"),
    //% "Projects"
    QT_TRID_NOOP("project.launcher_title"),
    //% "Choose a project to start with"
    QT_TRID_NOOP("project.launcher_heading_startup"),
    //% "Open a project"
    QT_TRID_NOOP("project.launcher_heading"),
    //% "Change Folder…"
    QT_TRID_NOOP("project.change_folder"),
    //% "Project folder: %1"
    QT_TRID_NOOP("project.folder_label"),
    //% "New Project…"
    QT_TRID_NOOP("project.new"),
    //% "Open"
    QT_TRID_NOOP("project.open"),
    //% "Start Without a Project"
    QT_TRID_NOOP("project.start_empty"),
    //% "No projects in this folder yet."
    QT_TRID_NOOP("project.none"),
    //% "A project named \"%1\" already exists."
    QT_TRID_NOOP("project.exists"),
    //% "Replace the existing project \"%1\"?"
    QT_TRID_NOOP("project.overwrite"),
    //% "Unsaved Changes"
    QT_TRID_NOOP("project.unsaved_title"),
    //% "Save the changes to \"%1\"?"
    QT_TRID_NOOP("project.unsaved_question"),
    //% "A clip is ON AIR. Go OFF AIR, then create the new project."
    QT_TRID_NOOP("project.new_on_air"),
    //% "Save \"%1\" before creating a new project?"
    QT_TRID_NOOP("project.new_save_question"),
    //% "Could not save the project."
    QT_TRID_NOOP("project.save_failed"),
    //% "Saved the project \"%1\"."
    QT_TRID_NOOP("project.saved"),
    //% "Could not open the project."
    QT_TRID_NOOP("project.open_failed"),
    //% "Opened the project \"%1\"."
    QT_TRID_NOOP("project.opened"),
    //% "Thumbnail frame of the playlist and Filler Content"
    QT_TRID_NOOP("edit.thumbnail.accessible"),
    //% "Set Thumb"
    QT_TRID_NOOP("edit.thumbnail.current"),
    //% "Use the frame at the current EDIT position as the playlist and Filler Content thumbnail."
    QT_TRID_NOOP("edit.thumbnail.current.tooltip"),
    //% "Auto Thumb"
    QT_TRID_NOOP("edit.thumbnail.auto"),
    //% "Back to the automatic thumbnail (near the start, skipping black)."
    QT_TRID_NOOP("edit.thumbnail.auto.tooltip"),
    //% "Auto"
    QT_TRID_NOOP("edit.thumbnail.auto_value"),
    //% "Thumbnail position (hh:mm:ss.cc). Leave empty for automatic."
    QT_TRID_NOOP("edit.thumbnail.time.tooltip"),
    //% "Resumed from sleep or hibernation. Restart VidDeck to make video and audio playback stable again."
    QT_TRID_NOOP("resume.banner.message"),
    //% "The display configuration changed (a display was connected or disconnected, or a resolution changed). Restart VidDeck to make video and audio playback stable again."
    QT_TRID_NOOP("resume.banner.display_message"),
    //% "The GPU used for the ON AIR output was reset or removed. Restart VidDeck to restore video output."
    QT_TRID_NOOP("resume.banner.gpu_message"),
    //% "The audio output device changed. Audio continues on the new default device; restart VidDeck to make playback stable again."
    QT_TRID_NOOP("resume.banner.audio_message"),
    //% "The ON AIR audio output device was disconnected. Reconnect it or choose another device in Settings > Audio OUTPUT, then restart VidDeck to make playback stable again."
    QT_TRID_NOOP("resume.banner.audio_lost_message"),
    //% "Restart"
    QT_TRID_NOOP("resume.banner.restart"),
    //% "Later"
    QT_TRID_NOOP("resume.banner.later"),
    //% "Restart the application later."
    QT_TRID_NOOP("resume.banner.later_message"),
    //% "Restart VidDeck"
    QT_TRID_NOOP("resume.restart.title"),
    //% "ON AIR is playing. Restarting stops the output. Restart now?"
    QT_TRID_NOOP("resume.restart.on_air"),
    //% "Could not start VidDeck again. Start it from the Start menu."
    QT_TRID_NOOP("resume.restart.failed"),
    // VidDeck playlist card metadata labels.
    //% "DUR"
    QT_TRID_NOOP("playlist.item.duration_label"),
    //% "RES"
    QT_TRID_NOOP("playlist.item.resolution_label"),
    // VidDeck playlist card state labels.
    //% "ON AIR"
    QT_TRID_NOOP("playlist.status.on_air"),
    //% "Standby ready"
    QT_TRID_NOOP("playlist.status.cue_ready"),
    //% "Standing by…"
    QT_TRID_NOOP("playlist.status.cue_pending"),
    //% "Standby failed"
    QT_TRID_NOOP("playlist.status.cue_failed"),
    // VidDeck level meter settings.
    //% "Level Meters"
    QT_TRID_NOOP("settings.meter.title"),
    //% "Display unit"
    QT_TRID_NOOP("settings.meter.unit"),
    //% "Reference level"
    QT_TRID_NOOP("settings.meter.alignment"),
    //% "-20 dBFS = +4 dBu (SMPTE RP 155 / ARIB, Japan), loudness target -24 LKFS"
    QT_TRID_NOOP("settings.meter.alignment.smpte"),
    //% "-18 dBFS = 0 dBu (EBU R68), loudness target -23 LUFS"
    QT_TRID_NOOP("settings.meter.alignment.ebu"),
    //% "Sound pressure at the reference level"
    QT_TRID_NOOP("settings.meter.spl"),
    //% "Each meter shows its level in the selected unit below the bars, and the white line marks the reference level (the loudness target in LUFS/LKFS). Fader values stay in dB because they are gain changes, not levels. VU moves slowly on the average level (about 300 ms), with 0 VU at the reference level; the lamp at the top lights when a peak goes above the permitted maximum."
    QT_TRID_NOOP("settings.meter.description"),
    // VidDeck input control window.
    // VidDeck preview guides.
    //% "Preview Guides"
    QT_TRID_NOOP("menu.view.guides"),
    //% "Show on EDIT Preview"
    QT_TRID_NOOP("menu.view.guides.edit"),
    //% "Show on ON AIR Preview (OUT 1-3 in MULTI)"
    QT_TRID_NOOP("menu.view.guides.on_air"),
    //% "4:3 Frame"
    QT_TRID_NOOP("menu.view.guides.ratio_4_3"),
    //% "1:1 Frame"
    QT_TRID_NOOP("menu.view.guides.ratio_1_1"),
    //% "9:16 Frame (Vertical)"
    QT_TRID_NOOP("menu.view.guides.ratio_9_16"),
    //% "2.39:1 Frame (Cinema)"
    QT_TRID_NOOP("menu.view.guides.ratio_2_39"),
    //% "Action / Title Safe (93% / 90%)"
    QT_TRID_NOOP("menu.view.guides.safe_areas"),
    //% "Rule of Thirds"
    QT_TRID_NOOP("menu.view.guides.thirds"),
    //% "Center Mark"
    QT_TRID_NOOP("menu.view.guides.center"),
    QT_TRID_NOOP("menu.view.guides.adaptive"),
    // VidDeck 1.36.12: counters on the ON AIR preview.
    //% "ON AIR Preview: Timecode"
    QT_TRID_NOOP("menu.view.guides.counter_tc"),
    //% "ON AIR Preview: Remaining Time"
    QT_TRID_NOOP("menu.view.guides.counter_remain"),
    //% "ON AIR Preview: Total Remaining"
    QT_TRID_NOOP("menu.view.guides.counter_total"),
    //% "ON AIR Preview: Same as REMAIN TIMER"
    QT_TRID_NOOP("menu.view.guides.counter_timer"),
    //% "REMAIN"
    QT_TRID_NOOP("preview.counter.remain"),
    //% "TOTAL"
    QT_TRID_NOOP("preview.counter.total"),
    // VidDeck 1.38.0: preview output.
    //% "Preview Output"
    QT_TRID_NOOP("settings.navigation.preview_output"),
    //% "Shows the ON AIR picture with the preview counters full screen on PC screens and/or sends it as its own NDI source, at the same frame rate and resolution as OUT 1. The counters are the ones ticked in View > Preview Guides. No audio is sent."
    QT_TRID_NOOP("settings.preview_output.description"),
    //% "Screens"
    QT_TRID_NOOP("settings.preview_output.screens"),
    //% " (in use by the Controller or OUT 1)"
    QT_TRID_NOOP("settings.preview_output.screen_in_use"),
    //% "Show guides"
    QT_TRID_NOOP("settings.preview_output.guides"),
    //% "A ticked screen shows the preview full screen. Screens used by the Controller or OUT 1 cannot be chosen; if one of them moves there later, the preview leaves that screen."
    QT_TRID_NOOP("settings.preview_output.screen_note"),
    //% "NDI"
    QT_TRID_NOOP("settings.preview_output.ndi"),
    //% "Send as NDI"
    QT_TRID_NOOP("settings.preview_output.ndi_enabled"),
    //% "NDI source name"
    QT_TRID_NOOP("settings.preview_output.ndi_name"),
    //% "The NDI add-on is not installed."
    QT_TRID_NOOP("settings.preview_output.ndi_no_addon"),
    //% "Off"
    QT_TRID_NOOP("settings.preview_output.ndi_off"),
    //% "Error: %1"
    QT_TRID_NOOP("settings.preview_output.ndi_error"),
    //% "Sending as \"%1\" (%2 frames)"
    QT_TRID_NOOP("settings.preview_output.ndi_running"),
    //% "Starting…"
    QT_TRID_NOOP("settings.preview_output.ndi_starting"),
    // VidDeck 1.39.0: NDI destinations (ndi_outputs.h).
    //% "None"
    QT_TRID_NOOP("ndi_outputs.none"),
    //% "%1 (used by %2)"
    QT_TRID_NOOP("ndi_outputs.used_by"),
    //% "ON AIR (OUT 1)"
    QT_TRID_NOOP("ndi_outputs.source.on_air"),
    //% "Preview Output"
    QT_TRID_NOOP("ndi_outputs.source.preview"),
    //% "NDI destination"
    QT_TRID_NOOP("ndi_outputs.destination"),
    //% "NDI destinations are added, renamed and removed in Settings > NDI."
    QT_TRID_NOOP("ndi_outputs.managed_note"),
    //% "NDI destinations"
    QT_TRID_NOOP("ndi_outputs.list_group"),
    //% "Each destination is one NDI source on the network, under this name. Double-click a name to rename it."
    QT_TRID_NOOP("ndi_outputs.list_note"),
    //% "Add…"
    QT_TRID_NOOP("ndi_outputs.add"),
    //% "Rename…"
    QT_TRID_NOOP("ndi_outputs.rename"),
    //% "Remove"
    QT_TRID_NOOP("ndi_outputs.remove"),
    //% "NDI source name:"
    QT_TRID_NOOP("ndi_outputs.name_prompt"),
    //% "Enter a name (up to 200 characters) that no other destination uses."
    QT_TRID_NOOP("ndi_outputs.name_invalid"),
    //% "\"%1\" is used by %2. If you remove it, %2 stops sending NDI. Remove it?"
    QT_TRID_NOOP("ndi_outputs.remove_confirm"),
    //% "Outputs"
    QT_TRID_NOOP("ndi_outputs.assign_group"),
    //% "Choose the destination each output sends to. A destination serves one output: choosing it for another output takes it from the first. The same choice is in Settings > Multi-Output and Settings > Preview Output. OUT 2 / OUT 3 send NDI together with their display."
    QT_TRID_NOOP("ndi_outputs.assign_note"),
    //% "Not sending"
    QT_TRID_NOOP("ndi_outputs.unassigned"),
    //% "Sends while multi-output and this output are on."
    QT_TRID_NOOP("ndi_outputs.aux_state"),
    //% "ON AIR (OUT 1) details"
    QT_TRID_NOOP("ndi_outputs.on_air_group"),
    //% "ON AIR has no NDI destination."
    QT_TRID_NOOP("ndi_outputs.on_air_off"),
    QT_TRID_NOOP("ndi_outputs.enable_note"),
    QT_TRID_NOOP("ndi_outputs.remove_in_use"),
    //% "Display"
    QT_TRID_NOOP("multi_output.display"),
    // VidDeck 1.15: Stream Deck.
    //% "Mute the ON AIR clip (toggle)"
    QT_TRID_NOOP("midi.ToggleItemMute"),
    //% "Stream Deck"
    QT_TRID_NOOP("streamdeck.title"),
    //% "Operate VidDeck from an Elgato Stream Deck connected by USB. VidDeck controls the device directly, so the Elgato Stream Deck software is not needed. Quit it while VidDeck uses the device."
    QT_TRID_NOOP("streamdeck.description"),
    //% "Device"
    QT_TRID_NOOP("streamdeck.group.device"),
    //% "Key layout"
    QT_TRID_NOOP("streamdeck.group.layout"),
    //% "Use Stream Deck"
    QT_TRID_NOOP("streamdeck.enable"),
    //% "Brightness"
    QT_TRID_NOOP("streamdeck.brightness"),
    //% "Stream Deck control is not available."
    QT_TRID_NOOP("streamdeck.status.unavailable"),
    //% "Stream Deck control is off. Turn on “Use Stream Deck” and save."
    QT_TRID_NOOP("streamdeck.status.disabled"),
    //% "No Stream Deck detected."
    QT_TRID_NOOP("streamdeck.status.none"),
    //% "Connected: %1"
    QT_TRID_NOOP("streamdeck.status.connected"),
    //% "Could not open %1"
    QT_TRID_NOOP("streamdeck.status.open_failed"),
    //% "The Elgato Stream Deck software (StreamDeck.exe) is running. Quit it, including from the notification area, so that it does not change the keys while VidDeck controls the device."
    QT_TRID_NOOP("streamdeck.elgato_running"),
    //% "Model"
    QT_TRID_NOOP("streamdeck.model"),
    //% "%1 (connected)"
    QT_TRID_NOOP("streamdeck.model_connected"),
    //% "Page"
    QT_TRID_NOOP("streamdeck.page"),
    //% "Page %1"
    QT_TRID_NOOP("streamdeck.page_number"),
    //% "Add page"
    QT_TRID_NOOP("streamdeck.add_page"),
    //% "Remove page"
    QT_TRID_NOOP("streamdeck.remove_page"),
    //% "Key %1 action"
    QT_TRID_NOOP("streamdeck.key_action"),
    //% "Key %1"
    QT_TRID_NOOP("streamdeck.key_number"),
    //% "Dials"
    QT_TRID_NOOP("streamdeck.dials"),
    //% "Dial %1"
    QT_TRID_NOOP("streamdeck.dial_number"),
    //% "Click a key to choose its action. The keys look the same as on the device, so they also work as a preview when no device is connected."
    QT_TRID_NOOP("streamdeck.help.keys"),
    //% "Click a key to choose its action. The two touch keys under the screen switch pages, and the screen shows the ON AIR clip and its remaining time."
    QT_TRID_NOOP("streamdeck.help.neo"),
    //% "Click a key to choose its action. Turn a dial to change its volume (1 dB per step, 3 dB below -20 dB) and push it to return to 0 dB. Swipe the touch strip left or right to switch pages."
    QT_TRID_NOOP("streamdeck.help.plus"),
    //% "Reset this model to defaults"
    QT_TRID_NOOP("streamdeck.reset_layout"),
    //% "Changes are not saved yet."
    QT_TRID_NOOP("streamdeck.pending"),
    //% "Saved."
    QT_TRID_NOOP("streamdeck.saved"),
    //% "Nothing"
    QT_TRID_NOOP("streamdeck.action.none"),
    //% "Next page"
    QT_TRID_NOOP("streamdeck.action.page_next"),
    //% "Previous page"
    QT_TRID_NOOP("streamdeck.action.page_previous"),
    // VidDeck 1.16: EDIT Apply.
    //% "Apply"
    QT_TRID_NOOP("edit.apply"),
    //% "Save the EDIT settings to the clip and clear EDIT. Settings changed in EDIT are not saved until you click Apply."
    QT_TRID_NOOP("edit.apply.tooltip"),
    //% "Could not apply the EDIT settings to the clip."
    QT_TRID_NOOP("edit.error.apply_failed"),
    //% "The In/Out points cannot be changed while the clip is on air. Apply again after it ends."
    QT_TRID_NOOP("edit.error.apply_points_locked"),
    //% "The clip on air cannot be edited in EDIT. Edit it after it goes off air."
    QT_TRID_NOOP("edit.error.on_air_clip"),
    //% "Set Start"
    QT_TRID_NOOP("edit.show_time.start"),
    //% "Set End"
    QT_TRID_NOOP("edit.show_time.end"),
    //% "Set the ShowTime Start"
    QT_TRID_NOOP("edit.show_time.start.accessible"),
    //% "Set the ShowTime End"
    QT_TRID_NOOP("edit.show_time.end.accessible"),
    //% "ShowTime Start: the counters (remaining and elapsed time) count from here. Before it they count up from minus. Playback still starts at IN."
    QT_TRID_NOOP("edit.show_time.start.tooltip"),
    //% "ShowTime End: the counters reach 0 here and keep counting in red until OUT. Playback still ends at OUT."
    QT_TRID_NOOP("edit.show_time.end.tooltip"),
    //% "ShowTime Start time"
    QT_TRID_NOOP("edit.show_time.start_time.accessible"),
    //% "ShowTime End time"
    QT_TRID_NOOP("edit.show_time.end_time.accessible"),
    //% "ShowTime position (hh:mm:ss.cc). Leave empty to follow IN / OUT."
    QT_TRID_NOOP("edit.show_time.time.tooltip"),
    //% "Set the ShowTime Start at or after IN and before End."
    QT_TRID_NOOP("edit.show_time.error.start"),
    //% "Set the ShowTime End after Start and at or before OUT."
    QT_TRID_NOOP("edit.show_time.error.end"),
    //% "The clip went on air before its In/Out change was applied. The other EDIT settings were applied; the In/Out points were not changed."
    QT_TRID_NOOP("edit.error.auto_apply_points"),
    //% "Audio Only"
    QT_TRID_NOOP("project.audio_only"),
    //% "Plays out audio only: nothing is sent to external video outputs (ON AIR fullscreen, outputs 2/3, NDI) and switchers are not controlled. Video files can still be added; their audio is played. This cannot be changed after the project is created."
    QT_TRID_NOOP("project.audio_only_description"),
    //% "[Audio Only]"
    QT_TRID_NOOP("project.audio_only_marker"),
    //% "This project is Audio Only. External video output is not available."
    QT_TRID_NOOP("project.audio_only_note"),
});

} // namespace

namespace vtrpon {

QString uiText(const char *id, int n) { return qtTrId(id, n); }

QStringList knownUiTextIds() {
  QStringList ids;
  ids.reserve(static_cast<qsizetype>(kUiTextIds.size()));
  for (const char *id : kUiTextIds) {
    ids.append(QString::fromLatin1(id));
  }
  return ids;
}

LocalizedText::LocalizedText(const char *id) : id_(id) {}

LocalizedText LocalizedText::fromRaw(const QString &text) {
  LocalizedText result;
  result.rawText_ = text;
  return result;
}

LocalizedText LocalizedText::arg(const QString &value) const {
  LocalizedText result = *this;
  result.arguments_.append(value);
  return result;
}

LocalizedText LocalizedText::arg(qint64 value) const {
  return arg(QString::number(value));
}

LocalizedText LocalizedText::arg(int value) const {
  return arg(QString::number(value));
}

QString LocalizedText::resolve() const {
  if (id_.isEmpty()) {
    // VidDeck 1.18.1: runtime messages built in English.
    return localizeRuntimeText(rawText_);
  }
  QString result = uiText(id_.constData());
  for (const QString &argument : arguments_) {
    result = result.arg(argument);
  }
  return result;
}

bool LocalizedText::isEmpty() const {
  return id_.isEmpty() && rawText_.isEmpty();
}

} // namespace vtrpon
