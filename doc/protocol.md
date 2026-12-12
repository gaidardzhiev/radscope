# Experiments

For a person with a GC-03 running Rad Pro. None of these has been carried out. One GC-03
with Rad Pro 3.2 was read for a few minutes on 11 December 2026, which is no experiment;
until one is made, nothing in this repository is evidence about a real instrument. Keep
every archive, including those of failed runs; no command modifies them.

Do not open the device. Everything here works through the USB port.

## Before

1. Set the clock of the device in its own menu; radscope changes no settings. Set its
   logging interval (for experiment 2) there too.
2. Note device, tube selected in the menu, sensitivity, firmware version, power supply,
   place, height above the floor, indoors or outdoors, weather, start and end.
3. Find the port (`/dev/ttyACM0` or similar; `dmesg` shows it) and look at the raw data:

		radscope ui -D 'in=!radscope src gc03 /dev/ttyACM0' raw

	The first minute shows identity, parameters and counts. If not, stop and keep the output
	of `radscope src gc03 -T 60 /dev/ttyACM0`.

`verify` prints each test with its numbers and returns 3 if one fails. Thresholds and their
reasons are in `doc/accept.md`. A run of a `simulator` is labelled as simulated.

How long to measure: with background and sample measured equally long at 30 CPM, an increase
of the size below is found with 95 % probability at alpha = 0.001
(`radscope calc dlim n0 t0 t 0.001 0.05`, divided by the background rate).

| each measured for | detectable increase |
|---|---|
| 10 min | 40 % |
| 30 min | 23 % |
| 1 h | 16 % |
| 4 h | 8 % |
| 12 h | 5 % |

## 1. Background for 24 hours

Device at rest, nothing moved nearby, computer not suspended.

	radscope src gc03 -T 87000 /dev/ttyACM0 | radscope log -q run/background
	radscope verify -k background run/background

Tests duration, live time, dispersion, Allan deviation, jitter and loss. Dispersion or Allan
deviation failing only at 10 minutes and more can be natural: radon progeny follow
ventilation and rain. Repeat before blaming the instrument. Failing at 10 s to 60 s is a
finding about the instrument.

## 2. Host record against the data log of the device

Logging interval of the device 1 min or less, run of at least 2 h, then download into the
same archive:

	radscope src gc03 -T 7200 /dev/ttyACM0 | radscope log -q run/datalog
	radscope src gc03 -d /dev/ttyACM0 | radscope log -q run/datalog
	radscope verify -k datalog run/datalog

Both are the same counter, so every logged value must lie between neighbouring host values
after allowing 2 s. The download reads the log; it does not erase it.

## 3. Potassium chloride

A sealed bag of potassium chloride sold as a salt substitute or fertilizer contains natural
K-40. Keep the bag closed, the device in its case and dry.

1. Background for 4 h at the place of the experiment, bag in another room.
2. The bag against the side of the device where the tube is, 4 h, nothing else changed.
3. Background again for 4 h.

		radscope verify -k same run/kcl-before run/kcl-after
		radscope verify -k elevated run/kcl-before run/kcl

No expected ratio is given: it depends on tube, case, mass and geometry. No increase is a
possible result, since beta radiation is partly stopped by the case. Record it as it is.

## 4. Same place on several days

Three days or more, the same place and hour, 4 h each.

	radscope verify -k same run/day1 run/day2 run/day3

A FAIL means that the rates differ by more than counting statistics. Weather does that;
compare with rain and pressure before concluding anything.

## 5. Altitude

Cosmic radiation increases with altitude, the contribution of the ground does not follow it.
Compare places with similar surroundings and a large difference in height, for example the
bottom and the top station of a cable car, both outdoors on similar ground; or over deep water
and on a mountain lake. 1 h or more each, with position:

	radscope merge -t 5 '!radscope src gc03 /dev/ttyACM0' '!radscope src gps /dev/ttyUSB0' | radscope log -q run/high
	radscope verify -k elevated run/low run/high

Different rock can outweigh the effect in either direction; that is why one pair of places
proves little. Ask the operator before using it in an aircraft.

## 6. Official station

The Joint Research Centre of the European Commission shows hourly means of the gamma dose rate
of some 5000 stations in Europe, for up to 35 days back, at https://remap.jrc.ec.europa.eu
(EURDEP). The site was not used here; check its availability and terms before relying on
it. National authorities often publish their own stations. Reading the map tells
the operator of the site which region interests you; radscope sends nothing.

1. Place the device outdoors, protected from rain, 1 m above grass, as near to the station as
   allowed, for 7 days.
2. Write down the hourly values of the station for the same hours, in UTC.
3. Compare changes, not levels:

		radscope stat -w 3600 < run/official/DAY.tsv

	Do both rise in the same hours, for example with rain?

Absolute values will differ and that is no fault. Official stations use other detectors
(ionization chambers, proportional counters or large GM tubes) calibrated in ambient dose
equivalent; a GM tube has its own background, energy response and share of cosmic radiation.
Do not adjust the sensitivity of the device to make the numbers agree.

## 7. Pulse timestamps

Only with the firmware in `firmware/`, which has never run on a device. Read `doc/device.md`
first.

## Afterwards

Update the evidence status in `readme.md` with date, device, firmware and the output of
`verify`. Only such a run may turn a component into HARDWARE_VERIFIED.
