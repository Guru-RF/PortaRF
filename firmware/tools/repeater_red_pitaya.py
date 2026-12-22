#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build offline FM test templates for Red Pitaya Arbitrary Waveform Manager."""

import argparse
import math
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


POINTS = 16_384
REPEAT_HZ = 1000
CARRIER_HZ = 2_000_000
DEVIATIONS = (0, 300, 1000, 1500, 2500, 5000)

GUIDE = """PortaRF Repeater Analyzer | Red Pitaya bench check

These files are waveform templates. They do not set the output voltage.
Use a Red Pitaya with a fast analog output and Arbitrary Waveform Manager.

1. With the output OFF, use a shielded 50 ohm cable and a 40 dB fixed
   attenuator between OUT1 and the PortaRF. Leave the antenna disconnected.
   Turn off the PortaRF bias tee and RF amplifier. Never connect a
   transmitter output to the receiver.
2. Extract the ZIP and upload the individual CSV files to Arbitrary Waveform
   Manager. Each has one column of 16384 normalized values without a header.
3. In Oscilloscope & Signal Generator select the 0000 Hz deviation waveform.
   Set continuous repetition to 1000 Hz, DC offset to zero and the lowest
   usable amplitude. Verify the level into 50 ohms before connecting the
   receiver. Example: 50 mV peak into 50 ohms gives about -56 dBm after
   40 dB attenuation. An unloaded voltage reading can be misleading.
4. On the PortaRF open Receive > Repeater and tune to 2.000 MHz. Enable
   OUT1 and adjust receiver gain for Measuring. Record the unmodulated
   carrier offset and noise floor. Turn OUT1 off before changing templates.
5. Keep the 1000 Hz repetition rate for every file. After each change enable
   OUT1, allow a stable reading and press Reset. Use Audio > Flat peak for
   the sine amplitude. The Meter peaks also include noise. Stop the output
   when finished.

Each 1 ms period contains 2000 carrier cycles and one modulation cycle.
Changing repetition rate scales carrier, tone and deviation together.
Changing amplitude controls the received RF level. Clock error, DAC images,
filtering and receiver noise affect actual results. This is a functional
test at 2 MHz. Validation at 145 and 435 MHz still needs an RF reference.

Nominal peak Hz     Ideal RMS Hz
"""


def waveform(deviation_hz):
    # For FM the phase modulation index is peak deviation / tone frequency.
    # Omit the endpoint so periodic playback has no duplicated sample.
    cycles = CARRIER_HZ // REPEAT_HZ
    beta = deviation_hz / REPEAT_HZ
    for n in range(POINTS):
        angle = math.tau * n / POINTS
        yield math.sin(cycles * angle + beta * math.sin(angle))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="output ZIP file")
    args = parser.parse_args()
    with ZipFile(args.archive, "w", compression=ZIP_DEFLATED) as archive:
        guide = GUIDE
        for dev in DEVIATIONS:
            samples = "".join(f"{value:.10f}\n" for value in waveform(dev))
            archive.writestr(f"FM2M_{dev:04d}Hz.csv", samples)
            guide += f"{dev:15d}     {dev / math.sqrt(2):12.1f}\n"
        archive.writestr("README.txt", guide)


if __name__ == "__main__":
    main()
