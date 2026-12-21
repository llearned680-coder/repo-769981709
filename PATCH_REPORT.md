# SSS performance patch — отчёт

- Источник: GitHub: llearned680-coder/repo-769981709@mod-1069486175
- Профиль: **Сбалансированный** (1)
- Применено: 10, уже было: 0, не найдено якорей: 0, пропущено: 0

## Изменённые файлы
- `gamedata/configs/text/eng/ssfx_ui_strings_mcm.xml` — strings-eng:applied
- `gamedata/configs/text/rus/ssfx_ui_strings_mcm.xml` — strings-rus:applied
- `gamedata/scripts/ssfx_001_mcm.script` — mcm-hook:applied
- `gamedata/scripts/ssfx_rain_footsteps.script` — footsteps-tweaks:applied
- `gamedata/scripts/ssfx_rain_hud_raindrops.script` — raindrops-throttle:applied
- `gamedata/scripts/ssfx_weapons_dof.script` — dof-dedupe:applied
- `gamedata/shaders/r3/screenspace_debanding.h` — deband-oob:applied
- `gamedata/shaders/r3/settings_screenspace_DEBAND.h` — deband-quality:applied
- `gamedata/shaders/r3/settings_screenspace_SSR.h` — ssr-cheap-sky:applied
- `gamedata/scripts/ssfx_perf.script` — **НОВЫЙ**: новый файл профилей производительности

## Патчи
### Хук профилей в ssfx_get_setting()  `mcm-hook`
- Цель: scripts/ssfx_001_mcm.script
- Влияние: high, риск: low
- Каждое значение настроек SSS теперь проходит через ssfx_perf.apply(): тяжёлые значения ограничиваются выбранным профилем, даже если в mcm.ltx уже сохранены максимальные.

### Новый файл scripts/ssfx_perf.script  `perf-script`
- Цель: scripts/ssfx_perf.script (НОВЫЙ файл)
- Влияние: high, риск: none
- Таблицы «потолков» качества для трёх профилей + параметры wet-surfaces. Создаётся автоматически.

### MCM-строки профиля (eng)  `strings-eng`
- Цель: configs/text/eng/ssfx_ui_strings_mcm.xml
- Влияние: low, риск: none
- Названия и описание выпадающего списка «Performance profile» в меню MCM → SSS Settings → General.

### MCM-строки профиля (rus, cp1251)  `strings-rus`
- Цель: configs/text/rus/ssfx_ui_strings_mcm.xml (cp1251)
- Влияние: low, риск: none
- То же для русской локализации. Кодировка файла (cp1251) сохраняется побайтово.

### HUD-капли: убрать per-frame console.execute и GC-мусор  `raindrops-throttle`
- Цель: scripts/ssfx_rain_hud_raindrops.script
- Влияние: medium, риск: low
- actor_on_update выполнял get_console():execute(...) КАЖДЫЙ кадр во время дождя и пока капли высыхают, склеивая 4 float'а в строку. Теперь команда уходит только при реальном изменении, не чаще ~30 Гц, через string.format.

### DOF оружия: не спамить консоль одинаковыми значениями  `dof-dedupe`
- Цель: scripts/ssfx_weapons_dof.script
- Влияние: low, риск: low
- ssfx_set_dof() вызывался на каждый тик плавного перехода (ssfx_change_blur) и всегда строил/выполнял строку. Теперь значения кэшируются, повтор пропускается; строка строится через string.format.

### Шаги по лужам: единоразовая загрузка звуков, дешёвый random  `footsteps-tweaks`
- Цель: scripts/ssfx_rain_footsteps.script
- Влияние: low, риск: low
- on_game_load создавал 14 sound_object при КАЖДОЙ загрузке сейва (и они копились до GC). Теперь создаются один раз. math.random(0.0, x*100)/100 заменён на math.random()*x, переменная variation стала локальной.

### Дебандинг: выход за границу массива (5-й tap)  `deband-oob`
- Цель: shaders/r3/screenspace_debanding.h
- Влияние: medium, риск: low
- Цикл `taps <= 4` по массиву из 4 элементов делает 5 выборок текстуры на итерацию (пятая — чтение за границей массива, UB), а среднее делится на 4. Исправлено на `< 4`: −20% текстурных выборок в проходе дебандинга и корректное среднее.

### Дебандинг: меньше итераций (G_DEBANDING_QUALITY)  `deband-quality`
- Цель: shaders/r3/settings_screenspace_DEBAND.h
- Влияние: medium, риск: low
- Balanced/Perf: 3 → 2 итерации, Potato: 1 итерация. Полноэкранный проход, стоимость ∝ числу итераций.

### SSR: включить G_SSR_CHEAP_SKYBOX  `ssr-cheap-sky`
- Цель: shaders/r3/settings_screenspace_SSR.h
- Влияние: medium, риск: low
- Для отражённого неба вместо SSFX_calc_sky (полный расчёт неба) используется SSFX_calc_env (выборка из env-кубмапы). Автор мода сам оставил этот define закомментированным «для производительности».
