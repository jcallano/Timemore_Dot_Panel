/*
 * Timemore Dot Panel — firmware de la placa de 7" (Waveshare ESP32-S3-Touch-LCD-7B)
 *
 * Interfaz con LVGL 8.4 + puente BLE (ble_bridge.cpp, portado del puente validado).
 *
 * Modos (MENU):
 *  - ESPRESSO:  dosis, ratio y objetivo. Timer automatico con la primera gota
 *               y parada cuando cesa el caudal. Aviso con marco de color
 *               anticipado segun el caudal. Puente BooKoo apagado.
 *  - POUR OVER: dosis, ratio (agua total), bloom (agua y tiempo, con cuenta
 *               atras). Puente apagado.
 *  - WENDOUGEE: el panel se anuncia como bascula BooKoo ("BOOKOO_SC_U XXXXXX")
 *               y reenvia la Dot a la maquina; el panel muestra peso, caudal y
 *               ratio. El timer sigue al de la maquina si esta lo maneja.
 * AJUSTES: pantalla (brillo, diseno A/B, depuracion), bascula (liberar,
 * reconectar, olvidar), timer (inicio y parada automaticos), actualizacion.
 *
 * Reglas de rendimiento (SPEC 3.5): dibujo en SRAM interna, numeros por
 * digitos, grafica en lv_canvas incremental de tamano fijo, avisos con marco.
 *
 * Serie (921600): d/D captura del framebuffer (tools/fbdump.ps1); por WiFi, P
 * (tools/captura.ps1); S datos
 * simulados on/off, y los comandos del puente: ? l t r s p.
 */

#include "lvgl_port.h"
#include "io_extension.h"
#include "rgb_lcd_port.h"
#include "ble_bridge.h"
#include "copro_link.h"
#include "panel_console.h"
#include "panel_wifi_ota.h"
#include "ui_types.h"
// Núcleo común con el OLED (Timemore_Dot_Core): copia en src/core, se trae con tools/sync_core.ps1
#include "src/core/selftest.h"
#include "src/core/pour_guide.h"
#include "src/core/esp_guide.h"
#include "src/core/temperature.h"
#include "src/core/power.h"
#include "src/shared/ble_ota.h"
#include "esp_attr.h"
#include <Preferences.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_timer.h"
#include "esp_cache.h"

#define FW_VERSION "0.1.0"
// Marca de este firmware: la actualización por BLE solo acepta imágenes que la lleven (no la del coprocesador)
extern "C" const char FW_TAG[] = "@@DOTFW=PANEL@@";

LV_FONT_DECLARE(font_bebas_320);  // 0-9 . : - espacio; linea 230 px
LV_FONT_DECLARE(font_bebas_200);  // 0-9 . : - espacio; linea 144 px
LV_FONT_DECLARE(font_bebas_96);   // Latin-1; linea ~103 px
LV_FONT_DECLARE(font_bebas_56);   // Latin-1; linea ~60 px

extern volatile uint32_t g_refr_count, g_refr_ms_sum, g_refr_ms_max, g_refr_px_sum,
                         g_wait_us_sum, g_bmp_us_sum;
extern volatile int64_t g_lat_t0;
extern volatile uint32_t g_lat_us_sum, g_lat_us_max, g_lat_n;

// ================================================================ colores y geometria
#define C_BLACK   0x000000
#define C_WHITE   0xFFFFFF
#define C_CYAN    0x00E5FF
#define C_ORANGE  0xFF8C00
#define C_AMBER   0xFFA000
#define C_GREEN   0x00C853
#define C_RED     0xFF1744
#define C_YELLOW  0xFFFF00
#define C_BTN     0x1E3A8A
#define C_BTN_ON  0x00703C
#define C_GRID    0x303030
#define C_FRAME   0x606060

static const int SCR_W = 1024, SCR_H = 600;
static const int BORDER = 14;
static const int CV_X = 20, CV_W = 720;
static const int CV_H_A = 288, CV_H_B = 194;
static const int CV_Y_A = 298, CV_Y_B = 392;
static const int N_PTS = 250;

// ================================================================ configuracion (NVS)
enum Mode : uint8_t { M_ESP = 0, M_POUR = 1, M_WEN = 2, M_AERO = 3 };
static constexpr uint8_t N_MODES = 4;
static const char *MODE_NAME[] = {"ESPRESSO", "POUR OVER", "WENDOUGEE", "AEROPRESS"};

struct Cfg {
  uint8_t version;
  uint8_t mode;
  float esp_dose, esp_ratio;
  float pour_dose, pour_ratio, pour_bloom_g;
  float pour_bloom_s;
  float wen_dose, wen_ratio;
  uint8_t bright, layout, debug, auto_start, auto_stop;
  uint8_t volume;   // zumbador del coprocesador, 0-100 % (versión 2)
  // AeroPress guiada (versión 3). aero_inv: 0 estándar, 1 invertida (float para editarla como los demás campos)
  float aero_dose, aero_ratio, aero_steep_s, aero_inv;
};
// Versión 1: sin volume. Cabe en el mismo tamaño (el byte de relleno), así que se distingue por la versión.
// Versiones 1 y 2: 44 bytes, sin la AeroPress (se añade con sus valores de fábrica).
static const uint8_t CFG_VERSION = 3;
static constexpr size_t CFG_V2_SIZE = 44;
static_assert(offsetof(Cfg, aero_dose) == CFG_V2_SIZE, "la AeroPress va tras los campos de la versión 2");
static const uint8_t VOLUME_DEFAULT = 60;
static Cfg cfg;
static bool cfg_dirty = false;
static Preferences prefs;

static void cfg_aero_defaults(Cfg &c) { c.aero_dose = 15.0f; c.aero_ratio = 15.0f; c.aero_steep_s = 120.0f; c.aero_inv = 0.0f; }
static void cfg_defaults() {
  cfg = Cfg{CFG_VERSION, M_ESP, 18.0f, 2.0f, 15.0f, 16.0f, 30.0f, 30.0f, 18.0f, 2.0f,
            100, 0, 1, 1, 1, VOLUME_DEFAULT};
  cfg_aero_defaults(cfg);
}
static void cfg_load() {
  cfg_defaults();
  prefs.begin("panel", true);
  Cfg tmp;
  size_t n = prefs.getBytes("cfg", &tmp, sizeof(tmp));
  prefs.end();
  if (n == CFG_V2_SIZE && (tmp.version == 1 || tmp.version == 2) && tmp.mode <= M_WEN) {
    if (tmp.version == 1) tmp.volume = VOLUME_DEFAULT;
    tmp.version = CFG_VERSION;
    cfg_aero_defaults(tmp);
    cfg = tmp;
    cfg_dirty = true;
  } else if (n == sizeof(tmp) && tmp.version == CFG_VERSION && tmp.mode < N_MODES) {
    cfg = tmp;
  }
  if (cfg.volume > 100) cfg.volume = VOLUME_DEFAULT;
  if (!(cfg.aero_dose >= 5 && cfg.aero_dose <= 30 && cfg.aero_ratio >= 5 && cfg.aero_ratio <= 20 &&
        cfg.aero_steep_s >= 10 && cfg.aero_steep_s <= 600 && (cfg.aero_inv == 0 || cfg.aero_inv == 1)))
    cfg_aero_defaults(cfg);
}
// Escritura en flash solo al salir de una pantalla de ajustes y si hubo cambios.
static void cfg_save() {
  if (!cfg_dirty) return;
  cfg_dirty = false;
  prefs.begin("panel", false);
  prefs.putBytes("cfg", &cfg, sizeof(cfg));
  prefs.end();
  Con.println("[CFG] ajustes guardados");
}

static float mode_dose() {
  switch (cfg.mode) {
    case M_ESP: return cfg.esp_dose;   case M_POUR: return cfg.pour_dose;
    case M_AERO: return cfg.aero_dose; default: return cfg.wen_dose;
  }
}
static float mode_ratio() {
  switch (cfg.mode) {
    case M_ESP: return cfg.esp_ratio;   case M_POUR: return cfg.pour_ratio;
    case M_AERO: return cfg.aero_ratio; default: return cfg.wen_ratio;
  }
}
// Espresso y AeroPress: guiados por core::EspGuide; pour-over por core::PourGuide; Wendougee, sin guía
static bool esp_mode() { return cfg.mode == M_ESP || cfg.mode == M_AERO; }
static float mode_target(){ return mode_dose() * mode_ratio(); }

// ================================================================ estado de la preparacion
enum TState : uint8_t { T_ZERO, T_RUN, T_STOP };
static TState t_state = T_ZERO;
static uint32_t t_start_ms = 0, t_acc_ms = 0;
static bool armed = true;                    // listo para el inicio automatico
static uint32_t low_flow_since = 0;          // para la parada automatica
static float cur_w = 0, cur_flow = 0;
static bool have_weight = false;
static uint32_t sample_count = 0;            // muestras desde que arranco el timer
static bool g_sim = false;                   // datos simulados (comando 'S')
// Báscula simulada a mano (órdenes serie =<g> peso, +<g> vertido, *<g/s> caudal; =-1 la apaga), como en el OLED
static bool g_msim = false;
static float g_msim_w = 0.0f, g_msim_target = 0.0f, g_msim_rate = 4.0f;

static uint32_t timer_ms() { return t_acc_ms + (t_state == T_RUN ? millis() - t_start_ms : 0); }

// ================================================================ objetos UI
static lv_obj_t *scr_main, *scr_menu, *scr_settings, *scr_recipe, *scr_display, *scr_scale,
                *scr_timer, *scr_update, *scr_sound;
static lv_obj_t *cap_w, *cap_t, *cap_r;
static lv_obj_t *lbl_flow, *lbl_temp, *lbl_tgt;
static lv_obj_t *lbl_dot, *lbl_app, *lbl_dbg, *lbl_timer_btn;
static lv_obj_t *lbl_guide, *lbl_btn0, *lbl_btn2;   // pour-over guiado: lista de pasos; botones TARA y RECETA / ATRÁS
// La lista de pasos: lbl_guide es el fondo negro que tapa la gráfica, con una etiqueta por línea
static constexpr int GUIDE_LINES = 4, GUIDE_LINE_LEN = 100;
static lv_obj_t *guide_ln[GUIDE_LINES];
static char pc_gl[GUIDE_LINES][GUIDE_LINE_LEN];
static lv_obj_t *canvas;
static lv_obj_t *frame[4];
static lv_color_t *cbuf;
static int cv_h = CV_H_A;
static char cache_f[24], cache_T[24], cache_tgt[24], cache_dot[8], cache_app[8];
static char cache_temp[24];   // la temperatura de la PT100 (coprocesador)
static uint32_t cur_temp_col = 0;
static uint32_t cur_alert = C_BLACK, cur_dot_col = 0, cur_app_col = 0;
// Baterías (Bebas 56, ~6 mm; ocultas sin lectura):
//  - la del panel (18650, la mide el coprocesador): icono de pila + %, arriba a la derecha (diseño A) o en la
//    fila de estado (diseño B);
//  - la de la Dot (su aviso de cada ~30 s): % justo detrás de "DOT".
static lv_obj_t *lbl_bat, *lbl_dotbat, *bat_icon, *bat_body, *bat_nub, *bat_fill;
static char cache_bat[8], cache_dotbat[8];
static uint32_t cur_bat_col = 0, cur_dotbat_col = 0;
static int cur_fill_w = -1;
static core::Battery g_bat;
static bool g_bat_low_warned = false;
static constexpr uint8_t BAT_LOW_PCT = 10, BAT_LOW_REARM_PCT = 15, BAT_WARN_PCT = 25;
static constexpr int BAT_W = 102;   // "100%" en Bebas 56: 3 × 22,4 + 33 px
// Icono de pila: cuerpo con borde de 2 px, borne a la derecha y relleno proporcional al %
static constexpr int BI_W = 34, BI_H = 20, BI_NUB_W = 3, BI_NUB_H = 8, BI_IN = 4;
// La tinta de las mayúsculas de Bebas 56 va de y+12 a y+51 (línea 62, base 11, altura 39)
static constexpr int CAP56_TOP = 12, CAP56_H = 39;

static Seg seg_w, seg_t, seg_r;   // tipo en ui_types.h
static Seg seg_f;                  // caudal (flow_show)
static lv_obj_t *lbl_fu;           // su unidad " G/S"
static bool g_flow_num = false;    // la fila del caudal muestra el número (seg_f) y no lbl_flow
static int flow_x = 14, flow_y = 206, flow_w = 338;

// ================================================================ utilidades de texto
static bool set_text(lv_obj_t *l, char *cache, size_t n, const char *txt) {
  if (strncmp(cache, txt, n) == 0) return false;
  strncpy(cache, txt, n - 1);
  cache[n - 1] = 0;
  lv_label_set_text(l, txt);
  return true;
}

// ---- Digitos pre-renderizados -------------------------------------------------
// Al arrancar se dibuja cada caracter de DIG_CHARS una sola vez (blanco sobre
// negro, con su suavizado) en imagenes RGB565 en PSRAM. Las celdas de los
// numeros son lv_img: cambiar un digito es copiar un bloque de pixeles en vez de
// rasterizar un glifo de 200-320 px. Mismo aspecto que la etiqueta: misma
// fuente, misma altura de linea y mismo avance horizontal.
static DigSet dig200, dig320, dig96;   // dig96: el caudal, en cian
// crop: recortar las imágenes a las filas con tinta de DIG_CHARS (d->top = primera fila). Hace falta en el caudal:
// su altura de línea (107 px) pisaría con fondo negro los dígitos del peso y la gráfica.
static void dig_build(DigSet *d, const lv_font_t *f, uint32_t color, bool crop) {
  d->font = f;
  const int lh = lv_font_get_line_height(f);
  int y0 = 0, y1 = lh;   // filas que se guardan [y0, y1)
  if (crop) {
    y0 = lh; y1 = 0;
    for (int i = 0; i < DIG_N; i++) {
      lv_font_glyph_dsc_t g;
      if (!lv_font_get_glyph_dsc(f, &g, (uint8_t)DIG_CHARS[i], 0) || !g.box_h) continue;
      const int top = lh - f->base_line - (g.box_h + g.ofs_y);
      y0 = min(y0, top); y1 = max(y1, top + (int)g.box_h);
    }
    y0 = max(0, y0 - 1); y1 = min(lh, y1 + 1);   // 1 px de margen para el suavizado
    if (y1 <= y0) { y0 = 0; y1 = lh; }
  }
  d->top = y0;
  const int h = y1 - y0;
  lv_obj_t *cv = lv_canvas_create(lv_scr_act());
  lv_draw_label_dsc_t ld;
  lv_draw_label_dsc_init(&ld);
  ld.font = f;
  ld.color = lv_color_hex(color);
  for (int i = 0; i < DIG_N; i++) {
    char ch = DIG_CHARS[i];
    int w = lv_font_get_glyph_width(f, (uint8_t)ch, 0);
    if (w < 1) w = 1;
    size_t sz = (size_t)w * h * sizeof(lv_color_t);
    uint8_t *buf = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM);
    lv_canvas_set_buffer(cv, buf, w, h, LV_IMG_CF_TRUE_COLOR);
    lv_canvas_fill_bg(cv, lv_color_hex(C_BLACK), LV_OPA_COVER);
    char t[2] = {ch, 0};
    lv_canvas_draw_text(cv, 0, -y0, w + 4, &ld, t);   // solo cae en el lienzo la franja [y0, y1)
    lv_img_dsc_t *im = &d->img[i];
    memset(im, 0, sizeof(*im));
    im->header.always_zero = 0;
    im->header.cf = LV_IMG_CF_TRUE_COLOR;
    im->header.w = w;
    im->header.h = h;
    im->data_size = sz;
    im->data = buf;
  }
  lv_obj_del(cv);
}
static int dig_top(const lv_font_t *f) {
  return ((f == &font_bebas_320) ? &dig320 : (f == &font_bebas_96) ? &dig96 : &dig200)->top;
}
static const lv_img_dsc_t *dig_img(const lv_font_t *f, char ch) {
  DigSet *d = (f == &font_bebas_320) ? &dig320 : (f == &font_bebas_96) ? &dig96 : &dig200;
  const char *p = strchr(DIG_CHARS, ch);
  return &d->img[p ? (p - DIG_CHARS) : 12];   // desconocido -> '-'
}

static void seg_create(Seg *s, lv_obj_t *parent) {
  for (int i = 0; i < SEG_MAX; i++) {
    lv_obj_t *c = lv_img_create(parent);
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
    s->cell[i] = c;
  }
  s->txt[0] = 0;
  s->font = &font_bebas_200;
}
static inline bool is_dig(char c) { return c >= '0' && c <= '9'; }
static void seg_layout(Seg *s, const char *txt) {
  int n = strlen(txt);
  if (n > SEG_MAX) n = SEG_MAX;
  int total = 0;
  for (int i = 0; i < n; i++) total += lv_font_get_glyph_width(s->font, (uint8_t)txt[i], 0);
  int x = s->x + (s->w - total) / 2;
  for (int i = 0; i < SEG_MAX; i++) {
    lv_obj_t *c = s->cell[i];
    if (i < n) {
      lv_img_set_src(c, dig_img(s->font, txt[i]));
      lv_obj_set_pos(c, x, s->y + dig_top(s->font));   // imágenes recortadas: bajan lo recortado
      lv_obj_clear_flag(c, LV_OBJ_FLAG_HIDDEN);
      x += lv_font_get_glyph_width(s->font, (uint8_t)txt[i], 0);
    } else {
      lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    }
  }
  memcpy(s->txt, txt, n);
  s->txt[n] = 0;
}
static bool g_w_changed = false;   // el peso grande cambió (para medir la latencia solo entonces)
static bool seg_set(Seg *s, const char *txt) {
  int n = strlen(txt);
  if (n > SEG_MAX) n = SEG_MAX;
  if ((int)strlen(s->txt) == n && strncmp(s->txt, txt, n) == 0) return false;
  bool same = ((int)strlen(s->txt) == n);
  for (int i = 0; same && i < n; i++)
    if (is_dig(s->txt[i]) != is_dig(txt[i]) || (!is_dig(txt[i]) && s->txt[i] != txt[i])) same = false;
  if (s == &seg_w) g_w_changed = true;
  if (!same) { seg_layout(s, txt); return true; }
  for (int i = 0; i < n; i++)
    if (s->txt[i] != txt[i]) {
      lv_img_set_src(s->cell[i], dig_img(s->font, txt[i]));
      s->txt[i] = txt[i];
    }
  return true;
}
static void seg_place(Seg *s, const lv_font_t *f, int x, int y, int w) {
  s->font = f; s->x = x; s->y = y; s->w = w;
  char t[SEG_MAX + 1];
  strcpy(t, s->txt);
  seg_layout(s, t);
}

// ---- Fila del caudal -----------------------------------------------------------
// El caudal ("12.3 G/S") va por dígitos, como el peso: el número en seg_f y la unidad fija en lbl_fu. Con una
// etiqueta, cada cambio redibujaba su caja entera más el margen de LVGL (383 x 169 = 65 kpx, 1 de cada 3
// muestras): eran los picos de latencia de la pantalla. Así solo se repintan los dígitos que cambian (~5 kpx
// cada uno). Los otros textos de esa fila ("BL 59:59" en el resumen del pour-over) siguen en lbl_flow.
static const char *FLOW_UNIT = " G/S";
static void flow_num(const char *b) {
  if (!g_flow_num) {
    g_flow_num = true;
    lv_obj_add_flag(lbl_flow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lbl_fu, LV_OBJ_FLAG_HIDDEN);
    seg_f.txt[0] = 0; seg_f.x = INT32_MIN;
    cache_f[0] = 0;
  }
  int dw = 0;
  for (const char *p = b; *p; p++) dw += lv_font_get_glyph_width(&font_bebas_96, (uint8_t)*p, 0);
  const int uw = lv_txt_get_width(FLOW_UNIT, strlen(FLOW_UNIT), &font_bebas_96, 0, LV_TEXT_FLAG_NONE);
  const int x = flow_x + (flow_w - dw - uw) / 2;   // número y unidad, centrados juntos en la columna
  if (x != seg_f.x || seg_f.y != flow_y) {         // cambia el ancho: recolocar (si no, solo los dígitos)
    seg_f.x = x; seg_f.y = flow_y; seg_f.w = dw;
    seg_layout(&seg_f, b);
    lv_obj_set_pos(lbl_fu, x + dw, flow_y);
  } else {
    seg_set(&seg_f, b);
  }
}
static void flow_show(float flow) {
  char b[12];
  snprintf(b, sizeof(b), "%.1f", flow);
  flow_num(b);
}
static void flow_text(const char *t) {   // un texto que no es el caudal
  if (g_flow_num) {
    g_flow_num = false;
    for (int i = 0; i < SEG_MAX; i++) lv_obj_add_flag(seg_f.cell[i], LV_OBJ_FLAG_HIDDEN);
    seg_f.txt[0] = 0;
    lv_obj_add_flag(lbl_fu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lbl_flow, LV_OBJ_FLAG_HIDDEN);
    cache_f[0] = 0;
  }
  set_text(lbl_flow, cache_f, sizeof(cache_f), t);
}
static void flow_place(int x, int y, int w) {   // en apply_layout
  place(lbl_flow, &font_bebas_96, x, y, w);
  flow_x = x; flow_y = y; flow_w = w;
  if (g_flow_num) {
    char t[SEG_MAX + 1];
    strcpy(t, seg_f.txt);
    seg_f.x = INT32_MIN;
    flow_num(t);
  }
}

static void set_alert(uint32_t c) {
  if (c == cur_alert) return;
  cur_alert = c;
  for (int i = 0; i < 4; i++) lv_obj_set_style_bg_color(frame[i], lv_color_hex(c), 0);
}

static void set_brightness(uint8_t pct) { IO_EXTENSION_Pwm_Output(100 - pct); }

// ================================================================ grafica (canvas)
static int16_t hist[3][N_PTS];   // 0 = temperatura (sin sonda: -1), 1 = caudal, 2 = peso
static int hist_n = 0;
static int decim = 1;            // 1 punto cada 'decim' muestras pares (5 Hz / decim)
static const uint32_t SER_COLOR[3] = {C_ORANGE, C_CYAN, C_WHITE};

static inline int pt_x(int i) { return 2 + (i * (CV_W - 5)) / (N_PTS - 1); }
static inline int pt_y(int v) {
  if (v < 0) v = 0;
  if (v > 1000) v = 1000;
  return 2 + (cv_h - 5) - (v * (cv_h - 5)) / 1000;
}
static inline void put_px(int x, int y, lv_color_t c) {
  if (x < 0 || y < 0 || x >= CV_W || y >= cv_h) return;
  cbuf[y * CV_W + x] = c;
}
static inline void brush(int x, int y, lv_color_t c) {
  for (int dy = -1; dy <= 2; dy++)
    for (int dx = -1; dx <= 2; dx++) put_px(x + dx, y + dy, c);
}
static void draw_seg(int x0, int y0, int x1, int y1, lv_color_t c) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    brush(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}
static void draw_grid() {
  lv_color_t bg = lv_color_hex(C_BLACK), g = lv_color_hex(C_GRID), fr = lv_color_hex(C_FRAME);
  for (int i = 0; i < CV_W * cv_h; i++) cbuf[i] = bg;
  for (int k = 1; k < 5; k++) { int y = (k * cv_h) / 5; for (int x = 0; x < CV_W; x++) cbuf[y * CV_W + x] = g; }
  for (int k = 1; k < 10; k++) { int x = (k * CV_W) / 10; for (int y = 0; y < cv_h; y++) cbuf[y * CV_W + x] = g; }
  for (int x = 0; x < CV_W; x++) {
    cbuf[x] = cbuf[CV_W + x] = fr;
    cbuf[(cv_h - 1) * CV_W + x] = cbuf[(cv_h - 2) * CV_W + x] = fr;
  }
  for (int y = 0; y < cv_h; y++) {
    cbuf[y * CV_W] = cbuf[y * CV_W + 1] = fr;
    cbuf[y * CV_W + CV_W - 1] = cbuf[y * CV_W + CV_W - 2] = fr;
  }
}
static void draw_point(int i, lv_area_t *box) {
  int x1 = pt_x(i), x0 = i > 0 ? pt_x(i - 1) : x1;
  int ymin = cv_h, ymax = 0;
  for (int s = 0; s < 3; s++) {
    if (hist[s][i] < 0 || (i > 0 && hist[s][i - 1] < 0)) continue;   // serie sin datos
    int y1 = pt_y(hist[s][i]), y0 = i > 0 ? pt_y(hist[s][i - 1]) : y1;
    draw_seg(x0, y0, x1, y1, lv_color_hex(SER_COLOR[s]));
    ymin = min(ymin, min(y0, y1));
    ymax = max(ymax, max(y0, y1));
  }
  if (ymin > ymax) { ymin = 0; ymax = 0; }
  box->x1 = x0 - 1; box->x2 = x1 + 2;
  box->y1 = ymin - 1; box->y2 = ymax + 2;
}
static void redraw_chart() {
  lv_area_t b;
  draw_grid();
  for (int i = 0; i < hist_n; i++) draw_point(i, &b);
  lv_obj_invalidate(canvas);
}
static void chart_clear() { hist_n = 0; decim = 1; redraw_chart(); }
static void chart_add(int16_t T, int16_t f, int16_t w) {
  if (hist_n >= N_PTS) {
    // Lleno: se comprime a la mitad (cada punto representa el doble de tiempo)
    for (int i = 0; i < N_PTS / 2; i++)
      for (int s = 0; s < 3; s++) hist[s][i] = hist[s][2 * i];
    hist_n = N_PTS / 2;
    decim *= 2;
    redraw_chart();
  }
  int i = hist_n++;
  hist[0][i] = T; hist[1][i] = f; hist[2][i] = w;
  lv_area_t b;
  draw_point(i, &b);
  lv_area_t a;
  a.x1 = canvas->coords.x1 + b.x1; a.x2 = canvas->coords.x1 + b.x2;
  a.y1 = canvas->coords.y1 + b.y1; a.y2 = canvas->coords.y1 + b.y2;
  lv_obj_invalidate_area(canvas, &a);
}

// ================================================================ timer
static void timer_btn_text() {
  if (cfg.mode == M_POUR || esp_mode()) return;   // modos guiados: el botón lo escribe la guía
  lv_label_set_text(lbl_timer_btn, t_state == T_ZERO ? "INICIO" : t_state == T_RUN ? "PARAR" : "CERO");
}
static void timer_start() {
  if (t_state == T_RUN) return;
  if (t_state == T_ZERO) { chart_clear(); sample_count = 0; }
  t_start_ms = millis();
  t_state = T_RUN;
  low_flow_since = 0;
  armed = false;
  timer_btn_text();
  Con.println("[UI] timer: inicio");
}
static void timer_stop() {
  if (t_state != T_RUN) return;
  t_acc_ms += millis() - t_start_ms;
  t_state = T_STOP;
  timer_btn_text();
  Con.printf("[UI] timer: parada a %.1f s, %.1f g\n", t_acc_ms / 1000.0f, cur_w);
}
static void timer_reset() {
  t_state = T_ZERO;
  t_acc_ms = 0;
  armed = true;
  chart_clear();
  sample_count = 0;
  timer_btn_text();
}

// ================================================================ pour-over guiado (núcleo común)
// La guía es core::PourGuide, la misma que el OLED (src/core/pour_guide.*): vaso, granos, server, V60, café
// molido, bloom, vertidos, drawdown, yield y resumen, con la tara en capas, los toques de la tetera y los
// puntos de no retorno. El panel es su anfitrión: le da el peso de la Dot (con una tara propia para las
// capas), el cronómetro y la gráfica, y dibuja su estado. Los botones: TARA, SIGUE > (girar adelante),
// < ATRÁS (girar atrás; en la receta, RECETA) y MENÚ. Sin encoders todavía (van al coprocesador).
static core::PourGuide pourGuide;
static float g_raw = 0.0f, g_tare = 0.0f;   // peso de la Dot y tara de la guía (la Dot no se tara)
static bool g_pour_dirty = true;            // hay que redibujar los textos del paso
static uint16_t g_pour_next_id = 1;         // sin historial en el panel aún: números solo en RAM
static uint32_t g_tare_confirm_ms = 0;      // TARA en los vertidos: "¿reiniciar?" pendiente

class PanelPourHost : public core::PourGuideHost {
 public:
  float raw() override { return g_raw; }
  float net() override { return g_raw - g_tare; }
  float tareOffset() override { return g_tare; }
  void setTare(float o) override { g_tare = o; g_pour_dirty = true; }
  void stepChanged() override { g_pour_dirty = true; }
  void changed() override { g_pour_dirty = true; }
  void flash() override { copro_beep(copro::BEEP_STEP); }   // el aviso de la guía: dos pitidos
  void activity() override {}
  void log(const char *line) override { Con.println(line); }
  bool persist() override { return false; }   // el historial irá al coprocesador
  void timerReset() override { t_state = T_ZERO; t_acc_ms = 0; }
  void resetRecording() override { chart_clear(); sample_count = 0; }
  void timerStartAt(uint32_t s) override { t_start_ms = s; t_acc_ms = 0; t_state = T_RUN; }
  uint32_t timerStopAt(uint32_t now, uint32_t s) override {
    if (t_state == T_RUN) { t_acc_ms = now - s; t_state = T_STOP; }
    return t_acc_ms;
  }
  uint32_t timerElapsed(uint32_t now) override { return t_acc_ms + (t_state == T_RUN ? now - t_start_ms : 0); }
  bool timerRunning() override { return t_state == T_RUN; }
  void traceBegin() override {}
  void traceStop() override {}
  void traceSave(uint16_t) override {}
  void traceEvent(core::PourTrace, uint8_t, float) override {}
  uint16_t savePour(const core::PourSave &s) override {
    Con.printf("[POUR] Guardado #%u (solo RAM): agua %.1f g, %.1f s, %u vertidos, pico %.1f g/s\n",
                  g_pour_next_id, s.water, s.totalMs / 1000.0f, s.pulses, s.peakGps);
    return g_pour_next_id++;
  }
  void pourBeverage(uint16_t id, float bev, float water, float) override {
    Con.printf("[POUR] #%u: bebida %.1f g (agua %.1f g)\n", id, bev, water);
  }
  bool r2Paired() override { return false; }
};
static PanelPourHost panelPourHost;

static void pour_sync_recipe() {
  core::PourRecipe r;
  r.dose        = cfg.pour_dose;
  r.ratio       = cfg.pour_ratio;
  r.bloomFactor = cfg.pour_dose > 0.1f ? cfg.pour_bloom_g / cfg.pour_dose : 2.0f;
  pourGuide.setRecipe(r);
}

static const char *pour_step_name(core::GuideStep s) {
  switch (s) {
    case core::GuideStep::Ready:    return "POUR OVER";
    case core::GuideStep::Cup:      return "VASO";
    case core::GuideStep::Beans:    return "GRANOS";
    case core::GuideStep::Server:   return "SERVER";
    case core::GuideStep::Dripper:  return "V60";
    case core::GuideStep::Ground:   return "CAFE MOLIDO";   // sin tilde: la tilde sube bajo el marco
    case core::GuideStep::Bloom:    return "BLOOM";
    case core::GuideStep::Brew:     return "VERTIDOS";
    case core::GuideStep::Drawdown: return "DRAWDOWN";
    case core::GuideStep::Yield:    return "YIELD";
    case core::GuideStep::Summary:  return "RESUMEN";
  }
  return "";
}

static void fmt_ms(uint32_t ms, char *out, size_t n) {
  const uint32_t s = ms / 1000;
  snprintf(out, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

// Peso que se ve en grande: el neto; en Yield, con el V60 fuera, la bebida (bruto - server)
static float pour_shown_weight() {
  const core::PourGuideState &s = pourGuide.state();
  if (s.step == core::GuideStep::Summary) return s.yieldMeasured ? s.yieldGrams : s.waterTotalG;
  if (s.step == core::GuideStep::Yield && s.yieldMeasured) return s.yieldGrams;
  if (s.step == core::GuideStep::Yield && pourGuide.v60Removed()) return g_raw - s.serverRaw;
  return g_raw - g_tare;
}

// Fase de la guía: pesar (la gráfica está vacía: en su sitio va la lista de pasos) o preparar (la gráfica)
static bool pour_weigh_phase(core::GuideStep st) {
  return st == core::GuideStep::Ready || core::PourGuide::isWeighStep(st);
}

// Aviso corto del núcleo (2,5 s), para la fila de abajo durante la preparación
static const char *pour_notice_short(uint8_t n) {
  switch (n) {
    case core::GUIDE_NOTICE_COFFEE_KEPT:  return "NO TARA";
    case core::GUIDE_NOTICE_MISSING:      return "FALTA";
    case core::GUIDE_NOTICE_REMOVE_CUP:   return "VASO";
    default:                              return "NO VUELVE";
  }
}

// Lista de los pasos de pesar: lo pesado en verde, el paso actual en blanco y el aviso en rojo
// g: GUIDE_LINES líneas seguidas de GUIDE_LINE_LEN bytes (puntero plano: el IDE de Arduino declara las funciones antes que las constantes)
static void pour_checklist(char *gbuf) {
  char (*g)[GUIDE_LINE_LEN] = reinterpret_cast<char (*)[GUIDE_LINE_LEN]>(gbuf);
  const core::PourGuideState &s = pourGuide.state();
  const core::GuideStep st = s.step;
  char done[2][96] = {"", ""};
  int line = 0;
  // Lo ya pesado, de dos en dos por línea
  struct Item { core::GuideStep step; const char *name; float g; };
  const Item items[] = {{core::GuideStep::Cup, "VASO", s.cupG},
                        {core::GuideStep::Beans, "GRANOS", s.beansG},
                        {core::GuideStep::Server, "SERVER", s.serverRaw - s.emptyRaw},
                        {core::GuideStep::Dripper, "V60", s.dripperEmptyRaw - s.serverRaw}};
  const uint8_t cur = core::PourGuide::stepNumber(st);
  int k = 0;
  for (const Item &it : items) {
    if (core::PourGuide::stepNumber(it.step) >= cur) break;
    char one[40];
    if (it.g >= 0.95f) snprintf(one, sizeof(one), "%s %.1fG", it.name, it.g);
    else               snprintf(one, sizeof(one), "%s --", it.name);
    line = k / 2;
    if (line < 2) {
      if (done[line][0]) strncat(done[line], "    ", sizeof(done[line]) - strlen(done[line]) - 1);
      strncat(done[line], one, sizeof(done[line]) - strlen(done[line]) - 1);
    }
    k++;
  }

  // El paso actual y lo que hace SIGUE
  char now[96], hint[96];
  hint[0] = 0;
  switch (st) {
    case core::GuideStep::Ready:
      snprintf(now, sizeof(now), "RECETA %.1fG  1:%.1f  >  %.0fG", cfg.pour_dose, cfg.pour_ratio,
               pourGuide.targetWaterGrams());
      snprintf(hint, sizeof(hint), "BLOOM %.0fG  \xC2\xB7  SIGUE > PARA EMPEZAR", pourGuide.bloomTargetGrams());
      break;
    case core::GuideStep::Cup:     snprintf(now, sizeof(now), "> PON EL VASO VAC\xC3\x8DO"); break;
    case core::GuideStep::Beans:   snprintf(now, sizeof(now), "> ECHA LOS GRANOS: %.1fG", cfg.pour_dose); break;
    case core::GuideStep::Server:
      snprintf(now, sizeof(now), s.serverNeedsClear ? "> QUITA EL VASO Y PON EL SERVER" : "> PON EL SERVER VAC\xC3\x8DO");
      break;
    case core::GuideStep::Dripper: snprintf(now, sizeof(now), "> PON EL V60 CON EL FILTRO MOJADO"); break;
    case core::GuideStep::Ground:  snprintf(now, sizeof(now), "> ECHA EL CAF\xC3\x89 MOLIDO"); break;
    default: now[0] = 0; break;
  }
  if (st != core::GuideStep::Ready) {
    if (s.notice) {
      const char *msg = s.notice == core::GUIDE_NOTICE_COFFEE_KEPT ? "CAF\xC3\x89 EN EL V60: NO SE TARA" :
                        s.notice == core::GUIDE_NOTICE_MISSING     ? "FALTA EL OBJETO DEL PASO" :
                        s.notice == core::GUIDE_NOTICE_REMOVE_CUP  ? "QUITA EL VASO" :
                                                                     "CAF\xC3\x89 EN EL FILTRO: NO SE VUELVE";
      snprintf(hint, sizeof(hint), "#FF1744 %s#", msg);
    } else if (s.pending) {
      snprintf(hint, sizeof(hint), "#FFA000 GUARDANDO... (PESO QUIETO)#");
    } else {
      snprintf(hint, sizeof(hint), "#808080 SIGUE > GUARDA EL PESO#");
    }
  }
  // 4 líneas en el diseño A (288 px) y 2 en el B (194 px): lo pesado, el paso y la pista
  const bool small = cfg.layout != 0;
  for (int i = 0; i < GUIDE_LINES; i++) g[i][0] = 0;
  if (st == core::GuideStep::Ready || small) {   // diseño B: solo el paso y la pista (la gráfica es más baja)
    snprintf(g[0], GUIDE_LINE_LEN, "%s", now);
    snprintf(g[1], GUIDE_LINE_LEN, "%s", hint);
  } else {
    if (done[0][0]) snprintf(g[0], GUIDE_LINE_LEN, "#00C853 %s#", done[0]);
    if (done[1][0]) snprintf(g[1], GUIDE_LINE_LEN, "#00C853 %s#", done[1]);
    snprintf(g[2], GUIDE_LINE_LEN, "%s", now);
    snprintf(g[3], GUIDE_LINE_LEN, "%s", hint);
  }
}

// Una etiqueta por línea, del tamaño de su texto: un cambio de paso repinta solo las líneas que cambian.
// Con una sola etiqueta del tamaño de la gráfica, cada cambio repintaba ~300 kpx (~180 ms dibujando sobre la
// imagen que se ve) y la lista parpadeaba, sobre todo al pasar pasos seguidos con el encoder.
static void guide_set(const char *g) {
  for (int i = 0; i < GUIDE_LINES; i++) set_text(guide_ln[i], pc_gl[i], GUIDE_LINE_LEN, g + i * GUIDE_LINE_LEN);
}

// Solo se toca LVGL cuando algo cambia. Cada set_text, cambio de color o mostrar / ocultar invalida su zona
// aunque el valor sea el mismo, y repintar de más (la lista ocupa toda la gráfica) satura la PSRAM y deja sin
// datos al controlador RGB: la imagen tiembla (jitter). Las cachés se vacían al entrar en el modo.
static char pc_cap[40], pc_capt[16], pc_next[16], pc_b0[12], pc_b2[16];
static uint32_t pc_tgt_col = 0xFFFFFFFF;
static void pour_cache_reset() {
  pc_cap[0] = pc_capt[0] = pc_next[0] = pc_b0[0] = pc_b2[0] = 0;
  for (auto &c : pc_gl) { c[0] = '\x01'; c[1] = 0; }   // nunca coincide: las líneas vacías también se vuelven a escribir
  pc_tgt_col = 0xFFFFFFFF;
}
static void show_obj(lv_obj_t *o, bool on) {
  const bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (on && hidden) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else if (!on && !hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// Textos del paso: título, lista de pasos (al pesar), fila de abajo y botones
static void pour_refresh() {
  if (cfg.mode != M_POUR) return;
  g_pour_dirty = false;
  pour_sync_recipe();
  const core::PourGuideState &s = pourGuide.state();
  const core::GuideStep st = s.step;
  const uint32_t now = millis();
  const bool weigh = pour_weigh_phase(st);
  const float target = pourGuide.targetWaterGrams();
  const float net = g_raw - g_tare;
  char cap[40], tgt[32], a[12], b[12];
  tgt[0] = 0;

  if (st == core::GuideStep::Ready)        snprintf(cap, sizeof(cap), "POUR OVER");
  else if (st == core::GuideStep::Summary) snprintf(cap, sizeof(cap), s.yieldMeasured ? "YIELD \xC2\xB7 G" : "AGUA \xC2\xB7 G");
  else snprintf(cap, sizeof(cap), "%u/10 %s", core::PourGuide::stepNumber(st), pour_step_name(st));
  set_text(cap_w, pc_cap, sizeof(pc_cap), cap);
  set_text(cap_t, pc_capt, sizeof(pc_capt), st == core::GuideStep::Summary ? "TOTAL" : "TIEMPO");

  // Al pesar: la lista de pasos tapa la gráfica vacía (y la línea de depuración)
  if (weigh) {
    if (hist_n > 0 && t_state == T_ZERO) chart_clear();   // la curva del café anterior no asoma bajo la lista
    static char g[GUIDE_LINES][GUIDE_LINE_LEN];
    pour_checklist(g[0]);
    guide_set(g[0]);
    show_obj(lbl_guide, true);
    show_obj(lbl_dbg, false);
  } else {
    show_obj(lbl_guide, false);
    show_obj(lbl_dbg, cfg.debug);
  }

  // Fila de abajo: lo que falta del paso
  switch (st) {
    case core::GuideStep::Ready:  snprintf(tgt, sizeof(tgt), "OBJ %.0f", target); break;
    case core::GuideStep::Bloom:
      if (s.brewStartMs == 0) snprintf(tgt, sizeof(tgt), "BLOOM %.0fG", pourGuide.bloomTargetGrams());
      else { fmt_ms(pourGuide.brewElapsedMs(now), a, sizeof(a)); snprintf(tgt, sizeof(tgt), "BL %s", a); }
      break;
    case core::GuideStep::Brew:
      if (target - net > 0.5f) snprintf(tgt, sizeof(tgt), "FALTA %.0f", target - net);
      else                     snprintf(tgt, sizeof(tgt), "OBJ %.0f", target);
      break;
    case core::GuideStep::Drawdown:
      fmt_ms(s.pourEndMs ? pourGuide.brewElapsedMs(now) - s.pourEndMs : 0, a, sizeof(a));
      snprintf(tgt, sizeof(tgt), "DD %s", a);
      break;
    case core::GuideStep::Yield:
      if (s.yieldMeasured) snprintf(tgt, sizeof(tgt), "YIELD %.0f", s.yieldGrams);
      else                 snprintf(tgt, sizeof(tgt), "SACA V60");
      break;
    case core::GuideStep::Summary:
      fmt_ms(s.bloomEndMs, a, sizeof(a));
      fmt_ms(t_acc_ms > s.pourEndMs ? t_acc_ms - s.pourEndMs : 0, b, sizeof(b));
      snprintf(tgt, sizeof(tgt), "DD %s", b);
      break;
    default: break;
  }
  uint32_t tcol = C_WHITE;
  const bool confirm = g_tare_confirm_ms && (millis() - g_tare_confirm_ms) < 3000;
  if (!weigh && s.notice) { snprintf(tgt, sizeof(tgt), "%s", pour_notice_short(s.notice)); tcol = C_RED; }
  set_text(lbl_tgt, cache_tgt, sizeof(cache_tgt), tgt);
  if (pc_tgt_col != tcol) { pc_tgt_col = tcol; lv_obj_set_style_text_color(lbl_tgt, lv_color_hex(tcol), 0); }
  if (st == core::GuideStep::Summary) {   // el bloom, en la fila del caudal
    fmt_ms(s.bloomEndMs, a, sizeof(a));
    char fb[24];
    snprintf(fb, sizeof(fb), "BL %s", a);
    flow_text(fb);
  }

  // Botones: SIGUE dice la acción del paso; TARA pide confirmación para reiniciar los vertidos
  const char *next = "SIGUE >";
  switch (st) {
    case core::GuideStep::Bloom:    next = s.brewStartMs ? "VERTER" : "SIGUE >"; break;
    case core::GuideStep::Brew:     next = "FIN >"; break;
    case core::GuideStep::Drawdown: next = "SECO >"; break;
    case core::GuideStep::Yield:    next = "LISTO >"; break;
    case core::GuideStep::Summary:  next = "OTRO >"; break;
    default: break;
  }
  set_text(lbl_timer_btn, pc_next, sizeof(pc_next), next);
  set_text(lbl_btn0, pc_b0, sizeof(pc_b0), confirm ? "TARA?" : "TARA");
  set_text(lbl_btn2, pc_b2, sizeof(pc_b2), st == core::GuideStep::Ready ? "RECETA" : "ATR\xC3\x81S");
}

// Una muestra de la Dot en el pour-over guiado
static void on_sample_pour(float w, float flow) {
  cur_w = w; cur_flow = flow; have_weight = true;
  g_raw = w;
  pour_sync_recipe();
  const float net = g_raw - g_tare;
  pourGuide.onWeightSample(millis(), g_raw, net, flow, true);
  const core::PourGuideState &s = pourGuide.state();
  char buf[32];

  const float shown = pour_shown_weight();
  if (shown <= -1000)          snprintf(buf, sizeof(buf), "-999");
  else if (fabsf(shown) >= 100) snprintf(buf, sizeof(buf), "%.0f", shown);
  else                         snprintf(buf, sizeof(buf), "%.1f", shown);
  seg_set(&seg_w, buf);
  const bool brewing = s.step == core::GuideStep::Bloom || s.step == core::GuideStep::Brew ||
                       s.step == core::GuideStep::Drawdown;
  const float dose = pourGuide.doseGrams();
  // Al acabar, la ratio de la receta (agua vertida / café), la que se compara con la de la receta
  const bool done = s.step == core::GuideStep::Yield || s.step == core::GuideStep::Summary;
  if (brewing && dose > 0.1f)   snprintf(buf, sizeof(buf), "%.1f", fmaxf(0, net) / dose);
  else if (done && dose > 0.1f) snprintf(buf, sizeof(buf), "%.1f", fmaxf(0, pourGuide.waterGrams()) / dose);
  else                          snprintf(buf, sizeof(buf), "-.-");
  seg_set(&seg_r, buf);
  static uint8_t slow = 0;
  if (++slow >= 3 && s.step != core::GuideStep::Summary) {   // en el resumen esa fila es del bloom
    slow = 0;
    flow_show(flow);
  }

  // Marco: rojo con un aviso; en los vertidos, ámbar a 10 g del agua objetivo y rojo al llegar
  const float target = pourGuide.targetWaterGrams();
  uint32_t col = C_BLACK;
  if (s.notice) col = C_RED;
  else if (s.step == core::GuideStep::Brew && t_state == T_RUN) {
    if (net >= target) col = C_RED;
    else if (net >= target - 10.0f) col = C_AMBER;
  } else if (s.step == core::GuideStep::Bloom && s.brewStartMs != 0 && net >= pourGuide.bloomTargetGrams()) {
    col = C_GREEN;
  }
  set_alert(col);

  // Gráfica: 5 Hz mientras corre el cronómetro de la guía
  if (t_state == T_RUN) {
    sample_count++;
    if (sample_count % (2 * decim) == 0) {
      const float wmax = fmaxf(10.0f, target * 1.25f);
      chart_add(-1, (int16_t)(fminf(fmaxf(flow, 0) / 12.0f, 1) * 1000),
                (int16_t)(fminf(fmaxf(net, 0) / wmax, 1) * 1000));
    }
  }
  if (g_pour_dirty) pour_refresh();
}

// Botones de la guía
static void pour_next() { pour_sync_recipe(); pourGuide.rotate(1, millis()); pour_refresh(); }
static void pour_back() { pour_sync_recipe(); pourGuide.rotate(-1, millis()); pour_refresh(); }
static void pour_tare() {
  pour_sync_recipe();
  const core::GuideStep st = pourGuide.state().step;
  const bool brewing = st == core::GuideStep::Bloom || st == core::GuideStep::Brew || st == core::GuideStep::Drawdown;
  if (brewing && !(g_tare_confirm_ms && millis() - g_tare_confirm_ms < 3000)) {
    g_tare_confirm_ms = millis();   // reiniciar los vertidos pide un segundo toque
    pour_refresh();
    return;
  }
  g_tare_confirm_ms = 0;
  pourGuide.tare(millis());
  pour_refresh();
}

// ================================================================ espresso y AeroPress guiados (núcleo común)
// La guía es core::EspGuide, la misma que el OLED (src/core/esp_guide.*): dosificador, granos, vaso del molino,
// café molido (retención), puck y taza, shot y resumen; en la AeroPress, tu taza, la AeroPress, agua, infusión,
// prensado, bebida y resumen. El panel es su anfitrión: el peso de la Dot con la tara de la guía (g_tare, la
// misma variable que el pour-over: nunca están activas a la vez), el cronómetro, la gráfica, el shot (en
// pequeño, lo de 45_espresso.ino del OLED: arranque con botón o con la primera gota sostenida, fin solo o con
// botón, goteo de 3 s) y los vasos recordados en la NVS (espacio "espg").
// Botones: TARA, SIGUE > (en el shot, INICIO / PARAR), < ATRÁS (en la receta, RECETA) y MENÚ.
static core::EspGuide espGuide;
static bool g_esp_dirty = true;
static uint32_t g_tare_ms = 0;                 // última tara de la guía
static float g_still_raw = 0.0f;               // peso quieto: referencia y desde cuándo
static uint32_t g_still_ms = 0;
static float g_step_raw = 0.0f;                // último cambio del peso (fin solo del shot)
static uint32_t g_wstep_ms = 0;
static uint16_t g_shot_next_id = 1, g_aero_next_id = 1;   // sin historial en el panel aún: solo RAM

enum ShotPh : uint8_t { SH_IDLE, SH_RUN, SH_SETTLE };
static ShotPh g_shot = SH_IDLE;
static bool g_shot_armed = false;              // arranque con la primera gota (en el paso Shot)
static uint32_t g_shot_start = 0, g_shot_drop = 0, g_shot_settle_until = 0, g_shot_cand = 0;
static float g_shot_stop_w = 0.0f, g_shot_yield = 0.0f;
static bool g_shot_auto = false;
static constexpr uint32_t SHOT_SUSTAIN_MS = 1000, SHOT_END_MS = 4000, SHOT_SETTLE_MS = 3000, SHOT_MAX_MS = 120000;

static float esp_net() { return g_raw - g_tare; }
static uint32_t esp_still_ms() { return millis() - g_still_ms; }

static void shot_begin(uint32_t at, bool by_button) {
  chart_clear(); sample_count = 0;
  t_start_ms = at; t_acc_ms = 0; t_state = T_RUN;
  g_shot = SH_RUN; g_shot_armed = false; g_shot_cand = 0;
  g_shot_start = at; g_shot_drop = by_button ? 0 : at; g_shot_auto = false;
  g_esp_dirty = true;
  Con.printf("[SHOT] Inicio (%s).\n", by_button ? "boton" : "primera gota");
}
static void shot_end(uint32_t at, bool auto_stop) {
  if (g_shot != SH_RUN) return;
  if (t_state == T_RUN) { t_acc_ms = (at > t_start_ms ? at : t_start_ms) - t_start_ms; t_state = T_STOP; }
  g_shot_auto = auto_stop;
  g_shot_stop_w = esp_net();
  g_shot = SH_SETTLE;
  g_shot_settle_until = millis() + (auto_stop ? 300 : SHOT_SETTLE_MS);
  g_esp_dirty = true;
  Con.printf("[SHOT] Fin %s a %.1f s con %.1f g; mide el goteo.\n", auto_stop ? "solo" : "con boton",
                t_acc_ms / 1000.0f, g_shot_stop_w);
}
static void shot_reset() { g_shot = SH_IDLE; g_shot_armed = false; g_shot_cand = 0; }

class PanelEspHost : public core::EspGuideHost {
 public:
  float raw() override { return g_raw; }
  float net() override { return esp_net(); }
  float tareOffset() override { return g_tare; }
  void setTare(float o) override { g_tare = o; g_tare_ms = millis(); g_esp_dirty = true; }
  uint32_t stableForMs() override { return esp_still_ms(); }
  uint32_t msSinceTare() override { return millis() - g_tare_ms; }
  void stepChanged() override { g_esp_dirty = true; }
  void changed() override { g_esp_dirty = true; }
  void flash() override { copro_beep(copro::BEEP_STEP); }
  void activity() override {}
  void log(const char *line) override { Con.println(line); }
  bool persist() override { return !g_sim && !g_msim; }   // con la báscula simulada, los vasos solo en RAM
  void saveVessel(core::Vessel v, float grams) override {
    const char *key = v == core::Vessel::Doser ? "v_dos" : v == core::Vessel::Grinder ? "v_mol"
                    : v == core::Vessel::Cup   ? "v_taza" : "v_tazaA";
    prefs.begin("espg", false); prefs.putFloat(key, grams); prefs.end();
  }
  void saveRetention(const int16_t *ret, uint8_t n) override {
    int16_t buf[core::ESPG_RET_N] = {0};
    memcpy(buf, ret, sizeof(int16_t) * n);
    prefs.begin("espg", false); prefs.putBytes("e_ret", buf, sizeof(buf)); prefs.putUChar("e_retn", n); prefs.end();
  }
  void armShot() override {
    t_state = T_ZERO; t_acc_ms = 0; chart_clear(); sample_count = 0;
    shot_reset(); g_shot_armed = true;
  }
  void disarmShot() override { g_shot_armed = false; g_shot_cand = 0; }
  void shotClick() override {
    if (g_shot == SH_IDLE) {
      // Arranque con algo quieto encima que no es café (la taza sin tarar): se tara antes
      if (fabsf(esp_net()) >= 3.0f && esp_still_ms() >= 500) {
        Con.printf("[SHOT] %.1f g sobre la bascula al arrancar: tara.\n", esp_net());
        setTare(g_raw);
      }
      shot_begin(millis(), true);
    } else if (g_shot == SH_RUN) {
      shot_end(millis(), false);
    }   // midiendo el goteo: se ignora
  }
  bool shotIdle() override { return g_shot == SH_IDLE; }
  void timerReset() override { t_state = T_ZERO; t_acc_ms = 0; }
  void resetRecording() override { chart_clear(); sample_count = 0; }
  void timerStartAt(uint32_t s) override { t_start_ms = s; t_acc_ms = 0; t_state = T_RUN; }
  uint32_t timerStopAt(uint32_t now, uint32_t s) override {
    if (t_state == T_RUN) { t_acc_ms = now - s; t_state = T_STOP; }
    return t_acc_ms;
  }
  uint32_t timerElapsed(uint32_t now) override { return t_acc_ms + (t_state == T_RUN ? now - t_start_ms : 0); }
  bool timerRunning() override { return t_state == T_RUN; }
  uint16_t aeroSave(uint32_t totalMs, uint32_t steepEndMs, float water, float dose) override {
    Con.printf("[AERO] Guardada #%u (solo RAM): agua %.1f g, dosis %.1f g, infusion %.0f s, total %.0f s\n",
                  g_aero_next_id, water, dose, steepEndMs / 1000.0f, totalMs / 1000.0f);
    return g_aero_next_id++;
  }
  void aeroBeverage(uint16_t id, float bev, float water, float) override {
    Con.printf("[AERO] #%u: bebida %.1f g (agua %.1f g)\n", id, bev, water);
  }
  bool r2Paired() override { return false; }
};
static PanelEspHost panelEspHost;

static float esp_sane(float v) { return (isnan(v) || v < 0.0f || v > 2000.0f) ? 0.0f : v; }
static void esp_load() {
  espGuide.setHost(&panelEspHost);
  prefs.begin("espg", true);
  espGuide.setKnownVessels(esp_sane(prefs.getFloat("v_dos", 0)), esp_sane(prefs.getFloat("v_mol", 0)),
                           esp_sane(prefs.getFloat("v_taza", 0)), esp_sane(prefs.getFloat("v_tazaA", 0)));
  int16_t ret[core::ESPG_RET_N] = {0};
  uint8_t n = 0;
  if (prefs.getBytesLength("e_ret") == sizeof(ret)) { prefs.getBytes("e_ret", ret, sizeof(ret)); n = prefs.getUChar("e_retn", 0); }
  prefs.end();
  espGuide.setRetention(ret, n);
}

static void esp_sync_recipe() {
  core::EspRecipe r;
  r.aero         = cfg.mode == M_AERO;
  r.dose         = r.aero ? cfg.aero_dose : cfg.esp_dose;
  r.aeroRatio    = cfg.aero_ratio;
  r.aeroSteepSec = (uint16_t)cfg.aero_steep_s;
  r.aeroInverted = cfg.aero_inv >= 0.5f;
  espGuide.setRecipe(r);
}

// Peso objetivo: la bebida del shot o el agua de la AeroPress, con la dosis medida si la hay
static float esp_dose_now() { const float d = espGuide.doseGrams(); return d > 0.1f ? d : mode_dose(); }
static float esp_target() {
  return cfg.mode == M_AERO ? espGuide.aeroTargetWaterG() : esp_dose_now() * cfg.esp_ratio;
}

static const char *esp_step_name(core::EspStep s) {
  switch (s) {
    case core::EspStep::Recipe:      return MODE_NAME[cfg.mode];
    case core::EspStep::DoserCup:    return "DOSIFICADOR";
    case core::EspStep::Beans:       return "GRANOS";
    case core::EspStep::GrinderCup:  return "VASO MOLINO";
    case core::EspStep::Ground:      return "CAFE MOLIDO";   // sin tilde: la tilde sube bajo el marco
    case core::EspStep::Puck:        return "PUCK";
    case core::EspStep::Cup:         return "TAZA";
    case core::EspStep::Shot:        return "SHOT";
    case core::EspStep::Summary:     return "RESUMEN";
    case core::EspStep::AeroCup:     return "TU TAZA";
    case core::EspStep::AeroBrewer:  return "AEROPRESS";
    case core::EspStep::AeroWater:   return "AGUA";
    case core::EspStep::AeroSteep:   return "INFUSION";
    case core::EspStep::AeroPlunge:  return "PRENSADO";
    case core::EspStep::AeroYield:   return "BEBIDA";
    case core::EspStep::AeroSummary: return "RESUMEN";
  }
  return "";
}

// Fase de pesar (la lista de pasos tapa la gráfica) o de preparar (la gráfica)
static bool esp_list_phase(core::EspStep s) {
  return s == core::EspStep::Recipe || s == core::EspStep::Puck || s == core::EspStep::Summary ||
         s == core::EspStep::AeroSummary || core::EspGuide::isWeighStep(s);
}

static const char *esp_notice_text(uint8_t n) {
  switch (n) {
    case core::ESPG_NOTICE_COFFEE_KEPT:    return "CAF\xC3\x89 EN EL VASO: NO SE TARA";
    case core::ESPG_NOTICE_NO_CUP:         return "FALTA LA TAZA";
    case core::ESPG_NOTICE_REMOVE_DOSER:   return "QUITA EL DOSIFICADOR";
    case core::ESPG_NOTICE_REMOVE_CUP:     return "QUITA LA TAZA";
    case core::ESPG_NOTICE_GROUND_IN:      return "CAF\xC3\x89 MOLIDO: NO SE VUELVE";
    case core::ESPG_NOTICE_NO_GOING_BACK:  return "EL CAF\xC3\x89 YA SALI\xC3\x93: NO SE VUELVE";
    case core::ESPG_NOTICE_NO_BREWER:      return "FALTA LA AEROPRESS";
    case core::ESPG_NOTICE_NO_WATER_YET:   return "A\xC3\x9A" "N NO HAY AGUA";
    case core::ESPG_NOTICE_WATER_IN:       return "YA HAY AGUA: NO SE VUELVE";
    case core::ESPG_NOTICE_REMOVE_GRINDER: return "QUITA EL VASO DEL MOLINO";
  }
  return "";
}
static const char *esp_notice_short(uint8_t n) {
  switch (n) {
    case core::ESPG_NOTICE_COFFEE_KEPT:  return "NO TARA";
    case core::ESPG_NOTICE_NO_WATER_YET: return "SIN AGUA";
    case core::ESPG_NOTICE_NO_CUP:
    case core::ESPG_NOTICE_NO_BREWER:    return "FALTA";
    case core::ESPG_NOTICE_REMOVE_DOSER:
    case core::ESPG_NOTICE_REMOVE_CUP:
    case core::ESPG_NOTICE_REMOVE_GRINDER: return "QUITA";
    default:                             return "NO VUELVE";
  }
}
static const char *esp_warn_text(uint8_t w) {
  switch (w) {
    case core::ESPG_WARN_OTHER_VESSEL: return "#FFA000 \xC2\xBFOTRO VASO? SIGUE > LO CONFIRMA#";
    case core::ESPG_WARN_ODD_DOSE:     return "#FFA000 \xC2\xBF" "DOSIS RARA? SIGUE > LA CONFIRMA#";
    default:                           return "#FFA000 \xC2\xBFOTRA TAZA? SIGUE > LA CONFIRMA#";
  }
}

// Lista de pasos (y resumen): g son GUIDE_LINES líneas de GUIDE_LINE_LEN bytes, como en pour_checklist
static void esp_checklist(char *gbuf) {
  char (*g)[GUIDE_LINE_LEN] = reinterpret_cast<char (*)[GUIDE_LINE_LEN]>(gbuf);
  const core::EspGuideState &s = espGuide.state();
  const core::EspStep st = s.step;
  const bool aero = cfg.mode == M_AERO, small = cfg.layout != 0;
  const uint32_t now = millis();
  char a[12], b[12];
  for (int i = 0; i < GUIDE_LINES; i++) g[i][0] = 0;

  if (st == core::EspStep::Summary || st == core::EspStep::AeroSummary) {
    char l0[GUIDE_LINE_LEN], l1[GUIDE_LINE_LEN], l2[GUIDE_LINE_LEN];
    const float dose = esp_dose_now(), ret = s.beansG - s.groundG;
    if (s.groundG > 0 && s.beansG > 0) snprintf(l2, sizeof(l2), "DOSIS %.1fG  \xC2\xB7  RETENCI\xC3\x93N %+.1fG", s.groundG, fabsf(ret) < 0.05f ? 0.0f : ret);
    else snprintf(l2, sizeof(l2), "DOSIS %.1fG%s", dose, espGuide.doseGrams() > 0.1f ? "" : " (RECETA)");
    if (!aero) {
      fmt_ms(t_acc_ms, a, sizeof(a));
      if (s.shotId) snprintf(l0, sizeof(l0), "SHOT N.\xC2\xBA %u  \xC2\xB7  %s  \xC2\xB7  %s", s.shotId, a, g_shot_auto ? "FIN SOLO" : "CORTE");
      else          snprintf(l0, sizeof(l0), "SHOT SIN GUARDAR");
      snprintf(l1, sizeof(l1), "BEBIDA %.1fG  1:%.2f  \xC2\xB7  GOTEO %+.1fG", g_shot_yield,
               dose > 0.1f ? g_shot_yield / dose : 0.0f, g_shot_yield - g_shot_stop_w);
    } else {
      fmt_ms(t_acc_ms, a, sizeof(a));
      if (s.aeroPourId) snprintf(l0, sizeof(l0), "AEROPRESS N.\xC2\xBA %u  \xC2\xB7  TOTAL %s", s.aeroPourId, a);
      else              snprintf(l0, sizeof(l0), "AEROPRESS SIN GUARDAR");
      fmt_ms(s.aeroSteepEndMs, a, sizeof(a));
      fmt_ms(t_acc_ms > s.aeroSteepEndMs ? t_acc_ms - s.aeroSteepEndMs : 0, b, sizeof(b));
      snprintf(l2, sizeof(l2), "INFUSI\xC3\x93N %s  \xC2\xB7  PRENSADO %s", a, b);   // la dosis ya va en el ratio
      if (s.aeroYieldMeasured) snprintf(l1, sizeof(l1), "AGUA %.0fG  1:%.1f  \xC2\xB7  BEBIDA %.1fG", s.aeroWaterG,
                                        dose > 0.1f ? s.aeroWaterG / dose : 0.0f, s.aeroYieldG);
      else snprintf(l1, sizeof(l1), "AGUA %.0fG  1:%.1f  \xC2\xB7  %s", s.aeroWaterG,
                    dose > 0.1f ? s.aeroWaterG / dose : 0.0f, cfg.aero_inv >= 0.5f ? "INVERTIDA" : "EST\xC3\x81NDAR");
    }
    const char *hint = aero ? "#808080 SIGUE > OTRO CAF\xC3\x89#" : "#808080 SIGUE > OTRO SHOT#";
    if (small) { snprintf(g[0], GUIDE_LINE_LEN, "%s", l1); snprintf(g[1], GUIDE_LINE_LEN, "%s", hint); }
    else {
      snprintf(g[0], GUIDE_LINE_LEN, "#00C853 %s#", l0); snprintf(g[1], GUIDE_LINE_LEN, "%s", l1);
      snprintf(g[2], GUIDE_LINE_LEN, "%s", l2);          snprintf(g[3], GUIDE_LINE_LEN, "%s", hint);
    }
    return;
  }

  // Lo ya pesado: granos y molido (con la retención) y la taza
  char done[2][GUIDE_LINE_LEN] = {"", ""};
  const uint8_t cur = core::EspGuide::stepNumber(st);
  if (cur > core::EspGuide::stepNumber(core::EspStep::Beans))
    snprintf(done[0], sizeof(done[0]), s.beansG > 0 ? "GRANOS %.1fG" : "GRANOS --", s.beansG);
  if (cur > core::EspGuide::stepNumber(core::EspStep::Ground)) {
    char m[48];
    if (s.groundG > 0 && s.beansG > 0) snprintf(m, sizeof(m), "    MOLIDO %.1fG (RET %+.1f)", s.groundG, s.beansG - s.groundG);
    else if (s.groundG > 0)            snprintf(m, sizeof(m), "    MOLIDO %.1fG", s.groundG);
    else                               snprintf(m, sizeof(m), "    MOLIDO --");
    strncat(done[0], m, sizeof(done[0]) - strlen(done[0]) - 1);
  }
  const core::EspStep cupStep = aero ? core::EspStep::AeroCup : core::EspStep::Cup;
  if (cur > core::EspGuide::stepNumber(cupStep) && s.cupG > 0) snprintf(done[1], sizeof(done[1]), "TAZA %.1fG", s.cupG);

  // El paso actual y lo que hace SIGUE
  char now_t[GUIDE_LINE_LEN], hint[GUIDE_LINE_LEN];
  now_t[0] = hint[0] = 0;
  float r = 0;
  const bool has_ret = espGuide.retentionAvg(&r) > 0;
  switch (st) {
    case core::EspStep::Recipe:
      if (aero) {
        snprintf(now_t, sizeof(now_t), "RECETA %.1fG  1:%.1f  >  %.0fG  \xC2\xB7  %.0f S", cfg.aero_dose, cfg.aero_ratio,
                 cfg.aero_dose * cfg.aero_ratio, cfg.aero_steep_s);
        snprintf(hint, sizeof(hint), "%s  \xC2\xB7  SIGUE > PARA EMPEZAR", cfg.aero_inv >= 0.5f ? "INVERTIDA" : "EST\xC3\x81NDAR");
      } else {
        snprintf(now_t, sizeof(now_t), "RECETA %.1fG  1:%.1f  >  %.1fG", cfg.esp_dose, cfg.esp_ratio, cfg.esp_dose * cfg.esp_ratio);
        if (has_ret) snprintf(hint, sizeof(hint), "RETENCI\xC3\x93N %+.1fG  \xC2\xB7  SIGUE > EMPIEZA", r);
        else         snprintf(hint, sizeof(hint), "SIGUE > PARA EMPEZAR");
      }
      break;
    case core::EspStep::DoserCup:   snprintf(now_t, sizeof(now_t), "> PON EL DOSIFICADOR VAC\xC3\x8DO"); break;
    case core::EspStep::Beans:      snprintf(now_t, sizeof(now_t), "> ECHA LOS GRANOS: %.1fG", espGuide.beansTargetGrams()); break;
    case core::EspStep::GrinderCup:
      snprintf(now_t, sizeof(now_t), s.needsClear ? "> QUITA EL DOSIFICADOR Y PON EL VASO" : "> PON EL VASO DEL MOLINO VAC\xC3\x8DO");
      break;
    case core::EspStep::Ground:     snprintf(now_t, sizeof(now_t), "> ECHA EL CAF\xC3\x89 MOLIDO"); break;
    case core::EspStep::Puck:
      snprintf(now_t, sizeof(now_t), "> PREPARA EL PUCK Y EL PORTAFILTRO");
      snprintf(hint, sizeof(hint), "#808080 SIGUE > LA TAZA#");
      break;
    case core::EspStep::Cup:        snprintf(now_t, sizeof(now_t), "> PON LA TAZA BAJO EL GRUPO"); break;
    case core::EspStep::AeroCup:
      snprintf(now_t, sizeof(now_t), s.needsClear ? "> QUITA EL VASO Y PON TU TAZA" : "> PON TU TAZA VAC\xC3\x8DA");
      break;
    case core::EspStep::AeroBrewer:
      if (cfg.aero_inv >= 0.5f)
        snprintf(now_t, sizeof(now_t), s.needsClear ? "> QUITA LA TAZA: AEROPRESS INVERTIDA" : "> PON LA AEROPRESS INVERTIDA");
      else
        snprintf(now_t, sizeof(now_t), "> PON LA AEROPRESS SOBRE LA TAZA");
      break;
    default: break;
  }
  if (st != core::EspStep::Recipe) {
    if (s.notice)       snprintf(hint, sizeof(hint), "#FF1744 %s#", esp_notice_text(s.notice));
    else if (s.warn)    snprintf(hint, sizeof(hint), "%s", esp_warn_text(s.warn));
    else if (s.pending) snprintf(hint, sizeof(hint), "#FFA000 GUARDANDO... (PESO QUIETO)#");
    else if (!hint[0])  snprintf(hint, sizeof(hint), "#808080 SIGUE > GUARDA EL PESO#");
  }
  (void)now; (void)b;
  if (st == core::EspStep::Recipe || small) {
    snprintf(g[0], GUIDE_LINE_LEN, "%s", now_t);
    snprintf(g[1], GUIDE_LINE_LEN, "%s", hint);
  } else {
    if (done[0][0]) snprintf(g[0], GUIDE_LINE_LEN, "#00C853 %s#", done[0]);
    if (done[1][0]) snprintf(g[1], GUIDE_LINE_LEN, "#00C853 %s#", done[1]);
    snprintf(g[2], GUIDE_LINE_LEN, "%s", now_t);
    snprintf(g[3], GUIDE_LINE_LEN, "%s", hint);
  }
}

// Textos del paso: título, lista (al pesar y en el resumen), fila de abajo y botones
static void esp_refresh() {
  if (!esp_mode()) return;
  g_esp_dirty = false;
  esp_sync_recipe();
  const core::EspGuideState &s = espGuide.state();
  const core::EspStep st = s.step;
  const bool aero = cfg.mode == M_AERO;
  const uint32_t now = millis();
  const bool list = esp_list_phase(st);
  const float target = esp_target(), net = esp_net();
  char cap[40], tgt[32], a[12];
  tgt[0] = 0;

  if (st == core::EspStep::Recipe) snprintf(cap, sizeof(cap), "%s", MODE_NAME[cfg.mode]);
  else if (st == core::EspStep::Summary || st == core::EspStep::AeroSummary)
    snprintf(cap, sizeof(cap), aero && !s.aeroYieldMeasured ? "AGUA \xC2\xB7 G" : "BEBIDA \xC2\xB7 G");
  else snprintf(cap, sizeof(cap), "%u/%u %s", core::EspGuide::stepNumber(st), espGuide.stepTotal(), esp_step_name(st));
  set_text(cap_w, pc_cap, sizeof(pc_cap), cap);
  set_text(cap_t, pc_capt, sizeof(pc_capt), (st == core::EspStep::Summary || st == core::EspStep::AeroSummary) ? "TOTAL" : "TIEMPO");

  if (list) {
    if (hist_n > 0 && t_state != T_RUN) chart_clear();   // la curva (tapada) no asoma bajo la lista
    static char g[GUIDE_LINES][GUIDE_LINE_LEN];
    esp_checklist(g[0]);
    guide_set(g[0]);
    show_obj(lbl_guide, true);
    show_obj(lbl_dbg, false);
  } else {
    show_obj(lbl_guide, false);
    show_obj(lbl_dbg, cfg.debug);
  }

  // Fila de abajo
  switch (st) {
    case core::EspStep::Recipe:
    case core::EspStep::Puck:
    case core::EspStep::Cup:
      snprintf(tgt, sizeof(tgt), "OBJ %.*f", target >= 100 ? 0 : 1, target); break;
    case core::EspStep::Beans:
      snprintf(tgt, sizeof(tgt), "OBJ %.1f", espGuide.beansTargetGrams()); break;
    case core::EspStep::Shot:
      if (g_shot == SH_SETTLE) snprintf(tgt, sizeof(tgt), "GOTEO");
      else if (g_shot == SH_RUN && target - net > 0.5f) snprintf(tgt, sizeof(tgt), "FALTA %.1f", target - net);
      else snprintf(tgt, sizeof(tgt), "OBJ %.1f", target);
      break;
    case core::EspStep::AeroWater:
      if (s.aeroStartMs && target - net > 0.5f) snprintf(tgt, sizeof(tgt), "FALTA %.0f", target - net);
      else snprintf(tgt, sizeof(tgt), "AGUA %.0fG", target);
      break;
    case core::EspStep::AeroSteep: {
      const uint32_t el = espGuide.aeroElapsedMs(now), goal = (uint32_t)cfg.aero_steep_s * 1000;
      if (el < goal) { fmt_ms(goal - el + 999, a, sizeof(a)); snprintf(tgt, sizeof(tgt), "INF %s", a); }
      else snprintf(tgt, sizeof(tgt), "\xC2\xA1" "PRENSA!");
      break;
    }
    case core::EspStep::AeroPlunge: snprintf(tgt, sizeof(tgt), "DESPACIO"); break;
    case core::EspStep::AeroYield:
      if (s.aeroYieldMeasured) snprintf(tgt, sizeof(tgt), "BEBIDA %.0f", s.aeroYieldG);
      else snprintf(tgt, sizeof(tgt), cfg.aero_inv >= 0.5f ? "TAZA SOLA" : "SACA AERO");
      break;
    case core::EspStep::Summary:
    case core::EspStep::AeroSummary:   // el ratio ya está arriba: aquí, la dosis
      snprintf(tgt, sizeof(tgt), "DOSIS %.1f", esp_dose_now());
      break;
    default: break;
  }
  uint32_t tcol = C_WHITE;
  if (!list && s.notice) { snprintf(tgt, sizeof(tgt), "%s", esp_notice_short(s.notice)); tcol = C_RED; }
  set_text(lbl_tgt, cache_tgt, sizeof(cache_tgt), tgt);
  if (pc_tgt_col != tcol) { pc_tgt_col = tcol; lv_obj_set_style_text_color(lbl_tgt, lv_color_hex(tcol), 0); }

  // Botones
  const char *next = "SIGUE >";
  switch (st) {
    case core::EspStep::Puck:       next = "TAZA >"; break;
    case core::EspStep::Shot:       next = g_shot == SH_IDLE ? "INICIO" : g_shot == SH_RUN ? "PARAR" : "GOTEO"; break;
    case core::EspStep::AeroWater:  next = "LISTO >"; break;
    case core::EspStep::AeroSteep:  next = "SIGUE >"; break;
    case core::EspStep::AeroPlunge: next = "FIN >"; break;
    case core::EspStep::AeroYield:  next = "LISTO >"; break;
    case core::EspStep::Summary:
    case core::EspStep::AeroSummary: next = "OTRO >"; break;
    default: break;
  }
  set_text(lbl_timer_btn, pc_next, sizeof(pc_next), next);
  set_text(lbl_btn0, pc_b0, sizeof(pc_b0), "TARA");
  set_text(lbl_btn2, pc_b2, sizeof(pc_b2), st == core::EspStep::Recipe ? "RECETA" : "ATR\xC3\x81S");
}

// Una muestra de la Dot en espresso o AeroPress
static void on_sample_esp(float w, float flow) {
  const uint32_t now = millis();
  cur_w = w; cur_flow = flow; have_weight = true;
  g_raw = w;
  if (fabsf(w - g_still_raw) > 0.3f) { g_still_raw = w; g_still_ms = now; }
  if (fabsf(w - g_step_raw) >= 0.2f) { g_step_raw = w; g_wstep_ms = now; }
  const core::EspGuideState &s = espGuide.state();
  const core::EspStep st = s.step;
  const bool aero = cfg.mode == M_AERO;
  const float net = esp_net(), target = esp_target(), dose = esp_dose_now();
  char buf[32];

  float shown = net;
  if (st == core::EspStep::Summary) shown = g_shot_yield;
  else if (st == core::EspStep::AeroSummary) shown = s.aeroYieldMeasured ? s.aeroYieldG : s.aeroWaterG;
  else if (st == core::EspStep::AeroYield) shown = s.aeroYieldMeasured ? s.aeroYieldG : g_raw - s.aeroCupRaw;
  if (shown <= -1000)           snprintf(buf, sizeof(buf), "-999");
  else if (fabsf(shown) >= 100) snprintf(buf, sizeof(buf), "%.0f", shown);
  else                          snprintf(buf, sizeof(buf), "%.1f", shown);
  seg_set(&seg_w, buf);
  const bool brewing = st == core::EspStep::Shot || st == core::EspStep::AeroWater || st == core::EspStep::AeroSteep ||
                       st == core::EspStep::AeroPlunge;
  const bool summary = st == core::EspStep::Summary || st == core::EspStep::AeroSummary;
  if ((brewing || summary) && dose > 0.1f) snprintf(buf, sizeof(buf), "%.1f", fmaxf(0, summary ? shown : net) / dose);
  else                                     snprintf(buf, sizeof(buf), "-.-");
  seg_set(&seg_r, buf);
  static uint8_t slow = 0;
  if (++slow >= 3) { slow = 0; flow_show(flow); }

  // Marco: rojo con un aviso; en el shot y en el agua, ámbar cerca del objetivo, verde al llegar, rojo pasado
  uint32_t col = C_BLACK;
  if (s.notice) col = C_RED;
  else if (st == core::EspStep::Shot && g_shot == SH_RUN) {
    const float pred = net + fmaxf(0, flow) * 0.5f;   // 0,5 s de caudal: lo que cae tras cortar
    if (net > target + 0.5f)        col = C_RED;
    else if (pred >= target - 0.5f) col = C_GREEN;
    else if (pred >= target - 4.0f) col = C_AMBER;
  } else if (st == core::EspStep::AeroWater && s.aeroStartMs) {
    if (net > target + 5.0f)        col = C_RED;
    else if (net >= target - 1.0f)  col = C_GREEN;
    else if (net >= target - 10.0f) col = C_AMBER;
  } else if (st == core::EspStep::AeroSteep && s.aeroSteepAlerted) {
    col = C_GREEN;
  }
  set_alert(col);

  // Gráfica: 5 Hz mientras corre el cronómetro
  if (t_state == T_RUN) {
    sample_count++;
    if (sample_count % (2 * decim) == 0) {
      const float wmax = fmaxf(10.0f, target * 1.25f), fmax = aero ? 12.0f : 5.0f;
      chart_add(-1, (int16_t)(fminf(fmaxf(flow, 0) / fmax, 1) * 1000), (int16_t)(fminf(fmaxf(net, 0) / wmax, 1) * 1000));
    }
  }
  if (g_esp_dirty) esp_refresh();
}

// El shot: arranque con la primera gota sostenida, fin solo y goteo (cada 10 ms, desde data_cb)
static void shot_service(uint32_t now) {
  if (cfg.mode != M_ESP) return;
  const float w = esp_net();
  if (g_shot == SH_IDLE) {
    if (!g_shot_armed || espGuide.state().step != core::EspStep::Shot || now - g_tare_ms < 250) return;
    if (fabsf(w) >= 4.0f) {   // tanto peso de golpe no es café: la taza puesta tras tarar, el portafiltro
      g_shot_cand = 0;
      if (esp_still_ms() >= 700) {
        Con.printf("[SHOT] %.1f g de golpe: es un objeto, no cafe. Tara y sigue armado.\n", w);
        panelEspHost.setTare(g_raw);
      }
    } else if (w >= 0.3f && cur_flow >= 0.2f && (int32_t)(g_wstep_ms - g_tare_ms) > 0) {
      if (!g_shot_cand) g_shot_cand = now;
      else if (now - g_shot_cand >= SHOT_SUSTAIN_MS && w >= 0.8f) shot_begin(g_shot_cand, false);
    } else if (w < 0.2f || (g_shot_cand && now - g_wstep_ms >= 1500)) {
      g_shot_cand = 0;   // una gota suelta
    }
    return;
  }
  if (g_shot == SH_RUN) {
    if (!g_shot_drop && w >= 0.3f) { g_shot_drop = now; Con.printf("[SHOT] Primera gota a %.1f s.\n", (now - g_shot_start) / 1000.0f); }
    if (g_shot_drop && w >= 3.0f && (int32_t)(g_wstep_ms - g_shot_drop) > 0 && now - g_wstep_ms >= SHOT_END_MS)
      shot_end(g_wstep_ms, true);
    else if (now - g_shot_start >= SHOT_MAX_MS)
      shot_end(now, false);
    return;
  }
  if ((int32_t)(now - g_shot_settle_until) >= 0) {   // goteo medido: guardar
    g_shot_yield = w;
    const bool saved = t_acc_ms >= 3000;   // menos de 3 s: un arranque sin querer
    const uint16_t id = saved ? g_shot_next_id++ : 0;
    if (saved) Con.printf("[SHOT] Guardado #%u (solo RAM): %.1f g en %.1f s, goteo %+.1f g\n", id, w,
                             t_acc_ms / 1000.0f, w - g_shot_stop_w);
    g_shot = SH_IDLE;
    esp_sync_recipe();
    espGuide.onShotStored(saved, id, now);
    if (!saved) { t_state = T_ZERO; t_acc_ms = 0; }
    g_esp_dirty = true;
  }
}

// Botones y encoder de la guía
static void esp_next() {
  esp_sync_recipe();
  if (espGuide.state().step == core::EspStep::Shot) espGuide.click(millis());   // INICIO / PARAR
  else espGuide.rotate(1, millis());
  esp_refresh();
}
static void esp_back() { esp_sync_recipe(); espGuide.rotate(-1, millis()); esp_refresh(); }
static void esp_tare() {   // botón TARA: tara del paso; en la receta, tara; en el shot parado, tara y armado
  esp_sync_recipe();
  const core::EspStep st = espGuide.state().step;
  if (st == core::EspStep::Recipe) panelEspHost.setTare(g_raw);
  else if (st == core::EspStep::Shot) { if (g_shot == SH_IDLE) espGuide.doubleClick(millis()); }
  else espGuide.click(millis());
  esp_refresh();
}
static void esp_knob_click() { esp_sync_recipe(); espGuide.click(millis()); esp_refresh(); }   // en el shot, arranca / corta
static void esp_knob_double() {
  esp_sync_recipe();
  if (espGuide.state().step == core::EspStep::Shot && g_shot != SH_IDLE) return;
  espGuide.doubleClick(millis());
  esp_refresh();
}

// ================================================================ textos de la pantalla principal
static void update_captions() {
  if (cfg.mode == M_POUR) {   // pour-over guiado: el título es el paso
    pour_cache_reset();         // las etiquetas las pudo cambiar otro modo o el comprobador
    lv_label_set_text(cap_r, "RATIO 1:");

    pour_refresh();
    return;
  }
  if (esp_mode()) {           // espresso o AeroPress guiados: igual
    pour_cache_reset();
    lv_label_set_text(cap_r, "RATIO 1:");
    g_esp_dirty = true;
    esp_refresh();
    return;
  }
  lv_obj_add_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
  if (lbl_btn2) lv_label_set_text(lbl_btn2, "RECETA");
  if (lbl_btn0) lv_label_set_text(lbl_btn0, "TARA");
  lv_label_set_text(cap_t, "TIEMPO");
  lv_obj_set_style_text_color(lbl_tgt, lv_color_hex(C_WHITE), 0);
  if (cfg.debug) lv_obj_clear_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
  char b[32];
  snprintf(b, sizeof(b), "%s \xC2\xB7 G", MODE_NAME[cfg.mode]);
  lv_label_set_text(cap_w, b);
  lv_label_set_text(cap_r, "RATIO 1:");
}

static void update_target_label() {
  char b[32];
  uint32_t ms = timer_ms();
  if (cfg.mode == M_POUR && t_state != T_ZERO && ms < cfg.pour_bloom_s * 1000) {
    int left = (int)ceilf(cfg.pour_bloom_s - ms / 1000.0f);
    snprintf(b, sizeof(b), "BLOOM %d", left);
  } else if (cfg.mode == M_POUR && t_state == T_ZERO) {
    snprintf(b, sizeof(b), "BLOOM %.0fG", cfg.pour_bloom_g);   // "BLOOM 150 G" no cabe
  } else {
    snprintf(b, sizeof(b), "OBJ %.*f", mode_target() >= 100 ? 0 : 1, mode_target());
  }
  set_text(lbl_tgt, cache_tgt, sizeof(cache_tgt), b);
}

// Batería: % de la celda con su color (blanco, ámbar por debajo del 25 %, rojo por debajo del 10 %) y tres
// pitidos graves una vez al bajar del 10 % (se rearma al pasar del 15 %, al cargar). Sin lectura (USB sin
// celda, interruptor abierto, sin coprocesador) se oculta.
static uint32_t bat_color(uint8_t p) { return p <= BAT_LOW_PCT ? C_RED : p <= BAT_WARN_PCT ? C_AMBER : C_WHITE; }

static void update_battery() {
  // Panel
  CoproInfo ci;
  copro_info(&ci);
  const bool has = ci.present && ci.batt20mV;
  show_obj(lbl_bat, has);
  show_obj(bat_icon, has);
  if (!has) {
    g_bat.reset();
  } else {
    g_bat.feed(copro::battVolts(ci.batt20mV), false);
    const uint8_t p = g_bat.percent();
    const uint32_t col = bat_color(p);
    if (col != cur_bat_col) {
      cur_bat_col = col;
      lv_obj_set_style_text_color(lbl_bat, lv_color_hex(col), 0);
      lv_obj_set_style_border_color(bat_body, lv_color_hex(col), 0);
      lv_obj_set_style_bg_color(bat_nub, lv_color_hex(col), 0);
      lv_obj_set_style_bg_color(bat_fill, lv_color_hex(col), 0);
    }
    const int full = BI_W - 2 * BI_IN;
    const int fw = p ? (p * full + 99) / 100 : 0;   // un % basta para ver algo
    if (fw != cur_fill_w) { cur_fill_w = fw; lv_obj_set_width(bat_fill, fw ? fw : 1); show_obj(bat_fill, fw > 0); }
    char b[8];
    snprintf(b, sizeof(b), "%u%%", p);
    set_text(lbl_bat, cache_bat, sizeof(cache_bat), b);
    if (p <= BAT_LOW_PCT && !g_bat_low_warned) { g_bat_low_warned = true; copro_beep(copro::BEEP_LOW); }
    else if (p >= BAT_LOW_REARM_PCT) g_bat_low_warned = false;
  }

  // Dot
  const bool dk = bridge_scale_battery_known() && !g_sim && !g_msim;
  show_obj(lbl_dotbat, dk);
  if (dk) {
    const uint8_t p = bridge_scale_battery();
    const uint32_t col = bat_color(p);
    if (col != cur_dotbat_col) { cur_dotbat_col = col; lv_obj_set_style_text_color(lbl_dotbat, lv_color_hex(col), 0); }
    char b[8];
    snprintf(b, sizeof(b), "%u%%", p);
    set_text(lbl_dotbat, cache_dotbat, sizeof(cache_dotbat), b);
  }
}

// Estado de la Dot y de la Wendougee (texto con color)
static void update_status() {
  uint32_t dc = bridge_scale_connected() ? C_GREEN : bridge_scale_released() ? C_RED : C_AMBER;
  if (g_sim || g_msim) dc = C_CYAN;   // datos simulados (S o la báscula a mano)
  if (dc != cur_dot_col) { cur_dot_col = dc; lv_obj_set_style_text_color(lbl_dot, lv_color_hex(dc), 0); }
  set_text(lbl_dot, cache_dot, sizeof(cache_dot), (g_sim || g_msim) ? "SIM" : "DOT");
  if (cfg.mode == M_WEN) {
    lv_obj_clear_flag(lbl_app, LV_OBJ_FLAG_HIDDEN);
    uint32_t ac = bridge_app_connected() ? C_GREEN : C_AMBER;
    if (ac != cur_app_col) { cur_app_col = ac; lv_obj_set_style_text_color(lbl_app, lv_color_hex(ac), 0); }
    set_text(lbl_app, cache_app, sizeof(cache_app), "WEN");
  } else {
    lv_obj_add_flag(lbl_app, LV_OBJ_FLAG_HIDDEN);
  }
  update_battery();
}

// ================================================================ datos: una muestra nueva
static void on_sample(float w, float flow) {
  if (cfg.mode == M_POUR) { on_sample_pour(w, flow); return; }   // pour-over guiado
  if (esp_mode()) { on_sample_esp(w, flow); return; }            // espresso o AeroPress guiados
  cur_w = w; cur_flow = flow; have_weight = true;
  char buf[32];

  // --- Timer automatico ---
  if (t_state == T_ZERO && fabsf(w) < 0.2f) armed = true;
  bool app_drives = (cfg.mode == M_WEN && bridge_app_timer_running());
  if (cfg.auto_start && armed && t_state == T_ZERO && !app_drives) {
    float thr = cfg.mode == M_POUR ? 2.0f : 0.3f;     // primera gota / primer vertido
    if (w > thr) timer_start();
  }
  if (cfg.auto_stop && t_state == T_RUN && cfg.mode != M_WEN) {
    uint32_t ms = timer_ms();
    bool flowing_done = flow < 0.2f && w > 5.0f && ms > 8000;
    if (cfg.mode == M_POUR) flowing_done = flowing_done && w > mode_target() * 0.9f;
    if (flowing_done) {
      if (!low_flow_since) low_flow_since = millis();
      if (millis() - low_flow_since > (cfg.mode == M_POUR ? 5000u : 2000u)) timer_stop();
    } else {
      low_flow_since = 0;
    }
  }

  // --- Numeros ---
  if (w <= -1000)      snprintf(buf, sizeof(buf), "-999");   // "-2000" no cabe en la columna
  else if (fabsf(w) >= 100) snprintf(buf, sizeof(buf), "%.0f", w);
  else                 snprintf(buf, sizeof(buf), "%.1f", w);
  seg_set(&seg_w, buf);
  float dose = mode_dose();
  if (dose > 0.1f) snprintf(buf, sizeof(buf), "%.1f", fmaxf(0, w) / dose);
  else             snprintf(buf, sizeof(buf), "-.-");
  seg_set(&seg_r, buf);
  static uint8_t slow = 0;
  if (++slow >= 3) {                       // secundarios a ~3 Hz
    slow = 0;
    flow_show(flow);
  }

  // --- Aviso con el marco ---
  uint32_t ms = timer_ms();
  float target = mode_target();
  uint32_t col = C_BLACK;
  if (cfg.mode == M_POUR && t_state != T_ZERO && ms < cfg.pour_bloom_s * 1000) {
    if (w >= cfg.pour_bloom_g) col = C_GREEN;
    else if (w >= cfg.pour_bloom_g * 0.8f) col = C_AMBER;
  } else if (target > 1 && (t_state != T_ZERO || w > 1)) {
    float pred = w + fmaxf(0, flow) * 0.5f;           // compensacion: 0.5 s de caudal
    float near = cfg.mode == M_POUR ? 20.0f : 4.0f;
    float tol  = cfg.mode == M_POUR ? 3.0f : 0.5f;
    if (w > target + tol)            col = C_RED;
    else if (pred >= target - tol)   col = C_GREEN;
    else if (pred >= target - near)  col = C_AMBER;
  }
  set_alert(col);

  // --- Grafica: 5 Hz mientras corre el timer (comprimida si se llena) ---
  if (t_state == T_RUN) {
    sample_count++;
    if (sample_count % (2 * decim) == 0) {
      float wmax = fmaxf(10.0f, target * 1.25f);
      float fmax = cfg.mode == M_POUR ? 12.0f : 5.0f;
      chart_add(-1, (int16_t)(fminf(fmaxf(flow, 0) / fmax, 1) * 1000),
                (int16_t)(fminf(fmaxf(w, 0) / wmax, 1) * 1000));
    }
  }
}

// Simulacion (comando 'S'): espresso o vertidos segun el modo, a 10 Hz
static void sim_cb(lv_timer_t *) {
  if (g_msim) {   // báscula simulada a mano: el peso va hacia el objetivo al caudal fijado
    float f = 0.0f;
    if (g_msim_w < g_msim_target) { g_msim_w = fminf(g_msim_target, g_msim_w + g_msim_rate * 0.1f); f = g_msim_rate; }
    else g_msim_w = g_msim_target;
    on_sample(g_msim_w, f);
    return;
  }
  if (!g_sim) return;
  static float w = 0, t = -3;
  static int phase = 0;
  t += 0.1f;
  float f = 0;
  if (cfg.mode == M_POUR) {
    if (t < 0) f = 0; else if (t < 8) f = 5; else if (t < 35) f = 0;
    else if (w < mode_target()) f = 5; else f = 0;
  } else {
    if (t < 7) f = 0; else if (t < 12) f = 2.0f * (t - 7) / 5; else if (w < mode_target() - 0.6f) f = 1.8f;
    else f = 0;
  }
  w += f * 0.1f;
  if (t > 70) { w = 0; t = -3; phase++; timer_reset(); }
  float wn = w + ((esp_random() % 101) / 1000.0f - 0.05f);
  on_sample(wn, f);
}

// ================================================================ temporizador de datos (10 ms)
// Procesa la muestra nueva de la Dot, si la hay. Devuelve true si proceso una.
static bool sample_poll() {
  static uint32_t last_seq = 0;
  if (g_sim || g_msim) return false;
  BridgeSample s;
  bridge_get_sample(&s);
  if (s.seq == last_seq) return false;
  last_seq = s.seq;
  if (!bridge_scale_connected()) return false;
  // latencia: llegada de la muestra -> fin del refresco que la dibuja. Solo si el peso que se ve cambia: si no,
  // no hay refresco por ella y se mediría hasta el siguiente refresco de otra cosa (0-100 ms al azar)
  uint32_t now32 = (uint32_t)esp_timer_get_time();
  const int64_t t0 = esp_timer_get_time() - (int64_t)(uint32_t)(now32 - s.arrival_us);
  g_w_changed = false;
  on_sample(s.weight, s.flow);
  if (g_w_changed) g_lat_t0 = t0;
  return true;
}

// Muestra por evento: el puente avisa de cada muestra (tarea bridge_tx) y la
// tarea de LVGL se despierta y la procesa al instante (antes la sondeaba cada
// 10 ms). El refresco sigue con el ritmo normal de LVGL: forzarlo aqui con
// lv_refr_now() solo ganaba ~5 ms y producia rayas en el panel (el bounce buffer
// se quedaba sin datos al coincidir las escrituras en PSRAM con la lectura).
// ================================================================ medida por zonas (orden Z)
// Antes de cada refresco, lista las zonas que LVGL va a redibujar (sin juntar) y si el refresco lleva una muestra
// nueva de la Dot. Para saber qué cuesta dibujar con cada muestra. Imprime desde la tarea de LVGL: solo para
// diagnóstico (añade algo de retraso mientras está activa).
static volatile int g_zone_dump = 0;   // refrescos que quedan por volcar
static void zone_refr_timer(lv_timer_t *t) {
  lv_disp_t *d = (lv_disp_t *)t->user_data;
  if (g_zone_dump > 0 && d && d->inv_p) {
    g_zone_dump--;
    uint32_t px = 0;
    for (uint16_t i = 0; i < d->inv_p; i++) px += lv_area_get_size(&d->inv_areas[i]);
    Con.printf("[Z] %s %u zonas, %lu px:", g_lat_t0 ? "MUESTRA" : "otro   ", d->inv_p, (unsigned long)px);
    for (uint16_t i = 0; i < d->inv_p; i++) {
      const lv_area_t &a = d->inv_areas[i];
      Con.printf(" (%d,%d %dx%d)", a.x1, a.y1, lv_area_get_width(&a), lv_area_get_height(&a));
    }
    Con.println();
  }
  _lv_disp_refr_timer(t);
}

static void on_sample_wake() {
  sample_poll();
}
static void sample_hook() { lvgl_port_wake(); }

static void copro_poll();
static void temp_refresh();

static void data_cb(lv_timer_t *) {
  copro_poll();   // encoders y temperatura del coprocesador
  if (!g_sim && !g_msim) {
    sample_poll();   // respaldo por si se perdiera un aviso
    if (!bridge_scale_connected() && have_weight) {
      have_weight = false;
      seg_set(&seg_w, "--.-");
      set_alert(C_BLACK);
    }
  }

  // Wendougee: el timer sigue al de la maquina
  static bool prev_app_timer = false;
  if (cfg.mode == M_WEN) {
    bool at = bridge_app_timer_running();
    if (at && !prev_app_timer) { if (t_state != T_ZERO) timer_reset(); timer_start(); }
    if (!at && prev_app_timer) timer_stop();
    prev_app_timer = at;
  }

  // Tiempo y textos lentos
  char buf[16];
  uint32_t s = timer_ms() / 1000;
  snprintf(buf, sizeof(buf), "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  seg_set(&seg_t, buf);
  static uint32_t slow_ms = 0;
  if (cfg.mode == M_POUR) {          // la guía: guardar al quedarse quieto el peso, avisos, yield
    pour_sync_recipe();
    pourGuide.service(millis());
  } else if (esp_mode()) {           // la guía de espresso / AeroPress y el shot
    esp_sync_recipe();
    espGuide.service(millis());
    shot_service(millis());
  }
  if (millis() - slow_ms > 250) {
    slow_ms = millis();
    if (cfg.mode == M_POUR) pour_refresh();   // el cronómetro del bloom, los avisos que caducan
    else if (esp_mode())    esp_refresh();    // la cuenta atrás de la infusión, los avisos que caducan
    else                    update_target_label();
    update_status();
    temp_refresh();
  } else if (cfg.mode == M_POUR && g_pour_dirty) {
    pour_refresh();
  } else if (esp_mode() && g_esp_dirty) {
    esp_refresh();
  }
}

// ================================================================ layout de la pantalla principal
static void place(lv_obj_t *o, const lv_font_t *f, int x, int y, int w) {
  lv_obj_set_style_text_font(o, f, 0);
  lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_width(o, w);
}
static void apply_layout() {
  if (cfg.layout == 0) {
    lv_obj_clear_flag(cap_t, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cap_r, LV_OBJ_FLAG_HIDDEN);
    // Columnas dentro del marco de alerta (14..1010). Peor caso a 200 px:
    // peso "-99.9" 330 px, tiempo "10:00" 357 px, ratio "99.9" 277 px.
    place(cap_w, &font_bebas_56, 14, 6, 338);
    place(cap_t, &font_bebas_56, 352, 6, 360);
    place(cap_r, &font_bebas_56, 712, 6, 298);
    seg_place(&seg_w, &font_bebas_200, 14, 66, 338);
    seg_place(&seg_t, &font_bebas_200, 352, 66, 360);
    seg_place(&seg_r, &font_bebas_200, 712, 66, 298);
    flow_place(14, 206, 338);
    place(lbl_temp, &font_bebas_96, 352, 206, 280);
    place(lbl_tgt, &font_bebas_96, 632, 206, 378);
    cv_h = CV_H_A;
    lv_obj_set_pos(canvas, CV_X, CV_Y_A);
    // Fila de estado entre la gráfica y los botones (746..1010): "DOT" 65 px, su batería "100%" 100 px y
    // "WEN" 75 px: 264 px en el peor caso
    lv_obj_set_pos(lbl_dot, 748, 306);
    lv_obj_set_pos(lbl_dotbat, 748 + 65 + 8, 306);
    lv_obj_set_pos(lbl_app, 748 + 65 + 8 + BAT_W + 8, 306);
    // Batería del panel en la esquina de arriba a la derecha (icono + "100%" = 37 + 6 + 100 px); el rótulo
    // "RATIO 1:" (140 px) se corre hacia "TIEMPO" (tinta hasta ~594) para no leerse pegado a la batería
    // ("RATIO 1: 100%"): queda a medio camino, ~64 px de cada lado
    lv_obj_set_style_text_align(cap_r, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_width(cap_r, 150);
    lv_obj_set_x(cap_r, 658);
    lv_obj_set_pos(lbl_bat, 1010 - BAT_W, 6);
    lv_obj_set_pos(bat_icon, 1010 - BAT_W - 6 - BI_W - BI_NUB_W, 6 + CAP56_TOP + (CAP56_H - BI_H) / 2);
    lv_obj_set_width(lbl_dbg, 486);
  } else {
    lv_obj_add_flag(cap_t, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cap_r, LV_OBJ_FLAG_HIDDEN);
    place(cap_w, &font_bebas_56, 14, 6, 600);
    seg_place(&seg_w, &font_bebas_320, 14, 62, 600);
    seg_place(&seg_t, &font_bebas_200, 616, 16, 394);    // tinta 16..159
    seg_place(&seg_r, &font_bebas_200, 616, 162, 394);   // tinta 162..305
    flow_place(14, 296, 338);
    place(lbl_temp, &font_bebas_96, 352, 296, 280);
    place(lbl_tgt, &font_bebas_96, 632, 296, 378);
    cv_h = CV_H_B;
    lv_obj_set_pos(canvas, CV_X, CV_Y_B);
    // Batería del panel arriba, al final de la columna del peso (14..614): el rótulo pasa a la izquierda y se
    // corta antes de la pila
    {
      const int xb = 614 - BAT_W, xi = xb - 6 - BI_W - BI_NUB_W;
      lv_obj_set_style_text_align(cap_w, LV_TEXT_ALIGN_LEFT, 0);
      lv_obj_set_width(cap_w, xi - 10 - 14);
      lv_obj_set_pos(lbl_bat, xb, 6);
      lv_obj_set_pos(bat_icon, xi, 6 + CAP56_TOP + (CAP56_H - BI_H) / 2);
    }
    // Fila de estado sobre la gráfica, pegada a su borde derecho (740): "DOT" 66, su batería "100%" 102 y
    // "WEN" 76 px; a la izquierda, la línea de diagnóstico
    {
      const int y = CV_Y_B + 8, xw = CV_X + CV_W - 2 - 76, xp = xw - 6 - BAT_W, xd = xp - 4 - 66;
      lv_obj_set_pos(lbl_dot, xd, y);
      lv_obj_set_pos(lbl_dotbat, xp, y);
      lv_obj_set_pos(lbl_app, xw, y);
      lv_obj_set_width(lbl_dbg, xd - 8 - (CV_X + 4));
    }
  }
  lv_canvas_set_buffer(canvas, cbuf, CV_W, cv_h, LV_IMG_CF_TRUE_COLOR);
  lv_obj_set_size(canvas, CV_W, cv_h);   // tamano fijo (evita el mosaico de lv_img)
  lv_obj_set_pos(lbl_dbg, CV_X + 4, (cfg.layout ? CV_Y_B : CV_Y_A) + 4);
  // Lista de pasos de la guía: en el sitio de la gráfica (en el diseño B, debajo del estado DOT/WEN)
  lv_obj_set_pos(lbl_guide, CV_X + 2, cfg.layout ? CV_Y_B + 70 : CV_Y_A + 2);
  lv_obj_set_size(lbl_guide, CV_W - 4, cfg.layout ? cv_h - 72 : cv_h - 4);
  for (int i = 2; i < GUIDE_LINES; i++) show_obj(guide_ln[i], !cfg.layout);   // el diseño B solo tiene sitio para 2 líneas
  {   // en el diseño B, las 2 líneas algo más juntas: la cola de la Q o del paréntesis asomaba bajo la lista
    const lv_coord_t lh = lv_font_get_line_height(&font_bebas_56);
    for (int i = 0; i < GUIDE_LINES; i++) lv_obj_set_pos(guide_ln[i], 16, cfg.layout ? 4 + i * (lh - 6) : 8 + i * lh);
  }
  if (cfg.debug) lv_obj_clear_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
  else           lv_obj_add_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_update_layout(scr_main);
  redraw_chart();
}

// ================================================================ helpers de construccion
static lv_obj_t *mk_screen() {
  lv_obj_t *s = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s, lv_color_hex(C_BLACK), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}
static lv_obj_t *mk_label(lv_obj_t *p, const lv_font_t *f, uint32_t color, const char *txt) {
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, txt);
  return l;
}
static lv_obj_t *mk_btn(lv_obj_t *p, int x, int y, int w, int h, const lv_font_t *f,
                        const char *txt, lv_event_cb_t cb, intptr_t id, lv_obj_t **lbl_out = nullptr) {
  lv_obj_t *b = lv_btn_create(p);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, lv_color_hex(C_BTN), 0);
  lv_obj_set_style_radius(b, 14, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_border_color(b, lv_color_hex(C_WHITE), 0);
  lv_obj_set_style_border_width(b, 2, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)id);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(C_WHITE), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, txt);
  lv_obj_center(l);
  if (lbl_out) *lbl_out = l;
  return b;
}
static void btn_on(lv_obj_t *b, bool on) {
  lv_obj_set_style_bg_color(b, lv_color_hex(on ? C_BTN_ON : C_BTN), 0);
}
// Titulo de pantalla + boton VOLVER (arriba a la derecha)
static void mk_header(lv_obj_t *s, const char *title, lv_event_cb_t back_cb) {
  lv_obj_t *t = mk_label(s, &font_bebas_96, C_WHITE, title);
  lv_obj_set_pos(t, 30, 8);
  mk_btn(s, 764, 10, 240, 100, &font_bebas_56, "< VOLVER", back_cb, 0);
}
static void go(lv_obj_t *s) { lv_scr_load(s); }

// ================================================================ pantalla principal
static void main_action(intptr_t id);
static void main_btn_cb(lv_event_t *e) { main_action((intptr_t)lv_event_get_user_data(e)); }
static void main_action(intptr_t id) {
  if (cfg.mode == M_POUR && id <= 2) {       // pour-over guiado
    if (id == 0) pour_tare();
    else if (id == 1) pour_next();
    else if (pourGuide.state().step != core::GuideStep::Ready) pour_back();
    else { extern void build_recipe(); build_recipe(); go(scr_recipe); }
    return;
  }
  if (esp_mode() && id <= 2) {               // espresso o AeroPress guiados
    if (id == 0) esp_tare();
    else if (id == 1) esp_next();
    else if (espGuide.state().step != core::EspStep::Recipe) esp_back();
    else { extern void build_recipe(); build_recipe(); go(scr_recipe); }
    return;
  }
  switch (id) {
    case 0:                                   // TARA
      if (!g_sim) bridge_tare();
      if (t_state == T_ZERO) armed = true;
      Con.println("[UI] tara");
      break;
    case 1:                                   // INICIO / PARAR / CERO
      if (t_state == T_ZERO) timer_start();
      else if (t_state == T_RUN) timer_stop();
      else timer_reset();
      break;
    case 2: {                                 // RECETA
      extern void build_recipe();
      build_recipe();
      go(scr_recipe);
      break;
    }
    case 3: go(scr_menu); break;              // MENU
  }
}
static void canvas_cb(lv_event_t *) {
  cfg.debug = !cfg.debug; cfg_dirty = true; cfg_save();
  if (cfg.debug) lv_obj_clear_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
  else           lv_obj_add_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
}

// ================================================================ coprocesador: encoders y temperatura
// Los encoders (SPEC 4.3, provisional hasta probarlos en la mano):
//  - "Acción" (derecho): clic = TARA; en POUR OVER, girar = SIGUE > / < ATRÁS; en los otros modos,
//    doble clic = INICIO/PARAR y pulsación larga = CERO.
//  - "Ajustes" (izquierdo): pulsación larga = abrir o cerrar el menú.
// Los sucesos llegan desde la tarea del enlace (copro_link.cpp); aquí se aplican en la tarea de LVGL.
static core::TempTracker g_temp;

static void copro_apply(const copro::KnobEvents ev[2]) {
  const copro::KnobEvents &aj = ev[0], &ac = ev[1];
  lv_obj_t *scr = lv_scr_act();
  if (aj.hold) {
    if (scr == scr_main) go(scr_menu);
    else { cfg_save(); go(scr_main); }
    copro_beep(copro::BEEP_CLICK);
    return;
  }
  if (scr != scr_main) return;
  if (cfg.mode == M_POUR) {
    for (int i = 0; i < ac.turn && i < 10; i++) pour_next();
    for (int i = 0; i > ac.turn && i > -10; i--) pour_back();
    if (ac.click) { main_action(0); copro_beep(copro::BEEP_CLICK); }
    return;
  }
  if (esp_mode()) {   // como el OLED: girar avanza o vuelve; clic tara (en el shot, arranca / corta); 2 clics
    for (int i = 0; i < ac.turn && i < 10; i++) { esp_sync_recipe(); espGuide.rotate(1, millis()); }
    for (int i = 0; i > ac.turn && i > -10; i--) { esp_sync_recipe(); espGuide.rotate(-1, millis()); }
    if (ac.turn) esp_refresh();
    if (ac.click) { esp_knob_click(); copro_beep(copro::BEEP_CLICK); }
    if (ac.dbl) esp_knob_double();
    return;
  }
  if (ac.click) { main_action(0); copro_beep(copro::BEEP_CLICK); }
  if (ac.dbl) main_action(1);
  if (ac.hold && t_state != T_ZERO) timer_reset();
}

// La temperatura en lbl_temp: solo se escribe si cambia (cada escritura repinta su zona)
static void temp_refresh() {
  char b[24];
  uint32_t col = C_ORANGE;
  switch (g_temp.status(millis())) {
    case core::ProbeStatus::Ok:         snprintf(b, sizeof(b), "%.1f\xC2\xB0" "C", g_temp.celsius()); break;
    case core::ProbeStatus::Fault:      snprintf(b, sizeof(b), "SONDA?"); col = C_RED; break;
    case core::ProbeStatus::OutOfRange: snprintf(b, sizeof(b), "SONDA?"); col = C_RED; break;
    default:                            snprintf(b, sizeof(b), "--.-\xC2\xB0" "C"); break;
  }
  set_text(lbl_temp, cache_temp, sizeof(cache_temp), b);
  if (col != cur_temp_col) { cur_temp_col = col; lv_obj_set_style_text_color(lbl_temp, lv_color_hex(col), 0); }
}

static void copro_poll() {
  copro::KnobEvents ev[2];
  if (copro_take_events(ev)) copro_apply(ev);
  float c; bool ok; uint32_t ms;
  if (copro_take_temp(&c, &ok, &ms)) g_temp.feed(ms, c, ok);
}

static lv_obj_t *mk_rect(lv_obj_t *p, int x, int y, int w, int h) {
  lv_obj_t *r = lv_obj_create(p);
  lv_obj_remove_style_all(r);
  lv_obj_set_pos(r, x, y);
  lv_obj_set_size(r, w, h);
  lv_obj_set_style_bg_color(r, lv_color_hex(C_BLACK), 0);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
  return r;
}

static void build_main() {
  uint32_t t0 = millis();
  dig_build(&dig200, &font_bebas_200, C_WHITE, false);
  dig_build(&dig320, &font_bebas_320, C_WHITE, false);
  dig_build(&dig96, &font_bebas_96, C_CYAN, true);
  Con.printf("[UI] digitos pre-renderizados en %lu ms (PSRAM libre %u KB)\n", millis() - t0,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  scr_main = mk_screen();
  cap_w = mk_label(scr_main, &font_bebas_56, C_WHITE, "");
  cap_t = mk_label(scr_main, &font_bebas_56, C_WHITE, "TIEMPO");
  cap_r = mk_label(scr_main, &font_bebas_56, C_WHITE, "RATIO 1:");
  seg_create(&seg_w, scr_main);
  seg_create(&seg_t, scr_main);
  seg_create(&seg_r, scr_main);
  lbl_flow = mk_label(scr_main, &font_bebas_96, C_CYAN, "0.0 G/S");
  seg_create(&seg_f, scr_main);
  seg_f.font = &font_bebas_96;
  lbl_fu = mk_label(scr_main, &font_bebas_96, C_CYAN, FLOW_UNIT);
  lv_obj_add_flag(lbl_fu, LV_OBJ_FLAG_HIDDEN);
  lbl_temp = mk_label(scr_main, &font_bebas_96, C_ORANGE, "--.-\xC2\xB0" "C");
  lbl_tgt  = mk_label(scr_main, &font_bebas_96, C_WHITE, "");
  for (lv_obj_t *l : {cap_w, cap_t, cap_r, lbl_flow, lbl_temp, lbl_tgt})
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);

  cbuf = (lv_color_t *)heap_caps_malloc(CV_W * CV_H_A * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  canvas = lv_canvas_create(scr_main);
  lv_canvas_set_buffer(canvas, cbuf, CV_W, CV_H_A, LV_IMG_CF_TRUE_COLOR);
  lv_obj_set_size(canvas, CV_W, CV_H_A);
  lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(canvas, canvas_cb, LV_EVENT_CLICKED, NULL);

  lbl_dot = mk_label(scr_main, &font_bebas_56, C_AMBER, "DOT");
  lbl_app = mk_label(scr_main, &font_bebas_56, C_AMBER, "WEN");
  for (lv_obj_t **l : {&lbl_bat, &lbl_dotbat}) {
    *l = mk_label(scr_main, &font_bebas_56, C_WHITE, "");
    lv_label_set_long_mode(*l, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(*l, BAT_W);
    lv_obj_set_style_text_align(*l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_add_flag(*l, LV_OBJ_FLAG_HIDDEN);
  }
  // Icono de pila de la batería del panel
  bat_icon = mk_rect(scr_main, 0, 0, BI_W + BI_NUB_W, BI_H);
  lv_obj_set_style_bg_opa(bat_icon, LV_OPA_TRANSP, 0);
  bat_body = mk_rect(bat_icon, 0, 0, BI_W, BI_H);
  lv_obj_set_style_bg_opa(bat_body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bat_body, 2, 0);
  lv_obj_set_style_border_color(bat_body, lv_color_hex(C_WHITE), 0);
  lv_obj_set_style_radius(bat_body, 3, 0);
  bat_nub = mk_rect(bat_icon, BI_W, (BI_H - BI_NUB_H) / 2, BI_NUB_W, BI_NUB_H);
  lv_obj_set_style_bg_color(bat_nub, lv_color_hex(C_WHITE), 0);
  bat_fill = mk_rect(bat_icon, BI_IN, BI_IN, BI_W - 2 * BI_IN, BI_H - 2 * BI_IN);
  lv_obj_set_style_bg_color(bat_fill, lv_color_hex(C_WHITE), 0);
  lv_obj_add_flag(bat_icon, LV_OBJ_FLAG_HIDDEN);
  lbl_dbg = mk_label(scr_main, &font_bebas_56, C_YELLOW, "");
  lv_label_set_long_mode(lbl_dbg, LV_LABEL_LONG_CLIP);
  lv_obj_set_width(lbl_dbg, 486);   // en el diseno B, apply_layout() la acorta para dejar sitio a la fila de estado
  lv_obj_set_style_bg_color(lbl_dbg, lv_color_hex(C_BLACK), 0);
  lv_obj_set_style_bg_opa(lbl_dbg, LV_OPA_50, 0);

  // Botones dentro del marco (y <= 585) y por debajo de los secundarios del diseno B (tinta hasta 384)
  mk_btn(scr_main, 746, 388, 130, 96, &font_bebas_56, "TARA", main_btn_cb, 0, &lbl_btn0);
  mk_btn(scr_main, 880, 388, 130, 96, &font_bebas_56, "INICIO", main_btn_cb, 1, &lbl_timer_btn);
  mk_btn(scr_main, 746, 490, 130, 96, &font_bebas_56, "RECETA", main_btn_cb, 2, &lbl_btn2);

  // Pour-over guiado: las instrucciones del paso, encima de la gráfica (debajo de la línea de depuración)
  lbl_guide = lv_obj_create(scr_main);
  lv_obj_remove_style_all(lbl_guide);
  lv_obj_clear_flag(lbl_guide, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(lbl_guide, lv_color_hex(C_BLACK), 0);
  lv_obj_set_style_bg_opa(lbl_guide, LV_OPA_COVER, 0);   // tapa la gráfica vacía mientras se pesa
  {
    const lv_coord_t lh = lv_font_get_line_height(&font_bebas_56);
    for (int i = 0; i < GUIDE_LINES; i++) {
      guide_ln[i] = mk_label(lbl_guide, &font_bebas_56, C_WHITE, "");
      lv_label_set_recolor(guide_ln[i], true);            // lo pesado en verde, los avisos en rojo
      lv_obj_set_pos(guide_ln[i], 16, 8 + i * lh);   // 8: en el diseño B caben justas 2 líneas
    }
  }
  lv_obj_add_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
  mk_btn(scr_main, 880, 490, 130, 96, &font_bebas_56, "MEN\xC3\x9A", main_btn_cb, 3);

  frame[0] = mk_rect(scr_main, 0, 0, SCR_W, BORDER);
  frame[1] = mk_rect(scr_main, 0, SCR_H - BORDER, SCR_W, BORDER);
  frame[2] = mk_rect(scr_main, 0, BORDER, BORDER, SCR_H - 2 * BORDER);
  frame[3] = mk_rect(scr_main, SCR_W - BORDER, BORDER, BORDER, SCR_H - 2 * BORDER);

  update_captions();
  apply_layout();
  seg_set(&seg_w, "--.-");
  seg_set(&seg_t, "0:00");
  seg_set(&seg_r, "-.-");
}

// ================================================================ menu de modos
// Botones del menú: 0 espresso, 1 pour over, 2 AeroPress, 3 Wendougee, 4 ajustes (en ese orden en pantalla)
static lv_obj_t *menu_btn[5];
static const uint8_t MENU_OF_MODE[N_MODES] = {0, 1, 3, 2};   // modo -> botón
static const uint8_t MODE_OF_MENU[N_MODES] = {M_ESP, M_POUR, M_AERO, M_WEN};
static void set_mode(uint8_t m) {
  if (cfg.mode != m) { cfg.mode = m; cfg_dirty = true; cfg_save(); }
  bridge_set_enabled(cfg.mode == M_WEN);
  pourGuide.reset();                 // las guías vuelven a la receta (sin tocar la tara)
  espGuide.reset();
  shot_reset();
  g_tare_confirm_ms = 0;
  timer_reset();
  update_captions();
  for (int i = 0; i < N_MODES; i++) btn_on(menu_btn[MENU_OF_MODE[i]], i == cfg.mode);
  Con.printf("[UI] modo %s (puente %s)\n", MODE_NAME[cfg.mode], cfg.mode == M_WEN ? "activo" : "apagado");
}
static void menu_cb(lv_event_t *e) {
  intptr_t id = (intptr_t)lv_event_get_user_data(e);
  if (id < N_MODES) { set_mode(MODE_OF_MENU[id]); go(scr_main); }
  else go(scr_settings);
}
static void back_main_cb(lv_event_t *) { cfg_save(); go(scr_main); }

static void build_menu() {
  scr_menu = mk_screen();
  mk_header(scr_menu, "MEN\xC3\x9A", back_main_cb);
  // 3 filas de 2: los modos guiados arriba, Wendougee y ajustes abajo
  menu_btn[0] = mk_btn(scr_menu, 30, 124, 470, 140, &font_bebas_96, "ESPRESSO", menu_cb, 0);
  menu_btn[1] = mk_btn(scr_menu, 524, 124, 470, 140, &font_bebas_96, "POUR OVER", menu_cb, 1);
  menu_btn[2] = mk_btn(scr_menu, 30, 280, 470, 140, &font_bebas_96, "AEROPRESS", menu_cb, 2);
  menu_btn[3] = mk_btn(scr_menu, 524, 280, 470, 140, &font_bebas_96, "WENDOUGEE", menu_cb, 3);
  menu_btn[4] = mk_btn(scr_menu, 30, 436, 470, 140, &font_bebas_96, "AJUSTES", menu_cb, 4);
  for (int i = 0; i < N_MODES; i++) btn_on(menu_btn[MENU_OF_MODE[i]], i == cfg.mode);
}

// ================================================================ receta (por modo)
struct Field { const char *name; float *val; float small, big, lo, hi; int dec; };
static Field fields[4];
static int n_fields = 0;
static lv_obj_t *field_lbl[4], *recipe_sum;

static void recipe_refresh() {
  char b[48];
  for (int i = 0; i < n_fields; i++) {
    if (fields[i].dec < 0) snprintf(b, sizeof(b), "%s", *fields[i].val >= 0.5f ? "S\xC3\x8D" : "NO");   // sí / no
    else                   snprintf(b, sizeof(b), "%.*f", fields[i].dec, *fields[i].val);
    lv_label_set_text(field_lbl[i], b);
  }
  if (cfg.mode == M_AERO)
    snprintf(b, sizeof(b), "AGUA %.0f G  \xC2\xB7  INFUSI\xC3\x93N %.0f S  \xC2\xB7  %s", mode_target(), cfg.aero_steep_s,
             cfg.aero_inv >= 0.5f ? "INVERTIDA" : "EST\xC3\x81NDAR");
  else if (cfg.mode == M_POUR)
    snprintf(b, sizeof(b), "AGUA TOTAL %.0f G  \xC2\xB7  BLOOM %.0f G / %.0f S",
             mode_target(), cfg.pour_bloom_g, cfg.pour_bloom_s);
  else
    snprintf(b, sizeof(b), "OBJETIVO %.1f G", mode_target());
  lv_label_set_text(recipe_sum, b);
}
static void field_cb(lv_event_t *e) {
  intptr_t id = (intptr_t)lv_event_get_user_data(e);
  int f = id / 4, k = id % 4;
  Field &fd = fields[f];
  float step = (k == 0) ? -fd.big : (k == 1) ? -fd.small : (k == 2) ? fd.small : fd.big;
  float v = roundf((*fd.val + step) * 100) / 100;
  *fd.val = fminf(fd.hi, fmaxf(fd.lo, v));
  cfg_dirty = true;
  recipe_refresh();
}
void build_recipe() {
  lv_obj_clean(scr_recipe);
  char title[40];
  snprintf(title, sizeof(title), "RECETA \xC2\xB7 %s", MODE_NAME[cfg.mode]);
  mk_header(scr_recipe, title, back_main_cb);
  n_fields = 0;
  if (cfg.mode == M_ESP) {
    fields[n_fields++] = {"DOSIS G", &cfg.esp_dose, 0.1f, 1, 5, 30, 1};
    fields[n_fields++] = {"RATIO 1:", &cfg.esp_ratio, 0.1f, 0.5f, 1, 4, 1};
  } else if (cfg.mode == M_POUR) {
    fields[n_fields++] = {"DOSIS G", &cfg.pour_dose, 0.5f, 5, 5, 60, 1};
    fields[n_fields++] = {"RATIO 1:", &cfg.pour_ratio, 0.1f, 1, 10, 20, 1};
    fields[n_fields++] = {"BLOOM G", &cfg.pour_bloom_g, 1, 10, 0, 150, 0};
    fields[n_fields++] = {"BLOOM S", &cfg.pour_bloom_s, 1, 5, 0, 120, 0};
  } else if (cfg.mode == M_AERO) {
    fields[n_fields++] = {"DOSIS G", &cfg.aero_dose, 0.5f, 1, 5, 30, 1};
    fields[n_fields++] = {"RATIO 1:", &cfg.aero_ratio, 0.5f, 1, 5, 20, 1};
    fields[n_fields++] = {"INFUSI\xC3\x93N S", &cfg.aero_steep_s, 5, 30, 10, 600, 0};
    fields[n_fields++] = {"INVERTIDA", &cfg.aero_inv, 1, 1, 0, 1, -1};   // -1: sí / no
  } else {
    fields[n_fields++] = {"DOSIS G", &cfg.wen_dose, 0.1f, 1, 5, 30, 1};
    fields[n_fields++] = {"RATIO 1:", &cfg.wen_ratio, 0.1f, 0.5f, 1, 4, 1};
  }
  static const char *step_txt[4] = {"--", "-", "+", "++"};
  // Con 4 campos (pour over) las filas se compactan para que el resumen quepa
  // por encima del borde inferior: 118 + 4*100 + resumen (60) = 578 < 600.
  const int y0 = 118, pitch = (n_fields > 2) ? 100 : 108, bh = pitch - 8;
  for (int i = 0; i < n_fields; i++) {
    int y = y0 + i * pitch;
    lv_obj_t *n = mk_label(scr_recipe, &font_bebas_56, C_WHITE, fields[i].name);
    lv_obj_set_pos(n, 30, y + (bh - 60) / 2);
    field_lbl[i] = mk_label(scr_recipe, &font_bebas_96, C_YELLOW, "");
    lv_obj_set_width(field_lbl[i], 220);
    lv_obj_set_style_text_align(field_lbl[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(field_lbl[i], 250, y + (bh - 100) / 2);
    for (int k = 0; k < 4; k++)
      mk_btn(scr_recipe, 490 + k * 128, y, 118, bh, &font_bebas_96, step_txt[k], field_cb, i * 4 + k);
  }
  recipe_sum = mk_label(scr_recipe, &font_bebas_56, C_CYAN, "");
  lv_obj_set_pos(recipe_sum, 30, y0 + n_fields * pitch + 2);
  recipe_refresh();
}

// ================================================================ ajustes
static void back_settings_cb(lv_event_t *) { cfg_save(); go(scr_settings); }
static void settings_cb(lv_event_t *e) {
  switch ((intptr_t)lv_event_get_user_data(e)) {
    case 0: go(scr_display); break;
    case 1: go(scr_scale); break;
    case 2: go(scr_timer); break;
    case 3: go(scr_update); break;
    case 4: sound_refresh(); go(scr_sound); break;
  }
}
static void build_settings() {
  scr_settings = mk_screen();
  mk_header(scr_settings, "AJUSTES", back_main_cb);
  mk_btn(scr_settings, 30, 125, 470, 135, &font_bebas_96, "PANTALLA", settings_cb, 0);
  mk_btn(scr_settings, 524, 125, 470, 135, &font_bebas_96, "B\xC3\x81SCULA", settings_cb, 1);
  mk_btn(scr_settings, 30, 280, 470, 135, &font_bebas_96, "SONIDO", settings_cb, 4);
  mk_btn(scr_settings, 524, 280, 470, 135, &font_bebas_96, "TIMER", settings_cb, 2);
  mk_btn(scr_settings, 30, 435, 470, 135, &font_bebas_96, "ACTUALIZAR", settings_cb, 3);
}

// --- Sonido: volumen del zumbador del coprocesador
static lv_obj_t *lbl_vol, *lbl_sound_info;
static void sound_refresh() {
  char b[16];
  snprintf(b, sizeof(b), "%u%%", cfg.volume);
  lv_label_set_text(lbl_vol, b);
  CoproInfo i;
  copro_info(&i);
  static int shown = -1;   // se refresca cada 500 ms: solo se escribe si cambia
  if (shown == (int)i.present) return;
  shown = i.present;
  lv_label_set_text(lbl_sound_info, i.present ? "COPROCESADOR CONECTADO" : "#FF1744 SIN COPROCESADOR: NO SUENA#");
}
static void sound_cb(lv_event_t *e) {
  switch ((intptr_t)lv_event_get_user_data(e)) {
    case 0: cfg.volume = cfg.volume >= 10 ? cfg.volume - 10 : 0; break;
    case 1: cfg.volume = cfg.volume <= 90 ? cfg.volume + 10 : 100; break;
    case 2: break;   // PROBAR
  }
  cfg_dirty = true;
  copro_set_volume(cfg.volume);
  copro_beep(copro::BEEP_STEP);   // se oye el volumen nuevo
  sound_refresh();
}
static void build_sound() {
  scr_sound = mk_screen();
  mk_header(scr_sound, "SONIDO", back_settings_cb);
  lv_obj_t *l;
  l = mk_label(scr_sound, &font_bebas_56, C_WHITE, "VOLUMEN");     lv_obj_set_pos(l, 30, 160);
  mk_btn(scr_sound, 300, 140, 160, 100, &font_bebas_96, "-", sound_cb, 0);
  lbl_vol = mk_label(scr_sound, &font_bebas_96, C_YELLOW, "");
  lv_obj_set_width(lbl_vol, 220);
  lv_obj_set_style_text_align(lbl_vol, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(lbl_vol, 470, 140);
  mk_btn(scr_sound, 700, 140, 160, 100, &font_bebas_96, "+", sound_cb, 1);
  mk_btn(scr_sound, 300, 280, 330, 100, &font_bebas_56, "PROBAR", sound_cb, 2);
  lbl_sound_info = mk_label(scr_sound, &font_bebas_56, C_WHITE, "");
  lv_label_set_recolor(lbl_sound_info, true);
  lv_obj_set_pos(lbl_sound_info, 30, 440);
  sound_refresh();
}

// --- Pantalla: brillo, diseno, depuracion
static lv_obj_t *lbl_bright, *btn_layA, *btn_layB, *btn_dbg, *lbl_dbg_btn;
static void display_refresh() {
  char b[16];
  snprintf(b, sizeof(b), "%u%%", cfg.bright);
  lv_label_set_text(lbl_bright, b);
  btn_on(btn_layA, cfg.layout == 0);
  btn_on(btn_layB, cfg.layout == 1);
  btn_on(btn_dbg, cfg.debug);
  lv_label_set_text(lbl_dbg_btn, cfg.debug ? "S\xC3\x8D" : "NO");
}
static void display_cb(lv_event_t *e) {
  switch ((intptr_t)lv_event_get_user_data(e)) {
    case 0: if (cfg.bright > 10) cfg.bright -= 10; set_brightness(cfg.bright); break;
    case 1: if (cfg.bright < 100) cfg.bright += 10; set_brightness(cfg.bright); break;
    case 2: cfg.layout = 0; apply_layout(); break;
    case 3: cfg.layout = 1; apply_layout(); break;
    case 4: cfg.debug = !cfg.debug; apply_layout(); break;
  }
  cfg_dirty = true;
  display_refresh();
}
static void build_display() {
  scr_display = mk_screen();
  mk_header(scr_display, "PANTALLA", back_settings_cb);
  lv_obj_t *l;
  l = mk_label(scr_display, &font_bebas_56, C_WHITE, "BRILLO");      lv_obj_set_pos(l, 30, 160);
  mk_btn(scr_display, 300, 140, 160, 100, &font_bebas_96, "-", display_cb, 0);
  lbl_bright = mk_label(scr_display, &font_bebas_96, C_YELLOW, "");
  lv_obj_set_width(lbl_bright, 220);
  lv_obj_set_style_text_align(lbl_bright, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(lbl_bright, 470, 140);
  mk_btn(scr_display, 700, 140, 160, 100, &font_bebas_96, "+", display_cb, 1);
  l = mk_label(scr_display, &font_bebas_56, C_WHITE, "DISE\xC3\x91O");  lv_obj_set_pos(l, 30, 300);
  btn_layA = mk_btn(scr_display, 300, 280, 330, 100, &font_bebas_56, "A: TRES EN FILA", display_cb, 2);
  btn_layB = mk_btn(scr_display, 650, 280, 330, 100, &font_bebas_56, "B: PESO GRANDE", display_cb, 3);
  l = mk_label(scr_display, &font_bebas_56, C_WHITE, "DEPURACI\xC3\x93N"); lv_obj_set_pos(l, 30, 440);
  btn_dbg = mk_btn(scr_display, 300, 420, 260, 100, &font_bebas_56, "", display_cb, 4, &lbl_dbg_btn);
  display_refresh();
}

// --- Bascula: estado, liberar/reconectar, olvidar
static lv_obj_t *lbl_scale_info, *lbl_release_btn, *lbl_forget_btn;
static uint32_t forget_armed_ms = 0;
static void scale_refresh() {
  char b[200];
  const char *st = bridge_scale_connected() ? "CONECTADA" : bridge_scale_released() ? "LIBERADA" :
                   bridge_scale_scanning() ? "BUSCANDO..." : "DESCONECTADA";
  const char *mac = bridge_scale_mac();
  snprintf(b, sizeof(b), "DOT: %s\nMAC: %s\nPUENTE: %s  \xC2\xB7  %s\nWENDOUGEE: %s",
           st, mac[0] ? mac : "(ninguna guardada)",
           bridge_enabled() ? "ACTIVO" : "APAGADO", bridge_name(),
           bridge_app_connected() ? "CONECTADA" : "ESPERANDO");
  lv_label_set_text(lbl_scale_info, b);
  lv_label_set_text(lbl_release_btn, bridge_scale_released() ? "RECONECTAR" : "LIBERAR");
  if (forget_armed_ms && millis() - forget_armed_ms > 3000) {
    forget_armed_ms = 0;
    lv_label_set_text(lbl_forget_btn, "OLVIDAR B\xC3\x81SCULA");
  }
}
static void scale_cb(lv_event_t *e) {
  intptr_t id = (intptr_t)lv_event_get_user_data(e);
  if (id == 0) {
    if (bridge_scale_released()) bridge_reconnect_scale(); else bridge_release_scale();
  } else if (id == 1) {
    if (!forget_armed_ms) { forget_armed_ms = millis(); lv_label_set_text(lbl_forget_btn, "\xC2\xBFSEGURO? TOCA OTRA VEZ"); }
    else { forget_armed_ms = 0; bridge_forget_scale(); lv_label_set_text(lbl_forget_btn, "OLVIDADA"); }
  }
}
static void build_scale() {
  scr_scale = mk_screen();
  mk_header(scr_scale, "B\xC3\x81SCULA", back_settings_cb);
  lbl_scale_info = mk_label(scr_scale, &font_bebas_56, C_WHITE, "");
  lv_obj_set_pos(lbl_scale_info, 30, 130);
  mk_btn(scr_scale, 30, 440, 460, 120, &font_bebas_96, "", scale_cb, 0, &lbl_release_btn);
  mk_btn(scr_scale, 524, 440, 470, 120, &font_bebas_56, "OLVIDAR B\xC3\x81SCULA", scale_cb, 1, &lbl_forget_btn);
  lv_timer_create([](lv_timer_t *) {
    if (lv_scr_act() == scr_scale) scale_refresh();
    else if (lv_scr_act() == scr_sound) sound_refresh();
  }, 500, NULL);
  scale_refresh();
}

// --- Timer: inicio y parada automaticos
static lv_obj_t *btn_as, *btn_ap, *lbl_as, *lbl_ap;
static void timer_set_refresh() {
  btn_on(btn_as, cfg.auto_start);
  btn_on(btn_ap, cfg.auto_stop);
  lv_label_set_text(lbl_as, cfg.auto_start ? "S\xC3\x8D" : "NO");
  lv_label_set_text(lbl_ap, cfg.auto_stop ? "S\xC3\x8D" : "NO");
}
static void timer_set_cb(lv_event_t *e) {
  if ((intptr_t)lv_event_get_user_data(e) == 0) cfg.auto_start = !cfg.auto_start;
  else cfg.auto_stop = !cfg.auto_stop;
  cfg_dirty = true;
  timer_set_refresh();
}
static void build_timer() {
  scr_timer = mk_screen();
  mk_header(scr_timer, "TIMER", back_settings_cb);
  lv_obj_t *l;
  l = mk_label(scr_timer, &font_bebas_56, C_WHITE, "INICIO AUTOM\xC3\x81TICO\n(PRIMERA GOTA)"); lv_obj_set_pos(l, 30, 150);
  btn_as = mk_btn(scr_timer, 600, 150, 260, 110, &font_bebas_96, "", timer_set_cb, 0, &lbl_as);
  l = mk_label(scr_timer, &font_bebas_56, C_WHITE, "PARADA AUTOM\xC3\x81TICA\n(CESA EL CAUDAL)"); lv_obj_set_pos(l, 30, 340);
  btn_ap = mk_btn(scr_timer, 600, 340, 260, 110, &font_bebas_96, "", timer_set_cb, 1, &lbl_ap);
  timer_set_refresh();
}

// --- Actualizacion por BLE (OTA), del panel y del coprocesador. Ver docs/BLE_OTA.md.
// PANEL: se guarda un PIN en la RAM que sobrevive al reinicio y se reinicia; el arranque ve la marca y entra en
// modo actualizacion sin la Dot ni el coprocesador (la pila BLE queda libre para el servidor OTA).
// COPROCESADOR: se le manda el PIN por I2C (CMD_OTA) y anuncia su propio servicio con su radio.
static const uint32_t OTA_MAGIC = 0x0DA70A7Au;
static RTC_NOINIT_ATTR uint32_t s_otaMagic;
static RTC_NOINIT_ATTR char s_otaPin[8];
static bool g_otaBoot = false;            // este arranque es el modo actualizacion
static volatile bool g_otaCancel = false;
static lv_obj_t *scr_ota, *scr_ota_copro;
static lv_obj_t *lbl_ota_pin, *lbl_ota_state, *bar_ota;
static lv_obj_t *lbl_otac_pin, *lbl_otac_state, *lbl_upd_info;
static lv_timer_t *otac_timer = NULL;
static uint8_t otac_session = 0;
static bool otac_seen_link = false;   // el navegador llegó a conectar: si luego no responde, está grabando
static uint32_t otac_t0 = 0;
static char otac_pin[8];

static void new_pin(char *out) { snprintf(out, 7, "%06lu", (unsigned long)(esp_random() % 1000000UL)); }

static void upd_panel_cb(lv_event_t *) {
  new_pin(s_otaPin);
  s_otaMagic = OTA_MAGIC;
  cfg_save();
  lv_label_set_text(lbl_upd_info, "REINICIANDO EN MODO ACTUALIZACI\xC3\x93N...");
  lv_refr_now(NULL);
  Con.println("[OTA] Reinicio en modo actualizacion del panel");
  delay(300);
  ESP.restart();
}

static void otac_refresh(lv_timer_t *) {
  CoproInfo i;
  copro_info(&i);
  const char *t;
  if (i.present && (i.flags & copro::F_OTA_LINK)) otac_seen_link = true;
  // Al empezar a grabar, el coprocesador suelta el I2C (no puede atenderlo) hasta reiniciarse
  if (!i.present && otac_seen_link) t = "#00E5FF GRABANDO EL FIRMWARE...#";
  else if (!i.present) t = "#FFA000 SIN RESPUESTA DEL COPROCESADOR#";
  else if (i.flags & copro::F_OTA_LINK) t = "#00E5FF NAVEGADOR CONECTADO: RECIBIENDO#";
  else if (i.flags & copro::F_OTA) t = "ESPERANDO AL NAVEGADOR";
  else if (i.session != otac_session) t = "#00C853 EL COPROCESADOR HA REINICIADO#";
  else if (millis() - otac_t0 > 3000) t = "#FF1744 NO ENTRA EN MODO ACTUALIZACI\xC3\x93N#";
  else t = "PREPARANDO...";
  static const char *shown = NULL;
  if (t != shown) { shown = t; lv_label_set_text(lbl_otac_state, t); }
}

static void upd_copro_cb(lv_event_t *) {
  CoproInfo i;
  copro_info(&i);
  if (!i.present) { lv_label_set_text(lbl_upd_info, "#FF1744 SIN COPROCESADOR#"); return; }
  new_pin(otac_pin);
  otac_session = i.session;
  otac_seen_link = false;
  otac_t0 = millis();
  copro_ota(otac_pin);
  lv_label_set_text(lbl_otac_pin, otac_pin);
  lv_label_set_text(lbl_otac_state, "PREPARANDO...");
  if (!otac_timer) otac_timer = lv_timer_create(otac_refresh, 300, NULL);
  go(scr_ota_copro);
}

static void otac_back_cb(lv_event_t *) {
  copro_ota(NULL);                         // sale del modo actualizacion (reinicia si no lo ha hecho ya)
  if (otac_timer) { lv_timer_del(otac_timer); otac_timer = NULL; }
  go(scr_update);
}

static void ota_cancel_cb(lv_event_t *) { g_otaCancel = true; }

// Instrucciones, PIN y estado: comun a las dos pantallas de actualizacion
static void ota_body(lv_obj_t *s, const char *dev, lv_obj_t **pin, lv_obj_t **state) {
  char b[96];
  snprintf(b, sizeof(b), "EN CHROME, ABRE LA P\xC3\x81GINA, ELIGE\n\xC2\xAB%s\xC2\xBB Y ESCRIBE ESTE PIN:", dev);
  lv_obj_t *l = mk_label(s, &font_bebas_56, C_WHITE, b);
  lv_obj_set_pos(l, 30, 125);
  *pin = mk_label(s, &font_bebas_200, C_YELLOW, "000000");
  lv_obj_set_width(*pin, SCR_W);
  lv_obj_set_style_text_align(*pin, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(*pin, 0, 262);
  *state = mk_label(s, &font_bebas_56, C_WHITE, "");
  lv_label_set_recolor(*state, true);
  lv_obj_set_pos(*state, 30, 425);
}

static void build_update() {
  scr_update = mk_screen();
  mk_header(scr_update, "ACTUALIZAR", back_settings_cb);
  lv_obj_t *l = mk_label(scr_update, &font_bebas_56, C_WHITE,
    "PANEL V" FW_VERSION ". POR BLUETOOTH, DESDE CHROME\n"
    "(PC O ANDROID) CON LA P\xC3\x81GINA DE ACTUALIZACI\xC3\x93N.");
  lv_obj_set_pos(l, 30, 125);
  mk_btn(scr_update, 30, 290, 470, 135, &font_bebas_96, "PANEL", upd_panel_cb, 0);
  mk_btn(scr_update, 524, 290, 470, 135, &font_bebas_96, "COPROCESADOR", upd_copro_cb, 1);
  lbl_upd_info = mk_label(scr_update, &font_bebas_56, C_WHITE, "");
  lv_label_set_recolor(lbl_upd_info, true);
  lv_obj_set_pos(lbl_upd_info, 30, 460);

  scr_ota_copro = mk_screen();
  mk_header(scr_ota_copro, "COPROCESADOR", otac_back_cb);
  ota_body(scr_ota_copro, "DotCopro-OTA", &lbl_otac_pin, &lbl_otac_state);
}

// Pantalla del modo actualizacion del panel (solo en ese arranque)
static void build_ota_panel() {
  scr_ota = mk_screen();
  lv_obj_t *t = mk_label(scr_ota, &font_bebas_96, C_WHITE, "ACTUALIZAR PANEL");
  lv_obj_set_pos(t, 30, 8);
  mk_btn(scr_ota, 764, 10, 240, 100, &font_bebas_56, "CANCELAR", ota_cancel_cb, 0);
  ota_body(scr_ota, "DotPanel-OTA", &lbl_ota_pin, &lbl_ota_state);
  lv_label_set_text(lbl_ota_pin, g_otaBoot ? s_otaPin : "000000");   // fuera del modo, s_otaPin es basura
  bar_ota = lv_bar_create(scr_ota);
  lv_obj_set_size(bar_ota, SCR_W - 60, 36);
  lv_obj_set_pos(bar_ota, 30, 515);
  lv_bar_set_range(bar_ota, 0, 100);
  lv_obj_set_style_bg_color(bar_ota, lv_color_hex(C_GRID), LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar_ota, lv_color_hex(C_GREEN), LV_PART_INDICATOR);
}

static void panel_ota_status(BleOtaState st, uint32_t done, uint32_t total) {
  static int lastPct = -2;
  const int pct = (st == BLE_OTA_RECEIVING && total) ? (int)((uint64_t)done * 100 / total) : -1;
  if (st == BLE_OTA_RECEIVING && pct == lastPct) return;   // la pantalla cambia solo con cada 1 %
  lastPct = pct;
  if (!lvgl_port_lock(200)) return;
  char b[48];
  if (pct >= 0) snprintf(b, sizeof(b), "#00E5FF RECIBIENDO %d %%#", pct);
  else if (st == BLE_OTA_DONE) snprintf(b, sizeof(b), "#00C853 %s#", ble_ota_state_text(st));
  else if (st >= BLE_OTA_WRONG_PIN) snprintf(b, sizeof(b), "#FF1744 %s#", ble_ota_state_text(st));
  else snprintf(b, sizeof(b), "%s", ble_ota_state_text(st));
  lv_label_set_text(lbl_ota_state, b);
  lv_bar_set_value(bar_ota, pct >= 0 ? pct : (st == BLE_OTA_DONE ? 100 : 0), LV_ANIM_OFF);
  lvgl_port_unlock();
}

// ---- Actualizacion del panel por WiFi (orden 'U'; panel_wifi_ota.h): otro arranque sin BLE
static const uint32_t WOTA_MAGIC = 0x0DA7F1F1u;
static RTC_NOINIT_ATTR uint32_t s_wotaMagic;
static bool g_wotaBoot = false;
static lv_obj_t *scr_wota, *lbl_wota_state, *bar_wota;

static void build_wota_panel() {
  scr_wota = mk_screen();
  lv_obj_t *t = mk_label(scr_wota, &font_bebas_96, C_WHITE, "ACTUALIZAR PANEL");
  lv_obj_set_pos(t, 30, 8);
  mk_btn(scr_wota, 764, 10, 240, 100, &font_bebas_56, "CANCELAR", ota_cancel_cb, 0);
  lv_obj_t *w = mk_label(scr_wota, &font_bebas_56, C_CYAN, "POR WIFI");
  lv_obj_set_pos(w, 30, 120);
  lbl_wota_state = mk_label(scr_wota, &font_bebas_56, C_WHITE, "PREPARANDO...");
  lv_label_set_recolor(lbl_wota_state, true);
  lv_label_set_long_mode(lbl_wota_state, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lbl_wota_state, SCR_W - 60);
  lv_obj_set_pos(lbl_wota_state, 30, 240);
  bar_wota = lv_bar_create(scr_wota);
  lv_obj_set_size(bar_wota, SCR_W - 60, 36);
  lv_obj_set_pos(bar_wota, 30, 515);
  lv_bar_set_range(bar_wota, 0, 100);
  lv_obj_set_style_bg_color(bar_wota, lv_color_hex(C_GRID), LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar_wota, lv_color_hex(C_GREEN), LV_PART_INDICATOR);
}

static void wota_status(const char *txt, int pct) {
  if (!lvgl_port_lock(200)) return;
  lv_label_set_text(lbl_wota_state, txt);
  lv_bar_set_value(bar_wota, pct < 0 ? 0 : pct, LV_ANIM_OFF);
  lvgl_port_unlock();
}

static void wota_request() {
  if (!wota_has_creds()) { Con.println("[WOTA] sin WiFi en el panel: primero 'N<red>|<clave>'"); return; }
  s_wotaMagic = WOTA_MAGIC;
  cfg_save();
  Con.println("[WOTA] Reinicio en modo actualizacion por WiFi");
  delay(300);
  ESP.restart();
}

// Bucle del modo actualizacion del panel: no vuelve (reinicia al terminar, al cancelar o a los 5 min)
static void panel_ota_loop() {
  BleOtaConfig c;
  c.name = "DotPanel-OTA";
  c.pin = s_otaPin;
  c.tag = FW_TAG;
  c.idleMs = 300000UL;
  c.cancel = [] { return (bool)g_otaCancel; };
  c.status = panel_ota_status;
  ble_ota_run(c);
  Con.println("[OTA] Fin del modo actualizacion: reiniciando");
  delay(200);
  ESP.restart();
}

// ================================================================ comprobacion de recortes (comando 'C')
// Recorre todas las pantallas con los textos del peor caso y avisa de:
//  - objetos o textos que se salen de la pantalla,
//  - textos mas anchos o altos que su etiqueta o su boton,
//  - solapes entre elementos de la misma pantalla.
static int chk_err, chk_margin;
static const char *chk_scr;
static bool chk_is_label(lv_obj_t *o) { return lv_obj_check_type(o, &lv_label_class); }
// Caja que ocupa de verdad: la del texto en las etiquetas, el objeto en lo demas
static void chk_box(lv_obj_t *o, lv_area_t *b) {
  lv_obj_get_coords(o, b);
  if (!chk_is_label(o)) return;
  const lv_font_t *f = lv_obj_get_style_text_font(o, LV_PART_MAIN);
  lv_point_t sz;
  lv_txt_get_size(&sz, lv_label_get_text(o), f, lv_obj_get_style_text_letter_space(o, LV_PART_MAIN),
                  lv_obj_get_style_text_line_space(o, LV_PART_MAIN), LV_COORD_MAX,
                  lv_label_get_recolor(o) ? LV_TEXT_FLAG_RECOLOR : LV_TEXT_FLAG_NONE);
  int cw = lv_area_get_width(b);
  lv_text_align_t al = lv_obj_get_style_text_align(o, LV_PART_MAIN);
  int x = b->x1;
  if (al == LV_TEXT_ALIGN_CENTER) x += (cw - sz.x) / 2;
  else if (al == LV_TEXT_ALIGN_RIGHT) x += cw - sz.x;
  b->x1 = x; b->x2 = x + sz.x - 1;
  // Vertical: tinta real de los glifos (la caja de linea tiene margen arriba y abajo)
  const char *t = lv_label_get_text(o);
  int lh = lv_font_get_line_height(f), bl = f->base_line;
  int top = lh, bot = 0, lines = 1;
  uint32_t i = 0;
  while (t[i]) {
    uint32_t cp = _lv_txt_encoded_next(t, &i);
    if (cp == '\n') { lines++; continue; }
    lv_font_glyph_dsc_t g;
    if (!lv_font_get_glyph_dsc(f, &g, cp, 0) || g.box_h == 0) continue;
    top = min(top, lh - bl - (g.box_h + g.ofs_y));
    bot = max(bot, lh - bl - g.ofs_y);
  }
  if (bot == 0) { top = 0; bot = sz.y; }
  int y0 = b->y1;
  b->y1 = y0 + top;
  b->y2 = y0 + (lines - 1) * (lh + lv_obj_get_style_text_line_space(o, LV_PART_MAIN)) + bot - 1;
}
static const char *chk_name(lv_obj_t *o) {
  static char n[48];
  if (chk_is_label(o)) {
    snprintf(n, sizeof(n), "'%s'", lv_label_get_text(o));
    for (char *p = n; *p; p++) if (*p == '\n') *p = '|';
  } else if (lv_obj_get_child_cnt(o) && chk_is_label(lv_obj_get_child(o, 0))) {
    snprintf(n, sizeof(n), "[%s]", lv_label_get_text(lv_obj_get_child(o, 0)));
  } else snprintf(n, sizeof(n), "<obj>");
  return n;
}
static void chk_fail(const char *what, lv_obj_t *o, const lv_area_t *b) {
  chk_err++;
  Con.printf("[CHK] %-10s %s %s  (%d,%d)-(%d,%d)\n", chk_scr, what, chk_name(o), b->x1, b->y1, b->x2, b->y2);
}
static void chk_obj(lv_obj_t *o, const lv_area_t *parent) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
  lv_area_t b;
  chk_box(o, &b);
  if (b.x1 < 0 || b.y1 < 0 || b.x2 >= SCR_W || b.y2 >= SCR_H) chk_fail("FUERA DE PANTALLA", o, &b);
  else if (chk_margin && !parent &&
           (b.x1 < chk_margin || b.y1 < chk_margin || b.x2 >= SCR_W - chk_margin || b.y2 >= SCR_H - chk_margin))
    chk_fail("BAJO EL MARCO", o, &b);
  if (parent && (b.x1 < parent->x1 || b.y1 < parent->y1 || b.x2 > parent->x2 || b.y2 > parent->y2))
    chk_fail("NO CABE EN SU BOTON", o, &b);
  if (chk_is_label(o)) {
    lv_area_t c; lv_obj_get_coords(o, &c);
    if (lv_area_get_width(&b) > lv_area_get_width(&c) || lv_area_get_height(&b) > lv_area_get_height(&c))
      chk_fail("TEXTO RECORTADO", o, &b);
  }
  lv_area_t me; lv_obj_get_coords(o, &me);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) chk_obj(lv_obj_get_child(o, i), &me);
}
// Solapes permitidos: el marco de alerta y lo que va encima de la grafica a proposito
static bool chk_ok_overlap(lv_obj_t *a, lv_obj_t *b) {
  for (lv_obj_t *f : frame) if (a == f || b == f) return true;
  if (a == canvas || b == canvas) {
    lv_obj_t *o = (a == canvas) ? b : a;
    return o == lbl_dot || o == lbl_app || o == lbl_bat || o == lbl_dotbat || o == bat_icon || o == lbl_dbg ||
           o == lbl_guide;
  }
  return false;
}
static void chk_screen(lv_obj_t *s, const char *name) {
  chk_scr = name;
  chk_margin = (s == scr_main) ? BORDER : 0;   // el marco de alerta tapa 14 px por lado
  lv_obj_update_layout(s);
  uint32_t n = lv_obj_get_child_cnt(s);
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t *o = lv_obj_get_child(s, i);
    bool fr = false;
    for (lv_obj_t *f : frame) if (o == f) fr = true;
    if (!fr) chk_obj(o, nullptr);
  }
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t *a = lv_obj_get_child(s, i);
    if (lv_obj_has_flag(a, LV_OBJ_FLAG_HIDDEN)) continue;
    lv_area_t ba; chk_box(a, &ba);
    for (uint32_t j = i + 1; j < n; j++) {
      lv_obj_t *b = lv_obj_get_child(s, j);
      if (lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN) || chk_ok_overlap(a, b)) continue;
      lv_area_t bb, x; chk_box(b, &bb);
      if (_lv_area_intersect(&x, &ba, &bb)) {
        chk_err++;
        Con.printf("[CHK] %-10s SOLAPE %s", chk_scr, chk_name(a));
        Con.printf(" con %s  (%d,%d)-(%d,%d)\n", chk_name(b), x.x1, x.y1, x.x2, x.y2);
      }
    }
  }
}
static void check_all() {
  chk_err = 0;
  Cfg saved = cfg;
  char t[SEG_MAX + 1];
  // Pantalla principal: los dos disenos, cada modo, textos del peor caso
  for (uint8_t lay = 0; lay < 2; lay++)
    for (uint8_t m = 0; m < N_MODES; m++) {
      cfg.layout = lay; cfg.mode = m; cfg.debug = 1;
      update_captions(); apply_layout(); update_status();
      lv_obj_clear_flag(lbl_app, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(lbl_dbg, "LAT999 REF999 RAM999K");
      // las dos baterías en su peor caso
      show_obj(lbl_bat, true); show_obj(bat_icon, true); show_obj(lbl_dotbat, true);
      lv_label_set_text(lbl_bat, "100%"); lv_label_set_text(lbl_dotbat, "100%");
      flow_show(-12.5f);
      lv_label_set_text(lbl_temp, "100.0\xC2\xB0" "C");
      lv_label_set_text(lbl_tgt, m == M_POUR ? "BLOOM 150G" : "OBJ 99.9");
      if (m == M_ESP || m == M_AERO) lv_obj_add_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);   // en la receta, la lista la tapa
      if (m == M_POUR) {   // pour-over guiado: el paso más largo y la lista de pasos del peor caso
        lv_label_set_text(cap_w, "5/10 CAFE MOLIDO");
        lv_obj_add_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);   // al pesar, la lista tapa la línea de depuración
        lv_obj_clear_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
        static const char worstA[GUIDE_LINES][GUIDE_LINE_LEN] = {
            "#00C853 VASO 999.9G    GRANOS 99.9G#", "#00C853 SERVER 999.9G    V60 999.9G#",
            "> QUITA EL VASO Y PON EL SERVER", "#FF1744 CAF\xC3\x89 EN EL FILTRO: NO SE VUELVE#"};
        static const char worstB[GUIDE_LINES][GUIDE_LINE_LEN] = {
            "> QUITA EL VASO Y PON EL SERVER", "#FF1744 CAF\xC3\x89 EN EL FILTRO: NO SE VUELVE#", "", ""};
        guide_set(lay ? worstB[0] : worstA[0]);
      }
      for (const char *w : {"-99.9", "-999", "2000"}) {
        for (const char *r : {"99.9", "-.-"}) {
          strcpy(t, w); seg_set(&seg_w, t);
          seg_set(&seg_t, "99:59");
          seg_set(&seg_r, r);
          char nm[16]; snprintf(nm, sizeof(nm), "MAIN %c/%s", lay ? 'B' : 'A', MODE_NAME[m]);
          chk_screen(scr_main, nm);
        }
      }
      if (m == M_POUR) {
        // Preparando: sin lista; la fila de abajo y los botones con sus textos más largos
        lv_obj_add_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
        for (const char *g : {"OBJ 1200", "BLOOM 120G", "FALTA 1200", "BL 59:59", "DD 59:59", "SACA V60",
                              "YIELD 1200", "NO VUELVE", "NO TARA"}) {
          lv_label_set_text(lbl_tgt, g); chk_screen(scr_main, "MAIN tgt");
        }
        flow_text("BL 59:59");
        for (const char *bt : {"SIGUE >", "VERTER", "FIN >", "SECO >", "LISTO >", "OTRO >"}) {
          lv_label_set_text(lbl_timer_btn, bt); chk_screen(scr_main, "MAIN botones");
        }
        lv_label_set_text(lbl_btn0, "TARA?");
        lv_label_set_text(lbl_btn2, "ATR\xC3\x81S");
        chk_screen(scr_main, "MAIN botones");
        lv_label_set_text(lbl_btn0, "TARA");
        lv_label_set_text(lbl_btn2, "RECETA");
      }
      if (m == M_ESP || m == M_AERO) {   // espresso / AeroPress guiados: las líneas y textos más largos
        lv_label_set_text(cap_w, m == M_ESP ? "4/8 CAFE MOLIDO" : "3/11 VASO MOLINO");
        lv_obj_add_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
        static const char *const lines[] = {
            "#00C853 GRANOS 99.9G    MOLIDO 99.9G (RET -9.9)#",
            "> QUITA EL DOSIFICADOR Y PON EL VASO",
            "> PREPARA EL PUCK Y EL PORTAFILTRO",
            "> QUITA LA TAZA: AEROPRESS INVERTIDA",
            "RECETA 30.0G  1:20.0  >  600G  \xC2\xB7  600 S",
            "RETENCI\xC3\x93N -9.9G  \xC2\xB7  SIGUE > EMPIEZA",
            "#FF1744 EL CAF\xC3\x89 YA SALI\xC3\x93: NO SE VUELVE#",
            "#FFA000 \xC2\xBF" "DOSIS RARA? SIGUE > LA CONFIRMA#",
            "#00C853 AEROPRESS N.\xC2\xBA 999  \xC2\xB7  TOTAL 59:59#", "INFUSI\xC3\x93N 59:59  \xC2\xB7  PRENSADO 59:59",
            "#00C853 SHOT N.\xC2\xBA 999  \xC2\xB7  59:59  \xC2\xB7  FIN SOLO#",
            "AGUA 600G  1:20.0  \xC2\xB7  BEBIDA 599.9G",
            "BEBIDA 99.9G  1:9.99  \xC2\xB7  GOTEO -9.9G",
            "DOSIS 30.0G  \xC2\xB7  RETENCI\xC3\x93N -9.9G"};
        for (const char *l : lines) {
          static char gg[GUIDE_LINES][GUIDE_LINE_LEN];
          for (int i = 0; i < GUIDE_LINES; i++) snprintf(gg[i], GUIDE_LINE_LEN, "%s", l);
          guide_set(gg[0]);
          char nm[16]; snprintf(nm, sizeof(nm), "MAIN %c/%s", lay ? 'B' : 'A', MODE_NAME[m]);
          chk_screen(scr_main, nm);
        }
        lv_obj_add_flag(lbl_guide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(lbl_dbg, LV_OBJ_FLAG_HIDDEN);
        for (const char *g : {"FALTA 99.9", "FALTA 600", "AGUA 600G", "INF 10:00", "\xC2\xA1PRENSA!", "DESPACIO",
                              "BEBIDA 600", "TAZA SOLA", "SACA AERO", "GOTEO", "SIN AGUA", "NO VUELVE", "DOSIS 30.0"}) {
          lv_label_set_text(lbl_tgt, g); chk_screen(scr_main, "MAIN tgt");
        }
        for (const char *bt : {"INICIO", "PARAR", "GOTEO", "TAZA >", "FIN >", "LISTO >", "OTRO >"}) {
          lv_label_set_text(lbl_timer_btn, bt); chk_screen(scr_main, "MAIN botones");
        }
        lv_label_set_text(cap_w, "BEBIDA \xC2\xB7 G"); chk_screen(scr_main, "MAIN titulo");
      }
    }
  chk_screen(scr_menu, "MENU");
  // Recetas con los valores maximos
  for (uint8_t m = 0; m < N_MODES; m++) {
    cfg.mode = m;
    cfg.esp_dose = cfg.wen_dose = 30; cfg.esp_ratio = cfg.wen_ratio = 4;
    cfg.pour_dose = 60; cfg.pour_ratio = 20; cfg.pour_bloom_g = 150; cfg.pour_bloom_s = 120;
    cfg.aero_dose = 30; cfg.aero_ratio = 20; cfg.aero_steep_s = 600; cfg.aero_inv = 1;
    build_recipe();
    char nm[16]; snprintf(nm, sizeof(nm), "RECETA %s", MODE_NAME[m]);
    chk_screen(scr_recipe, nm);
  }
  cfg = saved;
  chk_screen(scr_settings, "AJUSTES");
  cfg.debug = 1; display_refresh(); lv_label_set_text(lbl_bright, "100%");
  chk_screen(scr_display, "PANTALLA");
  lv_label_set_text(lbl_scale_info, "DOT: DESCONECTADA\nMAC: (ninguna guardada)\n"
                    "PUENTE: APAGADO  \xC2\xB7  BOOKOO_SC_U 3ABE14\nWENDOUGEE: ESPERANDO");
  lv_label_set_text(lbl_release_btn, "RECONECTAR");
  lv_label_set_text(lbl_forget_btn, "\xC2\xBFSEGURO? TOCA OTRA VEZ");
  chk_screen(scr_scale, "BASCULA");
  lv_label_set_text(lbl_scale_info, "DOT: CONECTADA\nMAC: AA:BB:CC:DD:EE:FF\n"
                    "PUENTE: ACTIVO  \xC2\xB7  BOOKOO_SC_U 3ABE14\nWENDOUGEE: CONECTADA");
  chk_screen(scr_scale, "BASCULA");
  chk_screen(scr_timer, "TIMER");
  chk_screen(scr_sound, "SONIDO");
  chk_screen(scr_update, "ACTUALIZAR");
  if (!scr_ota) build_ota_panel();
  lv_label_set_text(lbl_ota_pin, "888888");
  lv_label_set_text(lbl_ota_state, "#FF1744 ERROR: NO SE HA INSTALADO#");
  chk_screen(scr_ota, "ACTUALIZAR PANEL");
  lv_label_set_text(lbl_otac_pin, "888888");
  lv_label_set_text(lbl_otac_state, "#FF1744 NO ENTRA EN MODO ACTUALIZACIÓN#");
  lv_label_set_text(lbl_upd_info, "REINICIANDO EN MODO ACTUALIZACIÓN...");
  chk_screen(scr_ota_copro, "COPROCESADOR");
  lv_label_set_text(lbl_upd_info, "");
  // Restaurar
  cfg = saved;
  cache_f[0] = cache_T[0] = cache_tgt[0] = cache_dot[0] = cache_app[0] = cache_bat[0] = cache_dotbat[0] = 0;
  cur_bat_col = cur_dotbat_col = 0;
  cur_fill_w = -1;
  cache_temp[0] = 0;   // temp_refresh() la vuelve a escribir con su color
  cur_temp_col = 0;
  lv_label_set_text(lbl_temp, "--.-\xC2\xB0" "C");
  flow_show(0.0f);
  update_captions(); apply_layout(); update_status(); update_target_label();
  display_refresh(); scale_refresh(); build_recipe();
  seg_set(&seg_w, "--.-"); seg_set(&seg_t, "0:00"); seg_set(&seg_r, "-.-");
  Con.printf("[CHK] fin: %d problema(s)\n", chk_err);
}

static bool g_wdump = false;

// ================================================================ arranque
#define RGB_PANEL_CORE 1   // en el nucleo 0 hubo mucho parpadeo (ui_test_01 v0.3)
static esp_lcd_panel_handle_t g_panel = NULL;
static void panel_init_task(void *arg) {
  g_panel = waveshare_esp32_s3_rgb_lcd_init();
  xTaskNotifyGive((TaskHandle_t)arg);
  vTaskDelete(NULL);
}

void setup() {
  Serial.begin(921600);
  Con.begin();   // consola: USB y, sin cable, el PC por el coprocesador (panel_console.h)
  delay(100);
  Con.println("\n[UI] Timemore Dot Panel v" FW_VERSION " arrancando");
  pourGuide.setHost(&panelPourHost);   // pour-over guiado del núcleo
  esp_load();                          // espresso y AeroPress guiados: vasos y retención de la NVS
  cfg_load();
  Con.printf("[CFG] modo %s, brillo %u, dise\xC3\xB1o %c\n", MODE_NAME[cfg.mode], cfg.bright,
                cfg.layout ? 'B' : 'A');

  static esp_lcd_touch_handle_t tp_handle = NULL;
  tp_handle = touch_gt911_init();
  xTaskCreatePinnedToCore(panel_init_task, "rgb_init", 8192, xTaskGetCurrentTaskHandle(), 5, NULL, RGB_PANEL_CORE);
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  wavesahre_rgb_lcd_bl_on();
  set_brightness(cfg.bright);
  ESP_ERROR_CHECK(lvgl_port_init(g_panel, tp_handle));

  if (s_otaMagic == OTA_MAGIC) {     // reinicio pedido desde AJUSTES > ACTUALIZAR > PANEL
    s_otaMagic = 0;
    s_otaPin[6] = 0;
    g_otaBoot = true;
    if (lvgl_port_lock(-1)) { build_ota_panel(); lv_scr_load(scr_ota); lvgl_port_unlock(); }
    Con.println("[OTA] Arranque en modo actualizacion (sin la Dot ni el coprocesador)");
    return;                          // loop() atiende la subida
  }
  if (s_wotaMagic == WOTA_MAGIC) {    // orden 'U': actualizacion por WiFi, sin BLE
    s_wotaMagic = 0;
    g_wotaBoot = true;
    if (lvgl_port_lock(-1)) { build_wota_panel(); lv_scr_load(scr_wota); lvgl_port_unlock(); }
    copro_begin();                   // solo para la consola por WiFi (via coprocesador)
    Con.println("[WOTA] Arranque en modo actualizacion por WiFi (sin la Dot)");
    return;                          // loop() atiende la subida
  }

  if (lvgl_port_lock(-1)) {
    build_main();
    build_menu();
    scr_recipe = mk_screen();
    build_settings();
    build_display();
    build_scale();
    build_timer();
    build_sound();
    build_update();
    lv_scr_load(scr_main);
    lv_timer_create(data_cb, 10, NULL);
    lv_timer_create(sim_cb, 100, NULL);
    lv_timer_t *refr = _lv_disp_get_refr_timer(lv_disp_get_default());
    lv_timer_set_period(refr, 10);       // 2026-12-17: 10 ms (antes 15); sin rayas
    refr->timer_cb = zone_refr_timer;    // medida por zonas (orden Z); sin Z, solo llama al de LVGL
    lvgl_port_unlock();
  }
  Con.printf("[UI] interfaz creada; heap interno libre %u KB\n",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  lvgl_port_set_wake_cb(on_sample_wake);
  bridge_set_sample_hook(sample_hook);
  bridge_begin(cfg.mode == M_WEN);
  copro_begin();   // el coprocesador (encoders, PT100, zumbador) por el I2C del táctil
  copro_set_volume(cfg.volume);
  Con.printf("[UI] puente iniciado; heap interno libre %u KB (min %u KB)\n",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
  wota_print();
}

// ================================================================ captura del framebuffer
static void fb_dump(int x, int y, int w, int h) {
  void *fb = NULL;
  esp_lcd_rgb_panel_get_frame_buffer(g_panel, 1, &fb);
  if (!lvgl_port_lock(1000)) return;
  Serial.printf("\nFBDUMP 0 %d %d %d %d\n", x, y, w, h);
  for (int r = 0; r < h; r++)
    Serial.write((const uint8_t *)fb + ((size_t)(y + r) * SCR_W + x) * 2, w * 2);
  Serial.flush();
  Serial.print("\nFBEND\n");
  lvgl_port_unlock();
}

// Captura por WiFi (orden P, tools/captura.ps1): por la consola del panel que pasa por el coprocesador.
// Comprimida en RLE (la interfaz es casi toda negra): trozos de [n 1..255][píxel RGB565, 2 bytes LE].
// Cabecera "FBRLE x y w h bytes suma", datos binarios y "FBEND"; suma = suma de los bytes de datos (32 bits).
static void fb_capture_remote() {
  if (!Con.remote()) { Con.println("[CAP] la P es para la consola por WiFi (tools/captura.ps1); por el USB: D"); return; }
  const size_t npx = (size_t)SCR_W * SCR_H;
  uint16_t *copy = (uint16_t *)heap_caps_malloc(npx * 2, MALLOC_CAP_SPIRAM);
  uint8_t *rle = (uint8_t *)heap_caps_malloc(npx * 3, MALLOC_CAP_SPIRAM);   // el peor caso: un trozo por píxel
  void *fb = nullptr;
  esp_lcd_rgb_panel_get_frame_buffer(g_panel, 1, &fb);
  if (!copy || !rle || !fb || !lvgl_port_lock(1000)) {
    Con.println("[CAP] sin memoria o sin pantalla");
    heap_caps_free(copy); heap_caps_free(rle);
    return;
  }
  const uint32_t t0 = millis();
  memcpy(copy, fb, npx * 2);   // con LVGL parado: la imagen de un solo instante
  lvgl_port_unlock();
  size_t len = 0;
  uint32_t sum = 0;
  for (size_t i = 0; i < npx;) {
    const uint16_t p = copy[i];
    size_t n = 1;
    while (n < 255 && i + n < npx && copy[i + n] == p) n++;
    rle[len++] = (uint8_t)n;
    rle[len++] = (uint8_t)(p & 0xFF);
    rle[len++] = (uint8_t)(p >> 8);
    i += n;
  }
  for (size_t i = 0; i < len; i++) sum += rle[i];
  heap_caps_free(copy);
  char hdr[64];
  const int hl = snprintf(hdr, sizeof(hdr), "\nFBRLE 0 0 %d %d %u %lu\n", SCR_W, SCR_H, (unsigned)len, (unsigned long)sum);
  Con.beginRaw();
  bool ok = Con.sendRaw((const uint8_t *)hdr, hl, 2000);
  for (size_t off = 0; ok && off < len; off += 4096) ok = Con.sendRaw(rle + off, min((size_t)4096, len - off), 5000);
  if (ok) ok = Con.sendRaw((const uint8_t *)"\nFBEND\n", 7, 2000);
  Con.endRaw();
  heap_caps_free(rle);
  Serial.printf("[CAP] captura por WiFi: %u bytes, %s en %lu ms\n", (unsigned)len, ok ? "enviada" : "CORTADA",
                (unsigned long)(millis() - t0));
}

void loop() {
  if (g_otaBoot) panel_ota_loop();   // no vuelve
  if (g_wotaBoot) wota_run(wota_status, &g_otaCancel);   // no vuelve
  while (Con.available()) {
    char c = Con.read();
    if (c == 'd') fb_dump(0, 280, SCR_W, 320);
    else if (c == 'D') fb_dump(0, 0, SCR_W, SCR_H);
    else if (c == 'P') fb_capture_remote();   // captura por WiFi (tools/captura.ps1)
    else if (c == 'w') {   // volcado: muestras, respuestas de la Dot, comandos, toques y pixeles del peso
      extern volatile bool g_bridgeTrace;
      g_wdump = !g_wdump;
      g_bridgeTrace = g_wdump;
      Con.printf("[W] volcado de muestras %s\n", g_wdump ? "ACTIVADO" : "desactivado");
    }
    else if (c == 'q') bridge_probe_dot();   // sonda: el tiempo hasta su respuesta mide la cola de la Dot
    else if (c == 'T') {                     // autotest del núcleo común (src/core, Timemore_Dot_Core)
      runSelfTests([](const char* line) { Con.println(line); });
    }
    else if (c == 'k') {                     // estado del enlace con el coprocesador
      CoproInfo i;
      copro_info(&i);
      Con.printf("[COP] %s  flags %02X  lecturas %lu  CRC mal %lu  NACK %lu  lectura max %lu us  sonda %s (raw %u, fallo %02X)\n",
                    i.present ? "PRESENTE" : "ausente", i.flags, (unsigned long)i.reads, (unsigned long)i.badCrc,
                    (unsigned long)i.nacks, (unsigned long)i.maxReadUs, g_temp.valid(millis()) ? "bien" : "sin lectura",
                    i.rtdRaw, i.probeFault);
      if (i.batt20mV) Con.printf("[COP] bateria %.2f V -> %u %% (filtrada %.2f V)\n", copro::battVolts(i.batt20mV),
                                    g_bat.percent(), g_bat.volts());
      else            Con.println("[COP] bateria: sin lectura (sin celda, interruptor abierto o USB)");
    }
    else if (c == 'K') {                     // traza de los encoders
      static bool tr = false;
      tr = !tr;
      copro_set_trace(tr);
      Con.printf("[COP] traza %s\n", tr ? "ACTIVADA" : "desactivada");
    }
    else if (c == 'b') copro_beep(copro::BEEP_TEST);   // prueba del zumbador
    else if (c == 'Z') { g_zone_dump = 40; Con.println("[Z] zonas de los 40 refrescos siguientes"); }
    else if (c == 'F') { bridge_forget_scale(); Con.println("[UI] bascula olvidada: se busca de nuevo"); }   // como AJUSTES > OLVIDAR
    else if (c == 'N') wota_set_creds(Con.readStringUntil('\n'));   // WiFi del panel: N<red>|<clave> (N sola: borra)
    else if (c == 'U') wota_request();   // actualizacion por WiFi: tools/subir_panel.ps1
    else if (c == 'W') {                               // volcar la caché del framebuffer a la PSRAM (diagnóstico)
      void *fb = nullptr;
      esp_lcd_rgb_panel_get_frame_buffer(g_panel, 1, &fb);
      const esp_err_t e = esp_cache_msync(fb, (size_t)SCR_W * SCR_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
      Con.printf("[UI] caché del framebuffer volcada (%s)\n", esp_err_to_name(e));
    }
    else if (c == 'I') {                               // repintar toda la pantalla (diagnóstico de restos en el panel)
      if (lvgl_port_lock(100)) { lv_obj_invalidate(lv_scr_act()); lvgl_port_unlock(); }
      Con.println("[UI] pantalla entera invalidada");
    }
    else if (c == 'R') { Con.println("[UI] reinicio"); Serial.flush(); esp_restart(); }   // vacia la cola de la Dot
    else if (c == 'x') {                               // liberar / reconectar la Dot
      if (bridge_scale_released()) { Con.println("[UI] reconectar Dot"); bridge_reconnect_scale(); }
      else { Con.println("[UI] liberar Dot"); bridge_release_scale(); }
    }
    else if (c == 'C') {                               // comprobar recortes y solapes
      if (lvgl_port_lock(1000)) { check_all(); lvgl_port_unlock(); }
    }
    else if (c == 'S') {
      g_sim = !g_sim;
      Con.printf("[UI] datos simulados %s\n", g_sim ? "ACTIVADOS" : "desactivados");
      if (lvgl_port_lock(100)) { timer_reset(); lvgl_port_unlock(); }
    }
    else if (c == '=' || c == '+' || c == '*') {      // báscula simulada a mano (como en el OLED)
      const float v = Con.parseFloat();
      if (lvgl_port_lock(200)) {
        if (c == '=' && v < 0) { g_msim = false; Con.println("[SIM] bascula simulada apagada"); }
        else if (c == '=') { g_msim = true; g_msim_w = g_msim_target = v; Con.printf("[SIM] peso %.1f g\n", v); }
        else if (c == '+') { if (!g_msim) { g_msim = true; g_msim_w = g_msim_target = cur_w; }
                             g_msim_target = g_msim_w + v; Con.printf("[SIM] vertido de %.1f g\n", v); }
        else if (v > 0.05f) { g_msim_rate = v; Con.printf("[SIM] caudal %.1f g/s\n", v); }
        lvgl_port_unlock();
      }
    }
    else if (c == '>' || c == '<' || c == '.') {      // botones de la guía simulados: SIGUE, ATRÁS, TARA
      if ((cfg.mode == M_POUR || esp_mode()) && lvgl_port_lock(200)) {
        if (cfg.mode == M_POUR) { if (c == '>') pour_next(); else if (c == '<') pour_back(); else pour_tare(); }
        else                    { if (c == '>') esp_next();  else if (c == '<') esp_back();  else esp_tare(); }
        lvgl_port_unlock();
      }
    }
    else if (c == ':' || c == ';') {                  // encoder simulado en espresso / AeroPress: clic y 2 clics
      if (esp_mode() && lvgl_port_lock(200)) {
        if (c == ':') esp_knob_click(); else esp_knob_double();
        lvgl_port_unlock();
      }
    }
    else if (c == 'v') {                               // vasos recordados y retención (para simular sin avisos)
      float r = 0;
      const uint8_t n = espGuide.retentionAvg(&r);
      const core::EspGuideState &st = espGuide.state();
      Con.printf("[ESPG] Vasos: dosificador %.1f g, molino %.1f g, taza %.1f g, taza AeroPress %.1f g | "
                    "retencion media %+.1f g (%u cafes)\n", st.knownDoser, st.knownGrinder, st.knownCup,
                    st.knownCupA, n ? r : 0.0f, n);
    }
    else if (c == 'L') {                               // diseño A / B (pruebas y capturas)
      if (lvgl_port_lock(200)) { cfg.layout = !cfg.layout; apply_layout(); update_captions(); cfg_dirty = true; cfg_save(); lvgl_port_unlock(); }
    }
    else if (c == 'M') {                               // cambiar de modo (pruebas)
      if (lvgl_port_lock(100)) { set_mode((cfg.mode + 1) % N_MODES); lvgl_port_unlock(); }
    }
    else if (c == 'n') {                               // recorrer las pantallas (pruebas)
      static int k = 0;
      if (lvgl_port_lock(100)) {
        lv_obj_t *all[] = {scr_main, scr_menu, scr_recipe, scr_settings, scr_display, scr_scale,
                           scr_timer, scr_update, scr_sound};
        k = (k + 1) % 9;
        if (all[k] == scr_recipe) build_recipe();
        go(all[k]);
        lvgl_port_unlock();
      }
    }
    else bridge_serial_cmd(c);
  }
  bridge_poll();

  // Volcado 'w': una linea por muestra (llegada en ms, peso, trama cruda)
  // y una marca TOQUE cada vez que se toca la pantalla (para sincronizar con el
  // momento fisico en que se apoya el peso).
  if (g_wdump) {
    static bool was_pressed = false;
    lv_indev_t *id = lv_indev_get_next(NULL);
    bool pr = id && id->proc.state == LV_INDEV_STATE_PRESSED;
    if (pr && !was_pressed)
      Con.printf("[W] %lu ms  TOQUE ------------------------------\n",
                    (unsigned long)(esp_timer_get_time() / 1000));
    was_pressed = pr;
    // Respuestas de la Dot (tramas que no son peso)
    extern volatile uint8_t g_otherFrame[8][20];
    extern volatile uint8_t g_otherLen[8];
    extern volatile uint32_t g_otherUs[8];
    extern volatile uint32_t g_otherHead;
    static uint32_t other_tail = 0;
    while (other_tail != g_otherHead) {
      uint8_t k = other_tail % 8;
      char hex[64]; int n = 0;
      for (int i = 0; i < g_otherLen[k] && n < 60; i++) n += snprintf(hex + n, sizeof(hex) - n, "%02X ", g_otherFrame[k][i]);
      Con.printf("[W] %lu ms  RX RESPUESTA %s\n", (unsigned long)(g_otherUs[k] / 1000), hex);
      other_tail++;
    }
    // Pixeles del numero del peso en el framebuffer (lo que lee el panel):
    // anota el momento en que cambian de verdad.
    static uint32_t last_hash = 0;
    void *fbp = NULL;
    esp_lcd_rgb_panel_get_frame_buffer(g_panel, 1, &fbp);
    if (fbp) {
      const uint16_t *fb = (const uint16_t *)fbp;
      uint32_t h = 2166136261u;
      int y0 = cfg.layout ? 62 : 66, y1 = cfg.layout ? 300 : 210, x1 = cfg.layout ? 614 : 352;
      for (int y = y0; y < y1; y += 3)
        for (int x = 14; x < x1; x += 3) h = (h ^ fb[y * SCR_W + x]) * 16777619u;
      if (h != last_hash) {
        if (last_hash) Con.printf("[W] %lu ms  PIXELES DEL PESO CAMBIAN\n",
                                     (unsigned long)(esp_timer_get_time() / 1000));
        last_hash = h;
      }
    }
    static uint32_t last_seq = 0;
    BridgeSample s;
    bridge_get_sample(&s);
    if (s.seq != last_seq) {
      last_seq = s.seq;
      extern volatile uint8_t g_lastFrame[24];
      extern volatile uint8_t g_lastFrameLen;
      char hex[80]; int k = 0;
      for (int i = 0; i < g_lastFrameLen && k < 76; i++) k += snprintf(hex + k, sizeof(hex) - k, "%02X ", g_lastFrame[i]);
      Con.printf("[W] %lu ms  seq %lu  peso %.1f  | %s\n", (unsigned long)(s.arrival_us / 1000),
                    (unsigned long)s.seq, s.weight, hex);
    }
  }

  // Linea de depuracion y estadisticas (1 s)
  static uint32_t last = 0;
  if (millis() - last >= 1000) {
    uint32_t dt = millis() - last;
    last = millis();
    uint32_t c = g_refr_count, s = g_refr_ms_sum, m = g_refr_ms_max;
    uint32_t px = g_refr_px_sum, bmp = g_bmp_us_sum;
    uint32_t ln = g_lat_n, lsum = g_lat_us_sum, lmax = g_lat_us_max;
    g_refr_count = 0; g_refr_ms_sum = 0; g_refr_ms_max = 0; g_refr_px_sum = 0;
    g_wait_us_sum = 0; g_bmp_us_sum = 0;
    g_lat_n = 0; g_lat_us_sum = 0; g_lat_us_max = 0;
    unsigned lat = ln ? lsum / ln / 1000 : 0;
    unsigned heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
    if (cfg.debug && lvgl_port_lock(50)) {
      char b[64];
      snprintf(b, sizeof(b), "LAT%u REF%u RAM%uK", lat, c ? (unsigned)(s / c) : 0, heap);   // corto: cabe junto a DOT en el diseño B
      lv_label_set_text(lbl_dbg, b);
      lvgl_port_unlock();
    }
    static uint8_t every5 = 0;
    if (++every5 >= 5) {
      every5 = 0;
      // por refresco: pixeles redibujados y tiempo copiando al framebuffer (PSRAM)
      Con.printf("[PANEL] refresco %u ms (max %u), %.1f/s, %u kpx, copia %.1f ms | latencia muestra->pantalla %u ms "
                    "(max %u, n=%u) | heap int %u KB | modo %s\n",
                    c ? (unsigned)(s / c) : 0, (unsigned)m, c * 1000.0f / dt, c ? (unsigned)(px / c / 1000) : 0,
                    c ? bmp / 1000.0f / c : 0.0f, lat, (unsigned)(lmax / 1000), (unsigned)ln, heap, MODE_NAME[cfg.mode]);
    }
  }
  delay(5);
}
