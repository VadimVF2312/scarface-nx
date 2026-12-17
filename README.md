# Scarface: The World Is Yours — Nintendo Switch port (`scarfacenx`)

Порт оригинальной Xbox-версии **Scarface: The World Is Yours** на **Nintendo Switch** (Atmosphere + hbmenu).
Игровой x86-код из `default.xbe` статически рекомпилируется в C++ и собирается в NRO под AArch64
(libnx + NVK/Vulkan).

Основано на [efm-games/scarface-recomp](https://github.com/efm-games/scarface-recomp),
[XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) (TGP482) и платформенном слое
[LittleRecomp](https://github.com/erickgxbriel/littlerecomp). Подробности — в [CREDITS.md](CREDITS.md).

> **BYOG — игра не входит в репозиторий и релиз.**
> В репозитории только исходники порта и документация; в релизе — только `scarfacenx.nro`,
> `settings.toml` и инструкция. XBE, образ диска, игровые ассеты и сгенерированный код игры
> не публикуются. Нужна своя легальная копия оригинальной Xbox-версии игры.

---

## Скачать

- **Релиз v0.1.0 (обновлён, fix фризов/вылетов):** https://github.com/VadimVF2312/scarface-nx/releases/tag/v0.1.0
- `scarfacenx.nro` — 34 537 469 Б, SHA-1 `5468BC6FA2BB27FCE3FB01DEF3BC9A1D22BB1F2C`
- `settings.toml` — 865 Б, SHA-1 `C2B60F950207BF856479186270C5CE7ADAC069A0`
- `INSTALL.txt` — инструкция по установке
- `SHA256SUMS.txt` — контрольные суммы SHA-256

Что изменилось в обновлённой сборке (по логу `scarface_011.log`):
- кэши шейдеров и пайплайнов (`cache/shaders.cache`, `cache/pipeline.cache`) снимаются на потоке рендера, а пишутся на SD в фоновом потоке с низким приоритетом — раньше синхронная запись давала фризы на 2–6 с (в логе 6.3 fps в 635.9 с, 9.1 fps в 59.5 с);
- атомарная запись кэшей с заменой старого файла (FatFs не переименовывает поверх существующего);
- лог после первых 15 с сбрасывается на SD не реже раза в секунду, поэтому хвост лога переживает зависание/сброс;
- предупреждения `vk_backend: ... since previous present` и `Present took ... ms` (>300 мс) сразу пишутся в лог — по ним видно время и характер любого зависания.

## Что нужно

- Switch с **Atmosphere + hbmenu**.
- Запуск **только через title takeover** (зажать **R** на любой установленной игре → hbmenu),
  не через Album: в applet-режиме не хватит памяти.
- Своя легальная копия **оригинальной Xbox-версии** Scarface: The World Is Yours.
  Подходит `default.xbe` SHA-1 `9367786d1b3bc9b35208a29a7ddca29487af0f5d`
  (USA/Europe). PS2, PC и Xbox 360 версии не подходят.
- SD-карта: свободно не менее ~3,4 ГБ.

## Установка на SD

`sdmc:/` — корень SD-карты. Нужны распакованные файлы игры; ISO на SD не требуется.

```text
sdmc:/
└── switch/
    └── scarfacenx/                     ← папка приложения
        ├── scarfacenx.nro              ← scarfacenx.nro из релиза
        ├── settings.toml               ← settings.toml из релиза (можно править)
        ├── game/                       ← содержимое папки с игрой (НЕ папка Scarface целиком)
        │   ├── default.xbe
        │   ├── cement.rcf
        │   ├── movies.rcf
        │   ├── char_snd1..4.rcf
        │   ├── sound1..32.rcf
        │   ├── saveimage.xbx
        │   ├── titleimage.xbx
        │   └── img/
        │       └── dspimage.bin
        ├── hdd/                        ← появится сам (сейвы)
        ├── logs/                       ← появится сам (логи)
        └── cache/                      ← появится сам (кэш шейдеров)
```

1. Создать папку `sdmc:/switch/scarfacenx/` (если её нет).
2. Скопировать `scarfacenx.nro` в `sdmc:/switch/scarfacenx/scarfacenx.nro`.
3. Скопировать `settings.toml` в `sdmc:/switch/scarfacenx/settings.toml`.
4. Скопировать **содержимое** папки с игрой в `sdmc:/switch/scarfacenx/game/`
   (не саму папку `Scarface`; внутри `game/` должен лежать `default.xbe` и остальные файлы игры).

`settings.toml` хранится только в папке приложения `sdmc:/switch/scarfacenx/`.
Если файла нет, NRO при первом запуске создаст `sdmc:/switch/scarfacenx/settings.toml` из встроенных значений.

> Старый вариант тоже поддерживается (для совместимости): `sdmc:/switch/scarfacenx.nro` + данные в
> `sdmc:/switch/scarfacenx/`. Рекомендуемый — держать NRO и данные вместе в `sdmc:/switch/scarfacenx/`.

## Запуск

1. На главном экране Switch наведитесь на любую установленную игру, зажмите **R** и запустите её —
   откроется hbmenu в режиме title takeover.
2. В hbmenu откройте `scarfacenx/scarfacenx.nro`.
3. Первый запуск может занять время: компилируются шейдеры и загружаются RCF.

- Логи: `sdmc:/switch/scarfacenx/logs/scarface_*.log`, `boot.txt` (внутри папки приложения).
- Сейвы: `sdmc:/switch/scarfacenx/hdd/`.
- Если старый профиль вызывает ошибку — удалите папку `hdd` целиком и создайте профиль заново.

## Настройки `settings.toml`

Файл плоский, редактируется вручную; после правки перезапустите игру.

| Ключ | По умолчанию | Описание |
|---|---|---|
| `output_width` | `1280` | Ширина выходного буфера (`320..1920`, чётная) |
| `output_height` | `720` | Высота выходного буфера (`240..1080`, чётная) |
| `render_scale` | `1.0` | Внутренний масштаб 3D (`0.5..2.0`; `1.5` = 720p) |
| `experimental_60fps` | `false` | Пропуск 30 Гц ожидания гостя (экспериментально) |
| `skip_intro` | `false` | Пропуск логотипов перед меню |
| `all_cheats_unlocked` | `false` | Открыть все читы в паузе |
| `aniso` | `0` | Анизотропная фильтрация: `0` = как просит игра, `2/4/8/16` = форсировать |

Для docked можно попробовать `output_width = 1920`, `output_height = 1080`.
В логе должны появиться строки `settings: using ...`, `settings: output=...`,
`display: output buffer ...`, `vk: swapchain ...`.

## Управление

Кнопки по позиции, как на Xbox: нижняя (B) = A, правая (A) = B, левая (Y) = X,
верхняя (X) = Y; ZL/ZR = LT/RT, L/R = white/black, стики = стики, нажатия стиков = L3/R3,
**+** = Start, **−** = Back. Подробнее — в [docs/controls.md](docs/controls.md).

## Известные ограничения

- Предыдущая сборка (`icon + settings + save-fix`) на консоли работала 700+ с (`scarface_011.log`):
  title takeover, `render_scale=1.50`, 1280×720, ~30 fps, звук/сейвы/управление — по логу без ошибок.
  В ней найден фриз ~4 с на 635.9 с (синхронная запись `shaders.cache` на SD) и потеря хвоста лога
  после 703 с из-за буферизации. Обновлённая сборка (фоновая запись кэшей + периодический flush лога)
  собрана и проверена статически; **на консоли после патча ещё не перепроверялась**.
- Если снова случится фриз или вылет — пришлите `sdmc:/switch/scarfacenx/logs/` целиком
  (`scarface_*.log`, при наличии `crash.txt`, `terminate.txt`, `allocfail.txt`) и `boot.txt`.
- Гамма-рампа игры на Switch пока не применяется.
- `render_scale > 1.0` и разрешение 1080p на консоли не проверялись (в `scarface_011.log` был
  `render_scale=1.50`).
- У `efm-games/scarface-recomp` и LittleRecomp нет явной лицензии; `sdk/` распространяется по MIT
  (см. [sdk/LICENSE](sdk/LICENSE)). Перед повторным использованием учитывайте права авторов.

## Сборка из исходников

В репозиторий не входит `generated/` — код игры генерируется локально из вашего `default.xbe`.

Нужны:

- devkitPro / devkitA64 с libnx (CMake, Ninja);
- сгенерированные `generated/game` (через `xbe_recomp` из XboxXBE-Recomp SDK);
- `third_party/nvk` (`libvulkan.a` + заголовки) и `third_party/glslang` — уже лежат в репозитории.

Пример конфигурации (пути к toolchain зависят от окружения, см. `HANDOFF.md`):

```bash
cmake -S port/switch -B build/switch-vk -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DSCARFACE_SWITCH_VULKAN=ON
cmake --build build/switch-vk -j4
```

Инструкции по сборке NVK/glslang, проверке NRO и тестированию на консоли:
[PORTING.md](PORTING.md), [HANDOFF.md](HANDOFF.md), [TESTING.md](TESTING.md).

## Структура

- `port/switch/` — платформенный слой Switch: libnx, NVK/Vulkan, glslang, звук, ввод, настройки, иконка.
- `sdk/` — XboxXBE-Recomp SDK: рекомпилятор, HLE ядра Xbox, D3D8, DSound, XInput, файлы.
- `port/android/` — общие файлы Vulkan-рендерера, унаследованные от LittleRecomp.
- `src/game/` — хуки конкретной игры.
- `third_party/` — NVK (Mesa) и glslang для Switch.
- `config/game.toml` — конфигурация рекомпиляции.
- `docs/`, `STATUS.md`, `PORTING.md`, `TESTING.md`, `HANDOFF.md`, `WORKLOG.md`.

## Благодарности

- [efm-games/scarface-recomp](https://github.com/efm-games/scarface-recomp) — оригинальный PC-порт,
  реверс-инжиниринг, хуки, HLE-архитектура.
- [TGP482/XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) — SDK статической рекомпиляции XBE (MIT).
- [LittleRecomp](https://github.com/erickgxbriel/littlerecomp) — платформенный слой и Vulkan-рендерер.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp), SDL3, Dear ImGui, glslang, Mesa/NVK, Zydis, toml++.

*Scarface: The World Is Yours* — торговая марка правообладателей. Проект некоммерческий, фанатский,
распространяется без игровых файлов.
