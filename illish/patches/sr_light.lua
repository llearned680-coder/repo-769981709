local NPC = require "illish.lib.npc"


-- Slot that normally holds the actor's headlamp / night-vision device
local ACTOR_TORCH_SLOT = 10


-- Returns the actor's headlamp ONLY if the item in the torch slot is a real CTorch.
-- Some addons (e.g. itm_scarf) put non-torch items into slot 10. Calling
-- :torch_enabled() on those makes the engine print
--   "CTorch [itm_scarf]: cannot access class member torch_enabled!"
-- to the console on every single update, so the class must be verified first.
local function getActorTorch()
  local actor = db.actor
  if not actor then
    return nil
  end

  local item = actor:item_in_slot(ACTOR_TORCH_SLOT)
  if not item then
    return nil
  end

  if item:clsid() ~= clsid.device_torch then
    return nil
  end

  return item
end


-- Adds controllable headlamps for companions
local PATCH_check_light = sr_light.check_light

function sr_light.check_light(npc)
  if not NPC.isCompanion(npc) then
    PATCH_check_light(npc)
    return
  end

  local state = NPC.getActiveState(npc, "light")
  local torch = npc:object("device_torch")

  if not (torch and state) then
    PATCH_check_light(npc)
    return
  end

  -- Override if not set to "default"
  if state == "off" or state == "on" then
    torch:enable_attachable_item(state == "on")
    return
  end

  local mimicActor = ui_mcm.get("idiots/options/autoLight")

  -- Defer to other mods if not following with "auto headlamps" enabled
  if not (mimicActor and NPC.isFollower(npc)) then
    PATCH_check_light(npc)
    return
  end

  -- Actor has no real headlamp equipped (empty slot or foreign item such as
  -- itm_scarf): there is nothing to mimic, fall back to default behavior
  local actorTorch = getActorTorch()
  if not actorTorch then
    PATCH_check_light(npc)
    return
  end

  -- Override with actor's headlamp state
  torch:enable_attachable_item(actorTorch:torch_enabled())
end
