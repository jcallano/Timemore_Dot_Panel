#include "esp_guide.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace core {

namespace {
constexpr float CUP_MIN_G      = 10.0f;   // menos que esto no es una taza
constexpr float BREWER_MIN_G   = 50.0f;   // menos que esto no es una AeroPress
constexpr float VESSEL_TOL_G   = 2.0f;    // un vaso conocido pesa lo mismo +- esto
constexpr uint32_t STEP_LOCK_MS    = 350;     // un giro rápido no salta varios pasos
constexpr uint32_t SAVE_SETTLE_MS  = 600;     // tras girar, el peso que llega tarde (dejar el objeto)
constexpr uint32_t SAVE_STILL_MS   = 700;     // ... y quieto este tiempo
constexpr uint32_t NOTICE_MS       = 2500;

inline uint8_t idx(EspStep s) { return static_cast<uint8_t>(s); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
}  // namespace

const char* stepLogName(EspStep s, bool aero) {
  switch (s) {
    case EspStep::Recipe:      return aero ? "AEROPRESS" : "ESPRESSO";
    case EspStep::DoserCup:    return "DOSIFICADOR";
    case EspStep::Beans:       return "GRANOS";
    case EspStep::GrinderCup:  return "VASO MOLINO";
    case EspStep::Ground:      return "CAFE MOLIDO";
    case EspStep::Puck:        return "PUCK";
    case EspStep::Cup:         return "TAZA";
    case EspStep::Shot:        return "SHOT";
    case EspStep::Summary:     return "RESUMEN";
    case EspStep::AeroCup:     return "TU TAZA";
    case EspStep::AeroBrewer:  return "AEROPRESS";
    case EspStep::AeroWater:   return "AGUA";
    case EspStep::AeroSteep:   return "INFUSION";
    case EspStep::AeroPlunge:  return "PRENSADO";
    case EspStep::AeroYield:   return "BEBIDA";
    case EspStep::AeroSummary: return "RESUMEN";
  }
  return "";
}

void EspGuide::logf(const char* fmt, ...) {
  char line[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  host_->log(line);
}

// ---------------------------------------------------------------------------
// Memoria: vasos y retenciones
// ---------------------------------------------------------------------------
void EspGuide::setKnownVessels(float doser, float grinder, float cup, float cupAero) {
  s_.knownDoser   = doser;
  s_.knownGrinder = grinder;
  s_.knownCup     = cup;
  s_.knownCupA    = cupAero;
}

void EspGuide::setRetention(const int16_t* ret, uint8_t n) {
  if (n > ESPG_RET_N) n = 0;
  memset(s_.ret, 0, sizeof(s_.ret));
  if (ret != nullptr && n > 0) memcpy(s_.ret, ret, sizeof(int16_t) * n);
  s_.retN = n;
}

void EspGuide::clearRetention() {
  memset(s_.ret, 0, sizeof(s_.ret));
  s_.retN = 0;
  host_->saveRetention(s_.ret, 0);
}

uint8_t EspGuide::retentionAvg(float* avg) const {
  float sum = 0.0f;
  uint8_t n = 0;
  for (uint8_t i = 0; i < s_.retN; i++) {
    const float r = s_.ret[i] / 10.0f;
    if (fabsf(r) > 3.0f) continue;   // otro café o un error al pesar, no retención
    sum += r;
    n++;
  }
  if (n && avg) *avg = sum / n;
  return n;
}

void EspGuide::rememberVessel(float& known, Vessel v, float g) {
  if (fabsf(known - g) < 0.2f) return;
  known = g;
  if (host_->persist()) host_->saveVessel(v, g);   // con la báscula simulada: solo en RAM
}

void EspGuide::rememberRetention(float r) {
  if (s_.retN == ESPG_RET_N) {
    memmove(s_.ret, s_.ret + 1, sizeof(int16_t) * (ESPG_RET_N - 1));
    s_.retN--;
  }
  s_.ret[s_.retN++] = static_cast<int16_t>(lroundf(r * 10.0f));
  if (host_->persist()) host_->saveRetention(s_.ret, s_.retN);
}

// ---------------------------------------------------------------------------
// Consultas
// ---------------------------------------------------------------------------
float EspGuide::doseGrams() const {
  if (s_.groundG > 0.0f) return s_.groundG;
  return s_.beansG;
}

float EspGuide::beansTargetGrams() const {
  float r = 0.0f;
  if (retentionAvg(&r) && r > 0.0f) return recipe_.dose + r;
  return recipe_.dose;
}

float EspGuide::aeroDoseNow() const { return doseGrams() > 0.1f ? doseGrams() : recipe_.dose; }
float EspGuide::aeroTargetWaterG() const { return aeroDoseNow() * recipe_.aeroRatio; }

uint32_t EspGuide::aeroElapsedMs(uint32_t nowMs) {
  if (s_.aeroStartMs == 0) return 0;
  return host_->timerElapsed(nowMs);
}

bool EspGuide::isWeighStep(EspStep s) {
  return s == EspStep::DoserCup || s == EspStep::Beans || s == EspStep::GrinderCup || s == EspStep::Ground ||
         s == EspStep::Cup || s == EspStep::AeroCup || s == EspStep::AeroBrewer;
}

// Número del paso en pantalla ("3/8", "7/11")
uint8_t EspGuide::stepNumber(EspStep s) {
  const uint8_t v = idx(s);
  if (v >= idx(EspStep::AeroCup)) return static_cast<uint8_t>(v - 4);   // AeroCup = 5
  return v;
}

// ---------------------------------------------------------------------------
// Pasos
// ---------------------------------------------------------------------------
void EspGuide::aeroClear() {
  s_.aeroCupRaw = s_.aeroBrewerRaw = s_.aeroWaterG = s_.aeroYieldG = 0.0f;
  s_.aeroStartMs       = 0;
  s_.aeroSteepEndMs    = 0;
  s_.aeroYieldMeasured = false;
  s_.aeroPourId        = 0;
  s_.aeroSteepAlerted  = false;
  s_.aeroWaterCandMs   = 0;
  s_.aeroYieldSinceMs  = 0;
}

void EspGuide::clearDose() {
  s_.doserG = s_.beansG = s_.grinderG = s_.groundG = s_.cupG = 0.0f;
  s_.shotId = 0;
  memset(s_.saved, 0, sizeof(s_.saved));
  memset(s_.entryValid, 0, sizeof(s_.entryValid));
  aeroClear();
}

void EspGuide::goTo(EspStep s) {
  s_.step       = s;
  s_.pending    = false;
  s_.warn       = 0;
  s_.warnAck    = false;
  s_.lastStepMs = now_;
  host_->stepChanged();
  logf("[ESPG] Paso: %s", stepLogName(s, recipe_.aero));
}

void EspGuide::showNotice(uint8_t code) {
  s_.notice        = code;
  s_.noticeUntilMs = now_ + NOTICE_MS;
  host_->changed();
}

// Entrar en un paso de pesar: hacia delante, los vasos se taran contra la báscula vacía y el resto con lo
// que hay; hacia atrás, la tara que tenía al entrar la primera vez
void EspGuide::enterWeigh(EspStep s, bool forward) {
  const uint8_t k = idx(s);
  if (!s_.entryValid[k]) forward = true;
  s_.entryValid[k] = true;
  const float raw = host_->raw();
  // AeroPress invertida: va sola sobre la báscula (la taza se quita); estándar: encima de la taza
  const bool onEmpty = s == EspStep::DoserCup || s == EspStep::GrinderCup || s == EspStep::Cup ||
                       s == EspStep::AeroCup || (s == EspStep::AeroBrewer && recipe_.aeroInverted);
  float t;
  if (!forward)     t = s_.entryTare[k];
  else if (onEmpty) t = s_.emptyRaw;
  else              t = raw;
  s_.entryTare[k] = t;
  host_->setTare(t);
  s_.revisit    = !forward;
  s_.revisitRaw = raw;
  // Si sigue lo de antes en la báscula (el dosificador, o la taza en la invertida), primero hay que quitarlo
  s_.needsClear = forward && (s == EspStep::GrinderCup || s == EspStep::AeroCup ||
                              (s == EspStep::AeroBrewer && recipe_.aeroInverted)) &&
                  (raw - s_.emptyRaw) >= 5.0f;
  s_.leftover = raw - s_.emptyRaw;
  s_.maxRaw   = raw;
  goTo(s);
}

// Un vaso que no pesa lo de siempre: avisa una vez (girar otra vez lo confirma)
bool EspGuide::vesselOdd(float known, float g) const { return known > 0.0f && fabsf(g - known) > VESSEL_TOL_G; }

bool EspGuide::warnOnce(uint8_t code) {
  if (s_.warnAck) return false;   // ya avisado: se confirma
  s_.warn    = code;
  s_.warnAck = true;
  s_.warnRaw = host_->raw();
  host_->changed();
  logf("[ESPG] Aviso %u: gira otra vez para confirmar.", code);
  return true;
}

// Guarda lo que marca la báscula en el paso actual. false = no avanza (falta algo o hay que confirmar).
bool EspGuide::saveStep() {
  const float raw = host_->raw();
  const float net = raw - host_->tareOffset();
  const bool has  = net >= 1.0f && net <= 2000.0f;
  const float g   = roundf(net * 10.0f) / 10.0f;
  const float rd  = recipe_.dose;
  switch (s_.step) {
    case EspStep::DoserCup:
      if (has && vesselOdd(s_.knownDoser, g) && warnOnce(ESPG_WARN_OTHER_VESSEL)) return false;
      s_.doserG = has ? g : 0.0f;
      if (has) { rememberVessel(s_.knownDoser, Vessel::Doser, g); logf("[ESPG] Dosificador: %.1f g.", g); }
      break;
    case EspStep::Beans:
      if (has && (g > rd * 1.5f || g < rd * 0.6f) && warnOnce(ESPG_WARN_ODD_DOSE)) return false;
      s_.beansG = (has && g <= 100.0f) ? g : 0.0f;
      if (s_.beansG > 0.0f) logf("[ESPG] Granos: %.1f g.", s_.beansG);
      break;
    case EspStep::GrinderCup:
      if (s_.needsClear) { showNotice(ESPG_NOTICE_REMOVE_DOSER); return false; }
      if (has && vesselOdd(s_.knownGrinder, g) && warnOnce(ESPG_WARN_OTHER_VESSEL)) return false;
      s_.grinderG = has ? g : 0.0f;
      if (has) { rememberVessel(s_.knownGrinder, Vessel::Grinder, g); logf("[ESPG] Vaso del molino: %.1f g.", g); }
      break;
    case EspStep::Ground:
      s_.groundG = (has && g <= 100.0f) ? g : 0.0f;
      if (s_.groundG > 0.0f && s_.beansG > 0.0f) {
        rememberRetention(s_.beansG - s_.groundG);
        logf("[ESPG] Cafe molido: %.1f g (retencion %+.1f g).", s_.groundG, s_.beansG - s_.groundG);
      } else if (s_.groundG > 0.0f) {
        logf("[ESPG] Cafe molido: %.1f g.", s_.groundG);
      }
      break;
    case EspStep::Cup:
    case EspStep::AeroCup: {
      const bool aero = (s_.step == EspStep::AeroCup);
      if (aero && s_.needsClear) { showNotice(ESPG_NOTICE_REMOVE_GRINDER); return false; }   // sigue el vaso
      if (!has || g < CUP_MIN_G) { showNotice(ESPG_NOTICE_NO_CUP); return false; }
      // El vaso del molino (vacío o con el café) no es la taza
      if (s_.knownGrinder > 0.0f && (fabsf(g - s_.knownGrinder) <= VESSEL_TOL_G ||
                                     fabsf(g - s_.knownGrinder - s_.groundG) <= VESSEL_TOL_G)) {
        showNotice(ESPG_NOTICE_REMOVE_GRINDER);
        return false;
      }
      float& known = aero ? s_.knownCupA : s_.knownCup;
      if (vesselOdd(known, g) && warnOnce(ESPG_WARN_OTHER_CUP)) return false;
      s_.cupG = g;
      rememberVessel(known, aero ? Vessel::CupAero : Vessel::Cup, g);
      if (aero) s_.aeroCupRaw = raw;
      logf("[ESPG] Taza: %.1f g.", g);
      break;
    }
    case EspStep::AeroBrewer:
      if (s_.needsClear) { showNotice(ESPG_NOTICE_REMOVE_CUP); return false; }
      if (!has || g < BREWER_MIN_G) { showNotice(ESPG_NOTICE_NO_BREWER); return false; }
      s_.aeroBrewerRaw = raw;
      logf("[ESPG] AeroPress con el cafe: %.1f g (%s).", g, recipe_.aeroInverted ? "invertida" : "estandar");
      break;
    default: break;
  }
  s_.saved[idx(s_.step)] = true;
  return true;
}

// AeroPress lista: tara con ella y el café; el cronómetro espera al primer agua
void EspGuide::aeroArmWater() {
  host_->setTare(host_->raw());
  host_->timerReset();
  host_->resetRecording();
  s_.aeroStartMs      = 0;
  s_.aeroSteepEndMs   = 0;
  s_.aeroWaterG       = 0.0f;
  s_.aeroSteepAlerted = false;
  s_.aeroWaterCandMs  = 0;
  goTo(EspStep::AeroWater);
}

void EspGuide::advanceFromWeigh() {
  s_.pending = false;
  const bool keep = s_.revisit && s_.saved[idx(s_.step)] && fabsf(host_->raw() - s_.revisitRaw) < 1.0f;
  if (keep) logf("[ESPG] %s sin cambios: se conserva.", stepLogName(s_.step, recipe_.aero));
  else if (!saveStep()) return;
  const bool fwd = !keep;
  switch (s_.step) {
    case EspStep::DoserCup:   enterWeigh(EspStep::Beans, fwd);      break;
    case EspStep::Beans:      enterWeigh(EspStep::GrinderCup, fwd); break;
    case EspStep::GrinderCup: enterWeigh(EspStep::Ground, fwd);     break;
    case EspStep::Ground:
      if (recipe_.aero) enterWeigh(EspStep::AeroCup, true);
      else              goTo(EspStep::Puck);
      break;
    case EspStep::Cup:
      // La taza puesta: tara con ella y el shot queda armado (1 clic, o la primera gota sostenida)
      host_->setTare(host_->raw());
      host_->armShot();
      goTo(EspStep::Shot);
      break;
    case EspStep::AeroCup:    enterWeigh(EspStep::AeroBrewer, fwd); break;
    case EspStep::AeroBrewer: aeroArmWater();                       break;
    default: break;
  }
}

// Acabó de prensar: para el cronómetro y guarda la AeroPress
void EspGuide::aeroStopAndSave() {
  s_.aeroPourId = 0;
  if (s_.aeroStartMs == 0) return;
  const uint32_t total = host_->timerStopAt(now_, s_.aeroStartMs);
  if (s_.aeroSteepEndMs == 0 || s_.aeroSteepEndMs > total) s_.aeroSteepEndMs = total;
  s_.aeroPourId = host_->aeroSave(total, s_.aeroSteepEndMs, s_.aeroWaterG, aeroDoseNow());
  logf("[AERO] %s: agua %.1f g, infusion %.0f s, prensado %.0f s, total %.0f s.",
       s_.aeroPourId ? "Guardada" : "No guardada", s_.aeroWaterG, s_.aeroSteepEndMs / 1000.0f,
       (total - s_.aeroSteepEndMs) / 1000.0f, total / 1000.0f);
}

void EspGuide::finish(uint32_t nowMs) {
  now_ = nowMs;
  host_->setTare(s_.prevTare);
  host_->timerReset();
  clearDose();
}

// Shot guardado (o descartado por corto)
void EspGuide::onShotStored(bool saved, uint16_t shotId, uint32_t nowMs) {
  now_ = nowMs;
  if (s_.step != EspStep::Shot) return;
  if (!saved) {
    // Arranque sin querer o shot de menos de 3 s: se vuelve a armar
    host_->log("[ESPG] Shot descartado: vuelve a estar armado.");
    host_->setTare(host_->raw());
    host_->armShot();
    return;
  }
  s_.shotId = shotId;
  goTo(EspStep::Summary);
}

// ---------------------------------------------------------------------------
// Encoder y clics
// ---------------------------------------------------------------------------
bool EspGuide::rotate(int dir, uint32_t nowMs) {
  now_ = nowMs;
  if ((uint32_t)(nowMs - s_.lastStepMs) < STEP_LOCK_MS) return false;
  host_->activity();

  if (dir > 0) {
    switch (s_.step) {
      case EspStep::Recipe:
        s_.prevTare = host_->tareOffset();
        clearDose();
        s_.emptyRaw = host_->raw();
        enterWeigh(EspStep::DoserCup, true);
        break;
      case EspStep::DoserCup:
      case EspStep::Beans:
      case EspStep::GrinderCup:
      case EspStep::Ground:
      case EspStep::Cup:
      case EspStep::AeroCup:
      case EspStep::AeroBrewer:
        if (s_.pending) return false;
        s_.pending        = true;
        s_.pendingSinceMs = nowMs;
        host_->changed();
        break;
      case EspStep::Puck:
        enterWeigh(EspStep::Cup, true);
        break;
      case EspStep::Shot:
        break;   // el shot se arranca y se corta con clic (o la primera gota); girar no hace nada
      case EspStep::AeroWater:
        if (s_.aeroStartMs == 0) { showNotice(ESPG_NOTICE_NO_WATER_YET); return false; }
        s_.aeroWaterG = host_->net();
        logf("[AERO] Agua: %.1f g.", s_.aeroWaterG);
        goTo(EspStep::AeroSteep);
        break;
      case EspStep::AeroSteep:
        s_.aeroSteepEndMs = aeroElapsedMs(nowMs);
        goTo(EspStep::AeroPlunge);
        break;
      case EspStep::AeroPlunge:
        aeroStopAndSave();
        s_.aeroYieldMeasured = false;
        s_.aeroYieldSinceMs  = 0;
        goTo(EspStep::AeroYield);
        break;
      case EspStep::AeroYield:
        goTo(EspStep::AeroSummary);
        break;
      case EspStep::Summary:
      case EspStep::AeroSummary: {
        const uint16_t id = (s_.step == EspStep::Summary) ? s_.shotId : s_.aeroPourId;
        const bool tds = (id != 0 && host_->r2Paired());
        finish(nowMs);
        goTo(EspStep::Recipe);
        return tds;
      }
    }
    return false;
  }

  s_.pending = false;
  switch (s_.step) {
    case EspStep::Recipe:
      break;
    case EspStep::DoserCup:
      host_->setTare(s_.prevTare);
      clearDose();
      goTo(EspStep::Recipe);
      break;
    case EspStep::Beans:      enterWeigh(EspStep::DoserCup, false); break;
    case EspStep::GrinderCup: enterWeigh(EspStep::Beans, false);    break;
    case EspStep::Ground: {
      // Café molido en el vaso: punto de no retorno (no se puede volver a moler)
      const float coffee = host_->raw() - s_.entryTare[idx(EspStep::Ground)];
      if (coffee >= 1.0f) {
        showNotice(ESPG_NOTICE_GROUND_IN);
        logf("[ESPG] Giro atras ignorado: hay %.1f g de cafe molido.", coffee);
        return false;
      }
      enterWeigh(EspStep::GrinderCup, false);
      break;
    }
    case EspStep::Puck:
    case EspStep::AeroCup:
      showNotice(ESPG_NOTICE_NO_GOING_BACK);   // el café molido ya se pesó y salió del vaso del molino
      host_->log("[ESPG] Giro atras ignorado: el cafe molido ya esta pesado.");
      break;
    case EspStep::Cup:
      goTo(EspStep::Puck);
      break;
    case EspStep::Shot:
      if (!host_->shotIdle()) {
        host_->log("[ESPG] Giro atras ignorado: el shot esta en marcha.");
        return false;
      }
      host_->disarmShot();
      enterWeigh(EspStep::Cup, false);
      break;
    case EspStep::AeroBrewer:
      enterWeigh(EspStep::AeroCup, false);
      break;
    case EspStep::AeroWater:
      if (s_.aeroStartMs != 0) {   // con agua ya no se vuelve a pesar la AeroPress
        showNotice(ESPG_NOTICE_WATER_IN);
        host_->log("[AERO] Giro atras ignorado: ya hay agua.");
        return false;
      }
      enterWeigh(EspStep::AeroBrewer, false);
      break;
    case EspStep::AeroSteep:
      goTo(EspStep::AeroWater);    // se vuelve a marcar el agua al girar
      break;
    case EspStep::AeroPlunge:
      s_.aeroSteepEndMs = 0;
      goTo(EspStep::AeroSteep);
      break;
    case EspStep::Summary:
    case EspStep::AeroYield:
    case EspStep::AeroSummary:
      break;   // ya está guardado
  }
  return false;
}

// Tara del paso (1 clic en los pasos de pesar)
void EspGuide::tare() {
  const float raw = host_->raw();
  s_.pending = false;
  if (s_.step == EspStep::Ground && raw - s_.entryTare[idx(EspStep::Ground)] >= 1.0f) {
    showNotice(ESPG_NOTICE_COFFEE_KEPT);   // tarar borraría el café molido, que no se puede volver a pesar
    host_->log("[ESPG] Tara ignorada: hay cafe molido en el vaso.");
    return;
  }
  s_.entryTare[idx(s_.step)] = raw;
  host_->setTare(raw);
  s_.revisit    = false;
  s_.needsClear = false;
  s_.warn       = 0;
  s_.warnAck    = false;
  host_->flash();
  logf("[ESPG] Tara en %s.", stepLogName(s_.step, recipe_.aero));
}

void EspGuide::click(uint32_t nowMs) {
  now_ = nowMs;
  switch (s_.step) {
    case EspStep::Recipe:
      break;   // editar la receta: el anfitrión
    case EspStep::Shot:
      host_->shotClick();   // arranca / corta
      break;
    case EspStep::AeroWater:
      if (s_.aeroStartMs == 0) { host_->setTare(host_->raw()); host_->flash(); }   // antes del agua: tara
      break;
    default:
      if (isWeighStep(s_.step)) tare();
      break;
  }
}

// 2 clics (con el shot parado; en marcha cortan: eso lo hace el anfitrión)
void EspGuide::doubleClick(uint32_t nowMs) {
  now_ = nowMs;
  switch (s_.step) {
    case EspStep::Recipe:
      host_->setTare(host_->raw());
      break;
    case EspStep::Shot:
      host_->setTare(host_->raw());   // tara de nuevo con la taza y sigue armado
      host_->armShot();
      break;
    case EspStep::Summary:
    case EspStep::AeroSummary:
    case EspStep::AeroYield:
      finish(nowMs);
      goTo(EspStep::Recipe);
      break;
    case EspStep::AeroWater:
      if (s_.aeroStartMs == 0) host_->setTare(host_->raw());
      break;
    case EspStep::Puck:
    case EspStep::AeroSteep:
    case EspStep::AeroPlunge:
      break;   // con el café o el agua dentro, 2 clics no hacen nada
    default:
      if (isWeighStep(s_.step)) tare();
      break;
  }
}

// ---------------------------------------------------------------------------
// Servicio periódico
// ---------------------------------------------------------------------------
void EspGuide::serviceAero() {
  const uint32_t now = now_;
  // Agua: el cronómetro arranca con el primer agua que sigue subiendo 1 s (un golpe a la AeroPress, que
  // sube y vuelve, no); el inicio es cuando empezó a subir
  if (s_.step == EspStep::AeroWater && s_.aeroStartMs == 0 && host_->msSinceTare() >= 300UL) {
    const float w = host_->net();
    if (w < 1.0f) {
      s_.aeroWaterCandMs = 0;
    } else if (s_.aeroWaterCandMs == 0) {
      s_.aeroWaterCandMs = now;
      s_.aeroWaterCandW  = w;
    } else if ((now - s_.aeroWaterCandMs) >= 1000UL && w >= 3.0f && w >= s_.aeroWaterCandW + 1.0f) {
      s_.aeroStartMs = s_.aeroWaterCandMs - 300UL;   // ~1 g antes de que se notara
    } else if ((now - s_.aeroWaterCandMs) >= 2500UL && w < s_.aeroWaterCandW + 1.0f) {
      s_.aeroWaterCandMs = 0;   // no sube: era un golpe o algo apoyado; si sigue, se vuelve a mirar
    }
  }
  if (s_.step == EspStep::AeroWater && s_.aeroStartMs != 0 && !host_->timerRunning() && s_.aeroWaterG == 0.0f) {
    host_->timerStartAt(s_.aeroStartMs);
    host_->changed();
    host_->log("[AERO] Cronometro en marcha (primer agua).");
  }
  // Infusión: aviso al llegar al tiempo de la receta
  if (s_.step == EspStep::AeroSteep && !s_.aeroSteepAlerted &&
      aeroElapsedMs(now) >= static_cast<uint32_t>(recipe_.aeroSteepSec) * 1000UL) {
    s_.aeroSteepAlerted = true;
    host_->flash();
    host_->changed();
    host_->log("[AERO] Fin de la infusion: a prensar.");
  }
  // Bebida: la taza sola con el café (sin la AeroPress encima). Bebida = bruto - taza vacía.
  if (s_.step == EspStep::AeroYield && !s_.aeroYieldMeasured && s_.aeroStartMs != 0) {
    const float water = s_.aeroWaterG;
    const float bev   = host_->raw() - s_.aeroCupRaw;
    const bool sane   = water > 20.0f && bev > 0.4f * water && bev <= water + 2.0f;
    if (!sane || fabsf(bev - s_.aeroYieldCand) > 0.3f) {
      s_.aeroYieldCand    = bev;
      s_.aeroYieldSinceMs = 0;
    } else if (s_.aeroYieldSinceMs == 0) {
      s_.aeroYieldSinceMs = now;
    } else if ((uint32_t)(now - s_.aeroYieldSinceMs) >= 1500UL) {
      s_.aeroYieldG        = bev;
      s_.aeroYieldMeasured = true;
      if (s_.aeroPourId != 0 && host_->persist()) host_->aeroBeverage(s_.aeroPourId, bev, water, aeroDoseNow());
      logf("[AERO] Bebida: %.1f g (agua %.1f g).", bev, water);
      host_->changed();
    }
  }
}

void EspGuide::service(uint32_t nowMs) {
  now_ = nowMs;
  const float raw = host_->raw();
  if (s_.pending) {
    const bool settled = (uint32_t)(nowMs - s_.pendingSinceMs) >= SAVE_SETTLE_MS;
    const bool still   = host_->stableForMs() >= SAVE_STILL_MS;
    if (!isWeighStep(s_.step)) s_.pending = false;
    else if (settled && still) advanceFromWeigh();
  }
  // Aviso de vaso o dosis: si el peso cambia, se vuelve a comprobar desde cero
  if (s_.warn && fabsf(raw - s_.warnRaw) > 1.0f) {
    s_.warn    = 0;
    s_.warnAck = false;
    host_->changed();
  }
  // Lo de antes (dosificador o taza) ya se quitó
  if (s_.needsClear &&
      (s_.step == EspStep::GrinderCup || s_.step == EspStep::AeroBrewer || s_.step == EspStep::AeroCup)) {
    if (raw > s_.maxRaw) s_.maxRaw = raw;
    const bool knownGrinderAlone = s_.step == EspStep::GrinderCup && s_.knownGrinder > 0.0f &&
                                   fabsf(raw - s_.emptyRaw - s_.knownGrinder) <= VESSEL_TOL_G;
    if ((raw - s_.emptyRaw) < 3.0f || (s_.maxRaw - raw) >= s_.leftover - 3.0f || knownGrinderAlone) {
      s_.needsClear = false;
      host_->changed();
    }
  }
  if (s_.notice && (int32_t)(nowMs - s_.noticeUntilMs) >= 0) {
    s_.notice = 0;
    host_->changed();
  }
  if (recipe_.aero) serviceAero();
}

// Vuelta a Receta sin tocar la tara (al cambiar de modo)
void EspGuide::reset() {
  clearDose();
  s_.pending = false;
  s_.step    = EspStep::Recipe;
}

}  // namespace core
