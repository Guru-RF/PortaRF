# TailChaser on PortaRF

Open **Receive > TailChaser** in `rpt-dev9` and tune to the repeater **output**. The initial setting is **438.800 MHz NFM**. TailChaser shares saved tuning, gain and step settings with [Repeater](Repeater-Analyzer.md). It works on the handheld without a computer.

The dial starts on **Vol**. Tap the display below the tuning controls to return the dial to volume. **Auto** quiets the speaker between transmissions. **Open** lets you hear weak signals and noise. **Mute** keeps the speaker quiet while the decoder continues to run.

## Read the display

![Simulated TailChaser panel showing 131.8 Hz CTCSS and an input clipping warning from repeater ON0TST](images/tailchaser.png)

The simulation uses the TailChaser transmitter, a 131.8 Hz tone, voice-band test tones and noise. ON0TST reports clipping at its input on SvxLink talkgroup 8670. The first message is still visible while the next one arrives.

| Display | Meaning |
| --- | --- |
| Output CTCSS | The tone detected on the received signal, such as **131.8 Hz**. **None** means the receiver has a valid carrier but no confident match. **--** means the measurement is unavailable. The repeater may use a different input tone. |
| Subaudio | The upper plot covers 0–400 Hz at 5 Hz spacing. The orange region marks the data band around 280 Hz. An orange peak alone does not confirm a message. |
| Audio | The wider spectrum covers 0–3.75 kHz. Both plots show relative levels on a 65 dB scale referenced to 5 kHz peak deviation. |
| Listening / Receiving data | The detector is searching for sync or collecting a frame. Only a complete message with a valid checksum updates the text. |
| Last decoded | The sender callsign and mode, plus station, report and talkgroup when sent. **#** counts accepted frames, including repeats. A missing field shows **--**. |

### Repeater input warnings

The **P** flag identifies a **Repeater**. With P clear, **Hotspot / node** covers both SmartSPOT and simplex senders. Compact displays use **Node**. The receiver only shows input warnings when P is set.

| Red warning | Report from the repeater |
| --- | --- |
| INPUT CLIP (X) | The station's audio clipped at the repeater's input sound card. |
| INPUT OFF FREQ (F) | The station was off frequency on the repeater input. |
| INPUT WIDE (W) | The station exceeded the input deviation limit. |

TailChaser currently sends X and P. The decoder also accepts F and W. A blank warning row means no warnings were reported. The warnings belong to the last verified frame and clear when a new message omits them. **Receive > Repeater** measures offset and deviation on the channel tuned by the PortaRF. When tuned to the output, those measurements describe the repeater transmitter.

### Reception

A complete message takes about four to seven seconds from the start of a transmission. If you tune in mid-frame, leave the receiver on the channel for the next one. A normal FM repeater can show CTCSS and both spectra without sending any data. On SmartSPOT the transmitter must have subaudio enabled.

The last good message stays visible when the carrier drops or a later frame fails. **Clear decoded text** clears the message and count while reception continues. Retuning or changing RF gain also clears the decoder and restarts acquisition. The [USB measurement logger](../SERIAL.md) remains available in **Receive > Repeater**.

## Verification

The host tests exercise all four frame lengths, the ON0TST test vector, warning flags, legacy frames, a zero talkgroup, error correction, checksum rejection, unsupported versions, interrupted reception and tone separation. Run them from a configured build directory with `cmake --build . --target build_tests` followed by `ctest --output-on-failure`.
