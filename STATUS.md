# Status

## Working and tested

- Engine: live graph edits with fades, feedback loops, audio delay compensation, sample-accurate steps and
  automation, output identical at every host buffer size
- 55 devices with 2,037 controls. Each control is checked to change the output; STUDIO-64's identical channels are
  checked on the first and last, and the recorder's transport controls have their own test:
  - Synthesizers: VORTEX-VA, SPECTRA, HEXAFM, RESONATOR, TESSERA, LOWLINE, SKETCHPAD (16 ready sounds)
  - Samples and drums: SAMPLECORE, SLICEWORK, IMPACT-16
  - Sequencers and players: PULSE-MATRIX, STEP-FORGE, ARP-ENGINE, SCALE CHORDS, NOTE ECHO, DRIFT, step sequencer
  - Effects: DISTORTION LAB, DELAY MATRIX, NEBULA, SPACE VERB, CHAMBER, FILTER BANK, PATINA, VOXMESH, CONSOLE EQ, STEREO IMAGER
  - Dynamics and mixing: CLAMP, SLUICE, TRIBAND, PEAKGUARD (true-peak), STUDIO-8, STUDIO-64
  - Modulation and macros: ORBIT, MODULATION HUB, CURVE (three curves, five targets), TRACER, NEXUS macros, KEY ZONES
  - Recording and metering: AUDIO RECORDER (takes up to 60 seconds, from memory), SPECTRAL ANALYSER
  - Routing: AUDIO BAY, CV BAY, GATE BAY, mixer, splitter, gain, audio and MIDI sockets
- Song timeline: tracks of note clips that play instruments without cables, repeating clips, looping, splitting,
  quantising, transposing, automation curves, count-in, metronome, note and knob recording, and rendering to audio.
  Notes land on the right sample at any buffer size; loops do not drift; tempo rides, edits and jumps leave no hanging notes
- Tuning within 3 cents and stable output with extreme settings from 44.1 to 192 kHz
- Samples: WAV loading, automatic slicing, swapping while playing, time-stretch
- 149 factory presets over 36 devices, saving your own, and five ready-made containers
- Containers: fold several devices behind NEXUS knobs, save and insert them as one
- On/off switch on devices: effects pass audio through in time, instruments fall silent, both without clicks
- Macro links from any CV output to any control
- Projects: versioned JSON with samples beside it, atomic saves, damaged files refused, undo and redo
- Four starter racks and three original drum loops
- Browser rack: front and rear views, patching by drag or list, all devices, keyboard, sample loading

## Runs in the simulator only

- `apple/`: app shell and AUv3 instrument shell. GitHub's Mac archives the app and runs both in an iPad simulator:
  the plug-in is found, loaded in its own process and plays a note. Neither has run on a real iPad or in another host yet. The app shell is a plain engine test screen; the rack
  interface has been designed and tried in the browser first

## Not built yet

- The iPad rack interface in Swift
- Audio tracks on the timeline; tempo changes and time signatures other than 4/4
- Recording pitch bend, mod wheel and sustain pedal into clips (notes and rack knobs are recorded)
- Groove channels, song sections, external MIDI device, hosting other AUv3 plug-ins
- AUv3 effects and the small-rack plug-in

## Phase 1 exit test

- [x] Random edits during playback: no clicks, allocations or locks
- [ ] AUv3 shell loads, renders and restores state in AUM (needs a Mac and a device)
- [ ] AUv3 memory limit measured on each supported device

## Known limits

- Musicians have not judged the sounds yet. Tests check accuracy and safety, not taste
- SPECTRA works with wavetables and warping; it does not edit single partials
- SKETCHPAD's instruments are synthesized, not sampled
- CV and note paths are not delay-compensated; audio paths are
- CHAMBER's wet sound starts 10.7 ms late at 48 kHz
- Rendering uses one thread
- A long take pauses the browser rack briefly when it is reloaded as a sample
