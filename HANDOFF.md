# HANDOFF

## Состояние дерева

- Репозиторий: **нет** (`C:\Users\defja\Desktop\ScarfaceXbox\scarface-switch` не git). Ветки/HEAD нет,
  коммитов нет. Публикация и push не выполнялись.
- Незакоммиченные (фактически все) ключевые файлы:
  - `port/switch/*` — платформенный слой, Vulkan-контекст, glslang, ADPF-заглушки;
  - `sdk/runtime/cpu/x86_ops.h`, `cpu/fibers.cpp`, `kernel/threads.cpp`, `kernel/memory.cpp`,
    `kernel/boot.cpp`, `core/log.{h,cpp}` — патчи под Switch;
  - `port/android/vk_shaders.cpp`, `port/android/vk_backend.cpp`, `port/android/vk_context.h` —
    `__SWITCH__`-ветки и общие шимы;
  - `port/switch/CMakeLists.txt` — сборка NRO, `SCARFACE_SWITCH_VULKAN`, SDK `third_party/nvk`,
    встроенная иконка и `settings.toml` (`settings_default.h.in`);
  - `port/switch/settings.toml` — встроенные defaults; `port/switch/scarfacenx_icon.jpg` — иконка 256×256;
  - `Scarface/settings.toml` — копия настроек рядом с `default.xbe` (копируется в `game/`);
  - `third_party/glslang` — собранные `libglslang.a` и заголовки;
  - `third_party/nvk/include` + `third_party/nvk/lib/libvulkan.a` — NVK (Mesa 26.2.1), loaderless;
  - `scripts/wsl_*.sh`, `scripts/wsl_*.py`, `scripts/win_fetch_mesa_crates.ps1` — сборка Mesa/NVK
    и докачка крейтов через Windows;
  - `PORTING.md`, `STATUS.md`, `WORKLOG.md`, `HANDOFF.md`, `TESTING.md`;
  - `scripts/check_sd_layout.ps1` — read-only проверка SD (NRO, 43 файла игры, SHA-1 XBE, место).
- Игровые данные и `generated/game` не коммитить и не публиковать.

## Проверенные факты

- `build/switch/scarfacenx.nro` собирается: 17 406 149 байт, `NRO0` на offset 16.
- `build/switch-vk/scarfacenx.nro` собирается (NVK): 34 516 989 байт, SHA-1 `92D9C29A…`
  (icon + settings + save-fix). Структура по `libnx/nro.h`: `HOMEBREW` + `NRO0` на offset 16, следом
  `ASET` с icon 16 325 Б (SHA-1 совпадает с `port/switch/scarfacenx_icon.jpg`) и NACP 16 384 Б с именем
  «Scarface: The World Is Yours». ELF `build/switch-vk/scarfacenx.elf` — DYN/AArch64, 51 920 536 байт,
  **0 undefined symbols**; в ELF есть `vkCreateInstance`, `vkCreateViSurfaceNN`,
  `vkCmdBlitImage`, `glslang::GlslangToSpv`, `switch_vk::CompileGlslToSpv`, `nwindowQueueBuffer`.
- **save-fix** (`files.cpp`): убран 64-КиБ `_IOFBF`, стоит `_IONBF`; каждый transfer делает seek, запись —
  `fflush`, размер открытого файла читается через `fseek(SEEK_END)` (иначе вторая ручка не видит роста
  файла, и последний блок `save.dat` остаётся нулевым). Логи: `files: save open/read/write/query/seek`.
  Windows-сборка: `Scarface.exe` 5 758 976 Б (`CA84B9EF…`), `Scarface.dll` 15 205 888 Б (`88E7030D…`);
  `settings.toml`: `launcher=true`; пользователь подтвердил лаунчер и игру.
- `third_party/nvk/lib/libvulkan.a` — 93 848 294 байта, собран из mesa-switch (Mesa 26.2.1) в WSL.
- Headless-прогон upstream в WSL: 1801 кадр, 1797 draw, dsound init (`~/sf_run/logs/scarface.log`);
  в логе backend инициализирован гостем на **720×480** — 480p anamorphic при `VideoFlags`=widescreen|480p.
- NVK WSI (mesa-switch) сверен по коду: acquire отдаёт NvMultiFence через `vkAcquireNextImageKHR`
  (наш `g_image_available`), present импортирует throttle-fence только после `g_render_done`;
  `supportedUsageFlags` включает TRANSFER_DST и COLOR_ATTACHMENT; extent задаёт сам WSI через
  `nwindowSetDimensions`. Поток acquire→blit→present статически корректен.
- **Первый запуск на Switch** (`scarface_001.log`): NVK создал instance/device/swapchain 1280×720 FIFO,
  гость зарезервировал 4 ГиБ VA, 0 missing imports, D3D 720×480 и `vk_backend` инициализированы;
  открыты `cement/movies/sound1..32/char_snd1..4`, `snd_tony.rcf` на диске отсутствует. Лог обрывается
  на 2,406 с строкой `audio: audout unavailable (0xD401)`, кадров/Present в нём нет.
- **Второй запуск** (`scarface_002.log` + `boot.txt`): подтверждён title takeover (`applet: type 0`,
  3189 MiB total / 3185 MiB used). Лог обрывается на 2,260 с посреди строки `thread 20`; heartbeat,
  `vk_perf`, `first frame presented` и `CRASH` в нём нет. `boot.txt` содержит 4 запуска, все дошли до
  `applet loop`, ни один не дошёл до `exit`. XDVDFS-образ содержит ровно 42 файла, `snd_tony.rcf`
  среди них нет — отсутствие файла не ошибка копирования; 43-й файл в `Scarface` — добавленный
  `settings.toml`.
- **Третий запуск** (`scarface_003.log`, `boot[2].txt`, crash report 01797371528): **первый кадр
  представлен** (`vk: first frame presented (720x480 -> 1280x720)` в 1,533 с); glslang скомпилировал
  vert/frag (461/15 мс); `audout started 48000 Hz 2 ch format 2`, фидер и 4 буфера запущены. После
  `open D:\img\dspimage.bin` (2,566 с) — `User Break` 2345-0008. Стек гостевого потока 20:
  `IDirectSound_DownloadEffectsImage` (guest `0x35EC5B`) → `RtlLeaveCriticalSection` (ordinal 294) →
  `operator new`/`__cxa_throw` → `terminate`/`abort`. Вход в игру/меню не дошёл.
- **Четвёртый запуск** (`scarface_004.log` + `terminate.txt` + `boot.txt`, NRO `CD33FF11…`): title takeover,
  в логе снова `audout started`, фидер и 4 буфера; на 2,528 с после `open D:\img\dspimage.bin` —
  `std::bad_alloc`; `terminate.txt`: arena 418 357 248 (399 МиБ), fordblks 13 606 112, ordblks 2890,
  hblkhd 0, heap 0x5121d1a000..0x51e6c00000 (3,08 ГиБ). Строки `dsound: effects image` в логе нет —
  исключение до `EffectsDesc` (гостевой размер образа или `RtlLeaveCriticalSection`/`FromPointer`).
- **Пятый запуск** (`scarface_005.log`, скриншот; NRO `624468CE…`): 83+ с без падения. Гвард поймал
  настоящую причину `bad_alloc`: гость передал в `IDirectSound_DownloadEffectsImage` размер `0xFFFFFFFF`.
  После отказа игра живёт, heap стабилен (arena 418 МиБ, free 14 МиБ, `sbrk` 0x2EC7A05000 при end
  0x2F72600000), но рендер пустой: `vk_perf` даёт `draws/f=0 rp/f=0`, только пустые command buffers.
  После 3,4 с нет ни одного `open`; перед этим `missing D:\scriptc\state\*.cso` и
  `missing D:\art\movies\*.bik`. Скриншот — чёрный экран.
- **NRO `render-diag`** (SHA-1 `426A56D2…`, 34 511 045 Б): `IDirectSound_DownloadEffectsImage` при
  размере `-1`/`0`/`>16 МиБ` вычисляет длину образа по его заголовку и закоммиченной памяти (как upstream
  делает без размера), поэтому эффект-образ больше не отвергается. Логируются запросы размера и чтения
  `dspimage.bin`, `cement.rcf`, `movies.rcf` (`file: ... query class ...`, `file: ... read off ...`);
  каждые 10 с `kernel::DumpThreads()` печатает `thread X: last <export> ... <wait object>` — видно, какой
  поток чего ждёт. `NtQueryInformationFile` дополнительно отвечает на классы 6, 8, 19, 20.
- **NRO `save-fix`** (SHA-1 `3C424137…`, 34 511 045 Б): тот же `files.cpp`, что в Windows-сборке
  (save.dat без 64-КиБ буфера, seek/flush, живой размер), плюс прежняя render-diag диагностика.
  На консоли ещё не запускался.
- **NRO `icon-settings`** (SHA-1 `92D9C29A…`, 34 516 989 Б): save-fix + встроенная иконка 16 325 Б
  (обложка с надписью `SCARFACE THE WORLD IS YOURS`, SHA-1 совпадает с `port/switch/scarfacenx_icon.jpg`)
  + `settings.toml` (встроенный default; на Switch используется только `sdmc:/switch/scarfacenx/settings.toml`). NACP: `Scarface: The World Is Yours`.
  На консоли ещё не запускался.
- Все 64 партиции генерированного кода компилируются devkitA64 GCC 15.2.0 (container `devkitpro/devkita64:latest`).
- Vulkan-слой (`switch_vk_context.cpp`, `switch_glslang.cpp`, `vk_backend.cpp`, `vk_shaders.cpp`,
  `vk_upscaler.cpp`, `vk_tex_neon.cpp`, `switch_adpf.cpp`) компилируется и линкуется.

## Следующие шаги

1. **Пользователь запускает новый NRO** (`SHA-1 92D9C29A…`, icon + settings + save-fix): в нём HLE DSP при размере `-1` берёт
   длину из заголовка образа, каждые 10 с печатается состояние гостевых потоков
   (`thread X: last <export> ... <wait object>`), а файловый слой пишет `files: save ...`. Нужны
   `logs/scarface_*.log`, `logs/terminate.txt`, `logs/crash.txt` (если будет), `boot.txt`, скриншоты
   и результат save/load (создать профиль → сохранить → перезапустить → загрузить). Критерии: картинка
   появилась (меню/ролик), звук слышен, в логе есть `dsound: effects image ... N effects`, читаются
   `cement.rcf`/`movies.rcf`, а `save.dat` переживает перезапуск.
2. **По строкам `thread X: last ...`**: если поток ждёт событие/семафор на `NtWaitForSingleObject` /
   `KeWaitForSingleObject`, найти, кто должен его сигналить; если ждёт `file`/`NtReadFile`, смотреть
   `file: ... read` — доходят ли чтения RCF и `dspimage.bin`; если `sleeping`, значит игра просто в
   цикле ожидания. Если у всех `last NtWaitForSingleObject` на один объект — искать неслучившийся
   `SetEvent` (вероятно, незавершённая загрузка/ролик).
3. Если кадр/звук подтверждены — ввод и 16:9/HUD сверить с xemu; затем 30-минутный soak,
   frame time/p95, память ≤ 3 ГБ.

Если на Switch старый профиль из предыдущего NRO выдаёт ошибку — удалить `sdmc:/switch/scarfacenx/hdd`
(там только сейвы) и создать профиль заново: прежняя сборка могла записать неполный `save.dat`.

## Команды возобновления

```powershell
# NRO (headless), Windows
& 'C:\devkitPro\msys2\usr\bin\bash.exe' -lc "export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:/usr/bin:/bin; cd /c/Users/defja/Desktop/ScarfaceXbox/scarface-switch/build/switch && cmake . && ninja -j 10"

# NVK (WSL): Mesa 26.2.1 -> ~/work/mesa-switch/mesa-linux-install/.../lib/libvulkan.a
wsl -d Ubuntu -- bash /mnt/c/Users/defja/Desktop/ScarfaceXbox/scripts/wsl_build_mesa.sh
wsl -d Ubuntu -- bash /mnt/c/Users/defja/Desktop/ScarfaceXbox/scripts/wsl_copy_nvk_sdk.sh

# Vulkan-NRO (Windows)
& 'C:\devkitPro\msys2\usr\bin\bash.exe' -lc "export PATH=/opt/devkitpro/devkitA64/bin:/opt/devkitpro/tools/bin:/usr/bin:/bin; cd /c/Users/defja/Desktop/ScarfaceXbox/scarface-switch && cmake -S port/switch -B build/switch-vk -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release -DSCARFACE_SWITCH_VULKAN=ON && ninja -C build/switch-vk -j 10"

# Проверка NRO
$nro='C:\Users\defja\Desktop\ScarfaceXbox\scarface-switch\build\switch-vk\scarfacenx.nro'
(Get-Item $nro).Length            # 34 516 989
(Get-FileHash $nro -Algorithm SHA1).Hash   # 92D9C29A47A41968EC72B093369C29D12F33A59B
```

## Ограничения

- В среде агента нет эмулятора Switch; пользователь проверяет NRO на своей консоли. Визуальная
  проверка, звук, save/load и производительность на консоли пока не подтверждены (на ПК версия
  подтверждена пользователем).
- Гость рендерит 720×480 (480p anamorphic), вывод — 1280×720; нативный 720p-рендер не включён
  по умолчанию, `render_scale = 1.5` — opt-in и на консоли не проверен.
- Гамма-рампа игры не применяется (Switch-контекст не создаёт `gamma_image`, blit без LUT).
- WSL 7 ГиБ RAM: Mesa собирается с `-j4`.
- Лицензии upstream не указаны явно; публикация запрещена без разрешения.
