/*
 * Tapedesigner para el Carciofo.
 * El sonido vive en engine.h; este archivo lee el panel y se lo pasa.
 * Diseño del panel y del LED: DISENO.md. Guía de uso: GUIA_RAPIDA.md.
 *
 * Cuatro modos (B2, toque corto, los recorre; B1 siempre es Freeze):
 *   Delay      P1 Time       P2 Feedback  P3 Balance    P4 Position
 *              con Freeze (el Feedback no actúa): P2 pasa a ser la velocidad del loop
 *   Granos     P1 Fragments  P2 Density   P3 Spread     P4 Position
 *   Granos 2   P1 Pitch      P2 Intervals P3 Forma      P4 Balance
 *   Cinta      P1 Carácter   P2 Intensity P3 Tape Sat.  P4 Filtro
 *
 * Botones:
 *   B1: toque = Freeze; doble toque = vuelve a vivo y graba un loop (otro toque lo cierra);
 *       mantenido 0,8 s = llama a la memoria guardada en la flash.
 *   B2: toque corto = modo; mantenido 3 s = borra la memoria y la cinta.
 *   B1 + B2 mantenidos 3 s: reset de controles. B2 y luego B1: modo de las entradas de CV.
 *   Los botones se leen en el callback de audio, para que no se pierdan mientras el bucle
 *   principal escribe la memoria en la flash.
 *
 * Entradas de CV (tres modos):
 *   1: CV1 clock (se engancha tras tres pulsos parejos), CV2 se suma a Position.
 *   2: CV1 gate, CV2 lugar en los últimos 5 s de cinta.
 *   3: CV1 gate, CV2 pitch (1 V/oct); Forma es la envolvente de la nota.
 *
 * Potes: el pote es el valor, con una transición de unos 150 ms al moverlo. Pitch, velocidad
 * del loop, Position y Filtro usan recogida (pickup): el valor no cambia hasta que el pote
 * pasa por él.
 *
 * Freeze: la velocidad del loop parte en x1 adelante cada vez que se activa; STOP al centro,
 * reversa hacia la izquierda, x2 en los extremos. Los granos nacen donde va el loop.
 *
 * LED: color del modo; blanco cuando Pitch, velocidad, Intervals o Filtro están en su valor
 * original o neutral; violeta fijo con la velocidad en STOP; destellos blancos mientras se
 * guarda la memoria.
 *
 */
#include <cmath>
#include <cstdint>

#include "../../lib/carciofo.h"
#include "../../lib/settings.h"
#include "util/CpuLoadMeter.h"
#include "daisysp.h"
// Granos que pueden sonar a la vez en el módulo (el motor admite 32).
#define TAPEDESIGNER_ACTIVE_LIMIT 20
// Diferencia de volumen entre lados de cada grano en el borde de Spread
// (el motor trae 0,35, que es lo que usa Max).
#define TAPEDESIGNER_PAN_LEVEL 0.7f
#include "engine.h"

using namespace daisy;
using namespace carciofo;

static Carciofo hw;
static daisy::CpuLoadMeter cpu;
static tapedesigner::Engine engine;
static float DSY_SDRAM_BSS tape_l[tapedesigner::kTapeLength];
static float DSY_SDRAM_BSS tape_r[tapedesigner::kTapeLength];

enum Mode { MODE_DELAY = 0, MODE_GRANOS = 1, MODE_GRANOS2 = 2, MODE_CINTA = 3, kNumModes = 4 };

// El bucle principal es dueño de los controles; el callback solo lee.
static tapedesigner::Params sParams;
static volatile bool sErase = false;
static volatile int sClockTicks = 0;
static volatile bool sFrozen = false;
// Memoria del loop (2026-11-30): el callback pide, el bucle principal guarda en la flash.
static volatile float sLoopSamples = 0.f;  // largo del loop grabado a mano (0: lo da Time)
static volatile bool sSnapRequest = false;  // copiar la cinta para guardarla
static volatile double sSnapHead = 0.0;     // dónde estaba la cabeza de grabación
static const size_t kMemFrames = 10 * 48000;  // lo que guarda la memoria: 10 s
static volatile float sSnapLoop = 0.f;      // largo del loop grabado a mano, para guardarlo
static volatile bool sRecall = false;       // cargar la memoria a la cinta y congelar
static volatile bool sWipe = false;         // borrar la memoria
static volatile bool sMute = false, sMuted = false;  // el bucle principal trabaja sobre el motor
// Modo de las entradas de CV (B2 y luego B1): 0 clock + Position, 1 gate + lugar
// (teclado de microsampling), 2 gate + pitch (teclado afinado, 1 V/oct).
enum CvMode { CVMODE_CLOCK = 0, CVMODE_GATE_PLACE = 1, CVMODE_GATE_PITCH = 2, kNumCvModes = 3 };
static int cvMode = CVMODE_CLOCK;
static uint32_t cvFlashStart = 0, cvFlashUntil = 0;
static volatile bool sGateHigh = false;   // el bucle principal lo escribe, el callback lo lee
static volatile float sGatePlace = 0.5f;  // lugar del tramo para el gate (0..1)
// Del callback al bucle principal (para el LED).
static volatile float sMeterIn = 0.f;
static volatile float sMeterOut = 0.f;

// Los 15 valores, uno por parámetro. Cada modo reparte cuatro de ellos en los
// potes; los que se repiten (Position, Balance, Time, Feedback) comparten valor.
enum Param {
  P_TIME, P_FEEDBACK, P_BALANCE, P_TAPE,
  P_FRAGMENTS, P_DENSITY, P_PITCH, P_SPREAD,
  P_CHARACTER, P_ACCIDENTS, P_INTERVALS, P_POSITION,
  P_LOOPSPEED, P_SHAPE, P_FILTER, P_COUNT
};
static float param[P_COUNT] = {0.6f, 0.4f, 0.5f, 0.3f,   // time feedback balance tape
                               0.4f, 0.75f, 0.5f, 0.5f,  // fragments density pitch spread
                               0.0f, 0.0f, 0.5f, 0.5f,   // character accidents intervals position
                               0.75f,                    // velocidad del loop de Freeze (x1)
                               2.f / 3.f,                // forma del grano: triángulo
                               0.5f};                    // filtro: neutral
static const int kNewParams = 2;  // los últimos dos no existían en los ajustes guardados antes

// Qué parámetro lleva cada pote, por reparto: los cuatro modos y Delay con Freeze.
static const int kLayout[5][4] = {
    {P_TIME, P_FEEDBACK, P_BALANCE, P_POSITION},
    {P_FRAGMENTS, P_DENSITY, P_SPREAD, P_POSITION},
    {P_PITCH, P_INTERVALS, P_SHAPE, P_BALANCE},
    {P_CHARACTER, P_ACCIDENTS, P_TAPE, P_FILTER},
    // Delay con Freeze: el Feedback no actúa, así que su pote lleva la velocidad del loop.
    {P_TIME, P_LOOPSPEED, P_BALANCE, P_POSITION}};
static int layout = 0;

// Anclas: al cambiar de modo, cada pote queda sin mover hasta que se aleja 1,5 %
// de donde estaba; desde ahí es el valor (2026-11-30; antes llevaba un escalado,
// que dejaba tramos muertos del recorrido cuando valor y pote no coincidían).
static float anchorPot[4] = {0, 0, 0, 0};
static const float kDead = 0.004f;  // zona muerta de potes y CV (ruido del ADC)
static float potFilt[4] = {0, 0, 0, 0};    // lectura suavizada
static float potSmooth[4] = {0, 0, 0, 0};  // con zona muerta: no tiembla
static float cv2Filt = 0.f, cv2Latch = 0.f;

// Sigue a la entrada solo cuando se aleja más que la zona muerta. Un pote
// quieto no se mueve; en Freeze, un temblor mínimo de Position se oiría
// como arrastre de la cinta.
static float Latch(float held, float in) {
  float d = in - held;
  if (d > kDead) return held + d - kDead;
  if (d < -kDead) return held + d + kDead;
  return held;
}
static bool touched[4] = {false, false, false, false};
// Recogida (pickup): Pitch, la velocidad del loop, Position y Filtro tienen un
// centro con significado (pitch original, STOP, el momento del freeze, neutral). El valor no
// cambia hasta que el pote pasa por él; desde ahí el pote es el valor.
static bool caught[4] = {false, false, false, false};
static bool IsPickup(int p) {
  return p == P_PITCH || p == P_LOOPSPEED || p == P_POSITION || p == P_FILTER;
}
static int mode = MODE_DELAY;

static const uint32_t kTapMaxMs = 400;
static const uint32_t kLedHoldMs = 3000;
static uint32_t lastTouch = 0;  // cuándo se movió un pote por última vez (LED)
static const uint32_t kModeShowMs = 1500;
static const float kMoveEps = 0.015f;
static const float kClip = 0.89f;  // -1 dBFS

// Velocidad del loop para la posición del pote (-1..1): STOP al centro, sentido
// horario positivo (adelante), antihorario negativo (reversa),
// x1 a la mitad hacia cada lado (se atrapa un poco), x2 al final.
static float Varispeed(float knob) {
  knob = Clamp(knob, -1.f, 1.f);
  float speed = 2.f * knob;
  if (fabsf(fabsf(speed) - 1.f) < 0.06f) speed = speed > 0.f ? 1.f : -1.f;
  if (fabsf(speed) < 0.06f) speed = 0.f;  // STOP atrapa un poco: se encuentra con la mano
  return speed;
}

static void Anchor() {
  for (int i = 0; i < 4; i++) {
    anchorPot[i] = potSmooth[i];
    touched[i] = false;
    caught[i] = false;
  }
  // Al cambiar el reparto, el LED olvida el último pote movido: en Loop se ve
  // el color de la cara, y el blanco de x1 solo aparece al mover el pote.
  lastTouch = 0;
}

static uint32_t modeShowUntil = 0;

static int LayoutNow() {
  if (mode == MODE_DELAY && sFrozen) return 4;
  return mode;
}

// Si cambia el reparto (otro modo, o Freeze en Delay), los potes se alinean de
// nuevo con el escalado, sin saltos.
static void RefreshLayout() {
  int l = LayoutNow();
  if (l != layout) {
    layout = l;
    Anchor();
  }
}

static void SetMode(int m, uint32_t now) {
  if (m == mode) return;
  mode = m;
  layout = LayoutNow();
  Anchor();
  modeShowUntil = now + kModeShowMs;
}

static void ReadPots() {
  static uint32_t lastRead = 0;
  const uint32_t nowMs = System::GetNow();
  uint32_t dt = nowMs - lastRead;
  lastRead = nowMs;
  if (dt < 1) dt = 1;
  if (dt > 100) dt = 100;
  const float glide = 1.f - expf(-static_cast<float>(dt) / 50.f);
  for (int i = 0; i < 4; i++) {
    float raw = hw.GetPot(static_cast<Pot>(i));
    potFilt[i] += 0.1f * (raw - potFilt[i]);
    potSmooth[i] = Latch(potSmooth[i], potFilt[i]);
    float p = potSmooth[i];
    if (!touched[i] && fabsf(p - anchorPot[i]) > kMoveEps) touched[i] = true;
    const int id = kLayout[layout][i];
    if (touched[i] && IsPickup(id)) {
      const float v = param[id];
      if (!caught[i] && ((anchorPot[i] - v) * (p - v) <= 0.f || fabsf(p - v) < kMoveEps))
        caught[i] = true;
      if (caught[i]) param[id] = Clamp(p, 0.f, 1.f);
    } else if (touched[i]) {
      // El pote es el valor (2026-11-30). Desde que se mueve, el valor va a su
      // posición con una transición de unos 150 ms para que un salto no haga clic.
      const float target = Clamp(p, 0.f, 1.f);
      param[id] = fabsf(target - param[id]) < 0.0005f ? target : param[id] + glide * (target - param[id]);
    }
  }
}

// Pitch de los granos: el centro del pote (0 semitonos, el pitch original)
// atrapa un poco, para poder encontrarlo con la mano.
static const float kPitchCatch = 0.02f;
static float PitchValue() {
  return fabsf(param[P_PITCH] - 0.5f) < kPitchCatch ? 0.5f : param[P_PITCH];
}
static bool PitchAtOriginal() { return PitchValue() == 0.5f; }
static bool LoopAtOriginal() { return Varispeed(param[P_LOOPSPEED] * 2.f - 1.f) == 1.f; }
static bool LoopStopped() { return Varispeed(param[P_LOOPSPEED] * 2.f - 1.f) == 0.f; }

static void BuildParams(tapedesigner::Params* p) {
  p->time = param[P_TIME];
  // Un pote no llega a 0 exacto: el primer 3 % del recorrido es 0, y desde ahí
  // sube parejo hasta 1, así que el mínimo no deja realimentación.
  p->feedback = fmaxf(0.f, (param[P_FEEDBACK] - 0.03f) / 0.97f);
  // Un pote no llega a 0 ni a 1 exactos: con 0,99 el eco sigue a -40 dB bajo los
  // granos. Los últimos 3 % de cada lado valen el extremo, sin saltos.
  p->balance = Clamp((param[P_BALANCE] - 0.03f) / 0.94f, 0.f, 1.f);
  // Un escalón (un S&H) pasa de golpe: el filtro solo suaviza el ruido, porque
  // su cola llegaba al motor como muchos saltos pequeños y sonaba a ruido.
  const float cv2Raw = hw.GetCv(CV_2);
  if (fabsf(cv2Raw - cv2Filt) > 0.03f) cv2Filt = cv2Raw;
  else cv2Filt += 0.1f * (cv2Raw - cv2Filt);
  cv2Latch = Latch(cv2Latch, cv2Filt);
  // Con el modo de clock, CV2 se suma a Position; en los modos de gate, CV2 es
  // el lugar o el pitch y Position es solo el pote.
  const float pos = Clamp(param[P_POSITION] + (cvMode == CVMODE_CLOCK ? cv2Latch * 0.5f : 0.f), 0.f, 1.f);
  p->position = pos;
  p->position_pot = Clamp(param[P_POSITION], 0.f, 1.f);
  p->reverse = false;
  p->fragments = param[P_FRAGMENTS];
  p->intervals = param[P_INTERVALS];
  p->character = param[P_CHARACTER];
  p->tape_sat = param[P_TAPE];
  p->pitch = PitchValue() * 24.f - 12.f;
  p->keys_only = cvMode != CVMODE_CLOCK;
  p->place_seconds = cvMode == CVMODE_GATE_PLACE ? 5.f : 0.f;
  if (cvMode == CVMODE_GATE_PITCH) {
    // 1 V/oct, 2 V es el pitch original (CV 0 a 5 V): de -24 a +36 semitonos,
    // redondeado al semitono (un teclado manda notas, y así se limpia el ruido).
    float semis = roundf((hw.GetCv(CV_2) * 5.f - 2.f) * 12.f);
    semis = Clamp(semis, -24.f, 36.f);
    p->pitch += semis;
  } else if (cvMode == CVMODE_GATE_PLACE) {
    // 0 a 5 V recorre todo el tramo; cada semitono es 1/60 del tramo.
  }
  p->density = param[P_DENSITY];
  // Un pote no llega a 0 exacto: bajo el 3 % cuenta como 0, para que Spread
  // pueda quedar en cero de verdad (granos que se repiten idénticos).
  p->spread = param[P_SPREAD] < 0.03f ? 0.f : param[P_SPREAD];
  p->accidents = param[P_ACCIDENTS];
  p->wet = 1.f;  // el módulo sale 100 % efecto
  p->pad = false;
  p->loop_speed = Varispeed(param[P_LOOPSPEED] * 2.f - 1.f);
  p->grain_shape = Clamp(param[P_SHAPE], 0.f, 1.f);
  p->note_env = -1.f;
  if (cvMode == CVMODE_GATE_PITCH) {
    // Modo de pads: Forma es la envolvente de la nota (ataque a la izquierda,
    // caída a la derecha) y los granos usan siempre la campana suave.
    p->note_env = Clamp(param[P_SHAPE], 0.f, 1.f);
    p->grain_shape = 2.f / 3.f;
  }
  p->filter = Clamp(param[P_FILTER], 0.f, 1.f);
}

// Clock: flanco ascendente en CV1, como en Eco.
static float clockBaseline = 0.5f;
static bool clockArmed = false;
static int bootSettle = 200;
static const float kTrigRise = 0.20f;
static const float kTrigRearm = 0.07f;

static void PollClock() {
  float cv = hw.GetCv(CV_1);
  if (bootSettle > 0) {
    bootSettle--;
    clockBaseline += 0.2f * (cv - clockBaseline);
    return;
  }
  if (!clockArmed) {
    clockBaseline += 0.02f * (cv - clockBaseline);
    if (cv > clockBaseline + kTrigRise) {
      clockArmed = true;
      sClockTicks = sClockTicks + 1;
    }
  } else if (cv < clockBaseline + kTrigRearm) {
    clockArmed = false;
  }
}

// Gate de un teclado (Keystep): sube sobre 1,5 V y baja bajo 1 V, con histéresis.
// El gate espera 2 ms desde que sube, para que el CV de la nota ya se haya
// asentado, y ahí fija el lugar (modo 2) con el CV leído sin filtrar: de 0 a
// 3 V (las 3 octavas de un Keystep) recorren los últimos 5 s de cinta.
static void PollGate(uint32_t now) {
  static uint32_t riseAt = 0;
  static bool rising = false;
  const float cv = hw.GetCv(CV_1);
  if (cv < 0.20f) {
    rising = false;
    sGateHigh = false;
  } else if (!sGateHigh && cv > 0.30f) {
    if (!rising) {
      rising = true;
      riseAt = now;
    }
    if (now - riseAt >= 2) {
      sGatePlace = cvMode == CVMODE_GATE_PLACE
                       ? Clamp(roundf(hw.GetCv(CV_2) * 5.f * 12.f) / 36.f, 0.f, 1.f)
                       : 0.5f;
      sGateHigh = true;
      rising = false;
    }
  }
}

// ---------------------------------------------------------------------------
// Ajustes que sobreviven al apagado: los 15 valores de los parámetros.
// Mantener los dos botones al encender vuelve a los valores de fábrica.
// ---------------------------------------------------------------------------
struct Saved {
  float v[16];
  bool operator==(const Saved& o) const { return SameKnobs(v, o.v, 16); }
};
static Settings<Saved> settings;

static void LoadSettings() {
  Saved d;
  for (int i = 0; i < 16; i++) d.v[i] = i < P_COUNT ? param[i] : 0.f;
  settings.Init(hw, SLOT_TAPEDESIGNER, 4, d);
  const Saved& s = settings.Get();
  for (int i = 0; i < P_COUNT; i++) {
    // Los ajustes guardados antes de Forma y Filtro traen 0 en esos lugares:
    // se usa el valor de fábrica.
    if (i >= P_COUNT - kNewParams && s.v[i] == 0.f) continue;
    param[i] = ValidKnob(s.v[i], param[i]);
  }
}

static void SaveSettings() {
#ifdef NO_SAVE
  return;  // prueba: sin guardar ajustes en flash
#endif
  Saved& s = settings.Get();
  for (int i = 0; i < P_COUNT; i++) s.v[i] = param[i];
  settings.Process();
}

// ---------------------------------------------------------------------------
// Botones
// ---------------------------------------------------------------------------
static bool frozen = false;
static bool frozenBefore = false;

static bool b1Down = false, b2Down = false;
static uint32_t b1Start = 0, b2Start = 0;
static bool b1Other = false, b2Other = false;  // el otro botón se apretó durante este
static bool b1Long = false, b2Long = false;    // el gesto largo ya ocurrió
static uint32_t eraseFlashUntil = 0;  // la cinta se acaba de borrar
static bool resetDone = false;         // el reset de B1+B2 ya ocurrió en este gesto
static const uint32_t kResetMs = 3000;
static const uint32_t kDoubleClickMs = 300;  // dos toques de B1 así de juntos: grabar un loop
static const uint32_t kRecallMs = 800;       // B1 mantenido: llama a la memoria
static const uint32_t kWipeMs = 3000;        // B2 mantenido: borra la memoria y la cinta
static uint32_t lastB1Click = 0;
static bool recording = false;               // grabando un loop a mano
static double recStartHead = 0.0;
static bool pendingSnap = false;             // un freeze nuevo espera el soltar de B1
static uint32_t lastButtonEvent = 0;
static uint32_t recallFlashUntil = 0, emptyFlashUntil = 0;
// Guardado de la memoria: 0 nada, 1 copiando o esperando calma, 2 borrando/escribiendo la flash.
static volatile uint8_t memPhase = 0;

// Reset de todos los controles (B1 y B2 mantenidos 3 s): todos los parámetros
// en 0, salvo los que tienen el valor neutral en otro lugar (Pitch, Intervals
// y Filtro al centro, la velocidad del loop en x1). Sale del Freeze y las
// entradas de CV vuelven al modo clock. La cinta no se borra.
static void ResetControls(uint32_t now) {
  for (int i = 0; i < P_COUNT; i++) param[i] = 0.f;
  param[P_PITCH] = 0.5f;
  param[P_INTERVALS] = 0.5f;
  param[P_FILTER] = 0.5f;
  param[P_LOOPSPEED] = 0.75f;
  frozen = false;
  sFrozen = false;
  recording = false;
  sLoopSamples = 0.f;
  pendingSnap = false;
  cvMode = CVMODE_CLOCK;
  sGateHigh = false;
  bootSettle = 50;
  clockArmed = false;
  RefreshLayout();
  Anchor();
}
// Un loop grabado a mano termina: dura lo que pasó desde el segundo toque. Con
// clock, se redondea a pulsos enteros.
static void EndRecording() {
  double n = engine.TapeHead() - recStartHead;
  const float period = engine.ClockPeriod();
  if (period > 0.f) {
    double pulses = floor(n / period + 0.5);
    if (pulses < 1.0) pulses = 1.0;
    n = pulses * period;
  }
  double most = engine.TapeAvailable() - 512.0;
  if (most > static_cast<double>(kMemFrames)) most = static_cast<double>(kMemFrames);  // cabe en la memoria
  if (n > most) n = most;
  if (n < 4800.0) n = 4800.0;  // 0,1 s
  recording = false;
  sLoopSamples = static_cast<float>(n);
  frozen = true;
  sFrozen = true;
  param[P_LOOPSPEED] = 0.75f;
  sSnapHead = engine.TapeHead();
  sSnapLoop = static_cast<float>(n);
  sSnapRequest = true;
}

// Corre en el callback de audio, a 1 kHz sin importar lo que haga el bucle
// principal (que se detiene unos 300 ms al borrar la flash).
static void PollButtons(uint32_t now) {
  Switch& b1 = hw.button[BUTTON_1];
  Switch& b2 = hw.button[BUTTON_2];
  b1.Debounce();
  b2.Debounce();

  if (b1.RisingEdge()) {
    b1Down = true;
    b1Start = now;
    b1Other = b2Down;
    b1Long = false;
    resetDone = false;
    lastButtonEvent = now;
    if (b2Down) b2Other = true;
    // B2 y luego B1: cambia el modo de las entradas de CV, al instante. B1 no
    // cambia el Freeze y B2 no cambia de modo al soltarse.
    if (b2Down && !b2Long) {
      cvMode = (cvMode + 1) % kNumCvModes;
      sGateHigh = false;
      bootSettle = 50;  // el clock vuelve a medir su nivel de reposo
      clockArmed = false;
      cvFlashStart = now;
      cvFlashUntil = now + 1200;
      b1Long = b2Long = true;
    }
    frozenBefore = frozen;  // para devolver el Freeze si el gesto resulta ser mantener
    if (!b2Down && !b1Long) {
      if (recording) {
        EndRecording();  // el toque que cierra el loop
        b1Long = true;
      } else if (lastB1Click != 0 && now - lastB1Click < kDoubleClickMs) {
        // Doble toque: vuelve a vivo y empieza a grabar un loop.
        frozen = false;
        sFrozen = false;
        sLoopSamples = 0.f;
        pendingSnap = false;
        recording = true;
        recStartHead = engine.TapeHead();
        lastB1Click = 0;
        b1Long = true;
      } else {
        frozen = !frozen;  // el freeze actúa al apretar
        sFrozen = frozen;
        sLoopSamples = 0.f;
        lastB1Click = now;
        if (frozen) {
          // La velocidad del loop parte en x1 adelante cada vez que se activa.
          param[P_LOOPSPEED] = 0.75f;
          pendingSnap = true;  // se guarda al soltar, salvo que sea mantener
        }
      }
    }
  }
  if (b2.RisingEdge()) {
    b2Down = true;
    b2Start = now;
    b2Other = b1Down;
    b2Long = false;
    resetDone = false;
    lastButtonEvent = now;
    if (b1Down) b1Other = true;
  }

  // B1 mantenido, solo: llama a la memoria (el Freeze del toque se devuelve).
  if (b1Down && !b1Long && !b1Other && b1.Pressed() && now - b1Start >= kRecallMs) {
    frozen = frozenBefore;
    sFrozen = frozen;
    pendingSnap = false;
    lastB1Click = 0;
    sRecall = true;  // el bucle principal carga y congela
    b1Long = true;
  }
  // B2 mantenido 3 s, solo: borra la memoria y la cinta.
  if (b2Down && !b2Long && !b2Other && b2.Pressed() && now - b2Start >= kWipeMs) {
    frozen = false;
    sFrozen = false;
    recording = false;
    sLoopSamples = 0.f;
    pendingSnap = false;
    sWipe = true;
    sErase = true;
    b2Long = true;
    eraseFlashUntil = now + 400;
  }
  // B1 y B2 mantenidos 3 s: reset de todos los controles.
  if (b1Down && b2Down && !resetDone && b1.Pressed() && b2.Pressed() &&
      now - (b1Start > b2Start ? b1Start : b2Start) >= kResetMs) {
    ResetControls(now);
    resetDone = true;
    b1Long = b2Long = true;
    cvFlashStart = now;
    cvFlashUntil = now + 600;
  }
  // B2, toque corto y solo: cambia de modo.
  if (b2.FallingEdge() && !b2Long && !b2Other && now - b2Start < kTapMaxMs) {
    SetMode((mode + 1) % kNumModes, now);
  }

  if (b1.FallingEdge()) {
    b1Down = false;
    lastButtonEvent = now;
    if (pendingSnap && frozen) {
      sSnapHead = engine.TapeHead();
      sSnapLoop = 0.f;
      sSnapRequest = true;
    }
    pendingSnap = false;
  }
  if (b2.FallingEdge()) {
    b2Down = false;
    lastButtonEvent = now;
  }
}

// ---------------------------------------------------------------------------
// LED
// ---------------------------------------------------------------------------
static void HsvToRgb(float h, float s, float v, float* r, float* g, float* b) {
  h = h - floorf(h);
  float c = v * s, hh = h * 6.f;
  float x = c * (1.f - fabsf(fmodf(hh, 2.f) - 1.f)), m = v - c;
  float rr = 0, gg = 0, bb = 0;
  if (hh < 1) { rr = c; gg = x; }
  else if (hh < 2) { rr = x; gg = c; }
  else if (hh < 3) { gg = c; bb = x; }
  else if (hh < 4) { gg = x; bb = c; }
  else if (hh < 5) { rr = x; bb = c; }
  else { rr = c; bb = x; }
  *r = rr + m; *g = gg + m; *b = bb + m;
}

// Familias: Delay cálidos, Granos de azul a turquesa, Granos 2 de turquesa a
// verde, Cinta de violeta a rosa.
static float FamilyHue(int m, float t) {
  switch (m) {
    case MODE_DELAY: return 0.16f - 0.12f * t;     // amarillo -> naranjo rojizo
    case MODE_GRANOS: return 0.62f - 0.12f * t;    // azul -> turquesa
    case MODE_GRANOS2: return 0.50f - 0.17f * t;   // turquesa -> verde
    default: return 0.78f + 0.17f * t;             // violeta -> rosa
  }
}

// Un color por carácter, en el orden del motor (Clean, Magnetic, Falted, Cutted,
// Mechanic, Elastic, Twisted, Degraded, Digital), alternando fríos y cálidos entre
// vecinos para que se distingan al pasar de uno a otro. Clean, blanco.
static void CharacterColor(int a, float v, float* r, float* g, float* b) {
  static const float kHue[tapedesigner::kNumAlgorithms] = {
      0.f,     // Clean: blanco
      0.06f,   // Magnetic: naranjo (cálido)
      0.48f,   // Falted: turquesa (frío)
      0.16f,   // Cutted: amarillo (cálido)
      0.76f,   // Mechanic: violeta (frío)
      0.95f,   // Elastic: rosa (cálido, pastel)
      0.33f,   // Twisted: verde (frío)
      0.86f,   // Degraded: magenta (cálido)
      0.62f};  // Digital: azul (frío)
  static const float kSat[tapedesigner::kNumAlgorithms] = {0.f, 1.f, 1.f, 1.f, 1.f, 0.55f, 1.f, 1.f, 1.f};
  if (a < 0 || a >= tapedesigner::kNumAlgorithms) a = 0;
  HsvToRgb(kHue[a], kSat[a], v, r, g, b);
}

static uint32_t zoneFlashUntil = 0;
static int lastAlgorithm = 0;
static float vu = 0.f;  // VU con ataque rápido y caída lenta

static void UpdateLed(uint32_t now) {
  float r = 0, g = 0, b = 0;
  int alg = engine.algorithm();
  if (alg != lastAlgorithm) {
    lastAlgorithm = alg;
    zoneFlashUntil = now + 150;
  }
  int which = 0;
  // Un pote cuenta como movido cuando se aleja 1 % de donde estaba la última
  // vez, así que también se nota con un giro muy lento.
  static float ref[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; i++)
    if (touched[i] && fabsf(potSmooth[i] - ref[i]) > 0.01f) {
      lastTouch = now;
      which = i;
      ref[i] = potSmooth[i];
    }
  for (int i = 0; i < 4; i++)
    if (!touched[i]) ref[i] = potSmooth[i];
  static int lastWhich = 0;
  if (now == lastTouch) lastWhich = which;
  // Con Freeze la respiración vuelve pronto: el color del pote que se mueve
  // dura 0,5 s después del último giro, y el del modo 0,5 s (2026-11-29).
  const bool quick = frozen;
  const bool any = lastTouch != 0 && now - lastTouch < (quick ? 500u : kLedHoldMs);
  which = lastWhich;

  const float outLevel = sMeterOut, inLevel = sMeterIn;
  const float level = inLevel;
  vu = level > vu ? level : vu + 0.08f * (level - vu);

  // Cuenta del borrado, en rojo que pestañea cada vez más rápido.
  const bool erasing = b2Down && !b2Other && !b2Long && now - b2Start > 300;
  const bool resetting = b1Down && b2Down && !resetDone &&
                         now - (b1Start > b2Start ? b1Start : b2Start) > 500;
  const uint32_t eraseSince = b2Start;
  const float eraseTotal = kWipeMs;

  if (resetting) {
    // Cuenta del reset: blanco que pestañea cada vez más rápido.
    const uint32_t since = now - (b1Start > b2Start ? b1Start : b2Start);
    const float t = static_cast<float>(since) / kResetMs;
    const float f = 4.f + t * t * 14.f;
    r = g = b = sinf(6.2831853f * f * since / 1000.f) > 0.f ? 0.8f : 0.f;
  } else if (erasing) {
    float t = static_cast<float>(now - eraseSince) / eraseTotal;
    float f = 6.f + t * t * 14.f;  // solo rojo, rápido, y más rápido al final
    r = sinf(6.2831853f * f * (now - eraseSince) / 1000.f) > 0.f ? 1.f : 0.f;
  } else if (now < eraseFlashUntil) {
    // recién borrada: apagado un momento
  } else if (recording) {
    // Grabando un loop: rojo que respira, una vez por segundo.
    r = 0.15f + 0.85f * (0.5f + 0.5f * sinf(6.2831853f * now / 1000.f));
  } else if (now < recallFlashUntil) {
    g = 1.f;  // la memoria se cargó
  } else if (now < emptyFlashUntil) {
    // No hay memoria: dos destellos naranjos.
    if ((emptyFlashUntil - now) % 300 < 150) { r = 1.f; g = 0.35f; }
  } else if (now < cvFlashUntil) {
    // Cambio del modo de las entradas de CV: destella 1, 2 o 3 veces, cada modo
    // con su color: 1 verde (clock + Position), 2 magenta (gate + lugar), 3 cian
    // (gate + pitch).
    static const float kCvHue[kNumCvModes] = {0.33f, 0.85f, 0.50f};
    const uint32_t t = now - cvFlashStart;
    if (t / 300 < static_cast<uint32_t>(cvMode + 1) && t % 300 < 150)
      HsvToRgb(kCvHue[cvMode], 1.f, 0.8f, &r, &g, &b);
  } else if (outLevel > kClip) {
    r = 0.9f;  // aviso de saturación
  } else if (now < modeShowUntil && (!quick || modeShowUntil - now > kModeShowMs - 500)) {
    float t = 0.5f;
    HsvToRgb(FamilyHue(mode, t), 1.f, 0.6f, &r, &g, &b);
  } else if (any && mode == MODE_CINTA && which == 0) {
    // Carácter: un color fijo por carácter y un destello blanco al cambiar.
    // Cada carácter, un color muy distinto. Al ser momentáneos, no se
    // confunden con el color del modo.
    if (now < zoneFlashUntil) {
      r = g = b = 1.f;
    } else if (alg == tapedesigner::kClean) {
      r = g = b = 0.15f;
    } else {
      CharacterColor(alg, 0.8f, &r, &g, &b);
    }
  } else if (any && mode == MODE_CINTA && which == 1) {
    // Accidents: intensifica el color del carácter activo; en 0, casi apagado.
    float v = param[P_ACCIDENTS];
    CharacterColor(alg, v < 0.01f ? 0.02f : 0.1f + 0.9f * v, &r, &g, &b);
    if (alg == tapedesigner::kClean) r = g = b = v < 0.01f ? 0.02f : 0.1f + 0.9f * v;
  } else if (any && ((kLayout[layout][which] == P_PITCH && PitchAtOriginal()) ||
                     (kLayout[layout][which] == P_LOOPSPEED && LoopAtOriginal()) ||
                     (kLayout[layout][which] == P_FILTER && fabsf(param[P_FILTER] - 0.5f) < 0.02f) ||
                     (kLayout[layout][which] == P_INTERVALS && fabsf(param[P_INTERVALS] - 0.5f) < 0.02f))) {
    r = g = b = 1.f;  // Pitch o velocidad en su valor original, filtro e Intervals neutrales
  } else if (any && kLayout[layout][which] == P_LOOPSPEED && LoopStopped()) {
    // STOP: violeta fijo, sin respirar.
    r = 0.35f; g = 0.07f; b = 0.63f;
  } else if (any) {
    HsvToRgb(FamilyHue(mode, param[kLayout[layout][which]]), 1.f, 0.6f, &r, &g, &b);
  } else if (frozen && LoopStopped()) {
    // Freeze con la velocidad en STOP: violeta fijo, sin respirar, para ver que el loop no avanza.
    r = 0.35f; g = 0.07f; b = 0.63f;
  } else if (frozen) {
    // Freeze: respira de violeta a amarillo. El ritmo sigue el largo de los
    // fragmentos, entre 0,3 y 4 s por ciclo para que se vea.
    float period = tapedesigner::FragmentSeconds(param[P_FRAGMENTS], true);
    period = Clamp(period, 0.3f, 4.f);
    float t = 0.5f + 0.5f * sinf(6.2831853f * (now * 0.001f) / period);
    r = (0.5f + 0.4f * t) * 0.7f;
    g = (0.1f + 0.6f * t) * 0.7f;
    b = (0.9f - 0.9f * t) * 0.7f;
  } else if (mode != MODE_DELAY) {
    // Granos, Granos 2 y Cinta en reposo: el color del modo, tenue, para saber
    // en cuál se está.
    HsvToRgb(FamilyHue(mode, 0.5f), 1.f, 0.10f, &r, &g, &b);
  } else {
    // VU de la entrada: amarillo, naranjo cerca de -6 dBFS, rojo cerca del recorte.
    float lv = fminf(1.f, vu);
    float hue = lv < 0.5f ? 0.15f : (lv < kClip ? 0.15f - 0.09f * (lv - 0.5f) / (kClip - 0.5f) : 0.f);
    float v = lv < 0.01f ? 0.03f : 0.06f + 0.8f * lv;  // sin señal, amarillo tenue
    HsvToRgb(hue, 1.f, v, &r, &g, &b);
  }
  if (memPhase != 0 && !erasing && !resetting && !recording) {
    // Guardando la memoria del loop: un destello blanco cada 1,5 s mientras copia
    // o espera calma, y dos destellos seguidos mientras escribe la flash. Se apaga
    // al terminar: desde entonces se puede apagar el módulo.
    const uint32_t t = now % 1500;
    const bool blip = memPhase == 1 ? t < 100 : (t < 100 || (t >= 220 && t < 320));
    if (blip) r = g = b = 0.6f;
  }
#ifdef CPU_LED
  // Versión de medición: el LED es el normal, y cada segundo un destello de
  // 120 ms muestra el PICO de carga del segundo anterior, que es el que hace
  // crujir (un bloque que tarda más de lo que dura): verde bajo 50 %,
  // amarillo bajo 75 %, naranjo bajo 90 %, rojo bajo 100 %, magenta si pasa
  // del 100 % (el bloque no llegó a tiempo).
  static uint32_t lastReset = 0;
  static float peak = 0.f;
  if (now - lastReset >= 1000) {
    float m = cpu.GetMaxCpuLoad();
    peak = (m == m) ? m : 0.f;
    cpu.Reset();
    lastReset = now;
  }
  if (now % 1000 < 120) {
    if (peak < 0.5f) { r = 0.f; g = 0.5f; b = 0.f; }
    else if (peak < 0.75f) { r = 0.5f; g = 0.5f; b = 0.f; }
    else if (peak < 0.9f) { r = 0.7f; g = 0.2f; b = 0.f; }
    else if (peak < 1.f) { r = 1.f; g = 0.f; b = 0.f; }
    else { r = 1.f; g = 0.f; b = 1.f; }
  }
#endif
#ifdef LED_OFF
  r = g = b = 0.f;  // prueba: LED apagado
#endif
  hw.led.Set(r, g, b);
}

// ---------------------------------------------------------------------------
// Memoria del loop en la flash QSPI (2026-11-30)
// Cada freeze reemplaza lo guardado: se copian los últimos 10 s de cinta (32
// bits, estéreo) y, cuando el módulo lleva un rato quieto, se escriben en la
// flash. El encabezado se escribe al final: una copia a medias no cuenta.
// Al encender el módulo arranca en vivo; B1 mantenido llama a la memoria.
// ---------------------------------------------------------------------------
static float DSY_SDRAM_BSS memBuf[2 * kMemFrames];
static const uint32_t kMemBase = 0x100000;   // encabezado; los datos van 4 KB después
static const uint32_t kMemMagic = 0x4c4f4f50u;  // "LOOP"
struct MemHeader {
  uint32_t magic, frames, check, loop;  // loop: largo del loop grabado a mano (0: lo da Time)
};
enum MemState { M_IDLE, M_COPY, M_WAIT, M_ERASE, M_WRITE };
static MemState memState = M_IDLE;
static size_t memFrames = 0, memCopied = 0;
static double memSnapHead = 0.0;
static float memLoop = 0.f;
static uint32_t memReadyAt = 0, memBlock = 0, memOffset = 0;

static bool MemQuiet(uint32_t now) {
  return !b1Down && !b2Down && !recording && now - lastButtonEvent > 1000 &&
         (lastTouch == 0 || now - lastTouch > 1000);
}

static void MemSteps(uint32_t now) {
  QSPIHandle& q = hw.seed.qspi;
  if (sWipe) {
    sWipe = false;
    memState = M_IDLE;
    q.EraseSector(kMemBase);  // sin encabezado, no hay memoria
  }
  if (sSnapRequest) {
    sSnapRequest = false;
    memSnapHead = sSnapHead;
    memLoop = sSnapLoop;
    double have = engine.TapeAvailable() - 256.0;
    size_t n = have < static_cast<double>(kMemFrames) ? static_cast<size_t>(have > 0.0 ? have : 0.0)
                                                      : kMemFrames;
    if (n >= 4800) {
      memFrames = n;
      memCopied = 0;
      memState = M_COPY;
    }
  }
  if (sRecall) {
    sRecall = false;
    const float* src = nullptr;
    size_t frames = 0;
    float loop = 0.f;
    if (memState == M_WAIT || memState == M_ERASE || memState == M_WRITE) {
      src = memBuf;  // la copia en la RAM es la más nueva
      frames = memFrames;
      loop = memLoop;
    } else {
      uint8_t* mem = static_cast<uint8_t*>(q.GetData(kMemBase));
      dsy_dma_invalidate_cache_for_buffer(mem, 4096);
      MemHeader h;
      memcpy(&h, mem, sizeof(h));
      if (h.magic == kMemMagic && h.frames >= 4800 && h.frames <= kMemFrames &&
          h.check == (h.frames ^ kMemMagic)) {
        uint8_t* data = static_cast<uint8_t*>(q.GetData(kMemBase + 4096));
        dsy_dma_invalidate_cache_for_buffer(data, h.frames * 8);
        src = reinterpret_cast<const float*>(data);
        frames = h.frames;
        loop = h.loop <= h.frames ? static_cast<float>(h.loop) : 0.f;
      }
    }
    if (src == nullptr) {
      frozen = sFrozen;
      emptyFlashUntil = now + 600;
    } else {
      sMuted = false;
      sMute = true;
      for (uint32_t t = System::GetNow(); !sMuted && System::GetNow() - t < 100;) System::Delay(1);
      engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
      engine.LoadFrames(src, frames);
      sLoopSamples = loop;
      frozen = true;
      sFrozen = true;
      param[P_LOOPSPEED] = 0.75f;
      sMute = false;
      recallFlashUntil = now + 400;
    }
    return;
  }

  switch (memState) {
    case M_IDLE:
      break;
    case M_COPY: {
      size_t count = memFrames - memCopied;
      if (count > 8192) count = 8192;
      engine.CopyTape(memBuf + 2 * memCopied, memCopied, count, memFrames, memSnapHead);
      memCopied += count;
      if (memCopied >= memFrames) {
        memState = M_WAIT;
        memReadyAt = now + 2000;
      }
      break;
    }
    case M_WAIT:
      if (now >= memReadyAt && MemQuiet(now)) {
        memBlock = 0;
        memState = M_ERASE;
      }
      break;
    case M_ERASE: {
      if (!MemQuiet(now)) break;
      const uint32_t blocks = (4096 + static_cast<uint32_t>(memFrames) * 8 + 65535) / 65536;
      const uint32_t at = kMemBase + memBlock * 65536;
      q.Erase(at, at + 65536);
      if (++memBlock >= blocks) {
        memOffset = 0;
        memState = M_WRITE;
      }
      break;
    }
    case M_WRITE: {
      if (!MemQuiet(now)) break;
      const uint32_t total = static_cast<uint32_t>(memFrames) * 8;
      uint32_t n = total - memOffset;
      if (n > 4096) n = 4096;
      q.Write(kMemBase + 4096 + memOffset, n,
              reinterpret_cast<uint8_t*>(memBuf) + memOffset);
      memOffset += n;
      if (memOffset >= total) {
        uint8_t page[256];
        memset(page, 0xff, sizeof(page));
        MemHeader h = {kMemMagic, static_cast<uint32_t>(memFrames),
                       static_cast<uint32_t>(memFrames) ^ kMemMagic,
                       static_cast<uint32_t>(memLoop)};
        memcpy(page, &h, sizeof(h));
        q.Write(kMemBase, 256, page);
        memState = M_IDLE;
      }
      break;
    }
  }
  memPhase = memState == M_IDLE ? 0 : (memState == M_ERASE || memState == M_WRITE ? 2 : 1);
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------
void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out,
                   size_t size) {
  cpu.OnBlockStart();
  PollButtons(System::GetNow());
  if (sMute) {
    for (size_t i = 0; i < size; i++) out[0][i] = out[1][i] = 0.f;
    sMuted = true;
    return;
  }
  sMuted = false;

  if (sErase) {
    sErase = false;
    engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
  }
  tapedesigner::Params p = sParams;
  p.freeze = sFrozen;
  p.stereo = true;  // como M/LR de Max: cada canal con su propio accidente
  p.loop_samples = sFrozen ? sLoopSamples : 0.f;
  engine.SetParams(p);

  while (sClockTicks > 0) {
    sClockTicks = sClockTicks - 1;
    engine.ClockTick();
  }

  // Gate de un teclado: la tecla sostenida repite su lugar mientras siga arriba.
  static bool wasGate = false;
  const bool gate = sGateHigh;
  if (gate && !wasGate) engine.Hold(0, sGatePlace, 1.f);
  if (!gate && wasGate) engine.Release(0);
  wasGate = gate;

  float tl[64], tr[64];
  if (size > 64) size = 64;
  float peakIn = 0.f;
  for (size_t i = 0; i < size; i++) {
    peakIn = fmaxf(peakIn, fmaxf(fabsf(in[0][i]), fabsf(in[1][i])));
    tl[i] = in[0][i];
    tr[i] = in[1][i];
  }

  engine.Process(tl, tr, out[0], out[1], size);

  float peakOut = 0.f;
  for (size_t i = 0; i < size; i++)
    peakOut = fmaxf(peakOut, fmaxf(fabsf(out[0][i]), fabsf(out[1][i])));
  sMeterIn = peakIn > sMeterIn ? peakIn : sMeterIn * 0.995f;
  sMeterOut = peakOut > sMeterOut ? peakOut : sMeterOut * 0.995f;
  cpu.OnBlockEnd();
}

int main(void) {
#ifndef BLOCK
#define BLOCK 16
#endif
  hw.Init(BLOCK);
  cpu.Init(hw.SampleRate(), BLOCK);
  engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
  for (int i = 0; i < 4; i++)
    potFilt[i] = potSmooth[i] = hw.GetPot(static_cast<Pot>(i));
  LoadSettings();
  // Al encender, el Feedback vale lo que muestra su pote, no el valor
  // guardado: con el pote abajo no queda realimentación. Los demás parámetros
  // conservan lo guardado y se alinean con el escalado (Tape Sat. en P4 de
  // Delay, por ejemplo, oscurece los granos si parte alto).
  for (int i = 0; i < 4; i++)
    if (kLayout[layout][i] == P_FEEDBACK)
      param[P_FEEDBACK] = Clamp(potSmooth[i], 0.f, 1.f);
  Anchor();
  BuildParams(&sParams);
  hw.StartAudio(AudioCallback);

  while (1) {
    hw.led.Update();  // los botones se leen en el callback
    uint32_t now = System::GetNow();
    if (cvMode == CVMODE_CLOCK) PollClock();
    else PollGate(now);
    RefreshLayout();
    ReadPots();
    MemSteps(now);
    BuildParams(&sParams);
    UpdateLed(now);
    SaveSettings();
    System::Delay(1);
  }
}
