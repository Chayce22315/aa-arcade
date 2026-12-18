# Music

spindle's music is synthesized live in the audio callback, from songs written as small text files. Nothing
is a recording: the executable carries about 20 KB of song text instead of minutes of audio, and the music
reacts the moment a player catches fire.

The pieces, all in `src/audio/` and all pure code (the tests render them without a device):

| Piece | What it does |
| --- | --- |
| `Song` | the song data model and its parser (`parseSong`), chords, chord colours, the overlay merge |
| `Instrument` | one instrument: a fixed pool of voices rendered sample by sample |
| `SongPlayer` | plays one song: steps through its sections, triggers patterns on the chords, follows the intensity |
| `MusicSynth` | one player per song, the crossfade between them, the mode flavours, a DC blocker and a soft limiter on the music bus |
| `AudioSystem` (platform) | calls the synth from the SDL audio callback with the latest cue |

Everything a voice needs is allocated when the songs load, so the audio thread never allocates.

## Scenes and songs

The arcade machine says where the music should head (`ArcadeMachine::musicCue`): a scene, an intensity
and the mode's flavour. Each scene plays one song from `data/music/`:

| Scene | Song | When |
| --- | --- | --- |
| `Title` (`Attract` is the 1.2 name) | `title.song` | attract and insert coin (off when `attract_sound = 0`) |
| `Lobby` | `lobby.song` | the online lobby |
| `Match` | `match_a.song`, `match_b.song` from round 10 | the vote screen and a match |
| `Boss` | `boss.song` | a boss round |
| `Tally` | `tally.song` | the round end screen |
| `Results` | `results.song` | the match is over, game over, initials |
| `Practice` | `practice.song` | practice mode |
| `Festive` | `festive.song` | the Christmas event's title music |
| `Credits` | `goodbye.song` | the end credits (docs/RULES.md "The end credits") |
| `Off` | none | the service menu, and whenever there is nothing to play |

`Lobby`, `Practice` and `Festive` are ready for the screens that use them: a cue with that scene plays the
song. Their callers set the cue the same way the arcade machine does (`MusicCue{MusicScene::Festive, 0}`).

A scene change crossfades to the new song (a quarter of a second in, a third of a second out). A song
that has faded out stops where it was. The match songs (`resume = yes`) carry on from there when they come
back, so a tally screen doesn't restart the match music; every other song starts over.

### Intensity

The intensity (0 to 1) brings an instrument in between its `in` and `full` values. In a match the arcade
machine sends `0.4 + 0.38 x` the hottest human fire meter, `0.92` while a human is on fire and `1.0`
while one is in SPINDLE, so in match A:

* at 0.4 (a match with cold meters) the pad, keys, bass, sub and kick play;
* as the meters fill (up to 0.78) the hats, clap, arpeggio and open hat come in;
* on fire brings the lead and the bell, and at `hot_at` (0.85) the song switches to its hot sections at
  the next section boundary;
* SPINDLE brings in the SPINDLE layer (`spindle.song`, from 0.97) over the match and boss songs.

The SPINDLE layer is merged into those songs when they load, so it follows their chords and their clock.

### Flavours

A mode colours whatever plays (`flavorParams`): the tempo, the chords (darker: major chords turn minor;
brighter: minor chords turn major, with sevenths following), a swing, a pitch wobble and the bass weight
(above 1 it adds a sine an octave under the bass). A written note on the third of a chord moves with the
chord's colour, so the melody never rubs against it. A flavour takes effect on the next step, so the beat
never stumbles.

| Mode | Flavour |
| --- | --- |
| blitz | 15% faster |
| chaos | a 1.2% wobble on every pitched instrument |
| daily | 10% slower, brighter chords, a lazy swing, a lighter bass |
| one shot | darker chords, 5% faster |
| bounty | 5% slower, a sub-octave under the bass |

## The song format

A `.song` file is plain text: blocks in square brackets, `key = value` lines, and `;` comments (`#` is
not a comment: it sharpens notes). Errors name the file and the line (`music/title.song:12: unknown chord
'Hx'`), and a song that fails to load stays silent and is logged.

```ini
; a small example
[song]
name = demo
bpm = 120          ; 40..240
steps = 16         ; steps per bar, 4..32 (default 16: sixteenth notes)
swing = 0.1        ; 0..0.3: off-beat steps come this share of a step late
intro = I          ; sections played once when the song starts (optional)
loop = A A B       ; then these, round and round
hot = C            ; while the intensity is at least hot_at, these replace the loop (optional)
hot_at = 0.85
resume = no        ; yes: picks up where it stopped after a fade

[instrument keys]
type = epiano
level = 0.4        ; 0..1.5
in = 0.2           ; comes in from this intensity (also sets full to in + 0.15)
full = 0.5         ; fully in from here
octave = 0         ; -4..4: moves chord tones by whole octaves
decay = 1.2        ; seconds; 0 or absent = the instrument's own
duck = 0.3         ; 0..1: how far the kick pulls this layer down (sidechain)
glide = 0.03       ; seconds of portamento (lead, sub, bass)
tone = 0.5         ; 0..1 brightness

[section A]
chords = Am F C G       ; one chord per bar; Am*2 repeats, - repeats the last
keys = x...0.1.2...x... ; one token per step
```

A section's patterns repeat to fill it: a pattern's length must divide the section's steps. Bar lines
(`|`) are optional and checked: each bar must hold `steps` steps. An instrument with no pattern in a
section lets go at the start of that section.

### Steps

| Token | Meaning |
| --- | --- |
| `.` | rest: a held note lets go, a ringing note is damped |
| `-` | hold: the last note keeps sounding |
| `x`, `X` | a hit: a drum hits; a pad or a struck instrument plays the whole chord; a lead, sub or bass plays the chord's root (a bass plays the slash bass) |
| `0`..`9` | chord tone: 0 is the root, then up through the chord's tones and into the next octaves |
| `C4`, `F#3`, `Bb5` | a written note (C4 is MIDI 60); not on drums |
| `X`, a trailing `!` | an accent (`1!`, `E5!`) |

Letters and digits pack together (`x.x.0.1.`); notes are separate tokens (`E5 - - - G5 - . .`).

### Chords

A root (`A`..`G`, with `#` or `b`), a quality and an optional slash bass: major (none), `m`, `7`, `m7`,
`maj7`, `6`, `m6`, `9`, `m9`, `maj9`, `add9`, `sus2`, `sus4`, `dim`, `aug`; `C/G`. The root sits in C3..B3
before an instrument's octave.

## Instruments

| Type | Sound | Voices |
| --- | --- | --- |
| `epiano` | two-operator FM (1:1) with a fast 14:1 tine on the attack | 8 |
| `bell` | FM at 1:3.5 | 6 |
| `lead` | three detuned saws (PolyBLEP) through two low-pass poles, with glide | 1 |
| `pluck` | Karplus-Strong string | 6 |
| `pad` | two detuned saws and a sub sine, slow attack | 8 |
| `sub` | sine with a touch of the second harmonic | 1 |
| `bass` | a 30% pulse through a filter that closes after the attack | 1 |
| `kick` | a sine falling from about 150 Hz, with a click | 1 |
| `snare` | high-passed noise over a 185 Hz body | 2 |
| `clap` | three quick noise bursts and a tail | 2 |
| `hat`, `ohat` | high-passed noise, short and open; a closed hat chokes an open one | 2, 1 |
| `sleigh` | a ringing band of noise and three metallic partials, shimmering | 3 |

`pad`, `lead`, `sub` and `bass` hold their notes until a rest; the rest are struck and ring out. Every kick
hit ducks the layers with a `duck` value (the sidechain). Output is mono.

## The songs

All are original except the second half of `festive.song`, an arrangement of the traditional carol
"Deck the Halls" (public domain).

| Song | Key, tempo | Arrangement | Instruments |
| --- | --- | --- | --- |
| title | F major, 104 | intro, then A B A C | pad, e-piano, bell, pluck arpeggio, sub, light drums |
| lobby | G Dorian, 108, swung | A A B A | e-piano, pluck, bell over a pad, sub, kick, clap, hats |
| match A | A minor, 122 | intro, A A2 B A2; hot C C2 D C2 | layers in with the heat (above), lead and bell on fire |
| match B | D minor, 128 | intro, A B A C; hot H H2 B H2 | as match A, harder, with a snare |
| boss | E Phrygian, 140 | intro, A B A C; hot H B H C | drone pad, e-piano stabs, bass, sub, kick, snare; hats, bell and lead with the heat |
| tally | A minor, 122 | A B | pad, bell, sub, kick, hats, snare |
| results | C major, 96 | intro, A B | pad, e-piano, bell, sub, soft drums |
| practice | Eb major, 84, swung | A A B A | lo-fi e-piano, pad, pluck, sub, drums |
| festive | G major, 132 | intro, A B D1 D2 | sleigh bells, bell, e-piano, pad, bass, pluck, kick, snare; D1 and D2 are "Deck the Halls" |
| goodbye | D major, 84, lightly swung | intro, A A2 B B2 A A2 C; the bridge C borrows a G minor | pad, e-piano, bell, pluck arpeggio, sub, kick, hats |
| spindle | the host's | laid over every section | bell shimmer, plucked rush, choir pad, sleigh sparkle |

## The jukebox and previews

The service menu's sound test lists every song, `goodbye` included (the match songs at a few intensities). Choosing one plays
it over whatever the machine would play; choosing it again, or leaving the page, stops it.

`spindle_music_preview <dir> [seconds]` (built with the tests) renders every song and a match A ramp from
calm to SPINDLE to 16-bit WAV files.

## Cost

The heaviest moment, two full songs crossfading at SPINDLE intensity, renders at about 30 times real time
in an optimised build on the development machine (9 times in an unoptimised one), and the tests check it
stays above 2 times. Idle instruments and silent layers cost almost nothing.
