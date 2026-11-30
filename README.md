# N0Rec — N. Old Recomp

Статический рекомпилятор старых консолей N. в C. Порядок: **Game Boy / Game Boy Color** → остальное семейство GB* → NES / SNES.

## Сборка рекомпилятора и проекта игры
```
cmake -S . -B build && cmake --build build                 # получаем build/n0rec-gb (C++17)
build/n0rec-gb game.gb -o out --target gb|gbc --cfg out/cfg.dot # консольный рекомпилятор + CFG
cmake -S out -B out/b && cmake --build out/b               # по умолчанию Qt6 runtime
out/b/game                                                # Qt6 спросит ROM при первом запуске
```
Фронтенд выбирается флагом CMake `-DN0REC_FRONTEND=`:
* Qt6 First Launch Menu — отдельная программа `n0rec-launcher`: выбирает ROM и запускает игру. Qt6 не участвует в игровом цикле;
* `sdl3` (по умолчанию) — собственно игровой runtime: окно, ввод, звук и эмуляция. Запускается через Qt6 launcher либо напрямую с путём ROM;

* `headless` — без окна, для тестов (`--frames N --ppm out.ppm --wav out.wav --press 350:S`).

Важно: `n0rec-gb` всегда остаётся консольным инструментом. Qt6 — отдельное стартовое меню, SDL3 — игровой runtime. Компиляция рекомпа не открывает GUI. По умолчанию собираются `game` (SDL3) и `n0rec-launcher` (Qt6). Для тестов без окна: `cmake -S out -B out/b -DN0REC_FRONTEND=headless`.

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
* MBC2 (512×4-bit RAM, ROM banking, battery save) реализован; MBC6/MBC7 пока нет. RTC MBC3 есть (хранится в .sav, время по часам ПК), но не проверялся на реальной игре. Тайминги по инструкциям, а не по обращениям к памяти.
* Дальше: hq2x, доводка APU по dmg_sound, mooneye/acid2, затем GBA, NES, SNES.

Тесты: `tests/run_blargg.sh /путь/к/cpu_instrs/individual`.

## ROM Workshop (GB/GBC + NES — экспериментальная основа)

`tools/n0rec_romtool.cpp` — основная C++17-утилита, собирается вместе с рекомпилятором как `n0rec-romtool`. Старый Python-вариант оставлен для совместимости, но новые возможности добавляются в C++.

```bash
build/n0rec-romtool inspect game.gbc
build/n0rec-romtool inspect game.nes
build/n0rec-romtool strings game.gbc --min-length 5
build/n0rec-romtool replace game.gbc 0x12345 OLD NEW -o translated.gbc
build/n0rec-romtool ips-create original.gbc translated.gbc -o translation.ips
build/n0rec-romtool ips-apply original.gbc translation.ips -o rebuilt.gbc
build/n0rec-romtool selftest
```

inspect reads GB/GBC cartridge metadata and iNES/NES 2.0 headers. strings lists printable ASCII runs with file offsets. replace is deliberately fixed-width: the replacement cannot exceed the original byte slot, and GB header/global checksums are recalculated. IPS patches can be created and applied without placing ROM images in the repository.

This is the first ROM-editing layer, not yet a full scriptable translation pipeline: it does not relocate text, understand game-specific compression, rebuild pointer tables, or infer text encodings. Those require per-game analysis and are future work. NES support here is header/patch tooling only; it is not an NES recompiler.

Run synthetic regression tests (no commercial ROMs required):
```bash
build/n0rec-romtool selftest
```


## Runtime progress (experimental)

* MBC2 nibble RAM and ROM banking are implemented in the GB runtime.
* Serial transfer timing now follows the internal-clock path (normal speed and CGB fast mode). A non-blocking C callback can bridge completed bytes to a local/remote link peer. Set `N0REC_SERIAL_STDOUT=1` to opt into the old debug-console output when no peer is connected.
* Camera backend ABI accepts one 128x112 luminance frame. This is an adapter boundary only: the MBC camera register/capture protocol is not yet implemented, so this alone does not make Pocket Camera games functional.
* `gb_serial_set_exchange()` is the C ABI for a byte-level link peer; LAN transport and true bit-level clock synchronization are not implemented yet.
* Qt6 is a separate first-launch menu (`n0rec-launcher`); SDL3 is the actual game runtime. The compiler remains CLI-only.

## DRAGON1633 / MASTER844

* DRAGON1633 is the current SM83 function humanizer (`--humanizer dragon1633`): it preserves supplied symbols and conservatively infers address-qualified names from repeated hardware-register use (joypad, LCD, DMA, serial, timer, audio, VRAM and cartridge RAM). Use `--humanizer none` to disable those guesses. These are heuristics, not semantic proof.
* MASTER844 (6502/NES) and a native NES runtime are not implemented yet. The C++ ROM Workshop can inspect iNES/NES 2.0 headers and patch images, but that is not a NES humanizer or emulator.
