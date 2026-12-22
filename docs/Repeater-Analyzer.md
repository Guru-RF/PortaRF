# Repeater Analyzer for PortaRF

Open **Receive > Repeater** to measure a 2 m or 70 cm FM repeater output. The app only receives. It runs on the handheld without a PC. You can listen through the speaker or headphones while taking measurements.

**Development build `rpt-dev7`** fills the 320 × 480 PortaRF display. Both FM peaks, voice levels, loudness and a spectrum are visible together. **Guide** opens a quick check on the handheld. A 240 × 320 screen retains the compact Meter and Audio pages. Verify the readings with a calibrated RF source before using them to set a transmitter.

![Simulated Repeater meter, Audio and Guide panels](images/repeater-analyzer.png)

These panels use the firmware renderer and simulated I/Q. The input combines a 1 kHz test tone, 123 Hz CTCSS, a small second harmonic and a +24 Hz carrier offset. The tuning and control rows are outside this preview.

## Record on a computer

With Mayhem running, use the [USB serial logger](../SERIAL.md) to save the complete measurement stream and all 80 spectrum bins. The computer adds UTC timestamps. The USB logger works without an SD card and can run alongside SD logging.

## Install on the 2 MB PortaRF

1. Back up the microSD card and keep a known working PortaRF release for recovery. For a new card, follow the [Quick Start Guide](Quick-Start-Guide.md) to prepare the FAT32 filesystem and SD data.
2. Copy `PortaRF-rpt-dev7.ppfw.tar` into `FIRMWARE/` on the card. Leave the archive intact. The development archive contains `FIRMWARE/portapack-mayhem_rpt-dev7.bin` and matching external apps.
3. With reliable power, select the archive in **Utilities > Flash Utility**. Let the update and restart finish before removing power. This updates the full firmware and bundled SD apps.

## Take a measurement

1. **Turn the dial counterclockwise to lower the volume** or clockwise to raise it. **Vol** is selected on entry. Startup volume is the lower of the saved level and 70. This cap leaves the saved level unchanged until you adjust the dial. The speaker and headphones get progressively more gain from 90 to 99. At 99, ordinary signals receive about 12 dB of digital boost, 6 dB more than in `rpt-dev5`. Settings 0–89 are unchanged. Loud playback peaks are soft-limited. Turn down before connecting headphones.
2. Tune to the **output** frequency. The initial setting is 438.800 MHz NFM. Saved app settings may restore your last frequency. Select the frequency to enter a different one, or highlight it and turn the dial to tune by **Step**. Tap anywhere on the meter or spectrum to return the dial to **Vol**.
3. Leave **SQ** on **Auto** for silence between calls. **RX** means the carrier gate is open. **QUIET** means it is closed. **Open** bypasses the gate for weak signals and lets you hear idle hiss. **Mute** turns off monitoring. The thin signal bar shows peak channel level every 100 ms.
4. Start with **A** (RF amplifier) off. Adjust LNA and VGA for a steady signal with valid readings. Nearby strong transmitters can overload the receiver even when the channel reading looks low.
5. Select **Lim** for ±2.5 or ±5 kHz. Both limits are tracked continuously. Switching between them preserves the session and leaves the filters and loudness scale unchanged.
6. Press **Reset** at the start of the transmission you want to compare. Reset, retuning and changing gain clear held peaks, time over limit, loudness history and the audio reference.
7. Press **CSV** to start a new `LOGS/RPT_????.CSV` file, then **Stop** before removing the card. Each report includes the device clock, session number, settings and status. Blank fields mean unavailable readings. Within a session, `valid_windows × 0.4` gives the measured time in seconds. An **SD error** stops logging.

CTCSS detection runs automatically. A repeater may require 131.8 Hz on its input and transmit a different tone or none on its output. You can listen regardless of the detected tone. **Audio** opens the spectrum page. The speaker uses Mayhem’s 24 kHz NFM demodulator, 300 Hz high-pass filter and de-emphasis. The meter receives an independent 48 kHz complex signal before audio demodulation, with 128 buffers of 32 samples (about 85 ms) to absorb brief processing delays. Volume, speaker mute and carrier squelch affect playback only.

The meter settles for 200 ms at startup and after each invalid reading. Each measurement takes 400 ms. Invalid windows are excluded from the session totals and interrupt short-term loudness. Held values remain visible during a dropout.

**Orange 50ms readings** are a preview of the latest clean 50 ms interval within an invalid 400 ms window. Two consecutive intervals must pass the clipping, continuity, carrier and tuning checks before a preview appears. Only positive peak, negative peak and RMS deviation use the preview. The reason for rejecting the full window stays on screen. Previews stay out of held peaks, session totals, loudness and the normal CSV measurement fields. USB logs record them separately in the three `preview_` columns. Wait for full readings before adjusting a transmitter.

| Indication | What to check |
|---|---|
| No carrier / No lock | Check for a strong, steady carrier, correct tuning, fading or interference. |
| RX clipping | Reduce gain or add attenuation. The ADC or channel samples reached a rail. |
| Off center | The measured mean offset exceeded ±2.5 kHz. Check tuning and the receiver reference. |
| Sample loss | The radio missed a sample buffer. Discard this interval and check whether it recurs. |
| Meter busy | The measurement queue filled while audio continued. The affected window is excluded. |

### Can the repeater be louder?

Check the repeater’s allowed deviation and select the corresponding **Lim** first. Start a fresh session with **Reset**. Use a known input level and include both normal and loud passages. A quiet caller alone cannot establish that the transmitter has spare gain. **NOW** and **HOLD** use the larger absolute peak of the two polarities, including CTCSS. The white ticks mark 100% of the selected limit.

![Three simulated measurements showing UNDERUSED at 43%, IN RANGE at 77% and OVER LIMIT at 109%](images/repeater-levels.png)

In this simulation the 131.8 Hz tone contributes 270 Hz of deviation. The 1 kHz audio contributes 800, 1650 and 2450 Hz respectively. In the last example the audio alone is below the 2500 Hz limit, but the combined FM peaks exceed it. Both audio counters still read zero.

| Display | Interpretation and next step |
|---|---|
| **CARRIER ONLY** or **CHECKING LEVEL** | Wait for modulated audio. The level check needs eight active 400 ms windows (3.2 s total) before reporting underuse. |
| **UNDERUSED** in yellow | Held peak below 60%. Check the input and repeat with a known source. If the input is correct, try a small transmit audio adjustment, reset and retest. |
| **IN RANGE** in green | Held peak from 60% to just under 89.1%. Check the loudest expected input and compare loudness on identical material. |
| **NEAR LIMIT** in amber | Held peak within 1 dB of the limit. Leave gain steady and check the limiter. |
| **OVER LIMIT** or **OVER LIMIT HELD** in red | A current or earlier valid peak exceeded the selected limit. Check transmit peaks before adding gain. Red held values stay visible through a dropout. **OVER** is the fraction of valid sample time over the limit. |
| **RX CLIPPING** in red | Lower receiver gain or add attenuation before judging the repeater. |

The underuse and near-limit thresholds are operating guides. They do not establish compliance or give a safe gain increase. If peaks are already high and speech is quiet, check the audio source, compression and peak limiting. Compare the same passage before and after each change. Reset the measurement and retest with a loud input after every adjustment.

**Audio levels** use the recovered 300–3400 Hz, de-emphasized mono signal before K-weighting, with the same fixed 5 kHz reference as the loudness meter. **RMS** and **PEAK** describe the last 400 ms. **AVG** is the power average of all valid windows and **HOLD** is the highest audio peak since reset. The audio and LUFS bars span −60 to 0 in their respective units.

**CEIL** counts 20 ms frames containing at least one sample at or above −1 dBFS. **CLIP** counts individual samples at or above 32000/32768 of full scale (about −0.21 dBFS) in either polarity. Both counts reset with the session. These are TailChaser Monitor thresholds applied here to recovered FM audio at 48 kHz. They flag high levels on this receiver’s reference scale. They cannot prove that the original digital feed clipped. Use the red FM warning even if both counters read zero. CSV logs include the levels, counters and assessment.

The **Auto** gate examines the 24 kHz NFM channel in 8 ms blocks, looking for the steady envelope of a carrier. It requires two good blocks to open and uses an 8 ms audio delay and 1 ms fades to reduce noise bursts. A weak, fading or interfering signal can affect it. No CTCSS match is required. Monitoring volume, squelch and soft limiting leave the measurement path unchanged.

### If nothing moves

Start with low volume, select **Open** and check that the speaker is unmuted. On an idle channel, expect hiss, an RF level in dBFS and **No carrier** or **No lock**. The deviation bars require a steady carrier. A brief change of VGA gain should change the displayed noise level. Return to the original gain before measuring.

During a confirmed transmission, compare with Mayhem’s **Receive > Audio** on the same output frequency in NFM at 16K0 with squelch open. If both are quiet, check the antenna and connection. If Audio receives clearly and Repeater stays blank, note the status, RF level and gain settings. A recurring **Sample loss** indication means the receiver is dropping data, so those intervals cannot be used to assess modulation.

## Read the meter

- **Deviation** includes subaudible modulation. The receiver decimates from 3.072 MHz to 48 kHz complex I/Q and applies a channel filter. The phase difference between consecutive samples gives frequency in Hz. A 5 Hz tracking filter removes slow carrier drift and a 4 kHz low-pass limits discriminator noise. Peaks and RMS refer to that waveform. Time over limit counts valid samples whose absolute deviation exceeds the selected limit.
- **Carrier offset** is the mean discriminator frequency before drift removal. Both oscillators and any mean modulation contribute. Establish receiver error using a known RF reference before attributing offset to a transmitter.
- **RF level** is channel RMS in dBFS relative to complex magnitude 32768. It depends on gain, filtering and the receiver. An absolute dBm reading would require RF calibration.
- **CTCSS** reports the nominal frequency of a coherent match among 50 standard tones from 67.0 to 254.1 Hz and its estimated peak deviation. Weak tones below roughly 45 Hz deviation or ambiguous matches can be blank.
- **99% bandwidth** estimates occupied bandwidth by discarding 0.5% of the measured RF power at each edge. The analyzer averages twelve Hann-windowed FFTs per report (sixteen in `rpt-dev2`) with 187.5 Hz bins. The channel filter, noise and adjacent signals affect this estimate. Wide signals can be under-reported.
- **Speech** uses fixed mono scaling of 5 kHz peak deviation for full scale, a 300–3400 Hz voice band, 300 Hz one-pole de-emphasis and [ITU-R BS.1770 K-weighting](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1770-5-202311-I%21%21PDF-E.pdf). The 400 ms and rolling 3 s windows follow the momentary and short-term durations in [EBU Tech 3341](https://tech.ebu.ch/docs/tech/tech3341.pdf). There is no audio AGC, speech detection or integrated programme gate. Compare equivalent passages with identical settings. Tones and noise also contribute.

## Compare audio response and distortion

Press **Audio** for the deviation spectrum through 3.75 kHz, with 46.875 Hz bins and a 5 kHz peak reference. **Meter** returns to the main panel.

Apply a steady, accurately timed 1 kHz sine wave. Once **Test tone** reads 1000 Hz, press **Ref 1k**. Keep the source audio drive constant and step through 300, 500, 1000, 1500, 2000, 2500 and 3000 Hz. Allow a full, stable window at each step. The two rows show measured flat response and calculated response after digital de-emphasis, each relative to its own 1 kHz reference. This manual sweep can reveal transmitter pre-emphasis. For a receiver-only check, hold the generator's FM deviation constant instead.

Test-tone readings require one listed tone to account for at least 90% of voice-band power. SINAD compares total power with the residual after removing the fundamental. THD+N gives residual RMS as a percentage of fundamental RMS. Both use the voice band before de-emphasis. Frequency mismatch, generator distortion and receiver noise contribute to the residual. The display caps SINAD at 50 dB and THD+N at a minimum of about 0.32%.

## Bench verification

**Never connect a repeater transmitter output directly to the PortaRF.** For generator tests use a shielded 50 Ω path with appropriate attenuation, bias tee off and RF amplifier off. Start at low generator power. Check the level at the receiver input, including cable loss and attenuation.

1. At 145 and 435 MHz, measure an unmodulated reference first. Record carrier offset and check that gain changes do not introduce clipping or sample loss.
2. Use a known FM source such as the SSG5040X. At each carrier test 300 Hz, 1 kHz and 3 kHz modulation at 300, 1000, 1500, 2500 and 5000 Hz peak deviation. Repeat at several known input levels. Reset between runs and log the settings and readings.
3. For an ideal sine, expect opposite signed peaks and RMS equal to peak divided by √2. A 1 kHz sine at ±2.5 kHz gives about 1768 Hz RMS and, with this app's fixed audio scale, about −19.9 LUFS. Compare measured errors across the sweep before assigning any accuracy figure.
4. Add 123.0 Hz CTCSS at 310 Hz peak deviation if the source supports it. Verify the separate CTCSS reading, then remove the tone and check that it clears. Test deliberate offsets and a signal interruption. Check the CSV against the display and watch for sample loss during extended logging.

### Optional Red Pitaya check at 2 MHz

On boards with fast analog outputs, [Arbitrary Waveform Manager](https://redpitaya.readthedocs.io/en/latest/appsFeatures/applications/arb_manager/arb_manager.html) can replay a synthesized low-frequency FM carrier. The STEMlab 125-14 4-Input lacks these outputs. Generate the templates offline with Python 3 from the repository root.

```sh
python3 firmware/tools/repeater_red_pitaya.py RedPitaya-FM.zip
```

Extract the ZIP and follow its `README.txt` for attenuation, level checks and expected RMS readings. Each 16,384-point file contains 2,000 carrier cycles. Set the **waveform repetition rate to 1 kHz** and tune the PortaRF to **2.000 MHz**. The first file provides an unmodulated baseline. The others cover 300 to 5000 Hz peak deviation. The DAC, clock and receiver contribute to the readings. Repeat the RF checks at 145 and 435 MHz with a suitable source.

## Build and run the host tests

Use the repository's Arm GNU 9.2.1 toolchain on `PATH`, a host C++ compiler, CMake, Ninja, GNU Make, LZ4 and Python 3 with PyYAML. From the repository root, build the baseband images first so the packager can include all matching apps.

```sh
export VERSION_STRING=rpt-dev7
cmake -G Ninja -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -S . -B build-rpt7
cmake --build build-rpt7 --target baseband --parallel
cmake --build build-rpt7 --target ppfw build_tests --parallel
ctest --test-dir build-rpt7 --output-on-failure
cd build-rpt7/firmware
cp portapack-mayhem_OCI.ppfw.tar PortaRF-rpt-dev7.ppfw.tar
sha256sum PortaRF-rpt-dev7.ppfw.tar > PortaRF-rpt-dev7.ppfw.tar.sha256
```

The [host tests](../firmware/test/baseband/repeater_test.cpp) include a simulated 8-bit ADC and a scalar model of the production FIRs at two input levels, three tones and five deviations. They also check carrier gating, playback gain, CEIL and CLIP boundaries, held peaks, CTCSS-only intervals, queue overflow, signal interruptions and partial previews. They exercise the same [analyzer](../firmware/baseband/repeater_analyzer.cpp) as the M4. They do not model analog gain, RF interference, hardware clock errors or execution deadlines.
