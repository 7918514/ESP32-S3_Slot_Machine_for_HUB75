// ============================================================================
//  mechanics.h — основная механика: спин, Reset, восстановление
// ============================================================================
//  Что лежит в этом файле:
//    - playSpinAnimation() — анимация вращения и остановки барабанов
//    - evaluateCombination() — оценка выигрышной комбинации
//    - processSpinResult() — обработка результата спина
//    - doSpin() — запуск основного спина
//    - doReset() — полный сброс устройства
//    - doSpinRecovery() — восстановление после сбоя питания
//    - doBetUp / doBetDown / doBetMax — управление ставкой
//
//  ЗВУКИ (см. audio_sfx.h):
//    - reel_tick: SFX_REEL_TICK (atomic, дедупликация по кадру)
//    - reel_stop: SFX_REEL_STOP (atomic, по барабану через reelStopped)
//    - bonus_trigger: SFX_BONUS_TRIGGER (atomic) перед blinkWinSlots(3)
//    - win_*: audioPlayWin (async, tier-based через TIER_OF)
//    - pool_x2: SFX_POOL_X2 (atomic) при появлении иконки ×2
// ============================================================================
#ifndef MECHANICS_H
#define MECHANICS_H

#include <Arduino.h>
#include "esp_random.h"
#include "game_globals.h"
#include "game_state.h"
#include "slot_machine.h"
#include "ui.h"
#include "input.h"
#include "audio_sfx.h"

// ============================================================================
//  АНИМАЦИЯ ВРАЩЕНИЯ И ОСТАНОВКИ
// ============================================================================
//  Крутит барабаны, пока игрок держит SPIN, затем останавливает
//  с замедлением и отскоком. Параметр recovery = true запускает анимацию
//  в режиме восстановления (spin_target уже загружен из NVS).
//
//  Механика lock — см. комментарий к SPIN_TRANSITIONS_REELn в game_state.h.
//
//  LED: LEDs зависят ТОЛЬКО от buttonReleased → ledShow() ровно 2 раза
//  за анимацию (зажечь SPIN в начале, погасить при отпускании).
//
//  Звуки: reel_tick на переходе ленты (дедупликация по кадру), reel_stop
//  при достижении REEL_ICON_CENTER_Y (по барабану через reelStopped).
void playSpinAnimation(int cStop[3], bool recovery) {
  const int TRANS[3] = {
    SPIN_TRANSITIONS_REEL1,
    SPIN_TRANSITIONS_REEL2,
    SPIN_TRANSITIONS_REEL3
  };

  int offsetY[3] = {REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y, REEL_ICON_CENTER_Y};
  int nextStop[3];
  int stepsLeft[3]       = {0, 0, 0};
  int transitionsLeft[3] = {0, 0, 0};
  bool reelStopped[3]    = {false, false, false};

#if DEBUG
  //  Точка отсчёта времени удержания SPIN.
  //  Вход в функцию ~= момент нажатия (дебаунс уже прошёл),
  //  погрешность ±30 мс — для A/B-теста LOCK_STEPS хватает.
  unsigned long debugSpinStart = millis();
#endif

  for (int i = 0; i < 3; i++) {
    nextStop[i] = (cStop[i] - 1 + REEL_STRIP_SIZE) % REEL_STRIP_SIZE;
  }

  bool buttonReleased = recovery;
  unsigned long releaseTime = 0;

  if (recovery) {
    for (int i = 0; i < 3; i++) {
      stepsLeft[i]       = computeSpinFrames(offsetY[i], TRANS[i], SPIN_BOUNCE_FRAMES);
      transitionsLeft[i] = TRANS[i];
    }
  }

  unsigned long releaseDetectStart = 0;
  bool spinning = true;
  int marqueeFrame = 0;

  //  Начальное состояние LED (один раз перед циклом).
  bool ledShownReleased = buttonReleased;
  for (int i = 0; i < 8; i++) {
    if (!buttonReleased && i == LED_SPIN) {
      ledSet(i, ledColor(LED_COLORS[i].r, LED_COLORS[i].g, LED_COLORS[i].b));
    } else {
      ledSet(i, 0);
    }
  }
  ledShow();

  while (spinning) {
    spinning = false;

    //  Подсветка LED при смене buttonReleased (зажат → отпущен).
    if (buttonReleased != ledShownReleased) {
      for (int i = 0; i < 8; i++) {
        if (!buttonReleased && i == LED_SPIN) {
          ledSet(i, ledColor(LED_COLORS[i].r, LED_COLORS[i].g, LED_COLORS[i].b));
        } else {
          ledSet(i, 0);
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
          releaseTime = millis();

          for (int i = 0; i < 3; i++) {
            spin_target[i] = esp_random() % REEL_STRIP_SIZE;
            stepsLeft[i]       = computeSpinFrames(offsetY[i], TRANS[i], SPIN_BOUNCE_FRAMES);
            transitionsLeft[i] = TRANS[i];
          }
          saveSpinResult();

#if DEBUG
          //  Длительность удержания SPIN + сгенерированные цели.
          //  Если в финале pos != TARGET...
          Serial.printf("[SPIN#%u] TRANS=%d,%d,%d | Hold=%lu ms | TARGET[%d,%d,%d]\n",
                        spin_counter,
                        SPIN_TRANSITIONS_REEL1, SPIN_TRANSITIONS_REEL2, SPIN_TRANSITIONS_REEL3,
                        releaseTime - debugSpinStart,
                        spin_target[0], spin_target[1], spin_target[2]);
#endif
        }
      } else {
        releaseDetectStart = 0;
      }
    }

    //  Скролл или отскок каждого барабана.
    bool tickedThisFrame = false;  // SFX_REEL_TICK — один тик на кадр

    for (int i = 0; i < 3; i++) {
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
              nextStop[i] = spin_target[i];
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

    //  Рендер текущего кадра.
    for (int i = 0; i < 3; i++) {
      rStop[i]   = cStop[i];
      rNext[i]   = nextStop[i];
      rOffset[i] = offsetY[i];
      rInvert[i] = false;
    }
    rMarquee   = true;
    rMarqueeFr = marqueeFrame++;

    if (winTransferActive) {
      unsigned long elapsed = millis() - winTransferStartTime;
      if (elapsed >= WIN_TRANSFER_DURATION_MS) {
        winTransferActive = false;
        commitFrame();
      } else {
        float t = (float)elapsed / WIN_TRANSFER_DURATION_MS;
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        int x = SB_WIN_X + (int)((winTransferTargetX - SB_WIN_X) * ease);
        renderTransferFrame(x);
      }
    } else {
      commitFrame();
    }

    //  Задержка с замедлением (по барабану №3).
    int dynamicDelay = SPIN_BASE_DELAY_MS;
    if (buttonReleased && stepsLeft[2] < SPIN_DECEL_THRESHOLD) {
      dynamicDelay += (SPIN_DECEL_THRESHOLD - stepsLeft[2]) * SPIN_DECEL_STEP_MS;
    }
    delay(dynamicDelay);

    if (buttonReleased) {
      if (millis() - releaseTime < SPIN_MIN_ANIM_MS) {
        spinning = true;
      }
    }
  }

  for (int i = 0; i < 3; i++) {
    finalReels[i]  = cStop[i];
    idleOffsetY[i] = REEL_ICON_CENTER_Y;
  }

#if DEBUG
  //  Финальная комбинация и позиции. Финансовые поля логируются
  //  позже, в processSpinResult — там они уже итоговые.
  //  Имена символов — в порядке SYMBOL_TABLE (slot_machine.h):
  //  SYM_7, DIAMOND, CLOVER, BELL, HEART, LEMON, CHERRY, QUESTION
  {
    int s0 = pgm_read_byte(&REEL_STRIP[finalReels[0]]);
    int s1 = pgm_read_byte(&REEL_STRIP[finalReels[1]]);
    int s2 = pgm_read_byte(&REEL_STRIP[finalReels[2]]);
    Serial.printf("[SPIN#%u] Combo: %s-%s-%s | pos=%d,%d,%d\n",
                  spin_counter, SYM_NAMES[s0], SYM_NAMES[s1], SYM_NAMES[s2],
                  finalReels[0], finalReels[1], finalReels[2]);
  }
#endif

  setRenderStateIdle();
  commitFrame();
}

// ============================================================================
//  ОЦЕНКА КОМБИНАЦИИ
// ============================================================================
int evaluateCombination(int& baseWin) {
  int sym0 = pgm_read_byte(&REEL_STRIP[finalReels[0]]);
  int sym1 = pgm_read_byte(&REEL_STRIP[finalReels[1]]);
  int sym2 = pgm_read_byte(&REEL_STRIP[finalReels[2]]);
  baseWin = 0;

  if (sym0 == sym1 && sym1 == sym2 &&
      pgm_read_byte(&IS_BONUS_TRIGGER[sym0])) {
    return BLINK_BONUS;
  }
  if (sym0 == sym1 && sym1 == sym2) {
    baseWin = pgm_read_word(&PAYOUT_THREE[sym0]);
    return (sym0 == SYM_7) ? BLINK_JACKPOT : BLINK_THREE;
  }
  if (sym0 == CHERRY && sym1 == CHERRY) { baseWin = PAYOUT_TWO_CHERRY; return BLINK_TWO; }
  if (sym0 == sym1)                     { baseWin = PAYOUT_TWO_ANY;    return BLINK_TWO; }
  if (sym0 == CHERRY)                   { baseWin = PAYOUT_ONE_CHERRY; return BLINK_ONE_CHERRY; }
  return BLINK_NONE;
}

// ============================================================================
//  РЕЗУЛЬТАТ СПИНА
// ============================================================================
void processSpinResult() {
  int baseWin = 0;
  int blinkMode = evaluateCombination(baseWin);
  int sym0 = pgm_read_byte(&REEL_STRIP[finalReels[0]]);

#if DEBUG
  //  Снимок пула ×2 ДО применения (для лога «было→стало»).
  pending_level = 0;
  uint16_t poolBefore = pool_x2_count;
#endif

  // ---------- Случай 1: три вопроса → Bonus ----------
  if (blinkMode == BLINK_BONUS) {
    setRenderStateIdle();
    commitFrame();

    //  SFX_BONUS_TRIGGER: async, играет поверх blinkWinSlots(3).
    //  audioRefill внутри blinkWinSlots поддерживает воспроизведение
    //  в течение всех 900 мс мигания. Бюджет 900 мс (BUDGET_BONUS_TRIGGER),
    //  recommended 630 мс. Если файл длиннее 900 мс — возможен конфликт
    //  с bonus_reveal при быстром выборе коробки (bg_pcm != nullptr →
    //  bonus_reveal дропается). audioPrintBudgets покажет "OVER".
    audioPlayAsync(SFX_BONUS_TRIGGER);
    blinkWinSlots(3);

    winStreak = 0;
    currentMultiplier = 1;

    spin_result_ready = false;
    spin_active = false;
    saveState();
    clearSpinFlag();

#if DEBUG
    Serial.printf("[SPIN#%u] WIN=0 | base=0 | blk=-1 | streak=%d | mult=%d | pool=%u->%u | state=BONUS | CR=%llu | PEND=%llu\n",
                  spin_counter, winStreak, currentMultiplier,
                  (unsigned)poolBefore, (unsigned)pool_x2_count,
                  (unsigned long long)currentCredits,
                  (unsigned long long)pendingWin);
#endif

    doBonusEnter(false);
    return;
  }

  // ---------- Случай 2: выигрыш ----------
  if (blinkMode > BLINK_NONE) {
    winStreak++;
    currentMultiplier = getStreakMultiplier(winStreak);

    uint64_t win64 = (uint64_t)baseWin * activeBet * currentMultiplier;

    bool poolAppliedThisSpin = false;
    if (blinkMode == BLINK_THREE || blinkMode == BLINK_JACKPOT) {
      if (pool_x2_count > 0) {
        pool_x2_count--;
        win64 *= 2ULL;
        poolAppliedThisSpin = true;
      }
    }

    bool winClamped = false;
    if (win64 > MAX_WIN) {
      win64 = MAX_WIN;
      winClamped = true;
    }
    uint64_t winTotal = win64;

    showMultiplier = true;
    setRenderStateIdle();
    commitFrame();

    //  Win-звук (async): стартует в DMA перед blinkWinSlots, доигрывает
    //  через audioRefill внутри blinkWinSlots / scrollWin. Tier выбирается
    //  по TIER_OF[sym0] через winSoundForBlink.
    audioPlayWin(blinkMode, sym0);

    if (poolAppliedThisSpin) {
      blinkWinSlots(blinkMode);

      int winX = REEL_WIN_FIRST_X + REEL_WIN_SPACING + REEL_ICON_OFFSET_X;
      dma_display->fillRect(winX - 1, REEL_DRAW_TOP, REEL_FILL_W,
                            REEL_DRAW_BOTTOM - REEL_DRAW_TOP + 1, 0);
      for (int row = 0; row < ICON_HEIGHT; row++) {
        int py = REEL_ICON_CENTER_Y + row;
        if (py < REEL_DRAW_TOP || py > REEL_DRAW_BOTTOM) continue;
        for (int col = 0; col < ICON_WIDTH; col++) {
          uint16_t color = pgm_read_word(&bitmap_mult_x2[row * ICON_WIDTH + col]);
          dma_display->drawPixel(winX + col, py, color == 0x0000 ? 0 : color);
        }
      }
      dma_display->flipDMABuffer();

      //  SFX_POOL_X2: стартует в момент появления иконки ×2.
      audioPlay(SFX_POOL_X2);
      delayWithAudio(800);

      setRenderStateIdle();
      commitFrame();
    } else {
      blinkWinSlots(blinkMode);
    }

    bool isPartialWin = (blinkMode == BLINK_ONE_CHERRY || blinkMode == BLINK_TWO);
    bool canHoldSpin  = isPartialWin && !betChanged;

    if (canHoldSpin) {
      gameState = STATE_CHOOSE_HOLD;
      holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
      holdspin_active = false;
    }
    updateLeds();

    setRenderStateIdle();
    commitFrame();

    //  Накрутка выигрыша
    winAtMax = false;
    scrollWin(winTotal);
    if (winClamped) winAtMax = true;

    //  После начисления выигрыша в pendingWin total мог превысить
    //  MAX_BET. Если режим ALL активен, он потерял смысл — сбрасываем.
    autoExitAllIfMaxed();

    showMultiplier = false;
    setRenderStateIdle();
    commitFrame();

    spin_result_ready = false;
    spin_active = false;
    clearSpinFlag();

    delayWithAudio(100);

    if (canHoldSpin) {
      saveHoldSpinState();
      saveState();
      updateLeds();
#if DEBUG
      Serial.printf("[SPIN#%u] WIN=%llu | base=%d | blk=%d | streak=%d | mult=%d | pool=%u->%u | state=CHOOSE_HOLD | CR=%llu | PEND=%llu\n",
                    spin_counter, (unsigned long long)winTotal, baseWin, blinkMode,
                    winStreak, currentMultiplier,
                    (unsigned)poolBefore, (unsigned)pool_x2_count,
                    (unsigned long long)currentCredits,
                    (unsigned long long)pendingWin);
#endif
      return;
    }

    gameState = resolveIdleState();
    saveState();
    setRenderStateIdle();
    commitFrame();
    updateLeds();
#if DEBUG
    Serial.printf("[SPIN#%u] WIN=%llu | base=%d | blk=%d | streak=%d | mult=%d | pool=%u->%u | state=%s | CR=%llu | PEND=%llu\n",
                  spin_counter, (unsigned long long)winTotal, baseWin, blinkMode,
                  winStreak, currentMultiplier,
                  (unsigned)poolBefore, (unsigned)pool_x2_count,
                  (gameState == STATE_NO_CASH) ? "NO_CASH" : "IDLE",
                  (unsigned long long)currentCredits,
                  (unsigned long long)pendingWin);
#endif
    return;
  }

  // ---------- Случай 3: проигрыш ----------
  winStreak = 0;
  currentMultiplier = 1;
  showMultiplier = false;

  spin_result_ready = false;
  spin_active = false;
  clearSpinFlag();

  gameState = resolveIdleState();
  saveState();
  setRenderStateIdle();
  commitFrame();
  updateLeds();

#if DEBUG
  Serial.printf("[SPIN#%u] WIN=0 | base=0 | blk=0 | streak=%d | mult=%d | pool=%u->%u | state=%s | CR=%llu | PEND=%llu\n",
                spin_counter, winStreak, currentMultiplier,
                (unsigned)poolBefore, (unsigned)pool_x2_count,
                (gameState == STATE_NO_CASH) ? "NO_CASH" : "IDLE",
                (unsigned long long)currentCredits,
                (unsigned long long)pendingWin);
#endif
}

// ============================================================================
//  ОСНОВНОЙ СПИН
// ============================================================================
void doSpin() {
  creditAtMax = false;
  winAtMax    = false;

  autoExitAllIfMaxed();

#if DEBUG
  spin_counter++;   // Нумерация спина начинается с 1
#endif

  bool freespinThisSpin = has_freespin;

  if (freespinThisSpin) {
    activeBet = frozen_bet;
    has_freespin = false;
    //  spin_is_freespin = true до конца processSpinResult — поле «Выигрыш»
    //  показывает FREE всё время анимации фриспина.
    spin_is_freespin = true;
  } else {
    spin_is_freespin = false;

    uint64_t total = currentCredits + pendingWin;
    if (total == 0) return;

    if (betAll) {
      activeBet = clampU64(total, MAX_BET);
      currentBet = activeBet;
    } else {
      autoAdjustBet();
      if (total < currentBet) return;
      activeBet = currentBet;
    }
  }

  winTransferActive = false;

  uint64_t pendingSnapshot = pendingWin;

#if WIN_TRANSFER_DELAY_CREDIT

  //  Снимок кредита ДО переноса Y и ДО вычитания ставки. Нужен для
  //  анимации перетекания: во время анимации поле «Кредит» должно
  //  показывать значение БЕЗ выигрыша Y (только с учётом ставки B),
  //  а финальное X + Y − B — появляться в момент, когда Y погас.
  uint64_t creditBeforeTransfer = currentCredits;

#endif

#if DEBUG
  Serial.printf("[SPIN#%u] TRANS=%d,%d,%d | BET=%llu | CR_before=%llu | PEND_before=%llu | activeBet=%llu | free=%s\n",
                spin_counter,
                SPIN_TRANSITIONS_REEL1, SPIN_TRANSITIONS_REEL2, SPIN_TRANSITIONS_REEL3,
                (unsigned long long)currentBet,
                (unsigned long long)currentCredits,
                (unsigned long long)pendingWin,
                (unsigned long long)activeBet,
                freespinThisSpin ? "Y" : "N");
#endif

  if (pendingWin > 0) {
    uint64_t sum = currentCredits + pendingWin;
    if (sum > MAX_BALANCE) {
      currentCredits = MAX_BALANCE;
      creditAtMax    = true;
    } else {
      currentCredits = sum;
    }
    pendingWin = 0;
  }

  if (!freespinThisSpin) {
    if (currentCredits >= activeBet) {
      currentCredits -= activeBet;
    } else {
      currentCredits = 0;
    }
  }

  if (pendingSnapshot > 0 && !freespinThisSpin) {
#if WIN_TRANSFER_DELAY_CREDIT
    //  Поведение: поле «Кредит» во время анимации показывает
    //  X − B (или X при фриспине — ставка не вычитается). Финал
    //  X + Y − B (или X + Y) появится в commitFrame() после
    //  завершения анимации, когда winTransferActive станет false
    //  и поле прочитает currentCredits напрямую.
    //
    //  Клампим X − B по 0: если X < B (кредит меньше ставки, но с
    //  учётом Y на спин хватает — проверка в doSpin выше это
    //  разрешает), X − B в uint64 ушёл бы в «огромное число».
    //  Показываем 0 — это ближе всего к реальной логике «сначала
    //  ставка, потом выигрыш»: ставка «съела» весь кредит, Y
    //  возвращает и прибавляет.
    uint64_t oldCredit;
    if (freespinThisSpin) {
      oldCredit = creditBeforeTransfer;
    } else {
      oldCredit = (creditBeforeTransfer >= activeBet)
                ? (creditBeforeTransfer - activeBet)
                : 0;
    }

    winTransferValue     = pendingSnapshot;
    winTransferBalance   = oldCredit;
#else
    //  Поведение: поле «Кредит» с первого кадра показывает
    //  уже посчитанный результат X + Y − B. Анимация декоративная —
    //  выигрыш визуально «въезжает в уже увеличенный кредит».
    //  Скачка в конце нет, но прибавление Y не визуализируется.
    winTransferValue     = pendingSnapshot;
    winTransferBalance   = currentCredits;
#endif
    winTransferTargetX   = SB_BALANCE_X;
    winTransferStartTime = millis();
    winTransferActive    = true;
  }

  betChanged = false;

  int cStop[3];
  for (int i = 0; i < 3; i++) {
    cStop[i] = finalReels[i];
    idleOffsetY[i] = REEL_ICON_CENTER_Y;
  }

  spin_active = true;
  spin_result_ready = false;
  spin_active_bet = activeBet;
  saveState();
  saveSpinPending();

  gameState = STATE_SPIN_PENDING;
  setRenderStateIdle();

  //  Первый кадр спина. Если запланирована анимация перетекания
  //  выигрыша — рисуем её стартовый кадр (win в позиции SB_WIN_X),
  if (winTransferActive) {
    renderTransferFrame(SB_WIN_X);
  } else {
    commitFrame();
  }

  playSpinAnimation(cStop, false);

  gameState = STATE_SPIN_RESULT;
  processSpinResult();

  //  Фриспин доигран — сбрасываем флаг отображения FREE. Поле «Выигрыш»
  //  теперь показывает результат спина (pendingWin от фриспина, 0 при
  //  проигрыше, пул, MAX и т.д.).
  spin_is_freespin = false;

  if (gameState == STATE_IDLE || gameState == STATE_NO_CASH) {
    autoAdjustBet();
  }
  setRenderStateIdle();
  commitFrame();

  lastUserActionTime = millis();
}

// ============================================================================
//  RESET
// ============================================================================
//  Reset не добавляет audioRefill в циклы — звук в момент Reset'а
//  не критичен, а win-звуки к моменту Reset'а обычно уже доиграли.
void doReset() {
  resetBlinkActive = true;
  blinkState = true;
  blinkLastToggle = millis();

  unsigned long start = millis();
  unsigned long lastToggle = millis();
  bool resetDone = false;

  setRenderStateIdle();
  commitFrame();

  while (digitalRead(BTN_SPIN_PIN) == LOW && digitalRead(BTN_DOWN_PIN) == LOW) {
    unsigned long elapsed = millis() - start;
    if (elapsed >= RESET_HOLD_MS) {
      resetDone = true;
      break;
    }

    unsigned long period = RESET_LED_START_MS -
      ((RESET_LED_START_MS - RESET_LED_END_MS) * elapsed / RESET_HOLD_MS);
    if (period < RESET_LED_END_MS) period = RESET_LED_END_MS;

    if (millis() - lastToggle >= period) {
      lastToggle = millis();
      blinkState = !blinkState;

      for (int i = 0; i < 8; i++) {
        if (i == LED_SPIN || i == LED_DOWN) {
          if (blinkState) {
            ledSet(i, ledColor(LED_COLORS[i].r, LED_COLORS[i].g, LED_COLORS[i].b));
          } else {
            ledSet(i, 0);
          }
        } else {
          ledSet(i, 0);
        }
      }
      ledShow();

      setRenderStateIdle();
      commitFrame();
    }
    delay(10);
  }

  if (resetDone) {
#if DEBUG
    uint64_t dbg_cr_before    = currentCredits;
    uint64_t dbg_pend_before  = pendingWin;
    uint16_t dbg_streak_before = winStreak;
    uint16_t dbg_pool_before  = pool_x2_count;
    bool     dbg_free_before  = has_freespin;
#endif

    dma_display->fillRect(0, 0, PANEL_RES_X, PANEL_RES_Y,
                          dma_display->color565(255, 255, 255));
    dma_display->flipDMABuffer();
    delay(RESET_FLASH_MS);

    if (nvsReady) prefs.clear();

    currentCredits    = START_CREDITS;
    currentBet        = BET_STEPS[0];
    betAll            = false;
    pendingWin        = 0;
    winStreak         = 0;
    currentMultiplier = 1;
    betChanged        = false;
    showMultiplier    = false;
    pool_x2_count     = START_POOL_X2;
    has_freespin      = false;
    frozen_bet        = 0;

    //  activeBet = currentBet, а не 0: табло и расчёты H&S должны
    //  видеть валидную ставку сразу после Reset.
    activeBet         = currentBet;

    creditAtMax       = false;
    winAtMax          = false;

    holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
    holdspin_active = false;

    gamble_sum = 0;
    gamble_attempt_active = false;
    gamble_result = GAMBLE_RESULT_NONE;

    bonus_chosen = -1;
    bonus_from_holdspin = false;
    bonus_box_prize[0] = bonus_box_prize[1] = bonus_box_prize[2] = BONUS_PRIZE_NONE;

    spin_active = false;
    spin_result_ready = false;
    spin_active_bet = 0;

    winTransferActive = false;
    winScrolling = false;

    clearSpinFlag();
    saveState();

    resetBlinkActive = false;
    blinkState = true;
    blinkLastToggle = millis();

    for (int i = 0; i < 3; i++) {
      finalReels[i] = esp_random() % REEL_STRIP_SIZE;
      idleOffsetY[i] = REEL_ICON_CENTER_Y;
    }

    gameState = STATE_IDLE;
    setRenderStateIdle();
    commitFrame();

    lastUserActionTime = millis();

#if DEBUG
    pending_level = 0;
    Serial.printf("[RESET] CR: %llu->%llu | PEND: %llu->0 | streak: %u->0 | pool: %u->0 | free: %s->false | state=IDLE\n",
                  (unsigned long long)dbg_cr_before,
                  (unsigned long long)currentCredits,
                  (unsigned long long)dbg_pend_before,
                  (unsigned)dbg_streak_before,
                  (unsigned)dbg_pool_before,
                  dbg_free_before ? "true" : "false");
#endif
  } else {
    resetBlinkActive = false;
    setRenderStateIdle();
    commitFrame();
  }

  unsigned long releaseStart = millis();
  while (digitalRead(BTN_SPIN_PIN) == LOW || digitalRead(BTN_DOWN_PIN) == LOW) {
    if (millis() - releaseStart >= 5000) break;
    delay(10);
  }
}

// ============================================================================
//  ВОССТАНОВЛЕНИЕ ПОСЛЕ СБОЯ ПИТАНИЯ
// ============================================================================
void doSpinRecovery() {
  int cStop[3] = {finalReels[0], finalReels[1], finalReels[2]};

  gameState = STATE_SPIN_PENDING;
  setRenderStateIdle();
  commitFrame();

  playSpinAnimation(cStop, true);

  gameState = STATE_SPIN_RESULT;
  processSpinResult();

  //  Фриспин доигран (в recovery-режиме) — сбрасываем флаг отображения
  //  FREE. Поле «Выигрыш» теперь показывает результат спина (pendingWin,
  //  0, пул, MAX и т.д.). Симметрично сбросу в doSpin.
  spin_is_freespin = false;

  if (gameState == STATE_IDLE || gameState == STATE_NO_CASH) {
    autoAdjustBet();
  }
  setRenderStateIdle();
  commitFrame();

  lastUserActionTime = millis();
}

// ============================================================================
//  СТАВКИ
// ============================================================================
//  doBetUp — обработка одного короткого клика UP.
//    - Если currentBet не в массиве → сброс к максимальной доступной.
//    - Если idx < maxIdx → переход на следующую ступень.
//    - Если idx == maxIdx и total > максимума → переход в ALL
//      (но только если maxAvailable < MAX_BET; иначе ALL бессмыслен).
//    - Если idx == maxIdx и total == максимума → ничего не делаем.
void doBetUp() {
  if (has_freespin) return;
  if (currentCredits == 0 && pendingWin == 0) return;
  if (betAll) return;

  betChanged = true;

  uint64_t total = currentCredits + pendingWin;

  int idx = -1;
  for (int i = 0; i < BET_STEPS_COUNT; i++) {
    if (BET_STEPS[i] == currentBet) { idx = i; break; }
  }

  int maxIdx = -1;
  for (int i = 0; i < BET_STEPS_COUNT; i++) {
    if (BET_STEPS[i] <= total) maxIdx = i;
    else break;
  }

  if (idx < 0) {
    if (maxIdx >= 0) currentBet = BET_STEPS[maxIdx];
  } else if (idx < maxIdx) {
    currentBet = BET_STEPS[idx + 1];
  } else if (idx == maxIdx) {
    //  Переход в ALL только если maxAvailable < MAX_BET.
    if (total > BET_STEPS[maxIdx] && BET_STEPS[maxIdx] < MAX_BET) {
      betAll = true;
      currentBet = clampU64(total, MAX_BET);
    }
  } else {
    if (maxIdx >= 0) currentBet = BET_STEPS[maxIdx];
  }

  saveState();
  setRenderStateIdle();
  commitFrame();
}

//  doBetDown — обработка клика DOWN
void doBetDown() {
  if (has_freespin) return;
  if (currentCredits == 0 && pendingWin == 0) return;

  betChanged = true;

  if (betAll) {
    betAll = false;
    uint64_t total = currentCredits + pendingWin;
    uint64_t maxBet = findMaxAvailableBet(total);
    if (maxBet == 0) maxBet = BET_STEPS[0];
    currentBet = maxBet;

    saveState();
    setRenderStateIdle();
    commitFrame();
    return;
  }

  int idx = -1;
  for (int i = 0; i < BET_STEPS_COUNT; i++) {
    if (BET_STEPS[i] == currentBet) { idx = i; break; }
  }
  if (idx > 0) {
    currentBet = BET_STEPS[idx - 1];
  }

  saveState();
  setRenderStateIdle();
  commitFrame();
}

//  doBetMax — долгое удержание UP
void doBetMax() {
  if (has_freespin) return;
  if (currentCredits == 0 && pendingWin == 0) return;
  if (betAll) return;

  betChanged = true;

  uint64_t total = currentCredits + pendingWin;
  uint64_t maxBet = findMaxAvailableBet(total);
  if (maxBet == 0) maxBet = BET_STEPS[0];
  currentBet = maxBet;

  saveState();
  setRenderStateIdle();
  commitFrame();
}

#endif