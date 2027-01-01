-- AirbusChaosMod (UE4SS v4.0.0 + APBU_AirbusCore.dll)
-- For ALL PASSENGERS BUCKLE UP Demo (TrashJet, UE 5.8)

-- Unreal sets the working directory to the executable folder on Windows.
-- Keep Lua file and native loader arguments ASCII even in Unicode Steam libraries.
local MOD_DIR = "ue4ss/Mods/AirbusChaosMod/"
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
local LOG_PATH = MOD_DIR .. "AirbusChaosMod.log"

local function Log(msg)
    local line = string.format("[%s] %s\n", os.date("%H:%M:%S"), tostring(msg))
    print("[AirbusChaosMod] " .. tostring(msg))
    local f = io.open(LOG_PATH, "a")
    if f then
        f:write(line)
        f:close()
    end
end


-- Load native C++17 core DLL into game process (zero UE4SS ABI dependency!)
local coreDll = MOD_DIR .. "APBU_AirbusCore.dll"
local syncFlushFn = nil
local loader, loadErr = package.loadlib(coreDll, "luaopen_APBU_AirbusCore")
if not loader then
    Log("ERROR: APBU_AirbusCore unavailable or game build incompatible (requires 27809580). "..tostring(loadErr))
    return
end
local loaded, coreError=pcall(loader)
if not loaded then Log("ERROR: native startup failed "..tostring(coreError)); return end
syncFlushFn = package.loadlib(coreDll, "apbu_sync_flush")
if not syncFlushFn then Log("ERROR: apbu_sync_flush unavailable"); return end
Log("APBU_AirbusCore.dll loaded! ok=true / apbu_sync_flush bound (build 27809580)")

-- Config defaults
local twinEnabled = true
local fallTeleportDropZCm = 85.0
local planeLateralOffsetCm = 2550.0
local apronShiftYCm = 3400.0
local personMassKg = 85.0
local passengerMassKg = 78.0
local autoTrimEnabled = false
local baseEmptyMassKg = 24500.0
local toiletInvisible = true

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

local function ParseCsvNums(str)
    local t = {}
    for s in string.gmatch(str, "[^,%s]+") do
        local n = tonumber(s)
        if n then table.insert(t, n) end
    end
    return t
end

local function LoadConfigLua()
    local f = io.open(MOD_DIR .. "config.ini", "r")
    if not f then return end
    for line in f:lines() do
        local k, v = line:match("^%s*([%w_]+)%s*=%s*([^;]+)")
        if k and v then
            v = v:match("^%s*(.-)%s*$")
            if k == "FallTeleportDropZCm" then fallTeleportDropZCm = tonumber(v) or fallTeleportDropZCm
            elseif k == "TwinPlanes" then twinEnabled = (v == "1" or v == "true")
            elseif k == "PlaneLateralOffsetCm" then planeLateralOffsetCm = tonumber(v) or planeLateralOffsetCm
            elseif k == "ApronShiftYCm" then apronShiftYCm = tonumber(v) or apronShiftYCm
            elseif k == "PersonMassKg" then personMassKg = tonumber(v) or personMassKg
            elseif k == "PassengerMassKg" then passengerMassKg = tonumber(v) or passengerMassKg
            elseif k == "AutoTrim" then autoTrimEnabled = (v == "1" or v == "true")
            elseif k == "ToiletInvisible" then toiletInvisible = (v == "1" or v == "true")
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
            end
        end
    end
    f:close()
    Log(string.format("Config loaded: twin=%s autoTrim=%s crewKg=%.1f paxKg=%.1f toiletInvis=%s offset=%.0f",
        tostring(twinEnabled), tostring(autoTrimEnabled), personMassKg, passengerMassKg, tostring(toiletInvisible), planeLateralOffsetCm))
end
LoadConfigLua()
local cabinLayout = assert(loadfile(MOD_DIR .. "../APBUTabLite/Scripts/layout.lua"))()
local roofExit = assert(loadfile(MOD_DIR .. "../APBUTabLite/Scripts/roof_exit.lua"))()

-- Runtime state
local seq = 0
local setupStage = 0              -- 0=idle, 1=Plane#1 registered & awaiting C++ ACK, 2=twin ready
local setupDoneForWorld = nil
local phase1WorldAddr = nil
local phase1ResetSentForWorld = nil
local phase1AckLogged = false
local phase2AckLogged = false
local hostModeActive = false
local lastPassiveReason = nil
local planes = {}                 -- { actor, addr, baseLatM, baseLoc }
local registeredStations = {}     -- [addr] = planeIdx0 (0 or 1) for ACK-driven retry
local registeredStationCount = 0
local registeredSeats = {}        -- [addr] = { planeIdx0 = 0|1, weight = number }
local registeredVtbls = {}        -- { { kind = "...", addr = ... }, ... }
local lastStationAuditTick = 0
local toiletStations = {}         -- [1]=Plane#1 toilet seat, [2]=Plane#2
local toiletSeatAddrs = {}        -- [addr]=true
local seatMeta = {}               -- [seatAddr] = { planeIdx, isToilet, relX, relY, kind }
local crewPrevSeat = {}           -- [crewAddr] = last occupied seatMeta
local crewHomePlane = {}          -- [crewAddr] = 1 or 2 (tracks active plane across jumps/evac)
local recovery


local lastOtherHiddenState = {}   -- [planeIdx] = bool (avoid redundant SetActorHiddenInGame)
local planePaxSeats = {}          -- [1]={seatActors...}, [2]={seatActors...}
local planePaxSeatAddrs = {}      -- [1]={[addr]=true}, [2]={[addr]=true}
local paxAssignedPlane = {}       -- [paxAddr] = 1 or 2
local paxBoardedPlane = {}        -- [paxAddr] = 1 or 2 (locked once inside cabin)
local paxLobbySpot = {}           -- [paxAddr] = { X, Y, Z }
local paxRouteSent = {}           -- [paxAddr] = targetPlane (0=lobby, 1=Plane#1 arch, 2=Plane#2 cabin)
local paxAssignCounter = 0
local planeAttachedStations = { [1] = {}, [2] = {} }
local planeAttachedItems = { [1] = {}, [2] = {} }
local planeAttachedHazards = { [1] = {}, [2] = {} }
local itemOwnerPlane = {}         -- [itemAddr] = 1 or 2
local hazardOwnerPlane = {}       -- [hzAddr] = 1 or 2
local plane2ToolClosetClonedForDay = false
local prevGamePhase = -1
local airportContext = {}
local pendingNextDayAfterCrash = false
local p1BaseLoc = { X = 0, Y = 0, Z = 0 }
local gameThreadDelayedTasks = {} -- pure game-thread delayed queue (replaces concurrent ExecuteWithDelay timers!)

local function ScheduleGameThreadDelay(delaySec, fn)
    table.insert(gameThreadDelayedTasks, { due = os.clock() + (delaySec or 0.0), fn = fn })
end

local function DrainGameThreadDelayedTasks()
    if #gameThreadDelayedTasks == 0 then return end
    local nowClock = os.clock()
    local dueList = {}
    local keep = {}
    for _, task in ipairs(gameThreadDelayedTasks) do
        if nowClock >= task.due then
            table.insert(dueList, task.fn)
        else
            table.insert(keep, task)
        end
    end
    gameThreadDelayedTasks = keep
    for _, fn in ipairs(dueList) do
        local ok, err = pcall(fn)
        if not ok then
            Log("WARN: delayed game-thread task error: " .. tostring(err))
        end
    end
end
local lastBack = {
    alive = false,
    host = false,
    hooksCrew = false,
    hooksPC = false,
    hooksPlane = false,
    hooksSteam = false,
    fleetCount = 0,
    mappedStations = 0,
    tmLocal = 0,
    tmOtherHide = false,
    tmOtherDist = 0.0,
    cmds = {},
    planes = {},
}
local lastItemScanTick = 0
local lastHazardAuditTick = 0
local stairTruckComp1 = nil
local stairTruckRot1 = { Pitch = 0, Yaw = 0, Roll = 0 }
local stairTruckActor2 = nil
local stairTruckOffset = { X = 860.0, Y = -219.0, Z = -160.0 }
local toiletPresetIdx = 0
local toiletPresets = {
    { name = "Lavatory",    x = -650, y = 137, z = 0 },
    { name = "Mid-Aisle",   x = -200, y = 0,   z = 0 },
    { name = "Front-Cabin", x =  300, y = 0,   z = 0 },
    { name = "Right-Wing",  x = -100, y = 620, z = 0 },
}
local fallbackWarnQueue = {}
local pendingTrimQueue = {}
local lastTestWarnTime = 0
local teleportCount = 0
local evacCount = 0
local pendingPhase2Ipc = {}
local pendingHazardMapIpc = {}
local lastProcessedCmdId = 0
local lastSyncedContractKey = nil
local COCKPIT_BULKHEAD_REL_X = 680.0
local AIRPORT_ONLY_KINDS = {
    [23] = true, -- Contract (CHOOSE A FLIGHT screen)
    [24] = true, -- StartBoarding
    [25] = true, -- Shop
    [26] = true, -- CargoOffer
    [32] = true, -- Tug
    [35] = true, -- FreightDesk
}

local DOOR_STATION_KINDS = {
    [7]  = true, -- CabinDoor
    [8]  = true, -- ExitHatch (Side 0 + Side 1)
    [9]  = true, -- Hatch
    [10] = true, -- CargoRamp
}

-- Deliverable 5: Explicit fixed tool-closet & galley equipment whitelist (NEVER Kind=20..24 passenger luggage!)
local TOOL_CLOSET_WHITELIST = {
    [1]  = true, -- Extinguisher
    [2]  = true, -- Hammer / wrench / tool
    [3]  = true, -- Tape (duct tape)
    [4]  = true, -- Mop
    [8]  = true, -- Coffee pot
    [9]  = true, -- Soda
    [10] = true, -- BarfBag
    [11] = true, -- Pillow
    [12] = true, -- TrashCan
    [35] = true, -- Trolley
    [45] = true, -- Broom
    [46] = true, -- Blaster
    [47] = true, -- Magnet
    [49] = true, -- DoorPatch (patch kit)
    [50] = true, -- RoboVac
    [51] = true, -- Blower
    [52] = true, -- Lullaby darts
    [53] = true, -- Megaphone
}

local function GetAddr(uobj)
    if not uobj or not uobj:IsValid() then return 0 end
    local ok, addr = pcall(function() return uobj:GetAddress() end)
    if ok and type(addr) == "number" then return addr end
    return 0
end

local function SafeReadNumProp(obj, prop, defaultVal)
    if not obj then return defaultVal end
    local ok, v = pcall(function() return obj[prop] end)
    if ok and type(v) == "number" then return v end
    return defaultVal
end

local function RegisterStationMapping(stAddr, planeIdx0, ipcLines)
    if not stAddr or stAddr == 0 or (planeIdx0 ~= 0 and planeIdx0 ~= 1) then return end
    if registeredStations[stAddr] == nil then
        registeredStationCount = registeredStationCount + 1
    end
    registeredStations[stAddr] = planeIdx0
    if ipcLines then
        table.insert(ipcLines, string.format("MAP_STATION %x %d", stAddr, planeIdx0))
    end
end

local function RegisterSeatMapping(stAddr, planeIdx0, weight, ipcLines)
    if not stAddr or stAddr == 0 or (planeIdx0 ~= 0 and planeIdx0 ~= 1) then return end
    RegisterStationMapping(stAddr, planeIdx0, ipcLines)
    local w = weight or 0.50
    registeredSeats[stAddr] = { planeIdx0 = planeIdx0, weight = w }
    if ipcLines then
        table.insert(ipcLines, string.format("MAP_SEAT %x %d %.2f", stAddr, planeIdx0, w))
    end
end

local function WriteIpc(lines)
    seq = seq + 1
    local buf = { "SEQ " .. tostring(seq) }
    for _, l in ipairs(lines) do
        table.insert(buf, l)
    end
    table.insert(buf, "END")
    local payload = table.concat(buf, "\n") .. "\n"

    -- Stage to temp file first so C++ never observes a truncated from_lua.txt
    local staged = false
    for attempt = 1, 2 do
        local f = io.open(FROM_LUA_TMP, "wb")
        if f then
            f:write(payload)
            f:flush()
            f:close()
            staged = true
            break
        end
    end
    if not staged then return false end

    if syncFlushFn then
        -- Synchronous in-process flush: atomically replaces from_lua.txt via MoveFileExA,
        -- executes every command immediately, and refreshes to_lua.txt before returning!
        local ok = pcall(syncFlushFn)
        if ok then return true end
    end

    -- Fallback atomic replace if apbu_sync_flush is unavailable
    pcall(function() os.remove(FROM_LUA) end)
    local okRen = os.rename(FROM_LUA_TMP, FROM_LUA)
    if okRen then return true end
    local f2 = io.open(FROM_LUA, "wb")
    if f2 then
        f2:write(payload)
        f2:flush()
        f2:close()
        return true
    end
    return false
end

local function ReadToLua()
    local res = {
        alive = false,
        host = false,
        hooksCrew = false,
        hooksPC = false,
        hooksPlane = false,
        hooksSteam = false,
        fleetCount = 0,
        mappedStations = 0,
        tmLocal = 0,
        tmOtherHide = false,
        tmOtherDist = 0.0,
        cmds = {},
        planes = {},
    }
    local f = io.open(TO_LUA, "r")
    if not f then return res end
    for line in f:lines() do
        if line:sub(1, 5) == "ALIVE" then
            res.alive = true
        elseif line:sub(1, 5) == "HOST=" then
            res.host = (line:match("HOST=(%d)") == "1")
        elseif line:sub(1, 16) == "MAPPED_STATIONS=" then
            res.mappedStations = tonumber(line:match("MAPPED_STATIONS=(%d+)")) or 0
        elseif line:sub(1, 4) == "CMD " then
            local idStr, body = line:match("^CMD (%d+) (.+)$")
            if idStr and body then
                table.insert(res.cmds, { id = tonumber(idStr), text = body })
            else
                table.insert(res.cmds, { id = 0, text = line:sub(5) })
            end
        elseif line:sub(1, 6) == "PLANE " then
            local idx = line:match("PLANE (%d+)")
            local spd = line:match("spd=([%-%d%.]+)")
            local alt = line:match("alt=([%-%d%.]+)")
            local dx = line:match("dx=([%-%d%.]+)")
            local dy = line:match("dy=([%-%d%.]+)")
            local dz = line:match("dz=([%-%d%.]+)")
            local stall = line:match("stall=(%d)")
            local crash = line:match("crash=(%d)")
            local airborne = line:match("airborne=(%d)")
            local door = line:match("door=(%d)")
            if idx then
                res.planes[tonumber(idx) + 1] = {
                    spd = tonumber(spd) or 0,
                    alt = tonumber(alt) or 0,
                    dx = tonumber(dx) or 0,
                    dy = tonumber(dy) or 0,
                    dz = tonumber(dz) or 0,
                    stall = (stall == "1"),
                    crash = (crash == "1"),
                    airborne = (airborne == "1"),
                    door = (door == "1"),
                }
            end
        elseif line:sub(1, 6) == "HOOKS " then
            res.hooks = line
            res.hooksCrew  = (line:find("crew=1", 1, true) ~= nil)
            res.hooksPC    = (line:find("pc=1", 1, true) ~= nil)
            res.hooksPlane = (line:find("plane=1", 1, true) ~= nil)
            res.hooksSteam = (line:find("steam=1", 1, true) ~= nil)
        elseif line:sub(1, 6) == "FLEET " then
            res.fleet = line
            res.fleetCount = tonumber(line:match("count=(%d+)")) or 0
        elseif line:sub(1, 10) == "TREADMILL " then
            res.tmLocal     = tonumber(line:match("local=(%d+)")) or 0
            res.tmOtherHide = (line:match("otherHide=(%d)") == "1")
            res.tmOtherDist = tonumber(line:match("otherDist=([%-%d%.]+)")) or 0.0
        elseif line:sub(1, 5) == "WARN " then
            res.warn = line
        end
    end
    f:close()
    return res
end

local function GetWorldLocation(actor)
    if not actor or not actor:IsValid() then return nil end
    local ok, loc = pcall(function() return actor:K2_GetActorLocation() end)
    if ok and loc then return loc end
    return nil
end

local function GetWorldRotation(actor)
    if not actor or not actor:IsValid() then return { Pitch = 0, Yaw = 0, Roll = 0 } end
    local ok, rot = pcall(function() return actor:K2_GetActorRotation() end)
    if ok and rot then return rot end
    return { Pitch = 0, Yaw = 0, Roll = 0 }
end

local function SetWorldLocation(actor, x, y, z)
    return pcall(function()
        actor:K2_SetActorLocation({ X = x, Y = y, Z = z }, false, {}, true)
    end)
end

local function SetActorScale(actor, sc)
    if not actor or not actor:IsValid() or not sc then return end
    pcall(function() actor:SetActorScale3D(sc) end)
end

local function SetAlwaysRelevant(actor)
    if not actor then return end
    pcall(function()
        if actor:IsValid() then actor.bAlwaysRelevant = true end
    end)
end

local function SafeIsValid(obj)
    if obj == nil then return false end
    local ok, valid = pcall(function() return obj:IsValid() end)
    return ok and (valid == true)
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

local function GetObjName(obj)
    if not SafeIsValid(obj) then return "" end
    local okF, fn = pcall(function() return obj:GetFName():ToString() end)
    if okF and fn and fn ~= "" then return fn end
    local okFull, full = pcall(function() return obj:GetFullName() end)
    if okFull and full and full ~= "" then
        local leaf = full:match("([^%.%s/]+)$")
        return leaf or full
    end
    return ""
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
                    -- ECC_Pawn = 3, ECR_Ignore = 0 (preserves Visibility/Camera traces for [E] Take the controls!)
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
    if not st or not st:IsValid() then return false end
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

local function SpawnStationAtRel(world, stationClass, planeActor, relX, relY, relZ, kind, scale, label, ipcLines, planeIdx, weight, yaw, pitch, roll)
    local pLoc = GetWorldLocation(planeActor) or { X = 0, Y = 0, Z = 0 }
    local wx, wy, wz = pLoc.X + relX, pLoc.Y + relY, pLoc.Z + relZ
    local ok, st = pcall(function()
        return world:SpawnActor(stationClass, { X = wx, Y = wy, Z = wz }, { Pitch = 0, Yaw = 0, Roll = 0 })
    end)
    if not ok or not st or not st:IsValid() then
        Log("WARN: SpawnActor failed for " .. tostring(label))
        return nil
    end
    pcall(function() st.Kind = kind end)
    SetAlwaysRelevant(st)
    RepositionStationAtRel(st, planeActor, relX, relY, relZ, scale, yaw, pitch, roll)
    local sAddr = GetAddr(st)
    if sAddr ~= 0 then
        seatMeta[sAddr] = { planeIdx = planeIdx + 1, isToilet = false, relX = relX, relY = relY, relZ = relZ, kind = kind, yaw = yaw or 0 }
        planeAttachedStations[planeIdx + 1][sAddr] = st
        if kind == 1 or kind == 2 then
            RegisterSeatMapping(sAddr, planeIdx, weight or 0.50, ipcLines)
        else
            RegisterStationMapping(sAddr, planeIdx, ipcLines)
        end
    end
    return st
end

local function SetActorAudioComponentsMuted(actor, muted)
    if not SafeIsValid(actor) then return end
    pcall(function()
        local acClass = StaticFindObject("/Script/Engine.AudioComponent")
        if not SafeIsValid(acClass) then return end
        local comps = actor:K2_GetComponentsByClass(acClass)
        if not comps then return end
        local n = 0
        pcall(function() n = #comps end)
        for i = 1, n do
            local ac = UnwrapComp(comps[i])
            if SafeIsValid(ac) then
                pcall(function() ac:SetVolumeMultiplier(muted and 0.0 or 1.0) end)
                if muted then
                    pcall(function() ac:Stop() end)
                end
            end
        end
    end)
end

-- Deliverable 1: Hide/show a plane AND all of its rigidly attached stations, items & hazards together!
-- Strictly preserves ToiletInvisible=1 when unhiding!
local function SetPlaneHierarchyHidden(planeIdx1, hidden)
    local pl = planes[planeIdx1]
    if not pl or not SafeIsValid(pl.actor) then return end
    pcall(function() pl.actor:SetActorHiddenInGame(hidden) end)

    local stMap = planeAttachedStations[planeIdx1]
    if stMap then
        for sAddr, st in pairs(stMap) do
            if SafeIsValid(st) then
                local disabled = cabinLayout.galley and cabinLayout.galley.disabled
                if not hidden and ((toiletInvisible and toiletSeatAddrs[sAddr]) or (disabled and disabled[sAddr])
                    or (seatMeta[sAddr] and (seatMeta[sAddr].doorHidden or seatMeta[sAddr].hidden))) then
                    pcall(function() st:SetActorHiddenInGame(true) end)
                else
                    pcall(function() st:SetActorHiddenInGame(hidden) end)
                end
            else
                stMap[sAddr] = nil
            end
        end
    end

    local itMap = planeAttachedItems[planeIdx1]
    if itMap then
        for iAddr, it in pairs(itMap) do
            if SafeIsValid(it) then
                local holder = nil
                pcall(function() holder = it.Holder end)
                if not SafeIsValid(holder) then
                    pcall(function() it:SetActorHiddenInGame(hidden) end)
                end
            else
                itMap[iAddr] = nil
            end
        end
    end

    local hzMap = planeAttachedHazards[planeIdx1]
    if hzMap then
        for hAddr, hz in pairs(hzMap) do
            if SafeIsValid(hz) then
                pcall(function() hz:SetActorHiddenInGame(hidden) end)
                if hidden then
                    SetActorAudioComponentsMuted(hz, true)
                end
            else
                hzMap[hAddr] = nil
            end
        end
    end
end

local function SpawnClonedStaticMesh(world, mesh, loc, rot, scale, label, noCollision)
    if not mesh or not mesh:IsValid() then return nil end
    local smaClass = StaticFindObject("/Script/Engine.StaticMeshActor")
    if not smaClass or not smaClass:IsValid() then return nil end
    local ok, act = pcall(function()
        return world:SpawnActor(smaClass, loc, rot or { Pitch = 0, Yaw = 0, Roll = 0 })
    end)
    if not ok or not act or not act:IsValid() then
        Log("WARN: Could not spawn StaticMeshActor for " .. tostring(label))
        return nil
    end
    SetAlwaysRelevant(act)
    pcall(function() act.bReplicates = true end)
    pcall(function() act:SetActorHiddenInGame(false) end)
    if noCollision then
        pcall(function() act:SetActorEnableCollision(false) end)
    end
    pcall(function()
        local smc = act.StaticMeshComponent
        if smc and smc:IsValid() then
            smc:SetMobility(2) -- Movable
            smc:SetStaticMesh(mesh)
            smc:SetCollisionEnabled(noCollision and 0 or 3) -- 0=NoCollision (BoardingArch pillars), 3=QueryAndPhysics
            smc:SetVisibility(true, true)
            smc:SetHiddenInGame(false, true)
            if scale then smc:SetWorldScale3D(scale) end
        end
    end)
    return act
end

local function ClearApronAndCloneBoardingProps(world, p1Loc)
    local smcClass = StaticFindObject("/Script/Engine.StaticMeshComponent")
    if not smcClass or not smcClass:IsValid() then return end

    local moved = 0
    local hidden = 0
    local boardingToClone = {} -- { label, mesh, loc, rot, scale }
    local tugsToSpawn = {}     -- { loc, rot }

    local skipWords = { "ground", "runway", "apron", "tarmac", "floor", "asphalt", "terrain", "grass", "sky", "cloud" }
    local function ShouldSkipObstacle(nameLow)
        for _, w in ipairs(skipWords) do
            if nameLow:find(w, 1, true) then return true end
        end
        return false
    end

    local owners = {}
    local seenOwners = {}
    local function AddOwners(list)
        if not list then return end
        for _, ow in ipairs(list) do
            if SafeIsValid(ow) then
                local a = GetAddr(ow)
                if a == 0 or not seenOwners[a] then
                    if a ~= 0 then seenOwners[a] = true end
                    table.insert(owners, ow)
                end
            end
        end
    end
    AddOwners(FindAllOf("TJOutsideWorld"))

    local hiddenCarts = 0
    local erasedFences = 0
    local hiddenTrees = 0
    local hiddenGpus = 0
    local archNoColCount = 0
    local matchedProps = 0
    local stairShiftY = -3.0 -- anti-Z-fighting offset outward from fuselage sill
    local stairShiftZ = -1.5 -- slightly below door sill to eliminate coplanar flicker

    local function IsTreeName(low)
        return low:find("tree", 1, true) or low:find("bush", 1, true) or low:find("sapling", 1, true)
            or low:find("foliage", 1, true) or low:find("pine", 1, true) or low:find("shrub", 1, true)
    end
    local function IsGpuCartName(low)
        return low:find("groundpower", 1, true) or low:find("gpu", 1, true) or low:find("generator", 1, true)
            or low:find("powercart", 1, true) or low:find("powerunit", 1, true)
    end

    for _, ow in ipairs(owners) do
        if SafeIsValid(ow) then
            local okC, comps = pcall(function() return ow:K2_GetComponentsByClass(smcClass) end)
            if okC and comps then
                local nComps = 0
                pcall(function() nComps = #comps end)
                Log(string.format("Scanning ATJOutsideWorld StaticMeshComponents: %d total", nComps))
                for i = 1, nComps do
                    local comp = UnwrapComp(comps[i])
                    if SafeIsValid(comp) then
                        local cname = GetObjName(comp)
                        local mname = ""
                        local mesh = nil
                        pcall(function()
                            if comp.StaticMesh and comp.StaticMesh:IsValid() then
                                mesh = comp.StaticMesh
                                mname = GetObjName(mesh)
                            end
                        end)
                        local low = (cname .. " " .. mname):lower()
                        local okL, loc = pcall(function() return comp:K2_GetComponentLocation() end)
                        if okL and loc then
                            local rx = loc.X - p1Loc.X
                            local ry = loc.Y - p1Loc.Y
                            local rz = loc.Z - p1Loc.Z

                            -- Capture ONLY Plane #1's real SM_StairTruck (exclude distant background SM_AB_StairTruck!)
                            if low:find("stairtruck", 1, true)
                                and (not low:find("ab_stairtruck", 1, true))
                                and math.abs(rx) < 2000.0 and math.abs(ry) < 1000.0 then
                                matchedProps = matchedProps + 1
                                Log(string.format("Matched stairtruck comp='%s' mesh='%s' at (%.0f, %.0f, %.0f)", cname, mname, loc.X, loc.Y, loc.Z))
                                stairTruckComp1 = comp
                                stairTruckOffset = { X = rx, Y = ry + stairShiftY, Z = rz + stairShiftZ }
                                local okR, rot = pcall(function() return comp:K2_GetComponentRotation() end)
                                local okS, scl = pcall(function() return comp:GetComponentScale() end)
                                stairTruckRot1 = (okR and rot) or { Pitch = 0, Yaw = 0, Roll = 0 }
                                pcall(function()
                                    comp:SetMobility(2)
                                    comp:K2_SetWorldLocation({
                                        X = loc.X,
                                        Y = loc.Y + stairShiftY,
                                        Z = loc.Z + stairShiftZ,
                                    }, false, {}, true)
                                end)
                                table.insert(boardingToClone, {
                                    label = mname ~= "" and mname or "SM_StairTruck",
                                    mesh = mesh,
                                    loc = {
                                        X = loc.X,
                                        Y = loc.Y + stairShiftY + planeLateralOffsetCm,
                                        Z = loc.Z + stairShiftZ,
                                    },
                                    rot = stairTruckRot1,
                                    scale = (okS and scl) or { X = 1, Y = 1, Z = 1 },
                                    isStair = true,
                                    noCollision = false,
                                })
                            elseif low:find("boardingcarpet", 1, true) or low:find("boardingarch", 1, true) then
                                matchedProps = matchedProps + 1
                                local isArch = (low:find("boardingarch", 1, true) ~= nil)
                                if isArch then
                                    -- Deliverable 6: Disable collision on Plane #1 SM_BoardingArch pillars (keep visible!)
                                    pcall(function() comp:SetCollisionEnabled(0) end)
                                    archNoColCount = archNoColCount + 1
                                end
                                Log(string.format("Matched boarding prop comp='%s' mesh='%s' isArch=%s at (%.0f, %.0f, %.0f)",
                                    cname, mname, tostring(isArch), loc.X, loc.Y, loc.Z))
                                local okR, rot = pcall(function() return comp:K2_GetComponentRotation() end)
                                local okS, scl = pcall(function() return comp:GetComponentScale() end)
                                table.insert(boardingToClone, {
                                    label = mname ~= "" and mname or cname,
                                    mesh = mesh,
                                    loc = { X = loc.X, Y = loc.Y + planeLateralOffsetCm, Z = loc.Z },
                                    rot = (okR and rot) or { Pitch = 0, Yaw = 0, Roll = 0 },
                                    scale = (okS and scl) or { X = 1, Y = 1, Z = 1 },
                                    isStair = false,
                                    noCollision = true, -- Both native boarding decorations have no collision.
                                })
                            elseif IsTreeName(low)
                                and rx >= -4000.0 and rx <= 4000.0
                                and ry >= 900.0 and ry <= 4600.0 then
                                -- Deliverable 6: Hide & disable collision on trees poking into Plane #2!
                                pcall(function() comp:SetVisibility(false, true) end)
                                pcall(function() comp:SetHiddenInGame(true, true) end)
                                pcall(function() comp:SetCollisionEnabled(0) end)
                                hiddenTrees = hiddenTrees + 1
                                hidden = hidden + 1
                            elseif IsGpuCartName(low)
                                and rx >= -1450.0 and rx <= 1400.0
                                and ry >= 1200.0 and ry <= 3200.0 then
                                -- Deliverable 6: Hide & disable collision on yellow GPU/generator cart blocking Plane #2 stairs!
                                pcall(function() comp:SetVisibility(false, true) end)
                                pcall(function() comp:SetHiddenInGame(true, true) end)
                                pcall(function() comp:SetCollisionEnabled(0) end)
                                hiddenGpus = hiddenGpus + 1
                                hidden = hidden + 1
                                Log(string.format("Hidden yellow GPU/generator cart comp='%s' mesh='%s' at rel (%.0f, %.0f, %.0f)",
                                    cname, mname, rx, ry, rz))
                            elseif low:find("tugtruck", 1, true) then
                                matchedProps = matchedProps + 1
                                Log(string.format("Matched tugtruck comp='%s' mesh='%s' at (%.0f, %.0f, %.0f)", cname, mname, loc.X, loc.Y, loc.Z))
                                -- Convert decorative wheel-less SM_TugTruck into a real drivable ATJStation(Kind=32 Tug, 4 wheels + trailer)!
                                local okR, rot = pcall(function() return comp:K2_GetComponentRotation() end)
                                local inBay = (rx >= -3600.0 and rx <= 3800.0 and ry >= 950.0 and ry <= 4100.0)
                                local targetY = inBay and (loc.Y + apronShiftYCm) or loc.Y
                                pcall(function() comp:SetVisibility(false, true) end)
                                pcall(function() comp:SetHiddenInGame(true, true) end)
                                pcall(function() comp:SetCollisionEnabled(0) end)
                                table.insert(tugsToSpawn, {
                                    loc = { X = loc.X, Y = targetY, Z = loc.Z },
                                    rot = (okR and rot) or { Pitch = 0, Yaw = 0, Roll = 0 },
                                })
                                hidden = hidden + 1
                            elseif low:find("baggagecart", 1, true) then
                                matchedProps = matchedProps + 1
                                Log(string.format("Matched baggagecart comp='%s' mesh='%s' at (%.0f, %.0f, %.0f) -> hiding", cname, mname, loc.X, loc.Y, loc.Z))
                                -- Hide disconnected non-functional static baggage carts (real drivable ATJStation Tug brings its own cart!)
                                pcall(function() comp:SetVisibility(false, true) end)
                                pcall(function() comp:SetHiddenInGame(true, true) end)
                                pcall(function() comp:SetCollisionEnabled(0) end)
                                hiddenCarts = hiddenCarts + 1
                                hidden = hidden + 1
                            elseif low:find("fence", 1, true)
                                and rx >= -4500.0 and rx <= 4500.0
                                and ry >= 800.0 and ry <= 5200.0 then
                                -- Completely erase intersecting apron fence segments (invisible + zero collision)
                                pcall(function() comp:SetVisibility(false, true) end)
                                pcall(function() comp:SetHiddenInGame(true, true) end)
                                pcall(function() comp:SetCollisionEnabled(0) end)
                                erasedFences = erasedFences + 1
                                hidden = hidden + 1
                            else
                                -- Move apron obstacle out of Plane #2's right-side bay (Y in +950..+4400 cm)
                                if not ShouldSkipObstacle(low)
                                    and rx >= -3800.0 and rx <= 4000.0
                                    and ry >= 950.0 and ry <= 4400.0
                                    and rz >= -250.0 and rz <= 900.0 then
                                    local okMove = pcall(function()
                                        comp:SetMobility(2)
                                        comp:K2_SetWorldLocation({ X = loc.X, Y = loc.Y + apronShiftYCm, Z = loc.Z }, false, {}, true)
                                    end)
                                    if okMove then
                                        moved = moved + 1
                                    else
                                        pcall(function() comp:SetVisibility(false, true) end)
                                        pcall(function() comp:SetCollisionEnabled(0) end)
                                        hidden = hidden + 1
                                    end
                                end
                            end
                        end
                    end
                end
            end
        end
    end

    -- Also scan standalone StaticMeshActors in the world for trees/GPU carts in Plane #2 bay
    pcall(function()
        local allSma = FindAllOf("StaticMeshActor") or {}
        for _, sma in ipairs(allSma) do
            if SafeIsValid(sma) then
                local loc = GetWorldLocation(sma)
                if loc then
                    local rx = loc.X - p1Loc.X
                    local ry = loc.Y - p1Loc.Y
                    local aname = GetObjName(sma)
                    local mname = ""
                    pcall(function()
                        if SafeIsValid(sma.StaticMeshComponent) and SafeIsValid(sma.StaticMeshComponent.StaticMesh) then
                            mname = GetObjName(sma.StaticMeshComponent.StaticMesh)
                        end
                    end)
                    local low = (aname .. " " .. mname):lower()
                    if IsTreeName(low) and rx >= -4000.0 and rx <= 4000.0 and ry >= 900.0 and ry <= 4600.0 then
                        pcall(function() sma:SetActorHiddenInGame(true) end)
                        pcall(function() sma:SetActorEnableCollision(false) end)
                        pcall(function() sma.StaticMeshComponent:SetCollisionEnabled(0) end)
                        hiddenTrees = hiddenTrees + 1
                    elseif IsGpuCartName(low) and rx >= -1450.0 and rx <= 1400.0 and ry >= 1200.0 and ry <= 3200.0 then
                        pcall(function() sma:SetActorHiddenInGame(true) end)
                        pcall(function() sma:SetActorEnableCollision(false) end)
                        pcall(function() sma.StaticMeshComponent:SetCollisionEnabled(0) end)
                        hiddenGpus = hiddenGpus + 1
                    elseif low:find("boardingarch", 1, true) then
                        pcall(function() sma:SetActorEnableCollision(false) end)
                        pcall(function() sma.StaticMeshComponent:SetCollisionEnabled(0) end)
                        archNoColCount = archNoColCount + 1
                    end
                end
            end
        end
    end)

    Log(string.format("Apron corridor cleared for Plane #2: owners=%d matchedProps=%d moved=%d hidden=%d hiddenStaticCarts=%d erasedFences=%d hiddenTrees=%d hiddenGpuCarts=%d archNoCol=%d (shiftY=+%.0f cm)",
        #owners, matchedProps, moved, hidden, hiddenCarts, erasedFences, hiddenTrees, hiddenGpus, archNoColCount, apronShiftYCm))

    -- Spawn real drivable ATJStation(Kind=32 Tug) in place of decorative wheel-less SM_TugTrucks
    local stationClass = StaticFindObject("/Script/TrashJet.TJStation")
    if stationClass and stationClass:IsValid() and #tugsToSpawn > 0 then
        local tugCount = 0
        for _, tg in ipairs(tugsToSpawn) do
            local okT, st = pcall(function()
                return world:SpawnActor(stationClass, tg.loc, tg.rot)
            end)
            if okT and st and st:IsValid() then
                pcall(function() st.Kind = 32 end) -- ETJStation::Tug (builds 4 wheels + steer + working cart!)
                pcall(function() st:OnRep_Kind() end)
                SetAlwaysRelevant(st)
                tugCount = tugCount + 1
                Log(string.format("Replaced wheel-less SM_TugTruck with drivable ATJStation(Kind=32 Tug) at (%.0f, %.0f, %.0f)",
                    tg.loc.X, tg.loc.Y, tg.loc.Z))
            end
        end
        Log(string.format("Drivable baggage tugs ready: %d converted", tugCount))
    end

    local worldPivot = nil
    if SafeIsValid(stairTruckComp1) then
        pcall(function() worldPivot = stairTruckComp1:GetAttachParent() end)
    end
    for _, bp in ipairs(boardingToClone) do
        local spawned = SpawnClonedStaticMesh(world, bp.mesh, bp.loc, bp.rot, bp.scale, bp.label, bp.noCollision)
        if spawned then
            -- Attach Plane #2's boarding props to ATJOutsideWorld's WorldPivot so they recede smoothly with the airport on takeoff!
            local attached = false
            if SafeIsValid(worldPivot) then
                local okA = pcall(function()
                    spawned:K2_AttachToComponent(worldPivot, FName("None"), 1, 1, 1, false)
                end)
                attached = okA
            end
            if bp.isStair then
                stairTruckActor2 = spawned
                Log(string.format("Spawned Plane #2 boarding %s at (%.0f, %.0f, %.0f) worldPivotAttached=%s", bp.label, bp.loc.X, bp.loc.Y, bp.loc.Z, tostring(attached)))
            else
                Log(string.format("Spawned Plane #2 boarding prop %s at (%.0f, %.0f, %.0f) worldPivotAttached=%s noCollision=%s",
                    bp.label, bp.loc.X, bp.loc.Y, bp.loc.Z, tostring(attached), tostring(bp.noCollision == true)))
            end
        end
    end
end

local function BuildCabinLayoutForPlane(world, planeActor, planeIdx, nativePaxSeats, ipcLines, plan)
    local stationClass = StaticFindObject("/Script/TrashJet.TJStation")
    if not stationClass or not stationClass:IsValid() then
        Log("ERROR: /Script/TrashJet.TJStation class not found!")
        return
    end

    planePaxSeats[planeIdx + 1] = {}
    planePaxSeatAddrs[planeIdx + 1] = {}

    cabinLayout.adjustCockpit(plan,planeActor,seatMeta,Log)
    local pendingCollision = {}
    local targetPaxCoords = plan.passengers
    local placedPax = 0
    for i, tc in ipairs(targetPaxCoords) do
        local st = nativePaxSeats and nativePaxSeats[i] or nil
        if st and st:IsValid() then
            RepositionStationAtRel(st, planeActor, tc.x, tc.y, tc.z or seatZ, cabinLayout.seatScale(tc,paxSeatScale),
                plan.custom and tc.yaw or nil, tc.pitch, tc.roll)
            SetAlwaysRelevant(st)
            placedPax = placedPax + 1
        else
            st = SpawnStationAtRel(world, stationClass, planeActor, tc.x, tc.y, tc.z or seatZ, 18,
                cabinLayout.seatScale(tc,paxSeatScale), "Pax_" .. i, ipcLines, planeIdx, 1.0,
                plan.custom and tc.yaw or nil, tc.pitch, tc.roll)
            if st then placedPax = placedPax + 1 end
        end
        if st and st:IsValid() then
            table.insert(planePaxSeats[planeIdx + 1], st)
            local a = GetAddr(st)
            if a ~= 0 then
                planePaxSeatAddrs[planeIdx + 1][a] = true
                planeAttachedStations[planeIdx + 1][a] = st
                seatMeta[a] = { planeIdx = planeIdx + 1, isToilet = false, relX = tc.x, relY = tc.y, kind = 18, yaw = tc.yaw, relZ = tc.z or seatZ }
                cabinLayout.applySeatFlags(st,tc,seatMeta[a],SetSeatIgnorePawnCollision,pendingCollision)
                RegisterStationMapping(a, planeIdx, ipcLines)
            end
        end
    end

    -- Retire only unused passenger seats belonging to this aircraft.
    local removedExtra = 0
    if nativePaxSeats and #nativePaxSeats > #targetPaxCoords then
        for i = #targetPaxCoords + 1, #nativePaxSeats do
            local extra = nativePaxSeats[i]
            if extra and extra:IsValid() then
                local addr = GetAddr(extra)
                planeAttachedStations[planeIdx+1][addr] = nil
                seatMeta[addr] = nil
                local okD = pcall(function() extra:K2_DestroyActor() end)
                if not okD then HideStationVisualMeshes(extra) end
                removedExtra = removedExtra + 1
            end
        end
    end

    local spawnedPilots = 0
    local pilotNoColComps = 0
    for r, tc in ipairs(plan.pilots) do
        local weight = 0.50
        local scale = cabinLayout.seatScale(tc,pilotSeatScale)
        local z = cabinLayout.addedPilotZ(tc,scale,pilotSeatZ,paxSeatScale)
        local st = SpawnStationAtRel(world, stationClass, planeActor, tc.x, tc.y, z,
            tc.kind, scale, "CabinPilot_" .. r, ipcLines, planeIdx, weight,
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
            "Fixture_"..i,ipcLines,planeIdx,0.0,obj.yaw,obj.pitch,obj.roll)
    end,seatMeta,ipcLines,Log)

    -- A hidden passenger station supplies the interaction point for the real toilet.
    local lavDoor, lavMeta
    if plan.lavatory then
        for addr, actor in pairs(planeAttachedStations[planeIdx+1]) do
            if seatMeta[addr] and seatMeta[addr].kind == 22 then
                lavDoor, lavMeta = actor, seatMeta[addr]
                break
            end
        end
    end
    local tp = cabinLayout.placeLavatory(plan.lavatory, planeActor, lavDoor, toiletPresets[toiletPresetIdx + 1], Log)
    if lavMeta and tp.doorX then
        lavMeta.relX, lavMeta.relY, lavMeta.doorHidden = tp.doorX, tp.doorY, tp.doorHidden
    end
    local toiletSeat = plan.canSit~=false and SpawnStationAtRel(world, stationClass, planeActor, tp.x, tp.y, tp.z, 18, { X = 0.5, Y = 0.5, Z = 0.5 }, "ToiletSeat", ipcLines, planeIdx, 0.0, tp.yaw)
    if toiletSeat then
        toiletStations[planeIdx + 1] = toiletSeat
        local ta = GetAddr(toiletSeat)
        if ta ~= 0 then
            toiletSeatAddrs[ta] = true
            planeAttachedStations[planeIdx + 1][ta] = toiletSeat
            seatMeta[ta] = { planeIdx = planeIdx + 1, isToilet = true, relX = tp.x, relY = tp.y, kind = 18, yaw = tp.yaw }
            if ipcLines then
                table.insert(ipcLines, string.format("MAP_TOILET %x", ta))
            end
        end
        if toiletInvisible then
            local okHid = pcall(function() toiletSeat:SetActorHiddenInGame(true) end)
            local hNow = HideStationVisualMeshes(toiletSeat)
            Log(string.format("Plane #%d toilet seat hidden (replicatedSetHidden=%s, localMeshes=%d)", planeIdx + 1, tostring(okHid), hNow))
            ScheduleGameThreadDelay(0.5, function()
                pcall(function() toiletSeat:SetActorHiddenInGame(true) end)
                local h1 = HideStationVisualMeshes(toiletSeat)
                if h1 > 0 then Log(string.format("Plane #%d toilet seat delayed hide(+500ms): %d mesh(es)", planeIdx + 1, h1)) end
            end)
            ScheduleGameThreadDelay(1.5, function()
                pcall(function() toiletSeat:SetActorHiddenInGame(true) end)
                HideStationVisualMeshes(toiletSeat)
            end)
        end
    end

    Log(string.format("Plane #%d cabin layout built: %d cabin passenger seats + %d original toilet seat (removed %d extra) + %d drivable pilot seats (Z=%.0f, scale=%.2f,%.2f,%.2f, pawnNoColComps=%d)",
        planeIdx + 1, placedPax, toiletSeat and 1 or 0, removedExtra, spawnedPilots,
        pilotSeatZ, pilotSeatScale.X, pilotSeatScale.Y, pilotSeatScale.Z, pilotNoColComps))
end

-- =========================================================================
-- Deliverable 3B: Replicated ATJHazard spawner for independent per-plane
-- asynchronous random events (unmodded clients natively see & repair!).
-- ETJHazard: 0=Fire, 1=Ice, 2=Breach, 3=Puddle, 4=Vomit, 5=Leak, 6=Overflow
-- =========================================================================
local function HandleSpawnHazardCommand(planeIdx0, kind, side)
    local pi = planeIdx0 + 1
    local plActor = planes[pi] and planes[pi].actor or nil
    if not SafeIsValid(plActor) then return end
    local world = nil
    pcall(function() world = plActor:GetWorld() end)
    local hClass = StaticFindObject("/Script/TrashJet.TJHazard")
    if not SafeIsValid(world) or not SafeIsValid(hClass) then return end

    local pl = GetWorldLocation(plActor)
    if not pl then return end
    local sgn = (side == 1) and 1.0 or -1.0
    local rx, ry, rz = 0.0, 0.0, 10.0
    if kind == 0 then       -- Fire (left/right engine nacelle)
        rx, ry, rz = -150.0, sgn * 520.0, 20.0
    elseif kind == 1 then   -- Ice (left/right wing leading edge)
        rx, ry, rz = 40.0, sgn * 560.0, 25.0
    elseif kind == 2 then   -- Breach (cabin sidewall)
        rx, ry, rz = 160.0, sgn * 185.0, 110.0
    elseif kind == 3 then   -- Puddle (cabin aisle)
        rx, ry, rz = 120.0, sgn * 24.0, 2.0
    elseif kind == 4 then   -- Vomit (inner aisle pax row)
        rx, ry, rz = -80.0, sgn * 58.0, 2.0
    elseif kind == 5 then   -- Leak (aft galley overhead)
        rx, ry, rz = -460.0, sgn * 90.0, 155.0
    elseif kind == 6 then   -- Overflow (lavatory)
        rx, ry, rz = -630.0, 125.0, 5.0
    end

    local okH, hz = pcall(function()
        return world:SpawnActor(hClass, { X = pl.X + rx, Y = pl.Y + ry, Z = pl.Z + rz }, { Pitch = 0, Yaw = 0, Roll = 0 })
    end)
    if okH and SafeIsValid(hz) then
        SetAlwaysRelevant(hz)
        local okK, errK = pcall(function() hz.Kind = kind end)
        local okS, errS = pcall(function() hz.Slot = side end)
        if not okK then Log("WARN: ATJHazard.Kind write failed: " .. tostring(errK)) end
        if not okS then Log("WARN: ATJHazard.Slot write failed: " .. tostring(errS)) end
        pcall(function() hz:K2_AttachToActor(plActor, FName("None"), 1, 1, 1, false) end)
        pcall(function() hz:K2_SetActorRelativeLocation({ X = rx, Y = ry, Z = rz }, false, {}, true) end)
        local ha = GetAddr(hz)
        if ha ~= 0 then
            planeAttachedHazards[pi][ha] = hz
            hazardOwnerPlane[ha] = pi
            table.insert(pendingHazardMapIpc, string.format("MAP_HAZARD %x %d", ha, planeIdx0))
        end
        Log(string.format("Spawned replicated ATJHazard on Plane #%d kind=%d slot=%d okK=%s okS=%s rel=(%.0f,%.0f,%.0f) addr=%x",
            pi, kind, side, tostring(okK), tostring(okS), rx, ry, rz, ha))
    end
end

-- Deliverable 5: Clone ONLY explicit fixed tool-closet/galley equipment whitelist ONCE at lobby setup
-- and ONCE on Next-Day reset (NEVER Kind=22 luggage/trunks!). Rigidly attach cabin items on BOTH planes!
local function PopulatePlane2ToolClosetOnce(world, p1, p2, ipcLines, reason)
    if not SafeIsValid(world) or not SafeIsValid(p1) then return 0 end
    local p1Loc = GetWorldLocation(p1)
    if not p1Loc then return 0 end
    local p2Valid = SafeIsValid(p2)
    local p2Loc = p2Valid and GetWorldLocation(p2) or nil

    local itemClass = StaticFindObject("/Script/TrashJet.TJItem")
    local okIt, allItems = pcall(function() return FindAllOf("TJItem") end)
    if not okIt or not allItems then return 0 end

    local p1AttachedCount = 0
    local toClone = {}
    for _, it in ipairs(allItems) do
        if SafeIsValid(it) then
            local il = GetWorldLocation(it)
            if il then
                local rx, ry, rz = il.X - p1Loc.X, il.Y - p1Loc.Y, il.Z - p1Loc.Z
                -- Strict Plane #1 cabin AABB (excludes terminal/apron luggage & stray items)
                if rx >= -1450.0 and rx <= 1250.0 and math.abs(ry) <= 240.0 and rz >= -80.0 and rz <= 260.0 then
                    local ia = GetAddr(it)
                    if ia ~= 0 then
                        planeAttachedItems[1][ia] = it
                        itemOwnerPlane[ia] = 1
                        if ipcLines then table.insert(ipcLines, string.format("MAP_ITEM %x 0", ia)) end
                        p1AttachedCount = p1AttachedCount + 1
                    end
                    local k = SafeReadNumProp(it, "Kind", -1)
                    if TOOL_CLOSET_WHITELIST[k] and not (k==35 and cabinLayout.isAddedCart(it)) then
                        local closetSlot = SafeReadNumProp(it, "ClosetSlot", -1)
                        table.insert(toClone, { kind = k, closetSlot = closetSlot, rx = rx, ry = ry, rz = rz, rot = GetWorldRotation(it) })
                    end
                end
            end
        end
    end

    local clonedItems = 0
    local itemKindCounts = {}
    if (not plane2ToolClosetClonedForDay) and p2Valid and p2Loc and SafeIsValid(itemClass) then
        -- Spawn all whitelist items first and batch MAP_ITEM 1 in ONE single WriteIpc flush
        -- (cuts 12x sync flushes from 46 ms -> ~2 ms!) BEFORE calling OnRep_Kind / OnRep_ClosetSlot!
        local spawnedBatch = {}
        local batchMapIpc = {}
        for _, info in ipairs(toClone) do
            local spawnLoc = { X = p2Loc.X + info.rx, Y = p2Loc.Y + info.ry, Z = p2Loc.Z + info.rz }
            local okNew, newIt = pcall(function()
                return world:SpawnActor(itemClass, spawnLoc, info.rot)
            end)
            if okNew and SafeIsValid(newIt) then
                SetAlwaysRelevant(newIt)
                local na = GetAddr(newIt)
                if na ~= 0 then
                    planeAttachedItems[2][na] = newIt
                    itemOwnerPlane[na] = 2
                    local mapLine = string.format("MAP_ITEM %x 1", na)
                    table.insert(batchMapIpc, mapLine)
                    if ipcLines then table.insert(ipcLines, mapLine) end
                end
                table.insert(spawnedBatch, { item = newIt, info = info, spawnLoc = spawnLoc })
            end
        end
        if #batchMapIpc > 0 then
            -- OnRep_ClosetSlot runs synchronously. Publish the plane before its tools,
            -- otherwise the native transform is calculated against Plane 1 during setup.
            table.insert(batchMapIpc,1,string.format("HOOK_PLANE %x %.2f",GetAddr(p2),planeLateralOffsetCm/100.0))
            WriteIpc(batchMapIpc)
        end
        for _, entry in ipairs(spawnedBatch) do
            local newIt = entry.item
            local info = entry.info
            local spawnLoc = entry.spawnLoc
            pcall(function() newIt.Kind = info.kind end)
            pcall(function() newIt:OnRep_Kind() end)
            if info.closetSlot ~= nil and ((info.closetSlot >= 0 and info.closetSlot <= 13) or (info.closetSlot >= 100 and info.closetSlot <= 117)) then
                pcall(function() newIt.ClosetSlot = info.closetSlot end)
                pcall(function() newIt:OnRep_ClosetSlot() end)
            else
                -- Non-closet physics items (e.g. Trolley Kind=35): NEVER call K2_SetActorRelativeLocation!
                -- Use absolute world location/rotation on Plane #2; C++ 60 FPS treadmill moves them rigidly.
                SetWorldLocation(newIt, spawnLoc.X, spawnLoc.Y, spawnLoc.Z)
                pcall(function() newIt:K2_SetActorRotation(info.rot, false) end)
            end
            itemKindCounts[info.kind] = (itemKindCounts[info.kind] or 0) + 1
            clonedItems = clonedItems + 1
        end
        if clonedItems > 0 then
            plane2ToolClosetClonedForDay = true
        end
    end

    local itParts = {}
    for k, v in pairs(itemKindCounts) do table.insert(itParts, tostring(k) .. ":" .. tostring(v)) end
    table.sort(itParts)
    Log(string.format("Tool-closet whitelist setup (%s): p1Mapped=%d p2Cloned=%d doneForDay=%s kinds=[%s]",
        tostring(reason), p1AttachedCount, clonedItems, tostring(plane2ToolClosetClonedForDay), table.concat(itParts, ",")))
    return clonedItems
end

local function RunPhase2Setup(ipcLines)
    local p1 = planes[1] and planes[1].actor or nil
    if not p1 or not p1:IsValid() then return end
    local world = nil
    pcall(function() world = p1:GetWorld() end)
    if not world or not world:IsValid() then return end
    local p1Loc = GetWorldLocation(p1) or { X = 0, Y = 0, Z = 0 }
    p1BaseLoc = { X = p1Loc.X, Y = p1Loc.Y, Z = p1Loc.Z }

    -- 0. Capture CDO vtables for ATJItem / ATJHazard / ATJPassenger / ATJStation so C++ GetPlane/FindHazard/StationTick hooks fire immediately
    registeredVtbls = {}
    for _, spec in ipairs({
        { "item",    "/Script/TrashJet.Default__TJItem" },
        { "hazard",  "/Script/TrashJet.Default__TJHazard" },
        { "pax",     "/Script/TrashJet.Default__TJPassenger" },
        { "station", "/Script/TrashJet.Default__TJStation" },
    }) do
        local cdo = StaticFindObject(spec[2])
        if SafeIsValid(cdo) then
            local a = GetAddr(cdo)
            if a ~= 0 then
                table.insert(registeredVtbls, { kind = spec[1], addr = a })
                table.insert(ipcLines, string.format("CAPTURE_VTBL %s %x", spec[1], a))
            end
        end
    end

    -- 1. Clear Plane #2 apron bay & clone SM_StairTruck + boarding carpet/arch
    ClearApronAndCloneBoardingProps(world, p1Loc)

    -- 2. Snapshot & STRICTLY ATTACH all Plane #1 non-airport native ATJStations (all 34!) BEFORE spawning Plane #2
    local beforeStations = {}
    local p1NativePaxSeats = {}
    local p1DoorsLogged = {}
    local p1AttachedStCount = 0
    local allStBefore = FindAllOf("TJStation") or {}
    for _, st in ipairs(allStBefore) do
        if st and st:IsValid() then
            local a = GetAddr(st)
            if a ~= 0 then beforeStations[a] = true end
            local kind = SafeReadNumProp(st, "Kind", -1)
            local side = SafeReadNumProp(st, "Index", -1)
            local dState = SafeReadNumProp(st, "State", -1)
            local sl = GetWorldLocation(st)
            if sl then
                local rx, ry, rz = sl.X - p1Loc.X, sl.Y - p1Loc.Y, sl.Z - p1Loc.Z
                local inFuselage = (rx >= -1500.0 and rx <= 1450.0 and math.abs(ry) <= 260.0 and rz >= -80.0 and rz <= 380.0)
                local inWings    = (rx >= -650.0  and rx <= 650.0  and math.abs(ry) <= 780.0 and rz >= -120.0 and rz <= 260.0)
                local isHullLadder = (kind == 34 and rx >= -1500.0 and rx <= 1450.0 and math.abs(ry) <= 450.0 and rz >= -220.0 and rz <= 320.0)
                if (not AIRPORT_ONLY_KINDS[kind]) and (ry >= -780.0) and (inFuselage or inWings or isHullLadder) then
                    -- Deliverable 1: Rigidly K2_AttachToActor EVERY Plane #1 non-airport station (matching p2!)
                    SetAlwaysRelevant(st)
                    pcall(function() st:K2_AttachToActor(p1, FName("None"), 1, 1, 1, false) end)
                    p1AttachedStCount = p1AttachedStCount + 1
                    if a ~= 0 then
                        planeAttachedStations[1][a] = st
                        seatMeta[a] = { planeIdx = 1, isToilet = false, relX = rx, relY = ry, kind = kind }
                        if kind == 1 or kind == 2 then
                            RegisterSeatMapping(a, 0, 0.50, ipcLines)
                        elseif kind ~= 18 then
                            -- Passenger stations are mapped after the editor's seat count is known.
                            RegisterStationMapping(a, 0, ipcLines)
                        end
                    end
                    if DOOR_STATION_KINDS[kind] then
                        table.insert(p1DoorsLogged, string.format("k=%d/s=%d/st=%d@%x", kind, side, dState, a))
                    elseif kind == 18 then
                        table.insert(p1NativePaxSeats, st)
                    end
                end
            end
        end
    end
    Log(string.format("Plane #1 native stations rigidly attached=%d doors=(%d): [%s]",
        p1AttachedStCount, #p1DoorsLogged, table.concat(p1DoorsLogged, ", ")))

    -- 3. Spawn Plane #2 at +2750 cm (Hook_PlaneBeginPlay is ALREADY active -> singletons stay locked to Plane #1!)
    local p2 = nil
    local p2Loc = { X = p1Loc.X, Y = p1Loc.Y + planeLateralOffsetCm, Z = p1Loc.Z }
    if twinEnabled then
        local planeClass = StaticFindObject("/Script/TrashJet.TJPlane")
        if planeClass and planeClass:IsValid() then
            local ok, spawned = pcall(function()
                return world:SpawnActor(planeClass, p2Loc, { Pitch = 0, Yaw = 0, Roll = 0 })
            end)
            if ok and spawned and spawned:IsValid() then
                p2 = spawned
                SetAlwaysRelevant(p2)
                -- The native plane only replicates flight data. Its attached
                -- floor and seats need the root movement as well.
                -- Retail BeginPlay stores the last replicated plane as the
                -- airport reference. Open the secondary actor channel first.
                p2.NetPriority=12.0
                p1.NetPriority=2.0
                for _,jet in ipairs({p1,p2}) do
                    jet:SetReplicateMovement(true)
                    jet.NetUpdateFrequency=60.0
                    jet.MinNetUpdateFrequency=30.0
                    jet:ForceNetUpdate()
                end
                Log("Twin movement replication enabled")
                local p2Addr = GetAddr(p2)
                table.insert(planes, { actor = p2, addr = p2Addr, baseLatM = planeLateralOffsetCm / 100.0, baseLoc = p2Loc })
                table.insert(ipcLines, string.format("HOOK_PLANE %x %.2f", p2Addr, planeLateralOffsetCm / 100.0))
                Log(string.format("Spawned identical Plane #2 at +%.0f cm right-side open bay (addr=%x)", planeLateralOffsetCm, p2Addr))
                -- Kickstart Plane #2 cockpit CCTV SceneCaptureComponent2D so center monitor renders live
                pcall(function()
                    local scClass = StaticFindObject("/Script/Engine.SceneCaptureComponent2D")
                    if SafeIsValid(scClass) then
                        local caps = p2:K2_GetComponentsByClass(scClass)
                        if caps then
                            local nCaps = 0
                            pcall(function() nCaps = #caps end)
                            for ci = 1, nCaps do
                                local cap = UnwrapComp(caps[ci])
                                if SafeIsValid(cap) then
                                    pcall(function() cap.bCaptureEveryFrame = true end)
                                    pcall(function() cap:CaptureScene() end)
                                end
                            end
                            Log(string.format("Plane #2 CCTV SceneCapture kickstarted: %d component(s)", nCaps))
                        end
                    end
                end)
            else
                Log("WARN: Could not spawn second ATJPlane actor; continuing with Plane #1.")
            end
        end
    end

    -- 4. Relocate Plane #2's native stations (Ramp, Doors, Cockpit seats, Galley, CargoNet...) & destroy dup airport stations
    local p2NativePaxSeats = {}
    local p2DoorsLogged = {}
    if p2 and p2:IsValid() then
        local relocated = 0
        local destroyedDup = 0
        local stKindCounts = {}
        local allStAfter = FindAllOf("TJStation") or {}
        for _, st in ipairs(allStAfter) do
            if st and st:IsValid() then
                local a = GetAddr(st)
                if a ~= 0 and not beforeStations[a] then
                    local kind = SafeReadNumProp(st, "Kind", -1)
                    local side = SafeReadNumProp(st, "Index", -1)
                    local dState = SafeReadNumProp(st, "State", -1)
                    if AIRPORT_ONLY_KINDS[kind] then
                        pcall(function() st:K2_DestroyActor() end)
                        destroyedDup = destroyedDup + 1
                    else
                        local sl = GetWorldLocation(st)
                        if sl then
                            SetWorldLocation(st, sl.X + (p2Loc.X - p1Loc.X), sl.Y + (p2Loc.Y - p1Loc.Y), sl.Z + (p2Loc.Z - p1Loc.Z))
                        end
                        SetAlwaysRelevant(st)
                        pcall(function() st:K2_AttachToActor(p2, FName("None"), 1, 1, 1, false) end)
                        if a ~= 0 then
                            planeAttachedStations[2][a] = st
                            if sl then
                                seatMeta[a] = { planeIdx = 2, isToilet = false, relX = sl.X - p1Loc.X, relY = sl.Y - p1Loc.Y, kind = kind }
                            end
                            if kind == 1 or kind == 2 then
                                RegisterSeatMapping(a, 1, 0.50, ipcLines)
                            elseif kind ~= 18 then
                                RegisterStationMapping(a, 1, ipcLines)
                            end
                        end
                        if DOOR_STATION_KINDS[kind] then
                            table.insert(p2DoorsLogged, string.format("k=%d/s=%d/st=%d@%x", kind, side, dState, a))
                        elseif kind == 18 then
                            table.insert(p2NativePaxSeats, st)
                        end
                        stKindCounts[kind] = (stKindCounts[kind] or 0) + 1
                        relocated = relocated + 1
                    end
                end
            end
        end
        local stParts = {}
        for k, v in pairs(stKindCounts) do table.insert(stParts, tostring(k) .. ":" .. tostring(v)) end
        table.sort(stParts)
        Log(string.format("Plane #2 native stations relocated=%d (destroyed %d duplicate airport stations) kinds=[%s]",
            relocated, destroyedDup, table.concat(stParts, ",")))
        Log(string.format("Plane #2 door stations mapped (%d): [%s]", #p2DoorsLogged, table.concat(p2DoorsLogged, ", ")))

        -- 5. Deliverable 5: Populate Plane #2 with ONLY explicit fixed tool-closet/galley equipment whitelist ONCE!
        --    (NEVER Kind=22 luggage! Rigidly attaches cabin items on BOTH Plane #1 and Plane #2!)
        plane2ToolClosetClonedForDay = false
        local clonedNow = PopulatePlane2ToolClosetOnce(world, p1, p2, ipcLines, "lobby_setup")
        if clonedNow == 0 then
            -- Single deferred one-shot ONLY if TrashJet spawns Plane #1's rack items 1 tick after lobby BeginPlay
            ScheduleGameThreadDelay(1.5, function()
                if hostModeActive and (not plane2ToolClosetClonedForDay) and #planes >= 2 then
                    local defIpc = {}
                    PopulatePlane2ToolClosetOnce(world, planes[1].actor, planes[2].actor, defIpc, "lobby_deferred_once")
                    if #defIpc > 0 then WriteIpc(defIpc) end
                end
            end)
        end
    end

    -- Share plan data only. Each aircraft owns its station actors and mappings.
    local plan = cabinLayout.forHost(MOD_DIR, Log, rowsX, pilotRowsX, leftInnerY, rightInnerY, leftOuterY, rightOuterY)
    BuildCabinLayoutForPlane(world, p1, 0, p1NativePaxSeats, ipcLines, plan)
    if p2 and p2:IsValid() then
        BuildCabinLayoutForPlane(world, p2, 1, p2NativePaxSeats, ipcLines, plan)
    end

    setupStage = 2
end

local function TeleportCrewToPlaneCenter(crew, planeActor)
    if not crew or not crew:IsValid() or not planeActor or not planeActor:IsValid() then return false end
    local pl = GetWorldLocation(planeActor)
    if not pl then return false end
    pcall(function() if crew.bLost then crew.bLost=false; crew:OnRep_Lost() end end)
    local ok = SetWorldLocation(crew, pl.X, pl.Y, pl.Z + 110.0)
    if ok then
        teleportCount = teleportCount + 1
        Log(string.format("Auto-teleported crew #%d back to cabin center (%.0f, %.0f, %.0f)",
            teleportCount, pl.X, pl.Y, pl.Z + 110.0))
    end
    return ok
end

local function IsPlaneAlive(pIdx, back)
    local p = planes[pIdx]
    if not p or not SafeIsValid(p.actor) then return false end
    local rp = back and back.planes and back.planes[pIdx] or nil
    if rp and rp.crash then return false end
    return true
end

local function FindNearestAlivePlane(loc, back, excludeIdx)
    local bestIdx = nil
    local bestD2 = 1e24
    for i = 1, #planes do
        if i ~= excludeIdx and IsPlaneAlive(i, back) then
            local pl = GetWorldLocation(planes[i].actor)
            if pl and loc then
                local dx, dy, dz = loc.X - pl.X, loc.Y - pl.Y, loc.Z - pl.Z
                local d2 = dx * dx + dy * dy + dz * dz
                if d2 < bestD2 then
                    bestD2 = d2
                    bestIdx = i
                end
            elseif not bestIdx then
                bestIdx = i
            end
        end
    end
    return bestIdx
end

local function planeXY(i,loc,pl)
    local yaw=math.rad(planes[i].actor:K2_GetActorRotation().Yaw)
    local co,si=math.cos(yaw),math.sin(yaw)
    local dx,dy=loc.X-pl.X,loc.Y-pl.Y
    return dx*co+dy*si, dy*co-dx*si, co, si
end

local function ClassifyCrewAirframeContact(crew, planeLocs, back)
    local loc = GetWorldLocation(crew)
    if not loc then return false, nil end
    local lost = false
    pcall(function() lost = crew.bLost end)
    local isFalling = false
    pcall(function()
        local mc = crew.CharacterMovement
        if mc and mc:IsValid() and mc.IsFalling then
            isFalling = mc:IsFalling()
        end
    end)

    local inAnyAlive = false
    local boardedIdx = nil
    local bestBoardDist2 = 1e24

    for i = 1, #planes do
        if IsPlaneAlive(i, back) and planeLocs[i] then
            local pl = planeLocs[i]
            local x,y=planeXY(i,loc,pl)
            local rx,ry,rz=x/100,y/100,(loc.Z-pl.Z)/100

            local inFuselage = (rx >= -18.0 and rx <= 16.5) and (math.abs(ry) <= 2.6) and (rz >= -2.2 and rz <= 4.8)
            local inWings    = (rx >= -6.0  and rx <= 6.0)  and (math.abs(ry) <= 13.0) and (rz >= -1.6 and rz <= 3.2)
            local inClosedCabin = (rx >= -15.0 and rx <= 13.0) and (math.abs(ry) <= 2.1) and (rz >= -0.4 and rz <= 2.6)

            if inFuselage or inWings then
                inAnyAlive = true
                if (not lost) and (inClosedCabin or (not isFalling)) then
                    local d2 = rx * rx + ry * ry + rz * rz
                    if d2 < bestBoardDist2 then
                        bestBoardDist2 = d2
                        boardedIdx = i
                    end
                end
            end
        end
    end
    return inAnyAlive, boardedIdx
end

local function InferSeatMeta(seatActor)
    local a = GetAddr(seatActor)
    if a ~= 0 and seatMeta[a] then return seatMeta[a] end
    local sl = GetWorldLocation(seatActor)
    if not sl or #planes == 0 then return nil end
    local bestIdx, bestD2 = 1, 1e24
    for i, p in ipairs(planes) do
        if SafeIsValid(p.actor) then
            local pl = GetWorldLocation(p.actor)
            if pl then
                local dx, dy, dz = sl.X - pl.X, sl.Y - pl.Y, sl.Z - pl.Z
                local d2 = dx * dx + dy * dy + dz * dz
                if d2 < bestD2 then bestD2 = d2; bestIdx = i end
            end
        end
    end
    local pl = GetWorldLocation(planes[bestIdx].actor) or { X = 0, Y = 0, Z = 0 }
    local kind = 0
    pcall(function() kind = seatActor.Kind end)
    local x,y=planeXY(bestIdx,sl,pl)
    local meta = {
        planeIdx = bestIdx,
        isToilet = (a ~= 0 and toiletSeatAddrs[a] == true),
        relX = x,
        relY = y,
        kind = kind,
    }
    if a ~= 0 then seatMeta[a] = meta end
    return meta
end

local function HandleEvacCommand(crashedIdx0, targetIdx0)
    local crashedIdx = crashedIdx0 + 1
    local crews = FindAllOf("TJCrew") or {}
    local survivors = {}
    if targetIdx0 ~= nil then
        local ti = targetIdx0 + 1
        if ti ~= crashedIdx and planes[ti] and SafeIsValid(planes[ti].actor) then
            table.insert(survivors, { idx = ti, actor = planes[ti].actor })
        end
    end
    if #survivors == 0 then
        for i, p in ipairs(planes) do
            if i ~= crashedIdx and SafeIsValid(p.actor) then
                table.insert(survivors, { idx = i, actor = p.actor })
            end
        end
    end
    if #survivors == 0 then
        Log("ALL planes crashed — evacuation unavailable.")
        return
    end
    -- Deliverable 9: Unhide target survivor immediately (regardless of distance >3km!) so evacuated players land in visible cabin!
    for _, s in ipairs(survivors) do
        SetPlaneHierarchyHidden(s.idx, false)
        lastOtherHiddenState[s.idx] = false
    end
    local crashedLoc = planes[crashedIdx] and SafeIsValid(planes[crashedIdx].actor) and GetWorldLocation(planes[crashedIdx].actor) or nil
    local moved = 0
    for _, c in ipairs(crews) do
        if SafeIsValid(c) then
            local cAddr = GetAddr(c)
            local home = (cAddr ~= 0) and crewHomePlane[cAddr] or nil
            local onCrashed = (home == crashedIdx)
            if home == nil and crashedLoc then
                local cl = GetWorldLocation(c)
                if cl then
                    local bestIdx, bestD2 = nil, 1e24
                    for i, p in ipairs(planes) do
                        local pl = SafeIsValid(p.actor) and GetWorldLocation(p.actor) or nil
                        if pl then
                            local dx, dy, dz = cl.X - pl.X, cl.Y - pl.Y, cl.Z - pl.Z
                            local d2 = dx * dx + dy * dy + dz * dz
                            if d2 < bestD2 then bestD2 = d2; bestIdx = i end
                        end
                    end
                    onCrashed = (bestIdx == crashedIdx)
                end
            end
            local seat=c.Seat
            if SafeIsValid(seat) then
                local kind=seat.Kind
                local meta=(kind==1 or kind==2 or kind==18) and InferSeatMeta(seat)
                onCrashed=meta and meta.planeIdx==crashedIdx
            end
            if onCrashed then
                local target = survivors[(moved % #survivors) + 1]
                -- Release both sides of the seat, even if the old plane can no
                -- longer process interactions. Suppress its delayed exit correction.
                if SafeIsValid(seat) then
                    pcall(function() c:ServerInteract(seat) end)
                    if SafeIsValid(seat) and GetAddr(seat.Occupant)==cAddr then
                        seat.Occupant=nil
                        seat:ForceNetUpdate()
                    end
                    if SafeIsValid(c.Seat) and GetAddr(c.Seat)==GetAddr(seat) then
                        c.Seat=nil
                        c:OnRep_Seat()
                        c:ForceNetUpdate()
                    end
                end
                crewPrevSeat[cAddr]=nil
                -- A survivor may be kilometres from its original stand.
                local oldParent=c:GetAttachParentActor()
                if SafeIsValid(oldParent) and GetAddr(oldParent)==GetAddr(planes[crashedIdx].actor) then
                    c:K2_DetachFromActor(1,1,1)
                end
                local okMove=TeleportCrewToPlaneCenter(c,target.actor)
                if okMove and SafeIsValid(c.Controller) and not c.Controller:IsLocalController() then
                    c.Controller:ClientSetLocation(c:K2_GetActorLocation(),c.Controller:GetControlRotation())
                end
                if okMove then
                    if cAddr ~= 0 then crewHomePlane[cAddr] = target.idx end
                    moved = moved + 1
                end
            end
        end
    end
    evacCount = evacCount + moved
    Log(string.format("EVAC_PLANE %d -> moved %d crew from Plane #%d to surviving Plane #%d (distance-independent)",
        crashedIdx0, moved, crashedIdx, survivors[1].idx))
end

-- Full-airframe-envelope real-time dynamic CG with strict airborne detachment cutoff
local function ComputeAndEmitOccupantCg(crews, ipcLines)
    if #planes == 0 then return end
    local planeLocs = {}
    local acc = {}
    for i, p in ipairs(planes) do
        if p.actor and p.actor:IsValid() then
            planeLocs[i] = GetWorldLocation(p.actor)
        end
        acc[i] = { mass = 0.0, mx = 0.0, my = 0.0, count = 0 }
    end

    local function AddActorIfAttachedToAirframe(actor, massKg)
        if not actor or not actor:IsValid() then return end
        local lost = false
        pcall(function() lost = actor.bLost end)
        if lost then return end -- Detached/lost in midair -> 0 CG effect!

        local loc = GetWorldLocation(actor)
        if not loc then return end

        local bestIdx = nil
        local bestDistSq = 1e18
        for i, pl in pairs(planeLocs) do
            if pl then
                local dx = loc.X - pl.X
                local dy = loc.Y - pl.Y
                local dz = loc.Z - pl.Z
                local d2 = dx * dx + dy * dy + dz * dz
                if d2 < bestDistSq then
                    bestDistSq = d2
                    bestIdx = i
                end
            end
        end
        if not bestIdx or not planeLocs[bestIdx] then return end

        local pl = planeLocs[bestIdx]
        local x,y=planeXY(bestIdx,loc,pl)
        local rx,ry,rz=x/100,y/100,(loc.Z-pl.Z)/100

        -- 2-box full-airframe physical contact envelope (tracks moving doors, ramps, nose, roof, wings!)
        local inFuselageOrMovingParts = (rx >= -18.0 and rx <= 16.5) and (math.abs(ry) <= 2.6) and (rz >= -2.2 and rz <= 4.8)
        local inWings                 = (rx >= -6.0  and rx <= 6.0)  and (math.abs(ry) <= 13.0) and (rz >= -1.6 and rz <= 3.2)
        if not (inFuselageOrMovingParts or inWings) then
            return -- Outside physical airframe -> detached, exclude immediately!
        end

        -- Exclude players freefalling off wings/roof/open ramps outside the closed cabin
        local isFalling = false
        pcall(function()
            local mc = actor.CharacterMovement
            if mc and mc:IsValid() and mc.IsFalling then
                isFalling = mc:IsFalling()
            end
        end)
        local insideClosedCabin = (rx >= -15.0 and rx <= 13.0) and (math.abs(ry) <= 2.1) and (rz >= -0.4 and rz <= 2.6)
        if isFalling and not insideClosedCabin then
            return
        end

        acc[bestIdx].mass  = acc[bestIdx].mass + massKg
        acc[bestIdx].mx    = acc[bestIdx].mx + massKg * rx
        acc[bestIdx].my    = acc[bestIdx].my + massKg * ry
        acc[bestIdx].count = acc[bestIdx].count + 1
    end

    -- Players-only CG (ATJCrew ONLY): strictly exclude ALL ATJItems and ALL NPC ATJPassengers!
    for _, c in ipairs(crews) do
        AddActorIfAttachedToAirframe(c, personMassKg)
    end

    for i = 1, #planes do
        local a = acc[i]
        local totalM = baseEmptyMassKg + a.mass
        local cgX = (totalM > 0) and (a.mx / totalM) or 0.0
        local cgY = (totalM > 0) and (a.my / totalM) or 0.0
        table.insert(ipcLines, string.format("CG %d %.1f %.5f %.5f %d", i - 1, a.mass, cgX, cgY, a.count))
    end
end

-- Deliverable 5: Maintain strict item ownership & manual cross-plane carrying,
-- and auto-destroy unheld airborne stray ATJItems > 25 m (2500 cm) from BOTH planes!
-- (CloneLateSpawnedPlane1Items permanently DELETED — zero Kind=22 luggage cloning!)
local function MaintainCabinItemsAndStrayCleanup(back, ipcLines)
    if setupStage ~= 2 or #planes == 0 then return end
    local p1 = planes[1] and planes[1].actor or nil
    local p2 = (#planes >= 2) and planes[2].actor or nil
    local p1Loc = SafeIsValid(p1) and GetWorldLocation(p1) or nil
    local p2Loc = SafeIsValid(p2) and GetWorldLocation(p2) or nil
    if not p1Loc then return end

    local rp1 = back and back.planes and back.planes[1] or nil
    local rp2 = back and back.planes and back.planes[2] or nil
    local anyAirborne = (rp1 and rp1.airborne) or (rp2 and rp2.airborne) or false
    local strayDistCm = 2500.0 -- 25 m

    local okIt, items = pcall(function() return FindAllOf("TJItem") end)
    if not okIt or not items then return end

    local destroyedStray = 0
    for _, it in ipairs(items) do
        if SafeIsValid(it) then
            local ia = GetAddr(it)
            local holder = nil
            pcall(function() holder = it.Holder end)
            local isHeld = SafeIsValid(holder)
            local il = GetWorldLocation(it)
            if il then
                local d1 = math.sqrt((il.X - p1Loc.X)^2 + (il.Y - p1Loc.Y)^2 + (il.Z - p1Loc.Z)^2)
                local d2 = p2Loc and math.sqrt((il.X - p2Loc.X)^2 + (il.Y - p2Loc.Y)^2 + (il.Z - p2Loc.Z)^2) or 1e9

                if (not isHeld) and anyAirborne and (d1 > strayDistCm) and (d2 > strayDistCm) then
                    pcall(function() it:K2_DestroyActor() end)
                    if ia ~= 0 then
                        planeAttachedItems[1][ia] = nil
                        planeAttachedItems[2][ia] = nil
                        itemOwnerPlane[ia] = nil
                        if ipcLines then table.insert(ipcLines, string.format("MAP_ITEM %x -1", ia)) end
                    end
                    destroyedStray = destroyedStray + 1
                elseif not isHeld then
                    -- Detect which cabin an unheld item rests in (supports manual carrying between planes!)
                    local inP1 = (math.abs(il.Y - p1Loc.Y) <= 300.0) and (il.X - p1Loc.X >= -1600.0) and (il.X - p1Loc.X <= 1400.0) and (il.Z - p1Loc.Z >= -150.0) and (il.Z - p1Loc.Z <= 350.0)
                    local inP2 = p2Loc and (math.abs(il.Y - p2Loc.Y) <= 300.0) and (il.X - p2Loc.X >= -1600.0) and (il.X - p2Loc.X <= 1400.0) and (il.Z - p2Loc.Z >= -150.0) and (il.Z - p2Loc.Z <= 350.0) or false
                    local newOwner = nil
                    if inP1 and (not inP2 or d1 <= d2) then newOwner = 1
                    elseif inP2 then newOwner = 2 end

                    if newOwner ~= nil and ia ~= 0 and itemOwnerPlane[ia] ~= newOwner then
                        local prevOwner = itemOwnerPlane[ia]
                        if prevOwner == 1 or prevOwner == 2 then
                            planeAttachedItems[prevOwner][ia] = nil
                        end
                        -- Do NOT call K2_AttachToActor/K2_SetActorRelativeLocation on physics ATJItems;
                        -- C++ 60 FPS treadmill moves unheld items rigidly using MAP_ITEM ownership!
                        planeAttachedItems[newOwner][ia] = it
                        itemOwnerPlane[ia] = newOwner
                        if ipcLines then table.insert(ipcLines, string.format("MAP_ITEM %x %d", ia, newOwner - 1)) end
                    end
                end
            end
        end
    end
    if destroyedStray > 0 then
        Log(string.format("Destroyed %d stray unheld airborne ATJItem(s) >25m from both planes", destroyedStray))
    end
end

-- Deliverable 10 & 11: Attach ALL 7 native ATJHazard types rigidly to owning plane & isolate suction_loop audio!
local function HandleAttachHazardCommand(hzAddr, planeIdx0)
    local pi = planeIdx0 + 1
    local plActor = planes[pi] and planes[pi].actor or nil
    if not SafeIsValid(plActor) or not hzAddr or hzAddr == 0 then return end
    local okH, hazards = pcall(function() return FindAllOf("TJHazard") end)
    if not okH or not hazards then return end
    for _, hz in ipairs(hazards) do
        if SafeIsValid(hz) and GetAddr(hz) == hzAddr then
            pcall(function() hz:K2_AttachToActor(plActor, FName("None"), 1, 1, 1, false) end)
            planeAttachedHazards[pi][hzAddr] = hz
            hazardOwnerPlane[hzAddr] = pi
            local isOtherHidden = (lastOtherHiddenState[pi] == true)
            if isOtherHidden then
                pcall(function() hz:SetActorHiddenInGame(true) end)
                SetActorAudioComponentsMuted(hz, true)
            end
            Log(string.format("Attached native ATJHazard %x rigidly to Plane #%d", hzAddr, pi))
            return
        end
    end
end

local function AuditAndIsolateHazards(localPlaneIdx0, ipcLines)
    if setupStage ~= 2 or #planes == 0 then return end
    local p1 = planes[1] and planes[1].actor or nil
    local p2 = (#planes >= 2) and planes[2].actor or nil
    local l1 = SafeIsValid(p1) and GetWorldLocation(p1) or nil
    local l2 = SafeIsValid(p2) and GetWorldLocation(p2) or nil
    if not l1 then return end

    local localPi = (localPlaneIdx0 == 1) and 2 or 1
    local okH, hazards = pcall(function() return FindAllOf("TJHazard") end)
    if not okH or not hazards then return end

    for _, hz in ipairs(hazards) do
        if SafeIsValid(hz) then
            local ha = GetAddr(hz)
            if ha ~= 0 then
                local owner = hazardOwnerPlane[ha]
                if owner == nil then
                    local hl = GetWorldLocation(hz)
                    if hl then
                        local d1 = (hl.X - l1.X)^2 + (hl.Y - l1.Y)^2 + (hl.Z - l1.Z)^2
                        local d2 = l2 and ((hl.X - l2.X)^2 + (hl.Y - l2.Y)^2 + (hl.Z - l2.Z)^2) or 1e24
                        owner = (d2 < d1) and 2 or 1
                        local plActor = planes[owner] and planes[owner].actor or nil
                        if SafeIsValid(plActor) then
                            pcall(function() hz:K2_AttachToActor(plActor, FName("None"), 1, 1, 1, false) end)
                        end
                        planeAttachedHazards[owner][ha] = hz
                        hazardOwnerPlane[ha] = owner
                        if ipcLines then table.insert(ipcLines, string.format("MAP_HAZARD %x %d", ha, owner - 1)) end
                    end
                end
                if owner == 1 or owner == 2 then
                    -- Deliverable 11: Mute suction_loop / hazard audio on the OTHER plane!
                    SetActorAudioComponentsMuted(hz, owner ~= localPi)
                end
            end
        end
    end
end

-- Deliverable 8: Next-Day (Results/GameOver -> Boarding) Complete Reset + BOTH-Planes Cleanup!
local function PerformNextDayReset(ipcLines, reason)
    recovery.reset()
    crewHomePlane = {}
    if setupStage ~= 2 or #planes == 0 then return end
    local p1 = planes[1] and planes[1].actor or nil
    local p2 = (#planes >= 2) and planes[2].actor or nil
    if not SafeIsValid(p1) then return end

    local world = nil
    pcall(function() world = p1:GetWorld() end)
    local p1Loc = planes[1].baseLoc or p1BaseLoc
    p1BaseLoc = { X = p1Loc.X, Y = p1Loc.Y, Z = p1Loc.Z }

    -- 1. Reset Plane #2 back to Y = +2550 cm (exact parked origin) & unhide BOTH planes!
    if SafeIsValid(p2) then
        local p2ResetLoc = { X = p1BaseLoc.X, Y = p1BaseLoc.Y + planeLateralOffsetCm, Z = p1BaseLoc.Z }
        planes[2].baseLoc = p2ResetLoc
        pcall(function()
            p2:K2_SetActorLocationAndRotation(p2ResetLoc, { Pitch = 0, Yaw = 0, Roll = 0 }, false, {}, true)
        end)
    end
    SetPlaneHierarchyHidden(1, false)
    if #planes >= 2 then SetPlaneHierarchyHidden(2, false) end
    lastOtherHiddenState = {}

    -- 2. Destroy ALL residual ATJHazards on BOTH Plane #1 and Plane #2!
    local cleanedHazards = 0
    local okH, hazards = pcall(function() return FindAllOf("TJHazard") end)
    if okH and hazards then
        for _, hz in ipairs(hazards) do
            if SafeIsValid(hz) then
                pcall(function() hz:K2_DestroyActor() end)
                cleanedHazards = cleanedHazards + 1
            end
        end
    end
    planeAttachedHazards = { [1] = {}, [2] = {} }
    hazardOwnerPlane = {}

    -- 3. Clean scattered ATJItems on BOTH Plane #1 and Plane #2!
    --    Destroy all old Plane #2 items + any luggage/scattered/outside-cabin items on Plane #1!
    local cleanedItems = 0
    local okIt, items = pcall(function() return FindAllOf("TJItem") end)
    if okIt and items then
        for _, it in ipairs(items) do
            if SafeIsValid(it) then
                local ia = GetAddr(it)
                local holder = nil
                pcall(function() holder = it.Holder end)
                if not SafeIsValid(holder) then
                    local k = SafeReadNumProp(it, "Kind", -1)
                    local il = GetWorldLocation(it)
                    local inP1Cabin = il and (math.abs(il.Y - p1BaseLoc.Y) <= 300.0)
                        and (il.X - p1BaseLoc.X >= -1600.0) and (il.X - p1BaseLoc.X <= 1400.0)
                        and (il.Z - p1BaseLoc.Z >= -150.0) and (il.Z - p1BaseLoc.Z <= 350.0) or false
                    local isP2Item = (ia ~= 0 and itemOwnerPlane[ia] == 2) or (il and (il.Y - p1BaseLoc.Y) > 700.0)
                    local isNonEquipOrStray = (not TOOL_CLOSET_WHITELIST[k]) or (not inP1Cabin)
                    if isP2Item or isNonEquipOrStray then
                        pcall(function() it:K2_DestroyActor() end)
                        cleanedItems = cleanedItems + 1
                        if ia ~= 0 then
                            planeAttachedItems[1][ia] = nil
                            planeAttachedItems[2][ia] = nil
                            itemOwnerPlane[ia] = nil
                            if ipcLines then table.insert(ipcLines, string.format("MAP_ITEM %x -1", ia)) end
                        end
                    end
                end
            end
        end
    end
    planeAttachedItems[2] = {}

    -- 4. Notify C++ NEXT_DAY_RESET synchronously BEFORE re-cloning items so C++ clears old Day-1
    --    g_planeItems/g_objToPlane FIRST and preserves all freshly registered Day-2 MAP_ITEM entries!
    WriteIpc({ "NEXT_DAY_RESET" })
    plane2ToolClosetClonedForDay = false
    if SafeIsValid(world) then
        local clonedNow = PopulatePlane2ToolClosetOnce(world, p1, p2, ipcLines, "next_day_reset")
        if clonedNow == 0 and SafeIsValid(p2) then
            ScheduleGameThreadDelay(1.5, function()
                if hostModeActive and (not plane2ToolClosetClonedForDay) and #planes >= 2 then
                    local defIpc = {}
                    PopulatePlane2ToolClosetOnce(world, planes[1].actor, planes[2].actor, defIpc, "next_day_deferred_once")
                    if #defIpc > 0 then WriteIpc(defIpc) end
                end
            end)
        end
    end

    -- 5. Reset boarding/weather tracking (NEXT_DAY_RESET already sent synchronously before item re-clone!)
    paxAssignedPlane = {}
    paxBoardedPlane = {}
    paxRouteSent = {}
    paxLobbySpot = {}
    paxAssignCounter = 0
    lastSyncedContractKey = nil
    pendingNextDayAfterCrash = false
    Log(string.format("NEXT_DAY_RESET (%s): Plane #2 reset to Y=+%.0f cm, cleanedHazards=%d cleanedItems=%d, tool-closet repopulated",
        tostring(reason), planeLateralOffsetCm, cleanedHazards, cleanedItems))
end

local function IsPlaneParked(pIdx, back)
    if not IsPlaneAlive(pIdx, back) then return false end
    local rp = back and back.planes and back.planes[pIdx] or nil
    if rp and (rp.airborne or (rp.spd and rp.spd > 3.0)) then return false end
    local p = planes[pIdx]
    if not p or not p.baseLoc then return true end
    local pl = GetWorldLocation(p.actor)
    if not pl then return false end
    local dx, dy, dz = pl.X - p.baseLoc.X, pl.Y - p.baseLoc.Y, pl.Z - p.baseLoc.Z
    return (dx * dx + dy * dy + dz * dz) <= (400.0 * 400.0)
end

local function IsPointInsideCabin(loc, pLoc, i)
    if not loc or not pLoc then return false end
    local rx,ry=planeXY(i,loc,pLoc)
    local rz=loc.Z-pLoc.Z
    return rx >= -1450.0 and rx <= 1250.0 and math.abs(ry) <= 215.0 and rz >= -50.0 and rz <= 260.0
end

local function FormatPaxRouteCmd(pAddr, targetPlane, wps)
    local parts = { string.format("PAX_ROUTE %x %d %d", pAddr, targetPlane, #wps) }
    for _, wp in ipairs(wps) do
        table.insert(parts, string.format("%.1f %.1f %.1f", wp.X, wp.Y, wp.Z))
    end
    return table.concat(parts, " ")
end

-- Smooth 60 FPS NPC apron routing via C++ Hook_PassengerTick (ZERO Lua SetWorldLocation twitching!):
--   * Plane #1 NPCs inside terminal/near Plane #1 run 100% native ATJPassenger::Tick through GATE 13.
--   * Plane #2 NPCs walk natively OUT of GATE 13 FIRST (no glass-wall bumping!), then C++ routes them
--     smoothly around Plane #1's nose corridor (X=+1680) to Plane #2's boarding arch, stairs & cabin door.
--   * Once inside a plane's cabin, native Tick takes over and keeps them aboard their assigned plane.
--   * If an NPC's assigned plane departs before boarding, redirect to the remaining parked plane;
--     if BOTH planes depart, route back to the terminal lobby (PState=1).
local function UpdateNpcBoardingAndRedirection(back, ipcLines)
    if setupStage ~= 2 or #planes == 0 or not ipcLines then return end
    local okPax, paxList = pcall(function() return FindAllOf("TJPassenger") end)
    if not okPax or not paxList or #paxList == 0 then return end

    local p1Parked = IsPlaneParked(1, back)
    local p2Parked = (#planes >= 2) and IsPlaneParked(2, back) or false
    local parkedPlanes = {}
    if p1Parked then table.insert(parkedPlanes, 1) end
    if p2Parked then table.insert(parkedPlanes, 2) end

    local pLocs = {}
    for i = 1, #planes do
        if SafeIsValid(planes[i].actor) then pLocs[i] = GetWorldLocation(planes[i].actor) end
    end
    local p1X, p1Y, p1Z = p1BaseLoc.X, p1BaseLoc.Y, p1BaseLoc.Z

    for _, px in ipairs(paxList) do
        if SafeIsValid(px) then
            local pAddr = GetAddr(px)
            if pAddr ~= 0 then
                local loc = GetWorldLocation(px)
                local pState = -1
                pcall(function() pState = px.PState end)

                -- Lock NPCs already inside a plane's cabin so departing planes keep their passengers aboard!
                if paxBoardedPlane[pAddr] == nil and loc then
                    for pi = 1, #planes do
                        if pLocs[pi] and IsPointInsideCabin(loc, pLocs[pi], pi) then
                            paxBoardedPlane[pAddr] = pi
                            table.insert(ipcLines, string.format("MAP_PAX %x %d", pAddr, pi - 1))
                            if paxRouteSent[pAddr] ~= nil then
                                table.insert(ipcLines, string.format("PAX_ROUTE_CLEAR %x", pAddr))
                                paxRouteSent[pAddr] = nil
                            end
                            pcall(function() px:K2_AttachToActor(planes[pi].actor, FName("None"), 1, 1, 1, false) end)
                            Log(string.format("NPC %x boarded Plane #%d (locked aboard)", pAddr, pi))
                            break
                        end
                    end
                end

                -- Record terminal lobby waiting spot while queuing / offering
                if (pState == 0 or pState == 1) and loc and paxBoardedPlane[pAddr] == nil and paxLobbySpot[pAddr] == nil then
                    paxLobbySpot[pAddr] = { X = loc.X, Y = loc.Y, Z = loc.Z }
                end

                -- Route unboarded boarding NPCs (PState == 2) or NPCs already redirected
                if paxBoardedPlane[pAddr] == nil and loc and (pState == 2 or paxRouteSent[pAddr] ~= nil) then
                    local assigned = paxAssignedPlane[pAddr]
                    local targetPlane = 0

                    if #parkedPlanes == 0 then
                        targetPlane = 0 -- both planes departed -> return to terminal lobby
                    else
                        if assigned == nil then
                            paxAssignCounter = paxAssignCounter + 1
                            assigned = parkedPlanes[((paxAssignCounter - 1) % #parkedPlanes) + 1]
                            paxAssignedPlane[pAddr] = assigned
                            Log(string.format("NPC %x assigned to Plane #%d", pAddr, assigned))
                        elseif not ((assigned == 1 and p1Parked) or (assigned == 2 and p2Parked)) then
                            assigned = parkedPlanes[1]
                            paxAssignedPlane[pAddr] = assigned
                            Log(string.format("NPC %x redirected -> Plane #%d (previous plane departed)", pAddr, assigned))
                        end
                        targetPlane = assigned
                    end

                    if targetPlane == 1 then
                        table.insert(ipcLines, string.format("MAP_PAX %x 0", pAddr))
                        if loc.Y < p1Y + 400.0 then
                            -- Already near Plane #1 / inside terminal -> 100% native 60 FPS GATE 13 walk!
                            if paxRouteSent[pAddr] ~= nil then
                                table.insert(ipcLines, string.format("PAX_ROUTE_CLEAR %x", pAddr))
                                paxRouteSent[pAddr] = nil
                            end
                        elseif paxRouteSent[pAddr] ~= 1 then
                            -- Over on Plane #2's side after Plane #2 departed -> detour around Plane #1 nose back to arch
                            local wps = {
                                { X = p1X + 1680.0, Y = loc.Y,        Z = p1Z - 160.0 },
                                { X = p1X + 1680.0, Y = p1Y - 545.0,  Z = p1Z - 160.0 },
                                { X = p1X + 860.0,  Y = p1Y - 545.0,  Z = p1Z - 160.0 },
                            }
                            table.insert(ipcLines, FormatPaxRouteCmd(pAddr, 1, wps))
                            paxRouteSent[pAddr] = 1
                        end
                    elseif targetPlane == 2 and pLocs[2] then
                        -- Wait until NPC walks OUT of GATE 13 natively (Y >= p1Y - 580) before taking over on the apron!
                        if loc.Y >= p1Y - 580.0 and paxRouteSent[pAddr] ~= 2 then
                            local p2L = pLocs[2]
                            local wps = {}
                            if loc.Y < p2L.Y - 600.0 then
                                table.insert(wps, { X = p1X + 1680.0, Y = p1Y - 545.0, Z = p1Z - 160.0 })
                                table.insert(wps, { X = p1X + 1680.0, Y = p2L.Y - 545.0, Z = p1Z - 160.0 })
                            end
                            table.insert(wps, { X = p2L.X + 860.0, Y = p2L.Y - 545.0, Z = p2L.Z - 160.0 })
                            table.insert(wps, { X = p2L.X + 860.0, Y = p2L.Y - 360.0, Z = p2L.Z - 160.0 })
                            table.insert(wps, { X = p2L.X + 860.0, Y = p2L.Y - 190.0, Z = p2L.Z + 85.0 })
                            table.insert(wps, { X = p2L.X + 860.0, Y = p2L.Y,         Z = p2L.Z + 90.0 })
                            table.insert(ipcLines, string.format("MAP_PAX %x 1", pAddr))
                            table.insert(ipcLines, FormatPaxRouteCmd(pAddr, 2, wps))
                            paxRouteSent[pAddr] = 2
                            Log(string.format("NPC %x exited GATE 13 -> smooth C++ apron route to Plane #2", pAddr))
                        end
                    elseif targetPlane == 0 then
                        if loc.Y < p1Y - 650.0 then
                            -- Already inside terminal -> wait in queue natively
                            pcall(function() px.PState = 1 end)
                            if paxRouteSent[pAddr] ~= nil then
                                table.insert(ipcLines, string.format("PAX_ROUTE_CLEAR %x", pAddr))
                                paxRouteSent[pAddr] = nil
                            end
                        elseif paxRouteSent[pAddr] ~= 0 then
                            local spot = paxLobbySpot[pAddr] or { X = p1X + 860.0, Y = p1Y - 900.0, Z = p1Z - 160.0 }
                            local wps = {}
                            if loc.Y > p1Y + 400.0 then
                                table.insert(wps, { X = p1X + 1680.0, Y = loc.Y,       Z = p1Z - 160.0 })
                                table.insert(wps, { X = p1X + 1680.0, Y = p1Y - 580.0, Z = p1Z - 160.0 })
                            end
                            table.insert(wps, { X = p1X + 860.0, Y = p1Y - 580.0, Z = p1Z - 160.0 })
                            table.insert(wps, spot)
                            table.insert(ipcLines, FormatPaxRouteCmd(pAddr, 0, wps))
                            paxRouteSent[pAddr] = 0
                            Log(string.format("NPC %x returning to terminal lobby (both planes departed)", pAddr))
                        end
                    end
                end
            end
        end
    end
end

-- Keybinds
cabinLayout.bind(MOD_DIR, Key.F9, function()
    local wid = lastTestWarnTime % 11
    lastTestWarnTime = lastTestWarnTime + 1
    table.insert(fallbackWarnQueue, wid)
    Log("Queued TEST_WARN id=" .. tostring(wid))
end)

cabinLayout.bind(MOD_DIR, Key.PAGE_UP, function()
    table.insert(pendingTrimQueue, "TRIM 0.5")
    Log("Manual pitch trim: NOSE UP (+0.5 deg)")
end)

cabinLayout.bind(MOD_DIR, Key.PAGE_DOWN, function()
    table.insert(pendingTrimQueue, "TRIM -0.5")
    Log("Manual pitch trim: NOSE DOWN (-0.5 deg)")
end)

cabinLayout.bind(MOD_DIR, Key.HOME, function()
    table.insert(pendingTrimQueue, "TRIM_RESET")
    Log("Manual pitch trim: RESET (0.0 deg)")
end)

-- Fast seat-exit watcher: fixes ATJCrew::StandUp ejecting toilet occupants outside & Plane #2 occupants onto Plane #1's right wing!
local function CheckCrewSeatExits(crews)
    if #planes == 0 or not crews then return end
    for _, c in ipairs(crews) do
        if SafeIsValid(c) then
            local cAddr = GetAddr(c)
            if cAddr ~= 0 then
                local curSeat = nil
                pcall(function() curSeat = c.Seat end)
                if SafeIsValid(curSeat) then
                    local meta = InferSeatMeta(curSeat)
                    -- ONLY track aircraft seats (Pilot=1, Copilot=2, Pax/Toilet=18); NEVER baggage tug (Kind=32) or other stations!
                    if meta and (meta.kind == 1 or meta.kind == 2 or meta.kind == 18) then
                        crewPrevSeat[cAddr] = meta
                        crewHomePlane[cAddr] = meta.planeIdx
                    else
                        crewPrevSeat[cAddr] = nil
                    end
                elseif crewPrevSeat[cAddr] ~= nil then
                    local prev = crewPrevSeat[cAddr]
                    crewPrevSeat[cAddr] = nil
                    local targetPlane = planes[prev.planeIdx] and planes[prev.planeIdx].actor or nil
                    if IsPlaneAlive(prev.planeIdx,lastBack) and not targetPlane.F.bCrashed then
                        local pl = GetWorldLocation(targetPlane)
                        local cl = GetWorldLocation(c)
                        if pl then
                            local x,y,co,si=planeXY(prev.planeIdx,cl or pl,pl)
                            local tx = (prev.relX > 760.0) and (prev.relX - 75.0) or prev.relX
                            if prev.exterior and math.abs(prev.relY)<=185 then
                                roofExit(c,prev,pl,cl,co,si,SetWorldLocation)
                            elseif prev.exterior then
                                local aisle = math.min(590,prev.relX)
                                SetWorldLocation(c,pl.X+aisle*co,pl.Y+aisle*si,pl.Z+95)
                            elseif prev.isToilet then
                                local fx, fy = cabinLayout.toiletExit(prev)
                                SetWorldLocation(c, pl.X+fx*co-fy*si, pl.Y+fx*si+fy*co, pl.Z+95.0)
                                Log(string.format("Corrected toilet seat exit -> Plane #%d lavatory front (rel %.0f, %.0f, 95)",
                                    prev.planeIdx, fx, fy))
                            elseif prev.planeIdx == 2 and cl then
                                -- C++ Hook_CrewStandUp already lands Frame-0 in Plane #2! Only correct if actually outside or window-pinched.
                                local isOuterWindowCabinSeat = (prev.relX ~= nil and prev.relX < COCKPIT_BULKHEAD_REL_X)
                                    and (prev.relY ~= nil and math.abs(prev.relY) >= 120.0)
                                local outsideP2 = (math.abs(y) > 185.0) or (cl.Z < pl.Z - 40.0) or (math.abs(x) > 1250.0)
                                local pinchedByWindow = isOuterWindowCabinSeat and (math.abs(y) > 135.0)
                                if outsideP2 or pinchedByWindow then
                                    SetWorldLocation(c, pl.X+tx*co, pl.Y+tx*si, pl.Z+95.0)
                                    Log(string.format("Corrected Plane #2 seat exit -> Plane #2 aisle (rel %.0f, 0, 95)", tx))
                                end
                            elseif prev.planeIdx == 1 and cl then
                                local isOuterWindowCabinSeat = (prev.relX ~= nil and prev.relX < COCKPIT_BULKHEAD_REL_X)
                                    and (prev.relY ~= nil and math.abs(prev.relY) >= 120.0)
                                local outsideP1 = (math.abs(y) > 185.0) or (cl.Z < pl.Z - 40.0) or (math.abs(x) > 1250.0)
                                local pinchedByWindow = isOuterWindowCabinSeat and (math.abs(y) > 135.0)
                                if outsideP1 or pinchedByWindow then
                                    SetWorldLocation(c, pl.X+tx*co, pl.Y+tx*si, pl.Z+95.0)
                                    Log(string.format("Corrected Plane #1 seat exit -> Plane #1 aisle (rel %.0f, 0, 95)", tx))
                                end
                            end
                        end
                    end
                end
            end
        end
    end
end

-- Strict Host-Only & Active-Match Guard:
-- In UE5, AGameModeBase (ATJGameMode) exists ONLY on the authoritative server/host — NEVER on remote clients!
-- Main Menu (ATJMenuGameMode) and Showcase (ATJShowcaseGameMode) are also excluded so menu showcase planes NEVER trigger mods/warnings.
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

local function ResetAllLuaFleetState()
    setupStage = 0
    setupDoneForWorld = nil
    phase1WorldAddr = nil
    phase1ResetSentForWorld = nil
    phase1AckLogged = false
    phase2AckLogged = false
    planes = {}
    registeredStations = {}
    registeredStationCount = 0
    registeredSeats = {}
    registeredVtbls = {}
    lastStationAuditTick = 0
    toiletStations = {}
    toiletSeatAddrs = {}
    seatMeta = {}
    crewPrevSeat = {}
    crewHomePlane = {}
    recovery.reset()
    lastOtherHiddenState = {}
    planePaxSeats = {}
    planePaxSeatAddrs = {}
    paxAssignedPlane = {}
    paxBoardedPlane = {}
    paxLobbySpot = {}
    paxRouteSent = {}
    paxAssignCounter = 0
    planeAttachedStations = { [1] = {}, [2] = {} }
    planeAttachedItems = { [1] = {}, [2] = {} }
    planeAttachedHazards = { [1] = {}, [2] = {} }
    itemOwnerPlane = {}
    hazardOwnerPlane = {}
    plane2ToolClosetClonedForDay = false
    prevGamePhase = -1
    airportContext = {}
    pendingNextDayAfterCrash = false
    gameThreadDelayedTasks = {}
    lastItemScanTick = 0
    lastHazardAuditTick = 0
    stairTruckComp1 = nil
    stairTruckActor2 = nil
    pendingPhase2Ipc = {}
    pendingHazardMapIpc = {}
    lastProcessedCmdId = 0
    lastSyncedContractKey = nil
    lastBack = {
        alive = false,
        host = false,
        hooksCrew = false,
        hooksPC = false,
        hooksPlane = false,
        hooksSteam = false,
        fleetCount = 0,
        mappedStations = 0,
        tmLocal = 0,
        tmOtherHide = false,
        tmOtherDist = 0.0,
        cmds = {},
        planes = {},
    }
end

local function ResolveLocalPlayerPlaneAndPawn(pcs)
    local localPC = nil
    if pcs then
        for _, pc in ipairs(pcs) do
            if SafeIsValid(pc) then
                local okLoc, isLoc = pcall(function() return pc:IsLocalController() end)
                if okLoc and isLoc == true then
                    localPC = pc
                    break
                end
            end
        end
        if not localPC and #pcs > 0 and SafeIsValid(pcs[1]) then
            localPC = pcs[1]
        end
    end
    if not localPC then return 0, 0 end
    local pawn = nil
    pcall(function() pawn = localPC.Pawn end)
    if not SafeIsValid(pawn) then return 0, 0 end
    local pawnAddr = GetAddr(pawn)
    local curSeat = nil
    pcall(function() curSeat = pawn.Seat end)
    local meta = SafeIsValid(curSeat) and InferSeatMeta(curSeat) or nil
    if meta and (meta.planeIdx == 1 or meta.planeIdx == 2) then
        return pawnAddr, meta.planeIdx - 1
    end
    local ploc = GetWorldLocation(pawn)
    if ploc and #planes >= 2 and SafeIsValid(planes[1].actor) and SafeIsValid(planes[2].actor) then
        local l1 = GetWorldLocation(planes[1].actor)
        local l2 = GetWorldLocation(planes[2].actor)
        if l1 and l2 then
            local d1 = (ploc.X - l1.X)^2 + (ploc.Y - l1.Y)^2 + (ploc.Z - l1.Z)^2
            local d2 = (ploc.X - l2.X)^2 + (ploc.Y - l2.Y)^2 + (ploc.Z - l2.Z)^2
            if d2 < d1 then return pawnAddr, 1 end
            return pawnAddr, 0
        end
    end
    return pawnAddr, 0
end

local function AuditUnmappedStations(ipcLines)
    if setupStage ~= 2 or #planes < 2 then return end
    if not SafeIsValid(planes[1].actor) or not SafeIsValid(planes[2].actor) then return end
    local l1 = GetWorldLocation(planes[1].actor)
    local l2 = GetWorldLocation(planes[2].actor)
    if not l1 or not l2 then return end
    local allSt = FindAllOf("TJStation") or {}
    local added = 0
    for _, st in ipairs(allSt) do
        if SafeIsValid(st) then
            local a = GetAddr(st)
            if a ~= 0 and registeredStations[a] == nil and not st:IsActorBeingDestroyed()
                and GetAddr(st:GetWorld()) == setupDoneForWorld then
                local kind = SafeReadNumProp(st, "Kind", -1)
                -- Destroyed native seats may stay in the object array until GC,
                -- with no collision and an identity transform at the origin.
                if kind >= 0 and not AIRPORT_ONLY_KINDS[kind] and (kind ~= 18 or st:GetActorEnableCollision()) then
                    local sl = GetWorldLocation(st)
                    if sl then
                        local rx1, ry1, rz1 = sl.X - l1.X, sl.Y - l1.Y, sl.Z - l1.Z
                        local rx2, ry2, rz2 = sl.X - l2.X, sl.Y - l2.Y, sl.Z - l2.Z
                        local inP1 = (ry1 >= -780.0) and ((rx1 >= -1500.0 and rx1 <= 1450.0 and math.abs(ry1) <= 260.0 and rz1 >= -80.0 and rz1 <= 380.0)
                            or (rx1 >= -650.0 and rx1 <= 650.0 and math.abs(ry1) <= 780.0 and rz1 >= -120.0 and rz1 <= 260.0)
                            or (kind == 34 and rx1 >= -1500.0 and rx1 <= 1450.0 and math.abs(ry1) <= 450.0 and rz1 >= -220.0 and rz1 <= 320.0))
                        local inP2 = (rx2 >= -1500.0 and rx2 <= 1450.0 and math.abs(ry2) <= 260.0 and rz2 >= -80.0 and rz2 <= 380.0)
                            or (rx2 >= -650.0 and rx2 <= 650.0 and math.abs(ry2) <= 780.0 and rz2 >= -120.0 and rz2 <= 260.0)
                            or (kind == 34 and rx2 >= -1500.0 and rx2 <= 1450.0 and math.abs(ry2) <= 450.0 and rz2 >= -220.0 and rz2 <= 320.0)
                        local d1 = rx1*rx1 + ry1*ry1 + rz1*rz1
                        local d2 = rx2*rx2 + ry2*ry2 + rz2*rz2
                        local pidx = nil
                        if inP1 and (not inP2 or d1 <= d2) then pidx = 0
                        elseif inP2 then pidx = 1 end
                        if pidx ~= nil then
                            local targetPlaneActor = planes[pidx + 1] and planes[pidx + 1].actor or nil
                            if SafeIsValid(targetPlaneActor) then
                                pcall(function() st:K2_AttachToActor(targetPlaneActor, FName("None"), 1, 1, 1, false) end)
                            end
                            planeAttachedStations[pidx + 1][a] = st
                            if kind == 1 or kind == 2 then
                                RegisterSeatMapping(a, pidx, 0.50, ipcLines)
                            else
                                RegisterStationMapping(a, pidx, ipcLines)
                            end
                            added = added + 1
                        end
                    end
                end
            end
        end
    end
    if added > 0 then
        Log(string.format("Late-station audit mapped +%d station(s) (total registered=%d)", added, registeredStationCount))
    end
end

-- Strictly serial single-threaded game-thread tick chain (ZERO concurrent LoopAsync lua_State* races!):
--   * Next 50 ms tick is scheduled ONLY AFTER the current tick returns completely!
--   * All delayed callbacks run via ScheduleGameThreadDelay inside DrainGameThreadDelayedTasks() on the Game Thread.
--   * Every 100ms (10 Hz): fast seat-exit watcher
--   * Every 200ms (5 Hz): full IPC / CG / boarding / weather / hazard sync
local loopTick = 0
local function RunGameTickBody()
        loopTick = loopTick + 1
        if hostModeActive and #planes > 0 and (loopTick % 4 ~= 0) then
            if (loopTick % 2 == 0) then
                local fastCrews = FindAllOf("TJCrew") or {}
                CheckCrewSeatExits(fastCrews)
            end
            return
        end

        local ipcLines = {}
        local back = ReadToLua()
        lastBack = back

        local allPlanes = FindAllOf("TJPlane") or {}
        local isHost, hostReason = IsAuthoritativeHostedMatch(allPlanes[1])
        if (not isHost) or #allPlanes == 0 then
            local reason = (#allPlanes == 0) and (isHost and "no_plane" or hostReason) or hostReason
            local needReset = hostModeActive or setupStage > 0 or setupDoneForWorld ~= nil or lastPassiveReason ~= reason or back.host or back.fleetCount > 0
            if needReset then
                local reasonChanged = (lastPassiveReason ~= reason) or hostModeActive
                ResetAllLuaFleetState()
                hostModeActive = false
                lastPassiveReason = reason
                WriteIpc({ "SET_HOST_MODE 0", "RESET_FLEET" })
                if reasonChanged then
                    Log("Mode=VANILLA_PASSIVE (reason=" .. tostring(reason) .. "): menu or non-host client -> all models, physics, and warnings strictly vanilla")
                end
            end
            return
        end

        if not hostModeActive then
            hostModeActive = true
            lastPassiveReason = nil
            Log("Mode=HOST_ACTIVE (ATJGameMode + ATJGameState + Authority verified): enabling AirbusChaosMod twin fleet")
        end

        -- ACK-driven SET_HOST_MODE 1: keep re-sending until C++ confirms HOST=1
        if not back.host then
            table.insert(ipcLines, "SET_HOST_MODE 1")
        end


        -- ACK-driven vtable hooks on Crew & PlayerController: keep re-sending until C++ confirms crew=1 & pc=1!
        local crews = FindAllOf("TJCrew") or {}
        local pcs = FindAllOf("TJPlayerController") or {}
        if not back.hooksCrew then
            local cObj = nil
            if #crews > 0 and SafeIsValid(crews[1]) then
                cObj = crews[1]
            else
                local cdo = StaticFindObject("/Script/TrashJet.Default__TJCrew")
                if SafeIsValid(cdo) then cObj = cdo end
            end
            if cObj then
                local addr = GetAddr(cObj)
                if addr ~= 0 then
                    table.insert(ipcLines, string.format("HOOK_CREW %x", addr))
                end
            end
        end
        if not back.hooksPC then
            local pcObj = nil
            if #pcs > 0 and SafeIsValid(pcs[1]) then
                pcObj = pcs[1]
            else
                local cdo = StaticFindObject("/Script/TrashJet.Default__TJPlayerController")
                if SafeIsValid(cdo) then pcObj = cdo end
            end
            if pcObj then
                local addr = GetAddr(pcObj)
                if addr ~= 0 then
                    table.insert(ipcLines, string.format("HOOK_PC %x", addr))
                end
            end
        end

        -- Two-phase ACK-driven setup so ATJPlane::BeginPlay+Tick hooks are CONFIRMED by C++ BEFORE spawning Plane #2
        local ranPhase2ThisTick = false
        local p1 = allPlanes[1]
        if SafeIsValid(p1) then
            local world = nil
            pcall(function() world = p1:GetWorld() end)
            local wAddr = world and GetAddr(world) or 0
            if wAddr ~= 0 and setupDoneForWorld ~= wAddr then
                if phase1WorldAddr ~= wAddr then
                    setupStage = 0
                    phase1WorldAddr = wAddr
                    phase1ResetSentForWorld = nil
                    phase1AckLogged = false
                    phase2AckLogged = false
                    lastSyncedContractKey = nil
                    pendingHazardMapIpc = {}
                    lastProcessedCmdId = 0
                end
                local p1Addr = GetAddr(p1)
                if setupStage == 0 then
                    SetAlwaysRelevant(p1)
                    local p1Loc = GetWorldLocation(p1) or { X = 0, Y = 0, Z = 0 }
                    planes = { { actor = p1, addr = p1Addr, baseLatM = 0.0, baseLoc = p1Loc } }
                    if phase1ResetSentForWorld ~= wAddr then
                        table.insert(ipcLines, "RESET_FLEET")
                        phase1ResetSentForWorld = wAddr
                    end
                    table.insert(ipcLines, "SET_HOST_MODE 1")
                    table.insert(ipcLines, string.format("HOOK_PLANE %x 0.0", p1Addr))
                    setupStage = 1
                    Log(string.format("Phase 1: Registered Plane #1 at exact original pos (%.0f, %.0f, %.0f) addr=%x; awaiting C++ ACK (HOST=1, crew/pc/plane=1, FLEET>=1)...",
                        p1Loc.X, p1Loc.Y, p1Loc.Z, p1Addr))
                elseif setupStage == 1 then
                    local phase1Ready = back.host and back.hooksCrew and back.hooksPC and back.hooksPlane and (back.fleetCount >= 1)
                    if not phase1Ready then
                        -- ACK-driven retry: never drop Plane #1 or init hooks!
                        if (not back.hooksPlane) or (back.fleetCount < 1) then
                            table.insert(ipcLines, string.format("HOOK_PLANE %x 0.0", p1Addr))
                        end
                    else
                        if not phase1AckLogged then
                            phase1AckLogged = true
                            Log(string.format("Phase 1 ACK converged: HOST=1 HOOKS crew=1 pc=1 plane=1 FLEET count=%d", back.fleetCount))
                        end
                        Log("=== Phase 2: Setting up AirbusChaosMod Twin Fleet for World " .. string.format("%x", wAddr) .. " ===")
                        local okP2, errP2 = pcall(RunPhase2Setup, ipcLines)
                        if okP2 then
                            setupDoneForWorld = wAddr
                            ranPhase2ThisTick = true
                        else
                            Log("ERROR in RunPhase2Setup: " .. tostring(errP2))
                        end
                    end
                end
            end
        end

        -- Phase 2 ACK-driven retry: keep confirming FLEET count==#planes & MAPPED_STATIONS>=expected until C++ ACKs!
        if setupStage == 2 and (not ranPhase2ThisTick) and #planes >= 1 then
            local wantPlanes = #planes
            -- Sparse cabins can have fewer than 60 stations across both aircraft.
            local wantStations = registeredStationCount
            local phase2Ready = back.host and back.hooksCrew and back.hooksPC and back.hooksPlane
                and (back.fleetCount >= wantPlanes) and (back.mappedStations >= wantStations)
            if not phase2Ready then
                if not back.host then
                    table.insert(ipcLines, "SET_HOST_MODE 1")
                end
                for _, vt in ipairs(registeredVtbls) do
                    if vt.addr and vt.addr ~= 0 then
                        table.insert(ipcLines, string.format("CAPTURE_VTBL %s %x", vt.kind, vt.addr))
                    end
                end
                if back.fleetCount < wantPlanes then
                    for pi, pl in ipairs(planes) do
                        if pl.addr and pl.addr ~= 0 then
                            table.insert(ipcLines, string.format("HOOK_PLANE %x %.2f", pl.addr, pl.baseLatM or 0.0))
                        end
                    end
                end
                if back.mappedStations < wantStations then
                    for stAddr, pidx0 in pairs(registeredStations) do
                        table.insert(ipcLines, string.format("MAP_STATION %x %d", stAddr, pidx0))
                    end
                    for seatAddr, sinfo in pairs(registeredSeats) do
                        table.insert(ipcLines, string.format("MAP_SEAT %x %d %.2f", seatAddr, sinfo.planeIdx0, sinfo.weight))
                    end
                end
            elseif not phase2AckLogged then
                phase2AckLogged = true
                Log(string.format("Phase 2 ACK converged: HOST=1 HOOKS crew=1 pc=1 plane=1 FLEET count=%d MAPPED_STATIONS=%d (expected>=%d)",
                    back.fleetCount, back.mappedStations, wantStations))
            end

            if (loopTick - lastStationAuditTick) >= 10 then
                lastStationAuditTick = loopTick
                AuditUnmappedStations(ipcLines)
            end
        end

        -- Sync local player's active pawn & plane to C++ so HUD door prompts ([r15+0x45d]) & objective step track active plane!
        local localPawnAddr, localPlaneIdx0 = ResolveLocalPlayerPlaneAndPawn(pcs)
        table.insert(ipcLines, string.format("LOCAL_PAWN %x %d", localPawnAddr, localPlaneIdx0))

        -- Deliverable 9: Emit exact per-plane occupant crew counts for IsValidSurvivor crash rule!
        -- Uses ClassifyCrewAirframeContact (strict airframe AABB) instead of a loose 20 m sphere!
        do
            local c0, c1 = 0, 0
            local pLocsForCount = {}
            local roster={"CREW_ROSTER"}
            local hasRemote=false
            for _,pc in ipairs(pcs) do
                if SafeIsValid(pc) and not pc:IsLocalController() and GetAddr(pc:GetWorld())==setupDoneForWorld then
                    hasRemote=true
                    break
                end
            end
            table.insert(ipcLines,hasRemote and "REMOTE_PLAYERS 1" or "REMOTE_PLAYERS 0")
            for pi = 1, #planes do
                if SafeIsValid(planes[pi].actor) then
                    pLocsForCount[pi] = GetWorldLocation(planes[pi].actor)
                end
            end
            for _, c in ipairs(crews) do
                -- Destroyed pawns remain enumerable until garbage collection. Never
                -- let their zeroed transform count as a person in the first cabin.
                if SafeIsValid(c) and not c:IsActorBeingDestroyed() and GetAddr(c:GetWorld())==setupDoneForWorld
                    and (SafeIsValid(c.Controller) or c:GetActorEnableCollision()) then
                    roster[#roster+1]=string.format("%x",GetAddr(c))
                    local assignedPi = nil
                    local curSeat = nil
                    pcall(function() curSeat = c.Seat end)
                    if SafeIsValid(curSeat) then
                        local meta = InferSeatMeta(curSeat)
                        if meta and (meta.planeIdx == 1 or meta.planeIdx == 2) then
                            assignedPi = meta.planeIdx
                        end
                    end
                    if assignedPi == nil then
                        local _, boardedIdx = ClassifyCrewAirframeContact(c, pLocsForCount, back)
                        if boardedIdx == 1 or boardedIdx == 2 then
                            assignedPi = boardedIdx
                        end
                    end
                    if not SafeIsValid(c.Controller) then assignedPi=nil end
                    if assignedPi == 1 then c0 = c0 + 1
                    elseif assignedPi == 2 then c1 = c1 + 1 end
                end
            end
            table.insert(ipcLines,table.concat(roster," "))
            table.insert(ipcLines, string.format("CREW_COUNTS %d %d", c0, c1))
        end

        -- Correct seat exits and update the center of gravity for each aircraft.
        CheckCrewSeatExits(crews)
        ComputeAndEmitOccupantCg(crews, ipcLines)

        -- Sync pending hazard ownership mappings to C++ Hook_FindHazard
        while #pendingHazardMapIpc > 0 do
            table.insert(ipcLines, table.remove(pendingHazardMapIpc, 1))
        end

        -- Smart NPC boarding, item ownership/stray >25m cleanup & per-plane hazard audio isolation
        if setupStage == 2 then
            UpdateNpcBoardingAndRedirection(back, ipcLines)
            if (loopTick - lastItemScanTick) >= 5 then
                lastItemScanTick = loopTick
                MaintainCabinItemsAndStrayCleanup(back, ipcLines)
            end
            if (loopTick - lastHazardAuditTick) >= 4 then
                lastHazardAuditTick = loopTick
                AuditAndIsolateHazards(localPlaneIdx0, ipcLines)
            end
        end

        -- Sync live ATJGameState.Phase (Deliverable 8 Next-Day reset & warning silence) + active contract 3D weather cells
        local gstate = FindFirstOf("TJGameState")
        if gstate and gstate:IsValid() then
            local curPhase = SafeReadNumProp(gstate, "Phase", -1)
            if curPhase >= 0 then
                table.insert(ipcLines, string.format("GAME_PHASE %d", curPhase))
                local wasEnd = (prevGamePhase == 5 or prevGamePhase == 6 or prevGamePhase == 7)
                local nowBoarding = (curPhase == 0 or curPhase == 1)
                local day = SafeReadNumProp(gstate, "Day", -1)
                local here = SafeReadNumProp(gstate, "HereBiome", -1)
                local changedDay = airportContext.day and day > airportContext.day
                if setupStage == 2 and nowBoarding and (wasEnd or pendingNextDayAfterCrash or changedDay) then
                    PerformNextDayReset(ipcLines, string.format("phase_%d_to_%d", prevGamePhase, curPhase))
                end
                if nowBoarding then
                    airportContext.day = day
                    airportContext.arrived = nil
                    airportContext.settled = 0
                elseif setupStage == 2 and (curPhase == 5 or curPhase == 6) and not airportContext.arrived then
                    -- Wait until the actual destination airport is in place, not the
                    -- transient, scrolling airport in the first landing frame.
                    local ok, atGate = pcall(function()
                        local out = FindFirstOf("TJOutsideWorld")
                        local pivot = out.AirportRoot:K2_GetComponentLocation()
                        return math.abs(pivot.X)<50 and math.abs(pivot.Y)<50 and here==gstate.Active.Biome
                    end)
                    airportContext.settled = ok and atGate and (airportContext.settled or 0)+1 or 0
                    if airportContext.settled >= 2 then
                        airportContext.arrived = true
                        table.insert(ipcLines,string.format("AIRPORT_READY %d %d", day, here))
                        lastSyncedContractKey = nil
                        Log(string.format("Twin bays ready day=%d biome=%d spacing=%.0f cm", day, here, planeLateralOffsetCm))
                    end
                end
                prevGamePhase = curPhase
            end
            pcall(function()
                local sel = gstate.SelectedContract
                local cList = gstate.Contracts
                if curPhase < 5 and cList and sel ~= nil and sel >= 0 and sel < #cList then
                    local c = cList[sel + 1]
                    if c then
                        local cSeed = c.Seed or 0
                        local distM = (c.DistanceKm and c.DistanceKm > 0) and (c.DistanceKm * 1000.0) or 12000.0
                        local rx = c.RidgeX or 0.0
                        local ra = c.RidgeAlt or 0.0
                        if rx > 0 and rx <= 1.0 and distM > 500.0 then
                            rx = rx * distM
                        elseif rx > 1.0 and rx < 100.0 and distM > 1000.0 then
                            rx = rx * 1000.0
                        end
                        if ra > 0 then
                            table.insert(ipcLines, string.format("RIDGE %.1f %.1f", rx, ra))
                        end
                        local danger = c.Danger or 2
                        local cKey = string.format("%d:%d:%d:%d:%.0f:%.0f:%.0f:%d", SafeReadNumProp(gstate,"Day",-1), SafeReadNumProp(c,"Biome",-1), sel, cSeed, distM, rx, ra, danger)
                        if cKey ~= lastSyncedContractKey then
                            lastSyncedContractKey = cKey
                            table.insert(ipcLines, "CONTRACT_WEATHER_BEGIN")
                            pcall(function()
                                local cells = c.Cells
                                if cells then
                                    local nCells = #cells
                                    for ci = 1, nCells do
                                        local cell = cells[ci]
                                        if cell then
                                            table.insert(ipcLines, string.format(
                                                "CONTRACT_CELL %.1f %.1f %.1f %d %.3f",
                                                cell.X or 0.0, cell.Y or 0.0, cell.R or 1000.0,
                                                cell.Type or 0, cell.Power or 0.5))
                                        end
                                    end
                                end
                            end)
                            table.insert(ipcLines, string.format(
                                "CONTRACT_WEATHER %d %.1f %.1f %.1f %d",
                                cSeed, distM, rx, ra, danger))
                            Log(string.format("Synced contract weather to C++: seed=%d dist=%.0fm ridge=(%.0f,%.0f) danger=%d",
                                cSeed, distM, rx, ra, danger))
                        end
                    end
                end
            end)
        end

        -- APBUTabLite reads the replicated roster independently on hosts and guests.
        while #fallbackWarnQueue > 0 do
            table.insert(ipcLines, "TEST_WARN " .. tostring(table.remove(fallbackWarnQueue, 1)))
        end
        while #pendingTrimQueue > 0 do
            table.insert(ipcLines, table.remove(pendingTrimQueue, 1))
        end

        if lastProcessedCmdId > 0 then
            table.insert(ipcLines, string.format("CMD_ACK %d", lastProcessedCmdId))
        end

        if #ipcLines > 0 then
            WriteIpc(ipcLines)
        end

        -- Process C++ commands with monotonic ID deduplication & immediate ACK so zero commands drop!
        local newlyAcked = false
        if back.cmds then
            for _, entry in ipairs(back.cmds) do
                local cid = (type(entry) == "table") and (entry.id or 0) or 0
                local cmd = (type(entry) == "table") and (entry.text or "") or tostring(entry)
                if cid == 0 or cid > lastProcessedCmdId then
                    if cid > lastProcessedCmdId then
                        lastProcessedCmdId = cid
                        newlyAcked = true
                    end
                    local evCrashed, evTarget = cmd:match("EVAC_PLANE (%d+) (%d+)")
                    if evCrashed and evTarget then
                        HandleEvacCommand(tonumber(evCrashed), tonumber(evTarget))
                    else
                        local ev = cmd:match("EVAC_PLANE (%d+)")
                        if ev then HandleEvacCommand(tonumber(ev), nil) end
                    end
                    local ndc = cmd:match("NEXT_DAY_CRASH_END (%d+)")
                    if ndc then
                        pendingNextDayAfterCrash = true
                        Log("NEXT_DAY_CRASH_END received for Plane #" .. tostring(tonumber(ndc) + 1) .. " -> queued Next-Day twin reset on Boarding")
                    end
                    local ahAddrHex, ahPlane = cmd:match("ATTACH_HAZARD (%x+) (%d+)")
                    if ahAddrHex and ahPlane then
                        HandleAttachHazardCommand(tonumber(ahAddrHex, 16), tonumber(ahPlane))
                    end
                    local sw = cmd:match("SETTLE_WINNER (%d+)")
                    if sw then Log("SETTLE_WINNER triggered by Plane #" .. tostring(tonumber(sw) + 1)) end
                    local fpIdx, fSide = cmd:match("ENGINE_FIRE (%d+) (%d+)")
                    if fpIdx and fSide then
                        local pi = tonumber(fpIdx) + 1
                        local sideNum = tonumber(fSide)
                        local plActor = planes[pi] and planes[pi].actor or nil
                        if plActor and plActor:IsValid() then
                            pcall(function()
                                local world = plActor:GetWorld()
                                local hClass = StaticFindObject("/Script/TrashJet.TJHazard")
                                if world and world:IsValid() and hClass and hClass:IsValid() then
                                    local pl = GetWorldLocation(plActor) or { X = 0, Y = 0, Z = 0 }
                                    local hy = (sideNum == 0) and -520.0 or 520.0
                                    local hz = world:SpawnActor(hClass, { X = pl.X - 150.0, Y = pl.Y + hy, Z = pl.Z + 20.0 }, { Pitch = 0, Yaw = 0, Roll = 0 })
                                    if hz and hz:IsValid() then
                                        SetAlwaysRelevant(hz)
                                        pcall(function() hz.Kind = 0 end) -- ETJHazard::Fire
                                        pcall(function() hz.Slot = sideNum end)
                                        pcall(function() hz:K2_AttachToActor(plActor, FName("None"), 1, 1, 1, false) end)
                                        local ha = GetAddr(hz)
                                        if ha ~= 0 then
                                            planeAttachedHazards[pi][ha] = hz
                                            hazardOwnerPlane[ha] = pi
                                            table.insert(pendingHazardMapIpc, string.format("MAP_HAZARD %x %d", ha, tonumber(fpIdx)))
                                        end
                                    end
                                end
                            end)
                            Log(string.format("Collision ENGINE_FIRE spawned on Plane #%d slot=%d", pi, sideNum))
                        end
                    end
                    local wpIdx, wSide = cmd:match("SHATTER_WINDOW (%d+) (%d+)")
                    if wpIdx and wSide then
                        Log(string.format("Collision SHATTER_WINDOW on Plane #%d side=%s", tonumber(wpIdx) + 1, wSide))
                    end
                    local hzP, hzK, hzS = cmd:match("SPAWN_HAZARD (%d+) (%d+) (%-?%d+)")
                    if hzP and hzK and hzS then
                        HandleSpawnHazardCommand(tonumber(hzP), tonumber(hzK), tonumber(hzS))
                    end
                    local slP = cmd:match("STORM_LIGHTNING (%d+)")
                    if slP then
                        local pi = tonumber(slP) + 1
                        local plActor = planes[pi] and planes[pi].actor or nil
                        if SafeIsValid(plActor) then
                            local okL, errL = pcall(function()
                                if plActor.MultiLightning then plActor:MultiLightning(true) end
                            end)
                            Log(string.format("STORM_LIGHTNING fired on Plane #%d ok=%s err=%s", pi, tostring(okL), tostring(errL)))
                        end
                    end
                end
            end
        end
        if newlyAcked then
            local ackBatch = { string.format("CMD_ACK %d", lastProcessedCmdId) }
            while #pendingHazardMapIpc > 0 do
                table.insert(ackBatch, table.remove(pendingHazardMapIpc, 1))
            end
            WriteIpc(ackBatch)
        end

        -- Treadmill visibility management & parked stair-truck alignment:
        -- C++ Hook_PlaneTick keeps the local player's active plane 100% stationary in UE5 world space
        -- and smoothly moves ONLY the OTHER plane at 60 FPS! Lua NEVER teleports a flying plane.
        if #planes >= 1 and planes[1].actor:IsValid() then
            local rp1 = back.planes[1]
            local rp2 = back.planes[2]
            local p1Moving = rp1 and (rp1.airborne or (rp1.spd and rp1.spd > 1.0))
            local p2Moving = rp2 and (rp2.airborne or (rp2.spd and rp2.spd > 1.0))
            local anyMoving = p1Moving or p2Moving

            if (not anyMoving) and (prevGamePhase <= 1 or airportContext.arrived) then
                local b1 = planes[1].baseLoc or p1BaseLoc
                if stairTruckComp1 and stairTruckComp1:IsValid() then
                    pcall(function()
                        stairTruckComp1:SetMobility(2)
                        stairTruckComp1:K2_SetWorldLocation({
                            X = b1.X + stairTruckOffset.X,
                            Y = b1.Y + stairTruckOffset.Y,
                            Z = b1.Z + stairTruckOffset.Z,
                        }, false, {}, true)
                    end)
                end
                if #planes >= 2 and planes[2].actor:IsValid() and stairTruckActor2 and stairTruckActor2:IsValid() then
                    local b2 = planes[2].baseLoc or { X = b1.X, Y = b1.Y + planeLateralOffsetCm, Z = b1.Z }
                    SetWorldLocation(stairTruckActor2,
                        b2.X + stairTruckOffset.X,
                        b2.Y + stairTruckOffset.Y,
                        b2.Z + stairTruckOffset.Z)
                end
            end

            -- Deliverable 1: Hide/show the OTHER plane AND ALL its attached stations, items & hazards (> 3 km)!
            if #planes >= 2 and planes[2].actor:IsValid() then
                local localIdx1 = (back.tmLocal == 1) and 2 or 1
                local otherIdx1 = (localIdx1 == 1) and 2 or 1
                if lastOtherHiddenState[localIdx1] ~= false then
                    SetPlaneHierarchyHidden(localIdx1, false)
                    lastOtherHiddenState[localIdx1] = false
                end
                local wantHideOther = (back.tmOtherHide == true) and prevGamePhase < 5
                if lastOtherHiddenState[otherIdx1] ~= wantHideOther then
                    SetPlaneHierarchyHidden(otherIdx1, wantHideOther)
                    lastOtherHiddenState[otherIdx1] = wantHideOther
                    Log(string.format("Treadmill visibility: Plane #%d hierarchy hidden=%s (dist=%.0f m from local Plane #%d)",
                        otherIdx1, tostring(wantHideOther), back.tmOtherDist or 0.0, localIdx1))
                end
            end

        end
end

recovery = dofile(MOD_DIR .. "Scripts/crew_recovery.lua")(SafeIsValid,GetAddr,GetWorldLocation,Log)
local function RescuePlayers()
    if not hostModeActive or setupStage~=2 or not lastBack or not lastBack.host then return end
    recovery.tick(FindAllOf("TJPlayerController") or {},FindAllOf("TJCrew") or {},planes,lastBack.planes or {},
        crewHomePlane,function(seat)
            if seat.Kind~=1 and seat.Kind~=2 and seat.Kind~=18 then return nil end
            local meta=InferSeatMeta(seat)
            return meta and meta.planeIdx
        end,fallTeleportDropZCm)
end

local function RunSingleGameThreadTick()
    cabinLayout.checkTrolleys()
    if cabinLayout.cargo and cabinLayout.cargo.tick then cabinLayout.cargo.tick() end
    DrainGameThreadDelayedTasks()
    local ok, err = pcall(RescuePlayers)
    if not ok then Log("RECOVERY error "..tostring(err)) end
    ok, err = pcall(RunGameTickBody)
    if not ok then
        Log("ERROR in RunGameTickBody: " .. tostring(err))
    end
    ExecuteWithDelay(50, function()
        ExecuteInGameThread(RunSingleGameThreadTick)
    end)
end

ExecuteWithDelay(50, function()
    ExecuteInGameThread(RunSingleGameThreadTick)
end)

Log("AirbusChaosMod Lua initialized! Waiting for L_Game...")
