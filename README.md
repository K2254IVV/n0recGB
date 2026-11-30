# N0Rec — N. Old Recomp

Статический рекомпилятор старых консолей N. в C. Порядок: **Game Boy / Game Boy Color** → остальное семейство GB* → NES / SNES.

## Сборка рекомпилятора и проекта игры
```
cmake -S . -B build && cmake --build build                 # получаем build/n0rec-gb (C++17)
build/n0rec-gb game.gb -o out --target gb|gbc              # -> готовый проект игры (цель указывать обязательно)
cmake -S out -B out/b && cmake --build out/b               # Linux ELF / Windows exe
out/b/game game.gb
```
Фронтенд выбирается флагом CMake `-DN0REC_FRONTEND=`:
* `sdl3` (по умолчанию) — SDL3, ROM аргументом командной строки;
* `qt6` — окно Qt6 + звук QtMultimedia: при первом запуске диалог «Choose a path to ROM…» (путь + Browse… + OK), ROM выбирается **один раз**, копируется рядом (`game.gb`), дальше запуск без аргументов; рядом лежат `game.sav` и `config.ini`;
* `headless` — без окна, для тестов (`--frames N --ppm out.ppm --wav out.wav --press 350:S`).

**`--target gb`** — DMG-сборка (монохром, палитры из config.ini), **`--target gbc`** — Game Boy Color (цвет, если ROM его поддерживает; обычные GB-игры идут с DMG-палитрами). Без флага рекомпилятор не работает и подсказывает значение по заголовку ROM.

Флаг `--embed-rom` встраивает ROM в exe (запуск без аргументов; не раздавайте такой exe — внутри чужой ROM).
ROM пользователь приносит свой, в репозитории их нет.

## Что генерируется (humanizer)
`--style functions` (по умолчанию): код ROM разбит по функциям `fn_XXXX(pc)` — один кусок между CALL/RET. Функция возвращает адрес, с которого продолжить; внутри функции переходы — `goto loc_XXXX`, у каждой инструкции комментарий с ассемблером. Имена задаются файлом `names.txt` (создаётся при первой генерации, формат `[банк:]адрес имя`, подходит и rgbds `.sym`): переименовал, перегенерировал с `--names names.txt` — в коде `vblank_handler` вместо `fn_0040`.
`--style flat`: один большой `gb_run()` с `goto` (старый режим, для сравнения).
Оба режима проверены на побайтово одинаковый результат (кадры и звук).

Интерпретатор (`gb_interp.c`) и рекомпилированный код делаются из **одной таблицы опкодов** в `tools/n0rec_gb.cpp`; интерпретатор — страховка для кода, который статически не найден (RAM-код, jump-таблицы). Цикл улучшения: `N0REC_SEEDS=seeds.txt ./game rom.gb`, затем `n0rec-gb ... --seeds seeds.txt`.

## config.ini (рядом с exe)
* `[Video]` WindowScale; **Filter**: `nearest` | `scale2x` | `scale3x` | `scale4x` | `eagle2x` | `bilinear` | `sharp`; **SpriteFilter** — фильтр *только для спрайтов*; **Effect**: `none` | `scanlines` | `lcdgrid`; **Aspect**: `integer` | `fit` | `stretch` | `16:9` и т.п. (widescreen — картинка растягивается до формата, не расширение мира игры); Fullscreen (borderless-фуллскрин на рабочем столе); Borderless (окно без рамки); SpriteLimit (0 = все 40, иначе 1..40; на железе 10 на строку). Alt+Enter / F11 — переключение фуллскрина. hq2x пока нет.
* `[Emulation]` ColorCorrection (GBC); **Speed** (% от нормы, 0 = без ограничения); **FastForwardSpeed** (% при зажатой кнопке, 0 = без ограничения); **FrameSkip**=`auto` — если не успеваем, пропускаются отрисовки (логика и тайминг игры не меняются, поэтому «залоченные» игры не ломаются).
* `[Palette]` Preset (DMG-игры): `dmg dmg-olive pocket light gray bw sepia amber ocean sunset lava candy mint grape forest blue-lcd red-led neon cga sgb-1a gbc-brown gbc-red gbc-blue gbc-green gbc-yellow gbc-pastel gbc-teal ice rose paper hacker coffee` или `custom` (Color0..3); отдельно для спрайтов `Obj0Preset` / `Obj1Preset`. Палитры «по мотивам» (не точные копии чьих-либо).
* `[Audio]` Enabled, Volume, SampleRate, Channel1..4.
* `[Input]` на каждое действие несколько привязок через запятую: клавиши (`Z`, `Return`, `F11`…) и геймпад `Pad:South`, `Pad:DPadLeft`, `Pad:StickRight`, `Pad:LeftTrigger`… (геймпад — только SDL3-фронтенд). Действия: Right Left Up Down A B Select Start Exit FastForward Fullscreen.

## Статус
| | |
|---|---|
| GB (DMG) | blargg `cpu_instrs` 11/11 (`tests/run_blargg.sh` передаёт `--target gb`), оба стиля вывода; отладка на личном дампе, который в репозиторий не входит |
| GBC | банки VRAM/WRAM, цветные палитры, атрибуты тайлов и спрайтов, HDMA, double speed; проверено самодельным тест-ROM и `cpu_instrs` в режиме GBC; реальные GBC-игры не проверялись |
| APU | 4 канала, sweep, envelope, wave, шум; blargg `dmg_sound` 5/12 (проходят 01, 04, 05, 06, 11; не проходят 02, 03, 07, 08 — тонкости счётчика длины, 09, 10, 12 — чтение/запись wave RAM во время игры) |
| Фронтенды | SDL3 (собирается и стартует на dummy-драйверах), Qt6 (собирается, запускается, кадр проверен скриншотом), оба не проверялись «вживую» с реальными окном/звуковой картой |

## Ограничения / план
* Фильтр спрайтов работает по слою спрайтов целиком; группировка в метаспрайты не делается.
* Определение банков из банка 0 в 4000–7FFF — только при ROM на 2 банка, иначе через seeds.
* MBC2/6/7 — нет. RTC MBC3 есть (хранится в .sav, время по часам ПК), но не проверялся на реальной игре. Тайминги по инструкциям, а не по обращениям к памяти.
* Дальше: hq2x, доводка APU по dmg_sound, mooneye/acid2, затем GBA, NES, SNES.

Тесты: `tests/run_blargg.sh /путь/к/cpu_instrs/individual`.
