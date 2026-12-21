# Stutter-fix: отчёт о применённых патчах

Дата: 2026-12-21T23:22:25.050Z

## Симптом
Микро-рывки картинки каждые 2–3 кадра при FPS 90–100+, без просадки счётчика кадров (признак GC/аллокационного шума и тяжёлых per-frame колбэков).

## Файлы
### gamedata/scripts/actor_effects.script (изменён)
- [applied] **Туман дыхания в шлеме: 40 SetWndRect + 40 Frect() каждый кадр** (critical)
  - Проблема: Update_Fog() вызывается каждый кадр. Когда шлем без пара — HUD_fog(false) всё равно обходит 4×10 UI-окон, создавая новый Frect() и вызывая SetWndRect для каждого (40 userdata-аллокаций + 40 вызовов в движок за кадр). С включённым паром цикл тот же, плюс таблица rect и 2× device() на каждый кадр.
  - Решение: Один раз прячем все окна, дальше отслеживаем только 1–2 реально видимых. Frect-объекты переиспользуются, размер rect кэшируется на 1 с. Раз в 10 с делается страховочная ресинхронизация (на случай пересоздания HUD).
  - Эффект: −80 вызовов/аллокаций в кадр → заметно меньше GC-пиков
- [applied] **Анимации смены предмета и cam_dist: ini-чтение и bone_position каждый кадр** (high)
  - Проблема: Update_ItemSwap() каждый кадр читает ini_sys:r_string(section,'class') для оружия в руках; actor_on_update каждый кадр вызывает actor:bone_position('bip01_head') + device().cam_pos (2 userdata) для cam_dist.
  - Решение: class оружия кэшируется по секции (с безопасным r_string_ex), cam_dist обновляется раз в 100 мс (нужен только для громкости дыхания/маски).
  - Эффект: −3 вызова в движок и −3 аллокации в кадр

### gamedata/scripts/bind_campfire.script (изменён)
- [applied] **Костры: level.get_target_obj() + обход всех костров каждый кадр** (medium)
  - Проблема: actor_on_update каждый кадр: db.actor:position(), level.get_target_obj() (трассировка прицела), position/distance для каждого костра на карте.
  - Решение: Подсказка-туториал проверяется 5 раз в секунду (200 мс).
  - Эффект: −80% вызовов трассировки и аллокаций vector

### gamedata/scripts/gameplay_silent_kills.script (изменён)
- [applied] **Silent kills: npc:see(actor) для каждого NPC, даже когда трупов-жертв нет** (medium)
  - Проблема: npc_on_update на каждом апдейте каждого NPC: ui_options.get(), npc:alive(), npc:see(db.actor) — и только потом обход M.victims (обычно пустой).
  - Решение: Если жертв нет — выходим до дорогих вызовов.
  - Эффект: −3 вызова в движок на NPC за апдейт

### gamedata/scripts/item_weapon.script (изменён)
- [applied] **Перегрев оружия: распаковка net-пакета КАЖДЫЙ кадр** (critical)
  - Проблема: update_overheat() вызывается из actor_on_update на каждом кадре, пока в руках любое оружие. Внутри: alife_object() + utils_stpk.get_weapon_data() → STATE_Write в пакет и разбор 4 секций в новую таблицу (десятки полей, десятки аллокаций), плюс чтение RPM из ltx и 3 чтения ini на каждый кадр при перегреве. Это даёт тонны мусора → шаги Lua GC попадают на каждый 2–3 кадр → микро-рывки при высоком FPS. Дополнительно: при отсутствии fire_point в ltx в string_to_vector передаётся userdata VEC_ZERO → ошибка Lua каждый кадр (спам лога + callstack).
  - Решение: Состояние стрельбы берётся из wpn:get_state() (движок, 0 аллокаций, точнее серверного пакета). RPM, проверка «нож/топор» и точка дыма кэшируются по секции. VEC_ZERO больше не передаётся в string_to_vector.
  - Эффект: ≈ −95% аллокаций и CPU этого колбэка; устраняет основной источник GC-мусора при оружии в руках

### gamedata/scripts/logic_enforcer.script (изменён)
- [applied] **Logic enforcer: аллокация таблиц + alife() + object_by_id каждый кадр** (medium)
  - Проблема: actor_on_update каждый кадр создаёт таблицу to_remove, зовёт alife(), и для каждого ID в очереди — level.object_by_id и sim:object. Записи оффлайновых NPC не удаляются, пока жив серверный объект, поэтому очередь только растёт.
  - Решение: Ранний выход при пустой очереди + троттлинг 250 мс; to_remove создаётся только когда нужно.
  - Эффект: в 99% кадров функция завершается на первой строке

### gamedata/scripts/sound_ambient.script (изменён)
- [applied] **Окружающий звук: 8+ вызовов xr_sound на каждый кадр** (medium)
  - Проблема: actor_on_update каждый кадр: level.rain_factor(), get_rain_volume(), weather.get_value_numric(), 4× play_sound_looped + 4× set_volume_sound_looped (ветер) и ещё 2+2 (дождь в шлеме).
  - Решение: Обновление громкостей раз в 100 мс — на слух неотличимо, ветер/дождь меняются плавно.
  - Эффект: −90% вызовов звукового API

### gamedata/scripts/txr_mines.script (изменён)
- [applied] **Мины: каждый NPC/мутант × каждая мина × level.object_by_id на каждом апдейте** (high)
  - Проблема: generic_on_update подписан на npc_on_update и monster_on_update: для КАЖДОГО онлайн-NPC на КАЖДОМ апдейте вызывает npc:position() и tss() (game.get_game_time():diffSec(level.get_start_time()) = 2 userdata), а затем для каждой мины делает level.object_by_id ещё до проверок. Даже когда ни одной мины нет. manage_timer_explosives() тоже каждый кадр.
  - Решение: Ранний выход при пустом _mines, дешёвые проверки (active/mode/exp_time) идут ДО level.object_by_id, tss() кэшируется на 1 мс, таймерные мины проверяются раз в 250 мс.
  - Эффект: в обычной игре (мин нет) стоимость → ≈ 0; с минами — O(1) аллокаций вместо O(NPC)

### gamedata/scripts/ui_pda_radio_tab.script (изменён)
- [applied] **PDA-радио: stop()/volume звуков и level.name() каждый кадр** (medium)
  - Проблема: actor_on_update всегда активен: даже при выключенном радио каждый кадр зовёт :stop() у 4 звуковых объектов, выставляет .volume у 4, проверяет :playing() по всем каналам и вызывает level.name() (строка) для indoor_lvls.
  - Решение: Логика радио выполняется 10 раз в секунду (100 мс) — достаточно для плавной смены громкости.
  - Эффект: −90% вызовов в звуковой движок вне PDA

### gamedata/scripts/xr_weapon_jam.script (изменён)
- [applied] **Заклинивание оружия NPC: best_enemy() раньше проверки оружия** (low)
  - Проблема: На каждом апдейте каждого NPC вызывается npc:best_enemy() (обход памяти врагов), хотя у большинства NPC нет оружия в руках/нет боя.
  - Решение: Сначала дешёвые проверки (active_item/IsWeapon), best_enemy() — последним. Логика не меняется.
  - Эффект: −1 тяжёлый вызов на NPC за апдейт

### gamedata/scripts/xrfix_vec_guard.script (изменён)
- [applied] **VEC_ZERO-guard вызывается для каждого NPC на каждом апдейте** (low)
  - Проблема: guard() зарегистрирован на npc_on_update — десятки/сотни вызовов в кадр, хотя достаточно одной проверки за миллисекунду.
  - Решение: Проверка выполняется не чаще одного раза на значение time_global().
  - Эффект: −N вызовов Lua на кадр (N = число онлайн NPC)

## Включённые патчи
- weapon-overheat-packet
- fx-breathing-fog
- fx-itemswap-camdist
- mines-npc-scan
- sound-ambient-throttle
- pda-radio-throttle
- campfire-tutorial-throttle
- logic-enforcer-throttle
- vec-guard-throttle
- silent-kills-early-out
- weapon-jam-order

## Установка
Скопируйте папку `gamedata` из архива поверх `gamedata` игры/мода (с заменой файлов). Патч `engine-gc-pause` (если включён) требует пересборки движка.