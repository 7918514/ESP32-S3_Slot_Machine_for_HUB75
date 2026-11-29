// ============================================================================
//  input.h — кнопки и светодиоды WS2812
// ============================================================================
//  Что лежит в этом файле:
//    - Индексы кнопок, пины, маппинг на LED
//    - Структура Button + массив buttons[8]
//    - LED-хелперы (ledColor / ledSet / ledShow) и обёртка #if LEDS_ENABLED
//    - initButtons / readButtons / isButtonActive
//    - updateLeds с dirty-flag (снимок последних отправленных цветов)
//
//  LEDS_ENABLED:
//    При LEDS_ENABLED 0 объект Adafruit_NeoPixel не создаётся (см. Slot_Machine.ino),
//    хелперы ledColor/ledSet/ledShow становятся пустыми inline-функциями,
//    а updateLeds — пустой. Весь LED-код вырезается препроцессором и
//    оптимизатором, игра работает без светодиодов. Библиотека
//    Adafruit_NeoPixel полностью исключается из сборки (её include и
//    extern *leds обёрнуты в #if в game_globals.h).
//
// ============================================================================
#ifndef INPUT_H
#define INPUT_H

#include <Arduino.h>
#include "game_globals.h"
#include "game_state.h"

// ============================================================================
//  ИНДЕКСЫ КНОПОК
// ============================================================================
enum ButtonIndex : uint8_t {
  BTN_GAMBLE  = 0,
  BTN_RESERVE = 1,
  BTN_DOWN    = 2,
  BTN_REEL3   = 3,
  BTN_SPIN    = 4,
  BTN_REEL1   = 5,
  BTN_REEL2   = 6,
  BTN_UP      = 7
};

// ============================================================================
//  ПИНЫ КНОПОК
// ============================================================================
const uint8_t BUTTON_PINS[8] = {
  BTN_GAMBLE_PIN,
  BTN_RESERVE_PIN,
  BTN_DOWN_PIN,
  BTN_REEL3_PIN,
  BTN_SPIN_PIN,
  BTN_REEL1_PIN,
  BTN_REEL2_PIN,
  BTN_UP_PIN
};

// ============================================================================
//  МАППИНГ BTN-индекс → LED-позиция
// ============================================================================
const uint8_t LED_FOR_BUTTON[8] = {
  LED_GAMBLE,
  LED_RESERVE,
  LED_DOWN,
  LED_REEL3,
  LED_SPIN,
  LED_REEL1,
  LED_REEL2,
  LED_UP
};

// ============================================================================
//  СТРУКТУРА КНОПКИ
// ============================================================================
//  Кнопка «Зажата» = stable. Публичный хелпер btnHeld()
//  возвращает stable, чтобы код выше по стеку не заметил разницы.
struct Button {
  bool          stable;
  bool          lastRead;
  unsigned long lastChange;
  bool          justPressed;
  bool          justReleased;
};

Button buttons[8];

// ============================================================================
//  LED-ХЕЛПЕРЫ
// ============================================================================
//  Все прямые обращения к объекту leds в проекте идут через эти три
//  функции. При LEDS_ENABLED 0 они пустые и не обращаются к указателю.
//
//  ledColor — получить 32-битное значение цвета для setPixelColor.
//             При LEDS_ENABLED 0 возвращает 0 (не трогает leds).
//
//  ledSet   — установить цвет одного пикселя (без show).
//
//  ledShow  — передать данные на цепочку WS2812. ВАЖНО: эта функция
//             инвалидирует lastLedColors (через ledCacheValid = false),
//             потому что она вызывается из блокирующих циклов
//             (playSpinAnimation, doReset, doGambleRoll, ...) в обход
//             dirty-flag-логики updateLeds. Следующий updateLeds тогда
//             гарантированно увидит устаревший кэш и перерисует LED
//             в актуальное состояние.
#if LEDS_ENABLED

uint32_t lastLedColors[LED_COUNT] = {0};
bool     ledCacheValid = false;

inline uint32_t ledColor(uint8_t r, uint8_t g, uint8_t b) {
  return leds->Color(r, g, b);
}

inline void ledSet(uint8_t idx, uint32_t color) {
  leds->setPixelColor(idx, color);
}

inline void ledShow() {
  leds->show();
  ledCacheValid = false;
}

#else

//  LED отключены: пустые inline-функции. Аргументы не вычисляются
//  повторно, компилятор вырежет весь блок.

inline uint32_t ledColor(uint8_t, uint8_t, uint8_t) { return 0; }
inline void     ledSet(uint8_t, uint32_t) { }
inline void     ledShow() { }

#endif

// ============================================================================
//  ИНИЦИАЛИЗАЦИЯ КНОПОК
// ============================================================================
void initButtons() {
  for (int i = 0; i < 8; i++) {
    pinMode(BUTTON_PINS[i], INPUT);   // Внешняя подтяжка 10 кОм
    buttons[i].stable       = false;
    buttons[i].lastRead     = false;
    buttons[i].lastChange   = 0;
    buttons[i].justPressed  = false;
    buttons[i].justReleased = false;
  }
}

// ============================================================================
//  ОПРОС КНОПОК
// ============================================================================
void readButtons() {
  unsigned long now = millis();

  for (int i = 0; i < 8; i++) {
    bool raw = (digitalRead(BUTTON_PINS[i]) == LOW);

    buttons[i].justPressed  = false;
    buttons[i].justReleased = false;

    if (raw != buttons[i].lastRead) {
      buttons[i].lastRead   = raw;
      buttons[i].lastChange = now;
    }

    if ((now - buttons[i].lastChange) >= DEBOUNCE_MS) {
      if (raw != buttons[i].stable) {
        if (raw) buttons[i].justPressed = true;
        else     buttons[i].justReleased = true;
        buttons[i].stable = raw;
      }
    }
  }
}

// ============================================================================
//  АКТИВНОСТЬ КНОПКИ В ТЕКУЩЕМ СОСТОЯНИИ
// ============================================================================
//  Возвращает true, если кнопка «осмысленна» в текущем состоянии.
//  Используется:
//    - для LED-индикации (updateLeds: горит = активна);
//    - для раннего отсеивания в обработчиках (btnPressed && isButtonActive).
//
//  ВАЖНО: «активна» означает «имеет смысл нажимать». Для BTN_SPIN в IDLE
//  это значит: есть баланс или фриспин. Если баланс нулевой и фриспина
//  нет — спин невозможен, и LED SPIN не горит.
bool isButtonActive(uint8_t idx) {
  switch (gameState) {

    // ----------------------------------------------------------------
    //  IDLE — основное состояние покоя
    // ----------------------------------------------------------------
    case STATE_IDLE: {
      switch (idx) {
        case BTN_GAMBLE:
          return (pendingWin > 0 && !has_freespin);

        case BTN_DOWN: {
          if (has_freespin) return false;
          if (currentCredits == 0 && pendingWin == 0) return false;
          if (betAll) return true;
          return (currentBet > BET_STEPS[0]);
        }

        case BTN_SPIN: {
          //  Спин возможен, если есть баланс (кредит + выигрыш) или
          //  фриспин. При нулевом балансе без фриспина — не активна.
          //  handleIdle дополнительно дублирует эту проверку перед
          //  вызовом doSpin (на случай вызовов doSpin() из других мест),
          //  но LED теперь соответствует реальной доступности действия.
          return (currentCredits + pendingWin > 0) || has_freespin;
        }

        case BTN_UP: {
          if (has_freespin) return false;
          if (currentCredits == 0 && pendingWin == 0) return false;
          if (betAll) return false;

          uint64_t total = currentCredits + pendingWin;
          uint64_t maxAvailable = findMaxAvailableBet(total);
          if (maxAvailable == 0) return false;

          //  Если текущая ставка уже максимальная доступная:
          //  UP активна только когда можно перейти в ALL.
          if (currentBet >= maxAvailable) {
            //  Переход в ALL запрещён, если maxAvailable == MAX_BET:
            //  ALL выставит activeBet = min(total, MAX_BET) = MAX_BET,
            //  что совпадает с текущей ставкой — визуально «ничего
            //  не произошло». См. doBetUp для той же логики.
            if (maxAvailable >= MAX_BET) return false;
            return (total > maxAvailable);
          }

          //  Иначе — UP активна, если следующая ступень помещается в total.
          for (int i = 0; i < BET_STEPS_COUNT - 1; i++) {
            if (BET_STEPS[i] == currentBet) {
              return (BET_STEPS[i + 1] <= total);
            }
          }
          return false;
        }

        default:
          return false;
      }
    }

    case STATE_SPIN_PENDING:
      return false;

    case STATE_SPIN_RESULT:
      return false;

    // ----------------------------------------------------------------
    //  CHOOSE_HOLD — выбор барабанов для удержания
    // ----------------------------------------------------------------
    case STATE_CHOOSE_HOLD: {
      int lockedCount = 0;
      for (int i = 0; i < 3; i++) {
        if (holdspin_locked[i]) lockedCount++;
      }

      switch (idx) {
        case BTN_GAMBLE:
          return (lockedCount == 0);

        case BTN_REEL1:
          return (holdspin_locked[0] || (lockedCount < HOLD_SPIN_MAX_LOCKED));
        case BTN_REEL2:
          return (holdspin_locked[1] || (lockedCount < HOLD_SPIN_MAX_LOCKED));
        case BTN_REEL3:
          return (holdspin_locked[2] || (lockedCount < HOLD_SPIN_MAX_LOCKED));

        case BTN_SPIN:
          return true;

        case BTN_UP: {
          if (has_freespin) return false;
          if (currentCredits == 0 && pendingWin == 0) return false;
          return true;
        }
        case BTN_DOWN: {
          if (has_freespin) return false;
          if (currentCredits == 0 && pendingWin == 0) return false;
          return true;
        }

        default:
          return false;
      }
    }

    case STATE_HOLD_RUNNING:
      return false;

    // ----------------------------------------------------------------
    //  IN_GAMBLE — сессия Gamble, ждём действий
    // ----------------------------------------------------------------
    case STATE_IN_GAMBLE: {
      switch (idx) {
        case BTN_GAMBLE:
          return true;
        case BTN_SPIN:
          return (gamble_sum < MAX_BALANCE);
        default:
          return false;
      }
    }

    case STATE_GAMBLE_ROLLING:
      return false;

    // ----------------------------------------------------------------
    //  IN_BONUS — выбор коробки
    // ----------------------------------------------------------------
    case STATE_IN_BONUS: {
      switch (idx) {
        case BTN_REEL1:
        case BTN_REEL2:
        case BTN_REEL3:
          return true;
        default:
          return false;
      }
    }

    case STATE_BONUS_REVEAL: {
      return (idx == BTN_SPIN);
    }

    // ----------------------------------------------------------------
    //  NO_CASH — баланс нулевой
    // ----------------------------------------------------------------
    //  Спин возможен только фриспином (has_freespin). Понижение
    //  невозможно (баланс 0). Участие обеих кнопок в Reset — это
    //  отдельная семантика, обрабатывается напрямую в handleNoCash,
    //  а мигание LED SPIN/DOWN — особым случаем в updateLeds ниже.
    case STATE_NO_CASH: {
      if (idx == BTN_SPIN) return has_freespin;
      return false;
    }

    case STATE_RESET_HOLDING:
      return false;

    default:
      return false;
  }
}

// ============================================================================
//  ОБНОВЛЕНИЕ LED
// ============================================================================
#if LEDS_ENABLED

void updateLeds() {
  //  1. Вычисляем желаемое состояние всех LED в локальный массив.
  uint32_t desired[LED_COUNT] = {0};

  for (int btn = 0; btn < 8; btn++) {
    uint8_t ledPos = LED_FOR_BUTTON[btn];
    bool active = isButtonActive(btn);
    const LedColor& c = LED_COLORS[ledPos];
    uint32_t color = 0;

    //  Особый случай 1: SPIN во время активной прокрутки.
    //  Горит, пока палец на кнопке (stable).
    if (btn == BTN_SPIN) {
      if (gameState == STATE_SPIN_PENDING ||
          gameState == STATE_HOLD_RUNNING ||
          gameState == STATE_GAMBLE_ROLLING) {
        if (buttons[BTN_SPIN].stable) color = ledColor(c.r, c.g, c.b);
        desired[ledPos] = color;
        continue;
      }
    }

    //  Особый случай 2: NO CASH — мигание SPIN/DOWN синхронно с оверлеем.
    //  Семантика здесь — индикация возможности Reset (обе кнопки вместе),
    //  а не возможность спина или понижения. Поэтому жёстко мигаем
    //  именно эти две кнопки, независимо от isButtonActive.
    if (gameState == STATE_NO_CASH) {
      if ((btn == BTN_SPIN || btn == BTN_DOWN) && blinkState) {
        color = ledColor(c.r, c.g, c.b);
      }
      desired[ledPos] = color;
      continue;
    }

    //  Особый случай 3: RESET_HOLDING — мигание SPIN/DOWN с ускорением.
    if (gameState == STATE_RESET_HOLDING) {
      if ((btn == BTN_SPIN || btn == BTN_DOWN) && blinkState) {
        color = ledColor(c.r, c.g, c.b);
      }
      desired[ledPos] = color;
      continue;
    }

    //  Обычный случай: горит, если кнопка активна.
    if (active) color = ledColor(c.r, c.g, c.b);
    desired[ledPos] = color;
  }

  //  2. Сравниваем с последним отправленным снимком.
  //  Если кэш валиден и цвета не изменились — выходим без show().
  if (ledCacheValid) {
    bool changed = false;
    for (int i = 0; i < LED_COUNT; i++) {
      if (desired[i] != lastLedColors[i]) { changed = true; break; }
    }
    if (!changed) return;
  }

  //  3. Применяем изменения и отправляем.
  //  Прямой leds->show() (не через ledShow()), потому что ledShow()
  //  сбрасывает ledCacheValid. А здесь мы хотим оставить кэш валидным —
  //  только что синхронизировали его с физическим состоянием.
  for (int i = 0; i < LED_COUNT; i++) {
    ledSet(i, desired[i]);
    lastLedColors[i] = desired[i];
  }
  leds->show();
  ledCacheValid = true;
}

#else

//  LED отключены: updateLeds — пустая функция. Все её вызовы
//  компилятор вырежет.
void updateLeds() { }

#endif

// ============================================================================
//  ХЕЛПЕРЫ
// ============================================================================
inline bool btnPressed(uint8_t idx)  { return buttons[idx].justPressed; }
inline bool btnReleased(uint8_t idx) { return buttons[idx].justReleased; }
inline bool btnHeld(uint8_t idx)     { return buttons[idx].stable; }

#endif