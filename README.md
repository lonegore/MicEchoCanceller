# Mic Echo Canceller 1.0

**[Download VST3 · Скачать плагин](https://github.com/lonegore/MicEchoCanceller/releases/download/v1.0.0/MicEchoCanceller-1.0-Windows-x64.zip)** · [English guide](#quick-start) · [Инструкция на русском](README.ru.md)

**Windows x64 · VST3 · 48 kHz · 50 ms · WebRTC AEC3**

If people on a call hear themselves through your speakers, put **Mic Echo Canceller** first in your microphone chain. Select **Full System → Guided** to reduce speaker bleed from calls, games and music while keeping playback on your speakers.

Если собеседники слышат себя через твои колонки, поставь **Mic Echo Canceller** первым в цепочке микрофона. Выбери **Full System → Guided**. Плагин уменьшит попадание разговора, игр и музыки в микрофон. Звук в колонках останется прежним.

![Mic Echo Canceller with example levels and three selected cables](docs/panel.png)

## Quick start

1. Close your VST3 host. Unzip the Windows download and copy `Mic Echo Canceller.vst3` to `C:\Program Files\Common Files\VST3\`. If upgrading from **Discord AEC**, back up your session and remove its old binary first. They share a plug-in ID.
2. Open a **64-bit VST3 host** such as Light Host, rescan, and add **Mic Echo Canceller** once. Set the host, microphone and playback device to **48,000 Hz**. Use a mono mic or put it on the left input. Put the plug-in before compressors, EQ, gates and voice cleanup.
3. Route the host output to a dedicated virtual cable or mixer bus. In Discord, a meeting app or a streaming application, choose that bus as the microphone. Keep the app's playback going to your speakers. A standalone chat app needs a host to run the VST3.
4. Choose **Full System** and **Guided**. Let the other person speak for a few seconds while you stay quiet. **Reference** should move. Then talk at the same time and ask about both echo and speech clarity.

```text
App audio ──► Windows speakers ──► room ──► microphone
                    │                           │
                    └── WASAPI reference ──► Mic Echo Canceller
                                                │
                                    voice effects → mic bus → call
```

Keep your microphone out of the reference. Disable speaker monitoring of your own voice. The plug-in reads a copy of playback locally; it does not send audio over the network, record files, or mix the reference into the mic output.

## Which kind of noise reduction do you need?

Imagine someone says “hello” on a call. You hear it through the speakers. Your mic hears a quieter, delayed and reflected version. The other person hears their own “hello” again. A microphone-only voice filter can preserve both voices because both sound like speech.

| Technique | What it uses | What it helps with |
|---|---|---|
| Passive isolation | A physical barrier or seal | Headphones keep playback away from the mic. |
| Active noise cancellation (ANC) | Mics and an opposing sound wave at the listener's ear | Reduces what the wearer hears, especially low steady rumble. |
| Noise suppression | A noise estimate or a speech model | Reduces fans, typing and similar background sounds in a recording. |
| Noise gate | Mic level and a threshold | Attenuates pauses. When you speak, the gate opens for the whole signal. |
| Acoustic echo cancellation (AEC) | The mic **and** a copy of playback | Estimates what travelled from the speakers to the mic, even while you speak. |

This plug-in uses **AEC**. WebRTC AEC3 learns the delay, filtering and reflections along the acoustic path. It subtracts an estimate of the returning sound and attenuates residual echo. Moving a speaker, raising its volume abruptly or clipping the mic changes that path. Allow time for the filter to adapt.

**Double-talk** means you and the other person are speaking together. Heavy suppression can make your voice sound muffled. **Guided** compares the mic, AEC output and recent playback in frequency bands. It applies the estimated attenuation to the original mic phase. On quiet backgrounds, it can preserve weak syllables for up to 120 ms after stronger speech. Some echo may pass when these signals are hard to separate.

## Choose the reference

| Mode | When to use it |
|---|---|
| **Full System** | Start here to include everything on the Windows default multimedia output. Uses shared-mode WASAPI loopback, stereo at 48 kHz. Follows default device changes. Other outputs, exclusive streams and protected audio may be absent. A Virtual Audio Cable default output is excluded. |
| **Cables** | For selected apps routed through [Virtual Audio Cable](https://vac.muzychenko.net/en/). Send each app to a cable and monitor that cable on the speakers. Check the matching recording endpoints in the list. Click the header again, click outside or press Esc to close. |
| **Off** | Compare with the dry mic at the same plug-in latency. Your selection is retained. |

<details>
<summary>Multiple cables and routing examples</summary>

![Cable checklist](docs/cables.png)

For example, route chat to **Chat** and the browser to **Music**. Check **Chat** alone to target the call; check **Music** as well to target both. Audio missing from the reference can still be heard in the mic. Use a different cable for the processed microphone.

The list accepts any number of available inputs whose names contain `Virtual Audio Cable`. `AT Line 1` is reserved for mic return. Every cable has its own timing correction and is downmixed to mono. Two cables feed independent AEC channels. With more, selections 1, 3, 5… are averaged into one channel and 2, 4, 6… into the other. The driver and CPU determine the practical limit. Missing cables can be unchecked; the others continue to work. Full System is often more accurate when several apps have different playback gains or effects.

</details>

## Voice & Echo

Hover over a preset, control name or slider for English and Russian help. Changing a slider selects a custom combination.

| Preset | Voice Preservation | Double-Talk Sensitivity | Echo Suppression |
|---|---:|---:|---:|
| Original | 0% | 0% | 50% |
| Balanced | 60% | 60% | 50% |
| Guided (default) | 100% | 100% | 0% |

- **Voice Preservation** favors clarity when speech overlaps playback. Above 60%, it progressively enables Guided processing.
- **Double-Talk Sensitivity** changes how readily AEC recognizes local speech during playback. Raise it if your voice fades when someone interrupts.
- **Echo Suppression** controls residual echo attenuation. **0% still runs AEC**. If the other person hears themselves, try raising it in 10-point steps. Excessive attenuation can dull consonants.

## Check the signal

**Mic**, **Reference** and **Output** show peak levels with a short hold and a −72.0 dB display floor. The floor is visual only. **AEC active** indicates playback activity, including a short tail. It does not measure cancellation quality.

| Symptom | Check |
|---|---|
| Reference stays at −72.0 | Play audio. Check the default Windows output or selected cable endpoints, sample rate and shared access. With no available reference, the mic passes through dry. |
| Mic moves, call stays silent | Check the host output, chat input, later plug-ins and gates. Compare **Off** against **Guided**. |
| Speech drops during music | Try Guided. Temporarily disable other echo/noise processors and automatic gain control. Check for mic clipping and self-monitoring. |
| Echo remains | Match the reference to what the speakers play, reduce speaker volume or move the mic closer to your mouth. Distortion and long delays reduce accuracy. |

The plug-in reports **2,400 samples (50 ms)** at 48 kHz, including Off. Device, host, cable and app buffers add to end-to-end delay. Other sample rates bypass processing with zero reported latency. Active cancellation processes one microphone channel and duplicates it to stereo. Dry stereo keeps both channels. Live capture is disabled during offline rendering.

## Build and license

Windows x64, Visual Studio with Desktop development with C++, Windows SDK, CMake 3.24+ and Ninja. From a terminal in this directory:

```bat
build.cmd
build.cmd cable
```

`build.cmd` fetches pinned, hash-checked JUCE and WebRTC AEC3 sources, runs the simulated room, latency, editor and state tests, and copies the plug-in to `dist`. The optional `cable` test opens all eligible VAC inputs and the default output briefly to count blocks. It requires working devices. The [release](https://github.com/lonegore/MicEchoCanceller/releases/tag/v1.0.0) includes an offline source kit with both archives.

Licensed under [AGPL-3.0-only](LICENSE). See [third-party notices](docs/NOTICE.md). VST is a trademark of Steinberg Media Technologies GmbH.
