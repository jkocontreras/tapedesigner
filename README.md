# Tapedesigner

Granular tape delay for the [Carciofo](https://github.com/wgd-modular/carciofo-firmware) Eurorack module (Daisy Seed), also available as a Max for Live device. The same sound engine (`src/tapedesigner/engine.h`) runs in the firmware, in the Max object and in a desktop simulator.

Versión en español más abajo.

## What it does

The module outputs 100 % effect. A tape that is always recording feeds a delay and a grain engine; Freeze holds the last seconds of tape, and a loop can be recorded by hand. It has four modes (Delay, Grains, Grains 2, Tape) on four pots, three CV input modes (clock, gate + place, gate + pitch), nine "accident" characters, a filter on the output and a loop memory saved to flash.

## Where things are

| What | Where |
|---|---|
| Firmware for the module | [`src/tapedesigner`](src/tapedesigner) |
| Quick guide | [`GUIA_RAPIDA.en.md`](src/tapedesigner/GUIA_RAPIDA.en.md) (English), [`GUIA_RAPIDA.md`](src/tapedesigner/GUIA_RAPIDA.md) (Spanish) |
| Design notes | [`DISENO.md`](src/tapedesigner/DISENO.md) (Spanish) |
| Max for Live device | [`max/tapedesigner`](max/tapedesigner), see [`README.en.md`](max/tapedesigner/README.en.md) |
| Desktop simulator (macOS) | [`sim/tapedesigner`](sim/tapedesigner), see [`README.en.md`](sim/tapedesigner/README.en.md) |

## Build and flash the module

The toolchain (ARM GCC, make, python) is managed with [pixi](https://pixi.sh):

```sh
pixi run build tapedesigner
```

This leaves `src/tapedesigner/build/tapedesigner.bin`. With the Daisy in DFU mode (hold BOOT, tap RESET):

```sh
dfu-util -a 0 -s 0x08000000:leave -D src/tapedesigner/build/tapedesigner.bin -d 0483:df11
```

The final message "Error during download get_status" appears when the board restarts and is expected. The `.bin` can also be loaded with the [Carciofo web flasher](https://wgd-modular.github.io/carciofo-firmware/) using its "local .bin" option.

## Credits and license

This repository started as a fork of [wgd-modular/carciofo-firmware](https://github.com/wgd-modular/carciofo-firmware), which provides the panel library (`lib/carciofo.h`), the build setup and the other firmwares for the module. Its original README is kept as [`README.carciofo.md`](README.carciofo.md). Tapedesigner is an independent firmware. MIT license, see [`LICENSE`](LICENSE).

---

# Tapedesigner (español)

Delay de cinta granular para el módulo Eurorack [Carciofo](https://github.com/wgd-modular/carciofo-firmware) (Daisy Seed), disponible también como dispositivo de Max for Live. El mismo motor de sonido (`src/tapedesigner/engine.h`) corre en el firmware, en el objeto de Max y en un simulador de escritorio.

## Qué hace

El módulo sale 100 % efecto. Una cinta que siempre graba alimenta un delay y un motor de granos; Freeze retiene los últimos segundos de cinta y se puede grabar un loop a mano. Tiene cuatro modos (Delay, Granos, Granos 2, Cinta) repartidos en cuatro potes, tres modos de entradas de CV (clock, gate + lugar, gate + pitch), nueve caracteres de accidentes, un filtro a la salida y una memoria del loop guardada en la flash.

## Dónde está cada cosa

| Qué | Dónde |
|---|---|
| Firmware del módulo | [`src/tapedesigner`](src/tapedesigner) |
| Guía rápida | [`GUIA_RAPIDA.md`](src/tapedesigner/GUIA_RAPIDA.md) (español), [`GUIA_RAPIDA.en.md`](src/tapedesigner/GUIA_RAPIDA.en.md) (inglés) |
| Notas de diseño | [`DISENO.md`](src/tapedesigner/DISENO.md) |
| Dispositivo de Max for Live | [`max/tapedesigner`](max/tapedesigner), ver [`README.md`](max/tapedesigner/README.md) |
| Simulador de escritorio (macOS) | [`sim/tapedesigner`](sim/tapedesigner), ver [`README.md`](sim/tapedesigner/README.md) |

## Compilar y cargar en el módulo

La cadena de compilación (ARM GCC, make, python) se administra con [pixi](https://pixi.sh):

```sh
pixi run build tapedesigner
```

Deja `src/tapedesigner/build/tapedesigner.bin`. Con la Daisy en modo DFU (mantén BOOT y toca RESET):

```sh
dfu-util -a 0 -s 0x08000000:leave -D src/tapedesigner/build/tapedesigner.bin -d 0483:df11
```

El aviso final "Error during download get_status" aparece cuando la placa se reinicia y es normal. El `.bin` también se puede cargar con el [flasher web de Carciofo](https://wgd-modular.github.io/carciofo-firmware/), con su opción de `.bin` local.

## Créditos y licencia

Este repositorio nació como fork de [wgd-modular/carciofo-firmware](https://github.com/wgd-modular/carciofo-firmware), que aporta la librería del panel (`lib/carciofo.h`), la configuración de compilación y los otros firmwares del módulo. Su README original queda como [`README.carciofo.md`](README.carciofo.md). Tapedesigner es un firmware independiente. Licencia MIT, ver [`LICENSE`](LICENSE).
