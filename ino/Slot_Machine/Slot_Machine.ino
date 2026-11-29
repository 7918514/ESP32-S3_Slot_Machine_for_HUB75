// ============================================================================
//  Slot_Machine.ino — ГЛАВНЫЙ ФАЙЛ
// ============================================================================
//  Что лежит в этом файле:
//    - Объекты железа (dma_display, leds)
//    - updateBlinkAnimation() — неблокирующее мигание
//    - Диспетчеры по состояниям (handleIdle, handleChooseHold, ...)
//    - setup() — инициализация всей системы (включая audioInitAndLoad)
//    - loop() — главный цикл: опрос кнопок + клик-звук + диспетчеризация
//
//  ВЕРСИЯ NVS: namespace "slot" (uint64_t-ключи через putULong64/
//  getULong64). Reset через prefs.clear() стирает всю namespace.
//
//  ВАЖНО: Adafruit_NeoPixel не подключается напрямую. #include идёт
//  через game_globals.h под #if LEDS_ENABLED. При LEDS_ENABLED 0
//  библиотека полностью исключается из сборки.
//
//  ЗВУК: вся подсистема — в audio_sfx.h под #if AUDIO_ENABLED.
//  При AUDIO_ENABLED 0 I2S и LittleFS не подключаются, audio-хелперы
//  становятся пустышками. См. комментарий в game_state.h.
// ============================================================================
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Adafruit_GFX.h>
#include <Preferences.h>

#include "game_state.h"
#include "slot_machine.h"
#include "icons.h"
#include "font.h"
#include "game_globals.h"
#include "storage.h"
#include "ui.h"
#include "input.h"
#include "audio_sfx.h"
#include "mechanics.h"
#include "mechanics_modes.h"

// ============================================================================
//  ОБЪЕКТЫ ЖЕЛЕЗА
// ============================================================================
MatrixPanel_I2S_DMA *dma_display = nullptr;

//  Объект WS2812 создаётся только при LEDS_ENABLED 1. При 0 — nullptr
//  не нужен, тип Adafruit_NeoPixel недоступен (include вырезан в
//  game_globals.h), хелперы ledSet/ledShow/ledColor в input.h пустые,
//  updateLeds тоже пустая.
#if LEDS_ENABLED
Adafruit_NeoPixel    *leds       = nullptr;
#endif

//  Отслеживание перехода в STATE_NO_CASH. Используется для звука
//  SFX_NO_CASH — он должен играть ОДИН РАЗ при входе в NO_CASH, а не
//  на каждой итерации мигания оверлея (BET_BLINK_MS = 350 мс).
//  Инициализируется в setup() после финального состояния.
static GameState prevGameState = STATE_IDLE;

// ============================================================================
//  НЕБЛОКИРУЮЩЕЕ МИГАНИЕ
// ============================================================================
//  Переключает blinkState с периодом BET_BLINK_MS. Использует глобальный
//  blinkLastToggle вместо локальной static — это позволяет сбрасывать
//  таймер из resolveIdleState() при входе в NO_CASH, чтобы оверлей
//  начинал мигать без визуальных артефактов.
void updateBlinkAnimation() {
  if (millis() - blinkLastToggle >= BET_BLINK_MS) {
    blinkLastToggle = millis();
    blinkState = !blinkState;

    //  В NO_CASH перерисовываем кадр — мигает оверлей и поле кредит.
    if (gameState == STATE_NO_CASH) {
      setRenderStateIdle();
      commitFrame();
      return;
    }

    //  В IDLE и CHOOSE_HOLD — перерисовываем при мигании ставки
    //  (мало баланса) или ALL.
    if (gameState == STATE_IDLE || gameState == STATE_CHOOSE_HOLD) {
      uint64_t total = currentCredits + pendingWin;
      uint64_t ratio = (currentBet > 0) ? total / currentBet : 0;
      if (ratio < 3 || betAll) {
        setRenderStateIdle();
        commitFrame();
      }
    }
  }
}

// ============================================================================
//  ДИСПЕТЧЕРЫ ПО СОСТОЯНИЯМ
// ============================================================================

// ----------------------------------------------------------------------------
//  IDLE — основное состояние покоя
// ----------------------------------------------------------------------------
void handleIdle() {

  //  Reset: обе кнопки уже подтверждены дебаунсом.
  if (btnHeld(BTN_SPIN) && btnHeld(BTN_DOWN)) {
    doReset();
    return;
  }

  //  DOWN. Небольшая пауза RESET_SYNC_WINDOW_MS — на случай,
  //  если игрок на самом деле тянется к Reset, но SPIN ещё не прошёл
  //  дебаунс. Если обе кнопки подтвердились — Reset, иначе — понижение.
  if (btnPressed(BTN_DOWN) && isButtonActive(BTN_DOWN) && !btnHeld(BTN_SPIN)) {
    unsigned long t = millis();
    bool resetFired = false;
    while (millis() - t < RESET_SYNC_WINDOW_MS) {
      readButtons();
      idleDriftUpdate();
      if (btnHeld(BTN_SPIN) && btnHeld(BTN_DOWN)) {
        doReset();
        resetFired = true;
        break;
      }
      if (!btnHeld(BTN_DOWN)) break;
      delay(10);
    }
    if (resetFired) return;
    doBetDown();
    return;
  }

  //  UP: короткое нажатие — +1 ступень (или ALL), длинное — максимальная
  //  доступная. Работаем только с дебаунсенным состоянием через
  //  btnReleased/btnHeld (не читаем digitalRead напрямую).
  if (btnPressed(BTN_UP) && isButtonActive(BTN_UP)) {
    unsigned long t = millis();
    bool released = false;
    int  interrupted = 0;

    //  Фаза ожидания: отпустит или нет до порога LONG_PRESS_MS.
    while (millis() - t < LONG_PRESS_MS) {
      readButtons();
      if (btnPressed(BTN_SPIN))   { interrupted = 1; break; }
      if (btnPressed(BTN_GAMBLE)) { interrupted = 2; break; }
      if (btnPressed(BTN_DOWN))   { interrupted = 3; break; }
      if (btnReleased(BTN_UP))    { released = true; break; }
      idleDriftUpdate();
      //  Мигание ставки/ALL не должно замирать при удержании UP.      
      updateBlinkAnimation();
      delay(10);
    }

    if (interrupted != 0) {
      if (interrupted == 1) {
        if (currentCredits == 0 && pendingWin == 0 && !has_freespin) return;
        doSpin();
      } else if (interrupted == 2) {
        if (pendingWin > 0) doGambleEnter();
      } else if (interrupted == 3) {
        doBetDown();
      }
      return;
    }

    if (!released && btnHeld(BTN_UP)) {
      //  Долгое нажатие — максимальная доступная ставка.
      doBetMax();
      updateLeds();

      //  Ждём отпускания, продолжая обновлять мигание.
      while (btnHeld(BTN_UP)) {
        readButtons();
        if (btnPressed(BTN_SPIN)) {
          if (currentCredits == 0 && pendingWin == 0 && !has_freespin) continue;
          doSpin();
          return;
        }
        if (btnPressed(BTN_GAMBLE)) {
          if (pendingWin > 0) doGambleEnter();
          return;
        }
        if (btnPressed(BTN_DOWN)) {
          doBetDown();
          return;
        }
        idleDriftUpdate();
        updateBlinkAnimation();
        delay(10);
      }
    } else {
      //  Короткое нажатие — +1 ступень или ALL.
      doBetUp();
    }
    return;
  }

  //  SPIN. Если DOWN физически зажат — возможно, игрок целится в Reset.
  //  Ждём RESET_SYNC_WINDOW_MS, чтобы обе кнопки прошли дебаунс.
  //  Это устраняет зависимость Reset от очерёдности нажатия.
  if (btnPressed(BTN_SPIN) && isButtonActive(BTN_SPIN)) {
    if (digitalRead(BTN_DOWN_PIN) == LOW) {
      unsigned long t = millis();
      while (millis() - t < RESET_SYNC_WINDOW_MS) {
        readButtons();
        if (btnHeld(BTN_SPIN) && btnHeld(BTN_DOWN)) {
          doReset();
          return;
        }
        if (digitalRead(BTN_DOWN_PIN) != LOW) break;
        if (digitalRead(BTN_SPIN_PIN) != LOW) break;
        idleDriftUpdate();
        delay(10);
      }
    }
    if (currentCredits == 0 && pendingWin == 0 && !has_freespin) return;
    doSpin();
    return;
  }

  //  GAMBLE — вход в сессию удвоения.
  if (btnPressed(BTN_GAMBLE) && isButtonActive(BTN_GAMBLE)) {
    if (pendingWin > 0) {
      doGambleEnter();
    }
    return;
  }
}

// ----------------------------------------------------------------------------
//  CHOOSE_HOLD — выбор барабанов для удержания
// ----------------------------------------------------------------------------
//  UP/DOWN: снимают все слоты и возвращают в IDLE (с соответствующим
//  изменением ставки). REEL_1/2/3: переключают зажатие слота.
//  SPIN: без зажатых → обычный спин, с зажатыми → H&S-перекрут.
void handleChooseHold() {

  if (btnPressed(BTN_UP) && isButtonActive(BTN_UP)) {
    holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
    gameState = STATE_IDLE;
    saveState();
    doBetUp();
    return;
  }

  if (btnPressed(BTN_DOWN) && isButtonActive(BTN_DOWN)) {
    holdspin_locked[0] = holdspin_locked[1] = holdspin_locked[2] = false;
    gameState = STATE_IDLE;
    saveState();
    doBetDown();
    return;
  }

  bool reelHandled = false;
  if (btnPressed(BTN_REEL1) && isButtonActive(BTN_REEL1)) {
    doHoldSpinToggle(0);
    reelHandled = true;
  }
  if (btnPressed(BTN_REEL2) && isButtonActive(BTN_REEL2)) {
    doHoldSpinToggle(1);
    reelHandled = true;
  }
  if (btnPressed(BTN_REEL3) && isButtonActive(BTN_REEL3)) {
    doHoldSpinToggle(2);
    reelHandled = true;
  }
  if (reelHandled) return;

  if (btnPressed(BTN_SPIN)) {
    int lockedCount = 0;
    for (int i = 0; i < 3; i++) if (holdspin_locked[i]) lockedCount++;

    if (lockedCount == 0) {
      //  Зажатых нет — обычный спин.
      gameState = STATE_IDLE;
      saveState();
      doSpin();
    } else {
      doHoldSpinRun();
    }
    return;
  }

  if (btnPressed(BTN_GAMBLE) && isButtonActive(BTN_GAMBLE)) {
    doGambleEnter();
    return;
  }

  //  Таймаут: если игрок не зажал ни одного слота и не действует
  //  IDLE_DRIFT_START_MS — H&S теряется, возврат в IDLE.
  int lockedCount = 0;
  for (int i = 0; i < 3; i++) if (holdspin_locked[i]) lockedCount++;

  if (lockedCount == 0 &&
      (millis() - lastUserActionTime) >= IDLE_DRIFT_START_MS) {
    gameState = STATE_IDLE;
    saveState();
    setRenderStateIdle();
    commitFrame();
    return;
  }
}

// ----------------------------------------------------------------------------
//  IN_GAMBLE — сессия Gamble, ожидание действий
// ----------------------------------------------------------------------------
//  SPIN — прокрутка монетки. GAMBLE — выход (забрать сумму).
//  Между действиями монетка плавно дрейфует.
void handleInGamble() {

  if (btnPressed(BTN_SPIN)) {
    doGambleRoll();
    return;
  }

  if (btnPressed(BTN_GAMBLE)) {
    doGambleExit();
    return;
  }

  //  Пассивный дрейф монетки. Рендерим текущий кадр, затем сдвигаем
  if (millis() - gamble_drift_last_time > 60) {
    gamble_drift_last_time = millis();
    renderGambleFrame(gamble_drift_top, gamble_drift_bot, gamble_drift_offset);
    gamble_drift_offset += 1;
    if (gamble_drift_offset >= REEL_STEP_PX) {
      gamble_drift_offset = 0;
      int tmp = gamble_drift_top;
      gamble_drift_top = gamble_drift_bot;
      gamble_drift_bot = tmp;
    }
  }
}

// ----------------------------------------------------------------------------
//  BONUS_REVEAL — fallback
// ----------------------------------------------------------------------------
//  В нормальном потоке Bonus завершается синхронно внутри doBonusChoose,
//  и состояние BONUS_REVEAL в loop() не попадает. Оставлено как защита.
void handleBonusReveal() {
  if (btnPressed(BTN_SPIN)) {
    doBonusExit();
    return;
  }
}

// ----------------------------------------------------------------------------
//  NO_CASH — баланс нулевой
// ----------------------------------------------------------------------------
//  Активна только комбинация SPIN+DOWN для Reset. SPIN как таковой
//  заблокирован (или разрешён только для фриспина, что проверяется
//  в isButtonActive).
void handleNoCash() {
  if (btnHeld(BTN_SPIN) && btnHeld(BTN_DOWN)) {
    doReset();
    return;
  }
}

// ============================================================================
//  SETUP
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println();
  Serial.println("=== Slot Machine (ESP32-S3) ===");
  Serial.println();

  //  Панель: печатается ВСЕГДА (не под #if DEBUG) — при смене размера
  //  панели сразу видно, какой режим UI активен, какой scan rate
  //  вывелся из набора пинов и подключён ли E. Один вывод при старте,
  //  в loop() ничего не добавляет.
  Serial.printf("PANEL: %dx%d %s | scan=1/%d | E_PIN=%d\n",
                PANEL_RES_X, PANEL_RES_Y,
                UI_BIG_PANEL ? "BIG" : "SMALL",
                PANEL_SCAN_RATE, E_PIN);
Serial.printf("SPIN: переходов=%d,%d,%d | кадров на отскок=%d (%.0f мс)\n",
              SPIN_TRANSITIONS_REEL1, SPIN_TRANSITIONS_REEL2,
              SPIN_TRANSITIONS_REEL3, SPIN_BOUNCE_FRAMES,
              (double)(SPIN_BOUNCE_FRAMES * SPIN_SCROLL_STEP * SPIN_BASE_DELAY_MS));
  {
  //  Кадров на один переход ленты = плавность прокрутки.
  //  REEL_STEP_PX / SPIN_SCROLL_STEP показывает, сколько кадров
  //  занимает «проезд» одной иконки через окно. Чем больше кадров —
  //  тем плавнее (при той же задержке между кадрами), но тем
  //  медленнее визуально (transitions/sec).
  //
  //  При SPIN_SCROLL_STEP = 2 / 4 и REEL_STEP_PX = 20 / 40 — на обеих
  //  панелях получается 10 кадров на переход: плавность одинакова.
  //  Если поменять SPIN_SCROLL_STEP — цифра изменится, и это сразу
  //  видно в логе (без запуска спина).

    int framesPerTransition = REEL_STEP_PX / SPIN_SCROLL_STEP;
    int delayScroll         = SPIN_BASE_DELAY_MS;
    int transitionMs        = framesPerTransition * delayScroll;
    float transitionsPerSec = 1000.0f / (float)transitionMs;

    Serial.printf("SPIN smooth: кадров на переход=%d | длительность перехода=%d мс | %.1f переходов/с\n",
                  framesPerTransition, transitionMs, (double)transitionsPerSec);
  }
  //  Дрейф покоя (idleDriftUpdate). Метрики параллельны SPIN:
  //    - «кадров/переход» — сколько кадров занимает проезд одной
  //      иконки (REEL_STEP_PX / IDLE_DRIFT_STEP_PX). Чем больше, тем
  //      плавнее и медленнее;
  //    - «переход=» — длительность одного перехода в мс;
  //    - «переходов/с» — визуальная скорость прокрутки;
  //    - «px/с» — абсолютная скорость в пикселях в секунду;
  //    - «старт=» — через сколько мс после последнего действия игрока
  //      начинается дрейф (IDLE_DRIFT_START_MS).
  //
  //  IDLE_DRIFT_STEP_PX = 1 на 64×32, 2 на 128×64. Скорость в px/с
  //  на обеих панелях одинакова (1 px / 50 мс = 20 px/с), но
  //  «кадров/переход» и «переходов/с» различаются — на 128×64
  //  REEL_STEP_PX вдвое больше, поэтому иконка проезжает окно дольше
  //  (при той же px/с). Визуально дрейф на обеих панелях «одинаково
  //  медленный», но по пикселям метрики разные.
  {
    int framesPerTransition = REEL_STEP_PX / IDLE_DRIFT_STEP_PX;
    int transitionMs        = framesPerTransition * IDLE_DRIFT_DELAY_MS;
    float transitionsPerSec = (transitionMs > 0)
                            ? 1000.0f / (float)transitionMs
                            : 0.0f;
    float pxPerSec          = (IDLE_DRIFT_DELAY_MS > 0)
                            ? (IDLE_DRIFT_STEP_PX * 1000.0f / (float)IDLE_DRIFT_DELAY_MS)
                            : 0.0f;

    Serial.printf("IDLE DRIFT: кадров на переход=%d | длительность перехода=%d мс | %.2f переходов/с | %.0f px/с | старт=%lu мс\n",
                  framesPerTransition, transitionMs, (double)transitionsPerSec,
                  (double)pxPerSec, (unsigned long)IDLE_DRIFT_START_MS);
  }
  Serial.println();

#if DEBUG
  {
  //  Диагностика RNG: печатаем значения esp_random() подряд.
  //  Быстрая проверка: если значения повторяются или почти повторяются —
  //  аппаратный RNG голодает по энтропии (Wi-Fi/BT выключены).
  //  При выключенном DEBUG код полностью убирается компилятором.    
    const int RNG_TEST_COUNT = 100;
    static uint32_t rngVals[RNG_TEST_COUNT];
    int evenCount = 0;
    int oddCount  = 0;

    Serial.println("Включена отладка кода");
    Serial.printf("REEL STRIP: %s (size=%d)\n",
                TEST_REEL_STRIP ? "TEST" : "MAIN",
                REEL_STRIP_SIZE);
    Serial.println("");
    Serial.printf("RNG test — %d значений esp_random() подряд:\n", RNG_TEST_COUNT);
    for (int i = 0; i < RNG_TEST_COUNT; i++) {
      rngVals[i] = esp_random();
      if ((rngVals[i] % 2) == 0) evenCount++;
      else                       oddCount++;
      Serial.printf("%08X ", (unsigned)rngVals[i]);
      if ((i + 1) % 10 == 0) Serial.println();
      delayMicroseconds(50);
    }
    if (RNG_TEST_COUNT % 10 != 0) Serial.println();

    int diff = evenCount - oddCount;

    int dupPairs = 0;
    int dupElems = 0;
    for (int i = 0; i < RNG_TEST_COUNT; i++) {
      bool hasDup = false;
      for (int j = 0; j < RNG_TEST_COUNT; j++) {
        if (i == j) continue;
        if (rngVals[i] == rngVals[j]) {
          if (j > i) dupPairs++;
          hasDup = true;
        }
      }
      if (hasDup) dupElems++;
    }

    Serial.println();
    int norm = (int)(3.0f * sqrtf((float)RNG_TEST_COUNT));
    Serial.printf("RNG stats %%2: чётных=%d нечётных=%d | разница=%+d (норма: |разница|<%d)\n",
              evenCount, oddCount, diff, norm);
    Serial.printf("RNG stats dup: уникальных пар=%d | элементов с дублем=%d (норма: 0/0)\n",
                  dupPairs, dupElems);
    Serial.println();
  }

  Serial.printf("SPIN: transitions=%d,%d,%d | bounce=%d\n",
                SPIN_TRANSITIONS_REEL1, SPIN_TRANSITIONS_REEL2,
                SPIN_TRANSITIONS_REEL3, SPIN_BOUNCE_FRAMES);
  Serial.printf("LEDS: %s\n", LEDS_ENABLED ? "ON" : "OFF");
  Serial.printf("AUDIO: %s | vol=%.2f | %u Hz\n",
                AUDIO_ENABLED ? "ON" : "OFF",
                (double)AUDIO_VOLUME, (unsigned)AUDIO_SAMPLE_RATE);
  Serial.println();
#endif

  //  Инициализация HUB75.
  HUB75_I2S_CFG mxconfig(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN);
  mxconfig.driver = HUB75_I2S_CFG::PANEL_DRIVER;
  mxconfig.clkphase = PANEL_CLK_PHASE;
  mxconfig.latch_blanking = PANEL_LATCH_BLANK;
  mxconfig.double_buff = true;  
#if UI_BIG_PANEL
  //  На 128×64 данных вдвое больше — поднимаем I2S с дефолтных 16 МГц
  //  до 20 МГц, чтобы refresh rate оставался комфортным (~60+ Hz).
  //  На 64×32 дефолтных 16 МГц хватает — не трогаем.
  mxconfig.i2sspeed = HUB75_I2S_CFG::HZ_20M;
#endif
  
  mxconfig.gpio.r1  = R1_PIN;  mxconfig.gpio.g1  = G1_PIN;
  mxconfig.gpio.b1  = B1_PIN;  mxconfig.gpio.r2  = R2_PIN;
  mxconfig.gpio.g2  = G2_PIN;  mxconfig.gpio.b2  = B2_PIN;
  mxconfig.gpio.a   = A_PIN;   mxconfig.gpio.b   = B_PIN;
  mxconfig.gpio.c   = C_PIN;   mxconfig.gpio.d   = D_PIN;
  mxconfig.gpio.e   = E_PIN;
  mxconfig.gpio.lat = LAT_PIN; mxconfig.gpio.oe  = OE_PIN;
  mxconfig.gpio.clk = CLK_PIN;

  dma_display = new MatrixPanel_I2S_DMA(mxconfig);
  dma_display->begin();
  dma_display->setBrightness8(MATRIX_BRIGHTNESS);
  dma_display->fillScreen(0);

#if UI_BIG_PANEL
  //  U8g2 для большой панели (128×64). Инициализируется один раз,
  //  после begin() дисплея и до первого uiDrawText. Объект u8g2Fonts
  //  определён в ui.h (под #if UI_BIG_PANEL).
  //    setFontDirection(0) — текст слева направо;
  //    setFont()           — базовый шрифт табло (UI_FONT_TEXT).
  //  drawOverlay при необходимости временно переключает шрифт на
  //  UI_FONT_OVERLAY; uiDrawText ставит UI_FONT_TEXT при каждом вызове,
  //  поэтому «перетекания» шрифта между элементами нет.
  u8g2Fonts.begin(*dma_display);
  u8g2Fonts.setFontDirection(0);
  u8g2Fonts.setFont(UI_FONT_TEXT);
#endif

#if LEDS_ENABLED
  //  Создание объекта Adafruit_NeoPixel только при LEDS_ENABLED 1.
  leds = new Adafruit_NeoPixel(LED_COUNT, WS2812_PIN, NEO_GRB + NEO_KHZ800);
  leds->begin();
  leds->setBrightness(LED_BRIGHTNESS);
  leds->clear();
  leds->show();
#endif

  initButtons();

  //  Загрузка состояния из NVS. Namespace "slot".
  prefs.begin("slot", false);
  nvsReady = true;
  loadAll();

  if (recoveryPending) {
    gameState = STATE_IDLE;
  }

#if DEBUG
  Serial.printf("RNG STATE: CR=%llu | PEND=%llu | BET=%llu | activeBet=%llu | pool_x2=%u | streak=%u | mult=%u | free=%s | frozen_bet=%llu | ALL=%s | state=%u | CR_MAX=%s | WIN_MAX=%s\n",
              (unsigned long long)currentCredits,
              (unsigned long long)pendingWin,
              (unsigned long long)currentBet,
              (unsigned long long)activeBet,
              (unsigned)pool_x2_count,
              (unsigned)winStreak,
              (unsigned)currentMultiplier,
              has_freespin ? "Y" : "N",
              (unsigned long long)frozen_bet,
              betAll ? "Y" : "N",
              (unsigned)gameState,
              creditAtMax ? "Y" : "N",
              winAtMax ? "Y" : "N");
  Serial.println();
#endif

  //  Инициализация звуковой подсистемы. При AUDIO_ENABLED 0 — пустышка.
  //  Загружает LittleFS, I2S и все WAV в RAM. Если что-то не удалось —
  //  игра продолжит работу без звука (все вызовы audioPlay — no-op).
  audioInitAndLoad();

  //  Если баланс нулевой, нет фриспина и Bonus не активен — сразу NO_CASH.
  //
  //  Проверка !has_freespin обязательна: фриспин даёт право на спин при
  //  нулевом балансе. Без неё после перезагрузки с фриспином в NVS
  //  игра уходит в NO_CASH.
  if (gameState != STATE_IN_BONUS &&
      currentCredits == 0 && pendingWin == 0 && !has_freespin) {
    gameState = STATE_NO_CASH;
    blinkState = true;
    blinkLastToggle = millis();
#if DEBUG
  Serial.printf("[NO CASH] On Startup | BET=%llu | pool_x2=%u | state=NO_CASH\n",
                (unsigned long long)currentBet,
                (unsigned)pool_x2_count);
#endif
  }

  lastUserActionTime = millis();
  setRenderStateIdle();
  commitFrame();
  updateLeds();

  //  Запоминаем стартовое состояние, чтобы в первом loop() не
  //  сработал ложный переход (например, IDLE → NO_CASH при старте с
  //  нулевым балансом — звук на boot не играем).
  prevGameState = gameState;
}

// ============================================================================
//  LOOP
// ============================================================================
void loop() {
  //  Восстановление прерванного спина — вызывается один раз.
  if (recoveryPending) {
    recoveryPending = false;
    doSpinRecovery();
    updateLeds();
    return;
  }

  //  SFX_NO_CASH: звук играет ОДИН РАЗ при переходе в STATE_NO_CASH
  //  (не на каждой итерации мигания оверлея). Переход может произойти
  //  в блокирующих функциях (doSpin/processSpinResult, doHoldSpinRun,
  //  doGambleRoll TAILS) — loop() увидит изменение gameState на
  //  следующей итерации. На boot не играет: prevGameState инициализирован
  //  в setup() после финального состояния.
  if (gameState != prevGameState) {
    if (gameState == STATE_NO_CASH) {
      audioPlayAsync(SFX_NO_CASH);
    }
    prevGameState = gameState;
  }

  readButtons();

#if AUDIO_ENABLED
  //  Клик по кнопке: один звук на кадр. Звучит только для активных
  //  кнопок (неактивные нажатия игнорируются — как и в игровой логике).
  //
  //  Исключения:
  //    BTN_RESERVE    — служебная кнопка, не озвучивается.
  //    BTN_SPIN       — не озвучивается, потому что нажатие SPIN в любом
  //                     активном состоянии немедленно запускает механический
  //                     звук (reel_tick в doSpin / doHoldSpinRun, gamble_flip
  //                     в doGambleRoll).
  //    STATE_IN_BONUS — REEL_1/2/3 не озвучиваются: клик по кнопке
  //                     выбора коробки сливается с bonus_reveal при
  //                     открытии приза. Покрывает и нормальный поток
  //                     (через doBonusChoose), и восстановление из NVS
  //                     в состоянии IN_BONUS.
  if (gameState != STATE_IN_BONUS) {
    for (int i = 0; i < 8; i++) {
      if (i == BTN_RESERVE) continue;
      if (i == BTN_SPIN)    continue;
      if (btnPressed(i) && isButtonActive(i)) {
        audioPlay(SFX_BUTTON);
        break;
      }
    }
  }
#endif

  updateBlinkAnimation();
  idleDriftUpdate();

  switch (gameState) {
    case STATE_IDLE:
      handleIdle();
      break;

    case STATE_CHOOSE_HOLD:
      handleChooseHold();
      break;

    case STATE_IN_GAMBLE:
      handleInGamble();
      break;

    case STATE_BONUS_REVEAL:
      handleBonusReveal();
      break;

    case STATE_NO_CASH:
      handleNoCash();
      break;

    //  Возобновление Bonus после сбоя питания: loadAll() мог
    //  восстановить STATE_IN_BONUS. doBonusChoose() блокирующе
    //  отработает до выбора коробки и переведёт игру в BONUS_REVEAL.
    case STATE_IN_BONUS:
      doBonusChoose();
      break;

    //  Транзитные состояния — в loop() не должны попадать.
    case STATE_SPIN_PENDING:
    case STATE_SPIN_RESULT:
    case STATE_HOLD_RUNNING:
    case STATE_GAMBLE_ROLLING:
    case STATE_RESET_HOLDING:
      break;
  }

  updateLeds();
  //  audioRefill: дописывает очередную порцию async-звука в DMA
  //  (страховка между кадрами loop'а, если win/gamble/bonus звук
  //  ещё играет). При AUDIO_ENABLED 0 — no-op.
  audioRefill();
  delay(5);
}