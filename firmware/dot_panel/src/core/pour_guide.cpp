#include "pour_guide.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace core {

namespace {
constexpr uint32_t STEP_LOCK_MS   = 350;     // un giro rápido no salta varios pasos
constexpr float    START_GAIN_G   = 2.0f;    // agua que arranca el cronómetro
constexpr float    STABLE_BAND_G  = 0.3f;    // "estable": el bruto no se mueve más que esto
constexpr uint32_t STABLE_MS      = 700;     // ... durante este tiempo
constexpr uint32_t SAVE_SETTLE_MS = 600;     // tras girar, el peso que llega tarde (dejar el objeto)
constexpr uint32_t UNDO_KEEP_MS   = 10000;   // una muesca atrás sin querer en Vertidos o Drawdown
constexpr uint32_t NOTICE_MS      = 2500;

inline uint8_t idx(GuideStep s) { return static_cast<uint8_t>(s); }

const char* stepLogName(GuideStep s) {
  switch (s) {
    case GuideStep::Ready:    return "POUR-OVER";
    case GuideStep::Cup:      return "VASO";
    case GuideStep::Beans:    return "GRANOS";
    case GuideStep::Server:   return "SERVER";
    case GuideStep::Dripper:  return "V60";
    case GuideStep::Ground:   return "CAFE MOLIDO";
    case GuideStep::Bloom:    return "BLOOM";
    case GuideStep::Brew:     return "VERTIDOS";
    case GuideStep::Drawdown: return "DRAWDOWN";
    case GuideStep::Yield:    return "YIELD";
    case GuideStep::Summary:  return "RESUMEN";
  }
  return "";
}
}  // namespace

void PourGuide::logf(const char* fmt, ...) {
  char line[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  host_->log(line);
}

// ---------------------------------------------------------------------------
// Consultas
// ---------------------------------------------------------------------------
uint32_t PourGuide::brewElapsedMs(uint32_t nowMs) {
  if (s_.brewStartMs == 0) return 0;
  return host_->timerElapsed(nowMs);
}

uint32_t PourGuide::stableForMs(uint32_t nowMs) const {
  return s_.stableSinceMs == 0 ? 0 : static_cast<uint32_t>(nowMs - s_.stableSinceMs);
}

float PourGuide::waterGrams() const {
  if (s_.pourEndMs != 0) return s_.waterTotalG;
  const float n = host_->net();
  return n > 0.0f ? n : 0.0f;
}

bool PourGuide::v60Removed() const {
  return s_.brewStartMs != 0 && s_.waterTotalG > 20.0f && host_->net() < s_.waterTotalG - 20.0f;
}

bool PourGuide::isWeighStep(GuideStep s) {
  return s == GuideStep::Cup || s == GuideStep::Beans || s == GuideStep::Server || s == GuideStep::Dripper ||
         s == GuideStep::Ground;
}

// Número del paso en pantalla (1..10; la receta = 0)
uint8_t PourGuide::stepNumber(GuideStep s) {
  switch (s) {
    case GuideStep::Ready:    return 0;
    case GuideStep::Cup:      return 1;
    case GuideStep::Beans:    return 2;
    case GuideStep::Server:   return 3;
    case GuideStep::Dripper:  return 4;
    case GuideStep::Ground:   return 5;
    case GuideStep::Bloom:    return 6;
    case GuideStep::Brew:     return 7;
    case GuideStep::Drawdown: return 8;
    case GuideStep::Yield:    return 9;
    case GuideStep::Summary:  return 10;
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Cronómetro y marcas
// ---------------------------------------------------------------------------
void PourGuide::resetBrewMarks() {
  s_.undoBloomEndMs  = 0;
  s_.undoPourEndMs   = 0;
  s_.brewStartMs     = 0;
  s_.bloomEndMs      = 0;
  s_.pourEndMs       = 0;
  s_.bloomWaterG     = 0.0f;
  s_.waterTotalG     = 0.0f;
  s_.poursAtBloomEnd = 0;
  s_.yieldGrams      = 0.0f;
  s_.yieldMeasured   = false;
  s_.pourId          = 0;
  s_.peakGps         = 0.0f;
  s_.candPeakGps     = 0.0f;
}

// Bloom armado: el cronómetro espera al primer chorro
void PourGuide::armBrew() {
  host_->timerReset();
  host_->resetRecording();
  seg_.reset();
  resetBrewMarks();
}

void PourGuide::startTimer(uint32_t atMs) {
  s_.brewStartMs = atMs;
  host_->timerStartAt(atMs);
  host_->traceEvent(PourTrace::TimerStart, 0, 0.0f);
  logf("[GUIA] Cronometro en marcha (primer chorro, %lu ms antes).", (unsigned long)(now_ - atMs));
}

void PourGuide::cancelBrew() {
  armBrew();
  host_->log("[GUIA] Preparacion cancelada.");
}

// Para el cronómetro y guarda el pour-over (al pasar a Yield)
void PourGuide::stopAndSave() {
  s_.yieldMeasured = false;
  s_.yieldSinceMs  = 0;
  if (s_.brewStartMs == 0) { s_.pourId = 0; return; }
  const bool wasRunning = host_->timerRunning();
  const uint32_t total  = host_->timerStopAt(now_, s_.brewStartMs);
  if (wasRunning) host_->traceEvent(PourTrace::TimerStop, 0, total / 100.0f);
  if (s_.pourEndMs == 0) {
    s_.pourEndMs   = total;
    s_.waterTotalG = host_->net();
  }
  // Sin agua de verdad (el server quitado, una tara a destiempo) no hay nada que guardar
  if (s_.waterTotalG < 1.0f) {
    logf("[GUIA] Sin agua vertida (%.1f g): no se guarda.", s_.waterTotalG);
    s_.pourId = 0;
    return;
  }
  const uint8_t pours  = seg_.livePours(host_->net());
  const bool bloom     = s_.bloomEndMs > 0 && s_.bloomWaterG >= 1.0f;
  const uint8_t inBrew = pours > s_.poursAtBloomEnd ? static_cast<uint8_t>(pours - s_.poursAtBloomEnd) : 0;
  PourSave save;
  save.totalMs = total;
  save.water   = s_.waterTotalG;
  save.bloom   = bloom;
  save.pulses  = bloom ? static_cast<uint8_t>(inBrew + 1) : (pours > 0 ? pours : 1);
  save.peakGps = s_.peakGps;
  s_.pourId    = host_->savePour(save);
}

// Dosis medida de este café: ninguna (vuelve la de la receta)
void PourGuide::clearDose() {
  s_.beansG = s_.groundG = s_.doseG = s_.cupG = 0.0f;
  memset(s_.saved, 0, sizeof(s_.saved));
  memset(s_.entryValid, 0, sizeof(s_.entryValid));
}

// Vuelta a la receta: la tara de antes de empezar; el pour-over terminado queda en el historial
void PourGuide::finish() {
  s_.pending = false;
  host_->setTare(s_.prevTare);
  host_->traceStop();
  host_->timerReset();
  resetBrewMarks();
  clearDose();
}

// A la receta sin tocar la tara (demostración)
void PourGuide::reset() {
  clearDose();
  s_.pending = false;
  host_->traceStop();
  host_->timerReset();
  resetBrewMarks();
  s_.step       = GuideStep::Ready;
  s_.lastStepMs = 0;
}

void PourGuide::goTo(GuideStep s) {
  s_.step       = s;
  s_.lastStepMs = now_;
  host_->traceEvent(PourTrace::Step, idx(s), 0.0f);
  host_->stepChanged();
  logf("[GUIA] Paso: %s", stepLogName(s));
}

void PourGuide::showNotice(uint8_t code) {
  s_.notice        = code;
  s_.noticeUntilMs = now_ + NOTICE_MS;
  host_->changed();
}

// Entrar en un paso de pesar: hacia delante, tara con lo que hay (el Server, con la báscula vacía de la
// receta); hacia atrás, la tara que tenía al entrar la primera vez, para volver a pesar lo mismo.
void PourGuide::enterWeigh(GuideStep s, bool forward) {
  const uint8_t k = idx(s);
  const float raw = host_->raw();
  float t;
  if (!s_.entryValid[k]) forward = true;   // nunca se entró: se tara como la primera vez
  s_.entryValid[k] = true;
  if (!forward)                    t = s_.entryTare[k];
  else if (s == GuideStep::Server) t = s_.emptyRaw;
  else                             t = raw;
  s_.entryTare[k] = t;
  host_->setTare(t);
  s_.revisit    = !forward;
  s_.revisitRaw = raw;
  // Server: si sigue el vaso (o lo que sea) sobre la báscula, primero hay que quitarlo
  s_.serverNeedsClear = forward && s == GuideStep::Server && (raw - s_.emptyRaw) >= 5.0f;
  s_.serverLeftover   = raw - s_.emptyRaw;
  s_.serverMaxRaw     = raw;
  goTo(s);
}

// Guarda lo que marca la báscula en el paso actual. false = no se puede avanzar (Server o V60 vacíos).
bool PourGuide::saveStep() {
  const uint8_t k = idx(s_.step);
  s_.saved[k] = true;   // (se desmarca si no se puede avanzar)
  const float raw = host_->raw();
  const float net = raw - host_->tareOffset();
  const bool has  = net >= 1.0f && net <= 2000.0f;
  const float g   = roundf(net * 10.0f) / 10.0f;
  switch (s_.step) {
    case GuideStep::Cup:
      s_.cupG = has ? g : 0.0f;
      if (has) logf("[GUIA] Vaso: %.1f g.", g);
      break;
    case GuideStep::Beans:
      s_.beansG = (has && g <= 100.0f) ? g : 0.0f;
      s_.doseG  = s_.beansG;
      if (s_.beansG > 0.0f) {
        host_->traceEvent(PourTrace::Beans, 0, s_.beansG);
        logf("[GUIA] Granos: %.1f g.", s_.beansG);
      }
      break;
    case GuideStep::Server:
      if (s_.serverNeedsClear) { showNotice(GUIDE_NOTICE_REMOVE_CUP); s_.saved[k] = false; return false; }
      if (!has) { showNotice(GUIDE_NOTICE_MISSING); s_.saved[k] = false; return false; }
      s_.serverRaw = raw;
      logf("[GUIA] Server: %.1f g (bruto %.1f).", g, raw);
      break;
    case GuideStep::Dripper:
      if (!has) { showNotice(GUIDE_NOTICE_MISSING); s_.saved[k] = false; return false; }
      s_.dripperEmptyRaw = raw;
      s_.dripperRaw      = raw;
      logf("[GUIA] V60: %.1f g.", g);
      break;
    case GuideStep::Ground:
      if (has && g <= 100.0f) {
        s_.groundG = g;
        s_.doseG   = g;
        host_->traceEvent(PourTrace::Ground, 0, g);
        if (s_.beansG > 0.0f) logf("[GUIA] Cafe molido: %.1f g (retencion %+.1f g).", g, s_.beansG - g);
        else                  logf("[GUIA] Cafe molido: %.1f g.", g);
      } else {
        s_.groundG = 0.0f;              // el café ya estaba en el V60, o no se pesó
        s_.doseG   = s_.beansG;
      }
      break;
    default: break;
  }
  return true;
}

// Guarda el paso de pesar y pasa al siguiente
bool PourGuide::advanceFromWeigh() {
  s_.pending = false;
  // Se volvió atrás y no se tocó nada: lo guardado sigue valiendo (un giro de más no borra el café)
  const bool keep = s_.revisit && s_.saved[idx(s_.step)] && fabsf(host_->raw() - s_.revisitRaw) < 1.0f;
  if (keep) logf("[GUIA] %s sin cambios: se conserva.", stepLogName(s_.step));
  else if (!saveStep()) return false;
  const bool fwd = !keep;
  switch (s_.step) {
    case GuideStep::Cup:     enterWeigh(GuideStep::Beans, fwd);   break;
    case GuideStep::Beans:   enterWeigh(GuideStep::Server, fwd);  break;
    case GuideStep::Server:  enterWeigh(GuideStep::Dripper, fwd); break;
    case GuideStep::Dripper: enterWeigh(GuideStep::Ground, fwd);  break;
    case GuideStep::Ground: {
      // Bloom: la báscula a 0 con el V60 y el café; los vertidos se miden desde aquí
      const float r  = host_->raw();
      s_.dripperRaw = r;
      host_->setTare(r);
      armBrew();
      goTo(GuideStep::Bloom);
      break;
    }
    default: break;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Encoder y clics
// ---------------------------------------------------------------------------
bool PourGuide::rotate(int dir, uint32_t nowMs) {
  now_ = nowMs;
  if ((uint32_t)(nowMs - s_.lastStepMs) < STEP_LOCK_MS) return false;
  host_->activity();

  if (dir > 0) {
    switch (s_.step) {
      case GuideStep::Ready:
        s_.prevTare = host_->tareOffset();
        clearDose();
        host_->traceBegin();
        s_.emptyRaw = host_->raw();     // la báscula vacía: base del Server
        enterWeigh(GuideStep::Cup, true);
        break;
      case GuideStep::Cup:
      case GuideStep::Beans:
      case GuideStep::Server:
      case GuideStep::Dripper:
      case GuideStep::Ground:
        // Girar guarda lo que marca la báscula, pero no al instante: el peso del objeto que se acaba de
        // dejar llega un poco después. Se guarda cuando han pasado SAVE_SETTLE_MS y el peso lleva
        // STABLE_MS quieto (sin límite: mientras se mueva, espera; girar atrás lo cancela).
        if (s_.pending) return false;
        s_.pending        = true;
        s_.pendingSinceMs = nowMs;
        host_->changed();
        return false;
      case GuideStep::Bloom:
        if (s_.undoBloomEndMs != 0 && (uint32_t)(nowMs - s_.undoMs) < UNDO_KEEP_MS) {
          s_.bloomEndMs      = s_.undoBloomEndMs;      // fue una muesca atrás sin querer
          s_.bloomWaterG     = s_.undoBloomWaterG;
          s_.poursAtBloomEnd = s_.undoPoursAtBloomEnd;
          host_->log("[GUIA] Fin del bloom recuperado.");
        } else if (s_.brewStartMs != 0) {
          s_.bloomEndMs      = brewElapsedMs(nowMs);
          s_.bloomWaterG     = host_->net();
          s_.poursAtBloomEnd = seg_.livePours(host_->net());
        }
        s_.undoBloomEndMs = 0;
        goTo(GuideStep::Brew);
        break;
      case GuideStep::Brew:
        if (s_.undoPourEndMs != 0 && (uint32_t)(nowMs - s_.undoMs) < UNDO_KEEP_MS) {
          s_.pourEndMs   = s_.undoPourEndMs;           // fue una muesca atrás sin querer
          s_.waterTotalG = s_.undoWaterTotalG;
          host_->log("[GUIA] Fin de los vertidos recuperado.");
        } else if (s_.brewStartMs != 0) {
          s_.pourEndMs   = brewElapsedMs(nowMs);
          s_.waterTotalG = host_->net();
        }
        s_.undoPourEndMs = 0;
        goTo(GuideStep::Drawdown);
        break;
      case GuideStep::Drawdown:
        stopAndSave();
        goTo(GuideStep::Yield);
        break;
      case GuideStep::Yield:
        host_->traceSave(s_.pourId);
        goTo(GuideStep::Summary);
        break;
      case GuideStep::Summary: {
        const bool tds = (s_.pourId != 0 && host_->r2Paired());
        finish();
        goTo(GuideStep::Ready);
        return tds;
      }
    }
    return false;
  }

  s_.pending = false;
  switch (s_.step) {
    case GuideStep::Ready:
      break;
    case GuideStep::Cup:
      host_->setTare(s_.prevTare);
      host_->traceStop();
      clearDose();
      goTo(GuideStep::Ready);
      break;
    case GuideStep::Beans:   enterWeigh(GuideStep::Cup, false);     break;
    case GuideStep::Server:  enterWeigh(GuideStep::Beans, false);   break;
    case GuideStep::Dripper: enterWeigh(GuideStep::Server, false);  break;
    case GuideStep::Ground: {
      // Café en el filtro mojado: punto de no retorno. Sacarlo no devuelve la dosis (queda pegado al
      // papel), así que no se vuelve al V60; sin café aún, sí (p. ej. para volver a mojar el filtro)
      const float coffee = host_->raw() - s_.entryTare[idx(GuideStep::Ground)];
      if (coffee >= 1.0f) {
        showNotice(GUIDE_NOTICE_COFFEE_IN);
        logf("[GUIA] Giro atras ignorado: hay %.1f g de cafe en el filtro.", coffee);
        return false;
      }
      enterWeigh(GuideStep::Dripper, false);
      break;
    }
    case GuideStep::Bloom:
      // Con el agua ya cayendo, una muesca atrás sin querer no puede tirar el café: se ignora (para
      // empezar de nuevo están los 2 clics)
      if (s_.brewStartMs != 0) {
        showNotice(GUIDE_NOTICE_BREW_STARTED);
        host_->log("[GUIA] Giro atras ignorado: la preparacion ya empezo (2 clics la reinician).");
        return false;
      }
      cancelBrew();
      enterWeigh(GuideStep::Ground, false);   // el café vuelve a verse y se puede volver a pesar
      break;
    case GuideStep::Brew:
      s_.undoMs              = nowMs;
      s_.undoBloomEndMs      = s_.bloomEndMs;
      s_.undoBloomWaterG     = s_.bloomWaterG;
      s_.undoPoursAtBloomEnd = s_.poursAtBloomEnd;
      s_.bloomEndMs  = 0;
      s_.bloomWaterG = 0.0f;
      goTo(GuideStep::Bloom);
      break;
    case GuideStep::Drawdown:
      s_.undoMs          = nowMs;
      s_.undoPourEndMs   = s_.pourEndMs;
      s_.undoWaterTotalG = s_.waterTotalG;
      s_.pourEndMs = 0;
      goTo(GuideStep::Brew);
      break;
    case GuideStep::Yield:
      if (s_.brewStartMs != 0) {             // sigue contando desde el mismo inicio
        host_->timerStartAt(s_.brewStartMs);
        host_->traceEvent(PourTrace::TimerResume, 1, 0.0f);
      }
      s_.yieldMeasured = false;
      goTo(GuideStep::Drawdown);
      break;
    case GuideStep::Summary:
      goTo(GuideStep::Yield);
      break;
  }
  return false;
}

// Tara. En los pasos de pesar es 1 clic (y también 2); en la receta, 2 clics. En Bloom, Vertidos o
// Drawdown (solo 2 clics) vuelve a empezar los vertidos; en Yield o Resumen termina.
void PourGuide::tare(uint32_t nowMs) {
  now_ = nowMs;
  const float raw = host_->raw();
  s_.pending = false;
  switch (s_.step) {
    case GuideStep::Ready:
      host_->setTare(raw);
      break;
    case GuideStep::Ground:
      // Con el café ya en el V60, tarar lo borraría (y el filtro mojado no deja repetir la medida)
      if (raw - s_.entryTare[idx(GuideStep::Ground)] >= 1.0f) {
        showNotice(GUIDE_NOTICE_COFFEE_KEPT);
        logf("[GUIA] Tara ignorada: hay %.1f g de cafe en el V60.", raw - s_.entryTare[idx(GuideStep::Ground)]);
        return;
      }
      s_.entryTare[idx(s_.step)] = raw;
      host_->setTare(raw);
      s_.revisit          = false;
      s_.serverNeedsClear = false;
      break;
    case GuideStep::Cup:
    case GuideStep::Beans:
    case GuideStep::Server:
    case GuideStep::Dripper:
      s_.entryTare[idx(s_.step)] = raw;
      host_->setTare(raw);
      s_.revisit          = false;
      s_.serverNeedsClear = false;
      break;
    case GuideStep::Bloom:
    case GuideStep::Brew:
    case GuideStep::Drawdown:
      // Volver a empezar los vertidos (con el V60 tal como está)
      cancelBrew();
      s_.dripperRaw = raw;
      host_->setTare(raw);
      if (s_.step != GuideStep::Bloom) goTo(GuideStep::Bloom);
      break;
    case GuideStep::Yield:
    case GuideStep::Summary:
      if (s_.step == GuideStep::Yield) host_->traceSave(s_.pourId);
      finish();
      goTo(GuideStep::Ready);
      break;
  }
  host_->flash();
  logf("[GUIA] Tara en %s.", stepLogName(s_.step));
}

// ---------------------------------------------------------------------------
// Cada lectura de la báscula (~10 Hz). brewing: el anfitrión está en pour-over y sin shot
// ---------------------------------------------------------------------------
void PourGuide::onWeightSample(uint32_t ms, float raw, float net, float flowGps, bool brewing) {
  now_ = ms;
  if (fabsf(raw - s_.stableRef) > STABLE_BAND_G || s_.stableSinceMs == 0) {
    s_.stableRef     = raw;
    s_.stableSinceMs = ms;
  }

  if (!brewing) return;
  if (s_.step != GuideStep::Bloom && s_.step != GuideStep::Brew && s_.step != GuideStep::Drawdown) return;

  const pourseg::Event ev = seg_.add(ms, net, flowGps);
  if (seg_.active() && flowGps > s_.candPeakGps) s_.candPeakGps = flowGps;
  switch (ev) {
    case pourseg::Event::PourStart:
      s_.candPeakGps = flowGps;
      host_->traceEvent(PourTrace::PourStart, 0, net);
      break;
    case pourseg::Event::PourAccepted:
    case pourseg::Event::PourMerged:
      if (s_.candPeakGps > s_.peakGps) s_.peakGps = s_.candPeakGps;
      host_->traceEvent(ev == pourseg::Event::PourAccepted ? PourTrace::PourOk : PourTrace::PourMerged, seg_.pours(), net);
      break;
    case pourseg::Event::TapRejected:
      host_->traceEvent(PourTrace::Tap, seg_.taps(), net);
      break;
    default: break;
  }

  // Arranque del cronómetro: el chorro ya deja agua de verdad (un toque de la tetera no)
  if (s_.brewStartMs == 0 && s_.step != GuideStep::Drawdown) {
    if (seg_.active() && seg_.candidateGain(net) >= START_GAIN_G) {
      startTimer(seg_.candidateStartMs());
    } else if (net >= 5.0f && flowGps >= 0.3f) {
      startTimer(ms);   // vertido muy lento que no llega al umbral del segmentador
    }
  }
}

// ---------------------------------------------------------------------------
// Servicio periódico
// ---------------------------------------------------------------------------
void PourGuide::service(uint32_t nowMs) {
  now_ = nowMs;
  const float raw = host_->raw();
  // Giro con el peso moviéndose: guarda y avanza en cuanto se queda quieto
  if (s_.pending) {
    const bool settled = (uint32_t)(nowMs - s_.pendingSinceMs) >= SAVE_SETTLE_MS;
    const bool still   = stableForMs(nowMs) >= STABLE_MS;
    if (!isWeighStep(s_.step)) s_.pending = false;
    else if (settled && still) advanceFromWeigh();
  }
  // Server: el vaso ya se quitó (la báscula vuelve a estar casi vacía)
  if (s_.serverNeedsClear && s_.step == GuideStep::Server && raw > s_.serverMaxRaw) s_.serverMaxRaw = raw;
  if (s_.serverNeedsClear && s_.step == GuideStep::Server &&
      ((raw - s_.emptyRaw) < 3.0f || (s_.serverMaxRaw - raw) >= s_.serverLeftover - 3.0f)) {
    s_.serverNeedsClear = false;
    host_->changed();
  }
  if (s_.notice && (int32_t)(nowMs - s_.noticeUntilMs) >= 0) {
    s_.notice = 0;
    host_->changed();
  }

  // Yield: al quitar el V60 queda el server con la bebida. Bebida = bruto - server.
  if (s_.step == GuideStep::Yield && !s_.yieldMeasured && s_.brewStartMs != 0) {
    const float water = s_.waterTotalG;
    const float bev   = raw - s_.serverRaw;
    const bool sane   = water > 20.0f && bev > 0.4f * water && bev <= water + 2.0f;
    if (!v60Removed() || !sane || fabsf(bev - s_.yieldCand) > STABLE_BAND_G) {
      s_.yieldCand    = bev;
      s_.yieldSinceMs = 0;
    } else if (s_.yieldSinceMs == 0) {
      s_.yieldSinceMs = nowMs;
    } else if ((uint32_t)(nowMs - s_.yieldSinceMs) >= 1500UL) {
      s_.yieldGrams    = bev;
      s_.yieldMeasured = true;
      host_->traceEvent(PourTrace::Yield, 0, bev);
      if (s_.pourId != 0 && host_->persist()) host_->pourBeverage(s_.pourId, bev, water, doseGrams());
      logf("[GUIA] Yield: %.1f g (agua %.1f g).", bev, water);
      host_->changed();
    }
  }
}

}  // namespace core
