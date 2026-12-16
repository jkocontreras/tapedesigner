# Tapedesigner para Carciofo, guía rápida

English version: [GUIA_RAPIDA.en.md](GUIA_RAPIDA.en.md)

Delay de cinta granular. El módulo sale 100 % efecto, sin mezcla con la señal original. Se carga `tapedesigner.bin` desde wgd-modular.github.io/carciofo-firmware, en Chrome o Edge.

## Botones

| Gesto | Qué hace |
|---|---|
| B1, toque | **Freeze.** Congela los últimos segundos de la cinta (el largo lo da Time) y otro toque lo suelta. |
| B1, doble toque (menos de 0,3 s) | Vuelve a vivo y graba un loop (LED rojo que respira). Otro toque lo cierra y lo congela. Con clock, pulsos enteros. Máximo 10 s. Mientras ese loop está congelado, Time no cambia su largo. |
| B1, mantenido (0,8 s) | Llama a la memoria: carga el último Freeze guardado y lo congela. Sin memoria, el LED destella en naranjo. |
| B2, toque corto | Cambia de página: Delay, Granos, Cinta y otra vez Delay. |
| B2, 3 s | Borra la memoria y la cinta. El LED pestañea en rojo, cada vez más rápido. |
| B2 apretado y luego B1 | Cambia el modo de las entradas de CV (1, 2 o 3). El LED destella 1, 2 o 3 veces. El módulo siempre enciende en el modo 1. |
| B1 y B2 juntos, 3 s | Reset de controles: todo en 0 (Pitch, Carácter y Filtro al centro, velocidad ×1), sale del Freeze y las entradas de CV vuelven al modo 1. No borra la cinta. LED blanco que pestañea. |

## Potes por página

| Página | P1 | P2 | P3 | P4 |
|---|---|---|---|---|
| Delay (amarillo) | Time | Feedback (con Freeze, Velocidad) | Balance | Position |
| Granos (azul) | Fragments | Density | Spread | Pitch |
| Cinta (violeta) | Carácter | Reverb | Tape Sat. | Filtro |

Cada valor es único: Cada parámetro tiene un solo lugar. El pote es el valor: al cambiar de página, un pote no hace nada hasta que lo mueves, y desde ese primer giro el valor va a la posición del pote en unos 150 ms (puede oírse un salto suave si el valor era otro). Pitch, Velocidad, Position y Filtro usan recogida: el valor se queda como estaba hasta que el pote pasa por él.

## Lo que hace cada pote

- **Time.** Distancia del eco, de 1 ms a 2,5 s. Con clock, es una razón del pulso. Si el clock se detiene, el delay conserva el último tiempo hasta que muevas Time. Con Freeze, es el largo del loop congelado.
- **Feedback.** Cuánto duran las repeticiones. Con Freeze no actúa y el pote lleva la **Velocidad** del loop, que también lleva a los granos (nacen donde va el loop, y con Spread en 0 nacen siempre del centro del loop). STOP queda al centro (atrapa un poco, y en la página Delay el LED queda en violeta fijo), adelante hacia la derecha (×1 al 75 %, ×2 al final) y reversa hacia la izquierda. La velocidad parte en ×1 cada vez que se activa Freeze.
- **Balance.** Mezcla el eco con los granos.
- **Position.** Dónde leen los granos en la cinta. Con Freeze, desplaza el loop como una cinta movida a mano.
- **Fragments.** Largo de los granos. Con clock va por valores de nota (1/128 a 2 compases, con tresillos). En los modos 2 y 3 fija también cada cuánto se repite una nota sostenida.
- **Density.** Cuántos granos nacen. Sin clock, hasta el 75 % del pote nacen cada vez más y desde ahí se superponen en una nube. Con clock, hasta el 50 % fija cuántas de las 16 casillas de un patrón suenan, repartidas de forma pareja (un ritmo euclidiano, igual en cada vuelta), y desde ahí agrega un segundo golpe por casilla, en el contratiempo. Con fragmentos de más de 1 s, Density sube menos la cantidad de granos que suenan a la vez, para que la nube no sature. En los modos 2 y 3 la nota sostenida siempre se repite y Density acerca las repeticiones, de una por fragmento hasta unas 4 solapadas, que dan una nube.
- **Pitch.** Transposición de los granos, de −12 a +12 semitonos. El centro es el pitch original y el LED se pone blanco.
- **Spread.** Cuánto varían entre sí los granos (en 0 salen todos iguales). Con clock, desde el 20 % suelta casillas del patrón de Density, las más débiles primero, y las decide al azar; a 100 % el ritmo es azar con la misma densidad. En los modos 2 y 3 también fija cuántos granos nacen por nota, de 1 a 7, y los reparte en tiempo, lugar y largo.
- **Carácter.** Siete estados que se funden entre sí a lo largo del pote, de izquierda a derecha: octava abajo con reversa, octava abajo con wow, wow, neutro (centro), wow, octava arriba con wow y octava arriba con reversa (tabla abajo). El centro deja los granos sin accidentes. Las octavas afectan a gran parte de los granos. La reversa y el wow ocurren en una fracción baja de los granos, con una profundidad fija.
- **Reverb.** Cantidad de reverb a la salida del efecto, antes del Filtro. A la izquierda está apagado. Al subir aumentan juntos el nivel y el largo de la cola (de 0,4 a 4 s).
- **Tape Sat.** es el desgaste y la saturación de la cinta, y también el wow y el flutter del delay: en 0 la lectura es estable, y sube con el pote.
- **Filtro.** Actúa a la salida del efecto. El centro es neutral, hacia la izquierda es un pasa-bajos (de 20 kHz a 200 Hz) y hacia la derecha un pasa-altos (de 20 Hz a 6 kHz). Corta a 24 dB por octava y gana resonancia hacia los extremos, que resalta la frecuencia de corte. La señal original no se filtra.
- **Salida.** Un limitador rápido modera los picos fuertes (desde unos −6 dBFS) y sube 2 dB el resto. Ayuda con los chasquidos al cortar percusiones. Cada grano sube y baja en 2 ms como mínimo.

## Carácter

| Zona del pote | Qué suena |
|---|---|
| 0 % | Octava abajo, con granos en reversa |
| 17 % | Octava abajo |
| 17 a 33 % | Octava abajo con wow |
| 33 a 50 % | El wow baja hasta el neutro |
| 50 % | Neutro, sin accidentes |
| 50 a 67 % | El wow sube desde el neutro |
| 67 a 83 % | Octava arriba con wow |
| 83 a 100 % | Octava arriba, y hacia el final granos en reversa |

Los estados se funden entre sí sin saltos. La octava se aplica a cerca del 85 % de los granos en los extremos. El LED cambia de color de forma continua al mover Carácter: magenta en 0 %, violeta, azul y turquesa hacia el centro; a la derecha, amarillo cerca del centro, naranjo y rojo hacia 100 %. Queda blanco solo en el centro.

## Entradas de CV

| Modo | CV1 | CV2 | Para qué |
|---|---|---|---|
| 1 (un destello, verde) | Clock, flanco ascendente de 0 a +5 V. Se engancha tras tres pulsos parejos y sigue los cambios de tempo. | Se suma a Position | Time y Fragments se miden en pulsos. Un LFO o una secuencia en CV2 recorren la cinta. |
| 2 (dos destellos, magenta) | Gate | Lugar en los últimos 5 s de cinta: de 0 a 3 V (3 octavas), en pasos de un semitono | Teclado de microsampling. Cada nota dispara granos desde su lugar y, mientras la tecla sigue abajo, los repite. Las notas bajas leen material más antiguo y las altas el más reciente. Position desplaza el conjunto hacia atrás. |
| 3 (tres destellos, cian) | Gate | Pitch, 1 V/oct, con 2 V como pitch original | Para tocar pads con un teclado. La envolvente de la nota es fija, entre casi cuadrada y de ataque largo. |

En los modos 2 y 3 los granos nacen solo con el gate, no se lee el clock, el largo lo fija Fragments y la velocidad es fija. Solo suenan granos, así que Balance debe estar hacia ellos. El gate sube sobre 1,5 V y baja bajo 1 V. Está pensado para un Keystep estándar.

## LED

| Señal | Significado |
|---|---|
| Color de la página | Delay (amarillo a naranjo, en reposo es el nivel de entrada), Granos (azul a turquesa), Cinta (violeta a rosa). Se ve al cambiar de página y al mover un pote. |
| Freeze activo | En la página Delay respira de amarillo a naranjo, y con la velocidad en STOP queda en violeta fijo. En las otras páginas el LED mantiene el color de su página. |
| Blanco | Pitch, Velocidad, Carácter o Filtro justo en su valor original o neutral, al moverlo. |
| Destello blanco | Guardando la memoria del Freeze: uno cada 1,5 s al copiar, dos seguidos al escribir la flash. Al terminar se apaga. |
| Verde, naranjo | Destello verde: la memoria se cargó. Dos destellos naranjos: no hay memoria. |
| Rojo | Pestañeando, cuenta del borrado. Fijo, la salida está cerca del recorte. |

## Primeros pasos

- Conecta una fuente a la entrada y la salida al mixer. En Delay, mueve Time y Feedback hasta oír repeticiones que se gastan.
- Con B2 pasa a Granos y mueve Fragments, Density y Spread. Pitch está en el cuarto pote.
- En Cinta, recorre Carácter y sube Reverb. El Filtro oscurece o adelgaza lo que sale.
- Con la entrada sonando, aprieta B1 para congelar y mueve Position y la Velocidad en Delay.

Ajustes y últimas posiciones se guardan unos 2 s después del último cambio. Cada Freeze reemplaza la memoria (10 s de cinta, guardados en la flash con el módulo en calma, unos 20 s). Enciende siempre en vivo. Si enciendes con B1 y B2 apretados, vuelven los valores de fábrica.
