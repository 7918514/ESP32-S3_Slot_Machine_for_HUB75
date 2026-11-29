// ============================================================================
//  storage.h — глобальные переменные и энергонезависимая память (NVS)
// ============================================================================
//  Что лежит в этом файле:
//    - Определения всех глобальных переменных игры
//    - Функции сохранения/загрузки состояния в NVS (Preferences)
//    - Полная инициализация с проверками целостности (loadAll)
//
//  ФАЙЛ ПОДКЛЮЧАЕТСЯ ОДИН РАЗ — в главном .ino, до ui.h и mechanics*.h.
//  Порядок важный: BET_STEPS должен быть определён до глобальных переменных,
//  потому что currentBet инициализируется значением BET_STEPS[0].
//
//  ВЕРСИЯ NVS: namespace "slot".
//
//  ХРАНЕНИЕ БЛОБАМИ:
//    Все сохраняемые поля упакованы в 5 структур-блобов (StateBlob,
//    SpinBlob, GambleBlob, BonusBlob, HoldBlob). Каждый блоб пишется
//    одной NVS-транзакцией putBytes — атомарно (всё или ничего) и за
//    одну операцию flash, а не за N последовательных putUChar/putULong64.
//
//    Причина: NVS-запись блокирует выполнение (5–20 мс на ключ, до
//    200–500 мс при компакции страницы). Множественные put-вызовы в
//    hot path (отпускание SPIN, старт спина, бросок Gamble) давали
//    заметное «подтормаживание» анимации. Один putBytes на блоб
//    сокращает это в разы. Побочный плюс — атомарность: при пропадании
//    питания блоб либо записан целиком, либо нет, без промежуточных
//    состояний.
//
//    Формат блобов фиксирован и НЕ версионируется: каждая прошивка
//    выполняется с полным стиранием NVS (Arduino IDE: «Erase Flash:
//    All Flash Contents»). При смене состава полей — обязательное
//    стирание перед прошивкой. См. README проекта.
//
//    Структуры объявлены с __attribute__((packed)) — предсказуемый
//    размер без выравнивания компилятором. Это позволяет безопасно
//    лить сырой блоб через putBytes и читать getBytes.
// ============================================================================
#ifndef STORAGE_H
#define STORAGE_H

#include <Arduino.h>
#include <Preferences.h>
#include "game_globals.h"
#include "game_state.h"
#include "slot_machine.h"

// ============================================================================
//  ОПРЕДЕЛЕНИЯ ГЛОБАЛЬНЫХ ПЕРЕМЕННЫХ
// ============================================================================
//  Все денежные величины — uint64_t. Потолки MAX_BALANCE / MAX_WIN / MAX_BET
//  гарантируют отсутствие переполнения (см. game_state.h).

// ---------- Игровые значения ----------
uint64_t currentCredits = START_CREDITS;   // «кошелёк» игрока
uint64_t currentBet     = BET_STEPS[0];    // ставка «на табло»
uint64_t pendingWin     = 0;               // выигрыш, ещё не зачисленный
uint64_t activeBet      = 0;               // снимок ставки текущего спина

// ---------- Ставка ALL ----------
//  Когда true — при каждом спине activeBet = min(credit + pendingWin, MAX_BET).
//  currentBet хранит снимок activeBet для отображения, в расчётах
//  напрямую не используется. Флаг сохраняется в NVS.
//
//  Как только credit + pending ≥ MAX_BET, режим ALL теряет смысл
//  и автоматически сбрасывается (см. autoExitAllIfMaxed).
bool betAll = false;

// ---------- Флаги «упёрлись в потолок» ----------
//  Косметические флаги для отображения «MAX» в полях кредит и выигрыш.
//  Устанавливаются в момент, когда соответствующее поле НЕ смогло принять
//  всё, что в него пытались записать (сработал clampU64 по MAX_BALANCE
//  или MAX_WIN). Сбрасываются в начале нового спина и при Reset.
//
//  НЕ сохраняются в NVS — это состояние сессии, а не игры.
bool creditAtMax = false;
bool winAtMax    = false;

// ---------- Серия выигрышей ----------
uint8_t winStreak = 0;
uint8_t currentMultiplier = 1;

// ---------- Пул призовых ×2 ----------
uint16_t pool_x2_count = START_POOL_X2;

// ---------- Фриспин ----------
bool     has_freespin = false;
uint64_t frozen_bet   = 0;   // ставка, замороженная при входе в Bonus

// ---------- Положение барабанов ----------
int finalReels[3] = {0, 0, 0};
int idleOffsetY[3] = {REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y};

// ---------- Конечный автомат ----------
GameState gameState = STATE_IDLE;

// ---------- Флаги активного спина ----------
bool     spin_active       = false;
bool     spin_result_ready = false;
int      spin_target[3]    = {0, 0, 0};
uint64_t spin_active_bet   = 0;
bool     spin_is_freespin  = false;

// ---------- Hold & Spin ----------
bool holdspin_locked[3] = {false, false, false};
bool holdspin_active    = false;

// ---------- Gamble ----------
uint64_t gamble_sum            = 0;
bool     gamble_attempt_active = false;
uint8_t  gamble_result         = GAMBLE_RESULT_NONE;

// ---------- Bonus ----------
uint8_t bonus_box_prize[3] = {BONUS_PRIZE_NONE, BONUS_PRIZE_NONE, BONUS_PRIZE_NONE};
int8_t  bonus_chosen       = -1;
bool    bonus_from_holdspin = false;

// ---------- Прочие флаги ----------
bool          blinkState           = false;
unsigned long blinkLastToggle      = 0;
bool          resetBlinkActive     = false;
bool          showMultiplier       = false;
bool          betChanged           = false;
unsigned long lastUserActionTime   = 0;
bool          recoveryPending      = false;

// ---------- Переменные рендера ----------
int  rStop[3]   = {0, 0, 0};
int  rNext[3]   = {0, 0, 0};
int  rOffset[3] = {REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y};
bool rInvert[3] = {false, false, false};
bool rMarquee   = false;
int  rMarqueeFr = 0;

// ---------- Анимация перетекания выигрыша ----------
uint64_t      winTransferBalance   = 0;
uint64_t      winTransferValue     = 0;
bool          winTransferActive    = false;
unsigned long winTransferStartTime = 0;
int           winTransferTargetX   = 0;

// ---------- Накрутка выигрыша ----------
bool winScrolling = false;

// ---------- Состояние дрейфа монетки в Gamble ----------
//  Используется для визуальной НЕПРЕРЫВНОСТИ анимации между двумя
//  фазами Gamble:
//
//    Фаза 1 (пассивный дрейф) — handleInGamble в главном .ino.
//      Когда игрок ничего не нажимает, монетки медленно прокручиваются
//      (1 px за кадр, кадр каждые ~60 мс). Состояние накапливается в этих
//      четырёх переменных.
//
//    Фаза 2 (активная прокрутка) — doGambleRoll в mechanics_modes.h.
//      Когда игрок нажимает SPIN, прокрутка должна НАЧАТЬСЯ с того же
//      положения, что видно на экране, — без визуального «перескока».
//
//  Поля:
//    gamble_drift_top       — символ, который сейчас сверху (уходит вверх);
//    gamble_drift_bot       — символ, который сейчас снизу (приходит снизу);
//    gamble_drift_offset    — текущее смещение в пикселях (0..REEL_STEP_PX);
//    gamble_drift_last_time — millis() последнего кадра дрейфа.
//
//  ВАЖНО: это чисто визуальное состояние. Оно не влияет на результат
//  броска (esp_random), на суммы, на NVS. При потере питания / RESET
//  всё инициализируется начальными значениями — безопасно.
int           gamble_drift_top       = GAMBLE_RESULT_EAGLE;
int           gamble_drift_bot       = GAMBLE_RESULT_TAILS;
int           gamble_drift_offset    = 0;
unsigned long gamble_drift_last_time = 0;

// ============================================================================
//  ДИАГНОСТИЧЕСКИЕ ПЕРЕМЕННЫЕ (только для DEBUG-логов)
// ============================================================================
//  Всё, что ниже, используется ИСКЛЮЧИТЕЛЬНО для маркировки строк
//  в Serial Monitor. Игровая логика на эти переменные не опирается.
//  При DEBUG 0 весь блок (включая определения и все присваивания
//  в mechanics*.h) вырезается препроцессором — 0 байт ОЗУ и 0 байт Flash.
#if DEBUG

// ---------- Сквозные счётчики механик ----------
//  Каждая сессия вторичной механики получает свой сквозной номер:
//    [SPIN#1], [SPIN#2], ...           — спины основной игры;
//    [H&S#1], [H&S#2], ...             — попытки Hold & Spin;
//    [GAMBLE#1], [GAMBLE#2], ...       — сессии Gamble (не броски!);
//    [BONUS#1], [BONUS#2], ...         — сессии Bonus.
//
//  НЕ обнуляются в doReset() — обнуляются только при физическом RESET
//  ESP32 / потере питания. Так задумано: игрок видит, что сделал
//  сброс (по строке [RESET]), но номера продолжают расти, что помогает
//  сверять логи между сессиями.
uint16_t spin_counter   = 0;
uint16_t hns_counter    = 0;
uint16_t gamble_counter = 0;
uint16_t bonus_counter  = 0;

//  Номер текущей попытки внутри одной сессии Gamble. Сбрасывается
//  в doGambleEnter() и увеличивается в doGambleRoll() на каждый бросок.
uint16_t gamble_attempt_num = 0;

// ---------- Уровень источника текущего pendingWin ----------
//  Хранит уровень механики, из которой пришли деньги в pendingWin.
//  Используется ТОЛЬКО для выбора префикса в логе (см. prefixForLevel
//  в mechanics_modes.h). Уровни в дереве лога:
//    0 — основная игра: спин (win/loss), Reset (нет префикса в логе);
//    1 — H&S, BONUS-из-IDLE;
//    2 — BONUS-из-H&S, GAMBLE после H&S-win или после BONUS-из-IDLE;
//    3 — GAMBLE после BONUS-из-H&S, FREE из BONUS-из-H&S.
//
//  Не сохраняется в NVS: при восстановлении после power-loss в loadAll
//  ставится эмпирически (BONUS → 1 или 2 по bonus_from_holdspin,
//  иначе 0).
uint8_t pending_level = 0;

#endif  // DEBUG

// ============================================================================
//  ОБЪЕКТ Preferences
// ============================================================================
//  Единый объект на всё приложение. Открывается в setup() с именем
//  пространства "slot". nvsReady — защитный флаг: до begin() вызовы
//  save-функций игнорируются, чтобы случайно не записать мусор.
Preferences prefs;

static bool nvsReady = false;

// ============================================================================
//  СТРУКТУРЫ БЛОБОВ (фиксированный формат, без версионирования)
// ============================================================================
//  Каждая структура — один NVS-блоб под своим ключом. Размер
//  фиксирован: __attribute__((packed)) отключает выравнивание,
//  sizeof(struct) == сумма размеров полей.
//
//  Поля bool хранятся как uint8_t (0 = false, 1 = true) — для
//  предсказуемого размера в блобе. При загрузке преобразуются
//  обратно через != 0.
//
//  При изменении состава полей — обязательное полное стирание NVS
//  перед прошивкой. Иначе старый блоб будет прочитан с неверными
//  смещениями. См. README.
//
//  Ключи NVS:
//    "state"  → StateBlob   (50 байт)  — основное игровое состояние
//    "spin"   → SpinBlob    (21 байт)  — активный спин (pending/result)
//    "gamble" → GambleBlob  (10 байт)  — сессия Gamble
//    "bonus"  → BonusBlob   (5 байт)   — сессия Bonus
//    "hold"   → HoldBlob    (4 байта)  — состояние Hold & Spin

//  Основное игровое состояние. Сохраняется через saveState() при
//  любой смене баланса, ставки, состояния КА, позиций барабанов,
//  серии, пула или фриспина. Читается в loadAll() как основа.
//
//  Поле state хранит текущий gameState (устойчивое или транзитное —
//  loadAll корректно обрабатывает оба случая: транзитные состояния
//  конвертируются в соответствующие устойчивые или в IDLE).
struct __attribute__((packed)) StateBlob {
  uint64_t credit;          // currentCredits
  uint64_t bet;             // currentBet
  uint64_t pending;         // pendingWin
  uint64_t activeBet;       // activeBet
  uint64_t frozen_bet;      // frozen_bet (для фриспина)
  uint8_t  betAll;          // betAll (0/1)
  uint8_t  betChanged;      // betChanged (0/1)
  uint8_t  has_freespin;    // has_freespin (0/1)
  uint8_t  winStreak;       // winStreak
  uint16_t pool_x2_count;   // pool_x2_count
  uint8_t  fr0, fr1, fr2;   // finalReels[0..2]
  uint8_t  state;           // gameState
};

//  Состояние активного спина. Пишется в два этапа:
//    1. saveSpinPending() — spinAct=1, spinReady=0, actBet=... (старт)
//    2. saveSpinResult()  — spinReady=1, target0..2=... (после отпускания)
//  clearSpinFlag() — обнуляет блоб (спин завершён).
//
//  activeBet дублируется здесь (помимо StateBlob) намеренно: при
//  power-loss между saveState() и saveSpinPending() состояние state
//  может содержать уже списанную ставку, а без дубля activeBet
//  нельзя корректно восстановить снимок спина.
//
//  При power-loss в момент между saveSpinPending и saveSpinResult:
//  spinAct=1, spinReady=0 → спин отменяется, actBet возвращается
//  в кредит (см. loadAll).
//  После saveSpinResult: spinAct=1, spinReady=1 → recovery,
//  анимация воспроизводится заново с сохранёнными target-позициями.
//  Состояние активного спина. Пишется в два этапа:
//    1. saveSpinPending() — spinAct=1, spinReady=0, actBet=... (старт)
//    2. saveSpinResult()  — spinReady=1, target0..2=... (после отпускания)
//  clearSpinFlag() — обнуляет блоб (спин завершён).
//
//  spinIsFreespin сохраняется, чтобы при power-loss во время фриспина
//  и последующем recovery поле «Выигрыш» продолжало показывать FREE
//  (см. updateScoreboard в ui.h). В нормальном потоке (без recovery)
//  не нужно — глобальная spin_is_freespin сбрасывается в doSpin после
//  processSpinResult. При recovery — восстанавливается из блоба в loadAll
//  и сбрасывается в doSpinRecovery после processSpinResult.
struct __attribute__((packed)) SpinBlob {
  uint8_t  spinAct;         // 1 = спин активен
  uint8_t  spinReady;       // 1 = spin_target готов
  uint8_t  target0;         // spin_target[0]
  uint8_t  target1;         // spin_target[1]
  uint8_t  target2;         // spin_target[2]
  uint8_t  spinIsFreespin;  // 1 = текущий спин — фриспин (для recovery)
  uint64_t actBet;          // spin_active_bet (снимок ставки спина)
  uint64_t activeBet;       // activeBet на момент старта
};

//  Сессия Gamble. Сохраняется при входе, на каждом броске и при
//  выходе. Позволяет восстановить незавершённый бросок после
//  power-loss (см. §19.4).
struct __attribute__((packed)) GambleBlob {
  uint64_t gambleSum;       // gamble_sum
  uint8_t  gambleRes;       // gamble_result (NONE/EAGLE/TAILS)
  uint8_t  gambleAct;       // gamble_attempt_active (0/1)
};

//  Сессия Bonus. Сохраняется при входе, выборе коробки и выходе.
//  Позволяет восстановить состояние показа приза (см. §19.5).
struct __attribute__((packed)) BonusBlob {
  uint8_t bprize0, bprize1, bprize2;   // bonus_box_prize[0..2]
  int8_t  bchosen;                     // bonus_chosen (-1 = не выбран)
  uint8_t bfromhold;                   // bonus_from_holdspin (0/1)
};

//  Состояние Hold & Spin (зажатые слоты). Сохраняется при каждом
//  переключении слота в CHOOSE_HOLD. После восстановления из NVS
//  игра возвращается в CHOOSE_HOLD с зажатыми барабанами.
struct __attribute__((packed)) HoldBlob {
  uint8_t hl0, hl1, hl2;    // holdspin_locked[0..2] (0/1)
  uint8_t hactive;          // holdspin_active (0/1)
};

// ============================================================================
//  СОХРАНЕНИЕ
// ============================================================================

//  saveState() — основная функция сохранения. Пишет ВЕСЬ StateBlob
//  одной транзакцией. Вызывается при любой смене баланса, ставки,
//  состояния КА, позиций барабанов, серии, пула, фриспина.
//
//  Если nvsReady == false (до begin()) — no-op: защита от записи
//  в неинициализированный NVS.
void saveState() {
  if (!nvsReady) return;

  StateBlob s;
  s.credit         = currentCredits;
  s.bet            = currentBet;
  s.pending        = pendingWin;
  s.activeBet      = activeBet;
  s.frozen_bet     = frozen_bet;
  s.betAll         = betAll       ? 1 : 0;
  s.betChanged     = betChanged   ? 1 : 0;
  s.has_freespin   = has_freespin ? 1 : 0;
  s.winStreak      = winStreak;
  s.pool_x2_count  = pool_x2_count;
  s.fr0            = (uint8_t)finalReels[0];
  s.fr1            = (uint8_t)finalReels[1];
  s.fr2            = (uint8_t)finalReels[2];
  s.state          = (uint8_t)gameState;

  prefs.putBytes("state", &s, sizeof(s));
}

//  saveSpinPending() — вызывается в момент старта спина/H&S, до
//  первой анимации. Фиксирует: спин активен, результата ещё нет,
//  actBet = снимок ставки (для возврата при отмене), activeBet.
//
//  target0..2 обнуляются — старые значения из предыдущего спина
//  не должны «утечь» в recovery. spinReady = 0 гарантирует, что
//  loadAll не попытается восстановить анимацию по stale-целям.
void saveSpinPending() {
  if (!nvsReady) return;

  SpinBlob s;
  s.spinAct        = 1;
  s.spinReady      = 0;
  s.target0        = 0;
  s.target1        = 0;
  s.target2        = 0;
  s.spinIsFreespin = spin_is_freespin ? 1 : 0;
  s.actBet         = spin_active_bet;
  s.activeBet      = activeBet;

  prefs.putBytes("spin", &s, sizeof(s));
}

//  saveSpinResult() — вызывается при отпускании SPIN, до начала
//  decel-фазы. Фиксирует: результат готов, spin_target сохранён.
//  При power-loss после этого вызова loadAll воспроизведёт анимацию
//  с теми же позициями (recovery, §19.2).
void saveSpinResult() {
  if (!nvsReady) return;

  SpinBlob s;
  s.spinAct        = 1;
  s.spinReady      = 1;
  s.target0        = (uint8_t)spin_target[0];
  s.target1        = (uint8_t)spin_target[1];
  s.target2        = (uint8_t)spin_target[2];
  s.spinIsFreespin = spin_is_freespin ? 1 : 0;
  s.actBet         = spin_active_bet;
  s.activeBet      = activeBet;

  prefs.putBytes("spin", &s, sizeof(s));
}

//  clearSpinFlag() — сбрасывает блоб спина после завершения.
//  Обнуляет ВСЕ поля SpinBlob (spinAct, spinReady, targets, actBet,
//  activeBet) — атомарно, одной транзакцией.
void clearSpinFlag() {
  if (!nvsReady) return;

  SpinBlob s;
  memset(&s, 0, sizeof(s));

  prefs.putBytes("spin", &s, sizeof(s));
}

//  saveGambleState() — сохраняет состояние Gamble (сумма, результат
//  броска, флаг активной попытки).
void saveGambleState() {
  if (!nvsReady) return;

  GambleBlob g;
  g.gambleSum = gamble_sum;
  g.gambleRes = gamble_result;
  g.gambleAct = gamble_attempt_active ? 1 : 0;

  prefs.putBytes("gamble", &g, sizeof(g));
}

//  saveBonusState() — сохраняет раскладку призов Bonus и выбранную
//  коробку.
void saveBonusState() {
  if (!nvsReady) return;

  BonusBlob b;
  b.bprize0   = bonus_box_prize[0];
  b.bprize1   = bonus_box_prize[1];
  b.bprize2   = bonus_box_prize[2];
  b.bchosen   = bonus_chosen;
  b.bfromhold = bonus_from_holdspin ? 1 : 0;

  prefs.putBytes("bonus", &b, sizeof(b));
}

//  saveHoldSpinState() — сохраняет состояние H&S (зажатые слоты,
//  флаг активного перекрута).
void saveHoldSpinState() {
  if (!nvsReady) return;

  HoldBlob h;
  h.hl0     = holdspin_locked[0] ? 1 : 0;
  h.hl1     = holdspin_locked[1] ? 1 : 0;
  h.hl2     = holdspin_locked[2] ? 1 : 0;
  h.hactive = holdspin_active    ? 1 : 0;

  prefs.putBytes("hold", &h, sizeof(h));
}

// ============================================================================
//  ПОЛНАЯ ЗАГРУЗКА С ПРОВЕРКАМИ ЦЕЛОСТНОСТИ
// ============================================================================
//  Читает 5 блобов из NVS, проверяет валидность полей, обрабатывает
//  особые ситуации (прерванный спин, активный Bonus, зажатые слоты H&S).
//  В конце — autoExitAllIfMaxed() и autoAdjustBet().
//
//  Валидации диапазонов (finalReels < REEL_STRIP_SIZE, pool_x2 ≤ 99,
//  currentBet ∈ BET_STEPS, bonus_box_prize ∈ {MONEY/X2/FREE}) —
//  защита от порчи NVS (сбой питания в момент записи/компакции,
//  случайные биты). Не связаны с версионированием формата: даже
//  при полном стирании NVS между прошивками эти проверки ловят
//  редкие аппаратные сбои.
void loadAll() {
  // ---------- StateBlob ----------
  StateBlob s;
  bool stateLoaded = (prefs.getBytes("state", &s, sizeof(s)) == sizeof(s));

  if (!stateLoaded) {
    //  Первый запуск (NVS пуст) или ключ повреждён. Дефолты.
    s.credit         = START_CREDITS;
    s.bet            = BET_STEPS[0];
    s.pending        = 0;
    s.activeBet      = 0;
    s.frozen_bet     = 0;
    s.betAll         = 0;
    s.betChanged     = 0;
    s.has_freespin   = 0;
    s.winStreak      = 0;
    s.pool_x2_count  = START_POOL_X2;
    s.fr0 = s.fr1 = s.fr2 = 0;
    s.state          = (uint8_t)STATE_IDLE;
  }

  currentCredits = s.credit;
  currentBet     = s.bet;
  pendingWin     = s.pending;
  activeBet      = s.activeBet;
  frozen_bet     = s.frozen_bet;
  betAll         = (s.betAll != 0);
  betChanged     = (s.betChanged != 0);
  has_freespin   = (s.has_freespin != 0);
  winStreak      = s.winStreak;
  pool_x2_count  = s.pool_x2_count;

  finalReels[0] = s.fr0;
  finalReels[1] = s.fr1;
  finalReels[2] = s.fr2;
  for (int i = 0; i < 3; i++) {
    if (finalReels[i] >= REEL_STRIP_SIZE) finalReels[i] = 0;
    idleOffsetY[i] = REEL_ICON_CENTER_Y;
  }

  uint8_t savedState = s.state;
  if (savedState > (uint8_t)STATE_RESET_HOLDING) {
    savedState = (uint8_t)STATE_IDLE;
  }
  gameState = (GameState)savedState;

  currentMultiplier = getStreakMultiplier(winStreak);

  //  Валидация currentBet: если это не режим ALL, ставка должна
  //  входить в массив BET_STEPS.
  if (!betAll) {
    bool betValid = false;
    for (int i = 0; i < BET_STEPS_COUNT; i++) {
      if (BET_STEPS[i] == currentBet) { betValid = true; break; }
    }
    if (!betValid) currentBet = BET_STEPS[0];
  }

  if (pool_x2_count > 99) pool_x2_count = 99;

  if (has_freespin && frozen_bet == 0) {
    has_freespin = false;
  }

  // ---------- SpinBlob ----------
  SpinBlob sp;
  bool spinLoaded = (prefs.getBytes("spin", &sp, sizeof(sp)) == sizeof(sp));
  bool spinAct    = spinLoaded && (sp.spinAct   != 0);
  bool spinReady  = spinLoaded && (sp.spinReady != 0);

  if (spinAct) {
    spin_active_bet = spinLoaded ? sp.actBet : currentBet;

    bool isHoldSpinContext = (gameState == STATE_CHOOSE_HOLD ||
                              gameState == STATE_HOLD_RUNNING);

    if (isHoldSpinContext) {
      //  Прерванный перекрут H&S. Восстанавливаем CHOOSE_HOLD с
      //  зажатыми слотами — игрок увидит финальную комбинацию и
      //  сможет либо снять слоты, либо выбрать новые.
      spin_result_ready = false;
      spin_active_bet   = 0;
      clearSpinFlag();
      holdspin_active   = false;
      gameState         = STATE_CHOOSE_HOLD;

      if (activeBet == 0) activeBet = currentBet;
    } else {
      if (spinReady) {
        //  Результат сгенерирован, но анимация не доиграна.
        //  Recovery воспроизведёт её с сохранёнными позициями.
        spin_target[0] = sp.target0;
        spin_target[1] = sp.target1;
        spin_target[2] = sp.target2;
        spin_result_ready = true;
        recoveryPending = true;

        //  Восстанавливаем признак фриспина. Пока идёт recovery-анимация,
        //  updateScoreboard будет показывать FREE в поле «Выигрыш»
        //  (а не pendingWin или 0). Сбросится в doSpinRecovery после
        //  processSpinResult — как в обычном doSpin.
        spin_is_freespin = (sp.spinIsFreespin != 0);

        if (activeBet == 0) activeBet = sp.activeBet;
      } else {
        //  Спин начался, но результат не сгенерирован (питание
        //  пропало до отпускания SPIN). Отменяем, возвращаем ставку
        //  в кредит с защитой от переполнения.
        uint64_t sum = currentCredits + spin_active_bet;
        if (sum > MAX_BALANCE) {
          currentCredits = MAX_BALANCE;
          creditAtMax    = true;
        } else {
          currentCredits = sum;
        }
        spin_result_ready = false;
        spin_active_bet   = 0;
        clearSpinFlag();
      }
    }
  }

  // ---------- GambleBlob ----------
  if (gameState == STATE_IN_GAMBLE || gameState == STATE_GAMBLE_ROLLING) {
    GambleBlob g;
    bool gambleLoaded = (prefs.getBytes("gamble", &g, sizeof(g)) == sizeof(g));

    gamble_sum            = gambleLoaded ? g.gambleSum : 0;
    gamble_result         = gambleLoaded ? g.gambleRes : GAMBLE_RESULT_NONE;
    gamble_attempt_active = gambleLoaded && (g.gambleAct != 0);

    if (gamble_attempt_active && gamble_result != GAMBLE_RESULT_NONE) {
      if (gamble_result == GAMBLE_RESULT_EAGLE) {
        uint64_t doubled = gamble_sum * 2ULL;
        if (doubled > MAX_BALANCE) {
          gamble_sum = MAX_BALANCE;
        } else {
          gamble_sum = doubled;
        }
        gamble_attempt_active = false;
        gamble_result = GAMBLE_RESULT_NONE;
        gameState = STATE_IN_GAMBLE;
      } else {
        gamble_sum = 0;
        winStreak = 0;
        currentMultiplier = 1;
        gamble_attempt_active = false;
        gamble_result = GAMBLE_RESULT_NONE;
        gameState = STATE_IDLE;
      }
      saveGambleState();
      saveState();
    } else if (gamble_attempt_active && gamble_result == GAMBLE_RESULT_NONE) {
      //  Бросок был в процессе (SPIN зажат в момент power-loss).
      //  Отменяем попытку, игрок продолжит сессию.
      gamble_attempt_active = false;
      gameState = STATE_IN_GAMBLE;
    }

    if (gamble_sum == 0 && gamble_result == GAMBLE_RESULT_NONE) {
      gameState = STATE_IDLE;
    }
  }

  // ---------- BonusBlob ----------
  if (gameState == STATE_IN_BONUS || gameState == STATE_BONUS_REVEAL) {
    BonusBlob b;
    bool bonusLoaded = (prefs.getBytes("bonus", &b, sizeof(b)) == sizeof(b));

    if (bonusLoaded) {
      bonus_box_prize[0] = b.bprize0;
      bonus_box_prize[1] = b.bprize1;
      bonus_box_prize[2] = b.bprize2;
      bonus_chosen       = b.bchosen;
      bonus_from_holdspin= (b.bfromhold != 0);
    } else {
      bonus_box_prize[0] = bonus_box_prize[1] = bonus_box_prize[2] = BONUS_PRIZE_NONE;
      bonus_chosen       = -1;
      bonus_from_holdspin= false;
    }

    bool valid = true;
    for (int i = 0; i < 3; i++) {
      uint8_t p = bonus_box_prize[i];
      if (p != BONUS_PRIZE_MONEY && p != BONUS_PRIZE_X2 && p != BONUS_PRIZE_FREE) {
        valid = false; break;
      }
    }
    if (!valid) {
      gameState = STATE_IDLE;
      bonus_chosen = -1;
    }
  }

  if (gameState == STATE_BONUS_REVEAL) {
    gameState = STATE_IN_BONUS;
  }

  // ---------- HoldBlob ----------
  if (gameState == STATE_CHOOSE_HOLD || gameState == STATE_HOLD_RUNNING) {
    HoldBlob h;
    bool holdLoaded = (prefs.getBytes("hold", &h, sizeof(h)) == sizeof(h));

    if (holdLoaded) {
      holdspin_locked[0] = (h.hl0 != 0);
      holdspin_locked[1] = (h.hl1 != 0);
      holdspin_locked[2] = (h.hl2 != 0);
    } else {
      holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
    }

    holdspin_active = false;
    gameState       = STATE_CHOOSE_HOLD;
  }

  // ---------- Согласование NO_CASH и RESET_HOLDING ----------
  if (gameState == STATE_NO_CASH) {
    if (currentCredits != 0 || pendingWin != 0) {
      gameState = STATE_IDLE;
    }
  }

  if (gameState == STATE_RESET_HOLDING) {
    gameState = STATE_IDLE;
  }

  //  Если режим ALL восстановлен из NVS, но total уже упёрся
  //  в MAX_BET — выйти из ALL, чтобы отображение соответствовало
  //  реальной ставке.
  autoExitAllIfMaxed();

  autoAdjustBet();

  // ---------- Финальная страховка ----------
  //  Транзитные состояния после всех обработок не должны остаться
  //  в gameState — переводим в IDLE. Сюда попадают состояния,
  //  которые не были перехвачены выше (например, STATE_SPIN_PENDING
  //  без spinAct, STATE_SPIN_RESULT без recovery, STATE_HOLD_RUNNING
  //  без spinAct в контексте CHOOSE_HOLD).
  switch (gameState) {
    case STATE_SPIN_PENDING:
    case STATE_SPIN_RESULT:
    case STATE_HOLD_RUNNING:
    case STATE_GAMBLE_ROLLING:
    case STATE_RESET_HOLDING:
      gameState = STATE_IDLE;
      break;
    default:
      break;
  }

  if (activeBet == 0) {
    activeBet = currentBet;
  }

  // ---------- Финализация флагов MAX ----------
  if (currentCredits >= MAX_BALANCE) creditAtMax = true;
  if (pendingWin     >= MAX_WIN)     winAtMax    = true;

#if DEBUG
  //  Восстановление pending_level после power-loss.
  if (gameState == STATE_IN_BONUS) {
    pending_level = bonus_from_holdspin ? 2 : 1;
  } else {
    pending_level = 0;
  }
#endif
}

#endif