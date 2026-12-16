# TESTING — запуск на Nintendo Switch

Предыдущая сборка (`icon + settings + save-fix`, SHA-1 `92D9C29A…`) проверена на консоли в
`scarface_011.log`: title takeover, `render_scale=1.50`, 1280×720, ~30 fps, звук/сейвы/управление,
лог шёл 700+ с. В ней найдены и исправлены в текущей сборке
(`build/switch-vk/scarfacenx.nro`, SHA-1 `5468BC6F…`, 34 537 469 Б):
- фризы 2–6 с из-за синхронной записи `cache/shaders.cache` и `cache/pipeline.cache` на SD внутри
  `Present` (`vk_sh: saved 146 SPIR-V shaders` в 635.8 с → 6.3 fps, 9.1 fps в 59.5 с). Теперь снимок
  кэша делается на потоке рендера, а запись идёт в фоновом потоке пониженного приоритета;
  `WriteFileAtomic` корректно заменяет файл на FatFs (remove + rename, fallback copy);
- хвост лога терялся после 15 с (stdio-буфер не сбрасывался). Теперь лог на Switch сбрасывается на SD
  не реже раза в секунду, а предупреждения (`warn`/`error`) — сразу;
- добавлены предупреждения о медленных кадрах: `vk_backend: ... ms since previous present` и
  `Present took ... ms` (порог 300 мс), они попадают в лог немедленно.

Ниже — раскладка SD, запуск, save/load и что вернуть.

**Что уже подтверждено**: NVK создал device и swapchain 1280×720, гость зарезервировал 4 ГиБ, D3D и
`vk_backend` инициализировались, glslang скомпилировал shaders, первый кадр отдан blit'ом на
1280×720 (`scarface_003.log`), `audout` открылся 48 кГц/2 ch, фидер поставил 4 буфера. В
`scarface_011.log` игра дошла до геймплея (700+ с, ~30 fps, `render_scale=1.50`, heap стабилен).
Для проверки нужен **свежий NRO** из `build/switch-vk/scarfacenx.nro` (SHA-1 `5468BC6F…`, фоновые
кэши + flush лога + диагностика фризов).

## 1. Что нужно

- Switch с Atmosphere + hbmenu (или любой способ запускать homebrew NRO).
- SD-карта: **свободно ≥ 3,4 ГБ** (игра 3 359 478 377 Б + NRO 34 537 469 Б + логи).
- Распакованный образ: `C:\Games\Recompile Games\ScarfaceXbox\Scarface` (43 файла, 3,13 ГиБ).
  Это не ISO: `.xiso.iso` (3,36 ГБ) на SD **не нужен** и NRO его не читает.

## 2. Раскладка SD

Копировать **содержимое** папки `Scarface` внутрь `game` (не саму папку):

```
sdmc:/
└── switch/
    ├── scarfacenx.nro                  ← build/switch-vk/scarfacenx.nro (34 537 469 Б)
    └── scarfacenx/
        ├── game/
        │   ├── default.xbe             ← 4 718 592 Б
        │   ├── cement.rcf, movies.rcf
        │   ├── char_snd1..4.rcf
        │   ├── sound1..32.rcf
        │   ├── saveimage.xbx, titleimage.xbx
        │   ├── settings.toml            ← настройки (можно править)
        │   └── img/dspimage.bin
        ├── hdd/                        ← создаст сам NRO (сейвы)
        ├── logs/                       ← создаст сам NRO (scarface_001.log, crash.txt)
        └── cache/                      ← создаст сам NRO (кэши шейдеров/pipeline)
```

Если на SD остался `hdd/` от прошлого NRO и игра пишет ошибку профиля — удалите папку `hdd` целиком
(в ней только сейвы) и создайте профиль заново: старая сборка могла оставить неполный `save.dat`.

Пути жёстко заданы `port/switch/switch_main.cpp`: `sdmc:/switch/scarfacenx/{game,hdd,logs,cache}`.
NRO можно положить в любое место, но каталог `scarfacenx` — только в `sdmc:/switch/`.

Проверка раскладки после копирования (Windows, SD вставлена, например `E:`):

```powershell
# NRO
New-Item -ItemType Directory -Force E:\switch\scarfacenx | Out-Null
Copy-Item 'C:\Users\defja\Desktop\ScarfaceXbox\scarface-switch\build\switch-vk\scarfacenx.nro' E:\switch\scarfacenx.nro

# Игра: содержимое Scarface -> game (не папка Scarface внутри game)
robocopy 'C:\Users\defja\Desktop\ScarfaceXbox\Scarface' 'E:\switch\scarfacenx\game' /E /J /R:2 /W:2

# Проверка (только чтение)
powershell -ExecutionPolicy Bypass -File scripts\check_sd_layout.ps1 -SdRoot E:\
```

Скрипт только читает SD: сверяет NRO и все 43 файла игры с источником, SHA-1 `default.xbe`,
свободное место. Ничего не пишет и не удаляет.

## 3. Настройки: `settings.toml`

Файл настроек лежит рядом с игрой и копируется вместе с ней:

```
sdmc:/switch/scarfacenx/game/settings.toml
```

Если его нет, NRO при первом запуске создаст `sdmc:/switch/scarfacenx/settings.toml` из встроенных
значений. Если есть оба файла, используется `game/settings.toml`.

| Ключ | Значение | Что делает |
|---|---|---|
| `output_width`, `output_height` | 1280×720 (по умолчанию), 1920×1080 для docked | размер буфера, который получает композитор Switch (`nwindowSetDimensions`); применяется при запуске |
| `render_scale` | 0.5…2.0, по умолчанию 1.0 | внутренний масштаб 3D: 1.0 = 480p, 1.5 = 720p |
| `experimental_60fps` | false/true | пропускает 30 Гц ожидание гостя (экспериментально) |
| `skip_intro` | false/true | пропускает логотипы перед меню |
| `all_cheats_unlocked` | false/true | открывает все читы в паузе |
| `aniso` | 0/2/4/8/16 | анизотропная фильтрация; 0 = как просит игра |

После правки перезапустите игру. В логе должны быть строки:
`settings: using ...`, `settings: output=...`, `display: output buffer ...`, `vk: swapchain ...`.
Если `nwindowSetDimensions` не поддерживает размер, будет `display: ... failed ... keeping ...`, и останется
1280×720.

Иконка NRO — обложка с надписью `SCARFACE THE WORLD IS YOURS`; имя в NACP — `Scarface: The World Is Yours`.

## 4. Запуск: нужен title takeover, не Album

Игра и NVK требуют полный объём памяти приложения. hbmenu, открытый из Album, — это applet
с ~400 МБ: гость и GPU-аллокации туда не влезут.

1. На главном экране Switch наведитесь на **любую установленную игру**, зажмите **R** и
   запустите её — откроется hbmenu в режиме title takeover (полная память).
2. В hbmenu откройте `switch/scarfacenx.nro`.
3. Первый запуск: чёрный экран, пока NVK/glslang компилируют шейдеры и грузятся RCF, — это нормально.
   Лог растёт на SD: `switch/scarfacenx/logs/scarface_001.log` (на Switch включён подробный
   лог, поэтому имя с номером запуска). Не выключайте консоль, пока лог растёт. Если 2–3 минуты
   нет ни новых строк, ни кадра — это зависание, снимайте логи.
   В новом логе каждые 10 с пишется `heartbeat: applet loop alive`; если он есть, процесс жив,
   а ждать нужно гостя. Если heartbeat нет — процесс умер/завис в главном потоке.

Дальше: `switch/scarfacenx/boot.txt` пишется с первых секунд (`main`, `port init`,
`guest space reserved`, `vk init`, `vk instance`, `vk device`, `vk swapchain`, `vk ready`,
`guest boot`, `game booted`, `applet loop`). По последней строке видно, на каком шаге остановилось.

## 5. Управление

Кнопки по позиции, как на Xbox: нижняя (B) = A, правая (A) = B, левая (Y) = X, верхняя (X) = Y;
ZL/ZR = LT/RT (прицел/огонь), L/R = white/black, стики = стики, нажатия стиков = L3/R3,
**+** = Start (пауза), **−** = Back. Скриншот — кнопка Capture.

## 6. Что проверить и вернуть

Пожалуйста, верните:

1. Папку `sdmc:/switch/scarfacenx/logs` целиком (все `scarface_*.log`, `crash.txt`, `terminate.txt`,
   `allocfail.txt`) и `sdmc:/switch/scarfacenx/boot.txt`. Важен **последний** запуск: строки
   `thread X: last ...` покажут, какой поток чего ждёт (событие/семафор/файл/сон), `file: ... query` и
   `file: ... read` — доходят ли чтения RCF и `dspimage.bin`, `files: save ...` — какие операции с
   `save.dat` делает игра, `dsound: effects image ...` — сколько эффектов в образе. Если будет
   падение — `allocfail.txt`, `terminate.txt`, `crash.txt`.
   `hdd/` и `cache/` присылать не нужно (cache можно удалить, он пересоберётся).
2. Скриншоты/фото: титульный экран, первый геймплей, пауза (Plus), по возможности docked.
3. Короткий отчёт: handheld/docked, сколько секунд до первого кадра, FPS на глаз, звук
   (есть/нет/треск), ввод.
4. **Save/load**: создайте профиль, сохранитесь (пауза → сохранение или первый чекпоинт), выйдите
   в главное меню, перезапустите NRO и загрузите профиль. В `hdd/` должен лежать `save.dat` размером
   **17 941 Б (0x4615)**, в логе — строки `files: save open/read/write/query`; после перезапуска
   прогресс должен загрузиться.
5. **Настройки/иконка**: в hbmenu у NRO должна быть обложка с надписью `SCARFACE THE WORLD IS YOURS`,
   имя — `Scarface: The World Is Yours`. Измените `game/settings.toml` (например, `output_width=1920`,
   `output_height=1080` в docked) и перезапустите: в логе должны быть `settings: using .../game/settings.toml`,
   `settings: output=1920x1080`, `display: output buffer 1920x1080`, `vk: swapchain 1920x1080`.
   Если размер не принят — будет `display: ... failed ... keeping 1280x720`.
6. Если консоль показала ошибку Atmosphere — код ошибки и, если есть,
   `sdmc:/atmosphere/crash_reports/` (свежий отчёт).

По логам смотрим: дошло ли до `game booted`, создались ли swapchain 1280×720 и устройство NVK,
нет ли `vk: vkCreateDevice failed`, `vkCreateSwapchainKHR failed`, `audout unavailable`,
`memory: ... failed`, `CRASH:`. Если картинки нет, главное — блоки `thread X: last ...` каждые 10 с и
последние строки `file:`/`dsound:`: по ним видно, на каком объекте стоит гость. Если save/load не
работает — последние `files: save ...` покажут, на какой операции игра остановилась.

## 7. Если не стартовало

- **Чёрный экран, лог пуст** — NRO не запустился или hbmenu в applet-режиме. Смотрите
  `boot.txt`: если в нём нет даже `main`, NRO не стартовал. Проверьте title takeover и что
  NRO — именно 34 537 469 Б (не обрезан FTP).
- **`vk: vkCreateInstance failed`** — NVK не инициализировался; нужны `boot.txt` и полный лог.
- **`vk: NVK exposed no physical device`** — nvdrv/nvInitialize; туда же `boot.txt`.
- **`memory: ... failed` / `guest space NOT reserved`** — не хватило памяти (applet-режим) или
  ядро Atmosphere не дало alias-регион; лог покажет.
- **`CRASH: exception ...`** — в `crash.txt` есть `pc elf +...`, `lr`, `far` и стек гостя.

Ничего вне `sdmc:/switch/scarfacenx/` NRO не пишет; сейвы — в `hdd/`.
