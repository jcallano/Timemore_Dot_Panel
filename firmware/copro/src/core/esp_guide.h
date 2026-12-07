// Guía de espresso y AeroPress, sin pantalla ni hardware (núcleo común del OLED y del panel).
//
//   Espresso:  Receta -> Dosificador -> Granos -> Vaso molino -> Café molido -> Puck -> Taza -> Shot -> Resumen
//   AeroPress: Receta -> Dosificador -> Granos -> Vaso molino -> Café molido -> Taza -> AeroPress
//              -> Agua -> Infusión -> Prensado -> Bebida -> Resumen
//
// Controles (los mismos que el pour-over guiado):
//   - Al entrar en un paso de pesar la báscula se tara sola (los vasos, contra la báscula vacía).
//   - Girar a la derecha GUARDA lo que marca la báscula (cuando el peso está quieto) y avanza.
//   - 1 clic = tara. En el Shot, 1 clic arranca / corta.
//   - Granos - café molido = retención del molino; el café molido es la dosis real.
// Puntos de no retorno: el café molido en el vaso; después, los pasos de la dosis; con el agua ya en la
// AeroPress, la AeroPress. Con el shot en marcha, girar no hace nada.
// Se recuerdan los pesos del dosificador, del vaso del molino y de las tazas (una para espresso y otra para
// AeroPress): un vaso distinto avisa una vez (girar otra vez lo confirma). Sin taza no se sigue.
//
// El firmware es el ANFITRIÓN (EspGuideHost): da la báscula, la tara, el shot, el cronómetro y el guardado,
// y dibuja la pantalla leyendo state(). La guía no escribe textos para la pantalla: da códigos de aviso.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace core {

enum class EspStep : uint8_t { Recipe, DoserCup, Beans, GrinderCup, Ground, Puck, Cup, Shot, Summary,
                               AeroCup, AeroBrewer, AeroWater, AeroSteep, AeroPlunge, AeroYield, AeroSummary };

// Avisos de 2,5 s (notice) y avisos que piden confirmar girando otra vez (warn)
enum : uint8_t {
  ESPG_NOTICE_COFFEE_KEPT    = 1,   // café molido en el vaso: la tara no se hace
  ESPG_NOTICE_NO_CUP         = 2,   // falta la taza
  ESPG_NOTICE_REMOVE_DOSER   = 3,   // quita el dosificador
  ESPG_NOTICE_REMOVE_CUP     = 4,   // quita la taza (AeroPress invertida)
  ESPG_NOTICE_GROUND_IN      = 5,   // café molido: no hay vuelta atrás
  ESPG_NOTICE_NO_GOING_BACK  = 6,   // el café ya salió del vaso
  ESPG_NOTICE_NO_BREWER      = 7,   // falta la AeroPress
  ESPG_NOTICE_NO_WATER_YET   = 8,   // aún no hay agua
  ESPG_NOTICE_WATER_IN       = 9,   // ya hay agua: no se vuelve
  ESPG_WARN_OTHER_VESSEL     = 10,  // otro vaso
  ESPG_WARN_ODD_DOSE         = 11,  // dosis rara
  ESPG_WARN_OTHER_CUP        = 12,  // otra taza
  ESPG_NOTICE_REMOVE_GRINDER = 13,  // quita el vaso del molino
};

// Vasos recordados (para EspGuideHost::saveVessel)
enum class Vessel : uint8_t { Doser, Grinder, Cup, CupAero };

static constexpr uint8_t ESPG_RET_N = 10;   // retenciones recordadas

// Lo que el anfitrión pone de la receta antes de cada llamada (setRecipe)
struct EspRecipe {
  bool aero         = false;   // AeroPress (si no, espresso)
  float dose        = 18.0f;   // dosis de la receta del modo
  float aeroRatio   = 15.0f;
  uint16_t aeroSteepSec = 120;
  bool aeroInverted = false;
};

class EspGuideHost {
 public:
  virtual ~EspGuideHost() {}
  // Báscula y tara
  virtual float raw() = 0;                   // peso bruto
  virtual float net() = 0;                   // peso neto (bruto - tara)
  virtual float tareOffset() = 0;
  virtual void setTare(float offset) = 0;
  virtual uint32_t stableForMs() = 0;        // cuánto lleva quieto el peso
  virtual uint32_t msSinceTare() = 0;
  // Interfaz
  virtual void stepChanged() = 0;            // cambio de paso (destello del LED, redibujar)
  virtual void changed() = 0;                // redibujar
  virtual void flash() = 0;                  // destello de confirmación
  virtual void activity() = 0;               // actividad del usuario (no dormir)
  virtual void log(const char* line) = 0;
  // Memoria
  virtual bool persist() = 0;                // false con la demo o la báscula simulada: solo RAM
  virtual void saveVessel(Vessel v, float grams) = 0;
  virtual void saveRetention(const int16_t* ret, uint8_t n) = 0;
  // Shot (espresso)
  virtual void armShot() = 0;
  virtual void disarmShot() = 0;
  virtual void shotClick() = 0;
  virtual bool shotIdle() = 0;
  // Cronómetro y grabación (AeroPress)
  virtual void timerReset() = 0;                                 // cronómetro parado y a 0
  virtual void resetRecording() = 0;                             // grabación en vivo vacía
  virtual void timerStartAt(uint32_t startMs) = 0;
  virtual uint32_t timerStopAt(uint32_t nowMs, uint32_t startMs) = 0;   // devuelve el tiempo total
  virtual uint32_t timerElapsed(uint32_t nowMs) = 0;
  virtual bool timerRunning() = 0;
  // AeroPress guardada (devuelve su id o 0) y su bebida medida
  virtual uint16_t aeroSave(uint32_t totalMs, uint32_t steepEndMs, float water, float dose) = 0;
  virtual void aeroBeverage(uint16_t id, float bev, float water, float dose) = 0;
  virtual bool r2Paired() = 0;
};

// Estado de la guía (lo lee la pantalla)
struct EspGuideState {
  EspStep step       = EspStep::Recipe;
  float emptyRaw     = 0.0f;   // bruto con la báscula vacía (al salir de Receta): tara de los vasos
  float prevTare     = 0.0f;   // tara de antes de empezar (al volver a Receta)
  float doserG = 0.0f, beansG = 0.0f, grinderG = 0.0f, groundG = 0.0f, cupG = 0.0f;
  uint16_t shotId    = 0;      // shot guardado (0 = no se guardó)
  float entryTare[16] = {0};
  bool saved[16]      = {false};
  bool entryValid[16] = {false};
  bool pending       = false;  // se giró: guarda y avanza cuando el peso está quieto
  uint32_t pendingSinceMs = 0;
  bool revisit       = false;
  float revisitRaw   = 0.0f;
  uint8_t notice     = 0;
  uint32_t noticeUntilMs = 0;
  uint8_t warn       = 0;      // aviso que pide confirmar girando otra vez
  bool warnAck       = false;
  float warnRaw      = 0.0f;
  bool needsClear    = false;  // queda algo de antes en la báscula (dosificador o taza)
  float leftover     = 0.0f;
  float maxRaw       = 0.0f;
  float knownDoser = 0.0f, knownGrinder = 0.0f, knownCup = 0.0f, knownCupA = 0.0f;
  int16_t ret[ESPG_RET_N] = {0};   // retenciones de los últimos cafés (x10), de todos los métodos
  uint8_t retN       = 0;
  uint32_t lastStepMs = 0;
  // AeroPress en curso
  float aeroCupRaw = 0.0f, aeroBrewerRaw = 0.0f, aeroWaterG = 0.0f;
  uint32_t aeroStartMs    = 0;   // primer agua (0 = aún no)
  uint32_t aeroSteepEndMs = 0;   // ms desde el inicio en que empezó a prensar (0 = aún no)
  float aeroYieldG        = 0.0f;
  bool aeroYieldMeasured  = false;
  uint16_t aeroPourId     = 0;
  bool aeroSteepAlerted   = false;
  float aeroYieldCand     = 0.0f;
  uint32_t aeroYieldSinceMs = 0;
  uint32_t aeroWaterCandMs  = 0;
  float aeroWaterCandW      = 0.0f;
};

class EspGuide {
 public:
  void setHost(EspGuideHost* h) { host_ = h; }
  void setRecipe(const EspRecipe& r) { recipe_ = r; }
  const EspRecipe& recipe() const { return recipe_; }
  EspGuideState& state() { return s_; }
  const EspGuideState& state() const { return s_; }

  // Memoria (la carga la hace el anfitrión)
  void setKnownVessels(float doser, float grinder, float cup, float cupAero);
  void setRetention(const int16_t* ret, uint8_t n);
  void clearRetention();
  uint8_t retentionAvg(float* avg) const;

  // Consultas
  float doseGrams() const;          // café molido o, si no, granos; 0 = la de la receta
  float beansTargetGrams() const;   // dosis de la receta más la retención media
  float aeroDoseNow() const;
  float aeroTargetWaterG() const;
  uint32_t aeroElapsedMs(uint32_t nowMs);
  static bool isWeighStep(EspStep s);
  static uint8_t stepNumber(EspStep s);
  uint8_t stepTotal() const { return recipe_.aero ? 11 : 8; }

  // Entradas
  bool rotate(int dir, uint32_t nowMs);   // true = abrir la medida de TDS (al salir del resumen con un R2)
  void click(uint32_t nowMs);         // en Receta, el clic lo maneja el anfitrión (editar la receta)
  void doubleClick(uint32_t nowMs);   // en Receta, tara (editando la receta, la guarda el anfitrión)
  void service(uint32_t nowMs);
  void onShotStored(bool saved, uint16_t shotId, uint32_t nowMs);
  void reset();                     // vuelta a Receta sin tocar la tara
  void finish(uint32_t nowMs);      // fin de la preparación: tara de antes, cronómetro a 0

 private:
  void logf(const char* fmt, ...);
  void aeroClear();
  void clearDose();
  void goTo(EspStep s);
  void showNotice(uint8_t code);
  void enterWeigh(EspStep s, bool forward);
  bool vesselOdd(float known, float g) const;
  bool warnOnce(uint8_t code);
  void rememberVessel(float& known, Vessel v, float g);
  void rememberRetention(float r);
  bool saveStep();
  void aeroArmWater();
  void advanceFromWeigh();
  void aeroStopAndSave();
  void tare();
  void serviceAero();

  EspGuideHost* host_ = nullptr;
  EspRecipe recipe_;
  EspGuideState s_;
  uint32_t now_ = 0;
};

}  // namespace core
