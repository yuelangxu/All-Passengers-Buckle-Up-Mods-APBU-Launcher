-- Listen-server seating & cockpit seat management.
-- Latching Force Seated toggle (no seconds timer), Whitelist/Blacklist/All filtering,
-- Host-immune seat locks, and Left/Right cockpit seat boarding, swapping, and ejecting
-- with normal aisle displacement and NO forced 100% captain lock.
local locks, session, day, hooked = {}, nil, nil, false
local seatLockActive = false
local prevSeatLockActive = false
local liveHostPC, liveAffected = nil, nil

local function valid(a)
    return a and a:IsValid() and not a:IsActorBeingDestroyed()
end

local function uvalid(o)
    return o and o:IsValid()
end

local function id(a)
    return uvalid(a) and a:GetAddress() or 0
end

local function player(pc, world)
    if not valid(pc) or not pc:HasAuthority() or id(pc:GetWorld())~=world then return end
    local c, ps = pc.Pawn, pc.PlayerState
    if valid(c) and valid(ps) and not ps.bIsSpectator and not ps.bOnlySpectator
       and not ps.bIsInactive and not ps.bIsABot and pc.StateName:ToString()=="Playing"
       and c:IsA(StaticFindObject("/Script/TrashJet.TJCrew")) and not c.bLost then
        return c
    end
end

-- Block stand-up for seated locked targets, and block pilot/seat boarding for held standing targets.
local function protect(context, target)
    if not seatLockActive or not next(locks) then return end
    local c = context:get()
    local lock = locks[id(c)]
    if lock and valid(c) and c:HasAuthority() and id(c:GetWorld())==session
       and id(c.Controller)==lock.pc and id(c.Seat)==lock.seat then
        if valid(liveHostPC) and id(c.Controller)==id(liveHostPC) then return end
        if liveAffected and not liveAffected("seat", c.Controller) then return end
        local obj = target:get()
        if lock.seat ~= 0 then
            if id(obj)==lock.seat then target:set(nil) end
        elseif valid(obj) and obj:IsA(StaticFindObject("/Script/TrashJet.TJStation")) then
            local k = obj.Kind
            if k==1 or k==2 or k==18 or k==32 then target:set(nil) end
        end
    end
end

local function free(s)
    if not valid(s) or s.Kind~=18 or s.State~=0 or id(s.Occupant)~=0 then return false end
    if not s:GetActorEnableCollision() then return false end
    if not s.bHidden then return true end
    -- Intentionally hidden passenger stations retain normal interaction and
    -- scale. Exclude the half-scale toilet and aircraft hidden during a flight.
    local plane, root = s:GetAttachParentActor(), s.RootComponent
    if not valid(plane) or plane.bHidden or not uvalid(root) then return false end
    local scale=root:K2_GetComponentScale()
    return math.abs(scale.X-0.5)>=0.01 or math.abs(scale.Y-0.5)>=0.01 or math.abs(scale.Z-0.5)>=0.01
end

local function occupy(pc, c, s)
    if id(c.Seat)~=0 or not valid(s) or id(s.Occupant)~=0 then return false end
    local old, q = c:K2_GetActorLocation(), s:K2_GetActorLocation()
    c:K2_SetActorLocation({X=q.X, Y=q.Y, Z=q.Z+68}, false, {}, true)
    local ok = pcall(function() c:ServerInteract(s) end)
    local seated = ok and id(c.Seat)==id(s) and id(s.Occupant)==id(c)
    if not seated and id(c.Seat)==0 then
        c:K2_SetActorLocation(old, false, {}, true)
    end
    if seated then
        s:ForceNetUpdate()
        c:ForceNetUpdate()
        if not pc:IsLocalController() then
            pc:ClientSetLocation(c:K2_GetActorLocation(), pc:GetControlRotation())
        end
    end
    return seated
end

-- Native stand-up: exits cleanly to the game's normal cockpit/cabin aisle stand-up spot!
local function standUp(c, s)
    if not valid(c) or not valid(s) or id(c.Seat)~=id(s) or id(s.Occupant)~=id(c) then return false end
    local savedLock = locks[id(c)]
    locks[id(c)] = nil -- temporarily bypass seat lock so explicit Host cockpit commands succeed!
    local ok = pcall(function() c:ServerInteract(s) end)
    local left = ok and id(c.Seat)==0 and id(s.Occupant)==0
    if not left then
        locks[id(c)] = savedLock
        return false
    end
    s:ForceNetUpdate()
    c:ForceNetUpdate()
    local pc = c.Controller
    if valid(pc) and not pc:IsLocalController() then
        pc:ClientSetLocation(c:K2_GetActorLocation(), pc:GetControlRotation())
    end
    return true
end

local function cabins(world)
    local list = {}
    for _,a in ipairs(FindAllOf("TJPlane") or {}) do
        if valid(a) and id(a:GetWorld())==world and not a.F.bCrashed then
            local yaw = math.rad(a:K2_GetActorRotation().Yaw)
            list[#list+1] = { id=id(a), pos=a:K2_GetActorLocation(), co=math.cos(yaw), si=math.sin(yaw), seats={} }
        end
    end
    return list
end

local function locate(a, planes)
    local parent, p = id(a:GetAttachParentActor()), a:K2_GetActorLocation()
    local nearest, distance, inside
    for _,plane in ipairs(planes) do
        if parent==plane.id then return plane, true end
        local dx, dy, z = p.X-plane.pos.X, p.Y-plane.pos.Y, p.Z-plane.pos.Z
        local x, y = dx*plane.co+dy*plane.si, dy*plane.co-dx*plane.si
        local cabin = x>=-1510 and x<=1310 and math.abs(y)<=221 and z>=-39 and z<=267
        local d = dx*dx+dy*dy+z*z
        if not nearest or (cabin and not inside) or (cabin==inside and d<distance) then
            nearest, distance, inside = plane, d, cabin
        end
    end
    return nearest, inside
end

-- The gate allocates stock row numbers even when those rows have been removed.
-- Correct the reservation while the passenger is walking. Native movement, seat
-- occupancy, flight accounting and replication all stay with the game.
local nextBoardingScan = 0

local function cabinChair(s)
    if not free(s) then return false end
    local root = s.RootComponent
    if not uvalid(root) then return false end
    local q, scale = root.RelativeLocation, root:K2_GetComponentScale()
    -- The lavatory also uses Kind 18, at half scale, even with its mesh visible.
    if math.abs(scale.X-0.5)<0.01 and math.abs(scale.Y-0.5)<0.01 and math.abs(scale.Z-0.5)<0.01 then return false end
    return q.X>=-1137 and q.X<=1116 and math.abs(q.Y)<=186 and q.Z>=-1 and q.Z<=141
end

local function reservePassengers(plane)
    local used, available, duplicates = {}, {}, {}
    for _,s in ipairs(plane.seats) do
        used[s.Index] = (used[s.Index] or 0)+1
    end
    for _,s in ipairs(plane.seats) do
        if cabinChair(s) then
            if used[s.Index]==1 and s.Index>=0 then available[s.Index] = s
            else duplicates[#duplicates+1] = s end
        end
    end
    -- Keep existing valid reservations before allocating any replacements.
    local waiting = {}
    for _,a in ipairs(plane.boarding) do
        if available[a.SeatIndex] then available[a.SeatIndex] = nil
        else waiting[#waiting+1] = a end
    end
    for _,a in ipairs(waiting) do
        local choice
        for index in pairs(available) do
            if not choice or index<choice then choice = index end
        end
        if choice then
            available[choice] = nil
        elseif #duplicates>0 then
            -- Extra stations and the lavatory default to index zero. Give only
            -- the needed free passenger chair a distinct replicated number.
            local s = table.remove(duplicates)
            choice = 0
            while used[choice] do choice=choice+1 end
            used[choice] = 1
            s.Index = choice
            s:ForceNetUpdate()
        else
            -- Wait for an actual cabin vacancy. Never take a roof or toilet seat.
            choice = -1
        end
        if a.SeatIndex~=choice then
            a.SeatIndex = choice
            a:ForceNetUpdate()
        end
    end
end

local function boardPassengers(gs, edition)
    if (edition~="classic" and edition~="full") or not valid(gs) or gs.Phase~=1 or gs.SeatsTaken<=0 then return end
    local now = os.clock()
    if now<nextBoardingScan then return end
    nextBoardingScan = now+0.45
    local planes, active
    for _,a in ipairs(FindAllOf("TJPassenger") or {}) do
        if valid(a) and a.PState==2 and a.bSelected and a:HasAuthority() and id(a:GetWorld())==session then
            planes = planes or cabins(session)
            local plane, inside = locate(a, planes)
            -- In twin-plane mode the apron router owns the passenger until
            -- the aircraft is known. Reserve separately on each plane.
            if plane and (#planes==1 or inside) then
                plane.boarding = plane.boarding or {}
                plane.boarding[#plane.boarding+1] = a
                active = true
            end
        end
    end
    if not active then return end
    for _,s in ipairs(FindAllOf("TJStation") or {}) do
        if valid(s) and s.Kind==18 and s:HasAuthority() and id(s:GetWorld())==session then
            local parent = id(s:GetAttachParentActor())
            for _,plane in ipairs(planes) do
                if plane.boarding and parent==plane.id then plane.seats[#plane.seats+1] = s end
            end
        end
    end
    for _,plane in ipairs(planes) do
        if plane.boarding and #plane.seats>0 then reservePassengers(plane) end
    end
end

local function shuffle(a)
    for i=#a,2,-1 do
        local j = math.random(i)
        a[i], a[j] = a[j], a[i]
    end
end

local function releaseStandingHold(lock, pc, c)
    if lock.seat ~= 0 then return end
    if valid(pc) and id(pc)==lock.pc then
        if lock.ignoreServer then pcall(function() pc:SetIgnoreMoveInput(false) end) end
        if lock.ignoreClient then pcall(function() pc:ClientIgnoreMoveInput(false) end) end
    end
    if valid(c) and id(c)==lock.actor and id(c.Seat)==0 and not c.bLost then
        local m = c.CharacterMovement
        if lock.mode and m:IsValid() and m.MovementMode==0 then
            m:SetMovementMode(lock.mode, lock.custom)
            c:ForceNetUpdate()
        end
    end
end

local function holdStanding(pc, c)
    if not valid(c) or id(c.Seat)~=0 then return false end
    local m = c.CharacterMovement
    if not m or not m:IsValid() then return false end
    local lock = { pc=id(pc), actor=id(c), seat=0 }
    local ok, err = pcall(function()
        if m.MovementMode ~= 0 then
            lock.mode, lock.custom = m.MovementMode, m.CustomMovementMode
            m:StopMovementImmediately()
            m:SetMovementMode(0, 0)
        end
        if not pc:IsMoveInputIgnored() then
            pc:SetIgnoreMoveInput(true)
            lock.ignoreServer = true
        end
        if not pc:IsLocalController() then
            pc:ClientIgnoreMoveInput(true)
            lock.ignoreClient = true
        end
        c:ForceNetUpdate()
    end)
    if not ok then
        releaseStandingHold(lock, pc, c)
        print("[APBUTabLite] Could not hold standing player "..tostring(err).."\n")
        return false
    end
    locks[id(c)] = lock
    return true
end

local function reconcile(releaseAll, pcs)
    if not next(locks) then return end
    local byId, active = {}, {}
    for _,pc in ipairs(pcs) do byId[id(pc)] = pc end
    local oldCrew
    for key, lock in pairs(locks) do
        local pc = byId[lock.pc]
        local c = not releaseAll and pc and player(pc, session)
        local stillTargeted = c and liveAffected and liveAffected("seat", pc)
        if stillTargeted and id(c)==key and id(c.Seat)==lock.seat then
            active[key] = lock
        elseif lock.seat == 0 then
            if not pc then
                for _,p in ipairs(FindAllOf("TJPlayerController") or {}) do
                    if id(p)==lock.pc then pc=p; break end
                end
            end
            if valid(pc) and id(pc.Pawn)==key then c=pc.Pawn end
            if id(c)~=key then
                if not oldCrew then
                    oldCrew = {}
                    for _,a in ipairs(FindAllOf("TJCrew") or {}) do oldCrew[id(a)] = a end
                end
                c = oldCrew[key]
            end
            releaseStandingHold(lock, pc, c)
        end
    end
    locks = active
end

local function ensureHook()
    if hooked then return true end
    _G.__APBUSeatProtect = protect
    local ok, err = pcall(RegisterHook, "/Script/TrashJet.TJCrew:ServerInteract", protect)
    if ok then hooked = true; return true end
    print("[APBUTabLite] Seat lock hook unavailable "..tostring(err).."\n")
    return false
end

local function enforceForceSeated(controllers, announce)
    if not ensureHook() then return "Seat lock unavailable" end
    local planes
    local assigned, waiting = {}, {}
    local keptSeated = 0
    for _,pc in ipairs(controllers) do
        local c = player(pc, session)
        if c and liveAffected and liveAffected("seat", pc) then
            local curSeat = id(c.Seat)
            if curSeat ~= 0 then
                -- Already seated (including cockpit/cabin pilot seats): keep their seat unchanged and lock it!
                if not locks[id(c)] then
                    locks[id(c)] = { pc=id(pc), actor=id(c), seat=curSeat }
                    keptSeated = keptSeated + 1
                end
            elseif not locks[id(c)] then
                planes = planes or cabins(session)
                local plane, inside = locate(c, planes)
                local q = inside and assigned or waiting
                q[#q+1] = { pc=pc, c=c, plane=plane }
            end
        end
    end
    if #assigned+#waiting==0 then
        if announce then
            return keptSeated>0 and ("Force seated ON ("..keptSeated.." already seated kept)") or "Force seated ON (no standing targets)"
        end
        return nil
    end
    for _,s in ipairs(FindAllOf("TJStation") or {}) do
        if free(s) and id(s:GetWorld())==session then
            local plane, inside = locate(s, planes)
            if inside then plane.seats[#plane.seats+1] = s end
        end
    end
    shuffle(assigned)
    shuffle(waiting)
    for _,plane in ipairs(planes) do shuffle(plane.seats) end
    local count, standing = 0, 0
    local function allocate(row, terminal)
        local pc, c, plane = row.pc, row.c, row.plane
        if terminal and plane and #plane.seats==0 then
            for _,other in ipairs(planes) do
                if #other.seats>0 then plane=other; break end
            end
        end
        local seat = plane and table.remove(plane.seats)
        if free(seat) and occupy(pc, c, seat) then
            locks[id(c)] = { pc=id(pc), actor=id(c), seat=id(seat) }
            count = count + 1
        else
            if free(seat) then table.insert(plane.seats, 1, seat) end
            if holdStanding(pc, c) then standing = standing + 1 end
        end
    end
    for _,row in ipairs(assigned) do allocate(row, false) end
    for _,row in ipairs(waiting) do allocate(row, true) end
    print(string.format("[APBUTabLite] ForceSeated assigned=%d held=%d kept=%d\n", count, standing, keptSeated))
    return string.format("Force seated ON: seated %d, held %d, kept %d", count, standing, keptSeated)
end

local stockRoles={}
local function findCockpitPair(plane)
    local left, right
    for _,s in ipairs(FindAllOf("TJStation") or {}) do
        if valid(s) and id(s:GetWorld())==session and stockRoles[id(s)] then
            local q = s:K2_GetActorLocation()
            local dx, dy = q.X-plane.pos.X, q.Y-plane.pos.Y
            local x, y = dx*plane.co+dy*plane.si, dy*plane.co-dx*plane.si
            local parent = id(s:GetAttachParentActor())
            if ((parent==0 and not s.bHidden) or parent==plane.id) and math.abs(x-1153)<45 and math.abs(q.Z-plane.pos.Z)<45 then
                if math.abs(y+60)<35 then left = s
                elseif math.abs(y-60)<35 then right = s end
            end
        end
    end
    return left, right
end

local function activeHostPlane(hostPC)
    local planes = cabins(session)
    if #planes==0 then return nil end
    local hc = player(hostPC, session)
    if hc then
        local p = locate(valid(hc.Seat) and hc.Seat or hc, planes)
        if p then return p end
    end
    return planes[1]
end

local function findControllerByPs(psAddr, controllers)
    for _,pc in ipairs(controllers) do
        if valid(pc) and valid(pc.PlayerState) and id(pc.PlayerState)==psAddr then
            return pc
        end
    end
end

local function boardCockpitSeat(side, psAddr, controllers, hostPC)
    local targetPC = findControllerByPs(psAddr, controllers)
    local targetCrew = targetPC and player(targetPC, session) or nil
    if not targetCrew then return "Target player character unavailable" end
    local plane = activeHostPlane(hostPC)
    if not plane then return "No active aircraft" end
    local left, right = findCockpitPair(plane)
    local dest = (side=="left") and left or right
    local label = (side=="left") and "Pilot" or "Co-pilot"
    if not dest then return label.." cockpit seat unavailable" end

    local origSeat = targetCrew.Seat
    if id(origSeat)==id(dest) then
        return "Already in "..label.." cockpit seat"
    end

    local displaced = dest.Occupant
    local displacedPC = valid(displaced) and displaced.Controller or nil
    if id(displaced)~=0 and (not valid(displacedPC) or id(displaced.Seat)~=id(dest)) then
        return label.." cockpit seat busy"
    end

    -- If target was held stationary by standing lock, release hold first
    if locks[id(targetCrew)] and locks[id(targetCrew)].seat==0 then
        releaseStandingHold(locks[id(targetCrew)], targetPC, targetCrew)
        locks[id(targetCrew)] = nil
    end

    if valid(origSeat) and not standUp(targetCrew, origSeat) then
        return "Could not leave current seat"
    end

    -- Displace existing occupant cleanly to the game's normal cockpit aisle stand-up position!
    if valid(displaced) and id(displaced)~=0 then
        if not standUp(displaced, dest) then
            if valid(origSeat) then occupy(targetPC, targetCrew, origSeat) end
            return "Could not vacate "..label.." cockpit seat"
        end
    end

    if not occupy(targetPC, targetCrew, dest) then
        if valid(displacedPC) and valid(displaced) then occupy(displacedPC, displaced, dest) end
        if valid(origSeat) then occupy(targetPC, targetCrew, origSeat) end
        return "Could not enter "..label.." cockpit seat"
    end

    -- Keep seat lock synced if Force Seated is active for this target
    if seatLockActive and liveAffected and liveAffected("seat", targetPC) then
        locks[id(targetCrew)] = { pc=id(targetPC), actor=id(targetCrew), seat=id(dest) }
    end

    local pname = targetPC.PlayerState:GetPlayerName():ToString()
    if pname=="" then pname = "Player" end
    if valid(displacedPC) then
        return pname.." boarded "..label.." seat (previous pilot exited normally)"
    end
    return pname.." boarded "..label.." cockpit seat"
end

local function swapCockpitSeats(hostPC)
    local plane = activeHostPlane(hostPC)
    if not plane then return "No active aircraft" end
    local left, right = findCockpitPair(plane)
    if not left or not right then return "Cockpit seats unavailable" end
    local cL = valid(left.Occupant) and left.Occupant or nil
    local cR = valid(right.Occupant) and right.Occupant or nil
    local pcL = cL and valid(cL.Controller) and cL.Controller or nil
    local pcR = cR and valid(cR.Controller) and cR.Controller or nil
    if not cL and not cR then return "Both cockpit seats are empty" end

    if cL and not standUp(cL, left) then return "Could not vacate pilot seat" end
    if cR and not standUp(cR, right) then
        if cL and pcL then occupy(pcL, cL, left) end
        return "Could not vacate co-pilot seat"
    end

    local okL = (not cR) or (pcR and occupy(pcR, cR, left))
    local okR = (not cL) or (pcL and occupy(pcL, cL, right))
    if not okL or not okR then
        return "Swap partially completed"
    end
    if seatLockActive and liveAffected then
        if cR and pcR and liveAffected("seat", pcR) then locks[id(cR)] = { pc=id(pcR), actor=id(cR), seat=id(left) } end
        if cL and pcL and liveAffected("seat", pcL) then locks[id(cL)] = { pc=id(pcL), actor=id(cL), seat=id(right) } end
    end
    return "Swapped pilot and co-pilot"
end

local function ejectCockpitSeat(side, hostPC)
    local plane = activeHostPlane(hostPC)
    if not plane then return "No active aircraft" end
    local left, right = findCockpitPair(plane)
    local seat = (side=="left") and left or right
    local label = (side=="left") and "Pilot" or "Co-pilot"
    if not seat then return label.." cockpit seat unavailable" end
    local occ = valid(seat.Occupant) and seat.Occupant or nil
    if not occ then return label.." cockpit seat is empty" end
    local occPC = occ.Controller
    if valid(occPC) and (id(occPC)==id(hostPC) or occPC:IsLocalController()) then
        return "Skipped: Host cannot be ejected"
    end
    if not standUp(occ, seat) then
        return "Could not eject "..label.." pilot"
    end
    return label.." left the cockpit seat"
end

return function(state, cmds, gm, controllers, hostPC, isAffected)
    stockRoles = state and state.stockRoles or {}
    if not valid(gm) or not gm:HasAuthority() then
        reconcile(true, controllers or {})
        session, day = nil, nil
        seatLockActive, prevSeatLockActive = false, false
        liveHostPC, liveAffected = nil, nil
        return nil
    end
    local w = gm:GetWorld()
    local world = id(w)
    local gs = uvalid(w) and w.GameState
    local today = valid(gs) and gs.Day or nil
    local reset = (world ~= session) or (day ~= today)
    if reset then
        reconcile(true, controllers or {})
        session, day = world, today
        nextBoardingScan = 0
        prevSeatLockActive = false
    end

    liveHostPC = hostPC
    liveAffected = isAffected
    seatLockActive = state and state.toggles and state.toggles.seat == true or false

    local msg
    -- Process explicit cockpit commands first
    for _,cmd in ipairs(cmds or {}) do
        local psHex = cmd:match("^board_left (%x+)$")
        if psHex then
            msg = boardCockpitSeat("left", tonumber(psHex, 16), controllers, hostPC)
        else
            psHex = cmd:match("^board_right (%x+)$")
            if psHex then
                msg = boardCockpitSeat("right", tonumber(psHex, 16), controllers, hostPC)
            elseif cmd=="swap_lr" then
                msg = swapCockpitSeats(hostPC)
            elseif cmd=="eject_left" then
                msg = ejectCockpitSeat("left", hostPC)
            elseif cmd=="eject_right" then
                msg = ejectCockpitSeat("right", hostPC)
            end
        end
    end

    -- Handle Force Seated latching toggle
    if not seatLockActive then
        if prevSeatLockActive or next(locks) then
            reconcile(true, controllers)
            if prevSeatLockActive and not msg then msg = "Force seated OFF (all locks released)" end
        end
    else
        reconcile(false, controllers)
        local fmsg = enforceForceSeated(controllers, not prevSeatLockActive)
        if fmsg and not msg then msg = fmsg end
    end
    prevSeatLockActive = seatLockActive
    boardPassengers(gs, state and state.edition)
    return msg
end
