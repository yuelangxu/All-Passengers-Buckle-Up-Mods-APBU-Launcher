-- AirbusClassicMod (Classic Edition: Single Vanilla Plane + Special Seats ONLY)
-- Zero twin planes, zero extra tugs/trailers, zero warning WAVs, zero custom BET aerodynamics.
-- Keeps:
--   * 18 cabin outer-window drivable pilot seats (Kind 1/2) + multi-pilot YokeMixer
--   * 20 inner-aisle passenger seats (Kind 18)
--   * Invisible toilet seat (Kind 18, ToiletInvisible=1) + F7/F8 presets + safe exit
--   * Strict HOST_ACTIVE / VANILLA_PASSIVE guard, seated-safe AutoTeleportFallen

-- Unreal sets the working directory to the executable folder on Windows.
-- Keep Lua file and native loader arguments ASCII even in Unicode Steam libraries.
local MOD_DIR = "ue4ss/Mods/AirbusClassicMod/"
local probe = io.open(MOD_DIR .. "Scripts/main.lua", "rb")
if probe then
    probe:close()
else
    MOD_DIR = assert(debug.getinfo(1,"S").source:match("@?(.*[/\\])Scripts[/\\]"), "Missing mod folder")
end
local IPC_DIR = MOD_DIR .. "ipc\\"
local FROM_LUA_TMP = IPC_DIR .. "from_lua.tmp"
local FROM_LUA = IPC_DIR .. "from_lua.txt"
local TO_LUA = IPC_DIR .. "to_lua.txt"
local LOG_PATH = MOD_DIR .. "AirbusClassicMod.log"

local function Log(msg)
    local line = string.format("[%s] %s\n", os.date("%H:%M:%S"), tostring(msg))
    print("[AirbusClassicMod] " .. tostring(msg))
    local f = io.open(LOG_PATH, "a")
    if f then
        f:write(line)
        f:close()
    end
end


local coreDll = MOD_DIR .. "APBU_ClassicCore.dll"
local syncFlushFn = nil
local loader, loadErr = package.loadlib(coreDll, "luaopen_APBU_ClassicCore")
if not loader then
    Log("ERROR: APBU_ClassicCore unavailable or game build incompatible (requires 27809580). "..tostring(loadErr))
    return
end
local loaded, coreError=pcall(loader)
if not loaded then Log("ERROR: native startup failed "..tostring(coreError)); return end
syncFlushFn = package.loadlib(coreDll, "apbu_classic_sync_flush")
if not syncFlushFn then Log("ERROR: apbu_classic_sync_flush unavailable"); return end
Log("APBU_ClassicCore.dll loaded! ok=true / apbu_classic_sync_flush bound (build 27809580)")

-- Config defaults
local autoTeleportFallen = true
local fallTeleportDropZCm = 85.0

local toiletInvisible = true
local pilotSeatWeight = 0.50
local copilotSeatWeight = 0.50

local rowsX = { 590, 500, 410, 320, 230, 10, -80, -170, -260, -350 }
local pilotRowsX = { 545, 455, 365, 275, 185, -35, -125, -215, -305 }
local leftOuterY = -148.0
local leftInnerY = -78.0
local rightInnerY = 78.0
local rightOuterY = 148.0
local seatZ = 0.0
local pilotSeatZ = -20.0
local pilotSeatScale = { X = 0.95, Y = 0.78, Z = 0.90 }
local paxSeatScale = { X = 0.90, Y = 0.85, Z = 0.92 }
local toiletPresets = {
    { name = "Lavatory",    x = -650, y = 137, z = 0 },
    { name = "Mid-Aisle",   x = -200, y = 0,   z = 0 },
    { name = "Front-Cabin", x =  300, y = 0,   z = 0 },
    { name = "Right-Wing",  x = -100, y = 620, z = 0 },
}

local function ParseCsvNums(str)
    local t = {}
    for s in string.gmatch(str, "[^,%s]+") do
        local n = tonumber(s)
        if n then table.insert(t, n) end
    end
    return t
end

local function LoadConfig()
    local f = io.open(MOD_DIR .. "config.ini", "r")
    if not f then return end
    for line in f:lines() do
        local k, v = line:match("^%s*([%w_]+)%s*=%s*([^;]+)")
        if k and v then
            v = v:match("^%s*(.-)%s*$")
            if k == "AutoTeleportFallen" then autoTeleportFallen = (v == "1" or v == "true")
            elseif k == "FallTeleportDropZCm" then fallTeleportDropZCm = tonumber(v) or fallTeleportDropZCm
            elseif k == "ToiletInvisible" then toiletInvisible = (v == "1" or v == "true")
            elseif k == "PilotSeatWeight" then pilotSeatWeight = tonumber(v) or pilotSeatWeight
            elseif k == "CopilotSeatWeight" then copilotSeatWeight = tonumber(v) or copilotSeatWeight
            elseif k == "LeftOuterY" then leftOuterY = tonumber(v) or leftOuterY
            elseif k == "LeftInnerY" then leftInnerY = tonumber(v) or leftInnerY
            elseif k == "RightInnerY" then rightInnerY = tonumber(v) or rightInnerY
            elseif k == "RightOuterY" then rightOuterY = tonumber(v) or rightOuterY
            elseif k == "SeatZ" then seatZ = tonumber(v) or seatZ
            elseif k == "PilotSeatZ" then pilotSeatZ = tonumber(v) or pilotSeatZ
            elseif k == "RowsX" then
                local arr = ParseCsvNums(v)
                if #arr >= 1 then rowsX = arr end
            elseif k == "PilotRowsX" then
                local arr = ParseCsvNums(v)
                if #arr >= 1 then pilotRowsX = arr end
            elseif k == "PilotSeatScale" then
                local arr = ParseCsvNums(v)
                if #arr == 3 then pilotSeatScale = { X = arr[1], Y = arr[2], Z = arr[3] } end
            elseif k == "PaxSeatScale" then
                local arr = ParseCsvNums(v)
                if #arr == 3 then paxSeatScale = { X = arr[1], Y = arr[2], Z = arr[3] } end
            elseif k:match("^Preset(%d)$") then
                local idx = tonumber(k:match("^Preset(%d)$"))
                local arr = ParseCsvNums(v)
                if idx and #arr == 3 and toiletPresets[idx + 1] then
                    toiletPresets[idx + 1].x = arr[1]
                    toiletPresets[idx + 1].y = arr[2]
                    toiletPresets[idx + 1].z = arr[3]
                end
            end
        end
    end
    f:close()
    Log(string.format("Config loaded: autoTp=%s toiletInvis=%s",
        tostring(autoTeleportFallen), tostring(toiletInvisible)))
end
LoadConfig()
local cabinLayout = assert(loadfile(MOD_DIR .. "../APBUTabLite/Scripts/layout.lua"))()
local roofExit = assert(loadfile(MOD_DIR .. "../APBUTabLite/Scripts/roof_exit.lua"))()

-- Runtime state (strictly single plane!)
local COCKPIT_BULKHEAD_REL_X = 680.0
local seq = 0
local hostModeActive = false
local lastPassiveReason = nil
local activeWorldAddr = nil
local activePlaneActor = nil
local activePlaneAddr = 0
local setupDoneForPlaneAddr = 0
local crewHookSent = false
local toiletSeatActor = nil
local toiletSeatAddr = 0
local toiletPresetIdx = 0
local seatMeta = {}               -- [seatAddr] = { isToilet, relX, relY, kind }
local crewPrevSeat = {}           -- [crewAddr] = last seatMeta
local crewHomes = {}
local lastBack = { alive = false, host = false, hookCrew = false, air = false }

local function SafeIsValid(obj)
    if obj == nil then return false end
    local ok, valid = pcall(function() return obj:IsValid() end)
    return ok and (valid == true)
end

local function GetAddr(uobj)
    if not SafeIsValid(uobj) then return 0 end
    local ok, addr = pcall(function() return uobj:GetAddress() end)
    if ok and type(addr) == "number" then return addr end
    return 0
end

local function GetWorldLocation(actor)
    if not SafeIsValid(actor) then return nil end
    local ok, loc = pcall(function() return actor:K2_GetActorLocation() end)
    if ok and loc then return loc end
    return nil
end

local function SetWorldLocation(actor, x, y, z)
    if not SafeIsValid(actor) then return false end
    return pcall(function()
        actor:K2_SetActorLocation({ X = x, Y = y, Z = z }, false, {}, true)
    end)
end

local function SetActorScale(actor, sc)
    if not SafeIsValid(actor) or not sc then return end
    pcall(function() actor:SetActorScale3D(sc) end)
end

local function SetAlwaysRelevant(actor)
    if not SafeIsValid(actor) then return end
    pcall(function() actor.bAlwaysRelevant = true end)
end

local function UnwrapComp(c)
    if c == nil then return nil end
    local ok, u = pcall(function()
        if c.get then return c:get() end
        return c
    end)
    if ok then return u end
    return c
end

local function SafeReadNumProp(obj, prop, defaultVal)
    if not SafeIsValid(obj) then return defaultVal end
    local ok, v = pcall(function() return obj[prop] end)
    if ok and type(v) == "number" then return v end
    return defaultVal
end

local function WriteIpc(lines)
    seq = seq + 1
    local buf = { "SEQ " .. tostring(seq) }
    for _, l in ipairs(lines) do
        table.insert(buf, l)
    end
    table.insert(buf, "END")
    local payload = table.concat(buf, "\n") .. "\n"

    local f = io.open(FROM_LUA_TMP, "wb")
    if not f then return false end
    f:write(payload)
    f:flush()
    f:close()

    if syncFlushFn then
        local ok = pcall(syncFlushFn)
        if ok then return true end
    end

    pcall(function() os.remove(FROM_LUA) end)
    return os.rename(FROM_LUA_TMP, FROM_LUA) == true
end

local function ReadToLua()
    local f = io.open(TO_LUA, "rb")
    if not f then return lastBack end
    local data = f:read("*a")
    f:close()
    if not data or not data:find("\nEND", 1, true) then return lastBack end

    local res = { alive = false, host = false, hookCrew = false, air = false }
    for line in data:gmatch("[^\r\n]+") do
        if line == "ALIVE 1" then res.alive = true
        elseif line == "HOST 1" then res.host = true
        elseif line == "HOOK_CREW 1" then res.hookCrew = true
        elseif line:match("^PLANE ") then
            res.air = (line:match("air=(%d)") == "1")
            res.crash = (line:match("crash=(%d)") == "1")
        end
    end
    lastBack = res
    return res
end

local function IsAuthoritativeHostedMatch(planeActor)
    if SafeIsValid(FindFirstOf("TJMenuGameMode")) then return false, "menu" end
    if SafeIsValid(FindFirstOf("TJShowcaseGameMode")) then return false, "showcase" end
    if not SafeIsValid(FindFirstOf("TJGameMode")) then return false, "client_no_gamemode" end
    if not SafeIsValid(FindFirstOf("TJGameState")) then return false, "no_gamestate" end
    if SafeIsValid(planeActor) then
        local okAuth, hasAuth = pcall(function() return planeActor:HasAuthority() end)
        if okAuth and hasAuth == false then return false, "client_no_authority" end
    end
    return true, "host"
end

local function SetSeatIgnorePawnCollision(st)
    if not SafeIsValid(st) then return 0 end
    local updated = 0
    local function PatchClass(classPath)
        pcall(function()
            local cls = StaticFindObject(classPath)
            if not SafeIsValid(cls) then return end
            local comps = st:K2_GetComponentsByClass(cls)
            if not comps then return end
            local nComps = 0
            pcall(function() nComps = #comps end)
            for i = 1, nComps do
                local comp = UnwrapComp(comps[i])
                if SafeIsValid(comp) then
                    -- ECC_Pawn = 3, ECR_Ignore = 0 (preserves [E] Visibility/Camera trace!)
                    local okR = pcall(function() comp:SetCollisionResponseToChannel(3, 0) end)
                    if okR then updated = updated + 1 end
                end
            end
        end)
    end
    PatchClass("/Script/Engine.PrimitiveComponent")
    if updated == 0 then
        PatchClass("/Script/Engine.StaticMeshComponent")
        PatchClass("/Script/Engine.ShapeComponent")
    end
    return updated
end

local function HideStationVisualMeshes(st)
    if not SafeIsValid(st) then return 0 end
    local hidden = 0
    pcall(function()
        local smcClass = StaticFindObject("/Script/Engine.StaticMeshComponent")
        if not SafeIsValid(smcClass) then return end
        local comps = st:K2_GetComponentsByClass(smcClass)
        if not comps then return end
        local nComps = 0
        pcall(function() nComps = #comps end)
        for i = 1, nComps do
            local comp = UnwrapComp(comps[i])
            if SafeIsValid(comp) then
                pcall(function() comp:SetVisibility(false, true) end)
                pcall(function() comp:SetHiddenInGame(true, true) end)
                pcall(function() comp:SetCollisionEnabled(0) end)
                hidden = hidden + 1
            end
        end
    end)
    return hidden
end

local function RepositionStationAtRel(st, planeActor, relX, relY, relZ, scale, yaw, pitch, roll)
    if not SafeIsValid(st) or not SafeIsValid(planeActor) then return false end
    pcall(function() st:K2_AttachToActor(planeActor, FName("None"), 1, 1, 1, false) end)
    pcall(function() st:K2_SetActorRelativeLocation({ X = relX, Y = relY, Z = relZ }, false, {}, true) end)
    local rotated = pcall(function()
        st:K2_SetActorRelativeRotation({ Pitch = pitch or 0, Yaw = yaw or 0, Roll = roll or 0 }, false, {}, true)
    end)
    if not rotated then Log("WARN: Station rotation failed") end
    if scale then SetActorScale(st, scale) end
    if yaw ~= nil then
        -- Replicate the attachment transform to guests, including non-default facing.
        pcall(function() st:SetReplicateMovement(true) end)
        pcall(function() st:ForceNetUpdate() end)
    end
    return true
end

local function SpawnStationAtRel(world, stationClass, planeActor, relX, relY, relZ, kind, scale, label, ipcLines, weight, yaw, pitch, roll)
    local pLoc = GetWorldLocation(planeActor) or { X = 0, Y = 0, Z = 0 }
    local ok, st = pcall(function()
        return world:SpawnActor(stationClass, { X = pLoc.X + relX, Y = pLoc.Y + relY, Z = pLoc.Z + relZ },
            { Pitch = 0, Yaw = 0, Roll = 0 })
    end)
    if not ok or not SafeIsValid(st) then
        Log("WARN: SpawnActor failed for " .. tostring(label))
        return nil
    end
    pcall(function() st.Kind = kind end)
    SetAlwaysRelevant(st)
    RepositionStationAtRel(st, planeActor, relX, relY, relZ, scale, yaw, pitch, roll)
    local sAddr = GetAddr(st)
    if sAddr ~= 0 then
        seatMeta[sAddr] = { isToilet = false, relX = relX, relY = relY, relZ = relZ, kind = kind, yaw = yaw or 0 }
        if (kind == 1 or kind == 2) and ipcLines then
            table.insert(ipcLines, string.format("MAP_SEAT %x %.2f", sAddr, weight or 0.50))
        end
    end
    return st
end

-- Determine exits in aircraft coordinates even after the aircraft turns.
local function planeXY(plane,loc,origin)
    local yaw = math.rad(plane:K2_GetActorRotation().Yaw)
    local co,si = math.cos(yaw),math.sin(yaw)
    local dx,dy = loc.X-origin.X,loc.Y-origin.Y
    return dx*co+dy*si,dy*co-dx*si,co,si
end

local function InferSeatMeta(seatActor)
    if not SafeIsValid(seatActor) then return nil end
    local a = GetAddr(seatActor)
    if a ~= 0 and seatMeta[a] then return seatMeta[a] end
    local kind = SafeReadNumProp(seatActor, "Kind", 0)
    local relX, relY = 0.0, 0.0
    local pl = GetWorldLocation(activePlaneActor)
    local sl = GetWorldLocation(seatActor)
    if pl and sl then
        relX,relY = planeXY(activePlaneActor,sl,pl)
    end
    local meta = { isToilet = (a ~= 0 and a == toiletSeatAddr), relX = relX, relY = relY, kind = kind }
    if a ~= 0 then seatMeta[a] = meta end
    return meta
end

local delayed={}
local function ScheduleGameThreadDelay(seconds,fn)
    delayed[#delayed+1]={at=os.clock()+seconds,fn=fn}
end
local function BuildCabinLayoutForSinglePlane(world, planeActor, ipcLines)
    local stationClass = StaticFindObject("/Script/TrashJet.TJStation")
    if not SafeIsValid(stationClass) then
        Log("ERROR: /Script/TrashJet.TJStation class not found!")
        return
    end

    local pLoc = GetWorldLocation(planeActor) or { X = 0, Y = 0, Z = 0 }
    local nativePaxSeats, lavDoor = {}, nil
    for _, st in ipairs(FindAllOf("TJStation") or {}) do
        if SafeIsValid(st) then
            local kind = SafeReadNumProp(st, "Kind", 0)
            if kind == 18 then
                local sl = GetWorldLocation(st)
                if sl and math.abs(sl.X - pLoc.X) < 1200.0 and math.abs(sl.Y - pLoc.Y) < 400.0 then
                    table.insert(nativePaxSeats, st)
                end
            elseif kind == 22 then
                local sl = GetWorldLocation(st)
                if sl and math.abs(sl.X-pLoc.X+580)<5 and math.abs(sl.Y-pLoc.Y-60.5)<5 then
                    lavDoor = st
                end
            elseif kind == 1 or kind == 2 then
                local sa = GetAddr(st)
                if sa ~= 0 then
                    local sl = GetWorldLocation(st)
                    local rx = sl and (sl.X - pLoc.X) or 800.0
                    local ry = sl and (sl.Y - pLoc.Y) or 0.0
                    seatMeta[sa] = { isToilet = false, relX = rx, relY = ry, kind = kind }
                    local w = (kind == 1) and pilotSeatWeight or copilotSeatWeight
                    table.insert(ipcLines, string.format("MAP_SEAT %x %.2f", sa, w))
                end
            end
        end
    end

    local plan = cabinLayout.forHost(MOD_DIR, Log, rowsX, pilotRowsX, leftInnerY, rightInnerY, leftOuterY, rightOuterY)
    cabinLayout.adjustCockpit(plan,planeActor,seatMeta,Log)
    local pendingCollision = {}
    local targetPaxCoords = plan.passengers
    local placedPax = 0
    for i, tc in ipairs(targetPaxCoords) do
        local st = nativePaxSeats[i]
        if SafeIsValid(st) then
            RepositionStationAtRel(st, planeActor, tc.x, tc.y, tc.z or seatZ, cabinLayout.seatScale(tc,paxSeatScale),
                plan.custom and tc.yaw or nil, tc.pitch, tc.roll)
            SetAlwaysRelevant(st)
            placedPax = placedPax + 1
        else
            st = SpawnStationAtRel(world, stationClass, planeActor, tc.x, tc.y, tc.z or seatZ, 18,
                cabinLayout.seatScale(tc,paxSeatScale), "Pax_" .. i, ipcLines, 1.0,
                plan.custom and tc.yaw or nil, tc.pitch, tc.roll)
            if st then placedPax = placedPax + 1 end
        end
        if SafeIsValid(st) then
            local a = GetAddr(st)
            if a ~= 0 then seatMeta[a] = { isToilet = false, relX = tc.x, relY = tc.y, kind = 18, yaw = tc.yaw, relZ = tc.z or seatZ } end
            cabinLayout.applySeatFlags(st,tc,seatMeta[a],SetSeatIgnorePawnCollision,pendingCollision)
        end
    end
    local removedExtra = 0
    for i = #targetPaxCoords + 1, #nativePaxSeats do
        local extra = nativePaxSeats[i]
        if SafeIsValid(extra) then
            local okD = pcall(function() extra:K2_DestroyActor() end)
            if not okD then HideStationVisualMeshes(extra) end
            removedExtra = removedExtra + 1
        end
    end

    local spawnedPilots = 0
    local pilotNoColComps = 0
    for r, tc in ipairs(plan.pilots) do
        local weight = 0.50
        local scale = cabinLayout.seatScale(tc,pilotSeatScale)
        local z = cabinLayout.addedPilotZ(tc,scale,pilotSeatZ,paxSeatScale)
        local st = SpawnStationAtRel(world, stationClass, planeActor, tc.x, tc.y, z,
            tc.kind, scale, "CabinPilot_" .. r, ipcLines, weight,
            plan.custom and tc.yaw or nil, tc.pitch, tc.roll)
        if st then
            spawnedPilots = spawnedPilots + 1
            pilotNoColComps = pilotNoColComps + cabinLayout.applySeatFlags(st,tc,seatMeta[GetAddr(st)],
                SetSeatIgnorePawnCollision,pendingCollision)
        end
    end
    if placedPax ~= #plan.passengers or spawnedPilots ~= #plan.pilots then
        Log(string.format("WARN: Cabin seat count mismatch: passengers=%d/%d pilots=%d/%d",
            placedPax, #plan.passengers, spawnedPilots, #plan.pilots))
    end
    if #pendingCollision > 0 then
        ScheduleGameThreadDelay(0.5, function()
                for _, ps in ipairs(pendingCollision) do SetSeatIgnorePawnCollision(ps) end
            end)
        ScheduleGameThreadDelay(1.5, function()
                for _, ps in ipairs(pendingCollision) do SetSeatIgnorePawnCollision(ps) end
            end)
    end

    cabinLayout.applyExtras(MOD_DIR, plan, planeActor, Log)
    cabinLayout.addStations(plan,planeActor,function(i,obj,kind,z,scale)
        return SpawnStationAtRel(world,stationClass,planeActor,obj.x,obj.y,z,kind,scale,
            "Fixture_"..i,ipcLines,0.0,obj.yaw,obj.pitch,obj.roll)
    end,seatMeta,ipcLines,Log)

    -- A hidden passenger station supplies the interaction point for the real toilet.
    local tp = cabinLayout.placeLavatory(plan.lavatory, planeActor, lavDoor, toiletPresets[toiletPresetIdx + 1], Log)
    local toilet = plan.canSit~=false and SpawnStationAtRel(world, stationClass, planeActor, tp.x, tp.y, tp.z, 18, { X = 0.5, Y = 0.5, Z = 0.5 }, "ToiletSeat", ipcLines, 0.0, tp.yaw)
    if toilet and SafeIsValid(toilet) then
        toiletSeatActor = toilet
        toiletSeatAddr = GetAddr(toilet)
        if toiletSeatAddr ~= 0 then
            seatMeta[toiletSeatAddr] = { isToilet = true, relX = tp.x, relY = tp.y, kind = 18, yaw = tp.yaw }
            table.insert(ipcLines, string.format("MAP_TOILET %x", toiletSeatAddr))
        end
        if toiletInvisible then
            pcall(function() toilet:SetActorHiddenInGame(true) end)
            local hNow = HideStationVisualMeshes(toilet)
            Log("Toilet seat hidden (localMeshes=" .. tostring(hNow) .. ")")
            ScheduleGameThreadDelay(0.5, function()
                    if SafeIsValid(toilet) then
                        pcall(function() toilet:SetActorHiddenInGame(true) end)
                        HideStationVisualMeshes(toilet)
                    end
            end)
            ScheduleGameThreadDelay(1.5, function()
                    if SafeIsValid(toilet) then
                        pcall(function() toilet:SetActorHiddenInGame(true) end)
                        HideStationVisualMeshes(toilet)
                    end
            end)
        end
    end

    Log(string.format("Classic single-plane cabin built: %d pax seats (removed %d extra), %d cabin pilot seats (noCol=%d), %d original toilet seat (invis=%s)",
        placedPax, removedExtra, spawnedPilots, pilotNoColComps, toilet and 1 or 0, tostring(toiletInvisible)))
end

local function CheckCrewSeatExits(crews)
    if not SafeIsValid(activePlaneActor) or not crews then return end
    local pl = GetWorldLocation(activePlaneActor)
    if not pl then return end
    for _, c in ipairs(crews) do
        if SafeIsValid(c) then
            local cAddr = GetAddr(c)
            if cAddr ~= 0 then
                local curSeat = nil
                pcall(function() curSeat = c.Seat end)
                if SafeIsValid(curSeat) then
                    local meta = InferSeatMeta(curSeat)
                    if meta and (meta.kind == 1 or meta.kind == 2 or meta.kind == 18) then
                        crewPrevSeat[cAddr] = meta
                    else
                        crewPrevSeat[cAddr] = nil
                    end
                elseif crewPrevSeat[cAddr] ~= nil then
                    local prev = crewPrevSeat[cAddr]
                    crewPrevSeat[cAddr] = nil
                    local cl = GetWorldLocation(c)
                    local x,y,co,si = planeXY(activePlaneActor,cl or pl,pl)
                    local tx = (prev.relX > 760.0) and (prev.relX - 75.0) or math.max(-650.0, math.min(680.0, prev.relX))
                    if prev.exterior and math.abs(prev.relY)<=185 then
                        roofExit(c,prev,pl,cl,co,si,SetWorldLocation)
                    elseif prev.exterior then
                        local aisle = math.min(590,prev.relX)
                        SetWorldLocation(c,pl.X+aisle*co,pl.Y+aisle*si,pl.Z+95)
                    elseif prev.isToilet then
                        local fx, fy = cabinLayout.toiletExit(prev)
                        SetWorldLocation(c,pl.X+fx*co-fy*si,pl.Y+fx*si+fy*co,pl.Z+95.0)
                        Log(string.format("Corrected toilet exit -> lavatory front (rel %.0f, %.0f, 95)", fx, fy))
                    elseif cl then
                        local isOuterWindow = (prev.relX < COCKPIT_BULKHEAD_REL_X) and (math.abs(prev.relY) >= 120.0)
                        local outside = (math.abs(y) > 185.0) or (cl.Z < pl.Z - 40.0) or (math.abs(x) > 1250.0)
                        local pinched = isOuterWindow and (math.abs(y) > 135.0)
                        if outside or pinched then
                            SetWorldLocation(c,pl.X+tx*co,pl.Y+tx*si,pl.Z+95.0)
                            Log(string.format("Corrected outer-seat exit -> center aisle (rel %.0f, 0, 95)", tx))
                        end
                    end
                end
            end
        end
    end
end

local recovery = dofile(MOD_DIR .. "Scripts/crew_recovery.lua")(SafeIsValid,GetAddr,GetWorldLocation,Log)
local function CheckAutoTeleportFallen(crews,back)
    if not autoTeleportFallen or not hostModeActive or not SafeIsValid(activePlaneActor) then return end
    recovery.tick(FindAllOf("TJPlayerController") or {},crews,{{actor=activePlaneActor}},
        {{airborne=back.air,crash=back.crash}},crewHomes,function() return 1 end,fallTeleportDropZCm)
end

local function ResetLuaState()
    activeWorldAddr = nil
    activePlaneActor = nil
    activePlaneAddr = 0
    setupDoneForPlaneAddr = 0
    toiletSeatActor = nil
    toiletSeatAddr = 0
    seatMeta = {}
    crewPrevSeat = {}
    crewHomes = {}
    delayed={}
    recovery.reset()
    crewHookSent = false
    WriteIpc({ "HOST_MODE 0", "RESET" })
end

local function ResolveLocalCrew()
    for _, pc in ipairs(FindAllOf("TJPlayerController") or {}) do
        if SafeIsValid(pc) then
            local okLoc, isLoc = pcall(function() return pc:IsLocalController() end)
            if okLoc and isLoc == true then
                local pawn = nil
                pcall(function() pawn = pc.Pawn end)
                if SafeIsValid(pawn) then return pawn end
            end
        end
    end
    return nil
end

local function TickClassic()
    local plane = FindFirstOf("TJPlane")
    local isHost, reason = IsAuthoritativeHostedMatch(plane)
    if not isHost or not SafeIsValid(plane) then
        if hostModeActive or lastPassiveReason ~= reason then
            hostModeActive = false
            lastPassiveReason = reason
            ResetLuaState()
            Log("VANILLA_PASSIVE (" .. tostring(reason) .. ") - single-plane classic mod idle")
        end
        return
    end

    hostModeActive = true
    lastPassiveReason = nil
    local pAddr = GetAddr(plane)
    local world = nil
    pcall(function() world = plane:GetWorld() end)
    local wAddr = GetAddr(world)

    if (activeWorldAddr ~= nil and wAddr ~= activeWorldAddr) or
       (setupDoneForPlaneAddr ~= 0 and pAddr ~= setupDoneForPlaneAddr) then
        Log("World or plane changed -> resetting Classic seat layout state")
        ResetLuaState()
        hostModeActive = true
    end
    activeWorldAddr = wAddr
    activePlaneActor = plane
    activePlaneAddr = pAddr

    local phase = SafeReadNumProp(world.GameState,"Phase",0)
    local ipcLines = { "HOST_MODE 1", string.format("REG_PLANE %x", pAddr), "FLIGHT_PHASE "..tostring(phase) }

    local crews = FindAllOf("TJCrew") or {}
    local localCrew = ResolveLocalCrew()
    if SafeIsValid(localCrew) then
        table.insert(ipcLines, string.format("SET_LOCAL_CREW %x", GetAddr(localCrew)))
    end

    if (not lastBack.hookCrew) and #crews > 0 and SafeIsValid(crews[1]) then
        local cAddr = GetAddr(crews[1])
        if cAddr ~= 0 then
            table.insert(ipcLines, string.format("HOOK_CREW %x", cAddr))
        end
    end

    if setupDoneForPlaneAddr ~= pAddr and SafeIsValid(world) then
        setupDoneForPlaneAddr = pAddr
        BuildCabinLayoutForSinglePlane(world, plane, ipcLines)
    end

    WriteIpc(ipcLines)
    local back = ReadToLua()
    CheckCrewSeatExits(crews)
    CheckAutoTeleportFallen(crews, back)
end

local function RunSingleGameThreadTick()
    cabinLayout.checkTrolleys()
    if cabinLayout.cargo and cabinLayout.cargo.tick then cabinLayout.cargo.tick() end
    for i=#delayed,1,-1 do
        if os.clock()>=delayed[i].at then
            local task=table.remove(delayed,i)
            local ok,err=pcall(task.fn)
            if not ok then Log("Delayed task error: "..tostring(err)) end
        end
    end
    local ok, err=pcall(TickClassic)
    if not ok then Log("TickClassic error: "..tostring(err)) end
    ExecuteWithDelay(50,function() ExecuteInGameThread(RunSingleGameThreadTick) end)
end
ExecuteWithDelay(50,function() ExecuteInGameThread(RunSingleGameThreadTick) end)
Log("AirbusClassicMod started (Classic Edition: single vanilla plane + special seats ONLY)")
