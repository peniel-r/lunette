# Audio and devices (milestone 5)

**Why:** programs of the user play sounds and music, make and record sound, and talk to devices at a serial port or over HID. Done when sound has no gaps while Lua is held up on purpose.

The user approved going on to milestone 6 without questions in between, so the choices below are calls of the builder.

## What scripts see

```lua
local shot  = assert(audio.load "app/shot.wav")                     -- decoded at once
local music = assert(audio.load("app/song.mp3", { stream = true })) -- decoded while it plays
local voice = music:play { loop = true, volume = 0.5 }
shot:play { pan = -0.5, speed = 1.2 }
voice:set_volume(0, 2)  voice:stop(0.5)  voice:wait()

local tone = audio.sound(samples, { rate = 48000, channels = 1 })   -- from a buffer
local stream = audio.stream { rate = 48000, channels = 1, seconds = 0.25 }
stream:write(samples)   -- waits while it is full

local recording = assert(audio.record { channels = 1 })
local second = recording:read(48000)                                -- a buffer of f32
fs.write("data/voice.wav", audio.wav(second))

for _, port in ipairs(serial.ports()) do print(port.name, port.description) end
local port = assert(serial.open("COM3", { baud = 9600 }))
port:write "AT\r\n"  print(port:read_line(1))

for _, device in ipairs(hid.devices()) do print(device.id, device.name) end
local pad = assert(hid.open "046d:c52b")  local report = pad:read(1)
```

Capabilities: `audio.play`, `audio.record`, `serial.open` with a list of ports, `hid.open` with a list such as `046d:c52b`.

## How

- **Our own mixer** (`src/audio/mixer.c`), and one stream to one device. SDL could mix a stream for each sound, but has no position in space, no fades, and takes locks that the main thread holds too. Ours has 64 places; the main thread fills one and changes only atomic values, the audio thread does the rest. No locks, no memory from the heap, no calls into Lua. It is plain C and is tested without a device.
- **All sound inside is f32, 2 channels, 48,000 Hz.** SDL converts when something is loaded or written.
- **Files are decoded by Media Foundation** of Windows: WAV, MP3, AAC, FLAC, WMA. So there is no other library to keep up to date. It is loaded with the first file.
- **A thread of our own** opens the device, decodes music one second ahead, closes the device after 5 seconds without sound so that the PC can sleep, and lets time pass for the voices if there is no device.
- **Recording** goes into a ring of 10 seconds. If nobody reads, the newest is lost and counted.
- **Serial ports, HID and pipes are the same**: a handle with overlapped reads and writes, one task that reads and one that writes. That part of `pipe.c` moves to `modules/channel.c`, and all three use it. SDL has HID too, but its reads cannot be cancelled.

Not included: choosing a device (Windows does that for each program), positions in 3D, effects, MIDI, recording what other programs play, seeking in music.
