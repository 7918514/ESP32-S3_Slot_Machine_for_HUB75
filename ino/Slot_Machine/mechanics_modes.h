// ============================================================================
//  mechanics_modes.h — дополнительные механики
// ============================================================================
//  Что лежит в этом файле:
//    - renderHoldSpinLoss() — рендер проигрыша H&S
//    - doGambleEnter / doGambleExit / doGambleRoll — Gamble
//    - doBonusEnter / doBonusChoose / doBonusExit — Bonus
//    - doHoldSpinToggle / doHoldSpinRun — Hold & Spin
//
//  ЗВУКИ (см. audio_sfx.h):
//    - Gamble: gamble_flip (на каждом переходе иконки во всех 3 фазах),
//              gamble_win/gamble_lose (async при reveal)
//    - Bonus:  button (в doBonusChoose при нажатии REEL),
//              bonus_reveal (async перед flash-циклом)
//    - H&S:    reel_tick/reel_stop (как в основной игре),
//              win_* по тиру (async), hold_lose (async при проигрыше),
//              bonus_trigger (atomic при 3 вопросах)
//
//  Все блокирующие delay() в циклах, где может играть async, заменены
//  на delayWithAudio() — чтобы звук не прерывался.
//
//  ЛОГИРОВАНИЕ (только #if DEBUG): дерево с отступами └── / ──.
// ============================================================================
#ifndef MECHANICS_MODES_H
#define MECHANICS_MODES_H

#include <Arduino.h>
#include "esp_random.h"
#include "game_globals.h"
#include "game_state.h"
#include "slot_machine.h"
#include "ui.h"
#include "input.h"
#include "audio_sfx.h"

// ============================================================================
//  ДИАГНОСТИЧЕСКИЕ ХЕЛПЕРЫ (только для DEBUG)
// ============================================================================
#if DEBUG
static inline const char* bonusPrizeName(uint8_t p) {
  switch (p) {
    case BONUS_PRIZE_MONEY: return "MONEY";
    case BONUS_PRIZE_X2:    return "X2";
    case BONUS_PRIZE_FREE:  return "FREE";
    default:                return "?";
  }
}

static inline const char* prefixForLevel(int level) {
  switch (level) {
    case 0:  return "";
    case 1:  return "└──";
    case 2:  return "   └──";
    case 3:  return "      └──";
    default: return "      └──";
  }
}

static inline const char* bonusLogPrefix() {
  return bonus_from_holdspin ? "   └──" : "└──";
}

static inline const char* gambleLogPrefix() {
  return prefixForLevel(pending_level + 1);
}
#endif  // DEBUG

// ============================================================================
//  ВСПОМОГАТЕЛЬНЫЙ ХЕЛПЕР: адаптивный шаг прокрутки Gamble
// ============================================================================
//  Завершающий цикл прокрутки ждёт offset == 0. Если стартовый offset
//  нечётный (унаследован от дрейфа), фиксированный шаг 2 зациклится.
//  gambleStep выравнивает до чётного шагом 1, затем идёт обычными 2.
static inline int gambleStep(int offset) {
  int rem = offset % SPIN_SCROLL_STEP;
  return (rem == 0) ? SPIN_SCROLL_STEP : (SPIN_SCROLL_STEP - rem);
}

// ============================================================================
//  HOLD & SPIN — рендер проигрыша
// ============================================================================
static void renderHoldSpinLoss(bool redFlash) {
  dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y, 0);

#if BORDER_ENABLED
  dma_display->drawRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                     dma_display->color565(150, 0, 0));
#endif

  uint16_t frame = dma_display->color565(200, 200, 200);

  for (int i = 0; i < 3; i++) {
    int winX = REEL_WIN_FIRST_X + (i * REEL_WIN_SPACING);
    if (redFlash) {
      dma_display->fillRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H,
                                   dma_display->color565(255, 0, 0));
    } else {
      dma_display->fillRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, 0);
    }
    int iconX = winX + REEL_ICON_OFFSET_X;
    int sym = pgm_read_byte(&REEL_STRIP[finalReels[i]]);
    const uint16_t* bmp = bitmap_allArray[sym];
    if (bmp) {
      for (int row = 0; row < ICON_HEIGHT; row++) {
        int py = REEL_ICON_CENTER_Y + row;
        if (py < REEL_DRAW_TOP || py > REEL_DRAW_BOTTOM) continue;
        for (int col = 0; col < ICON_WIDTH; col++) {
          uint16_t color = pgm_read_word(&bmp[row * ICON_WIDTH + col]);
          if (color != 0x0000) {
            dma_display->drawPixel(iconX + col, py, color);
          } else if (!redFlash) {
            dma_display->drawPixel(iconX + col, py, 0);
          }
        }
      }
    }
    dma_display->drawRect(winX, REEL_WIN_Y, REEL_WIN_W, REEL_WIN_H, frame);
  }
  updateScoreboard();
  dma_display->flipDMABuffer();
}

// ============================================================================
//  GAMBLE — ВХОД
// ============================================================================
void doGambleEnter() {
  if (pendingWin == 0) return;
  if (has_freespin) return;

#if DEBUG
  gamble_counter++;
  gamble_attempt_num = 0;
#endif

  gamble_sum = pendingWin;
  pendingWin = 0;
  gamble_attempt_active = false;
  gamble_result = GAMBLE_RESULT_NONE;

  gamble_drift_top       = GAMBLE_RESULT_EAGLE;
  gamble_drift_bot       = GAMBLE_RESULT_TAILS;
  gamble_drift_offset    = 0;
  gamble_drift_last_time = millis();

#if DEBUG
  Serial.printf("%s[GAMBLE#%u] enter | gamble_sum=%llu | CR=%llu | streak=%u | mult=%u\n",
                gambleLogPrefix(), gamble_counter,
                (unsigned long long)gamble_sum,
                (unsigned long long)currentCredits,
                (unsigned)winStreak, (unsigned)currentMultiplier);
#endif

  gameState = STATE_IN_GAMBLE;
  saveState();
  saveGambleState();

  renderGambleFrame(GAMBLE_RESULT_EAGLE, GAMBLE_RESULT_TAILS, 0);
  updateLeds();

  lastUserActionTime = millis();
}

// ============================================================================
//  GAMBLE — ВЫХОД
// ============================================================================
//  Забирает текущую сумму Gamble в pendingWin и возвращает игрока в IDLE.
//  Клампим pendingWin по MAX_WIN — защита от будущих правок.
void doGambleExit() {
  uint64_t sum = gamble_sum;
  if (sum > MAX_WIN) {
    pendingWin = MAX_WIN;
    winAtMax   = true;
  } else {
    pendingWin = sum;
  }
  gamble_sum = 0;
  gamble_attempt_active = false;
  gamble_result = GAMBLE_RESULT_NONE;

  //  После возврата в pendingWin крупной суммы total мог превысить
  //  MAX_BET. Если режим ALL активен, он теряет смысл — сбрасываем.
  autoExitAllIfMaxed();

  gameState = STATE_IDLE;

  for (int i = 0; i < 3; i++) idleOffsetY[i] = REEL_ICON_CENTER_Y;

  autoAdjustBet();

  saveState();
  saveGambleState();
  setRenderStateIdle();
  commitFrame();
  updateLeds();

#if DEBUG
  Serial.printf("%s[GAMBLE#%u] exit | attempts=%u | gamble_sum=%llu | PEND_after=%llu | CR=%llu\n",
                gambleLogPrefix(), gamble_counter,
                (unsigned)gamble_attempt_num,
                (unsigned long long)sum,
                (unsigned long long)pendingWin,
                (unsigned long long)currentCredits);
#endif

  lastUserActionTime = millis();
}

// ============================================================================
//  GAMBLE — ПОДБРОС МОНЕТКИ
// ============================================================================
//  3 фазы прокрутки: активная (SPIN зажат), догоняющая до offset=0,
//  финальное замедление (8 оборотов). На каждом переходе иконки
//  (p++) играем SFX_GAMBLE_FLIP (atomic). LED зажигается один раз
//  перед активной фазой, гасится сразу после.
//
//  При reveal (после замедления): gamble_win (EAGLE) или gamble_lose
//  (TAILS) стартуют через audioPlayAsync, доигрывают через delayWithAudio
//  в flash-цикле и delay(GAME_AUTO_EXIT).
void doGambleRoll() {
  if (gamble_sum == 0) return;
  if (gamble_sum >= MAX_BALANCE) return;

#if DEBUG
  gamble_attempt_num++;
  uint64_t bet_before = gamble_sum;
  const char* gpfx = gambleLogPrefix();
#endif

  gameState = STATE_GAMBLE_ROLLING;
  gamble_attempt_active = true;
  gamble_result = GAMBLE_RESULT_NONE;
  saveState();
  saveGambleState();

  bool buttonReleased = false;

  int p = (gamble_drift_top == GAMBLE_RESULT_TAILS) ? 1 : 0;
  int offset = gamble_drift_offset;

  unsigned long releaseDetectStart = 0;

  //  Начальное состояние LED: горит только LED_SPIN.
  for (int btn = 0; btn < 8; btn++) {
    uint8_t ledPos = LED_FOR_BUTTON[btn];
    const LedColor& c = LED_COLORS[ledPos];
    if (btn == BTN_SPIN) {
      ledSet(ledPos, ledColor(c.r, c.g, c.b));
    } else {
      ledSet(ledPos, 0);
    }
  }
  ledShow();

  //  Фаза 1: активная прокрутка (SPIN зажат).
  while (!buttonReleased) {
    int topSym = (p % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    int botSym = ((p + 1) % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    renderGambleFrame(topSym, botSym, offset);

    offset += gambleStep(offset);
    if (offset >= REEL_STEP_PX) {
      offset -= REEL_STEP_PX;
      p++;
      audioPlay(SFX_GAMBLE_FLIP);
    }
    delay(SPIN_BASE_DELAY_MS);

    if (digitalRead(BTN_SPIN_PIN) == HIGH) {
      if (releaseDetectStart == 0) releaseDetectStart = millis();
      if (millis() - releaseDetectStart >= DEBOUNCE_MS) {
        buttonReleased = true;
      }
    } else {
      releaseDetectStart = 0;
    }
  }

  //  Отпустили — гасим LEDs одним ledShow.
  for (int i = 0; i < 8; i++) ledSet(i, 0);
  ledShow();

  gamble_result = (esp_random() % 2 == 0)
                    ? GAMBLE_RESULT_EAGLE
                    : GAMBLE_RESULT_TAILS;
  saveGambleState();

  int targetSym = gamble_result;
  bool targetIsEagle = (targetSym == GAMBLE_RESULT_EAGLE);

  //  Фаза 2: догоняющая до offset == 0.
  while (offset != 0) {
    int topSym = (p % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    int botSym = ((p + 1) % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    renderGambleFrame(topSym, botSym, offset);

    offset += gambleStep(offset);
    if (offset >= REEL_STEP_PX) {
      offset -= REEL_STEP_PX;
      p++;
      audioPlay(SFX_GAMBLE_FLIP);
    }
    delay(SPIN_BASE_DELAY_MS);
  }

  int p_target = p + 8;                               // 8 переворотов вперёд  
  bool pTargetIsEagle = (p_target % 2 == 0);          // какая сторона окажется сверху
  if (pTargetIsEagle != targetIsEagle) p_target++;    // поправка на 1, если не совпало с целью

  int totalIter = (p_target - p) * (REEL_STEP_PX / SPIN_SCROLL_STEP);   // кадров на замедление

  //  Фаза 3: финальное замедление (8 оборотов).
  for (int iter = 0; iter < totalIter; iter++) {
    int topSym = (p % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    int botSym = ((p + 1) % 2 == 0) ? GAMBLE_RESULT_EAGLE : GAMBLE_RESULT_TAILS;
    renderGambleFrame(topSym, botSym, offset);

    offset += SPIN_SCROLL_STEP;
    if (offset >= REEL_STEP_PX) {
      offset -= REEL_STEP_PX;
      p++;
      audioPlay(SFX_GAMBLE_FLIP);
    }

    int stepsLeft = totalIter - iter - 1;
    int dynamicDelay = SPIN_BASE_DELAY_MS;
    if (stepsLeft < SPIN_DECEL_THRESHOLD) {
      dynamicDelay += (SPIN_DECEL_THRESHOLD - stepsLeft) * SPIN_DECEL_STEP_MS;
    }
    delay(dynamicDelay);
  }

  renderGambleFrame(targetSym,
                    targetIsEagle ? GAMBLE_RESULT_TAILS : GAMBLE_RESULT_EAGLE,
                    0);

  delayWithAudio(800);

  gamble_attempt_active = false;

  if (gamble_result == GAMBLE_RESULT_EAGLE) {
    audioPlayAsync(SFX_GAMBLE_WIN);

    uint64_t doubled = gamble_sum * 2ULL;
    if (doubled > MAX_BALANCE) {
      gamble_sum = MAX_BALANCE;
    } else {
      gamble_sum = doubled;
    }

    for (int b = 0; b < GAME_FLASH_COUNT; b++) {
      bool showX2 = (b % 2 == 0);
      renderGambleFrame(targetSym,
                        targetIsEagle ? GAMBLE_RESULT_TAILS : GAMBLE_RESULT_EAGLE,
                        0, false, false, showX2);
      delayWithAudio(GAME_FLASH_MS);
    }

    saveGambleState();

#if DEBUG
    Serial.printf("%s[GAMBLE#%u] roll attempt=%u | bet=%llu | result=EAGLE | gamble_sum: %llu->%llu\n",
                  gpfx, gamble_counter,
                  (unsigned)gamble_attempt_num,
                  (unsigned long long)bet_before,
                  (unsigned long long)bet_before,
                  (unsigned long long)gamble_sum);
#endif

    delayWithAudio(GAME_AUTO_EXIT);

    gameState = STATE_IN_GAMBLE;
    saveState();

    gamble_drift_top       = GAMBLE_RESULT_EAGLE;
    gamble_drift_bot       = GAMBLE_RESULT_TAILS;
    gamble_drift_offset    = 0;
    gamble_drift_last_time = millis();

    renderGambleFrame(GAMBLE_RESULT_EAGLE, GAMBLE_RESULT_TAILS, 0);
    updateLeds();
  } else {
    audioPlayAsync(SFX_GAMBLE_LOSE);

    gamble_sum = 0;
    winStreak = 0;
    currentMultiplier = 1;

    saveGambleState();

    for (int b = 0; b < GAME_FLASH_COUNT; b++) {
      bool flash = (b % 2 == 0);
      renderGambleFrame(targetSym,
                        targetIsEagle ? GAMBLE_RESULT_TAILS : GAMBLE_RESULT_EAGLE,
                        0, flash);
      delayWithAudio(GAME_FLASH_MS);
    }

#if DEBUG
    Serial.printf("%s[GAMBLE#%u] roll attempt=%u | bet=%llu | result=TAILS | gamble_sum: %llu->0\n",
                  gpfx, gamble_counter,
                  (unsigned)gamble_attempt_num,
                  (unsigned long long)bet_before,
                  (unsigned long long)bet_before);
#endif

    delayWithAudio(GAME_AUTO_EXIT);

    gamble_attempt_active = false;
    gamble_result = GAMBLE_RESULT_NONE;

    gameState = resolveIdleState();
    saveState();

#if DEBUG
    //  Симметрично [GAMBLE#K] exit (успешный выход по GAMBLE) —
    //  отдельная строка «lost» при проигрыше (TAILS).
    //
    //  exit печатается только из doGambleExit() (игрок забрал сумму).
    //  При TAILS doGambleExit не вызывается — игра уходит в IDLE через
    //  resolveIdleState() прямо из doGambleRoll. Без этой строки
    //  в логе «терялся» факт завершения сессии — было видно только
    //  `roll attempt=N | result=TAILS`, а итог (CR, PEND, state)
    //  отсутствовал.
    //
    //  lost_sum = bet_before — сумма, стоявшая на кону в последней
    //  попытке (она же = весь gamble_sum на момент TAILS). Это то,
    //  что игрок потерял.
    //
    //  Формат параллелен exit и H&S LOSS:
    //    [GAMBLE#K] exit | attempts=N | gamble_sum=X | PEND_after=Y | CR=Z
    //    [GAMBLE#K] lost | attempts=N | lost_sum=X  | CR=Y | PEND=Z | state=W
    Serial.printf("%s[GAMBLE#%u] lost | attempts=%u | lost_sum=%llu | CR=%llu | PEND=%llu | state=%s\n",
                  gpfx, gamble_counter,
                  (unsigned)gamble_attempt_num,
                  (unsigned long long)bet_before,
                  (unsigned long long)currentCredits,
                  (unsigned long long)pendingWin,
                  (gameState == STATE_NO_CASH) ? "NO_CASH" : "IDLE");
#endif

    for (int i = 0; i < 3; i++) idleOffsetY[i] = REEL_ICON_CENTER_Y;

    setRenderStateIdle();
    commitFrame();
    updateLeds();
  }

  lastUserActionTime = millis();
}

// ============================================================================
//  BONUS — ВХОД
// ============================================================================
void doBonusEnter(bool from_holdspin) {
  gameState = STATE_IN_BONUS;
  bonus_chosen = -1;
  bonus_from_holdspin = from_holdspin;

#if DEBUG
  pending_level = from_holdspin ? 2 : 1;
#endif

  frozen_bet = activeBet;

  bool balZero = (currentCredits == 0 && pendingWin == 0);

  uint8_t pool[3];

  if (balZero) {
    uint8_t dup = (esp_random() % 2 == 0) ? BONUS_PRIZE_MONEY : BONUS_PRIZE_FREE;
    pool[0] = BONUS_PRIZE_MONEY;
    pool[1] = BONUS_PRIZE_FREE;
    pool[2] = dup;
  } else {
    pool[0] = BONUS_PRIZE_MONEY;
    pool[1] = BONUS_PRIZE_X2;
    pool[2] = BONUS_PRIZE_FREE;
  }

  for (int i = 2; i > 0; i--) {
    int j = esp_random() % (i + 1);
    uint8_t tmp = pool[i]; pool[i] = pool[j]; pool[j] = tmp;
  }
  for (int i = 0; i < 3; i++) bonus_box_prize[i] = pool[i];

#if DEBUG
  bonus_counter++;

  {
    const char* src;
    char fromBuf[16];
    if (from_holdspin) {
      snprintf(fromBuf, sizeof(fromBuf), "H&S#%u", hns_counter);
      src = fromBuf;
    } else {
      src = "IDLE";
    }
    Serial.printf("%s[BONUS#%u] enter | from=%s | activeBet=%llu | frozen_bet=%llu | prizes=[%s,%s,%s] | CR=%llu | PEND=%llu\n",
                  bonusLogPrefix(), bonus_counter, src,
                  (unsigned long long)activeBet,
                  (unsigned long long)frozen_bet,
                  bonusPrizeName(bonus_box_prize[0]),
                  bonusPrizeName(bonus_box_prize[1]),
                  bonusPrizeName(bonus_box_prize[2]),
                  (unsigned long long)currentCredits,
                  (unsigned long long)pendingWin);
  }
#endif

  saveBonusState();
  saveState();
  commitFrame();
  updateLeds();

  lastUserActionTime = millis();

  doBonusChoose();
}

// ============================================================================
//  BONUS — ВЫБОР КОРОБКИ
// ============================================================================
//  LED: в цикле выбора цвет не меняется — ledShow() один раз до цикла.
//  Звук: SFX_BUTTON при каждом нажатии REEL_1/2/3 (до этого внешний
//  loop() не видит нажатий — doBonusChoose блокирующий).
//  Reveal: bonus_reveal (async) перед flash-циклом, delayWithAudio
//  в flash-цикле и в delay(GAME_AUTO_EXIT).
void doBonusChoose() {
  bool pressed[3] = { false, false, false };
  int  pressedCount = 0;
  int  lastReleased = -1;
  int  lastPressed = -1;

  unsigned long lastRender = 0;
  int  highlight = -1;

  //  LED REEL_1/2/3 (остальные погашены) — один ledShow до цикла.
  for (int btn = 0; btn < 8; btn++) {
    uint8_t ledPos = LED_FOR_BUTTON[btn];
    const LedColor& c = LED_COLORS[ledPos];
    if (btn == BTN_REEL1 || btn == BTN_REEL2 || btn == BTN_REEL3) {
      ledSet(ledPos, ledColor(c.r, c.g, c.b));
    } else {
      ledSet(ledPos, 0);
    }
  }
  ledShow();

while (bonus_chosen < 0) {
  readButtons();

  for (int i = 0; i < 3; i++) {
    uint8_t btnIdx = (i == 0) ? BTN_REEL1 :
                     (i == 1) ? BTN_REEL2 :
                                BTN_REEL3;
    bool now = buttons[btnIdx].stable;
    if (now && !pressed[i]) {
      pressed[i] = true;
      pressedCount++;
      lastPressed = i;
      highlight = i;
      //  Клик не озвучивается: звук нажатия REEL_1/2/3 сливается
      //  с bonus_reveal при открытии коробки. Звуковое сопровождение
      //  выбора — только визуальный highlight (белый фон коробки),
      //  затем bonus_reveal в момент показа приза.
    } else if (!now && pressed[i]) {
      pressed[i] = false;
      pressedCount--;
      lastReleased = i;
      highlight = lastPressed;
      if (pressedCount == 0) {
        bonus_chosen = lastReleased;
      }
    }
  }

    if (millis() - lastRender >= 30) {
      lastRender = millis();
      renderBonusScreen(highlight);
      updateScoreboard();
      dma_display->flipDMABuffer();
    }

    delay(10);
  }

#if DEBUG
  Serial.printf("%s[BONUS#%u] choose | box=%d | prize=%s\n",
                bonusLogPrefix(), bonus_counter,
                (int)bonus_chosen,
                bonusPrizeName(bonus_box_prize[bonus_chosen]));
#endif

  gameState = STATE_BONUS_REVEAL;
  saveBonusState();
  saveState();

  //  Reveal: bonus_reveal (async) стартует в DMA перед flash-циклом.
  audioPlayAsync(SFX_BONUS_REVEAL);

  for (int b = 0; b < GAME_FLASH_COUNT; b++) {
    renderBonusScreen();
    if (b % 2 == 0) {
      int winX = REEL_WIN_FIRST_X + (bonus_chosen * REEL_WIN_SPACING);
      int iconX = winX + REEL_ICON_OFFSET_X;
      dma_display->fillRect(iconX - 1, REEL_DRAW_TOP, REEL_FILL_W,
                            REEL_DRAW_BOTTOM - REEL_DRAW_TOP + 1, 0);
    }
    updateScoreboard();
    dma_display->flipDMABuffer();
    delayWithAudio(GAME_FLASH_MS);
  }

  renderBonusScreen(-1, true);
  updateScoreboard();
  dma_display->flipDMABuffer();

  updateLeds();

  lastUserActionTime = millis();

  delayWithAudio(GAME_AUTO_EXIT);
  doBonusExit();
}

// ============================================================================
//  BONUS — ВЫХОД
// ============================================================================
//  MONEY → pendingWin += max(MIN, MULT × activeBet), кламп по MAX_WIN.
//  X2    → +1 в pool_x2_count.
//  FREE  → has_freespin = true.
void doBonusExit() {
  if (bonus_chosen < 0) return;

  uint8_t prize = bonus_box_prize[bonus_chosen];

#if DEBUG
  uint64_t dbg_pend_before  = pendingWin;
  uint16_t dbg_pool_before  = pool_x2_count;
  bool     dbg_free_before  = has_freespin;
  uint64_t dbg_cr_before    = currentCredits;
  const char* pfx           = bonusLogPrefix();
#endif

  switch (prize) {
    case BONUS_PRIZE_MONEY: {
      uint64_t money = (uint64_t)BONUS_PRIZE_MONEY_MULT * activeBet;
      if (money < (uint64_t)BONUS_PRIZE_MONEY_MIN) {
        money = (uint64_t)BONUS_PRIZE_MONEY_MIN;
      }
      uint64_t sum = pendingWin + money;
      if (sum > MAX_WIN) {
        pendingWin = MAX_WIN;
        winAtMax   = true;
      } else {
        pendingWin = sum;
      }
      break;
    }

    case BONUS_PRIZE_X2:
      if (pool_x2_count < 99) pool_x2_count++;
      break;

    case BONUS_PRIZE_FREE:
      has_freespin = true;
      break;
  }

  bonus_chosen = -1;
  bonus_from_holdspin = false;
  bonus_box_prize[0] = bonus_box_prize[1] = bonus_box_prize[2] = BONUS_PRIZE_NONE;

  //  После прибавки Money к pendingWin total мог превысить MAX_BET.
  //  Если режим ALL активен, он теряет смысл — сбрасываем.
  autoExitAllIfMaxed();

  gameState = STATE_IDLE;

  autoAdjustBet();

  saveBonusState();
  saveState();
  setRenderStateIdle();
  commitFrame();
  updateLeds();

#if DEBUG
  Serial.printf("%s[BONUS#%u] exit | prize=%s | PEND: %llu->%llu | pool: %u->%u | free: %s->%s | CR: %llu->%llu | state=IDLE\n",
                pfx, bonus_counter,
                bonusPrizeName(prize),
                (unsigned long long)dbg_pend_before,
                (unsigned long long)pendingWin,
                (unsigned)dbg_pool_before,
                (unsigned)pool_x2_count,
                dbg_free_before ? "true" : "false",
                has_freespin    ? "true" : "false",
                (unsigned long long)dbg_cr_before,
                (unsigned long long)currentCredits);

  if (prize == BONUS_PRIZE_FREE) {
    Serial.printf("%s[FREE] granted | frozen_bet=%llu | from=BONUS#%u\n",
                  prefixForLevel(pending_level + 1),
                  (unsigned long long)frozen_bet,
                  bonus_counter);
  }
#endif

  lastUserActionTime = millis();
}

// ============================================================================
//  HOLD & SPIN — ПЕРЕКЛЮЧЕНИЕ СЛОТА
// ============================================================================
void doHoldSpinToggle(int idx) {
  if (idx < 0 || idx > 2) return;
  if (gameState != STATE_CHOOSE_HOLD) return;

  int lockedCount = 0;
  for (int i = 0; i < 3; i++) if (holdspin_locked[i]) lockedCount++;

  if (holdspin_locked[idx]) {
    holdspin_locked[idx] = false;
  } else {
    if (lockedCount >= HOLD_SPIN_MAX_LOCKED) return;
    holdspin_locked[idx] = true;
  }

  saveHoldSpinState();
  commitFrame();
  updateLeds();

  lastUserActionTime = millis();
}

// ============================================================================
//  HOLD & SPIN — ПЕРЕКРУТ
// ============================================================================
//  LED: LEDs зависят от buttonReleased — ledShow() ровно 2 раза
//  за анимацию (зажечь SPIN, погасить при отпускании).
//
//  Звуки:
//    - reel_tick (atomic, дедупликация по кадру)
//    - reel_stop (atomic, по барабану через reelStopped)
//    - win_* по тиру (async) в win-ветке; hold_lose (async) в loss-ветке
//    - bonus_trigger (atomic) при 3 вопросах перед blinkWinSlots(3)
//
//  Все flash-циклы используют delayWithAudio — win/hold звук доигрывает
//  во время мигания.
void doHoldSpinRun() {
  int lockedCount = 0;
  for (int i = 0; i < 3; i++) if (holdspin_locked[i]) lockedCount++;
  if (lockedCount == 0) return;

#if DEBUG
  hns_counter++;
#endif

  gameState = STATE_HOLD_RUNNING;
  holdspin_active = true;

  spin_active = true;
  spin_result_ready = false;
  spin_active_bet = activeBet;
  saveSpinPending();

#if DEBUG
  Serial.printf("└──[H&S#%u] start | activeBet=%llu | CR=%llu | PEND=%llu | locked=%d,%d,%d\n",
                hns_counter,
                (unsigned long long)activeBet,
                (unsigned long long)currentCredits,
                (unsigned long long)pendingWin,
                (int)holdspin_locked[0],
                (int)holdspin_locked[1],
                (int)holdspin_locked[2]);
#endif

  const int TRANS[3] = {
    SPIN_TRANSITIONS_REEL1,
    SPIN_TRANSITIONS_REEL2,
    SPIN_TRANSITIONS_REEL3
  };

  int cStop[3], tStop[3], nextStop[3];
  int offsetY[3];
  int stepsLeft[3]       = {0, 0, 0};
  int transitionsLeft[3] = {0, 0, 0};
  bool reelStopped[3]    = {false, false, false};

  for (int i = 0; i < 3; i++) {
    cStop[i]    = finalReels[i];
    tStop[i]    = cStop[i];
    nextStop[i] = (cStop[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
    offsetY[i]  = REEL_ICON_CENTER_Y;
  }

  bool buttonReleased = false;
  bool spinning = true;
  int marqueeFrame = 0;
  unsigned long releaseDetectStart = 0;

  //  Начальное состояние LED (один раз перед циклом).
  bool ledShownReleased = buttonReleased;
  for (int btn = 0; btn < 8; btn++) {
    uint8_t ledPos = LED_FOR_BUTTON[btn];
    const LedColor& c = LED_COLORS[ledPos];
    if (!buttonReleased && btn == BTN_SPIN) {
      ledSet(ledPos, ledColor(c.r, c.g, c.b));
    } else {
      ledSet(ledPos, 0);
    }
  }
  ledShow();

  while (spinning) {
    spinning = false;

    if (buttonReleased != ledShownReleased) {
      for (int btn = 0; btn < 8; btn++) {
        uint8_t ledPos = LED_FOR_BUTTON[btn];
        const LedColor& c = LED_COLORS[ledPos];
        if (!buttonReleased && btn == BTN_SPIN) {
          ledSet(ledPos, ledColor(c.r, c.g, c.b));
        } else {
          ledSet(ledPos, 0);
        }
      }
      ledShow();
      ledShownReleased = buttonReleased;
    }

    if (!buttonReleased) {
      if (digitalRead(BTN_SPIN_PIN) == HIGH) {
        if (releaseDetectStart == 0) releaseDetectStart = millis();
        if (millis() - releaseDetectStart >= DEBOUNCE_MS) {
          buttonReleased = true;

          for (int i = 0; i < 3; i++) {
            if (!holdspin_locked[i]) {
              tStop[i] = esp_random() % REEL_STRIP_SIZE;
              stepsLeft[i]       = computeSpinFrames(offsetY[i], TRANS[i], SPIN_BOUNCE_FRAMES);
              transitionsLeft[i] = TRANS[i];
            } else {
              tStop[i] = cStop[i];
              stepsLeft[i]       = computeSpinFrames(REEL_ICON_CENTER_Y, TRANS[i], SPIN_BOUNCE_FRAMES);
              transitionsLeft[i] = 0;
            }
          }
          spin_result_ready = true;
          for (int i = 0; i < 3; i++) spin_target[i] = tStop[i];
          saveSpinResult();

#if DEBUG
          Serial.printf("└──[H&S#%u] release | TARGET[%d,%d,%d]\n",
                        hns_counter, tStop[0], tStop[1], tStop[2]);
#endif
        }
      } else {
        releaseDetectStart = 0;
      }
    }

    bool tickedThisFrame = false;

    for (int i = 0; i < 3; i++) {
      if (holdspin_locked[i]) {
        offsetY[i] = REEL_ICON_CENTER_Y;
        continue;
      }

      if (!buttonReleased || stepsLeft[i] > 0) {
        spinning = true;

        offsetY[i] += SPIN_SCROLL_STEP;
        if (offsetY[i] >= REEL_SCROLL_RESET_Y) {
          offsetY[i] -= REEL_STEP_PX;
          cStop[i]    = nextStop[i];
          nextStop[i] = (cStop[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;

          if (buttonReleased) {
            transitionsLeft[i]--;
            if (transitionsLeft[i] == 1) {
              nextStop[i] = tStop[i];
            }
          }

          if (!tickedThisFrame) {
            audioPlay(SFX_REEL_TICK);
            tickedThisFrame = true;
          }
        }
        if (buttonReleased) stepsLeft[i]--;
      } else {
        if (offsetY[i] != REEL_ICON_CENTER_Y) {
          spinning = true;
          if (offsetY[i] < REEL_ICON_CENTER_Y) offsetY[i]++;
          else                                 offsetY[i]--;
        } else if (!reelStopped[i]) {
          audioPlay(SFX_REEL_STOP);
          reelStopped[i] = true;
        }
      }
    }

    for (int i = 0; i < 3; i++) {
      rStop[i]   = cStop[i];
      rNext[i]   = nextStop[i];
      rOffset[i] = offsetY[i];
      rInvert[i] = false;
    }
    rMarquee = true;
    rMarqueeFr = marqueeFrame++;
    commitFrame();

    int dynamicDelay = SPIN_BASE_DELAY_MS;
    if (buttonReleased && stepsLeft[2] < SPIN_DECEL_THRESHOLD) {
      dynamicDelay += (SPIN_DECEL_THRESHOLD - stepsLeft[2]) * SPIN_DECEL_STEP_MS;
    }
    delay(dynamicDelay);
  }

  for (int i = 0; i < 3; i++) {
    finalReels[i]  = cStop[i];
    idleOffsetY[i] = REEL_ICON_CENTER_Y;
  }

  holdspin_active = false;
  holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
  gameState = STATE_SPIN_RESULT;

  setRenderStateIdle();
  commitFrame();

  int baseWin = 0;
  int blinkMode = evaluateCombination(baseWin);
  int sym0 = pgm_read_byte(&REEL_STRIP[finalReels[0]]);

#if DEBUG
  {
    int s0 = pgm_read_byte(&REEL_STRIP[finalReels[0]]);
    int s1 = pgm_read_byte(&REEL_STRIP[finalReels[1]]);
    int s2 = pgm_read_byte(&REEL_STRIP[finalReels[2]]);
    Serial.printf("└──[H&S#%u] Combo: %s-%s-%s | pos=%d,%d,%d | base=%d | blk=%d\n",
                  hns_counter, SYM_NAMES[s0], SYM_NAMES[s1], SYM_NAMES[s2],
                  finalReels[0], finalReels[1], finalReels[2],
                  baseWin, blinkMode);
  }
#endif

  if (blinkMode == BLINK_BONUS) {
    //  Async, как и в processSpinResult: играет поверх blinkWinSlots(3),
    //  audioRefill поддерживает воспроизведение все 900 мс мигания.
    audioPlayAsync(SFX_BONUS_TRIGGER);
    blinkWinSlots(3);

    holdspin_active = false;
    holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;

    spin_active = false;
    spin_result_ready = false;
    clearSpinFlag();

    winStreak = 0;
    currentMultiplier = 1;

#if DEBUG
    Serial.printf("└──[H&S#%u] result=BONUS | WIN=0 | CR=%llu | PEND=%llu | state=BONUS\n",
                  hns_counter,
                  (unsigned long long)currentCredits,
                  (unsigned long long)pendingWin);
#endif

    doBonusEnter(true);
    return;
  }

  bool holdspinWin = (blinkMode == BLINK_THREE || blinkMode == BLINK_JACKPOT);

  uint64_t winTotal = 0;
  if (holdspinWin) {
    uint64_t hsBet = (activeBet > 0) ? activeBet : currentBet;
    uint64_t win64 = (uint64_t)baseWin * hsBet;

    bool winClamped = false;
    if (win64 > MAX_WIN) {
      win64 = MAX_WIN;
      winClamped = true;
    }
    winTotal = win64;

    showMultiplier = false;

    //  Win-звук по тиру через TIER_OF[sym0], async, доигрывает
    //  через audioRefill в blinkWinSlots/scrollWin.
    audioPlayWin(blinkMode, sym0);

    blinkWinSlots(blinkMode);
    setRenderStateIdle();
    commitFrame();

    winAtMax = false;
    scrollWin(winTotal);
    if (winClamped) winAtMax = true;

#if DEBUG
    pending_level = 1;
#endif

    //  После начисления H&S-выигрыша total мог превысить MAX_BET.
    //  Если режим ALL активен, он теряет смысл — сбрасываем.
    autoExitAllIfMaxed();

    showMultiplier = false;
  } else {
    audioPlayAsync(SFX_HOLD_LOSE);

    pendingWin = 0;
    winStreak = 0;
    currentMultiplier = 1;
    showMultiplier = false;

    for (int b = 0; b < GAME_FLASH_COUNT; b++) {
      renderHoldSpinLoss(b % 2 == 0);
      delayWithAudio(GAME_FLASH_MS);
    }
  }

  spin_active = false;
  spin_result_ready = false;
  clearSpinFlag();

  holdspin_active = false;
  holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;

  gameState = resolveIdleState();
  saveState();

  setRenderStateIdle();
  commitFrame();
  updateLeds();

#if DEBUG
  Serial.printf("└──[H&S#%u] result=%s | WIN=%llu | CR=%llu | PEND=%llu | state=%s\n",
                hns_counter,
                holdspinWin ? "WIN" : "LOSS",
                (unsigned long long)winTotal,
                (unsigned long long)currentCredits,
                (unsigned long long)pendingWin,
                (gameState == STATE_NO_CASH) ? "NO_CASH" : "IDLE");
#endif

  lastUserActionTime = millis();
}

#endif