// ============================================================================
//  audio_sfx.h — звуковые эффекты (MAX98357A, I2S DMA + LittleFS)
// ============================================================================
//  Все WAV-файлы кэшируются в PSRAM при старте (audioInitAndLoad), во
//  время игры читаются только из памяти — никаких операций LittleFS
//  в момент воспроизведения.
//
//  ДВА РЕЖИМА ВОСПРОИЗВЕДЕНИЯ:
//
//    audioPlay(id)         — короткие звуки (≤ DMA capacity, ~186 мс).
//                            Запись в DMA с timeout 0. Возврат за
//                            микросекунды. Если DMA занят — звук
//                            дропается (нет вклинивания в async).
//                            Используется для: button, reel_tick,
//                            reel_stop, gamble_flip, bonus_trigger,
//                            pool_x2.
//
//    audioPlayAsync(id)    — длинные звуки (> DMA capacity). Заполняет
//                            DMA и возвращает управление. Остаток
//                            дописывается audioRefill() из блокирующих
//                            циклов анимации. Если в момент вызова уже
//                            играет другой async — новый НЕ стартует
//                            (не перебивает). Используется для:
//                            win_small/medium/large/jackpot, gamble_win,
//                            gamble_lose, bonus_reveal, hold_lose.
//
//  delayWithAudio(ms)      — замена delay() в блокирующих циклах, где
//                            может играть async. Внутри крутит
//                            audioRefill() каждые 5 мс.
//
//  При AUDIO_ENABLED 0 весь код вырезан, все хелперы — пустые inline.
//
//  БЮДЖЕТЫ ЗВУКОВ:
//    Для каждого звука известна длительность анимации, в которую он
//    должен уложиться (budget_ms). recommended_ms = budget * 0.7 —
//    безопасная зона с запасом 30%. audioPrintBudgets() выводит
//    таблицу в Serial (при AUDIO_ENABLED 1, независимо от DEBUG).
// ============================================================================
#ifndef AUDIO_SFX_H
#define AUDIO_SFX_H

#include <Arduino.h>
#include "game_state.h"
#include "slot_machine.h"   // для BLINK_*, TIER_OF (winSoundForBlink)

// ============================================================================
//  ИДЕНТИФИКАТОРЫ ЗВУКОВ
// ============================================================================
enum SoundId : uint8_t {
  SFX_BUTTON = 0,
  SFX_REEL_TICK,
  SFX_REEL_STOP,
  SFX_WIN_SMALL,
  SFX_WIN_MEDIUM,
  SFX_WIN_LARGE,
  SFX_WIN_JACKPOT,
  SFX_GAMBLE_FLIP,
  SFX_GAMBLE_WIN,
  SFX_GAMBLE_LOSE,
  SFX_BONUS_TRIGGER,
  SFX_BONUS_REVEAL,
  SFX_HOLD_LOSE,
  SFX_POOL_X2,
  SFX_NO_CASH,
  SFX_COUNT
};

#if AUDIO_ENABLED

#include <LittleFS.h>
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "esp_heap_caps.h"

// ============================================================================
//  БЮДЖЕТЫ (в мс) — вычисляются из констант game_state.h
// ============================================================================
//  win_small/medium/large: blink(900) + scroll(300) + delay(100)
#define BUDGET_WIN_NORMAL   (GAME_FLASH_COUNT * GAME_FLASH_MS \
                             + SCROLL_WIN_STEPS * SCROLL_WIN_DELAY_MS + 100)
//  win_jackpot: jackpot blink(4*4*120=1920) + scroll(300) + delay(100)
#define BUDGET_WIN_JACKPOT  (16 * GAME_FLASH_MS_JACKPOT \
                             + SCROLL_WIN_STEPS * SCROLL_WIN_DELAY_MS + 100)
//  gamble_win/lose: delay(800) + flash(900) + delay(GAME_AUTO_EXIT)
#define BUDGET_GAMBLE       (800 + GAME_FLASH_COUNT * GAME_FLASH_MS + GAME_AUTO_EXIT)
//  bonus_reveal: flash(900) + delay(GAME_AUTO_EXIT)
#define BUDGET_BONUS        (GAME_FLASH_COUNT * GAME_FLASH_MS + GAME_AUTO_EXIT)
//  hold_lose: flash(900)
#define BUDGET_HOLD_LOSE    (GAME_FLASH_COUNT * GAME_FLASH_MS)
//  no_cash: оверлей висит до действия игрока (пока не нажмёт Reset или
//  не появится фриспин). Ориентир — ~1 с: не должно тянуться за пределы
//  первого визуального восприятия. recommended = 700 мс (30% запас).
#define BUDGET_NO_CASH      1500
//  bonus_trigger: blinkWinSlots(3) = 6 × 150 = 900 мс.
//  После мигания — doBonusEnter → doBonusChoose (блокирующий, но
//  тихий). Звук должен уложиться в мигание, чтобы не пересечься
//  с bonus_reveal при быстром выборе коробки. Если файл > 900 мс,
//  возможен конфликт: bonus_reveal не стартует (bg_pcm != nullptr).
#define BUDGET_BONUS_TRIGGER (GAME_FLASH_COUNT * GAME_FLASH_MS)
//  короткие звуки: ёмкость DMA (в мс)
#define BUDGET_DMA          ((uint32_t)AUDIO_DMA_BUF_COUNT \
                             * AUDIO_DMA_BUF_SAMPLES * 1000UL / AUDIO_SAMPLE_RATE)

#define BUDGET_REC(x)       ((uint16_t)((x) * 7 / 10))

// ============================================================================
//  ВНУТРЕННЕЕ СОСТОЯНИЕ
// ============================================================================
struct SoundBudget {
  uint16_t budget_ms;
  uint16_t recommended_ms;
};

struct SoundData {
  int16_t*    pcm;        // PCM в PSRAM (heap_caps_malloc), nullptr если не загружен
  size_t      samples;    // число сэмплов (не байт!)
  const char* shortName;  // для логов и пути /sounds/<shortName>.wav
  SoundBudget budget;
};

static SoundData sounds[SFX_COUNT] = {
  { nullptr, 0, "button",        { BUDGET_DMA,           BUDGET_REC(BUDGET_DMA)           } },
  { nullptr, 0, "reel_tick",     { BUDGET_DMA,           BUDGET_REC(BUDGET_DMA)           } },
  { nullptr, 0, "reel_stop",     { BUDGET_DMA,           BUDGET_REC(BUDGET_DMA)           } },
  { nullptr, 0, "win_small",     { BUDGET_WIN_NORMAL,    BUDGET_REC(BUDGET_WIN_NORMAL)    } },
  { nullptr, 0, "win_medium",    { BUDGET_WIN_NORMAL,    BUDGET_REC(BUDGET_WIN_NORMAL)    } },
  { nullptr, 0, "win_large",     { BUDGET_WIN_NORMAL,    BUDGET_REC(BUDGET_WIN_NORMAL)    } },
  { nullptr, 0, "win_jackpot",   { BUDGET_WIN_JACKPOT,   BUDGET_REC(BUDGET_WIN_JACKPOT)   } },
  { nullptr, 0, "gamble_flip",   { BUDGET_DMA,           BUDGET_REC(BUDGET_DMA)           } },
  { nullptr, 0, "gamble_win",    { BUDGET_GAMBLE,        BUDGET_REC(BUDGET_GAMBLE)        } },
  { nullptr, 0, "gamble_lose",   { BUDGET_GAMBLE,        BUDGET_REC(BUDGET_GAMBLE)        } },
  { nullptr, 0, "bonus_trigger", { BUDGET_BONUS_TRIGGER, BUDGET_REC(BUDGET_BONUS_TRIGGER) } },
  { nullptr, 0, "bonus_reveal",  { BUDGET_BONUS,         BUDGET_REC(BUDGET_BONUS)         } },
  { nullptr, 0, "hold_lose",     { BUDGET_HOLD_LOSE,     BUDGET_REC(BUDGET_HOLD_LOSE)     } },
  { nullptr, 0, "pool_x2",       { BUDGET_DMA,           BUDGET_REC(BUDGET_DMA)           } },
  { nullptr, 0, "no_cash",       { BUDGET_NO_CASH,       BUDGET_REC(BUDGET_NO_CASH)       } },
};

// Async-состояние для длинных звуков
static const int16_t* bg_pcm    = nullptr;
static size_t         bg_total  = 0;
static size_t         bg_offset = 0;

static i2s_chan_handle_t tx_handle = nullptr;

#define AUDIO_REFILL_CHUNK 512

// ============================================================================
//  ВСПОМОГАТЕЛЬНЫЕ: ВЫБОР WIN-ЗВУКА ПО ТИРУ
// ============================================================================
//  MEDIUM → win_medium, LARGE → win_large, JACKPOT → win_jackpot,
//  partial (BLINK_ONE_CHERRY, BLINK_TWO) → win_small.
static inline SoundId winSoundForBlink(int blinkMode, int sym0) {
  if (blinkMode == BLINK_JACKPOT) return SFX_WIN_JACKPOT;
  if (blinkMode == BLINK_THREE) {
    int tier = pgm_read_byte(&TIER_OF[sym0]);
    if (tier == TIER_LARGE) return SFX_WIN_LARGE;
    return SFX_WIN_MEDIUM;
  }
  return SFX_WIN_SMALL;
}

// ============================================================================
//  ПАРСЕР WAV-ЗАГОЛОВКА
// ============================================================================
struct WavInfo {
  uint16_t audio_format;
  uint16_t channels;
  uint16_t bits_per_sample;
  uint32_t sample_rate;
  uint32_t data_offset;
  uint32_t data_size;
};

static bool parseWavHeader(File& f, WavInfo& info) {
  uint8_t hdr[12];
  if (f.read(hdr, 12) != 12) return false;
  if (memcmp(hdr, "RIFF", 4) != 0) return false;
  if (memcmp(hdr + 8, "WAVE", 4) != 0) return false;

  bool haveFmt = false, haveData = false;
  while (f.available() >= 8) {
    uint8_t chunkHdr[8];
    if (f.read(chunkHdr, 8) != 8) return false;
    uint32_t chunkSize = (uint32_t)chunkHdr[4]
                       | ((uint32_t)chunkHdr[5] << 8)
                       | ((uint32_t)chunkHdr[6] << 16)
                       | ((uint32_t)chunkHdr[7] << 24);

    if (memcmp(chunkHdr, "fmt ", 4) == 0) {
      if (chunkSize < 16) return false;
      uint8_t fmt[16];
      if (f.read(fmt, 16) != 16) return false;
      info.audio_format    = (uint16_t)fmt[0] | ((uint16_t)fmt[1] << 8);
      info.channels        = (uint16_t)fmt[2] | ((uint16_t)fmt[3] << 8);
      info.sample_rate     = (uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8)
                           | ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24);
      info.bits_per_sample = (uint16_t)fmt[14] | ((uint16_t)fmt[15] << 8);
      if (chunkSize > 16) f.seek(f.position() + (chunkSize - 16));
      haveFmt = true;
    } else if (memcmp(chunkHdr, "data", 4) == 0) {
      info.data_offset = f.position();
      info.data_size   = chunkSize;
      haveData = true;
      break;
    } else {
      uint32_t skip = chunkSize + (chunkSize & 1);
      f.seek(f.position() + skip);
    }
  }
  return haveFmt && haveData;
}

// ============================================================================
//  ЗАГРУЗКА ОДНОГО WAV В PSRAM
// ============================================================================
//  Формат: PCM 16-bit mono 22050 Hz. Pre-scale по AUDIO_VOLUME.
//  PCM кладётся в PSRAM (heap_caps_malloc с MALLOC_CAP_SPIRAM).
//  При отсутствии PSRAM или ошибке аллокации — fallback на внутреннюю RAM.
static bool loadWavToRam(SoundData& snd) {
  char path[48];
  snprintf(path, sizeof(path), "/sounds/%s.wav", snd.shortName);

  File f = LittleFS.open(path, "r");
  if (!f) {
    Serial.printf("[AUDIO] not found: %s\n", path);
    return false;
  }

  WavInfo info;
  if (!parseWavHeader(f, info)) {
    Serial.printf("[AUDIO] bad header: %s\n", path);
    f.close();
    return false;
  }
  if (info.audio_format != 1) {
    Serial.printf("[AUDIO] not PCM: %s (fmt=%u)\n", path, info.audio_format);
    f.close();
    return false;
  }
  if (info.channels != 1) {
    Serial.printf("[AUDIO] not mono: %s (ch=%u)\n", path, info.channels);
    f.close();
    return false;
  }
  if (info.bits_per_sample != 16) {
    Serial.printf("[AUDIO] not 16-bit: %s (bps=%u)\n", path, info.bits_per_sample);
    f.close();
    return false;
  }
  if (info.sample_rate != AUDIO_SAMPLE_RATE) {
    Serial.printf("[AUDIO] WARN sample rate: %s (%u != %u)\n",
                  path, info.sample_rate, AUDIO_SAMPLE_RATE);
  }

  size_t num_samples = info.data_size / 2;
  int16_t* pcm = (int16_t*)heap_caps_malloc(num_samples * sizeof(int16_t),
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pcm) {
    // Fallback на внутреннюю RAM, если PSRAM недоступен
    pcm = (int16_t*)malloc(num_samples * sizeof(int16_t));
    if (!pcm) {
      Serial.printf("[AUDIO] OOM: %s (%u bytes)\n", path, (unsigned)info.data_size);
      f.close();
      return false;
    }
  }

  if (f.read((uint8_t*)pcm, info.data_size) != info.data_size) {
    Serial.printf("[AUDIO] short read: %s\n", path);
    free(pcm);
    f.close();
    return false;
  }
  f.close();

  // Pre-scale по громкости
  for (size_t i = 0; i < num_samples; i++) {
    int32_t s = (int32_t)((float)pcm[i] * AUDIO_VOLUME);
    if (s > 32767) s = 32767;
    if (s < -32768) s = -32768;
    pcm[i] = (int16_t)s;
  }

  snd.pcm     = pcm;
  snd.samples = num_samples;

  uint32_t ms = (uint32_t)(num_samples * 1000UL / AUDIO_SAMPLE_RATE);
  Serial.printf("[AUDIO] %-16s %4u ms | %u Hz, 16-bit, mono\n",
                snd.shortName, ms, info.sample_rate);
  return true;
}

// ============================================================================
//  ИНИЦИАЛИЗАЦИЯ I2S
// ============================================================================
static void audioInitI2S() {
  i2s_chan_config_t chan_cfg =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear    = true;
  chan_cfg.dma_desc_num  = AUDIO_DMA_BUF_COUNT;
  chan_cfg.dma_frame_num = AUDIO_DMA_BUF_SAMPLES;

  esp_err_t err = i2s_new_channel(&chan_cfg, &tx_handle, NULL);
  if (err != ESP_OK) {
    Serial.printf("[AUDIO] i2s_new_channel failed: %d\n", (int)err);
    tx_handle = nullptr;
    return;
  }

  i2s_std_config_t std_cfg = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                    I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = (gpio_num_t)I2S_BCLK_PIN,
      .ws   = (gpio_num_t)I2S_LRC_PIN,
      .dout = (gpio_num_t)I2S_DIN_PIN,
      .din  = I2S_GPIO_UNUSED,
      .invert_flags = { false, false, false },
    },
  };

  err = i2s_channel_init_std_mode(tx_handle, &std_cfg);
  if (err != ESP_OK) {
    Serial.printf("[AUDIO] i2s_channel_init_std_mode failed: %d\n", (int)err);
    i2s_del_channel(tx_handle);
    tx_handle = nullptr;
    return;
  }

  err = i2s_channel_enable(tx_handle);
  if (err != ESP_OK) {
    Serial.printf("[AUDIO] i2s_channel_enable failed: %d\n", (int)err);
    i2s_del_channel(tx_handle);
    tx_handle = nullptr;
  }
}

// ============================================================================
//  ВЫВОД БЮДЖЕТОВ В SERIAL (при AUDIO_ENABLED 1, независимо от DEBUG)
// ============================================================================
void audioPrintBudgets() {
  if (!tx_handle) {
    Serial.println("[AUDIO] I2S not initialized, budget report skipped");
    return;
  }
  Serial.println();
  Serial.println("=== AUDIO BUDGETS ===");
  Serial.printf("%-16s %8s %8s %8s  %s\n",
                "name", "loaded", "budget", "recomm", "status");
  int overCount = 0, tightCount = 0, missingCount = 0;
  for (int i = 0; i < SFX_COUNT; i++) {
    if (!sounds[i].pcm) {
      Serial.printf("%-16s %8s %6ums %6ums  MISSING\n",
                    sounds[i].shortName, "-",
                    sounds[i].budget.budget_ms,
                    sounds[i].budget.recommended_ms);
      missingCount++;
      continue;
    }
    uint32_t ms = (uint32_t)(sounds[i].samples * 1000UL / AUDIO_SAMPLE_RATE);
    const char* status = "ok";
    if (ms > sounds[i].budget.budget_ms)       { status = "OVER";  overCount++; }
    else if (ms > sounds[i].budget.recommended_ms) { status = "tight"; tightCount++; }

    Serial.printf("%-16s %6ums %6ums %6ums  %s",
                  sounds[i].shortName, ms,
                  sounds[i].budget.budget_ms,
                  sounds[i].budget.recommended_ms,
                  status);
    if (ms > sounds[i].budget.budget_ms) {
      Serial.printf(" by %u ms", ms - sounds[i].budget.budget_ms);
    }
    Serial.println();
  }
  Serial.println();
  if (overCount || tightCount || missingCount) {
    Serial.printf("[AUDIO] Warnings: %d over, %d tight, %d missing\n",
                  overCount, tightCount, missingCount);
  } else {
    Serial.println("[AUDIO] All sounds within recommended budget");
  }
  Serial.println();
}

// ============================================================================
//  ИНИЦИАЛИЗАЦИЯ + ЗАГРУЗКА ВСЕХ ЗВУКОВ
// ============================================================================
void audioInitAndLoad() {
  if (!LittleFS.begin(true)) {
    Serial.println("[AUDIO] LittleFS begin failed");
    return;
  }
  Serial.printf("[AUDIO] LittleFS: %u / %u bytes used\n",
                (unsigned)LittleFS.usedBytes(),
                (unsigned)LittleFS.totalBytes());

  audioInitI2S();
  if (!tx_handle) {
    Serial.println("[AUDIO] I2S init failed, sounds disabled");
    return;
  }

  size_t totalRam = 0;
  for (int i = 0; i < SFX_COUNT; i++) {
    if (loadWavToRam(sounds[i])) {
      totalRam += sounds[i].samples * sizeof(int16_t);
    }
  }
  Serial.printf("[AUDIO] Total PCM RAM: %u bytes (PSRAM if available)\n",
                (unsigned)totalRam);
  Serial.printf("[AUDIO] DMA: %u x %u samples (~%u ms)\n",
                (unsigned)AUDIO_DMA_BUF_COUNT,
                (unsigned)AUDIO_DMA_BUF_SAMPLES,
                (unsigned)BUDGET_DMA);

  audioPrintBudgets();
}

// ============================================================================
//  ВОСПРОИЗВЕДЕНИЕ
// ============================================================================

//  audioPlay — атомарный короткий звук. Запись в DMA с timeout 0:
//  если место есть — пишется целиком, если DMA занят async — дроп.
//  Никогда не блокирует вызывающий код.
void audioPlay(SoundId id) {
  if (!tx_handle) return;
  if (id >= SFX_COUNT) return;
  if (!sounds[id].pcm || sounds[id].samples == 0) return;

  size_t written = 0;
  i2s_channel_write(tx_handle,
                    sounds[id].pcm,
                    sounds[id].samples * sizeof(int16_t),
                    &written,
                    0);
  // written < total — короткий звук дропнут частично/полностью. Принято.
}

//  audioPlayAsync — длинный звук. Заполняет DMA и возвращает управление.
//  Остаток дописывается audioRefill() из блокирующих циклов.
//  Если уже играет другой async — НЕ стартует (не перебивает).
void audioPlayAsync(SoundId id) {
  if (!tx_handle) return;
  if (bg_pcm != nullptr) return;   // уже играет — не перебиваем
  if (id >= SFX_COUNT) return;
  if (!sounds[id].pcm || sounds[id].samples == 0) return;

  size_t written = 0;
  i2s_channel_write(tx_handle,
                    sounds[id].pcm,
                    sounds[id].samples * sizeof(int16_t),
                    &written,
                    0);
  if (written == 0) return;   // DMA занят, не стартуем

  bg_pcm    = sounds[id].pcm;
  bg_total  = sounds[id].samples;
  bg_offset = written / sizeof(int16_t);

  if (bg_offset >= bg_total) {
    bg_pcm    = nullptr;
    bg_total  = 0;
    bg_offset = 0;
  }
}

//  audioRefill — дописывает очередную порцию async-звука в DMA.
//  Вызывается из delayWithAudio(), blinkWinSlots, scrollWin, loop().
//  Если bg_pcm == nullptr (ничего не играет) — мгновенный возврат.
void audioRefill() {
  if (!tx_handle) return;
  if (bg_pcm == nullptr) return;
  if (bg_offset >= bg_total) {
    bg_pcm    = nullptr;
    bg_total  = 0;
    bg_offset = 0;
    return;
  }

  size_t remaining = bg_total - bg_offset;
  size_t chunk = (remaining > AUDIO_REFILL_CHUNK) ? AUDIO_REFILL_CHUNK : remaining;

  size_t written = 0;
  i2s_channel_write(tx_handle,
                    bg_pcm + bg_offset,
                    chunk * sizeof(int16_t),
                    &written,
                    0);
  bg_offset += written / sizeof(int16_t);

  if (bg_offset >= bg_total) {
    bg_pcm    = nullptr;
    bg_total  = 0;
    bg_offset = 0;
  }
}

//  delayWithAudio — замена delay() в блокирующих циклах. Крутит
//  audioRefill() каждые 5 мс, чтобы async-звук не прерывался.
//  При AUDIO_ENABLED 0 становится обычным delay().
inline void delayWithAudio(uint32_t ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    audioRefill();
    delay(5);
  }
}

//  audioPlayWin — удобная обёртка: выбирает win-звук по blinkMode и sym0
//  и запускает через audioPlayAsync. Работает как no-op при AUDIO_ENABLED 0.
inline void audioPlayWin(int blinkMode, int sym0) {
  audioPlayAsync(winSoundForBlink(blinkMode, sym0));
}

#else   // AUDIO_ENABLED == 0

//  Пустые inline-заглушки. Никаких ESP-IDF / LittleFS зависимостей.
inline void audioInitAndLoad() { }
inline void audioPlay(SoundId) { }
inline void audioPlayAsync(SoundId) { }
inline void audioRefill() { }
inline void delayWithAudio(uint32_t ms) { delay(ms); }
inline void audioPlayWin(int, int) { }
inline void audioPrintBudgets() { }

#endif  // AUDIO_ENABLED

#endif  // AUDIO_SFX_H