# PORTING — Scarface: The World Is Yours (Xbox) → Nintendo Switch

## 1. Источник

| Поле | Значение |
|---|---|
| Игра | Scarface: The World Is Yours (2006, оригинальный Xbox) |
| XBE | `Scarface/default.xbe` |
| SHA-1 XBE | `9367786d1b3bc9b35208a29a7ddca29487af0f5d` (совпал с efm-games/scarface-recomp v1.3.2) |
| Title ID | `0x5655003F` |
| XDK | **5849** (XAPILIB, XBOXKRNL, LIBCMT, D3D8, D3DX8, XGRAPHC, DSOUND — все 1.0.5849) |
| База образа | `0x00010000`, размер образа `0x4D3600` (5 060 096 байт) |
| Размер заголовков | `0x0DE4`, 28 секций |
| Entry point | `0x234AD5` (retail-ключ `0xA8FC57AB`) |
| Kernel thunk | `0x39D240` (retail-ключ `0x5B6D40B6`) |
| Импорты ядра | **125** уникальных ординалов |
| Стек / heap | stack commit `0x10000`, heap reserve `0x100000`, heap commit `0x1000` |

Секции: `.text`, `D3D`, `D3DX`, `XGRPH`, `DSOUND`, `WMADEC`, `BINK*` (12 секций),
`XPP`, `.rdata`, `.data`, `DOLBY`, `BINKDATA`, `$$XTIMAGE`.

`.text` — `0x31847C` = **3 244 156 байт** (3.09 MiB), raw-размер тот же. Это основной объём
перекомпилируемого кода; D3D/DSOUND/BINK — статически слинкованные библиотеки XDK внутри XBE.

## 2. Рекомпиляция

Инструмент: `efm-games/scarface-recomp` v1.3.2 (`xbe_recomp`, upstream littlerecomp v0.6.0-beta).

| Метрика | Значение |
|---|---|
| Функций | 26 151 |
| Инструкций | 1 103 500 |
| Jump tables | 328 |
| Партиций C++ | 64 |
| Объём сгенерированного кода | ~152 МБ (`generated/game`, 64 файла `x86_recomp.*.cpp`) |

Генерированный код линкуется объектной библиотекой в NRO; никаких `.so`/dlopen. Код игры
в репозиторий не коммитится и не публикуется.

## 3. Архитектура runtime

- **Память.** 32-битное гостевое пространство (4 ГиБ VA) с резервированием ASLR и коммитами
  по 2 МиБ (`port/switch/switch_memory.cpp`). На Switch нет `PROT_NONE`-резерваций: физические
  окна либо алиасятся через `svcMapProcessMemory`, либо получают собственную память.
- **Потоки.** Гостевые переключения контекста — кооперативные fiber'ы (`cpu/fibers.cpp`,
  `fiber_switch_arm64.S`); каждый гость получает host-стек 16 МиБ (`kernel/threads.cpp`).
  Render thread — отдельный host thread; audio — pthread с приоритетом `0x2B`.
- **Файлы/диск.** `kernel/disc.cpp` + `kernel/files.cpp`: XBE и файлы распакованного образа
  читаются из `sdmc:/switch/scarfacenx/game`, HDD-путь — `sdmc:/switch/scarfacenx/hdd`.
  newlib не имеет `pread`/`fseeko`/`pthread_setname_np` — добавлен `switch_compat.h`
  (force-include) и реализации в `switch_platform.cpp`.
- **Видео.** Гость вызывает D3D8; runtime HLE (`xdk/d3d8.cpp`) транслирует state и draw-вызовы
  в `gpu::Backend` (`Draw/Clear/Copy/Present`). На Switch backend — `port/android/vk_backend.cpp`
  поверх **NVK** (mesa-switch, Mesa 26.2.1, Vulkan 1.1, loaderless `libvulkan.a` 93,8 МБ), surface
  создаётся `vkCreateViSurfaceNN` на `nwindowGetDefault()`. Готовый кадр публикуется в mailbox-образ
  `vk::Context::BeginPublishSlot/EndPublishSlot`; EndPublishSlot синхронный: `vkDeviceWaitIdle`,
  `vkAcquireNextImageKHR` с `g_image_available` (release-fence композитора ждётся blit-ом), blit
  mailbox→swapchain, submit с `g_render_done`, `vkQueuePresentKHR`. Pipeline/shader-кэши пишутся
  на presents 600/1200/2400… (на Switch нет чистого выхода через `Shutdown`).
  Гость просит у D3D8 **720×480**: это 480p в анаморфном 16:9 (`VideoFlags` = widescreen|480p,
  подтверждено headless-логом), поэтому blit на 1280×720 повторяет растяжение ТВ консоли, а не
  растягивает HUD; нативный 720p-рендер не включён. Гамма-рампу (`D3DDevice_SetGammaRamp`)
  Switch-контекст не применяет: `gamma_image` не создаётся (в Android её применял композитор
  шейдером) — известное ограничение до отдельного gamma-прохода. До создания instance
  выставляются `__nx_nv_transfermem_size = 32 МиБ` (8 МиБ libnx хватает примерно на 4 000 GPU-аллокаций,
  у игры тысячи текстур) и `MESA_SHADER_CACHE_DISABLE=true` (кэши pipeline/shader уже ведутся в `cache/`).
  D3D8LTCG/pushbuffer-путь (`D3DDevice_RunPushBuffer`) присутствует как HLE-заглушка, но
  основной путь игры — обычный D3D8, не pushbuffer-executor.
- **Аудио.** DSOUND HLE (`xdk/dsound.cpp`) микширует 48 кГц stereo float; `audio::StartOutput`
  конвертирует в int16 и кормит libnx `audout` 4 буферами по 1024 фрейма (21.3 мс), с silent
  fallback, если сервис недоступен. Таймаут `audoutWaitPlayFinish` (сон/сворачивание) не
  останавливает поток: микшер продолжает тянуться, воспроизведение возобновляется само.
- **Ввод.** `port/switch/switch_input.cpp`: `PadState`, позиционное соответствие Xbox
  (A↔B, X↔Y), триггеры → ZL/ZR, Back/Start → −/+.
- **Фронтенд.** `switch_main.cpp`: лог в `sdmc:/switch/scarfacenx/logs`, поиск `default.xbe`
  без учёта регистра, запуск `kernel::Boot`, удержание applet'а, `port::KeepClocks(1020)`.

## 4. Платформенный слой Switch

| Файл | Назначение |
|---|---|
| `port/switch/switch_platform.cpp` | libnx init, часы, fatal, wrap `threadCreate/threadClose`, POSIX-пробелы |
| `port/switch/switch_memory.cpp` | 32-битное гостевое VA, ASLR, 2 МиБ коммиты, code-memory alias |
| `port/switch/switch_app.cpp` | `app::` шимы (Settings, Desktop 1280×720, RenderScale 1.0, 16:9) |
| `port/switch/switch_game_info.cpp` | метаданные игры |
| `port/switch/switch_input.cpp` | libnx pad |
| `port/switch/switch_audio.cpp` | audout 48 кГц stereo |
| `port/switch/switch_adpf.cpp` | заглушки Android ADPF |
| `port/switch/switch_vk_context.cpp` | `vk::Context` для NVK: instance/device/swapchain/mailbox |
| `port/switch/switch_glslang.cpp` | GLSL→SPIR-V через glslang (замена shaderc) |

## 5. Риски

| Риск | Уровень | Комментарий |
|---|---|---|
| NVK на Tegra X1: полнота Vulkan 1.1 и WSI | **высокий** | mesa-switch — форк, собранный под Switch; проверяется только сборкой и статическим анализом, консоли нет |
| 26 тыс. функций, 1.1 млн инструкций | средний | Код компилируется всеми 64 партициями; поведение ABI/SEH проверено только headless-прогоном |
| D3D8 HLE vs реальные возможности NV2A | высокий | Эффекты (fog, alpha, шейдеры) не сверены с xemu |
| Аудио без устройства | средний | Реализация есть, но underrun/задержка не измерены |
| Сохранения | средний | HDD-путь есть; файловый слой исправлен (unbuffered, seek/flush, живой размер), на ПК пользователь подтвердил версию; на Switch и 20 циклов save/load не проверены |
| 16:9 / HUD | средний | Выход 1280×720 (docked — композитор), `Widescreen()=true`; гость создаёт **720×480** (480p anamorphic, headless-лог), blit в 16:9 повторяет ТВ консоли — нативный 720p и геометрия HUD не проверены |
| Гамма | низкий | `SetGammaRamp` доходит до backend, но Switch-контекст не создаёт `gamma_image`; яркость/гамма консоли не применяется |
| Лицензии upstream | средний | У scarface-recomp/littlerecomp нет явной LICENSE; публикация требует разрешения |

## 6. Что уже доказано, а что нет

Доказано логами/файлами:

- XBE разобран, SHA-1 совпал, XDK 5849, 125 импортов ядра (см. §1).
- Сгенерировано 26 151 функция, 64 партиции компилируются devkitA64 GCC 15.2.0 (container `devkitpro/devkita64:latest`).
- Headless-NRO собирается: `scarfacenx.nro` 17 406 149 байт, заголовок `NRO0` на смещении 16.
- NVK собран в WSL: `libvulkan.a` 93 848 294 байта (Mesa 26.2.1, `vulkan-drivers=nouveau`,
  `platforms=switch`).
- Vulkan-NRO собран и слинкован: `build/switch-vk/scarfacenx.nro` 34 516 989 байт, SHA-1
  `92D9C29A…`, `NRO0` на смещении 16; ELF — DYN/AArch64, 51 920 536 байт, 0 undefined symbols;
  в ELF присутствуют `vkCreateInstance`, `vkCreateViSurfaceNN`, `vkCmdBlitImage`,
  `glslang::GlslangToSpv`, `switch_vk::CompileGlslToSpv`, `nwindowQueueBuffer`. В NRO входит
  save-fix `files.cpp` (unbuffered/seek/flush/живой размер), иконка 16 325 Б (совпадает с
  `port/switch/scarfacenx_icon.jpg`) и `settings.toml` (встроенный default; хранится только в папке приложения).
- Headless-прогон upstream littlerecomp в WSL: 1801 кадр, 1797 draw-вызовов, dsound инициализирован
  (`~/sf_run/logs/scarface.log`).

Не доказано (нужны консоль/эмулятор и скриншоты):

- видимая картинка на Switch: первый кадр blit'а есть в логе, но экран был чёрным (`draws/f=0`);
- 720p/30, 16:9 без растяжения HUD;
- звук без underrun, save/load на консоли, 30-минутная стабильность;
- производительность (frame time, p95, память ≤ 3 ГБ).
