// ============================================================================
//  ui.h — отрисовка всего, что видит игрок
// ============================================================================
//  Что лежит в этом файле:
//    - Мини-шрифт 3×5: drawMiniChar / drawMiniString / measureMiniString
//    - Универсальные хелперы текста: uiDrawText / uiTextWidth /
//      uiDrawTextTransparent
//    - Форматирование чисел: formatBalance / formatWin / formatBet
//    - Отрисовка барабанов: drawReelSlice / drawReelWindows
//    - HOLD & SPIN: drawReelWindowEx с индикацией холда
//    - Рамка marquee: drawMarqueeBorder
//    - Оверлей NO CASH: drawOverlay
//    - Табло: updateScoreboard
//    - Экран Bonus: renderBonusScreen
//    - Экран Gamble: renderGambleFrame
//    - Полный кадр: commitFrame
//    - Перетекание выигрыша: renderTransferFrame
//    - Накрутка выигрыша: scrollWin
//    - Мигание выигрышных слотов: blinkWinSlots
//    - Дрейф покоя: idleDriftUpdate
//
//  АДАПТАЦИЯ ПОД РАЗМЕР ПАНЕЛИ (UI_BIG_PANEL, game_state.h):
//    - 64×32  — мини-шрифт 3×5, иконки 14×14;
//    - 128×64 — u8g2 (UI_FONT_TEXT 5×7, UI_FONT_OVERLAY 10×20),
//               иконки 28×28.
//    Переключение — только через константы game_state.h. Функции этого
//    файла используют uiDrawText / uiTextWidth и не зависят от размера.
//
//  ФОН ТЕКСТА:
//    u8g2 по умолчанию рисует глифы с непрозрачным фоном (mode=0) —
//    прямоугольник фона закрашивается цветом bg (по умолчанию чёрный).
//    Это нормально для табло и оверлея: они предварительно очищаются
//    fillRect'ом. Для перетекающего выигрыша (renderTransferFrame)
//    используется uiDrawTextTransparent (mode=1) — только пиксели
//    глифов, чтобы кредит был виден в зазорах и выигрыш «растворялся»
//    в нём, а не закрывал чёрными плашками.
//
//  Рамки панели:
//    MARQUEE_ENABLED — разноцветная бегущая рамка (marquee).
//    BORDER_ENABLED  — тонкая тёмно-красная рамка по периметру (150, 0, 0).
//    Оба флага определены в game_state.h. Здесь стоят #ifndef-фолбэки
//    на случай, если game_state.h почему-то не подключён.
//
//  ЗВУК:
//    delayWithAudio — замена delay() в блокирующих циклах, где может
//    играть async-звук (audioPlayAsync + audioRefill). См. audio_sfx.h.
//    При AUDIO_ENABLED 0 delayWithAudio становится обычным delay().
//
//  Все денежные величины — uint64_t. Формат-функции рассчитаны на весь
//  диапазон uint64_t (суффиксы до E), при достижении MAX_BALANCE / MAX_WIN
//  выводят строку "MAX" (если allowMax = true).
// ============================================================================
#ifndef UI_H
#define UI_H

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include "game_globals.h"
#include "game_state.h"
#include "slot_machine.h"
#include "icons.h"
#include "font.h"
#include "audio_sfx.h"   // для delayWithAudio / audioRefill

//  Фолбэки для флагов рамок — если не определены в game_state.h.
#ifndef MARQUEE_ENABLED
  #define MARQUEE_ENABLED 1
#endif
#ifndef BORDER_ENABLED
  #define BORDER_ENABLED 1
#endif

// ============================================================================
//  U8g2_for_Adafruit_GFX (только для большой панели 128×64)
// ============================================================================
//  Используется для отрисовки текста на табло и оверлея NO CASH.
//  Преимущества перед дефолтным GFX-шрифтом:
//    - символ × (U+00D7) нативный (не астериск, как в GFX default);
//    - setTextSize не используется — нет «залипания» размера
//      (баг, при котором после NO CASH шрифт табло оставался 10×14);
//    - компактный, читаемый глиф 5×7 (по факту ~4×6).
//
//  Объект u8g2Fonts — глобальный, инициализируется в setup() через
//  u8g2Fonts.begin(*dma_display). Доступен во всех файлах, включивших
//  ui.h (Arduino — единый TU).
//
//  UI_FONT_TEXT — шрифт табло (кредит / выигрыш / ставка / ALL / MAX /
//  *N / пул ×2). Меняется здесь при желании.
//  UI_FONT_OVERLAY — шрифт оверлея NO CASH. Крупнее, чтобы читался
//  поверх затемнённого экрана.
//
//  Фактические размеры глифов u8g2 обычно меньше «номинальных» в имени
//  шрифта (5x7_tf → ~4x6 px).
//
//  Фон глифов — всегда непрозрачный (setFontMode не используется,
//  дефолт = 0). Все надписи рисуются поверх предварительно очищенной
//  области (fillRect в updateScoreboard / drawOverlay /
//  renderTransferFrame). Прозрачный режим включается точечно в
//  uiDrawTextTransparent (для перетекающего выигрыша).
#if UI_BIG_PANEL
  #include <U8g2_for_Adafruit_GFX.h>
  U8G2_FOR_ADAFRUIT_GFX u8g2Fonts;

//  Подходящие шрифты для UI_FONT_TEXT:
//  u8g2_font_6x10_tf
//  u8g2_font_6x12_t_symbols
//  u8g2_font_6x12_tf
//  u8g2_font_IPAandRUSLCD_tf
//  u8g2_font_lucasfont_alternate_tf
//  u8g2_font_mozart_nbp_t_all
//  u8g2_font_mozart_nbp_tf
//  u8g2_font_nokiafc22_tf - нет знака ×
//  u8g2_font_profont11_tf - обычный
//  u8g2_font_pxplusibmcga_8f - жирный широкий
//  u8g2_font_pxplusibmcgathin_8f - полуторный по ширине
//  u8g2_font_pxplustandynewtv_8f - полуторный по ширине и жирный
//  u8g2_font_pxplustandynewtv_t_all - жирный
//  u8g2_font_roentgen_nbp_tf - широковатый
//  u8g2_font_timB08_tf - жирный узкий
//  u8g2_font_timR08_tf - узкий
  #define UI_FONT_TEXT    u8g2_font_profont11_tf  // Нужен шрифт с индексом _tf, т.к. в нем есть знак ×
  #define UI_FONT_OVERLAY u8g2_font_fewture_tf    // u8g2_font_fewture_tf // u8g2_font_profont22_tf
#endif

// ============================================================================
//  МИНИ-ШРИФТ 3×5 (используется на 64×32)
// ============================================================================
void drawMiniChar(int x, int y, char ch, uint16_t color) {
  if (ch < 32 || ch > 93) return;
  int idx = ch - 32;
  for (int r = 0; r < 5; r++) {
    uint8_t rowData = pgm_read_byte(&miniFont[idx].matrix[r]);
    for (int c = 0; c < 3; c++) {
      if ((rowData >> (2 - c)) & 1) {
        dma_display->drawPixel(x + c, y + r, color);
      }
    }
  }
}

void drawMiniString(int x, int y, const char* str, uint16_t color) {
  int currentX = x;
  size_t len = strlen(str);
  for (size_t i = 0; i < len; i++) {
    drawMiniChar(currentX, y, str[i], color);
    if (str[i] >= 32 && str[i] <= 93) {
      int idx = str[i] - 32;
      currentX += pgm_read_byte(&miniFont[idx].step);
    } else {
      currentX += 4;
    }
  }
}

int measureMiniString(const char* str) {
  int totalWidth = 0;
  size_t len = strlen(str);
  for (size_t i = 0; i < len; i++) {
    if (str[i] >= 32 && str[i] <= 93) {
      int idx = str[i] - 32;
      totalWidth += pgm_read_byte(&miniFont[idx].step);
    } else {
      totalWidth += 4;
    }
  }
  return totalWidth;
}

// ============================================================================
//  УНИВЕРСАЛЬНЫЕ ХЕЛПЕРЫ ТЕКСТА (выбор шрифта по размеру панели)
// ============================================================================
//  На 64×32 — мини-шрифт 3×5 (drawMiniString / measureMiniString).
//  На 128×64 — u8g2 (UI_FONT_TEXT, ~4×6).
//
//  Все места, где раньше напрямую вызывались drawMiniString /
//  measureMiniString, должны использовать эти врапперы — тогда логика
//  отрисовки не зависит от размера панели.
//
//  uiDrawText — обычная (непрозрачная) отрисовка. На 128×64 u8g2
//  работает в mode=0 (дефолт): глиф + прямоугольник фона. Фон обычно
//  чёрный (область предварительно очищается fillRect'ом), поэтому
//  визуально это «чёрный текст на чёрном фоне» + цветные пиксели глифов.
//
//  uiTextWidth — ширина строки в пикселях (для выравнивания и расчётов).
//
//  uiDrawTextTransparent — прозрачная отрисовка (только пиксели глифов,
//  без фона). Используется ТОЛЬКО в renderTransferFrame для
//  перетекающего выигрыша, чтобы он «растворялся» в поле кредит, а не
//  закрывал его чёрными плашками.

#if UI_BIG_PANEL

inline void uiDrawText(int x, int y, const char* str, uint16_t color) {
  u8g2Fonts.setFont(UI_FONT_TEXT);
  u8g2Fonts.setForegroundColor(color);
  int baseline = y + u8g2Fonts.getFontAscent();
  u8g2Fonts.setCursor(x, baseline);

  size_t len = strlen(str);
  for (size_t i = 0; i < len; i++) {
    if (str[i] == '*') {
      u8g2Fonts.print("\xC3\x97");     // × (U+00D7)  //  \xC3\x97
    } else {
      char ch[2] = { str[i], '\0' };
      u8g2Fonts.print(ch);
    }
  }
}

inline int uiTextWidth(const char* str) {
  u8g2Fonts.setFont(UI_FONT_TEXT);
  return (int)u8g2Fonts.getUTF8Width(str);
}

inline void uiDrawTextTransparent(int x, int y, const char* str, uint16_t color) {
  u8g2Fonts.setFont(UI_FONT_TEXT);
  u8g2Fonts.setFontMode(1);            // прозрачный фон — только для этого вызова
  u8g2Fonts.setForegroundColor(color);
  int baseline = y + u8g2Fonts.getFontAscent();
  u8g2Fonts.setCursor(x, baseline);

  size_t len = strlen(str);
  for (size_t i = 0; i < len; i++) {
    if (str[i] == '*') {
      u8g2Fonts.print("\xC3\x97");     // × (U+00D7)  //  \xC3\x97
    } else {
      char ch[2] = { str[i], '\0' };
      u8g2Fonts.print(ch);
    }
  }

  u8g2Fonts.setFontMode(0);            // восстановить непрозрачный по умолчанию
}

#else   // 64×32

inline void uiDrawText(int x, int y, const char* str, uint16_t color) {
  drawMiniString(x, y, str, color);
}

inline int uiTextWidth(const char* str) {
  return measureMiniString(str);
}

//  На 64×32 drawMiniChar рисует только установленные пиксели bitmap'а
//  через drawPixel — фон уже «прозрачный». Отдельная реализация
//  не нужна, делегируем в drawMiniString.
inline void uiDrawTextTransparent(int x, int y, const char* str, uint16_t color) {
  drawMiniString(x, y, str, color);
}

#endif

// ============================================================================
//  ФОРМАТИРОВАНИЕ ЧИСЕЛ
// ============================================================================
//  Три поля табло имеют разные бюджеты по ширине, поэтому у каждой
//  функции свой алгоритм. Суффиксы: K=10^3, M=10^6, B=10^9, T=10^12,
//  Q=10^15, E=10^18.
//
//  Параметр allowMax (по умолчанию true) — если true и значение достигло
//  потолка (MAX_BALANCE / MAX_WIN), выводится строка "MAX". Если false —
//  всегда выводится число (используется в анимации перетекания выигрыша,
//  где нужно видеть реальное значение).
//
//  Буфер out должен быть не менее 20 байт (безопасно 24).

//  formatBalance — поле «Кредит», 6 символов. Потолок MAX_BALANCE.
void formatBalance(uint64_t v, char* out, bool allowMax = true) {
  if (allowMax && v >= MAX_BALANCE) {
    snprintf(out, 24, "MAX");
    return;
  }
  if (v < 1000000ULL) {
    snprintf(out, 24, "%llu", (unsigned long long)v);
    return;
  }

  const char* suffix;
  uint64_t unit;
  if      (v < 1000000000ULL)             { suffix = "M"; unit = 1000000ULL; }
  else if (v < 1000000000000ULL)          { suffix = "B"; unit = 1000000000ULL; }
  else if (v < 1000000000000000ULL)       { suffix = "T"; unit = 1000000000000ULL; }
  else if (v < 1000000000000000000ULL)    { suffix = "Q"; unit = 1000000000000000ULL; }
  else                                    { suffix = "E"; unit = 1000000000000000000ULL; }

  uint64_t whole = v / unit;
  if (whole < 10) {
    uint64_t frac = (v / (unit / 1000ULL)) % 1000ULL;
    snprintf(out, 24, "%llu.%03llu%s",
             (unsigned long long)whole, (unsigned long long)frac, suffix);
  } else if (whole < 100) {
    uint64_t frac = (v / (unit / 100ULL)) % 100ULL;
    snprintf(out, 24, "%llu.%02llu%s",
             (unsigned long long)whole, (unsigned long long)frac, suffix);
  } else {
    uint64_t frac = (v / (unit / 10ULL)) % 10ULL;
    snprintf(out, 24, "%llu.%llu%s",
             (unsigned long long)whole, (unsigned long long)frac, suffix);
  }
}

//  formatWin — поле «Выигрыш», 5 символов. Потолок MAX_WIN.
void formatWin(uint64_t v, char* out, bool allowMax = true) {
  if (allowMax && v >= MAX_WIN) {
    snprintf(out, 24, "MAX");
    return;
  }
  if (v < 100000ULL) {
    snprintf(out, 24, "%llu", (unsigned long long)v);
    return;
  }
  if (v < 1000000ULL) {
    snprintf(out, 24, "%lluK", (unsigned long long)(v / 1000ULL));
    return;
  }

  const char* suffix;
  uint64_t unit;
  if      (v < 1000000000ULL)             { suffix = "M"; unit = 1000000ULL; }
  else if (v < 1000000000000ULL)          { suffix = "B"; unit = 1000000000ULL; }
  else if (v < 1000000000000000ULL)       { suffix = "T"; unit = 1000000000000ULL; }
  else if (v < 1000000000000000000ULL)    { suffix = "Q"; unit = 1000000000000000ULL; }
  else                                    { suffix = "E"; unit = 1000000000000000000ULL; }

  uint64_t whole = v / unit;
  if (whole < 10) {
    uint64_t frac = (v / (unit / 100ULL)) % 100ULL;
    snprintf(out, 24, "%llu.%02llu%s",
             (unsigned long long)whole, (unsigned long long)frac, suffix);
  } else if (whole < 100) {
    uint64_t frac = (v / (unit / 10ULL)) % 10ULL;
    snprintf(out, 24, "%llu.%llu%s",
             (unsigned long long)whole, (unsigned long long)frac, suffix);
  } else {
    snprintf(out, 24, "%llu%s",
             (unsigned long long)whole, suffix);
  }
}

//  formatBet — поле «Ставка», 4 символа. Без дробной части: значения
//  BET_STEPS — всегда «круглые». MAX не предусмотрен.
void formatBet(uint64_t v, char* out) {
  if (v < 1000ULL) {
    snprintf(out, 24, "%llu", (unsigned long long)v);
    return;
  }

  const char* suffix;
  uint64_t unit;
  if      (v < 1000000ULL)             { suffix = "K"; unit = 1000ULL; }
  else if (v < 1000000000ULL)          { suffix = "M"; unit = 1000000ULL; }
  else if (v < 1000000000000ULL)       { suffix = "B"; unit = 1000000000ULL; }
  else if (v < 1000000000000000ULL)    { suffix = "T"; unit = 1000000000000ULL; }
  else if (v < 1000000000000000000ULL) { suffix = "Q"; unit = 1000000000000000ULL; }
  else                                 { suffix = "E"; unit = 1000000000000000000ULL; }

  uint64_t whole = v / unit;
  snprintf(out, 24, "%llu%s", (unsigned long long)whole, suffix);
}

// ============================================================================
//  БАЗОВАЯ ОТРИСОВКА БАРАБАНОВ
// ============================================================================
void drawReelSlice(int winX, int currentY, int symbol, bool invertBackground = false) {
  if (symbol < 0 || symbol >= bitmap_allArray_LEN) return;
  const uint16_t* bitmap = bitmap_allArray[symbol];
  if (bitmap == nullptr) return;

  uint16_t bg_color = invertBackground ? dma_display->color565(255, 255, 255)
                                       : dma_display->color565(0, 0, 0);

  for (int row = 0; row < ICON_HEIGHT; row++) {
    int pixelY = currentY + row;
    if (pixelY >= REEL_DRAW_TOP && pixelY <= REEL_DRAW_BOTTOM) {
      for (int col = 0; col < ICON_WIDTH; col++) {
        uint16_t color = pgm_read_word(&bitmap[row * ICON_WIDTH + col]);
        if (color == 0x0000) {
          dma_display->drawPixel(winX + col, pixelY, bg_color);
        } else {
          if (invertBackground && color == 0xFFFF) {
            dma_display->drawPixel(winX + col, pixelY, dma_display->color565(0, 0, 0));
          } else {
            dma_display->drawPixel(winX + col, pixelY, color);
          }
        }
      }
    }
  }
}

void drawReelWindows() {
  uint16_t frameColor = dma_display->color565(200, 200, 200);
  for (int i = 0; i < REEL_WIN_COUNT; i++) {
    int startX = REEL_WIN_FIRST_X + (i * REEL_WIN_SPACING);
    dma_display->drawRect(startX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, frameColor);
  }
}

// ============================================================================
//  HOLD & SPIN
// ============================================================================
enum HoldVisual { HOLD_NONE, HOLD_LOCKED, HOLD_BLOCKED };

void drawReelWindowEx(int idx, int symC, int symN, int offset, bool invertBg,
                      HoldVisual holdVisual) {
  int winX = REEL_WIN_FIRST_X + (idx * REEL_WIN_SPACING);
  int iconX = winX + REEL_ICON_OFFSET_X;

  bool useWhiteBg = invertBg;
  if (holdVisual == HOLD_LOCKED) useWhiteBg = true;
  if (holdVisual == HOLD_BLOCKED) useWhiteBg = false;

  uint16_t bg = useWhiteBg ? dma_display->color565(255, 255, 255)
                           : dma_display->color565(0, 0, 0);

  //  Заливка — всё окно барабана целиком (а не только область иконки
  //  с 1 px запасом). При белой подсветке (мигание выигрыша, H&S-lock)
  //  белое поле должно покрывать весь барабан, как красная заливка
  //  проигрыша в renderHoldSpinLoss. При чёрном фоне разницы нет
  //  (чёрный на чёрном). Рамка окна рисуется ниже и корректно
  //  перекрывает края.
  dma_display->fillRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, bg);

  drawReelSlice(iconX, offset, symC, useWhiteBg);
  drawReelSlice(iconX, offset - REEL_STEP_PX, symN, useWhiteBg);

  uint16_t frameColor = (holdVisual == HOLD_BLOCKED)
                          ? dma_display->color565(255, 0, 0)
                          : dma_display->color565(200, 200, 200);
  dma_display->drawRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, frameColor);
}

// ============================================================================
//  РАМКА MARQUEE
// ============================================================================
//  Мигающая рамка по периметру панели. Рисуется четырьмя проходами:
//  верх, право, низ (обратный), лево (обратный). Цвет чередуется
//  каждые MARQUEE_GROUP_SIZE пикселей: тёмно-красный и оранжевый.
//  frameOffset сдвигает фазу — получается эффект «бегущего огня».
//
//  Включается/отключается дефайном MARQUEE_ENABLED в game_state.h.
void drawMarqueeBorder(int frameOffset) {
  uint16_t color1 = dma_display->color565(180, 0, 0);
  uint16_t color2 = dma_display->color565(255, 140, 0);
  int idx = 0;
  for (int x = 0; x < PANEL_RES_X; x++) {                        // Верхняя граница
    uint16_t c = ((idx + frameOffset) % (2 * MARQUEE_GROUP_SIZE)
                        < MARQUEE_GROUP_SIZE) ? color1 : color2;
    dma_display->drawPixel(x, 0, c); idx++;
  }
  for (int y = 1; y < PANEL_RES_Y - 1; y++) {                    // Правая граница
    uint16_t c = ((idx + frameOffset) % (2 * MARQUEE_GROUP_SIZE)
                        < MARQUEE_GROUP_SIZE) ? color1 : color2;
    dma_display->drawPixel(PANEL_RES_X - 1, y, c); idx++;
  }
  for (int x = PANEL_RES_X - 1; x >= 0; x--) {                   // Нижняя граница
    uint16_t c = ((idx + frameOffset) % (2 * MARQUEE_GROUP_SIZE)
                        < MARQUEE_GROUP_SIZE) ? color1 : color2;
    dma_display->drawPixel(x, PANEL_RES_Y - 1, c); idx++;
  }
  for (int y = PANEL_RES_Y - 2; y >= 1; y--) {                   // Левая граница
    uint16_t c = ((idx + frameOffset) % (2 * MARQUEE_GROUP_SIZE)
                        < MARQUEE_GROUP_SIZE) ? color1 : color2;
    dma_display->drawPixel(0, y, c); idx++;
  }
}

// ============================================================================
//  ОВЕРЛЕЙ NO CASH
// ============================================================================
//  Красная рамка с надписью «NO CASH» в центре. Позиция рамки
//  вычисляется от фактических размеров текста.
//
//  Шрифт:
//    64×32  — GFX default, setTextSize(1) = 5×7;
//    128×64 — u8g2 UI_FONT_OVERLAY, setTextSize НЕ используется.
//
//  Фон: непрозрачный (fillRect перед текстом). setFontMode в u8g2
//  остаётся дефолтным (mode=0), поэтому глифы рисуются поверх
//  залитого прямоугольника — как и задумано.
//
//  Рамка НЕ управляется BORDER_ENABLED — это отдельный элемент.
void drawOverlay() {
#if UI_BIG_PANEL
  //  128×64: u8g2 с крупным шрифтом UI_FONT_OVERLAY.
  //  ВАЖНО: setTextSize НЕ используется.
  u8g2Fonts.setFont(UI_FONT_OVERLAY);

  int w = u8g2Fonts.getUTF8Width(OVERLAY_TEXT);
  int ascent  = u8g2Fonts.getFontAscent();
  int descent = u8g2Fonts.getFontDescent();   // отрицательный
  int h = ascent - descent;                   // фактическая высота

  int visibleX = (PANEL_RES_X - w) / 2;
  int visibleY = OVERLAY_TEXT_Y;

  int boxX = visibleX - OVERLAY_PAD - 1;
  int boxY = visibleY - OVERLAY_PAD - 1;
  int boxW = w + 2 * OVERLAY_PAD + 2;
  int boxH = h + 2 * OVERLAY_PAD;

  uint16_t red = dma_display->color565(255, 0, 0);

  //  Фон заливаем — оверлей непрозрачный, рамка + чёрный прямоугольник.
  dma_display->fillRect(boxX, boxY, boxW, boxH, 0);
  dma_display->drawRect(boxX, boxY, boxW, boxH, red);

  u8g2Fonts.setForegroundColor(red);
  u8g2Fonts.setCursor(visibleX, visibleY + ascent);
  u8g2Fonts.print(OVERLAY_TEXT);

#else
  //  64×32: GFX default font, setTextSize(1) — это дефолт.
  //  updateScoreboard на малой панели использует
  //  drawMiniString (drawPixel), а не print().
  dma_display->setTextSize(1);
  int16_t x1, y1;
  uint16_t w, h;
  dma_display->getTextBounds(OVERLAY_TEXT, 0, 0, &x1, &y1, &w, &h);

  int realW = w - 1;
  int realH = h - 1;

  int visibleX = (PANEL_RES_X - realW) / 2;
  int visibleY = OVERLAY_TEXT_Y;

  int cursorX = visibleX - x1;
  int cursorY = visibleY - y1;

  int boxX = visibleX - OVERLAY_PAD - 1;
  int boxY = visibleY - OVERLAY_PAD - 1;
  int boxW = realW + 2 * OVERLAY_PAD + 2;
  int boxH = realH + 2 * OVERLAY_PAD + 2;

  uint16_t red   = dma_display->color565(255, 0, 0);
  uint16_t black = 0;

  dma_display->fillRect(boxX, boxY, boxW, boxH, black);
  dma_display->drawRect(boxX, boxY, boxW, boxH, red);
  dma_display->setTextColor(red);
  dma_display->setCursor(cursorX, cursorY);
  dma_display->print(OVERLAY_TEXT);
#endif
}

// ============================================================================
//  ТАБЛО
// ============================================================================
//  Верхняя строка экрана: три поля (Кредит, Выигрыш, Ставка).
//
//  Геометрия — SB_AREA_X / SB_AREA_Y / SB_AREA_W / SB_AREA_H (game_state.h).
//  На 128×64 SB_AREA_Y = 2 (табло опущено на 1 px — больше воздуха под
//  верхней рамкой). На 64×32 SB_AREA_Y = 1 (места нет, иначе перекрыло бы
//  окно барабана).
//
//  Текст — через uiDrawText: мини-шрифт на 64×32, u8g2 на 128×64.
//  Фон каждой надписи непрозрачный, но область предварительно очищена
//  fillRect'ом — визуально «текст на чёрном фоне».
//
//  Отображение «MAX» в полях Кредит и Выигрыш включается флагами
//  creditAtMax / winAtMax. Флаг ставится в момент, когда соответствующее
//  поле упёрлось в потолок (кламп сработал), и сбрасывается в начале
//  нового спина или при Reset.
void updateScoreboard() {
  dma_display->fillRect(SB_AREA_X, SB_AREA_Y, SB_AREA_W, SB_AREA_H, 0);

  uint16_t yellow    = dma_display->color565(255, 255, 0);
  uint16_t green     = dma_display->color565(0, 255, 0);
  uint16_t red       = dma_display->color565(255, 0, 0);
  uint16_t orange    = dma_display->color565(255, 140, 0);
  uint16_t turquoise = dma_display->color565(64, 224, 208);

  char buf[24];

  bool noCash = (gameState == STATE_NO_CASH);

  // ---------- Поле «Кредит» ----------
  //  Приоритеты:
  //    1. NO_CASH — мигающий красный (значение всегда 0).
  //    2. Reset — мигающий жёлтый.
  //    3. creditAtMax — «MAX» ровным жёлтым.
  //    4. Иначе — реальное число ровным жёлтым.
  if (noCash) {
    if (blinkState) {
      formatBalance(currentCredits, buf);
      uiDrawText(SB_BALANCE_X, SB_AREA_Y, buf, red);
    }
  } else if (resetBlinkActive) {
    if (blinkState) {
      formatBalance(currentCredits, buf);
      uiDrawText(SB_BALANCE_X, SB_AREA_Y, buf, yellow);
    }
  } else if (creditAtMax) {
    uiDrawText(SB_BALANCE_X, SB_AREA_Y, "MAX", yellow);
  } else {
    formatBalance(currentCredits, buf);
    uiDrawText(SB_BALANCE_X, SB_AREA_Y, buf, yellow);
  }

  if (noCash) {
    return;
  }

  // ---------- Поле «Выигрыш» ----------
  if (gameState == STATE_IN_GAMBLE || gameState == STATE_GAMBLE_ROLLING) {
    formatWin(gamble_sum, buf);
    uiDrawText(SB_WIN_X, SB_AREA_Y, buf, green);
  } else if (gameState == STATE_IN_BONUS || gameState == STATE_BONUS_REVEAL) {
    uiDrawText(SB_WIN_X, SB_AREA_Y, "BONUS", green);
  } else if (has_freespin || spin_is_freespin) {
    uiDrawText(SB_WIN_X, SB_AREA_Y, "FREE", green);
  } else if (pendingWin > 0) {
    if (winAtMax) {
      uiDrawText(SB_WIN_X, SB_AREA_Y, "MAX", green);
    } else {
      formatWin(pendingWin, buf);
      uiDrawText(SB_WIN_X, SB_AREA_Y, buf, green);
    }
  } else if (pool_x2_count > 0) {
    uint16_t shown = pool_x2_count > 99 ? 99 : pool_x2_count;
    if (shown == 1) {
      snprintf(buf, sizeof(buf), "*2");
    } else {
      snprintf(buf, sizeof(buf), "%u*2", shown);
    }
    uiDrawText(SB_WIN_X, SB_AREA_Y, buf, green);
  } else {
    buf[0] = '0';
    buf[1] = '\0';
    uiDrawText(SB_WIN_X, SB_AREA_Y, buf, green);
  }

  // ---------- Поле «Ставка» ----------
  if (gameState == STATE_IN_GAMBLE || gameState == STATE_GAMBLE_ROLLING ||
      gameState == STATE_IN_BONUS || gameState == STATE_BONUS_REVEAL) {
    return;
  }

  if (showMultiplier && currentMultiplier > 1) {
    snprintf(buf, sizeof(buf), "*%d", currentMultiplier);
    uiDrawText(SB_BET_LEFT_X, SB_AREA_Y, buf, turquoise);
  } else if (betAll) {
    bool isSpinning = (gameState == STATE_SPIN_PENDING ||
                       gameState == STATE_SPIN_RESULT ||
                       gameState == STATE_HOLD_RUNNING ||
                       gameState == STATE_GAMBLE_ROLLING);
    uint16_t allColor = (isSpinning || blinkState) ? red
                                                   : dma_display->color565(80, 0, 0);
    uiDrawText(SB_BET_LEFT_X, SB_AREA_Y, "ALL", allColor);
  } else {
    uint16_t betColor = orange;
    if (!winScrolling && !has_freespin &&
        (gameState == STATE_IDLE || gameState == STATE_CHOOSE_HOLD)) {
      uint64_t total = currentCredits + pendingWin;
      uint64_t ratio = (currentBet > 0) ? total / currentBet : 0;
      if (ratio == 2) {
        betColor = blinkState ? orange : dma_display->color565(80, 40, 0);
      } else if (ratio < 2) {
        betColor = blinkState ? red : dma_display->color565(80, 0, 0);
      }
    }
    formatBet(currentBet, buf);
    uiDrawText(SB_BET_LEFT_X, SB_AREA_Y, buf, betColor);
  }
}

// ============================================================================
//  УСТАНОВКА ПЕРЕМЕННЫХ РЕНДЕРА ИЗ ПОКОЯ
// ============================================================================
void setRenderStateIdle() {
  for (int i = 0; i < 3; i++) {
    rStop[i]   = finalReels[i];
    rNext[i]   = (finalReels[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
    rOffset[i] = idleOffsetY[i];
    rInvert[i] = false;
  }
  rMarquee = false;
}

// ============================================================================
//  ЭКРАН BONUS
// ============================================================================
//  Параметры:
//    highlightIdx — индекс коробки, которую нужно подсветить белым фоном
//                   (используется в цикле выбора коробки). -1 = без подсветки.
//    revealAll    — если true и состояние BONUS_REVEAL, показывать призы
//                   во ВСЕХ трёх коробках (финальный кадр). Если false,
//                   показывать приз только в выбранной коробке, остальные
//                   закрыты (bitmap_box). Это позволяет doBonusChoose
//                   организовать «мигание» выбранной коробки: на
//                   «off»-кадрах выбранная дополнительно закрашивается
//                   чёрным поверх приза.
//
//  В состоянии IN_BONUS (bonus_chosen = -1) призы не рисуются — все
//  коробки закрыты, независимо от revealAll.
void renderBonusScreen(int highlightIdx = -1, bool revealAll = false) {
  dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y, 0);

#if BORDER_ENABLED
  dma_display->drawRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                        dma_display->color565(150, 0, 0));
#endif

  uint16_t frameNormal = dma_display->color565(200, 200, 200);

  for (int i = 0; i < 3; i++) {
    int winX = REEL_WIN_FIRST_X + (i * REEL_WIN_SPACING);
    int iconX = winX + REEL_ICON_OFFSET_X;
    int iconY = REEL_ICON_CENTER_Y;

    bool highlight = (i == highlightIdx);
    uint16_t bg = highlight ? dma_display->color565(255, 255, 255) : 0;
    dma_display->fillRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, bg);

    //  Определяем, какая иконка рисуется в этой коробке:
    //    - состояние BONUS_REVEAL и (revealAll || i == bonus_chosen) —
    //      иконка приза;
    //    - иначе — закрытая коробка.
    const uint16_t* bmp = nullptr;
    if (gameState == STATE_BONUS_REVEAL && bonus_chosen >= 0 &&
        (revealAll || i == bonus_chosen)) {
      uint8_t p = bonus_box_prize[i];
      if      (p == BONUS_PRIZE_MONEY) bmp = bitmap_prize_money;
      else if (p == BONUS_PRIZE_X2)    bmp = bitmap_mult_x2;
      else if (p == BONUS_PRIZE_FREE)  bmp = bitmap_free_spin;
    }
    if (bmp == nullptr) bmp = bitmap_box;

    //  Рамка окна рисуется поверх фона, до иконки.
    dma_display->drawRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, frameNormal);

    if (bmp) {
      for (int row = 0; row < ICON_HEIGHT; row++) {
        int pixelY = iconY + row;
        if (pixelY < REEL_DRAW_TOP || pixelY > REEL_DRAW_BOTTOM) continue;
        for (int col = 0; col < ICON_WIDTH; col++) {
          uint16_t color = pgm_read_word(&bmp[row * ICON_WIDTH + col]);
          if (color != 0x0000) {
            dma_display->drawPixel(iconX + col, pixelY, color);
          } else {
            dma_display->drawPixel(iconX + col, pixelY, bg);
          }
        }
      }
    }
  }
}

// ============================================================================
//  ЭКРАН GAMBLE
// ============================================================================
void renderGambleFrame(int topSym, int botSym, int offset,
                       bool redFlash = false, bool showCoin = true,
                       bool showX2 = false) {
  dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y, 0);

#if BORDER_ENABLED
  dma_display->drawRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                        dma_display->color565(150, 0, 0));
#endif

  uint16_t frame = dma_display->color565(200, 200, 200);
  int winX = REEL_WIN_FIRST_X + REEL_WIN_SPACING;

  if (redFlash) {
    dma_display->fillRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H,
                          dma_display->color565(255, 0, 0));
  }

  dma_display->drawRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, frame);

  if (showCoin) {
    int iconX = winX + REEL_ICON_OFFSET_X;
    int baseY = REEL_ICON_CENTER_Y;

    const uint16_t* bmpTop = (topSym == 1) ? bitmap_eagle : bitmap_tails;
    const uint16_t* bmpBot = (botSym == 1) ? bitmap_eagle : bitmap_tails;

    int yTop = baseY - offset;
    int yBot = baseY + REEL_STEP_PX - offset;

    for (int row = 0; row < ICON_HEIGHT; row++) {
      int py = yTop + row;
      if (py < REEL_DRAW_TOP || py > REEL_DRAW_BOTTOM) continue;
      for (int col = 0; col < ICON_WIDTH; col++) {
        uint16_t color = pgm_read_word(&bmpTop[row * ICON_WIDTH + col]);
        if (color != 0x0000) {
          dma_display->drawPixel(iconX + col, py, color);
        } else if (!redFlash) {
          dma_display->drawPixel(iconX + col, py, 0);
        }
      }
    }

    for (int row = 0; row < ICON_HEIGHT; row++) {
      int py = yBot + row;
      if (py < REEL_DRAW_TOP || py > REEL_DRAW_BOTTOM) continue;
      for (int col = 0; col < ICON_WIDTH; col++) {
        uint16_t color = pgm_read_word(&bmpBot[row * ICON_WIDTH + col]);
        if (color != 0x0000) {
          dma_display->drawPixel(iconX + col, py, color);
        } else if (!redFlash) {
          dma_display->drawPixel(iconX + col, py, 0);
        }
      }
    }
  }

  if (showX2) {
    int iconX = winX + REEL_ICON_OFFSET_X;
    int iconY = REEL_ICON_CENTER_Y;
    for (int row = 0; row < ICON_HEIGHT; row++) {
      int py = iconY + row;
      if (py < REEL_DRAW_TOP || py > REEL_DRAW_BOTTOM) continue;
      for (int col = 0; col < ICON_WIDTH; col++) {
        uint16_t color = pgm_read_word(&bitmap_mult_x2[row * ICON_WIDTH + col]);
        if (color != 0x0000) {
          dma_display->drawPixel(iconX + col, py, color);
        }
      }
    }
  }

  updateScoreboard();
  dma_display->flipDMABuffer();
}

// ============================================================================
//  ПОЛНЫЙ КАДР
// ============================================================================
void commitFrame() {
  if (gameState == STATE_IN_BONUS || gameState == STATE_BONUS_REVEAL) {
    //  BONUS_REVEAL семантически = «все призы открыты». Если commitFrame
    //  будет вызван в этом состоянии (например, из updateBlinkAnimation
    //  или другого пути), показываем финальную картинку. В IN_BONUS
    //  рисуются закрытые коробки (bonus_chosen = -1, revealAll не влияет).
    if (gameState == STATE_BONUS_REVEAL) {
      renderBonusScreen(-1, true);
    } else {
      renderBonusScreen();
    }
    updateScoreboard();
    dma_display->flipDMABuffer();
    return;
  }
  if (gameState == STATE_IN_GAMBLE || gameState == STATE_GAMBLE_ROLLING) {
    renderGambleFrame(GAMBLE_RESULT_EAGLE, GAMBLE_RESULT_TAILS, 0);
    return;
  }

  dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y, 0);

  bool holdspinMode = (gameState == STATE_CHOOSE_HOLD || gameState == STATE_HOLD_RUNNING);

  for (int i = 0; i < 3; i++) {
    HoldVisual hv = HOLD_NONE;
    if (holdspinMode) {
      if (holdspin_locked[i]) {
        hv = HOLD_LOCKED;
      } else if ((int)holdspin_locked[0] + (int)holdspin_locked[1] + (int)holdspin_locked[2] >= 2) {
        hv = HOLD_BLOCKED;
      }
    }

    int symC = pgm_read_byte(&REEL_STRIP[rStop[i]]);
    int symN = pgm_read_byte(&REEL_STRIP[rNext[i]]);
    drawReelWindowEx(i, symC, symN, rOffset[i], rInvert[i], hv);
  }

#if BORDER_ENABLED
  dma_display->drawRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                        dma_display->color565(150, 0, 0));
#endif

  updateScoreboard();

#if MARQUEE_ENABLED
  if (rMarquee) {
    drawMarqueeBorder(rMarqueeFr);
  }
#endif

  if (gameState == STATE_NO_CASH && blinkState) {
    drawOverlay();
  }

  dma_display->flipDMABuffer();
}

// ============================================================================
//  КАДР ПЕРЕТЕКАНИЯ ВЫИГРЫША
// ============================================================================
//  Выигрыш движется от winX (задаётся playSpinAnimation) к
//  winTransferTargetX (= SB_BALANCE_X), плавно тускнея по elapsed.
//  К моменту t=1 зелёный = 0 → глифы невидимы (чёрный на чёрном).
//
//  Fade по elapsed не зависит от ширин и шрифта — работает одинаково
//  для любого соотношения winWidth / balWidth.
//
//  Кредит рисуется ПОД выигрышем (opaque), выигрыш — ПОВЕРХ с
//  прозрачным фоном (uiDrawTextTransparent). Между глифами выигрыша
//  виден кредит, поэтому по мере затухания выигрыш «растворяется»
//  в кредите, а не закрывает его чёрными плашками.
//
//  Порог greenLevel >= 30: при почти погасшем выигрыше (greenLevel
//  близко к 0) глифы становятся почти чёрными — на ярком жёлтом
//  кредите это выглядело бы как тёмные точки поверх цифр. Пропускаем
//  вывод, когда глифы практически невидимы (t > ~0.88). Дальше
//  playSpinAnimation снимет winTransferActive и commitFrame покажет
//  финальный баланс.
void renderTransferFrame(int winX) {
  dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y, 0);

  for (int i = 0; i < 3; i++) {
    int wx = REEL_WIN_FIRST_X + REEL_ICON_OFFSET_X + (i * REEL_WIN_SPACING);
    int symC = pgm_read_byte(&REEL_STRIP[rStop[i]]);
    int symN = pgm_read_byte(&REEL_STRIP[rNext[i]]);
    dma_display->fillRect(wx - 1, REEL_DRAW_TOP, REEL_FILL_W,
                          REEL_DRAW_BOTTOM - REEL_DRAW_TOP + 1, 0);
    drawReelSlice(wx, rOffset[i], symC, false);
    drawReelSlice(wx, rOffset[i] - REEL_STEP_PX, symN, false);
  }

  dma_display->fillRect(SB_AREA_X, SB_AREA_Y, SB_AREA_W, SB_AREA_H, 0);

  uint16_t yellow = dma_display->color565(255, 255, 0);
  uint16_t orange = dma_display->color565(255, 140, 0);

  //  Затухание выигрыша по прогрессу анимации (не зависит от ширин
  //  и шрифта). Кривая линейная: greenLevel = 255 × (1 − t).
  //  Если хочется агрессивнее (гаснет раньше) — заменить на
  //  greenLevel = 255 × (1 − sqrtf(t)) или 255 × (1 − t) * (1 − t).
  unsigned long elapsed = millis() - winTransferStartTime;
  float t = (float)elapsed / (float)WIN_TRANSFER_DURATION_MS;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;

  uint8_t greenLevel = (uint8_t)(255.0f * (1.0f - t));
  uint16_t winColor  = dma_display->color565(0, greenLevel, 0);

  //  Кредит — снимок баланса на момент старта спина (СТАРОЕ значение,
  //  до прибавления выигрыша). Рисуется первым, чтобы выигрыш,
  //  въезжая, ложился поверх.
  //  allowMax = false: реальное число, без "MAX".
  char balBuf[24];
  formatBalance(winTransferBalance, balBuf, false);
  uiDrawText(SB_BALANCE_X, SB_AREA_Y, balBuf, yellow);

  //  Выигрыш — движущийся снимок с ПРОЗРАЧНЫМ фоном (uiDrawTextTransparent).
  //  Порог greenLevel >= 30 — чтобы в конце не рисовать почти чёрные
  //  точки поверх яркого кредита.
  //  Чтобы раньше скрывать win — увеличьте порог (например, >= 60).
  //  allowMax = false: реальное число, без "MAX".
  char winBuf[24];
  formatWin(winTransferValue, winBuf, false);
  if (greenLevel >= 20) {
    uiDrawTextTransparent(winX, SB_AREA_Y, winBuf, winColor);
  }

  //  Ставка — ровным оранжевым (или ALL).
  if (betAll) {
    uiDrawText(SB_BET_LEFT_X, SB_AREA_Y, "ALL", orange);
  } else {
    char betBuf[24];
    formatBet(currentBet, betBuf);
    uiDrawText(SB_BET_LEFT_X, SB_AREA_Y, betBuf, orange);
  }

#if BORDER_ENABLED
  dma_display->drawRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                        dma_display->color565(150, 0, 0));
#endif
  drawReelWindows();

#if MARQUEE_ENABLED
  if (rMarquee) {
    drawMarqueeBorder(rMarqueeFr);
  }
#endif

  dma_display->flipDMABuffer();
}

// ============================================================================
//  НАКРУТКА ВЫИГРЫША
// ============================================================================
//  Анимация роста pendingWin от 0 до totalWin. Используется фиксированное
//  число итераций SCROLL_WIN_STEPS — длительность анимации примерно
//  одинакова для любых выигрышей.
//
//  delayWithAudio вместо delay: если играет async win-звук
//  (audioPlayAsync), audioRefill продолжает дописывать его в DMA во
//  время накрутки.
void scrollWin(uint64_t totalWin) {
  pendingWin = 0;
  winScrolling = true;

  if (totalWin == 0) {
    winScrolling = false;
    return;
  }

  //  Шаг: ceil(totalWin / SCROLL_WIN_STEPS).
  uint64_t stepSize = (totalWin + SCROLL_WIN_STEPS - 1) / SCROLL_WIN_STEPS;
  if (stepSize == 0) stepSize = 1;

  uint64_t remaining = totalWin;
  while (remaining > 0) {
    uint64_t step = (remaining < stepSize) ? remaining : stepSize;
    remaining -= step;
    pendingWin += step;

    rMarquee = true;
    rMarqueeFr = (int)(remaining & 0x7FFFFFFF);
    commitFrame();
    //  delayWithAudio: win-звук (async) доигрывает через audioRefill
    delayWithAudio(SCROLL_WIN_DELAY_MS);
  }

  winScrolling = false;
}

// ============================================================================
//  МИГАНИЕ ВЫИГРЫШНЫХ СЛОТОВ
// ============================================================================
//  Обычное мигание: GAME_FLASH_COUNT × GAME_FLASH_MS = 900 мс.
//  777: 4 цикла × 4 шага × GAME_FLASH_MS_JACKPOT = 1920 мс.
//
//  delayWithAudio вместо delay: async win-звук (audioPlayAsync) доигрывает
//  через audioRefill во время мигания.
void blinkWinSlots(int blinkMode) {
  if (blinkMode == BLINK_JACKPOT) {
    int waveSequence[4] = {0, 1, 2, 1};
    for (int cycle = 0; cycle < 4; cycle++) {
      for (int step = 0; step < 4; step++) {
        int activeSlot = waveSequence[step];
        for (int i = 0; i < 3; i++) {
          rStop[i]   = finalReels[i];
          rNext[i]   = (finalReels[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
          rOffset[i] = REEL_ICON_CENTER_Y;
          rInvert[i] = (i == activeSlot);
        }
        rMarquee = true;
        rMarqueeFr += 3;
        commitFrame();
        //  delayWithAudio: win_jackpot (async) доигрывает через refill
        delayWithAudio(GAME_FLASH_MS_JACKPOT);
      }
    }
  } else {
    for (int blink = 0; blink < GAME_FLASH_COUNT; blink++) {
      bool invert = (blink % 2 == 1);
      for (int i = 0; i < 3; i++) {
        rStop[i]   = finalReels[i];
        rNext[i]   = (finalReels[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
        rOffset[i] = REEL_ICON_CENTER_Y;
        bool thisInvert = false;
        if ((i == 0 && blinkMode >= BLINK_ONE_CHERRY) ||
            (i == 1 && blinkMode >= BLINK_TWO) ||
            (i == 2 && blinkMode == BLINK_THREE)) {
          thisInvert = invert;
        }
        rInvert[i] = thisInvert;
      }
      rMarquee = true;
      rMarqueeFr = blink * 2;
      commitFrame();
      //  delayWithAudio: win_* (async) доигрывает через refill
      delayWithAudio(GAME_FLASH_MS);
    }
  }
}

// ============================================================================
//  ДРЕЙФ ПОКОЯ
// ============================================================================
void idleDriftUpdate() {
  if (IDLE_DRIFT_STEP_PX == 0) return;
  if (gameState != STATE_IDLE) return;
  if (currentCredits == 0 && pendingWin == 0) return;
  if (resetBlinkActive) return;
  if (holdspin_locked[0] || holdspin_locked[1] || holdspin_locked[2]) return;
  if (millis() - lastUserActionTime < IDLE_DRIFT_START_MS) return;

  static unsigned long lastDriftTime = 0;
  if (millis() - lastDriftTime < IDLE_DRIFT_DELAY_MS) return;
  lastDriftTime = millis();

  for (int i = 0; i < REEL_WIN_COUNT; i++) {
    idleOffsetY[i] += IDLE_DRIFT_STEP_PX;
    while (idleOffsetY[i] >= REEL_SCROLL_RESET_Y) {
      idleOffsetY[i] -= REEL_STEP_PX;
      finalReels[i] = (finalReels[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
    }
  }
  setRenderStateIdle();
  commitFrame();
}

#endif