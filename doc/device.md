# Device: Rad Pro on the FNIRSI GC-03

Read in Rad Pro 3.2, commit `6aada779c235f75c181651506a5ec5ef2dedb467`. Paths are below
`platform.io/` in that tree. Everything here comes from the source code. One GC-03 with
Rad Pro 3.2 was read for a few minutes on 11 December 2026; none of the points below was
checked on it.

## Pulse path of the original firmware

| step | where |
|---|---|
| The target is board `ch32f203rc`, `GC03`, application at 0x08006000 | `platformio.ini:160-185` |
| System clock 96 MHz; timers on APB1 are clocked at 96 MHz | `src/stm32/gc03.h:12-19`, `src/stm32/gc03.c` `initSystem` |
| The tube signal is on PA3 with pull-up, EXTI line 3 | `src/stm32/gc03.h:41-47` |
| Falling edge, interrupt priority 0 (highest) | `src/stm32/stm32_tube.c:73-78` |
| TIM3 runs freely at 1 MHz, 16 bits | `src/stm32/stm32_tube.c:68-71` |
| The handler adds one to `tubePulseCount` and reads TIM3 in software | `src/stm32/stm32_tube.c:104-131` |
| The shortest interval seen is kept in `tubeDeadTime`; an interval across a timer wrap is ignored | `src/stm32/stm32_tube.c:119-128` |
| SysTick (1 kHz) adds the increment to the lifetime count | `src/measurements/pulses.c:223-235` |
| `GET tubePulseCount` returns that count | `src/peripherals/comm.c` `PROPERTY_TUBE_PULSE_COUNT`, `src/measurements/pulses.c:329-332` |
| Dead-time compensation is applied after that, to average, dose and history | `src/measurements/pulses.c:292-303` |
| `GET tubeRate` is 60 times the instantaneous rate: averaged, with change detection, and compensated | `src/measurements/instantaneous.c:242`, `src/peripherals/comm.c` `PROPERTY_TUBE_RATE` |

What follows for radscope:

- The lifetime count is raw. Dead-time correction may be applied to it once. It must not
  be applied to `tubeRate`, and radscope never does so.
- `tubeDeadTime` is the shortest interval *seen so far* between two interrupts. It is an
  upper bound of the dead time that falls as data accumulate, includes interrupt
  latency, and starts at a large value. It is not a measurement of dead time.
- Two edges while the interrupt is pending are one count. Interrupts are masked in
  `src/stm32/stm32_display.c:97-122` (short) and the processor stalls while flash is
  written or erased (`src/stm32/stm32_flash.c:99-117`, which says so).
- The count lags the pulse by up to 1 ms.

## Serial protocol

`docs/comm.md` and `src/peripherals/comm.c`. Requests are at most 63 characters; the
buffer has 64 bytes (`src/peripherals/comm.h`), so long answers are sent in parts:
the device id in two, the data log two records at a time. An answer therefore arrives in
fragments. An interrupted log ends in `;ERROR`. A previous client's answer may still be
pending when the port is opened; the document recommends discarding input for 100 ms,
which radscope does, and it also checks that the type of each answer fits its request.

radscope sends only `GET`. It never sends `SET`, `RESET` or `START`. The emulator prints a
warning if it receives one, and the test suite checks that it does not.

## Experimental pulse log

`firmware/pulselog.patch` adds the compile-time option `PULSE_LOG`, the PlatformIO
environment `fnirsi-gc03-en-pulselog`, and one request, `GET pulseLog`, described in the
patched `docs/comm.md`. It changes nothing else: without the option the compiled image is
identical byte for byte (tested).

Design:

- TIM2 channel 4 captures the falling edge on PA3 in hardware at 1 MHz. The original
  port does not use TIM2 or channel 4 of any timer on that pin. The stored time
  therefore does not depend on interrupt latency.
- The existing pulse interrupt reads the capture. A 16-bit capture is extended to 32 bits by
  its distance from the current time, which is correct if the interrupt is served within
  65 ms.
- 512 entries of ring. When it is full the newest pulse is not stored but counted, and the
  next stored tick carries the number lost before it.
- If the capture register was overwritten before it was read (the overcapture flag), or
  no capture accompanies the interrupt, a loss is counted. No time is ever made up.
- `handed` lets the host find answers lost on the link. A read that is broken off is not
  repeated; its remainder shows up as a difference in `handed`.

At 128 ticks per answer and about 11 bytes per tick, sustained rates of some thousand
pulses per second should be possible over USB. This is an estimate from the
code, not a measurement.

### What was done with it

| check | status |
|---|---|
| applies to the pinned commit | done |
| compiles and links for Cortex-M3 with `firmware/build.sh`, gcc 15.3: 52504 of 57340 bytes, original 51944 | done |
| the patched `comm.c` and `pulselog.c`, compiled for the host with sanitizers and run behind a pseudo-terminal (`firmware/host.c`), against `src gc03 -p`: every tick exact at 50/s and 1000/s, across the 2^32 wrap; losses add up after an overflow | done, `test/t_firmware.sh` |
| timer configuration, capture, interrupts | compiled only, never executed |
| any GC-03 | never |

`firmware/build.sh` does not use PlatformIO or the compiler version of the project, adds no
checksum (`verifyFlash` in `src/stm32/stm32_flash.c` expects one) and does not produce an
image that can be installed. Whoever wants to try the patch should build it with the
project's own tools, and have read the project's recovery instructions first. Ordinary
operation of radscope does not need it.

## What could not be determined

- That PA3 is TIM2_CH4 on the CH32F203 in the default mapping. It is on the STM32F103, whose
  register layout the port uses throughout. No CH32F203 data sheet was consulted.
- Whether overcapture and the capture path of the CH32F203 behave like the STM32F103.
- Duration of flash erase on this chip, hence whether 65 ms is always met.
- The shape and length of the tube signal at PA3 and whether it can ring. If it does,
  original and patched firmware both count the ringing.
- Accuracy and drift of the crystal.
- Which tube a given GC-03 contains, its true sensitivity and its energy response. Rad Pro
  reports what is selected in its menu.
