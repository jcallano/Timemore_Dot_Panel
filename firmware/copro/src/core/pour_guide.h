// Pour-over guiado, sin pantalla ni hardware (núcleo común del OLED y del panel).
//
//   Receta -> Vaso -> Granos -> Server -> V60 -> Café molido -> Bloom -> Vertidos -> Drawdown -> Yield -> Resumen
//
// Controles, iguales en todos los pasos de pesar (Vaso, Granos, Server, V60, Café molido):
//   - Al entrar en el paso la báscula se tara sola (el objeto de ese paso va encima de lo anterior).
//   - GIRAR a la derecha GUARDA lo que marca la báscula y avanza. Si el peso se mueve, espera a que se
//     quede quieto y avanza solo. Volver atrás y girar otra vez sin tocar nada conserva lo guardado.
//   - 1 CLIC = tara (por si la báscula no estaba a cero o se puso algo de más).
//   - Vaso, Granos y Café molido son opcionales (con ~0 g se saltan); Server y V60 no dejan avanzar vacíos.
//   - Café molido: con el café ya en el V60, la tara no se hace (lo borraría con el filtro ya mojado).
// Tara en capas sobre la tara por software del anfitrión: se guardan los brutos del server y del V60; al
// quitar el V60, la bebida = bruto - server. Granos - café molido = retención del molino. El café molido (o
// los granos) es la dosis real: el agua objetivo y el bloom se recalculan con ella.
// El cronómetro arranca solo con el primer chorro que deja agua (no con un toque de la tetera) y para al
// pasar a Yield, que es cuando se guarda el pour-over. Solo el giro cambia de paso: el peso mide y avisa,
// pero nunca avanza solo, porque en la encimera el montaje se toca sin querer.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "pour_segmenter.h"

namespace core {

// Beans, Ground y Cup van al final para no cambiar el número de los pasos en las trazas ya guardadas
enum class GuideStep : uint8_t { Ready, Server, Dripper, Bloom, Brew, Drawdown, Yield, Summary, Beans, Ground, Cup };

// Avisos de 2,5 s
enum : uint8_t {
  GUIDE_NOTICE_COFFEE_KEPT  = 1,   // café en el V60: la tara no se hace
  GUIDE_NOTICE_MISSING      = 2,   // falta el objeto (server o V60)
  GUIDE_NOTICE_REMOVE_CUP   = 3,   // quita el vaso
  GUIDE_NOTICE_BREW_STARTED = 4,   // vertido empezado: no se vuelve
  GUIDE_NOTICE_COFFEE_IN    = 5,   // café puesto: no hay vuelta atrás
};

// Eventos de la traza (el anfitrión los guarda con sus propios códigos)
enum class PourTrace : uint8_t { Step, Beans, Ground, TimerStart, TimerResume, TimerStop, PourStart, PourOk, PourMerged,
                                 Tap, Yield };

struct PourRecipe {
  float dose        = 15.0f;   // dosis de la receta
  float ratio       = 16.0f;   // agua = dosis x ratio
  float bloomFactor = 2.0f;    // agua del bloom = dosis x factor
};

// Lo que se guarda al pasar a Yield
struct PourSave {
  uint32_t totalMs;
  float water;
  bool bloom;          // hubo bloom marcado
  uint8_t pulses;      // vertidos (bloom incluido)
  float peakGps;       // caudal máximo, sin los picos de los toques de la tetera
};

class PourGuideHost {
 public:
  virtual ~PourGuideHost() {}
  // Báscula y tara
  virtual float raw() = 0;
  virtual float net() = 0;
  virtual float tareOffset() = 0;
  virtual void setTare(float offset) = 0;
  // Interfaz
  virtual void stepChanged() = 0;
  virtual void changed() = 0;
  virtual void flash() = 0;
  virtual void activity() = 0;
  virtual void log(const char* line) = 0;
  virtual bool persist() = 0;                 // false con la demo o la báscula simulada
  // Cronómetro y grabación
  virtual void timerReset() = 0;
  virtual void resetRecording() = 0;
  virtual void timerStartAt(uint32_t startMs) = 0;
  virtual uint32_t timerStopAt(uint32_t nowMs, uint32_t startMs) = 0;
  virtual uint32_t timerElapsed(uint32_t nowMs) = 0;
  virtual bool timerRunning() = 0;
  // Traza
  virtual void traceBegin() = 0;
  virtual void traceStop() = 0;
  virtual void traceSave(uint16_t pourId) = 0;
  virtual void traceEvent(PourTrace e, uint8_t arg, float val) = 0;
  // Guardar el pour-over (devuelve su id o 0) y su bebida medida
  virtual uint16_t savePour(const PourSave& s) = 0;
  virtual void pourBeverage(uint16_t id, float bev, float water, float dose) = 0;
  virtual bool r2Paired() = 0;
};

struct PourGuideState {
  GuideStep step         = GuideStep::Ready;
  float prevTare         = 0.0f;   // tara de antes de empezar (para deshacer y para volver a la receta)
  float serverRaw        = 0.0f;   // bruto con el server vacío
  float dripperRaw       = 0.0f;   // bruto con server + V60 + café
  float dripperEmptyRaw  = 0.0f;   // bruto con server + V60 sin el café
  float beansG = 0.0f, groundG = 0.0f, doseG = 0.0f, cupG = 0.0f;   // 0 = no se pesó
  float emptyRaw         = 0.0f;   // bruto con la báscula vacía (al salir de la receta): tara del Server
  float entryTare[16]    = {0};
  bool saved[16]         = {false};
  bool entryValid[16]    = {false};
  uint8_t notice         = 0;
  uint32_t noticeUntilMs = 0;
  bool pending           = false;  // se giró: guarda y avanza cuando el peso lleva quieto lo suficiente
  uint32_t pendingSinceMs = 0;
  bool revisit           = false;
  float revisitRaw       = 0.0f;
  bool serverNeedsClear  = false;  // al entrar en Server seguía algo en la báscula (el vaso)
  float serverLeftover   = 0.0f;
  float serverMaxRaw     = 0.0f;
  // Marcas deshechas al girar atrás en Vertidos o Drawdown (una muesca atrás sin querer se recupera)
  uint32_t undoMs = 0, undoBloomEndMs = 0, undoPourEndMs = 0;
  float undoBloomWaterG = 0.0f, undoWaterTotalG = 0.0f;
  uint8_t undoPoursAtBloomEnd = 0;
  uint32_t brewStartMs   = 0;      // inicio del cronómetro (0 = aún no ha caído agua)
  uint32_t bloomEndMs    = 0;      // ms desde el inicio (0 = sin bloom)
  uint32_t pourEndMs     = 0;      // ms desde el inicio en que acabó de verter (0 = aún no)
  float bloomWaterG      = 0.0f;
  float waterTotalG      = 0.0f;
  uint8_t poursAtBloomEnd = 0;
  float yieldGrams       = 0.0f;
  bool yieldMeasured     = false;
  uint16_t pourId        = 0;      // guardado al pasar a Yield (0 = no se guardó)
  float peakGps          = 0.0f;   // caudal máximo de los vertidos aceptados (sin los toques)
  float candPeakGps      = 0.0f;
  uint32_t lastStepMs    = 0;
  float stableRef        = 0.0f;
  uint32_t stableSinceMs = 0;
  float yieldCand        = 0.0f;
  uint32_t yieldSinceMs  = 0;
};

class PourGuide {
 public:
  void setHost(PourGuideHost* h) { host_ = h; }
  void setRecipe(const PourRecipe& r) { recipe_ = r; }
  PourGuideState& state() { return s_; }
  const PourGuideState& state() const { return s_; }
  pourseg::Segmenter& segmenter() { return seg_; }

  // Consultas
  float doseGrams() const { return s_.doseG > 0.1f ? s_.doseG : recipe_.dose; }
  float targetWaterGrams() const { return doseGrams() * recipe_.ratio; }
  float bloomTargetGrams() const { return doseGrams() * recipe_.bloomFactor; }
  uint32_t brewElapsedMs(uint32_t nowMs);
  uint32_t stableForMs(uint32_t nowMs) const;
  float waterGrams() const;         // la marcada al acabar de verter, o la que hay ahora
  bool v60Removed() const;          // en Yield: el peso cayó claramente por debajo del agua vertida
  static bool isWeighStep(GuideStep s);
  static uint8_t stepNumber(GuideStep s);

  // Entradas
  bool rotate(int dir, uint32_t nowMs);   // true = abrir la medida de TDS (al salir del resumen con un R2)
  void tare(uint32_t nowMs);              // 1 clic en los pasos de pesar; 2 clics en cualquier paso
  void onWeightSample(uint32_t ms, float raw, float net, float flowGps, bool brewing);
  void service(uint32_t nowMs);
  void reset();                           // a la receta sin tocar la tara (demostración)

 private:
  void logf(const char* fmt, ...);
  void resetBrewMarks();
  void armBrew();
  void startTimer(uint32_t atMs);
  void cancelBrew();
  void stopAndSave();
  void clearDose();
  void finish();
  void goTo(GuideStep s);
  void showNotice(uint8_t code);
  void enterWeigh(GuideStep s, bool forward);
  bool saveStep();
  bool advanceFromWeigh();

  PourGuideHost* host_ = nullptr;
  PourRecipe recipe_;
  PourGuideState s_;
  pourseg::Segmenter seg_;
  uint32_t now_ = 0;
};

}  // namespace core
