# Tapedesigner

Granular tape delay for the [Carciofo](https://github.com/wgd-modular/carciofo-firmware) Eurorack module (Daisy Seed).

Versión en español más abajo.

## What it does

The module outputs 100 % effect. A tape that is always recording feeds a delay and a grain engine; Freeze holds the last seconds of tape, and a loop can be recorded by hand. It has three pages (Delay, Grains, Tape) on four pots, three CV input modes (clock, gate + place, gate + pitch), a Character pot with seven blended states (octaves, wow, reverse), a reverb, a filter on the output and a loop memory saved to flash.

## Files

- `src/tapedesigner/tapedesigner.cpp`: reads the panel and hands the values to the engine.
- `src/tapedesigner/engine.h`, `looper.h`, `pickup.h`: the sound engine, the loop memory and the pickup logic.
- `src/tapedesigner/GUIA_RAPIDA.en.md` (English) and `GUIA_RAPIDA.md` (Spanish): quick guide with the controls.
- `lib/`: the Carciofo panel library and the libDaisy and DaisySP submodules.

## Build and flash the module

The toolchain (ARM GCC, make, python) is managed with [pixi](https://pixi.sh):

```sh
pixi run build
```

This leaves `src/tapedesigner/build/tapedesigner.bin`. With the Daisy in DFU mode (hold BOOT, tap RESET):

```sh
dfu-util -a 0 -s 0x08000000:leave -D src/tapedesigner/build/tapedesigner.bin -d 0483:df11
```

The final message "Error during download get_status" appears when the board restarts and is expected. The `.bin` can also be loaded with the [Carciofo web flasher](https://wgd-modular.github.io/carciofo-firmware/) using its "local .bin" option.

## Credits and license

This repository started as a fork of [wgd-modular/carciofo-firmware](https://github.com/wgd-modular/carciofo-firmware), which provides the panel library (`lib/carciofo.h`), the build setup and the other firmwares for the module. Tapedesigner is an independent firmware. MIT license, see [`LICENSE`](LICENSE).

---

# Tapedesigner (español)

Delay de cinta granular para el módulo Eurorack [Carciofo](https://github.com/wgd-modular/carciofo-firmware) (Daisy Seed).

## Qué hace

El módulo sale 100 % efecto. Una cinta que siempre graba alimenta un delay y un motor de granos; Freeze retiene los últimos segundos de cinta y se puede grabar un loop a mano. Tiene tres páginas (Delay, Granos, Cinta) en cuatro potes, tres modos de entradas de CV (clock, gate + lugar, gate + pitch), un pote de Carácter con siete estados que se funden (octavas, wow, reversa), un reverb, un filtro a la salida y una memoria del loop guardada en la flash.

## Archivos

- `src/tapedesigner/tapedesigner.cpp`: lee el panel y entrega los valores al motor.
- `src/tapedesigner/engine.h`, `looper.h`, `pickup.h`: el motor de sonido, la memoria del loop y la lógica de recogida.
- `src/tapedesigner/GUIA_RAPIDA.md` (español) y `GUIA_RAPIDA.en.md` (inglés): guía rápida con los controles.
- `lib/`: la librería del panel del Carciofo y los submódulos libDaisy y DaisySP.

## Compilar y cargar en el módulo

La cadena de compilación (ARM GCC, make, python) se administra con [pixi](https://pixi.sh):

```sh
pixi run build
```

Deja `src/tapedesigner/build/tapedesigner.bin`. Con la Daisy en modo DFU (mantén BOOT y toca RESET):

```sh
dfu-util -a 0 -s 0x08000000:leave -D src/tapedesigner/build/tapedesigner.bin -d 0483:df11
```

El aviso final "Error during download get_status" aparece cuando la placa se reinicia y es normal. El `.bin` también se puede cargar con el [flasher web de Carciofo](https://wgd-modular.github.io/carciofo-firmware/), con su opción de `.bin` local.

## Créditos y licencia

Este repositorio nació como fork de [wgd-modular/carciofo-firmware](https://github.com/wgd-modular/carciofo-firmware), que aporta la librería del panel (`lib/carciofo.h`), la configuración de compilación y los otros firmwares del módulo. Tapedesigner es un firmware independiente. Licencia MIT, ver [`LICENSE`](LICENSE).
