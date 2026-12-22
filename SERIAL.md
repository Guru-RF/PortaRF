# PortaRF Repeater Analyzer · USB serial logging

Record the output of **Receive > Repeater** over USB-C for analysis on a computer. The `rpt-dev7` firmware sends one CSV row per completed measurement window, including rejected windows. Each row has **136 fields**, including all 35 SD log fields and 80 spectrum bins. The recorder adds a **137th field**, `received_utc`, from the computer clock.

The stream contains measurements. It does not record conversations, raw audio or I/Q samples. You can listen, mute the speaker or use automatic squelch while logging. The volume boost and playback limiter have no effect on the readings.

## Record a session

1. Use the [Repeater Analyzer firmware](docs/Repeater-Analyzer.md) from this branch. Leave the PortaRF in **Mayhem mode** and connect a USB data cable. HackRF mode exposes a different interface.
2. Open **Receive > Repeater**, tune to the repeater output and set **Lim** to the correct peak deviation. For example, to monitor 438.800 MHz, enter `438.8000`. The app detects output CTCSS automatically. A 131.8 Hz match is optional.
3. Press **Reset** if you want fresh peak holds and counters. Start the recorder below. **Ctrl+C** stops recording and returns the serial port to the Mayhem shell.

From the repository root on Linux or macOS, run the [Python 3 recorder](firmware/tools/repeater_capture.py). It uses the standard library. No SD card, Python packages or **CSV** button are needed.

```sh
python3 firmware/tools/repeater_capture.py --start -o repeater.csv
```

On Linux the recorder looks for a single Mayhem device under `/dev/serial/by-id/`. To specify the device, or stop after a set number of reports, use these examples.

```sh
# Linux, 150 reports including idle windows
python3 firmware/tools/repeater_capture.py --port /dev/ttyACM0 --count 150 -o check.csv

# Long session, each USB reconnect starts a new numbered file
python3 firmware/tools/repeater_capture.py --start --reconnect -o evening.csv

# macOS, find the actual device name and substitute it below
ls /dev/cu.usbmodem*
python3 firmware/tools/repeater_capture.py --port /dev/cu.usbmodem1234 --start -o check.csv
```

- `--start` opens Repeater if needed. An already running measurement session continues. Omit this option if you want to open the app yourself.
- Omit `-o` for a new time-stamped filename. The recorder refuses to overwrite an existing file and flushes each complete row. A disconnected cable leaves earlier rows on disk.
- `--reconnect` retries a lost connection every two seconds at the same device path. After `evening.csv`, the next file is `evening-002.csv`. The report count applies across all parts. Missing time cannot be recovered. Closing the app normally stops the recorder. Prefer the stable Linux by-ID path if the device number changes.
- Use **one serial client at a time**. Close terminal programs and Mayhem Hub before starting the recorder. On Linux, if access is denied, check ownership with `ls -l /dev/ttyACM0`. For temporary access to your own device, run `sudo setfacl -m "u:$(id -un):rw" /dev/ttyACM0` on the computer connected to the radio. Substitute the actual device path. A reconnect can clear this permission.

## Read the file

**Filter on `status == Measuring` for valid RF and audio results.** Blank fields mean unavailable. A zero is a measured value or a flag that is off. Keep the rejected rows to identify quiet periods, dropouts, overloads and missed samples.

A valid window covers **400 ms**, about 2.5 reports per second. The analyzer allows another 200 ms to settle after starting, retuning, resetting or rejecting a window. An idle channel typically gives a `No lock` row about every 600 ms. `NO CARRIER` with `carrier=0` is normal between calls. Silence alone never means the transmitter is underused.

For comparing transmit levels, use a known input and include loud passages. **NOW** and **HOLD** include CTCSS. A quiet voice may still produce excessive instantaneous peaks. A red FM warning takes priority even when both audio counters are zero.

| Assessment | Interpretation |
|---|---|
| `CHECKING LEVEL` | Allow at least eight valid windows with active audio, 3.2 seconds total, before judging underuse. |
| `UNDERUSED` | Held peak below 60% of the selected limit with enough active audio. Check the source level first. |
| `IN RANGE` | Held peak from 60% to just below 89.1%. Repeat with the loudest expected input. |
| `NEAR LIMIT` | Held peak within 1 dB of the limit. Check peak limiting before adding gain. |
| `OVER LIMIT` / `OVER LIMIT HELD` | A peak now or earlier exceeded the selected limit. The hold lasts until reset, retuning or an RF gain change. |
| `CARRIER ONLY` / `NO CARRIER` / `NO LOCK` | Insufficient voice-band modulation, no detected carrier or no reliable full-window measurement. |
| `AUDIO CLIP RISK` / `RX CLIPPING` | High recovered audio level or receiver overload. Reduce receiver gain for RX clipping. |
| `OFF CENTER` / `SAMPLE LOSS` / `METER BUSY` / `SETTLING` | Check tuning, sample continuity or readiness. Wait for a valid window. |

These thresholds are operating guides. Validate the receiver with a known FM source before relying on its absolute accuracy. The [measurement guide](docs/Repeater-Analyzer.md) explains the filters, voice comparison and bench procedure.

## Field reference

### Time, settings and validity

| Column | Meaning |
|---|---|
| `timestamp` | Handheld clock at report delivery, `YYYYMMDDhhmmss`. It can repeat within a second or be unset. Import as text. |
| `received_utc` | Computer time when the complete line arrived, ISO 8601 UTC with milliseconds. Added only by the Python recorder. Use this for wall-clock time if the handheld clock is unset. |
| `uptime_ms` | Handheld system time in milliseconds at report delivery. Use differences for timing. The 32-bit value wraps after about 49.7 days. |
| `report_id` | 32-bit report sequence assigned by the baseband before sending each completed window. A gap means reports were skipped. It restarts when the analyzer is reopened. |
| `session` | Measurement generation. **Reset**, tuning or changing RF gain starts a new session. Switching limits, speaker settings or starting the recorder preserves the session. |
| `frequency_hz`, `step_hz` | Tuned output frequency and dial step in Hz. |
| `amp`, `lna_db`, `vga_db` | Receiver RF amplifier switch (0 or 1), LNA gain and VGA gain in dB. |
| `limit_hz` | Selected absolute FM peak limit, 2500 or 5000 Hz, applied to each polarity. |
| `status` | `Measuring` for a valid report. Other states are `No lock`, `Clipping`, `Off center`, `Sample loss`, `Meter busy` and `Settling`. |
| `assessment` | Plain-language indication from the meter, as listed above. |
| `rf_dbfs` | Channel RMS level relative to full-scale complex I/Q. Receiver gain affects it. A calibrated dBm value requires an RF reference. |
| `carrier` | 1 when the speaker path detects a carrier at report time, 0 otherwise. Its short detection interval can disagree with the full-window status during transitions. |
| `squelch`, `volume` | Playback setting (`Auto`, `Open` or `Mute`) and volume from 0 to 99. |
| `valid_windows`, `active_windows` | Cumulative accepted windows and accepted windows with significant audio beyond the sub-tone. Multiply by 0.4 for seconds. |
| `active_audio` | 1 when this valid window meets the audio activity threshold, 0 otherwise. Test tones also count. |
| `m4_missed` | 16-bit baseband DMA missed-buffer counter at the end of the report. Check for changes. USB report gaps and RF sample loss are separate issues. |

### FM and CTCSS

| Column | Meaning |
|---|---|
| `peak_pos_hz`, `peak_neg_hz` | Signed positive and negative peak deviation in this valid window, in Hz. |
| `rms_hz` | RMS deviation in Hz after slow carrier tracking and the 4 kHz deviation filter. |
| `hold_pos_hz`, `hold_neg_hz` | Highest positive and most negative valid peaks in the session, in Hz. Held values survive rejected windows. |
| `now_percent`, `hold_percent` | Larger absolute peak of the two polarities divided by `limit_hz`, multiplied by 100. Current window and session hold respectively. |
| `over_percent` | Percentage of **valid sample time** over the selected limit, accumulated since reset. This differs from peak utilization and the percentage of rows with an over-limit peak. |
| `over_2500_percent`, `over_5000_percent` | Same cumulative time calculation at both limits. Serial percentages of time use six decimal places to show brief excursions. |
| `offset_hz` | Signed mean carrier offset in Hz. Both receiver and transmitter oscillator errors contribute. |
| `ctcss_hz`, `ctcss_peak_hz` | Detected standard CTCSS frequency and its own peak deviation, both in Hz. Blank without a confident match. |
| `obw99_hz` | Estimated 99% occupied RF bandwidth in Hz, subject to the receiver channel filter. |
| `preview_pos_hz`, `preview_neg_hz`, `preview_rms_hz` | Optional 50 ms preview inside a rejected window, in Hz. These never enter the accepted measurements, held peaks or session statistics. |

### Recovered audio and test tones

| Column | Meaning |
|---|---|
| `mono_lufs_m`, `mono_lufs_s` | Fixed-scale, K-weighted mono loudness over 400 ms and the last continuous 3 s. A rejected window interrupts the 3 s history. |
| `audio_rms_dbfs`, `audio_peak_dbfs` | Current RMS and sample peak in dBFS after 300–3400 Hz voice filtering and de-emphasis, before weighting and speaker gain. |
| `audio_avg_dbfs`, `audio_hold_dbfs` | Session mean power expressed in dBFS and highest recovered audio peak in dBFS. |
| `ceil_frames`, `ceil_now` | Session count of 20 ms frames reaching −1 dBFS and a flag for any such frame in this valid window. |
| `clip_samples`, `clip_now` | Session count of samples reaching magnitude 32000/32768 (roughly −0.21 dBFS) and a flag for any such sample in this valid window. |
| `test_hz` | Recognized steady test tone at 300, 500, 1000, 1500, 2000, 2500 or 3000 Hz. Tone-specific fields are blank without a match. |
| `flat_peak_hz`, `deemph_peak_hz` | Tone peak deviation in Hz and its calculated peak after the de-emphasis response. |
| `sinad_db`, `thdn_percent` | Signal plus noise and distortion relative to residual noise and distortion in dB, and residual RMS relative to the fundamental in percent. The estimator caps SINAD at 50 dB and floors THD+N near 0.32%. |
| `ref_flat_hz`, `ref_deemph_hz` | Saved flat and de-emphasized peaks from **Ref 1k**. Capture with a steady 1 kHz tone. |
| `flat_response_db`, `deemph_response_db` | Current test-tone amplitude relative to the corresponding saved 1 kHz reference, in dB. |
| `spectrum_01_db` … `spectrum_80_db` | Eighty bins of the filtered deviation spectrum before voice filtering. Bin number multiplied by 46.875 gives its center frequency in Hz, from 46.875 to 3750. Values run from −80 to 0 dB relative to 5 kHz peak. All are blank for a rejected window. |

The fixed audio reference is 5 kHz peak deviation before voice filtering. CEIL and CLIP use the TailChaser Monitor thresholds on this recovered signal at 48 kHz. They cannot establish whether an earlier digital audio feed clipped. Compare loudness using the same source passage and filtering.

## Use the USB shell directly

Use a raw USB CDC terminal with local echo off, carriage return for Enter and no flow control. The recorder sets 115200 baud, 8N1. In Mayhem, press Enter to see `ch> `. The shell echoes commands.

| Command | Result |
|---|---|
| `info` | Check the firmware version. `help` should list `rptlog`. |
| `appstart repeater` | Open the analyzer if it is closed. |
| `rptlog once` | Emit a CSV header, the **next** completed report and `ok`, then return to the prompt. |
| `rptlog` | Emit the header once and stream new reports until you press **Enter**, **q** or **Ctrl+C**, or close the app. |

Commands end with CR (`0x0D`). CSV lines are ASCII with CRLF endings. Parse by line, independent of USB packet boundaries. Skip the command echo and read the header beginning with `timestamp,session,frequency_hz,`. The last column on the wire is `spectrum_80_db`. Ignore the closing `ok` and `ch> ` prompt. Stop streaming before sending another command. The first 35 columns have the same names and order as the SD log. The SD log rounds `over_percent` to two places.

The device buffers four reports and discards the oldest if the computer falls behind. A stalled USB write times out. Without `--reconnect`, start a fresh capture after a disconnect. There is no replay of earlier reports. Use the independent SD logger as a backup for long sessions.

## Check a recording offline

This example prints the highest absolute **current** peak in the file, the number of accepted windows and the count of windows containing an excursion. It works even when the session began before the recording.

```sh
python3 - repeater.csv <<'PY'
import csv
import sys

valid = over = 0
highest = 0
with open(sys.argv[1], newline="") as handle:
    for row in csv.DictReader(handle):
        if row["status"] != "Measuring":
            continue
        peak = max(abs(float(row[k])) for k in ("peak_pos_hz", "peak_neg_hz"))
        highest = max(highest, peak)
        valid += 1
        over += row["assessment"] == "OVER LIMIT"
if valid:
    print(f"{valid} valid windows, {highest:.0f} Hz peak, {over} windows over limit")
else:
    print("No valid windows. Check the status column and wait for a transmission.")
PY
```

For a session-wide time percentage, read the final `over_2500_percent` or `over_5000_percent` for that session. Do not sum cumulative percentages or held values. Group comparisons by frequency, RF settings, session and selected limit.
