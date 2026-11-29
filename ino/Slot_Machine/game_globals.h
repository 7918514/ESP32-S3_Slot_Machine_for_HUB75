// ============================================================================
//  game_globals.h — общие глобальные переменные
// ============================================================================
//  Что лежит в этом файле:
//    - Полный массив ставок BET_STEPS[] и его размер BET_STEPS_COUNT
//    - extern-объявления всех глобальных переменных (сами переменные
//      определены в storage.h)
//    - Forward declarations всех механик (doSpin, doBonusEnter и т.д.)
//    - Inline-хелперы: clampU64, getStreakMultiplier, findMaxAvailableBet,
//      autoAdjustBet, autoExitAllIfMaxed, resolveIdleState,
//      computeSpinFrames
//
//  Этот файл подключается всеми модулями, которым нужны глобальные
//  переменные или хелперы. Сам ничего не определяет — только объявляет.
//
//  Adafruit_NeoPixel:
//    #include <Adafruit_NeoPixel.h> и extern Adafruit_NeoPixel *leds
//    обёрнуты в #if LEDS_ENABLED. При LEDS_ENABLED 0 библиотека
//    полностью исключается из сборки — компилятор не подключает ни .h,
//    ни .cpp файлы. Тип Adafruit_NeoPixel в остальных местах не
//    используется (все обращения к leds идут через хелперы
//    ledSet/ledShow/ledColor в input.h, которые тоже под #if).
// ============================================================================
#ifndef GAME_GLOBALS_H
#define GAME_GLOBALS_H

#include <Arduino.h>

#if LEDS_ENABLED
#include <Adafruit_NeoPixel.h>
#endif

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include "game_state.h"
#include "slot_machine.h"

// ---------- Объекты железа ----------
extern MatrixPanel_I2S_DMA *dma_display;

//  Объект WS2812 существует только при LEDS_ENABLED 1. При 0 его нет,
//  хелперы ledSet/ledShow/ledColor пустые, обращаться к нему некому.
#if LEDS_ENABLED
extern Adafruit_NeoPixel    *leds;
#endif

// ---------- Игровые значения (все uint64_t) ----------
extern uint64_t currentCredits;
extern uint64_t currentBet;
extern uint64_t pendingWin;
extern uint64_t activeBet;

// ---------- Ставка ALL ----------
extern bool betAll;

// ---------- Флаги «упёрлись в потолок» ----------
//  Косметические флаги для показа MAX в полях кредит и выигрыш.
//  Устанавливаются при срабатывании клампа по MAX_BALANCE / MAX_WIN,
//  сбрасываются в начале нового спина и при Reset.
extern bool creditAtMax;
extern bool winAtMax;

extern uint8_t  winStreak;
extern uint8_t  currentMultiplier;

extern uint16_t pool_x2_count;

extern bool     has_freespin;
extern uint64_t frozen_bet;

extern int finalReels[3];
extern int idleOffsetY[3];

extern GameState gameState;

// ---------- Спин ----------
extern bool     spin_active;
extern bool     spin_result_ready;
extern int      spin_target[3];
extern uint64_t spin_active_bet;

// ---------- Hold & Spin ----------
extern bool holdspin_locked[3];
extern bool holdspin_active;

// ---------- Gamble ----------
extern uint64_t gamble_sum;
extern bool     gamble_attempt_active;
extern uint8_t  gamble_result;

// ---------- Bonus ----------
extern uint8_t bonus_box_prize[3];
extern int8_t  bonus_chosen;
extern bool    bonus_from_holdspin;

// ---------- Прочие флаги ----------
extern bool          blinkState;
extern unsigned long blinkLastToggle;
extern bool          resetBlinkActive;
extern bool          showMultiplier;
extern bool          betChanged;
extern unsigned long lastUserActionTime;
extern bool          recoveryPending;

// ---------- Переменные рендера ----------
extern int  rStop[3];
extern int  rNext[3];
extern int  rOffset[3];
extern bool rInvert[3];
extern bool rMarquee;
extern int  rMarqueeFr;

// ---------- Перетекание выигрыша ----------
extern bool          winTransferActive;
extern unsigned long winTransferStartTime;
extern int           winTransferTargetX;
extern uint64_t      winTransferBalance;
extern uint64_t      winTransferValue;

// ---------- Накрутка выигрыша ----------
extern bool winScrolling;

// ---------- Диагностические счётчики (только для DEBUG-логов) ----------
//  Определены в storage.h. НЕ обнуляются в doReset() — только при
//  потере питания. Используются исключительно для маркировки строк
//  в Serial Monitor: [SPIN#N], [H&S#N], [GAMBLE#N], [BONUS#N].
//
//  Всё под #if DEBUG: при DEBUG 0 переменные и все их инкременты
//  вырезаются препроцессором (0 байт ОЗУ и 0 байт Flash).
#if DEBUG
extern uint16_t spin_counter;      // счётчик спинов основной игры
extern uint16_t hns_counter;
extern uint16_t gamble_counter;
extern uint16_t bonus_counter;
extern uint16_t gamble_attempt_num;

//  Уровень источника текущего pendingWin (0..3).
//  См. подробный комментарий в storage.h.
extern uint8_t pending_level;
#endif  // DEBUG

// ============================================================================
//  ПОЛНЫЙ МАССИВ СТАВОК (49 ступеней) - ТАБЛИЦА СТАВОК
// ============================================================================
//  Единственный источник истины для всех ступеней ставок. Построен по
//  единому паттерну ×1, 2, 5 от каждой декады — всего 16 порядков
//  (10^0 .. 10^15). Массив отсортирован по возрастанию, что позволяет
//  использовать ранний break при поиске максимальной доступной ставки.
//
//  Последние ступени:
//    ... 2Q, 5Q, 7Q(MAX_BET)
//
//  «Нестандартная» ступень 7Q добавлена как верхняя граница ставки.
//  Значение 7Q = MAX_BET (см. game_state.h). Формула максимального
//  выигрыша за спин: 100 × 7Q × 5 × 2 = 7E ≤ MAX_WIN = 9E — без
//  обрезки в пиковом сценарии.
//
//  inline constexpr — внешняя линковка и ровно один экземпляр массива
//  в программе, без необходимости отдельного .cpp-файла. Определение
//  находится здесь, а не в storage.h, потому что хелперы
//  findMaxAvailableBet / autoAdjustBet (ниже в этом файле) используют
//  массив, а storage.h включается в Slot_Machine.ino позже.
//
//  Ставка ALL («ва-банк» = credit + pendingWin) не входит в массив,
//  она реализована отдельным флагом betAll. В режиме ALL activeBet
//  клампится по MAX_BET (см. doSpin). Если total ≥ MAX_BET,
//  режим ALL автоматически сбрасывается (см. autoExitAllIfMaxed).
inline constexpr uint64_t BET_STEPS[] = {
  // ── 10^0 ────────────────────────────────────────────────────────────────
  1ULL, 2ULL, 5ULL,
  // ── 10^1 ────────────────────────────────────────────────────────────────
  10ULL, 20ULL, 50ULL,
  // ── 10^2 ────────────────────────────────────────────────────────────────
  100ULL, 200ULL, 500ULL,
  // ── 10^3 ────────────────────────────────────────────────────────────────
  1000ULL, 2000ULL, 5000ULL,
  // ── 10^4 ────────────────────────────────────────────────────────────────
  10000ULL, 20000ULL, 50000ULL,
  // ── 10^5 ────────────────────────────────────────────────────────────────
  100000ULL, 200000ULL, 500000ULL,
  // ── 10^6 ────────────────────────────────────────────────────────────────
  1000000ULL, 2000000ULL, 5000000ULL,
  // ── 10^7 ────────────────────────────────────────────────────────────────
  10000000ULL, 20000000ULL, 50000000ULL,
  // ── 10^8 ────────────────────────────────────────────────────────────────
  100000000ULL, 200000000ULL, 500000000ULL,
  // ── 10^9 ────────────────────────────────────────────────────────────────
  1000000000ULL, 2000000000ULL, 5000000000ULL,
  // ── 10^10 ───────────────────────────────────────────────────────────────
  10000000000ULL, 20000000000ULL, 50000000000ULL,
  // ── 10^11 ───────────────────────────────────────────────────────────────
  100000000000ULL, 200000000000ULL, 500000000000ULL,
  // ── 10^12 ───────────────────────────────────────────────────────────────
  1000000000000ULL, 2000000000000ULL, 5000000000000ULL,
  // ── 10^13 ───────────────────────────────────────────────────────────────
  10000000000000ULL, 20000000000000ULL, 50000000000000ULL,
  // ── 10^14 ───────────────────────────────────────────────────────────────
  100000000000000ULL, 200000000000000ULL, 500000000000000ULL,
  // ── 10^15: 1Q, 2Q, 5Q, 7Q (= MAX_BET) ───────────────────────────────────
  1000000000000000ULL, 2000000000000000ULL, 5000000000000000ULL, 7000000000000000ULL
};

inline constexpr uint8_t BET_STEPS_COUNT =
    sizeof(BET_STEPS) / sizeof(BET_STEPS[0]);

// ============================================================================
//  FORWARD DECLARATIONS МЕХАНИК
// ============================================================================
void doBonusEnter(bool from_holdspin);
void doBonusChoose();
void doBonusExit();
void doGambleEnter();
void doGambleExit();
void doGambleRoll();
void doHoldSpinToggle(int idx);
void doHoldSpinRun();
void doBetUp();
void doBetDown();
void doBetMax();

// ============================================================================
//  ВСТРОЕННЫЕ ХЕЛПЕРЫ (inline)
// ============================================================================

//  clampU64 — обрезает значение по верхней границе. Единая точка контроля
//  для всех операций, потенциально приводящих к переполнению.
inline uint64_t clampU64(uint64_t v, uint64_t maxValue) {
  return (v > maxValue) ? maxValue : v;
}

//  getStreakMultiplier — вернуть множитель по длине серии.
inline int getStreakMultiplier(int streak) {
  if (streak <= 1) return 1;
  int idx = streak - 1;
  if (idx >= (int)STREAK_MULTIPLIERS_COUNT)
    idx = (int)STREAK_MULTIPLIERS_COUNT - 1;
  return pgm_read_byte(&STREAK_MULTIPLIERS[idx]);
}

//  findMaxAvailableBet — вернуть максимальную ставку из массива, которая
//  не превышает total. Если такой нет — вернуть 0.
inline uint64_t findMaxAvailableBet(uint64_t total) {
  uint64_t maxBet = 0;
  for (int i = 0; i < BET_STEPS_COUNT; i++) {
    if (BET_STEPS[i] <= total) maxBet = BET_STEPS[i];
    else break;
  }
  return maxBet;
}

//  autoAdjustBet — понижает currentBet до максимально доступной из
//  массива. НЕ повышает. НЕ трогает ставку при активном режиме ALL.
//
//  При активном фриспине (has_freespin == true) ставка на табло
//  синхронизируется с frozen_bet — ставкой, по которой реально
//  играется фриспин. Иначе autoAdjustBet мог бы понизить currentBet
//  из-за низкого баланса, и табло перестало бы соответствовать
//  фактической ставке спина.
//
//  Порядок проверок:
//    1. betAll — если режим ALL активен, табло показывает «ALL»,
//       currentBet не трогаем (его снимок хранится отдельно и
//       используется при переходе из ALL).
//    2. has_freespin — синхронизируем currentBet = frozen_bet.
//
//  Защита frozen_bet > 0: в нормальном потоке frozen_bet всегда > 0
//  (loadAll аннулирует фриспин при frozen_bet == 0, а doBonusEnter
//  выставляет frozen_bet = activeBet при любом непустом спине).
//  Проверка — на случай будущих правок / аномалий.
inline void autoAdjustBet() {
  if (betAll) return;

  if (has_freespin) {
    if (frozen_bet > 0) currentBet = frozen_bet;
    return;
  }

  uint64_t total = currentCredits + pendingWin;
  if (currentBet <= total) return;

  uint64_t maxBet = findMaxAvailableBet(total);
  if (maxBet == 0) maxBet = BET_STEPS[0];
  currentBet = maxBet;
}

//  autoExitAllIfMaxed — если активен режим ALL и общий баланс
//  (credit + pending) достиг MAX_BET, автоматически переключиться
//  на ставку MAX_BET и снять флаг betAll.
//
//  Зачем это нужно: ALL ставит activeBet = min(total, MAX_BET). Как
//  только total ≥ MAX_BET, ALL фактически ставит MAX_BET, и его
//  отображение «ALL» вводит игрока в заблуждение (на экране ALL,
//  в расчётах 7Q). Условие >=, потому что при точном равенстве
//  ограничение уже включается.
//
//  Хелпер идемпотентен: повторный вызов при betAll == false ничего
//  не делает. Состояние в NVS не сохраняется — сохранение произойдёт
//  в конце той операции, в потоке которой был вызван хелпер.
//  При перезагрузке состояние самовосстанавливается через loadAll.
inline void autoExitAllIfMaxed() {
  if (!betAll) return;
  uint64_t total = currentCredits + pendingWin;
  if (total >= MAX_BET) {
    betAll = false;
    currentBet = MAX_BET;
  }
}

//  resolveIdleState — единая точка перехода в IDLE/NO_CASH.
//  Обязанности:
//    1. Вызвать autoAdjustBet().
//    2. Если баланс пуст — сбросить мигание и вернуть NO_CASH.
//    3. Иначе — IDLE.
inline GameState resolveIdleState() {
  autoAdjustBet();
  //  Фриспин даёт право на спин даже при нулевом балансе.
  //  В этом случае остаёмся в IDLE: игрок нажмёт SPIN, doSpin увидит
  //  has_freespin и сыграет по frozen_bet. NO_CASH — только когда
  //  играть нечем совсем (ни баланса, ни фриспина).
  if (currentCredits == 0 && pendingWin == 0 && !has_freespin) {
    blinkState = true;
    blinkLastToggle = millis();
#if DEBUG
    //  Маркер окончания игры — отдельная строка, чтобы легко найти
    //  в логе момент, когда баланс обнулился. Поля:
    //    spins     — общее число спинов за сессию (spin_counter);
    //    BET       — на какой ставке закончил игрок (currentBet);
    //    pool_x2   — накопленный, но неиспользованный пул ×2.
    //  Дополнительно указываем state=NO_CASH для совместимости с
    //  поиском по логу.
    Serial.printf("[NO CASH] Game Over | spins=%u | BET=%llu | pool_x2=%u | state=NO_CASH\n",
                  spin_counter,
                  (unsigned long long)currentBet,
                  (unsigned)pool_x2_count);
#endif  // DEBUG
    return STATE_NO_CASH;
  }
  return STATE_IDLE;
}

// ============================================================================
//  computeSpinFrames — сколько кадров ещё крутить барабан после отпускания SPIN
// ============================================================================
//  Параметры:
//    offsetY      — текущее смещение ленты в пикселях (в момент отпускания
//                   обычно чётное, 12..30, но функция работает с любым).
//    transitions  — сколько переходов ленты нужно выполнить. Каждый переход
//                   сдвигает cStop на nextStop и даёт шанс применить lock.
//                   Требование: transitions >= 2.
//    bounceFrames — сколько ДОПОЛНИТЕЛЬНЫХ кадров scroll после последнего
//                   перехода. Создаёт «запас» пикселей, который затем
//                   отыгрывается обратно в bounce-фазе (1 px/кадр).
//
//  Возвращает:
//    Количество кадров scroll-фазы (stepsLeft).
//
//  Математика:
//    FPS = REEL_STEP_PX / SPIN_SCROLL_STEP       — кадров на один переход
//    T   = ceil((REEL_SCROLL_RESET_Y - offsetY) / SPIN_SCROLL_STEP)
//    stepsLeft = T + (transitions - 1) * FPS + bounceFrames
//
//  При изменении SPIN_SCROLL_STEP или REEL_STEP_PX логика lock
//  остаётся корректной автоматически.
inline int computeSpinFrames(int offsetY, int transitions, int bounceFrames) {
  const int fps  = REEL_STEP_PX / SPIN_SCROLL_STEP;
  const int dist = REEL_SCROLL_RESET_Y - offsetY;
  const int t    = (dist <= 0) ? 0
                               : (dist + SPIN_SCROLL_STEP - 1) / SPIN_SCROLL_STEP;
  return t + (transitions - 1) * fps + bounceFrames;
}

#endif