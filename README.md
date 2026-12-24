# Mic Echo Canceller

**[Download 1.2.4 for Windows x64](https://github.com/lonegore/MicEchoCanceller/releases/download/v1.2.4/MicEchoCanceller-1.2.4-Windows-x64.zip)** · [Quick start](#quick-start) · [Скачать и настроить на русском](README.ru.md)

**Local Audio · VST3 · 48 kHz · 50 ms · WebRTC AEC3**

Use speakers during calls, games and videos while reducing the sound that leaks back into your microphone. **Mic Echo Canceller** compares the mic with a local copy of playback, learns the room reflections and suppresses the returning sound. Your speaker volume stays the same.

Place it first in your mic chain in [VST Connector](https://github.com/lonegore/VSTConnector) or another Windows VST3 host. Start with **Windows output** for your default speakers. Choose **Virtual cables** to target individual apps. The three meters show your mic, the playback reference and the processed result.

![Windows output mode with microphone, speakers and output meters](docs/1.2.4/windows-en.png)

*Editor preview with simulated levels. The power button switches processing on and off without changing the delay.*

## Quick start

1. Close your VST3 host, including any background processing. In VST Connector, use the tray command to stop all processing and exit. Extract `Mic Echo Canceller.vst3` to `C:\Program Files\Common Files\VST3\`. Keep just one copy: earlier releases and **Discord AEC** share the same plug-in ID.
2. Reopen the host, rescan and find **Local Audio → Mic Echo Canceller**. Existing projects retain the plug-in, so add it only if missing. Set the host, microphone and playback device to **48,000 Hz**. Use a mono mic or put it on the left input. Place the plug-in before compressors, EQ, gates and voice cleanup.
3. In VST Connector's cable-free APO mode, select the same microphone in Discord. If you use a virtual cable, select its recording end instead. Keep playback on your speakers.
4. Choose **Windows output** if the device matches your speakers. Let the other person speak for a few seconds while you stay quiet. The **Speakers** meter should move. Talk at the same time and compare using **Turn off** and **Turn on**.

```text
App audio ──► Windows speakers ──► room ──► microphone
                    │                           │
                    └── WASAPI reference ──► Mic Echo Canceller
                                                │
                                    voice effects → mic bus → call
```

Keep your microphone out of the reference. Disable speaker monitoring of your own voice. The plug-in reads a copy of playback locally; it does not send audio over the network, record files, or mix the reference into the mic output.

## How it protects the start of a word

This plug-in uses **AEC**. WebRTC AEC3 learns the delay, filtering and reflections along the acoustic path. It subtracts an estimate of the returning sound and attenuates residual echo. Moving a speaker, raising its volume abruptly or clipping the mic changes that path. Allow time for the filter to adapt.

When both people speak at once, heavy suppression can cut off the first consonants. An additional adaptive filter estimates the path from the speakers to the mic, including reflections over the last 140 ms. When the prediction closely matches the mic, the plug-in attenuates residual echo. When an independent sound appears, it can recover the onset from the difference between the mic and the prediction. WebRTC handles cancellation while that estimate is unreliable. Some echo may remain.

The plug-in looks for a recurring delay between playback and the mic in 80 ms windows. Once confirmed, it tracks changes in playback level so a loud cut in a video is less likely to open the mic during a pause. When speech starts, it looks back through the buffered signal in 2.5 ms steps to preserve the first consonant while suppressing echo in the preceding pause. Latency stays at 50 ms. Very soft speech near the echo level can still be attenuated, and unrelated room sounds can pass through.

## Choose the reference

| Mode | When to use it |
|---|---|
| **Windows output** | Start here to include everything on the Windows default multimedia output. Uses shared-mode WASAPI loopback, stereo at 48 kHz. Follows default device changes. Other outputs, exclusive streams and protected audio may be absent. A Virtual Audio Cable default output is excluded. |
| **Virtual cables** | For selected apps routed through [Virtual Audio Cable](https://vac.muzychenko.net/en/). Send each app to a cable and monitor that cable on the speakers. Check the matching recording endpoints in the list. Click the header again, click outside or press Esc to close. |
| **Turn off** | Compare with the dry mic at the same plug-in latency. Your selection is retained. |

![Selecting chat, music and game cables](docs/1.2.4/cables-en.png)

For example, route chat to **Chat** and the browser to **Music**. Check **Chat** alone to target the call; check **Music** as well to target both. Audio missing from the reference can still be heard in the mic. Use a different cable for the processed microphone.

The list accepts any number of available inputs whose names contain `Virtual Audio Cable`. `AT Line 1` is reserved for mic return. Every cable has its own timing correction and is downmixed to mono. Two cables feed independent AEC channels. With more, selections 1, 3, 5… are averaged into one channel and 2, 4, 6… into the other. The additional filter models up to four separate cables and uses the same two groups as AEC for larger selections. If a cable disconnects, the others keep working.

Click **EN / RU** to switch the whole editor's language. Existing projects retain their tuning and host automation. For a manually tuned session, click **Use auto mode** to restore 100/100/0.

## Check the signal

**Microphone**, **Speakers** and **Output** show the input, reference and processed levels. **Processing** indicates playback activity, including a short tail. It does not measure cancellation quality.

If Windows reports activity on the speakers but the reference stream stops delivering packets, the plug-in reconnects. A queue overflow discards stale blocks. Pausing a video normally leaves the connection alone. To check the result in VST Connector, monitor the microphone on headphones and keep the speakers as the default Windows output.

| Symptom | Check |
|---|---|
| Speakers meter stays still | Play audio. Check the default Windows output or selected cable endpoints, sample rate and shared access. With no available reference, the mic passes through dry. |
| Mic moves, call stays silent | Check the host output, chat input, later plug-ins and gates. |
| Speech drops during music | Temporarily disable other echo/noise processors and automatic gain control. Check for mic clipping and self-monitoring. |
| Video is audible in pauses but the Output meter barely moves | VST Connector's device meter shows the whole chain's output. Temporarily bypass the compressor and other effects after Mic Echo Canceller. If the echo gets quieter, check the compressor's output gain and automatic makeup gain. |
| Echo remains | Match the reference to what the speakers play, reduce speaker volume or move the mic closer to your mouth. Distortion and long delays reduce accuracy. |

The plug-in reports **2,400 samples (50 ms)** at 48 kHz, including Off. Device, host, cable and app buffers add to end-to-end delay. Other sample rates bypass processing with zero reported latency. Active cancellation processes one microphone channel and duplicates it to stereo. Dry stereo keeps both channels. Live capture is disabled during offline rendering.

## Build and license

Windows x64, Visual Studio with Desktop development with C++, Windows SDK, CMake 3.24+ and Ninja. From a terminal in this directory:

```bat
build.cmd
build.cmd cable
```

`build.cmd` fetches pinned, hash-checked JUCE and WebRTC AEC3 sources, runs the simulated room, latency, editor and state tests, and copies the plug-in to `dist`. The optional `cable` test opens all eligible VAC inputs and the default output briefly to count blocks. It requires working devices. The [offline source kit](https://github.com/lonegore/MicEchoCanceller/releases/download/v1.2.4/MicEchoCanceller-1.2.4-Source-kit.zip) includes both dependency archives.

Licensed under [AGPL-3.0-only](LICENSE). See [third-party notices](docs/NOTICE.md). VST is a trademark of Steinberg Media Technologies GmbH.
