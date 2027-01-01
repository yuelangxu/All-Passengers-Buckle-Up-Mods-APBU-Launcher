-- APBU room maintenance & latching toggles (Doors & Tools).
-- Runs on the game thread exclusively on the listen host.
-- Host is NEVER restricted by Door Lock or Tool Block/Return!
local rack = {}
local session, mode, stateAddr, day
local scanAt, nextScan, hooked, grabHooked = 0, 0, false, false
local doorsLocked, toolsLocked = false, false
local prevDoorsLocked = false
local liveHostPC, liveAffected = nil, nil
local layout, equipment, pantry
local activeEdition, bins, invalidLayout, locker, cargo

local function reset(world, gm, gs, today)
    if pantry then pantry.reset() end
    session, mode, stateAddr, day = world, gm, gs, today
    rack = {}
    scanAt, nextScan = 0, 0
    doorsLocked, toolsLocked, prevDoorsLocked = false, false, false
    liveHostPC, liveAffected = nil, nil
    activeEdition, bins, invalidLayout, locker, cargo = nil, nil, nil, nil, nil
end

local function count(n, noun)
    return n.." "..noun..(n==1 and "" or "s")
end

local function valid(o) return o and o:IsValid() end
local function live(a, world)
    if not valid(a) or a:IsActorBeingDestroyed() or not a:HasAuthority() then return false end
    local owner = a:GetWorld()
    return valid(owner) and owner:GetAddress()==world
end

local function id(item)
    return tostring(item:GetAddress()).."/"..item:GetFName():ToString()
end

local function slotted(n)
    return (n>=0 and n<=13) or (n>=100 and n<=117)
end

local function each(name, world, visit)
    for _,a in ipairs(FindAllOf(name) or {}) do
        if live(a, world) then visit(a) end
    end
end

local function location(item, planes)
    local p = item:K2_GetActorLocation()
    local best, distance
    for _,plane in ipairs(planes) do
        local q = plane:K2_GetActorLocation()
        local d = (p.X-q.X)^2 + (p.Y-q.Y)^2 + (p.Z-q.Z)^2
        if not distance or d<distance then best, distance = plane:GetAddress(), d end
    end
    return best
end

local function configure(edition)
    if activeEdition == edition then return end
    activeEdition, bins, invalidLayout, locker, cargo = edition, nil, nil, nil, nil
    local folder
    if edition == "classic" then folder = "AirbusClassicMod"
    elseif edition == "full" then folder = "AirbusChaosMod"
    else return end
    -- Match the seat runtime's immutable layout for this host, edition and day.
    if not layout then layout = assert(loadfile("ue4ss/Mods/APBUTabLite/Scripts/layout.lua"))() end
    local plan, why = layout.read("ue4ss/Mods/" .. folder .. "/cabin-layout.txt")
    if why then
        print("[APBUTabLite] Invalid cabin layout; luggage left in place: " .. tostring(why) .. "\n")
        bins, invalidLayout = {}, true
    elseif plan then
        -- Nil preserves the stock racks. An empty table intentionally enables zero bins.
        bins = plan.bins
        if plan.cargoEnabled and #plan.cargo>3 then cargo=plan.cargo end
        if plan.tools then
            if not equipment then equipment = assert(loadfile("ue4ss/Mods/APBUTabLite/Scripts/equipment.lua"))() end
            locker = equipment.new(plan.tools)
        end
    end
end

local function stow(item, plane, slot)
    if valid(item.Holder) then return false end
    if item.ClosetSlot ~= slot then
        item.ClosetSlot = slot
        item:OnRep_ClosetSlot()
    end
    item:ForceNetUpdate()
    return true
end

local function remember(world, planes, primary)
    local current = {}
    local scan = locker and equipment.begin(locker, planes, primary)
    each("TJItem", world, function(item)
        local key = id(item)
        local slot = item.ClosetSlot
        local pid
        if scan and ((slot >= 0 and slot <= 13) or locker.spec.counts[item.Kind]) then
            pid = location(item, planes)
            equipment.observe(locker, scan, key, item, item.Kind, slot, pid)
        end
        if slotted(slot) and not valid(item.Holder) and item.CargoLot<0 then
            pid = pid or location(item, planes)
            current[key] = { slot=slot, plane=pid, kind=item.Kind }
        elseif rack[key] and item.Kind==rack[key].kind then
            current[key] = rack[key]
        end
    end)
    rack = current
    if scan then equipment.finish(locker, scan, stow, id) end
end

local function destroy(actor)
    actor:K2_DestroyActor()
    return not valid(actor) or actor:IsActorBeingDestroyed() or not actor:HasAuthority()
end

local function hazards(world, kinds)
    local n = 0
    each("TJHazard", world, function(h)
        if kinds[h.Kind] and destroy(h) then n = n + 1 end
    end)
    return n
end

-- Compliant tool kinds for tool closet rack (ClosetSlot 0..13)
local TOOL_RACK_KINDS = {
    [1]=true, [2]=true, [3]=true, [4]=true,
    [45]=true, [46]=true, [47]=true, [49]=true, [50]=true, [51]=true, [52]=true, [53]=true,
}
-- Compliant passenger luggage kinds for overhead bins (ClosetSlot 100..117, ItemDef flag 0x08)
local LUGGAGE_RACK_KINDS = {
    [20]=true, [21]=true, [22]=true, [23]=true, [24]=true,
}

local function deice(world, planes)
    local iceHaz = hazards(world, { [1]=true })
    local clearedIce = 0
    for _,pl in ipairs(planes) do
        local touched = false
        pcall(function()
            if pl.F and (pl.F.IceL or 0) > 0.001 then pl.F.IceL = 0.0; touched = true end
            if pl.F and (pl.F.IceR or 0) > 0.001 then pl.F.IceR = 0.0; touched = true end
        end)
        if touched then
            clearedIce = clearedIce + 1
            pl:ForceNetUpdate()
        end
    end
    return iceHaz + clearedIce
end

local function maintainAll(world, planes)
    -- 1. Repair breaches (2), leaks (5), broken/patched windows, torn doors (State=2)
    local doors, windows = 0, 0
    each("TJStation", world, function(st)
        local k, stState = st.Kind, st.State
        if k>=7 and k<=10 and stState==2 then
            st.State = 0
            st:ForceNetUpdate()
            doors = doors + 1
        end
    end)
    for _,pl in ipairs(planes) do
        if pl.WindowBroken~=0 or pl.WindowPatched~=0 then
            local bits = pl.WindowBroken | pl.WindowPatched
            while bits~=0 do bits = bits & (bits-1); windows = windows + 1 end
            pl.WindowBroken = 0
            pl.WindowPatched = 0
            pl:OnRep_Windows()
            pl:ForceNetUpdate()
        end
    end
    local cracks = hazards(world, { [2]=true, [5]=true })
    local repaired = cracks + windows + doors

    -- 2. Extinguish fires (0) & de-ice wing/hull ice (1 + FTJFlight IceL/IceR)
    local fires = hazards(world, { [0]=true })
    local iced = deice(world, planes)

    -- 3. Clean puddles (3), vomit (4), overflow (6) & unheld litter (13..19, 43, 44, 7=MealBurnt)
    local spills = hazards(world, { [3]=true, [4]=true, [6]=true })
    local litter = 0
    each("TJItem", world, function(it)
        local k = it.Kind
        local isLitter = (k>=13 and k<=19) or k==43 or k==44 or k==7
        if isLitter and not valid(it.Holder) and it.CargoLot<0 and not it.bSecured
           and not valid(it.StowCart) and destroy(it) then litter = litter + 1 end
    end)
    local cleaned = spills + litter

    if repaired + fires + iced + cleaned == 0 then
        return "Cabin is already repaired, de-iced & clean"
    end
    local parts = {}
    if repaired > 0 then parts[#parts+1] = "repaired " .. repaired end
    if iced > 0 then parts[#parts+1] = "de-iced " .. iced end
    if fires > 0 then parts[#parts+1] = "extinguished " .. count(fires, "fire") end
    if cleaned > 0 then parts[#parts+1] = "cleaned " .. cleaned end
    return "Maintenance: " .. table.concat(parts, ", ")
end

local function shuffleList(t)
    for i = #t, 2, -1 do
        local j = math.random(i)
        t[i], t[j] = t[j], t[i]
    end
end

-- Restow loose floor items onto compliant racks:
--  - Loose luggage (SuitcaseA/B/C, Duffel, Backpack) -> free overhead shelf slot (100..117)
--  - Loose tools (Extinguisher, Hammer, Tape, Mop, Broom, Blaster, DoorPatch, Blower, DartGun, Megaphone)
--    -> free tool rack slot (0..13); excess tools beyond tool rack capacity are cleanly deleted!
local function tidyAndRestow(world, planes)
    local occTools, occBins, aircraft = {}, {}, {}
    for _,pl in ipairs(planes) do
        local pid = pl:GetAddress()
        aircraft[pid] = pl
        occTools[pid] = {}
        occBins[pid] = {}
    end
    if locker then
        for _,owner in pairs(locker.owners) do
            if owner.pending and occTools[owner.pid] then occTools[owner.pid][owner.pending] = true end
        end
    end
    local looseTools, looseLuggage = {}, {}
    each("TJItem", world, function(it)
        local pid = location(it, planes)
        if not pid or not occTools[pid] then return end
        local slot = it.ClosetSlot
        if slot >= 0 and slot <= 13 then
            occTools[pid][slot] = true
            return
        elseif slot >= 100 and slot <= 117 then
            occBins[pid][slot] = true
            return
        end
        -- Only touch loose unheld, un-carted, un-tied items
        if valid(it.Holder) or it.CargoLot >= 0 or it.bSecured or valid(it.StowCart) or it.bActive then return end
        if it.CargoTie and it.CargoTie.Cells ~= 0 then return end
        local k = it.Kind
        if TOOL_RACK_KINDS[k] and ((k~=47 and k~=50) or (locker and locker.owners[id(it)])) then
            local owner = locker and locker.owners[id(it)]
            if owner and owner.pending then return end
            looseTools[#looseTools+1] = { item=it, plane=pid }
        elseif LUGGAGE_RACK_KINDS[k] then
            -- A bag attached to an added cargo mesh is already stowed.
            local a=it:GetAttachParentActor()
            if valid(a) and a:IsA(StaticFindObject("/Script/Engine.StaticMeshActor")) then
                local component=a.StaticMeshComponent
                local mesh=valid(component) and component.StaticMesh
                if mesh and valid(mesh) then
                    local name=mesh:GetFName():ToString()
                    if name=="SM_CargoRack" or name=="SM_CargoFloorTrack" then return end
                end
            end
            looseLuggage[#looseLuggage+1] = { item=it, plane=pid }
        end
    end)

    -- The layout is shared between planes, but their occupancy and reservations are independent.
    local freeBinsByPlane, freeToolsByPlane = {}, {}
    for _,pl in ipairs(planes) do
        local pid = pl:GetAddress()
        local fb, ft = {}, {}
        if bins then
            -- Pop from the back to use configured slots in ascending order.
            for s = 117, 100, -1 do
                if bins[s] ~= nil and not occBins[pid][s] then fb[#fb+1] = s end
            end
        else
            for s = 100, 117 do if not occBins[pid][s] then fb[#fb+1] = s end end
            shuffleList(fb)
        end
        for s = 0, 13 do if not occTools[pid][s] then ft[#ft+1] = s end end
        freeBinsByPlane[pid] = fb
        freeToolsByPlane[pid] = ft
    end

    local stowedLug, stowedTools, removedTools, fullLug = 0, 0, 0, 0

    -- 1. Stow loose luggage on the same aircraft. Unreserved bags stay where they are.
    for _,entry in ipairs(looseLuggage) do
        local it, pid = entry.item, entry.plane
        local fb = freeBinsByPlane[pid]
        if fb and #fb > 0 then
            local slot = table.remove(fb)
            if stow(it, aircraft[pid], slot) then stowedLug = stowedLug + 1 end
        else
            fullLug = fullLug + 1
        end
    end

    -- 2. Return loose tools to tool rack (0..13); delete overflow tools if rack is full
    for _,entry in ipairs(looseTools) do
        local it, pid = entry.item, entry.plane
        local home = rack[id(it)]
        local chosen = nil
        if home and home.plane == pid and home.slot >= 0 and home.slot <= 13 and not occTools[pid][home.slot] then
            chosen = home.slot
            occTools[pid][chosen] = true
            local ft = freeToolsByPlane[pid]
            for idx = 1, #ft do
                if ft[idx] == chosen then table.remove(ft, idx); break end
            end
        else
            local ft = freeToolsByPlane[pid]
            if ft and #ft > 0 then
                chosen = table.remove(ft, 1)
                occTools[pid][chosen] = true
            end
        end
        if chosen ~= nil then
            if stow(it, aircraft[pid], chosen) then stowedTools = stowedTools + 1 end
        elseif not locker then
            if destroy(it) then removedTools = removedTools + 1 end
        end
    end

    local parts = {}
    if stowedLug > 0 then parts[#parts+1] = "stowed " .. stowedLug .. " luggage" end
    if stowedTools > 0 then parts[#parts+1] = "racked " .. count(stowedTools, "tool") end
    if removedTools > 0 then parts[#parts+1] = "deleted " .. removedTools .. " overflow " .. (removedTools==1 and "tool" or "tools") end
    if fullLug > 0 then
        parts[#parts+1] = invalidLayout and "Invalid cabin layout; luggage left in place"
            or (bins and not next(bins)) and "No luggage racks enabled"
            or "Overhead luggage racks are full"
    end
    if #parts == 0 then return "No loose tools or luggage to restow" end
    return "Tidy: " .. table.concat(parts, ", ")
end

local function door(k)
    return (k>=7 and k<=10) or k==22 or k==29 or k==30
end

local function isCrewAffected(ruleName, crew)
    if not liveAffected or not valid(crew) then return false end
    local pc = crew.Controller
    if not valid(pc) then return false end
    if valid(liveHostPC) and pc:GetAddress()==liveHostPC:GetAddress() then return false end
    return liveAffected(ruleName, pc) == true
end

-- ServerInteract hook:
--  1. Door lock: blocks ONLY affected players from toggling doors; Host & exempt players can STILL freely open/close!
--  2. Tool block: blocks ONLY affected players from picking up items while Block & Return Tools is ON!
local function cannotStore(crew)
    return toolsLocked and isCrewAffected("tools",crew)
end
local function guardGrab(context, target)
    if not toolsLocked then return end
    local crew = context:get()
    if not live(crew, session) then return end
    local gs = crew:GetWorld().GameState
    if not valid(gs) or gs:GetAddress()~=stateAddr or gs.Day~=day then return end
    if isCrewAffected("tools", crew) then
        target:set(nil)
    end
end

local function guardInteract(context, target)
    if not doorsLocked and not toolsLocked then return end
    local crew = context:get()
    if not live(crew, session) then return end
    local gs = crew:GetWorld().GameState
    if not valid(gs) or gs:GetAddress()~=stateAddr or gs.Day~=day then return end
    local obj = target:get()
    if not valid(obj) or not live(obj, session) then return end
    if doorsLocked and obj:IsA(StaticFindObject("/Script/TrashJet.TJStation")) and door(obj.Kind) then
        if isCrewAffected("doors", crew) then
            target:set(nil)
            return
        end
    end
    if toolsLocked and obj:IsA(StaticFindObject("/Script/TrashJet.TJItem")) then
        if isCrewAffected("tools", crew) then
            target:set(nil)
            return
        end
    end
end

local function seal(world, planes, repair)
    local doors, windows = 0, 0
    each("TJStation", world, function(st)
        local k, stState = st.Kind, st.State
        local exterior = k>=7 and k<=10
        if (exterior and stState==2) or (not repair and door(k) and stState==1) then
            st.State = 0
            st:ForceNetUpdate()
            doors = doors + 1
        end
    end)
    for _,pl in ipairs(planes) do
        if repair and (pl.WindowBroken~=0 or pl.WindowPatched~=0) then
            local bits = pl.WindowBroken | pl.WindowPatched
            while bits~=0 do bits = bits & (bits-1); windows = windows + 1 end
            pl.WindowBroken = 0
            pl.WindowPatched = 0
            pl:OnRep_Windows()
            pl:ForceNetUpdate()
        elseif not repair and pl.F.bDoorOpen then
            pl.F.bDoorOpen = false
            pl:ForceNetUpdate()
        end
    end
    if not repair then return doors==0 and "All doors closed (locked for targets; Host free)" or "Closed "..count(doors,"door").." (Host can still toggle)" end
    local cracks = hazards(world, { [2]=true, [5]=true })
    if cracks+windows+doors==0 then return "No breaches or leaks found" end
    return "Repaired "..count(cracks,"breach")..", "..count(windows,"window").." and "..count(doors,"torn door")
end

local function freeSlot(world, planes, home)
    local found = false
    for _,pl in ipairs(planes) do
        if pl:GetAddress()==home.plane then found = true; break end
    end
    if not found then return false end
    for _,other in ipairs(FindAllOf("TJItem") or {}) do
        if live(other, world) and other.ClosetSlot==home.slot and location(other, planes)==home.plane then
            return false
        end
    end
    return true
end

local function findAnyFreeSlot(world, planes, planeAddr, preferHigh)
    local occupied = {}
    for _,other in ipairs(FindAllOf("TJItem") or {}) do
        if live(other, world) and slotted(other.ClosetSlot) and location(other, planes)==planeAddr then
            occupied[other.ClosetSlot] = true
        end
    end
    local lo, hi = preferHigh and 100 or 0, preferHigh and 117 or 13
    for s=lo,hi do if not occupied[s] then return s end end
    return nil
end

-- Disarm all targeted players (NEVER Host, NEVER exempt!).
-- Items originating from a tool rack return to their rack slot; non-rack held items disappear cleanly!
local function disarmTools(world, controllers, planes)
    local returned, removed, blocked = 0, 0, 0
    local itemClass = StaticFindObject("/Script/TrashJet.TJItem")
    local crewClass = StaticFindObject("/Script/TrashJet.TJCrew")
    for _,pc in ipairs(controllers) do
        if live(pc, world) and liveAffected and liveAffected("tools", pc) then
            local c = pc.Pawn
            local item = live(c, world) and c:IsA(crewClass) and c.Held or nil
            if live(item, world) and item:IsA(itemClass) then
                local home = rack[id(item)]
                if c.bUsing then pcall(function() c:ServerUse(false) end) end
                pcall(function() c:ServerRelease(0) end)
                if valid(c.Held) or not live(item, world) or valid(item.Holder) then
                    blocked = blocked + 1
                elseif slotted(item.ClosetSlot) then
                    returned = returned + 1
                elseif home and item.Kind==home.kind and item.CargoLot<0 and not item.bSecured
                    and item.CargoTie.Cells==0 and not valid(item.StowCart) then
                    local slot = freeSlot(world, planes, home) and home.slot
                        or findAnyFreeSlot(world, planes, home.plane, home.slot >= 100)
                    if slot then
                        item.ClosetSlot = slot
                        item:OnRep_ClosetSlot()
                        returned = returned + 1
                    else
                        -- Rack completely full -> remove duplicate/overflow tool cleanly
                        if destroy(item) then removed = removed + 1 else blocked = blocked + 1 end
                    end
                else
                    -- Not from tool rack -> disappears!
                    if destroy(item) then removed = removed + 1 else blocked = blocked + 1 end
                end
                if live(item, world) then item:ForceNetUpdate() end
                c:ForceNetUpdate()
            end
        end
    end
    if returned+removed+blocked==0 then return nil end
    local res = string.format("Tools: returned %d to rack, removed %d", returned, removed)
    if blocked>0 then res = res..", still held "..blocked end
    return res
end

return function(state, cmds, gm, controllers, hostPC, isAffected)
    if not valid(gm) or gm:IsActorBeingDestroyed() or not gm:HasAuthority() then
        reset()
        return nil
    end
    local world = gm:GetWorld()
    local gs = valid(world) and world.GameState
    if not valid(gs) or gs:IsActorBeingDestroyed() or not gs:HasAuthority() then
        reset()
        return nil
    end
    local w = world:GetAddress()
    local key = id(gm)
    if session~=w or mode~=key or stateAddr~=gs:GetAddress() or day~=gs.Day then
        reset(w, key, gs:GetAddress(), gs.Day)
    end

    liveHostPC = hostPC
    liveAffected = isAffected
    configure(state and state.edition)
    doorsLocked = state and state.toggles and state.toggles.doors == true or false
    toolsLocked = state and state.toggles and state.toggles.tools == true or false

    if (doorsLocked or toolsLocked) and not hooked then
        _G.__APBUCabinGuardInteract = guardInteract
        local ok, why = pcall(RegisterHook, "/Script/TrashJet.TJCrew:ServerInteract", guardInteract)
        if ok then hooked = true
        else print("[APBUTabLite] Interact guard unavailable "..tostring(why).."\n") end
    end
    if toolsLocked and not grabHooked then
        _G.__APBUCabinGuardGrab = guardGrab
        local ok, why = pcall(RegisterHook, "/Script/TrashJet.TJCrew:ServerGrab", guardGrab)
        if ok then grabHooked = true
        else print("[APBUTabLite] Grab guard unavailable "..tostring(why).."\n") end
    end

    if (activeEdition=="classic" or activeEdition=="full") and not invalidLayout then
        if not pantry then pantry=assert(loadfile("ue4ss/Mods/APBUTabLite/Scripts/pantry.lua"))() end
        pantry.poll(w,gs.Plane,activeEdition=="full",cannotStore,cargo)
    elseif pantry then pantry.reset() end

    scanAt = scanAt + 1
    if not toolsLocked and doorsLocked==prevDoorsLocked and #cmds==0 and scanAt<nextScan then return end
    local planes = {}
    each("TJPlane", w, function(pl) planes[#planes+1] = pl end)
    if #planes==0 then
        rack = {}
        return nil
    end

    if scanAt>=nextScan or toolsLocked then
        remember(w, planes, gs.Plane)
        nextScan = scanAt + (scanAt<10 and 1 or 4)
    end

    local message
    -- Rising edge of Lock Doors: close all doors once, then allow Host (and exempt) to freely open/close!
    if doorsLocked and not prevDoorsLocked then
        message = seal(w, planes, false)
    end
    prevDoorsLocked = doorsLocked

    -- One command covers the entire cabin, including loose items.
    for _,cmd in ipairs(cmds or {}) do
        if cmd=="service" then
            local repairs = maintainAll(w, planes)
            local restow = tidyAndRestow(w, planes)
            message = repairs .. " | " .. restow
        end
    end

    -- Continuous tool disarm/return while Block & Return Tools toggle is ON
    if toolsLocked then
        local tmsg = disarmTools(w, controllers or {}, planes)
        if tmsg then message = tmsg end
    end

    return message
end
