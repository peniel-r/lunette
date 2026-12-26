# Audio and devices: implementation plan

> For agentic workers: superpowers:executing-plans, inline.

**Goal:** the modules `audio`, `serial` and `hid`. **Spec:** `docs/superpowers/specs/2026-12-25-audio-and-devices-design.md`.

**Constraints:** as in AGENTS.md. Test first. The tests make no sound: they use the driver `dummy` of SDL. The audio thread takes no lock, allocates nothing, and waits for nothing.

**Review focus:** a voice that is stopped, paused and closed in one turn; a file that is cut off in the middle; no sound device at all, or one that is pulled out; a script that never reads what it records; a serial port that vanishes during a read.

### Task 1: channel, serial
- `src/modules/channel.{h,c}`: `Channel` (users, handle, gone, is_reading, is_writing, data), `ChannelJob`, `channel_create`, `channel_adopt`, `channel_write`, `channel_read_line`, `channel_read`. `pipe.c` uses it; its tests stay as they are.
- `src/modules/serial.c`: `serial.ports`, `serial.open`, `Serial:write/read/read_line/set_line/signals`. `tests/serial_test.c`: settings that no port has, ports not granted, damaged lines over a pipe, and COM1 if the PC has one.

### Task 2: HID
- `src/modules/hid.c`: `hid.devices`, `hid.open`, `Hid:read/write/feature/set_feature`. `tests/serial_test.c` gets these too: ids that are none, not granted, what the list has.

### Task 3: mixer
- `src/audio/mixer.{h,c}`, `src/audio/ring.h`, `tests/audio_test.c`: volume, pan, speed, loop without a seam, fades without a jump, pause, a ring that runs dry and goes on, more than 64, no jump above 1, another thread that changes everything while it renders.

### Task 4: sounds and device
- `src/audio/decode.{h,c}`, `src/audio/player.{h,c}`, `src/modules/audio.c`: load, sound, play, all of `Voice`. 300 damaged files. Closing in every order.

### Task 5: music and streams
- Decoding ahead on the thread of the player, `audio.stream`. Lua is held up for 1 second: not one gap.

### Task 6: recording, WAV
- `audio.record`, `audio.wav`.

### Task 7: end
- `examples/synth`: a small keyboard with which one can play and record. Measure the real device: gaps with Lua held up, time until the first sound, processor time. DESIGN.md, PLAN.md, README.md. All suites, commit, push.
