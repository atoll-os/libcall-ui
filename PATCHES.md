# Atoll's patches to libcall-ui

`atoll-51` is upstream's [libcall-ui](https://gitlab.gnome.org/World/Phosh/libcall-ui) at `3a2044f8`
(the revision GNOME Calls `v51.1` pins as its meson wrap) plus the commits below. Atoll's
[calls fork](https://github.com/atoll-os/calls) points its wrap here. The goal: the speaker button of a
call on a phone whose UCM "Voice Call" verb has the earpiece and the loudspeaker as separate card
profiles (OnePlus 6T) moves the call between them. callaudiod only switches the port inside the active
sink, never the card profile.

Every commit is written to go upstream; offering one there is done by hand, not by an agent. None of
this is tested on a phone yet; the tests below run without one.

| Commit | From | State |
| --- | --- | --- |
| `88ca71c` Move to generic audio handler interface | upstream `main` (`8016a47`) | in upstream, cherry-picked because the pin is older |
| `5b2359e` CuiAudioHandler: note that all iface methods ... | upstream `main` (`0f0bf37`) | in upstream, cherry-picked |
| `24909e1` .. `fda63fc` (9 commits: Add wireplumber audio handler ... clear cancellable in dispose itself) | [MR 104](https://gitlab.gnome.org/World/Phosh/libcall-ui/-/merge_requests/104) by Bharadwaj Raju, unchanged | draft upstream, cherry-picked in order |
| `2f34926` audio-routing: choose the voice call profile | Atoll | pure function plus test, no WirePlumber needed |
| `109da76` audio-profile-pod: read a profile from WirePlumber | Atoll | test builds the pods as PipeWire sends them |
| `198f29f` wireplumber: only switch a device in a call | Atoll | uses the choice; waits for the device list |
| `bbaf0f8` wireplumber: put the default sink back | Atoll | restores the configured default sink |
| `1375b46` wireplumber: keep the mic mute across a switch | Atoll | |
| `b2affad` audio-routing: tell if WirePlumber routes calls | Atoll | WirePlumber newer than 0.5.10, as callaudiod checks |
| `8d46ce9` main: use the WirePlumber handler where it routes | Atoll | `CUI_AUDIO_HANDLER=callaudiod\|wireplumber` overrides |
| `36ee25f` wireplumber: do a mic mute asked for too early | Atoll | |
| `4b82cb1` config: define HAVE_WIREPLUMBER in cui-config.h | Atoll | without it `cui_init ()` never took the WirePlumber handler; the pod test fails to compile without it |
| `1ab2f5a` wireplumber: keep a sink chosen during the call | Atoll | a headset that connects in the call keeps the output |
| `fe3a02b` keypad: Use the whole width | Atoll | |
| `6b54eda` call: Hold a call, and say that something failed | Atoll | the interface for hold and for errors |
| `69d2053` audio-handler: Know the state and the outputs | Atoll | |
| `982186c` Add a slider to answer or decline a call | Atoll | |
| `63e0908` call-display: Make it fit a phone | Atoll | hang up is inside of the window at every size; `tests/test-display.c` |
| `a0cbd74` po: German for the new call display | Atoll | |
| `8cac85a` answer-slider: Make it fit large text | Atoll | |
| `70c69bc` dialpad: Notify when the number changes | Atoll | Calls suggests contacts while a number is typed |
| `5e2a250` dialpad: Fill the width of a phone | Atoll | bigger keys, and not wider than a phone with large text |
| `13b78a6` Keep numbers from left to right | Atoll | in a right-to-left language the "+" was at the end; what is dialed has no invisible marks |
| `39d7373` dialpad: Do not call for a swipe | Atoll | Calls has the same for its own buttons (`calls_widget_only_tap ()`) |
| keypad: Add a compact form | Atoll | keys of 44 px, the letters beside the digits |
| call-display: Show all keys on a phone's side | Atoll | the button to hang up is below who is called then, with and without the dial pad |
| dialpad: Add a wide form and an extra child | Atoll | Calls turns it on when the window is low, and puts its suggestions there |
| call-display: Ask what becomes of the first call | Atoll | Calls says when a call waits (`cui_call_display_set_waiting ()`); only tried with a dummy call |
| po: German for a call that waits | Atoll | |

## What is not covered

- Calls that are not cellular (SIP): the handler only switches a card that is in a Voice Call profile,
  and WirePlumber only puts a card there for a modem call. The speaker button does nothing for them
  with this handler (callaudiod's did switch the sink port).
- Two calls at once: mute and speaker are state of the handler, not of one call; every display shows the
  same, and the end of the last call clears them.
- No test runs the device and node handling: it needs a WirePlumber daemon with a card that has Voice
  Call profiles.

## Tests

`meson test -C build`: `audio-routing` (profile choice, WirePlumber version check) always,
`audio-profile-pod` when WirePlumber is built in. `display` (needs a display server) has the slider, a hang-up
that fails, the outputs, and the dial pad on a phone's side. `dialpad` has its wide form.
