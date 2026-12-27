# Kohaku — diode bridge compressor / limiter with transformer and class A colour (VST3 / AU)

큰 소리를 눌러 크기를 고르게 만들고, 콘솔 장비처럼 따뜻한 색을 입히는 컴프레서입니다.

![Kohaku, Simple](docs/screenshot_simple.png)

## 한눈에 보기

| 컨트롤 | 하는 일 | 언제 만지나 |
|---|---|---|
| **THRESHOLD** | 이 크기를 넘는 소리를 누름. 낮출수록 많이 누름 | 맨 먼저 |
| **RATIO** | 누르는 세기 | 더 단단히 잡고 싶으면 올림 |
| **GAIN** | 눌려서 작아진 만큼 다시 올림 | THRESHOLD를 정한 다음 |
| **DRIVE** | 트랜스와 증폭단을 세게 밀어 색(배음)을 입힘. 크기는 그대로 | 소리가 얇거나 밋밋할 때. 탁해지면 내림 |
| **MIX** | 압축 전 소리와 섞음. 100 %면 압축한 소리만 | 너무 눌린 느낌일 때 내림 |
| **OUTPUT** | 마지막에 나가는 크기 | OVER가 켜지면 내림 |
| **IN** | 레버를 내리면 원음 그대로 나감 (바이패스) | 처리 전과 비교할 때 |
| **OVER** 램프 | 나가는 소리가 0 dBFS에 닿으면 켜짐 | |
| **GAIN REDUCTION** 미터 | 지금 몇 dB 누르고 있는지 | |
| **OUTPUT LEVEL** 미터 | 지금 나가는 크기. 0 VU = −18 dBFS | |

## 이렇게 쓰세요

1. **THRESHOLD**를 낮춥니다. 큰 소리에서 GAIN REDUCTION 바늘이 3~6 dB쯤 가면 무난합니다. 더 단단히 잡으려면 RATIO를 올립니다.
2. 바늘이 가리킨 만큼 **GAIN**을 올립니다. IN 레버를 내렸다 올렸다 하면서 원음과 비교합니다.
3. **DRIVE**로 색을 입히고, OVER가 켜지면 **OUTPUT**을 내립니다.

창은 위 그림의 **Simple** 화면으로 열립니다. 톱니 왼쪽의 `Simple | Full`에서 **Full**을 누르면 나머지 기능(ATTACK, RECOVERY,
LIMIT, LINK, SAT, A / B 비교)까지 전부 나옵니다. 화면만 바뀌고 소리와 설정은 그대로이며, 고른 화면은 컴퓨터마다 기억합니다.
Full에서 바꾼 설정이 지금 소리에 영향을 주고 있으면 `Full (3)`처럼 개수가 붙고, 마우스를 올리면 무엇인지 아래 줄에 나옵니다.

톱니에서 Dark 테마와 화면 배율(75~200 %)을 고를 수 있습니다. 모니터에 다 들어가지 않는 배율이면 들어가는 크기로 줄여서 열리고,
고른 배율은 그대로 남아 큰 모니터에서 다시 쓰입니다.

![Kohaku, Simple, Dark theme](docs/screenshot_simple_dark.png)

## 다운로드 / Download

**macOS** — 터미널(Terminal)에 아래 한 줄을 붙여 넣고 Enter → DAW 재시작. 관리자 암호 필요 없음.

```
curl -fsSL https://raw.githubusercontent.com/Osamuyuu/kohaku/main/install-mac.sh | bash
```

The one-liner (`install-mac.sh`) downloads `Kohaku-mac.zip` from the latest release with `curl`, copies both
plug-ins into `~/Library/Audio/Plug-Ins` (replacing an earlier copy) and removes macOS's quarantine flag from
them; `install.command` in the zip does the same. The build is not notarized: if macOS refuses to open a copy
put in place some other way, allow it in System Settings → Privacy & Security → *Open Anyway*.

제거 / Remove:

```
rm -rf ~/Library/Audio/Plug-Ins/VST3/Kohaku.vst3 ~/Library/Audio/Plug-Ins/Components/Kohaku.component
```

**Windows** — [Releases](../../releases)에서 `Kohaku-windows.zip` → 압축 해제 → `설치.bat` 더블클릭 → 관리자 승인 → DAW 재시작
(`C:\Program Files\Common Files\VST3`). 제거는 `제거.bat`. Close the DAW first: a plug-in file that is in use cannot
be replaced, and the installer says so.

## Full view

![Kohaku, Full](docs/screenshot.png)
![Kohaku, Full, Dark theme](docs/screenshot_dark.png)

**Kohaku** (琥珀, amber) is a feedback compressor and limiter built around a diode bridge gain cell, with an
input transformer in front of it and an output transformer behind a class A line amplifier. The bridge adds
mostly 3rd harmonic, more the harder it compresses and the louder the signal; the transformers saturate at the
low end, more at higher levels and lower frequencies; the class A stage adds mostly 2nd harmonic. DRIVE sets how
hard the transformers and the amplifier are pushed, SAT switches all of the harmonics off. Kohaku takes after
vintage console compressors of this kind; Kohaku is not a copy of any of them.

- Windows: VST3 · macOS: VST3 + AU (Apple Silicon / Intel universal, macOS 10.15+)
- Built with [JUCE](https://juce.com) 9 · 4x oversampling at 44.1 / 48 kHz, latency 60 samples (host-compensated) ·
  mono and stereo · 32- and 64-bit processing

## 기능 / Features

| | |
|---|---|
| Simple / Full | two views in a window of the same size, from the switch next to the gear; remembered per computer, no parameter, nothing in the session. Simple (what a new installation opens in): both meters, DRIVE, THRESHOLD, RATIO, GAIN, MIX, OUTPUT, IN and OVER, enlarged. Full: everything below. `Full (3)` on the switch: three settings that only Full shows are changed and have an effect now; its hint lists them |
| COMPRESS IN | compressor on / off (on). Off, the transformers and the amplifier still colour the sound |
| THRESHOLD | −42 … −12 dBFS in 2 dB steps (−18 dBFS) |
| RATIO | 1.5:1, 2:1, 3:1, 4:1, 6:1 (2:1); a soft knee: the ratio is reached 5 dB over the threshold |
| ATTACK | FAST about 3 ms, SLOW about 6 ms (SLOW); SLOW hears less below 100 Hz |
| RECOVERY | 100 / 400 / 800 / 1500 ms, A1, A2 (A1). A1: about 0.1 s after a short peak, about 2 s after a long stretch of reduction; A2: 0.05 s / 5 s |
| GAIN | make-up 0 … +20 dB in 2 dB steps (0 dB), only while COMPRESS is in |
| LIMIT IN | limiter on / off (off) |
| LEVEL | −18 … −7 dBFS in 0.5 dB steps (−7 dBFS); the limiter hears the signal after GAIN |
| ATTACK (limiter) | FAST about 2 ms, SLOW about 4 ms (FAST) |
| RECOVERY (limiter) | 50 / 100 / 200 / 800 ms, A1, A2 (A1) |
| LINK | both channels reduced by the same amount (on) |
| DRIVE | −12 … +18 dB (0 dB): how hard the transformers and the class A stage are pushed. The level stays where it is |
| SAT | the harmonics of transformers, amplifier and bridge on / off (on). Off, compression and frequency response stay |
| MIX | compressed / uncompressed 0–100 % (100 %), parallel compression |
| OUTPUT | −12 … +12 dB (0 dB) |
| IN | lever down = bypass (the host's bypass), latency-compensated. The processing goes on underneath, so that switching back is seamless: to free the CPU, switch the insert off in the DAW |
| Meters, lamps | gain reduction (one needle, or one per channel with LINK off) and output VU (0 VU = −18 dBFS); COMPRESS, LIMIT, HEAT (the added harmonics) and OVER (the output reached 0 dBFS, bypassed or not) lamps |
| A / B | two sets of settings, *Copy to B / A*; both saved with the project |
| Undo / Redo | one step (up to 100) per knob move, click, typed value, lever, A / B switch and Copy, undoable the moment it ends (undoing a Copy brings back what the overwritten slot held); moves of one control less than 0.4 s apart are one step, unless an Undo, Redo, A / B switch or Copy comes between them. Bypass and automation played by the host are not recorded, and Undo / Redo leave alone what the host has moved (an A / B switch sets every control) |
| Hint bar | a line of help (Korean) for whatever the mouse is over, names and scales on the panel included; over a meter, what its needle reads, also past the end of the scale |
| Themes, size | Sakura (the default) or Dark, UI scale 75 / 100 / 125 / 150 / 200 %, from the gear button; remembered per computer. Where the chosen scale does not fit the screen the window is as large as fits, and the choice stays |

Stepped knobs: click a number or a dot, drag up or to the right, mouse wheel (one position per notch), double-click the
cap = default. DRIVE, MIX, OUTPUT: drag, wheel, double-click = default. The small movements of a touchpad or a fine wheel
add up to a notch. With Ctrl, Cmd or Shift down everything goes slower: DRIVE, MIX and OUTPUT at a tenth, the stepped knobs
at a third of the drag. Only the left mouse button moves anything, and the wheel does nothing during a drag. The
value under a knob: double-click to type (Enter = apply, Esc = cancel; text without a number changes nothing; a comma is a
decimal comma, in RECOVERY a thousands separator when three digits follow; only the first number counts; THRESHOLD and
LEVEL take 24 as −24; RECOVERY also takes `a1`, `auto 2`, `1.5 s`, `1,500` and the like). No presets.

## How it works

1. **Levels.** A sine whose peak reaches full scale is taken as +22 dBu, so −18 dBFS = +4 dBu = 0 VU. The
   THRESHOLD and LEVEL scales are in dBFS (a sine's peak); add 22 for dBu.
2. **Input.** 2 Hz DC blocking filter, then the input transformer (at the host's sample rate): a 4 Hz high-pass
   source with a non-linear magnetising branch and three hysteresis elements. Its saturation grows with level and
   towards low frequencies (the whole plug-in with COMPRESS out, DRIVE 0: 50 Hz at 0 dBFS 0.22 % THD, 20 Hz at
   0 dBFS 3.3 %, 1 kHz at 0 dBFS 0.09 %, measured).
3. **Oversampling.** To 176.4 kHz or more (4x at 44.1 / 48 kHz, 2x at 88.2 / 96 kHz, none at 176.4 / 192 kHz; at
   most 8x, so under 22.05 kHz the internal rate stays lower), JUCE's half-band FIR filters; the latency they
   leave is topped up to a whole sample with a plain delay and reported to the host.
4. **Diode bridge.** The gain cell sets the gain from the control voltage and adds the bridge's own distortion,
   which follows from the shape of the diodes: mostly 3rd harmonic, about (1 − G) A² / 12 of the signal (G = the
   gain, A = the output level in the bridge's units), so none without gain reduction and more the harder and
   louder it works; a little 2nd harmonic for the diodes' mismatch.
5. **Side chains.** Both are fed back: the compressor hears the bridge's output, the limiter the output after
   GAIN. Peak detection, a soft knee for the compressor (the ratio from 5 dB over the threshold), 300:1 for the
   limiter. Two capacitors per section: fixed recovery times, or A1 / A2, where the recovery is quick after a
   short peak and slow after a long stretch of reduction. The larger of the two sections controls the bridge.
6. **Class A stage.** Asymmetric soft limit, the negative side first: mostly 2nd harmonic (1 kHz at 0 dBFS:
   2nd −62 dBc, 3rd −69 dBc).
7. **Output.** 50 kHz pole (at host rates under 13.9 kHz it sits at 0.45 x the internal rate instead, under that
   rate's Nyquist frequency), back down to the host's rate, 2 Hz DC blocking filter, output transformer, OUTPUT.
   MIX blends the compressed signal with the bridge's input before the class A stage, so the colour of the
   amplifier and the output transformer stays whatever MIX is. Bypass cross-fades (20 ms) to the input delayed by
   the latency.

DRIVE moves the knees of both transformers and of the class A stage together (it divides them by the DRIVE gain),
so it changes the harmonics, not the level. The 50 kHz pole (Q 0.7) delays low frequencies by about 4.5 µs
(1 / (Q · 2π · 50 kHz)) and the high-passes advance them a little, which a whole-sample latency cannot report: at
1 kHz the output lags the reported latency by 0.06 sample at 48 kHz, 0.25 sample at 192 kHz; under 22.05 kHz,
where the pole's delay is shorter than the high-passes' lead, it is up to 0.011 sample early (measured).

## Things to know

- **The limiter is not a brickwall.** Its attack is about 2 ms (FAST) / 4 ms (SLOW): the start of a sudden loud
  sound passes before it acts, so the output can go over LEVEL, and over 0 dBFS. To use it as an output ceiling,
  keep MIX at 100 % (MIX blends in signal the limiter has not seen).
- **GAIN works only while COMPRESS is in**, as on the hardware of this kind; with COMPRESS out its knob is shown dim.
- **Switching is a cross-fade.** COMPRESS IN, LIMIT IN, and everything that sets several controls at once (A / B, Undo /
  Redo, a state loaded, a host moving two of them in one block) go from the old settings' sound to the new ones' in
  20 ms: for that time both are computed side by side, each with its own gain reduction and gains. The level stays
  between the two (measured: no more than 0.3 dB past either). The new settings' gain reduction starts where it would be
  had they been set all along, worked out from the level of the last 4 seconds: on a made-up voice, 60 random pairs of
  settings, 95 % of the level (steps of 10 ms) was within 0.4 dB of that from the end of the cross-fade on, the largest
  difference 1.2 dB.
- **Turning one knob is not a switch.** THRESHOLD, RATIO or LEVEL turned by hand or automated work as on the hardware:
  the compressor follows with its attack and recovery.
- **Very low notes and quick changes of level.** On 20 to 50 Hz a 20 ms change of level, from a lever as from a turn of
  GAIN, leaves the wave lopsided for a few cycles (the high-passes after it): with GAIN +20, half-cycle peaks up to 3.5 dB
  under the new level, measured.
- **The bridge's distortion grows with the gain reduction and with the level.** Measured with the defaults
  (THRESHOLD −18 dBFS, 2:1): 1 kHz at −18 dBFS (no reduction) 0.004 % THD; at −6 dBFS (about 4.5 dB of reduction)
  1.0 %; at 0 dBFS (about 7 dB) 3.0 %, mostly 3rd harmonic. SAT off takes the harmonics out and leaves the
  compression as it is.
- **Fast recovery on low notes ripples.** A peak detector with a short recovery follows the waveform of a low note
  and distorts it: 50 Hz at −12 dBFS, THRESHOLD −30, 4:1, FAST, RECOVERY 100 ms, SAT off: 3.0 % THD; the limiter at
  LEVEL −18, 50 ms: 3.3 %. Longer recovery, A1 / A2 or SLOW attack lessen it.
- **High DRIVE with loud high notes aliases a little.** A 0 dBFS sine at 48 kHz: non-harmonic products 115 dB under
  it at 5 kHz with DRIVE +12, 76 dB under it at 10 kHz with DRIVE +12, 40 dB at 15 kHz with DRIVE +18.
- **MIX 0 % is not the dry signal.** It is the input transformer's output without compression, and the class A
  stage and the output transformer still colour it. For the untouched input use the IN lever (bypass).

`tests/check_kohaku.py` measures the built plug-in in a host (`KohakuHost`): the static curve, the knee, the
ratios, the limiter, attack and recovery times, automatic recovery, stereo link, make-up gain, switching every
control while audio runs without clicks, NaN / Inf input, block sizes, host reset, sample rates; frequency
response, class A and transformer harmonics against level, frequency and DRIVE, aliasing, SAT and DRIVE switching,
infrasonic content, denormals, intermodulation; latency, bypass, MIX, state, 64-bit, mono, tail, parameter texts,
the editor, speed. `tools/KohakuDspCheck` checks the signal processing on its own (the bridge solver against
bisection, the bridge's harmonics against the formula, the transformer's integration, the class A curve).
`tools/KohakuUiShot` opens the real editor without a window and checks both views: sizes, lettering (nothing squeezed,
overlapping or cut off, also with a 12 % wider font), the size of every text and its contrast against what is behind it,
the knobs, levers, lamps, meters, hints, every mouse button, the wheel, small screens, the view switch, themes and scales,
Undo / Redo, A / B and the host's reset(). CI runs all of it on macOS (VST3 and AU, plus `auval`) and Windows (VST3), and the name check
(`tests/name_check.sh`) on every file and commit message. Through the Audio Unit the 64-bit renders run in 32-bit
(JUCE 9.0.6's Audio Unit hosting, which `KohakuHost` uses, has no 64-bit processing: read in its sources).

## Changes in 1.1.0

New: the Simple view and the `Simple | Full` switch (see the top of this page). An update opens in Simple the first time;
one click on Full brings back the panel as it was, and that choice stays.

Easier to read, in both views and both themes, at 100 % UI scale (sizes as a text program names them):

- Names 14 px and values 15 px in Full, 18 and 20 px in Simple; the numbers on the scales 13 and 15 px, the hint bar 15 px.
  In 1.0.2 all of it was 11.3 to 12.8 px.
- Contrast of every text against what is really behind it, measured in the window: at least 4.8:1 (3.8:1 before),
  switched-off buttons and values at least 3.5:1 (2.4:1 before).
- The meters' names stand on a dark band under the face: the needle used to pass over them. The needles are thicker, the
  red of the scale is deeper.
- The position a stepped knob stands at has a larger dot with a ring, the chosen side of ATTACK is underlined, a chosen
  button has an outline.

Fixed:

- *Copy to B / A* was no Undo step: Undo took back the move before it, and the overwritten settings were lost. It is one now.
- A right or middle click turned knobs, flipped levers and pressed buttons like a left one. It does nothing now.
- The wheel turned while a stepped knob was being dragged moved it as well, and the host was told of an edit within an edit.
- A touchpad or a fine wheel sent DRIVE, MIX and OUTPUT many times too far (up to 12 dB of DRIVE for one notch). Its small
  messages now add up to what the notch is.
- The hint bar's numbers for the meters were single readings that did not match the needles (OUT by 5 dB on average on a
  voice-like signal, measured), and OUT stopped at +3.3 VU however loud it was. They are what the needles read now, past the
  end of the scale too.
- With audio arriving in blocks more than a quarter of a second apart the needles fell to rest between them.
- OVER stayed dark in bypass when the output was over 0 dBFS.
- Typed values: `1,500` for RECOVERY was read as 100 ms, `4;1` for RATIO as 6:1, `1/3` for MIX as 13 %. A1 / A2 typed with the
  Korean keyboard on and full-width digits are understood too.
- Text without a number in a host's own value field set the parameter to its default. It changes nothing now.
- A settings file that was damaged, or being written, at the moment an open window looked at it threw that window back to
  Sakura at 100 %. The window now stays as it is and reads the file again later.
- `설치.bat` / `제거.bat`: an apostrophe in the folder's path no longer ends in "permission was not granted" without a prompt.
  From folders in which Windows cannot start a batch file as administrator (`&` or `^` in the path, `( , ; =` in a path
  without a blank, `@` in one with a blank) the scripts say so before the prompt, and what to do, instead of "in use". A path
  that is too long to copy from is refused before the installed version is touched.

Changed:

- A window that would not fit the screen at the chosen UI scale opens as large as fits. The choice is kept.
- The hint bar also explains whatever name, number or scale on the panel the mouse is over.
- Shift works like Ctrl (Cmd on a Mac) for fine movement, and these keys also slow the wheel on DRIVE, MIX and OUTPUT and the
  drag on the stepped knobs.

The sound and the parameters are those of 1.0.2; sessions open as before.

## Changes in 1.0.2

Fixed:

- Several controls switched at once (an A / B switch, Undo / Redo, a state loaded, or a host moving them together) could
  still let a burst or a dip through: up to 9.7 dB over both settings (LIMIT and COMPRESS out, MIX 100 to 0 %, OUTPUT +12 to
  -12 dB; GAIN 0 to +20 dB against OUTPUT +12 to -8 dB) and up to 9.3 dB under both (THRESHOLD -42 to -12 with GAIN +20 to 0),
  measured. Such a switch is now a cross-fade between two complete gain paths: in the 33 measured, at 44.1 to 192 kHz, the
  level goes no more than 0.3 dB past either setting.
- After an A / B switch or an Undo to a higher THRESHOLD or a lower RATIO the sound stayed too quiet until the old gain
  reduction had recovered (with RECOVERY A1 for more than a second). The new settings now start from the gain reduction
  they would have by then, worked out from the level of the last 4 seconds.
- COMPRESS switched out while LIMIT was holding the level down made it drop, by up to 18.5 dB with GAIN +20 (measured),
  until the limiter had recovered. It now stays where it was.
- OUTPUT acted about 0.5 ms (24 samples) before GAIN and MIX at 44.1 / 48 kHz, 0.2 ms (19 samples) at 96 kHz, so moves
  of them against each other did not cancel on the way. All three now reach the audio at the same sample.

Changed: about 15 % less CPU at the default settings (46.8 to 39.9 ms per second of stereo audio at 48 kHz, measured
side by side with 1.0.1). A single knob that is turned moves the sound as before, and with nothing switched the sound is
that of 1.0.1: of the 508 such renders of the test suite 469 are identical sample for sample, in the others the
difference is at least 178 dB under the signal (RMS).

## Changes in 1.0.1

Fixed:

- LIMIT IN switched out together with a lower GAIN, OUTPUT or MIX let a burst through, 6 to 18.5 dB over both settings
  for about 17 ms (measured): the limiter let go in 5 ms, the gains took 20 ms. The same with COMPRESS IN switched out
  together with a lower OUTPUT (3 to 11.5 dB over both in the five level-matched switches measured).
- A block processed in the middle of an A / B switch, an Undo or the loading of a state could run on half-changed
  settings. The engine now takes the settings before or after such a change.
- Undo and Redo set every parameter back to the step's snapshot, also those the host had moved since, and Redo was lost
  while automation kept running. A step now belongs to the control that was moved.
- Enter pressed the last-clicked button again. Nothing in the window keeps the keyboard focus after a click any more.
- 24 typed for THRESHOLD or LEVEL gave the topmost position, `1.5 s` typed for RECOVERY was read as 1.5 ms.
- A value being typed was thrown away when automation moved the parameter.
- On Windows every wheel message moved a stepped knob by a position, however small: a touchpad or a fine wheel ran
  through the scale.
- Ctrl-drag (Cmd on a Mac) hardly moved DRIVE, MIX and OUTPUT; it is now a tenth of a plain drag, without a jump when
  the key is pressed or let go on the way.
- A window that was opened after loud audio lit OVER and HEAT for what had happened before.
- Copy, an A / B switch and its Undo / Redo did not tell a VST3 host that the saved state had changed. (JUCE 9.0.6 does
  not pass this on to an Audio Unit host.)
- DRIVE, MIX and OUTPUT handed hosts their unit twice, in the value text and as the parameter's label.
- NaN in a saved state, or set by a host, silenced the plug-in and was saved again: the default is taken instead.
- `설치.bat` / `제거.bat`: while the plug-in is in use nothing is changed; a `Kohaku.vst3` that is a single file is
  replaced and removed as well.

Changed: about 14 % less CPU at the default settings (43.7 to 37.7 ms per second of stereo audio at 48 kHz, on the
machine this was measured on); the version in the gear button's menu. Apart from the first two points the sound is that
of 1.0.0: before the two changes to the arithmetic, all 573 renders of 1.0.0's test suite were identical sample for
sample; with them, 417 still are, and in the others the difference is at least 176 dB under the signal (RMS).

## Build

Requirements: CMake ≥ 3.22, a C++17 compiler (Visual Studio 2019+ / Xcode 12.4+). JUCE 9.0.6 is fetched
automatically (or put a JUCE checkout in `./JUCE`, or pass `-DKOHAKU_JUCE_DIR=/path/to/JUCE`).

```
cmake -S . -B build                    # macOS: add -G Xcode
cmake --build build --config Release
```

Artefacts: `build/Kohaku_artefacts/Release/VST3/Kohaku.vst3` (and `AU/Kohaku.component` on macOS).

## License

AGPL-3.0 (see [LICENSE](LICENSE)). Kohaku uses the JUCE framework under its AGPLv3 option; if you
distribute a closed-source build you need a commercial JUCE licence instead.
VST is a registered trademark of Steinberg Media Technologies GmbH.
