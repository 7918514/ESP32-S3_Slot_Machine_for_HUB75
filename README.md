<p align="center">
  <img src="bitmap/28x28/bitmap_7.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_bell.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_box.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_cherry.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_clover.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_diamond.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_eagle.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_free_spin.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_heart.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_lemon.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_mult_x2.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_prize_money.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_question.png"/>&emsp;
  <img src="bitmap/28x28/bitmap_tails.png"/>
</p>


# Слот-машина (однорукий бандит) на ESP32-S3 + HUB75

> 📎 [Полная техническая спецификация](docs/README.md)

---

## 1. Что это за устройство <a name="1"></a>

Настольный игровой автомат на ESP32-S3, повторяющий механику классической слот-машины с тремя барабанами. Управляется семью кнопками, показывает игру на светодиодной панели HUB75, подсвечивает кнопки адресными светодиодами WS2812 и озвучивает события через динамик.

[Видео на youtube](https://youtu.be/YrNpRbqVlZM)  
[![Название видео](https://img.youtube.com/vi/YrNpRbqVlZM/maxresdefault.jpg)](https://www.youtube.com/watch?v=YrNpRbqVlZM)


**Что умеет:**
- классические спины с выплатами за комбинации;
- режим удвоения (Gamble);
- призовые коробки (Bonus);
- удержание и перекрут барабанов (Hold & Spin);
- таблица ставок от 1 до 7 квадриллионов;
- автосохранение прогресса – выключение питания или RESET не сбрасывает прогресс.

---

## 2. Размер панели: 128×64 и 64×32 <a name="2"></a>

Основной вариант – панель **128×64**. Дополнительно поддерживается **64×32**.

| | 128×64 (основная) | 64×32 (компактная) |
|---|---|---|
| Иконки | 28×28, крупные | 14×14, мелкие |
| Текст | шрифт u8g2 | собственный мини-шрифт |
| Общее | просторно, читаемо | компактно, плотно |

---

## 3. Что понадобится (железо) <a name="3"></a>

- **ESP32-S3** (ESP32-S3 N16R8)
- **Панель HUB75E** 128×64 (основная) или 64×32
- **7 тактовых кнопок** на замыкание
- **7 резисторов 10 кОм** для подтяжки пинов кнопок к +3.3 В
- **7 адресных светодиодов WS2812** (кольцо, лента или отдельные)
- **Модуль MAX98357A** (ЦАП + усилитель звука)
- **Динамик 4–8 Ом** (0.5–3 Вт)
- **Блок питания 5 В** с запасом по току (панель на полной яркости потребляет до 2 А)
- Провода, разъёмы, желание и прямые руки

---

## 4. Подключение <a name="4"></a>

**Кнопки.** Каждая кнопка подключается одной стороной к пину ESP32, другой к GND. Параллельно каждой кнопке устанавливается резистор 10 кОм между пином и +3.3 В (так называемая «подтяжка»). Нажатие кнопки замыкает пин на GND. Семь кнопок: `SPIN`, `GAMBLE`, `UP`, `DOWN`, `REEL_1`, `REEL_2`, `REEL_3`.  
- Зажать и удерживать кнопки `DOWN` + `SPIN` → сброс значений к начальным - начнёт мигать счетчик баланса.
- Долгое удержание кнопки `UP` → повышает ставку до возможной max исходя из баланса. Ещё одно нажатие кнопки `UP` → ставка «На всё!».
```c
#define BTN_UP_PIN      0
#define BTN_DOWN_PIN    38
#define BTN_SPIN_PIN    40
#define BTN_REEL1_PIN   41
#define BTN_REEL2_PIN   42
#define BTN_REEL3_PIN   39
#define BTN_GAMBLE_PIN  1
```

**Светодиоды WS2812.** Семь светодиодов в цепочке на одном пине данных. Цвета: синий (UP, DOWN), зелёный (SPIN), бирюзовый (REEL_1/2/3), маджента (GAMBLE). Цвета настраиваются в прошивке, файл `game_state.h`
```c
#define WS2812_PIN      48
```

**Модуль MAX98357A.** Модуль подключается тремя сигнальными проводами к ESP32, а так же к питанию и GND. К выходу модуля подключается динамик. Громкость регулируется резистором на самом модуле (паять самостоятельно), дополнительно громкость можно регулировать программно (файл `game_state.h`, значение `AUDIO_VOLUME`).
```c
#define I2S_BCLK_PIN    21
#define I2S_LRC_PIN     4
#define I2S_DIN_PIN     47
```
**Панель HUB75.** Подключается стандартно, все пины заданы в одном файле настроек (файл `game_state.h`). Если у панели есть пин E (маркировка разъёма HUB75E) – подключить. Если нет, то оставить в настройках «-1».
```c
#define R1_PIN          14
#define G1_PIN          13
#define B1_PIN          12
#define R2_PIN          11
#define G2_PIN          10
#define B2_PIN          9
#define A_PIN           8
#define B_PIN           18
#define C_PIN           17
#define D_PIN           16
#define E_PIN           5   // -1 для 1/16 (64*32)
#define LAT_PIN         7
#define OE_PIN          6
#define CLK_PIN         15
```

---

## 5. Программное обеспечение <a name="5"></a>

**Написание, тестирование и работа кода производилась в:**
- **Arduino IDE** версии **2.3.10**  – [GitHub](https://github.com/arduino/arduino-ide/releases#release-2.3.10)
- **Ядро ESP32** версии **3.3.12** – установить через «Менеджер плат»  

Чтоб в менеджере плат появилось ядро **ESP32** необходимо в настройках **Arduino IDE**, в поле «Дополнительные ссылки для Менеджера плат» добавить ссылку  
```
https://espressif.github.io/arduino-esp32/package_esp32_index.json
```

![Фото](pics/arduino_ide_01.jpg)

Основные настройки в Arduino IDE для платы ESP32-S3:

![Фото](pics/arduino_ide_02.jpg)

**Библиотеки – установка через «Менеджер библиотек»:**
- **ESP32-HUB75-MatrixPanel-I2S-DMA** строго **v3.0.11**, есть [нюанс](#w) – [GitHub](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA)
- **Adafruit NeoPixel v1.15.5** – [GitHub](https://github.com/adafruit/Adafruit_NeoPixel)
- **Adafruit GFX Library v1.12.6** – [GitHub](https://github.com/adafruit/Adafruit-GFX-Library)
- **U8g2_for_Adafruit_GFX v1.8.0** – [GitHub](https://github.com/olikraus/U8g2_for_Adafruit_GFX)

<a name="littlefs"></a>
**LittleFS** уже входит в ядро ESP32, отдельно устанавливать не нужно. Но необходимо установить плагин [GitHub](https://github.com/earlephilhower/arduino-littlefs-upload) в Arduino IDE скопировав файл `arduino-littlefs-upload-1.6.3.vsix` в папку
```
C:\Users\<ваше_имя>\.arduinoIDE\plugins\
``` 
Файл *.vsix лежит в репозитории проекта в папке `files`. После копирования – перезапустить Arduino IDE.

<a name="w"></a>
### ⚠️ Важно: если во время анимации на панеле проскакивают фризы, то необходимо заменить один файл в библиотеке HUB75 

Нужно заменить файл `gdma_lcd_parallel16.cpp` – иначе анимация барабанов возможно будет мерцать. Исправленный файл лежит в репозитории проекта в папке `files`. Файл подходит только для платы ESP32-S3.

**Куда положить:**
```
C:\Users\<ваше_имя>\Documents\Arduino\libraries\ESP32_HUB75_LED_MATRIX_PANEL_DMA_Display\src\platforms\esp32s3\
```

После замены файла – закрыть Arduino IDE, почистить кэш Arduino IDE, загрузить прошивку в ESP32.  
**Очистка кэш Arduino IDE:** удалить **всё** содержимое из папок `cores` и `sketches` по пути:
```
C:\Users\<ваше_имя>\AppData\Local\arduino
```
Для быстрой очистки кэша Arduino IDE в репозитории в папке `files` лежит готовый bat'ник – `del_cache_arduino_ide.bat`. Запускать при **закрытой** Arduino IDE.

---

## 6. Звуки <a name="6"></a>

Для звукового сопровождения используется **15 WAV-файлов**: клики по кнопкам, тики прокрутки, остановка барабанов, выигрыши разных уровней, звуки Bonus, Gamble.

**Формат каждого файла:**
- WAV, **16-bit PCM, моно, 22050 Гц**
- Без метаданных (все поля при экспорте – пустые)
- Fade in/out по 3–5 мс на краях (обязательно)
- Нормализация до −1 дБ, DC offset удалён (желательно)

**Как сделать:** бесплатный редактор **Audacity** – [audacityteam.org](https://www.audacityteam.org/).  
Экспорт: «Файл → Экспорт аудио → Формат WAV».

![Фото](pics/audacity_01.jpg) ![Фото](pics/audacity_02.jpg)

**Куда положить готовые файлы:** в папке скетча создать подпапку `data/sounds/` и положить в неё все WAV-файлы с правильными именами – `button.wav`, `tick_reel.wav`, `stop_reel.wav`, `win_small.wav` и т.д. – полный список звуков смотри в [спецификации](docs/README.md#319-полный-список-звуков).

**Как загрузить файлы в ESP32:** Сначала нужно [установить](#littlefs) плагин **«Upload LittleFS to Pico/ESP8266/ESP32»** в Arduino IDE. После установки в Arduino IDE нажать сочетание клавиш [Ctrl] + [Shift] + [P], в открывшемся поле ввода начать вводить `Upload` и затем выбрать `Upload LittleFS to Pico/ESP8266/ESP32` → содержимое папки `data/` загрузится в память ESP32. При загрузке файлов монитор порта должен быть **закрыт**.

![Фото](pics/littlefs_01.jpg)

Успешным результатом загрузки файлов будет надпись **Completed upload**.

![Фото](pics/littlefs_02.jpg)

**Громкость:** регулируется в настройках (программно) и резистором на модуле MAX98357A (припаять самостоятельно).

---

## 7. Иконки для барабанов <a name="7"></a>

Символы на барабанах – это картинки: семёрка ![Фото](bitmap/14x14/bitmap_7.png), вишня ![Фото](bitmap/14x14/bitmap_cherry.png), лимон ![Фото](bitmap/14x14/bitmap_lemon.png), колокольчик ![Фото](bitmap/14x14/bitmap_bell.png), сердце ![Фото](bitmap/14x14/bitmap_heart.png), клевер ![Фото](bitmap/14x14/bitmap_clover.png), алмаз ![Фото](bitmap/14x14/bitmap_diamond.png), вопрос ![Фото](bitmap/14x14/bitmap_question.png). Плюс иконки призов Bonus ![Фото](bitmap/14x14/bitmap_box.png) (деньги ![Фото](bitmap/14x14/bitmap_prize_money.png), ×2 ![Фото](bitmap/14x14/bitmap_mult_x2.png), фриспин ![Фото](bitmap/14x14/bitmap_free_spin.png)) и монетки Gamble (орёл ![Фото](bitmap/14x14/bitmap_eagle.png), решка ![Фото](bitmap/14x14/bitmap_tails.png)).

**Размеры:**
- для панели **128×64** – **28×28 пикселей**;
- для панели **64×32** – **14×14 пикселей**.

**Формат:** PNG с прозрачным фоном.

**Как превратить PNG в массив для прошивки:**

0. Открыть сайт **[https://javl.github.io/image2cpp/](https://javl.github.io/image2cpp/)**
1. Select image – открыть PNG (28×28 или 14×14)
2. Image Settings:
   - **Canvas background color:** – Transparent
3. Output:
   - **Draw mode:** – Horizontal - 2 bytes per pixel (565)
   - **Code output format** – Plain bytes
   - **Extra formatting options:** – снять все галочки
4. Нажать «Generate code»
5. Скопировать полученный массив кнопкой «Copy Output to clipboard»

Перед открытием на сайте нового файла PNG **удалите** предыдущее изображение кнопкой «remove image».

![Фото](pics/png_to_bitmap.jpg)

**Куда вставить полученный массив:** в файле `icons.h` есть два блока – для большой панели (`UI_BIG_PANEL = 1`) и для маленькой (`UI_BIG_PANEL = 0`). Массивы 28×28 – в первый, 14×14 – во второй. Имена одинаковые (`bitmap_7`, `bitmap_bell` и т.д.) – при смене в скетче размеров панели меняются только данные, остальной код не трогается.

---

## 8. Какие файлы в скетче за что отвечают <a name="8"></a>

| Файл | Назначение |
|------|-----------|
| **Slot_Machine.ino** | Главный файл. Запуск, инициализация, кнопки, состояния |
| **game_state.h** | ⚙️ **Все настройки**: пины, размеры, тайминги, яркость, громкость |
| **game_globals.h** | Таблица ставок и общие функции |
| **slot_machine.h** | Символы, раскладка ленты, выплаты |
| **icons.h** | Картинки символов и призов |
| **font.h** | Мини-шрифт для панели 64×32 |
| **ui.h** | Всё, что видно на экране |
| **input.h** | Кнопки (антидребезг) и светодиоды WS2812 |
| **audio_sfx.h** | Загрузка и воспроизведение звуков |
| **storage.h** | Сохранение прогресса (NVS) |
| **mechanics.h** | Основная игра: спин, Reset, ставки |
| **mechanics_modes.h** | Дополнительные режимы: Gamble, Bonus, Hold & Spin |

---

## 9. Основные настройки (game_state.h) <a name="9"></a>

Все базовые параметры в одном файле `game_state.h`. Их можно менять без редактирования остальных файлов.

| Что можно поменять | Параметр |
|--------------------|----------|
| Включить/выключить отладку в Serial | `DEBUG` |
| Включить/выключить светодиоды | `LEDS_ENABLED` |
| Включить/выключить звук | `AUDIO_ENABLED` |
| Размер панели (128×64 или 64×32) | `PANEL_RES_X`, `PANEL_RES_Y` |
| Пины всех устройств | блок `*_PIN` |
| Скорость прокрутки барабанов | `SPIN_BASE_DELAY_MS` |
| Яркость панели и светодиодов | `MATRIX_BRIGHTNESS`, `LED_BRIGHTNESS` |
| Громкость звука | `AUDIO_VOLUME` |
| Стартовые значения после Reset | `START_CREDITS`, `START_POOL_X2` |
| Потолки ставок, баланса, выигрыша | `MAX_BET`, `MAX_BALANCE`, `MAX_WIN` |
| Частота миганий | `GAME_FLASH_MS`, `BET_BLINK_MS` |

**При смене размера панели** поменять только `PANEL_RES_X` и `PANEL_RES_Y`. Иконки, шрифт, отступы, звуки подхватятся автоматически.

---

## 10. Полная документация <a name="10"></a>

Все технические подробности – структура сохранений, тонкости механик, поведение при сбоях питания, диагностические логи, форматы – в полной спецификации проекта.

> 📎 [Полная техническая спецификация](docs/README.md)
