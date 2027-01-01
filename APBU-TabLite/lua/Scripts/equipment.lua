-- Optional host-only locker inventory. UObject references live for one scan only.
local equipment = {}

local function valid(actor) return actor and actor:IsValid() end
local function available(item)
    return valid(item) and item:HasAuthority() and not item:IsActorBeingDestroyed()
        and not valid(item.Holder) and not valid(item.StowCart)
        and item.CargoLot < 0 and not item.bSecured and not item.bActive
        and (not item.CargoTie or item.CargoTie.Cells == 0)
end

-- Restrict trimming to untouched original equipment in its native slot.
-- Later purchases, player returns, cargo and other mission items are excluded.
local nativeStock = {[0]=1,[1]=1,[2]=2,[3]=3,[4]=53,[5]=4,[6]=45,[8]=46}
local function zeros(locker)
    local result = {}
    for _,kind in ipairs(locker.kinds) do result[kind]=0 end
    return result
end

function equipment.new(spec)
    local kinds = {}
    for kind in pairs(spec.counts) do kinds[#kinds+1] = kind end
    -- The door patch is easiest to reach at the front of the lower shelf.
    table.sort(kinds,function(a,b)
        if a == 49 or b == 49 then return a == 49 and b ~= 49 end
        return a < b
    end)
    return {spec=spec, kinds=kinds, owners={}, planes={}}
end

-- The native client resolves locker slots against the primary aircraft only.
-- Leave the other aircraft's stock in the hands of the game.
function equipment.begin(locker, planes, primary)
    if not valid(primary) then return {} end
    local pid = primary:GetAddress()
    local state = locker.planes[pid]
    if not state then
        state = {scans=0, missing=zeros(locker), initialized=false}
        locker.planes[pid] = state
    end
    return {[pid]={plane=primary, state=state, used={}, stock={}, waiting={}, counts=zeros(locker), twin=#planes>1}}
end

function equipment.observe(locker, scan, key, item, kind, slot, pid)
    local current = scan[pid]
    if not current then
        local owner = locker.owners[key]
        local home = owner and scan[owner.pid]
        if home and owner.kind == kind then
            owner.seen, owner.used, owner.pending = true, true, nil
            home.counts[kind] = home.counts[kind] + 1
        end
        return
    end
    local racked = slot >= 0 and slot <= 13
    if racked then current.used[slot] = true end
    if not locker.spec.counts[kind] then return end

    -- A carried tool still belongs to its original inventory even across plane changes.
    -- Count loose, carted and secured tools too. Only a vanished actor can create a deficit.
    local owner = locker.owners[key]
    if not owner or owner.kind ~= kind or not scan[owner.pid] then
        owner = {pid=pid,kind=kind}
        if current.state.scans == 0 and nativeStock[slot] == kind and available(item) then
            owner.initialSlot = slot
        end
        locker.owners[key] = owner
    end
    owner.seen = true
    local home = scan[owner.pid]
    home.counts[kind] = home.counts[kind] + 1
    if owner.pending and not racked and home==current and available(item) then
        current.waiting[#current.waiting+1] = {owner=owner,item=item}
    elseif not racked or not available(item) then
        owner.pending, owner.used = nil, true
    elseif home == current then
        owner.pending = nil
        current.stock[#current.stock+1] = {key=key, item=item, slot=slot, kind=kind, owner=owner}
    end
end

local function firstFree(used,kind)
    if kind==49 and not used[11] then return 11 end
    for slot=0,13 do if not used[slot] then return slot end end
end

local function provision(plane, kind, slot)
    local cls = StaticFindObject("/Script/TrashJet.TJItem")
    if not valid(cls) then return end
    local pos = plane:K2_GetActorLocation()
    -- Spread new tools out along the floor beside the locker until plane ownership is known.
    local item = plane:GetWorld():SpawnActor(cls,
        {X=pos.X-685+(slot%7)*32,Y=pos.Y-78+math.floor(slot/7)*40,Z=pos.Z+35},
        {Pitch=0,Yaw=0,Roll=0})
    if not valid(item) or not item:HasAuthority() then return end
    item.Kind = kind
    item:OnRep_Kind()
    return item
end

function equipment.finish(locker, scan, stow, identify)
    local spec = locker.spec
    local now = os.clock()
    for key,owner in pairs(locker.owners) do
        if not owner.seen then locker.owners[key] = nil else owner.seen = nil end
    end
    for pid,inv in pairs(scan) do
        local state = inv.state
        state.scans = state.scans + 1
        -- Give the game's initial rack and the second plane's equipment clone time to settle.
        if state.scans >= 6 then
            local initial = not state.initialized
            if initial then
                -- Trim only original untouched rack stock, never a floor item or a player's return.
                table.sort(inv.stock,function(a,b) return a.slot>b.slot end)
                for _,s in ipairs(inv.stock) do
                    if s.owner.initialSlot == s.slot and not s.owner.used and inv.counts[s.kind]>spec.counts[s.kind]
                        and available(s.item) and s.item.ClosetSlot==s.slot then
                        s.item:K2_DestroyActor()
                        if not valid(s.item) or s.item:IsActorBeingDestroyed() then
                            inv.used[s.slot] = nil
                            inv.counts[s.kind] = inv.counts[s.kind] - 1
                            locker.owners[s.key] = nil
                        end
                    end
                end
                state.initialized = true
            end
            -- Full's native rack transform uses an asynchronously populated item-to-plane map.
            -- Reserve each slot until the map settles. A pickup cancels the return immediately.
            for _,s in ipairs(inv.waiting) do
                local owner = s.owner
                local slot = owner.pending
                if inv.used[slot] then slot = firstFree(inv.used,owner.kind) end
                owner.pending = slot
                if slot then
                    inv.used[slot] = true
                    if now>=owner.ready and available(s.item) then
                        stow(s.item,inv.plane,slot)
                        owner.pending = nil
                    end
                end
            end
            local added = 0
            for _,kind in ipairs(locker.kinds) do
                local goal = spec.counts[kind]
                local deficit = goal - inv.counts[kind]
                state.missing[kind] = deficit > 0 and state.missing[kind] + 1 or 0
                if initial or (spec.autoReplace and state.missing[kind] >= 3) then
                    for _=1,deficit do
                        local slot = firstFree(inv.used,kind)
                        if not slot then
                            if initial then print("[APBUTabLite] Tool locker capacity limited by occupied slots\n") end
                            break
                        end
                        local item = provision(inv.plane,kind,slot)
                        if not item then break end
                        inv.used[slot] = true
                        local owner = {pid=pid,kind=kind}
                        locker.owners[identify(item)] = owner
                        if inv.twin then
                            owner.pending, owner.ready = slot, now+1.8
                        else
                            stow(item,inv.plane,slot)
                        end
                        added = added + 1
                    end
                    state.missing[kind] = 0
                end
            end
            if initial or added>0 then
                print("[APBUTabLite] Tool locker " .. (initial and "initialized" or "replenished")
                    .. ", added=" .. added .. "\n")
            end
        end
    end
end

return equipment
