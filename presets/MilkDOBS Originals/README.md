# MilkDOBS Originals

Presets written for this project and its sibling MilkDAWp2, by the same author, licensed GPL-3.0-or-later like the
rest of MilkDOBS. They use what stock MilkDrop does not have:

- `sampler_camera` and `sampler_video`: the source's **Preset texture source** (a camera, a video or any other OBS
  source), with `texsize_camera` and `texsize_video`. Black while there is none.
- `sampler_subject`: the same picture, with the subject (the person, the thing in front) as its alpha. `s.xyz * s.w` is
  the subject on black.
- `mdw_beat_phase` and `mdw_bar_phase` (0 to just below 1 through each beat and bar), `mdw_bpm` (0 with no beat) and
  `mdw_onset` (1 at a note or hit, then decaying), from the beat detector or the tempo you tap.

## The subject presets

The presets with the tag `subject` treat the subject the way MilkDrop treats its lines and shapes: it is what gets stamped, fed back,
folded and torn apart. The room behind it is not in the picture.

Infinity Dancer, Neon Skin, Clone Carousel, Body Mandala, Meltdown, Ember Body, Shockwave Aura, Ghost Dancers, Liquid
Chrome, Slice Shuffle, Mirror Lake, Whirlpool, Ridge Lines, Coral Growth, Code Rain, God Rays, Fractal Swarm, Wet Paint.

These also hear every note of the music, not only bass, middle and treble:

- **In space:** Voxel Dancer, Ferrofluid, Little Planet, Outrun, Mirror Ball, Plasma Globe, Supernova.
- **Without end:** Path of Life, Circle Limit, Julia Set, Infinite Mosaic.
- **In time:** Slit Scan, Motion Study.
- **In another material:** Shatter, Stained Glass, Ripple Tank, Prism, Alchemist, Starry Night.

**For a clean cut-out, put a filter on the camera in OBS:** a background-removal filter, or Chroma Key with a green
screen. The presets use the transparency it makes. Without one, MilkDOBS guesses the subject from the picture. That works
before a calm background in a different colour from skin and clothes, and gets parts wrong before a busy one.

## Worlds, and one MilkDOBS inside another

Crystal Ball, Cube City, Ringworld, Wormhole and Kaleidoscope Temple (tag `world`) take the whole picture and build
a place out of it. A camera will do, but they are made for the picture of **another MilkDOBS**:

1. Add a second MilkDOBS source to the scene. You may hide it.
2. In the first one's properties, choose the second as **Preset texture source**.

The subject presets work this way too: in another visualizer's picture, what shines is the subject and the dark is not.
Good pairs: Prism into Kaleidoscope Temple, Ringworld or Voxel Dancer. Two sources cannot feed each other in a circle.

## How they hear the notes

Two custom waves write the spectrum and the waveform into the lowest rows of the feedback picture, where nobody sees them.
The warp shader keeps a smoothed copy there. `spec(f)` reads how loud a pitch is (0 low, 1 high) and `wav(t)` the
waveform, in any shader. This is plain MilkDrop and works in any player.

In another player (renamed to `.milk`) they show no picture from a source and follow no beat.
