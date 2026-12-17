ZL Corpse Loot — полноэкранный обыск трупов NPC для S.T.A.L.K.E.R. Anomaly 1.5.x
==========================================================================

УСТАНОВКА
 1. Скопируйте папку gamedata поверх gamedata игры (или положите в mods/ZL_CorpseLoot/gamedata для MO2).
 2. Движок не требует правки: хук CUIActorMenu_OnMode_DeadBodySearch уже есть в предоставленных исходниках xrGame/UIGameSP.cpp.
 3. Необязательно: «жёсткий» хук через вкладку «Патч-студия» (actor_menu_inventory.script / ui_inventory.script).

ФАЙЛЫ
 scripts/zl_corpse_loot.script        — перехват, категории, сбор предметов, utf8->cp1251
 scripts/zl_corpse_dossier.script     — запись смерти NPC, архив дел, ключи и цепочка, награда
 scripts/zl_corpse_loot_gfx.script    — графическое ядро (пулы окон, слои, анимации)
 scripts/zl_corpse_loot_ui.script     — окно: обыск, карточки, окно предметов, досье
 configs/ui/ui_zl_loot.xml            — шаблоны элементов
 configs/ui/textures_descr/ui_zl_loot.xml + textures/ui/ui_zl_loot.dds — атлас (генерируется кодом)

УПРАВЛЕНИЕ
 ПРОБЕЛ/клик — пропустить обыск, взять всё в категории | ESC, E, I, ПКМ — назад/закрыть | 1-3 — вкладки досье | колесо, стрелки, PgUp/PgDn — список

НАСТРОЙКА: таблица CFG в начале zl_corpse_loot.script (enabled=false возвращает ванильный обыск).
