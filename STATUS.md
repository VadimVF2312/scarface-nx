# STATUS — scarface-nx

Обновлено: 2026-12-16. Статус отражает только проверенные факты; «код есть» ≠ «работает».

## Матрица компонентов

| Компонент | Статус | Доказательство |
|---|---|---|
| Разбор XBE (Phase 0) | ✅ готово | `PORTING.md` §1: XDK 5849, entry `0x234AD5`, `.text` 3 244 156 Б, 125 импортов ядра, SHA-1 совпал |
| Рекомпиляция кода | ✅ готово | 26 151 функция, 1 103 500 инструкций, 328 jump tables, 64 партиции; `generated/game` |
| Компиляция всех партиций | ✅ готово | devkitA64 GCC 15.2.0 (container `devkitpro/devkita64:latest`): все 64 `x86_recomp.*.cpp` собираются (лог ninja) |
| Runtime: память | ✅ код есть | `switch_memory.cpp`: 4 ГиБ VA, ASLR, 2 МиБ коммиты, code-memory alias |
| Runtime: потоки/fibers | ✅ код есть | `cpu/fibers.cpp`, `fiber_switch_arm64.S`, стеки 16 МиБ; собрано |
| Runtime: файлы/диск | ✅ код есть | `switch_compat.h` + `pread`, HDD → `sdmc:/switch/scarfacenx/hdd`; собрано |
| PC headless boot | 🟡 частично | WSL-лог `~/sf_run/logs/scarface.log`: 1801 кадр, 1797 draw, dsound init. Визуального подтверждения титула/меню/уровня нет |
| Switch platform layer | ✅ код есть | `port/switch/*` компилируется, NRO линкуется |
| NRO (headless) | ✅ собран | `build/switch/scarfacenx.nro`, 17 406 149 Б, `NRO0` на offset 16 |
| NVK (mesa-switch) | ✅ собран | WSL-сборка Mesa 26.2.1 (`vulkan-drivers=nouveau`, `platforms=switch`): `libvulkan.a` 93 848 294 Б в `~/work/mesa-switch/mesa-linux-install/opt/devkitpro/portlibs/switch/lib` |
| Vulkan-слой NRO | ✅ слинкован | `build/switch-vk/scarfacenx.nro` 34 516 989 Б, SHA-1 `92D9C29A…` (icon + settings + save-fix): заголовок libnx (`HOMEBREW` + `NRO0` на offset 16), `ASET`/icon/NACP на месте, встроенная иконка 16 325 Б совпадает с `port/switch/scarfacenx_icon.jpg`; ELF DYN AArch64, 51 920 536 Б, **0 undefined symbols**; `vkCreateInstance`/`vkCreateViSurfaceNN`/`vkCmdBlitImage`, `GlslangToSpv`, `switch_vk::CompileGlslToSpv`, `nwindowQueueBuffer` присутствуют |
| Иконка и имя NRO | ✅ встроены | `port/switch/scarfacenx_icon.jpg` — 256×256 JPEG, обложка с надписью `SCARFACE THE WORLD IS YOURS`; передаётся через `nx_create_nro(... ICON ...)`. NACP: `Scarface: The World Is Yours`; в hbmenu иконка будет над именем |
| settings.toml (Switch) | ✅ код есть, на консоли не проверено | `port/switch/settings.toml` встроен в NRO и создаётся при первом запуске в `sdmc:/switch/scarfacenx/settings.toml`; копия `game/settings.toml` имеет приоритет. Ключи: `output_width/height`, `render_scale`, `experimental_60fps`, `skip_intro`, `all_cheats_unlocked`, `aniso`. `output_*` применяется через `nwindowSetDimensions`, `render_scale` — через `app::RenderScale()` |
| glslang для Switch | ✅ собран | `third_party/glslang/lib/libglslang.a` 7.1 МБ, `GlslangToSpv`/`TShader::parse` присутствуют |
| Видео на Switch | ✅ первый кадр в логе | Третий запуск (`scarface_003.log`): `vk: first frame presented (720x480 -> 1280x720)` в 1,533 с; glslang скомпилировал vert/frag (461/15 мс). NVK: `NVIDIA Tegra X1 (GM20B) (NVK GM20B), Vulkan 1.3.354`, swapchain 1280×720 FIFO. Визуально кадр ещё не подтверждён (пользователь не прислал скриншот) |
| Режим запуска | ✅ title takeover | Лог: `applet: type 0 (application/title takeover)`, память процесса 3189 MiB total / 3185 MiB used — не Album |
| 1280×720 / 16:9 | 🟡 blit 720×480 → 1280×720 в логе | Swapchain 1280×720, 3 images, FIFO; гость создал backbuffer **720×480** (480p anamorphic), первый кадр отдан blit'ом в 1280×720. Визуальная проверка 16:9/HUD ещё не сделана |
| Гамма/яркость | 🟡 не применяется | `D3DDevice_SetGammaRamp` → backend, но Switch-контекст не создаёт `gamma_image` (Android применял LUT шейдером композитора); blit без гаммы |
| Звук 48 кГц stereo | ✅ audout запущен, слышимость не проверена | Третий запуск: `audio: audout device 48000 Hz 2 ch format 2 state 1`, `audout started`, `feeder thread running`, `initial 4 buffers queued`; звук на слух ещё не подтверждён |
| Управление Switch | 🟡 код есть | `switch_input.cpp`: позиционное A/B, X/Y, ZL/ZR, −/+; на устройстве не проверено |
| Save/load | 🟡 исправлено, ждёт Switch | Причина пустого 3-го блока: 64-КиБ `_IOFBF` и кэш размера. В `files.cpp` — `_IONBF`, seek перед каждым transfer, `fflush` после записи, размер открытого файла через `fseek(SEEK_END)`; логи `files: save ...`. На ПК пользователь подтвердил («всё отлично»); на Switch не проверено |
| PC-лаунчер | ✅ | `launcher=true` в `settings.toml`; вкладка Display: режим/разрешение/render scale/AA/FPS/V-Sync; скриншот `out\build\release\launcher-shot.png` (1140×900); пользователь подтвердил смену разрешения |
| PC-сборка (D3D12) | ✅ | `out\build\release\Scarface.exe` 5 758 976 Б (`CA84B9EF…`), `Scarface.dll` 15 205 888 Б (`88E7030D…`); пользователь прошёл меню/туториал |
| Производительность | ❌ не измерена | нет frame time/p95/памяти с консоли |
| Документация | ✅ | этот файл, `PORTING.md`, `WORKLOG.md`, `HANDOFF.md`, `TESTING.md` |
| Диагностика первого запуска | ✅ подготовлена | На Switch `logx::kVerbose` включён всегда (release-сборка иначе писала только Report/Error): в `scarface_NNN.log` попадают `boot:`, `memory:`, `files:`, `vk:`. `boot.txt` отмечает `vk init/instance/physical device/device/swapchain/sync/ready`, `guest boot`, `game booted`, `applet loop`; `Fatal` показывает фактический путь лога |
| SD-набор для теста | ✅ | `TESTING.md` + `scripts/check_sd_layout.ps1`: раскладка `sdmc:/switch/scarfacenx/{game,hdd,logs,cache}`, title takeover, read-only проверка NRO/43 файлов/SHA-1 (проверена на фиктивной раскладке) |
| Чистый клон/CI | ❌ | нет git-репозитория в рабочем дереве, сборка не воспроизведена на чистой машине |

## Ворота (по промпту)

| Gate | Статус |
|---|---|
| Phase 0 — recon | ✅ пройден |
| Phase 1 — PC null GPU до геймплея, 0 незарегистрированных вызовов | 🟡 boot и 1801 кадр есть; геймплей/меню визуально не подтверждены, ABI-check не зафиксирован |
| Phase 2 — первые кадры на PC, дифф с xemu | ❌ не начат |
| Phase 3 — Switch layer, NRO, Eden null GPU и картинка | 🟡 игра живёт, но рендер пустой | Пятый запуск (`scarface_005`, NRO `624468CE…`): title takeover, первый кадр, NVK, glslang, audout и 83+ с без падения. Гвард поймал настоящую причину прежнего `bad_alloc`: гость передал в `IDirectSound_DownloadEffectsImage` размер `0xFFFFFFFF`. После отказа игра живёт, heap стабилен (arena 418 МиБ, free 14 МиБ), но `draws/f=0` и `rp/f=0` — гость отдаёт пустые кадры. После 3,4 с нет ни одного `open`; в логе `missing D:\scriptc\state\*.cso` и `missing D:\art\movies\*.bik`. Новый NRO (`92D9C29A…`, icon+settings+save-fix) берёт размер эффект-образа из заголовка при `-1`, логирует размеры/чтения `dspimage.bin`/`cement.rcf`/`movies.rcf` и дампит состояние гостевых потоков каждые 10 с |
| Phase 4 — играбельный билд на консоли | ❌ нет доступа к консоли |
| Phase 5 — качество (HUD, FMV, эффекты) | ❌ не начат |
| Phase 6 — оптимизация | ❌ не начат |
| Phase 7 — релиз | ❌ не начат; публикация запрещена без разрешения |

## Блокеры

1. **Пустой рендер после старта** (пятый запуск): игра живёт 83+ с, гость почти простаивает
   (`guest wait ~1,5 мс/кадр`), но `vk_perf` показывает `draws/f=0 rp/f=0` — приходят только пустые
   command buffers. После 3,4 с нет ни одного `open`; перед этим `missing D:\scriptc\state\startup.cso`,
   `ingame.cso`, `shutdown.cso`, `scriptload.cso` и `missing D:\art\movies\{dvd,radical_51,sierra,dolby_51,thx_51}.bik`.
   Причина не установлена: подозреваются незавершённая загрузка/ожидание события или путь вступительных
   роликов (Bink + `movies.rcf`). Новый NRO (`92D9C29A…`, icon+settings+save-fix) каждые 10 с печатает
   `thread X: last <export> ... <wait object>` и логирует размер/чтения `dspimage.bin`, `cement.rcf`,
   `movies.rcf`.
2. **`std::bad_alloc` в DSound** (четвёртый запуск): причина найдена пятым запуском — гость передал
   размер `0xFFFFFFFF` в `IDirectSound_DownloadEffectsImage`. Гвард вернул `DSERR_INVALIDPARAM`, и
   падение исчезло; теперь при `-1`/`0`/`>16 МиБ` размер берётся из заголовка образа (как делает
   upstream), куски за пределами закоммиченной памяти отбрасываются.
3. **Пользователь проверяет на Switch** новый NRO (`92D9C29A…`, icon+settings+save-fix): нужны `logs/scarface_*.log`,
   `logs/terminate.txt`, `logs/crash.txt` (если будет), `boot.txt`, скриншоты и результат save/load
   (создать профиль → сохранить → перезапустить NRO → загрузить). Важны строки
   `thread X: last ...` (кто чего ждёт), `file: ... query/read` (доходят ли чтения RCF и образ DSP),
   `files: save ...` (open/read/write/query) и `dsound: effects image ...` (сколько эффектов). Первый
   кадр в логе есть, визуально и на слух ещё не подтверждён; на Switch save/load не проверен.
4. **Первый кадр/WSI визуально не подтверждены** — лог говорит `first frame presented`, но экран/скриншот
   пользователь ещё не присылал; blit 720×480 → 1280×720 и отсутствие растяжения HUD надо увидеть.
   Пятый запуск дал чёрный экран (`draws/f=0`), т.е. картинки на экране пока нет.
5. **WSL 7 ГиБ RAM** — Mesa собирается с `-j4`, это медленно, но не блокирует.
6. **Лицензии** — у `scarface-recomp`/`littlerecomp` нет явной LICENSE; публиковать нельзя без разрешения.
