-- The roster, names and clean exit work locally for hosts and guests.
-- Only an authoritative host changes session capacity or runs host controls.
local waiting, terminalWorld, nextSlot = {}, nil, 0
local function seatNewArrivals(gm,controllers)
    local world=gm:GetWorld()
    if not world:IsValid() then return end
    local gs=world.GameState
    if not gs:IsValid() or #gs.PlayerArray<=6 or (gs.Phase~=0 and gs.Phase~=1) then
        waiting={};return
    end
    if terminalWorld~=world:GetAddress() then
        terminalWorld=world:GetAddress(); waiting={}; nextSlot=0
    end
    local pending,attempts={},0
    local plane=gs.Plane
    if not plane or not plane:IsValid() or plane.F.bAirborne then return end
    local gate
    for _,a in ipairs(controllers) do
        if a:IsValid() and not a:IsActorBeingDestroyed() and a:HasAuthority() and
           a:GetWorld():GetAddress()==terminalWorld and a.PlayerState:IsValid() then
            local ps=a.PlayerState
            local key=ps:GetAddress()
            if a.Pawn:IsValid() then
                pending[key]=-1
            elseif waiting[key]~=-1 and not ps.bOnlySpectator and not ps.bIsSpectator and not ps.bIsInactive
                and not ps.bIsABot and a.StateName:ToString()=="Inactive" then
                local age=(waiting[key] or 0)+1
                pending[key]=age
                if age>=2 and attempts<8 and (age<10 or age%5==0) then
                    if not gate then
                        local outside=FindFirstOf("TJOutsideWorld")
                        if not outside or not outside:IsValid() or not outside.HallMesh:IsValid() then return end
                        gate=outside.HallMesh:K2_GetComponentLocation()
                    end
                    attempts=attempts+1
                    local t=plane:GetTransform()
                    local slot=nextSlot
                    nextSlot=(nextSlot+37)%250
                    t.Translation.X=gate.X-760+(slot%20)*80
                    t.Translation.Y=gate.Y-555-(slot//20)*82
                    t.Translation.Z=gate.Z+105
                    gm:RestartPlayerAtTransform(a,t)
                    if a.Pawn:IsValid() then
                        pending[key]=-1
                        print("[APBUTabLite] Overflow player spawned at terminal, population="..tostring(#gs.PlayerArray).."\n")
                    end
                end
            end
        end
    end
    waiting=pending
end

-- Unreal sets the working directory to the executable folder on Windows.
-- Keep Lua file and native loader arguments ASCII even in Unicode Steam libraries.
local dir = "ue4ss/Mods/APBUTabLite/"
local probe = io.open(dir .. "Scripts/main.lua", "rb")
if probe then
    probe:close()
else
    dir = assert(debug.getinfo(1,"S").source:match("@?(.*[/\\])Scripts[/\\]"), "Missing mod folder")
end
local dll = dir .. "APBU_TabLite.dll"
local function export(sym)
    local f,err = package.loadlib(dll,sym)
    if not f then error("APBUTabLite load failed: "..tostring(err)) end
    return f
end
local publish = export("apbu_tab_roster")
local backupKey = export("apbu_tab_key")
local report = export("apbu_tab_result")

local function valid(o) return o and o:IsValid() end
local function alive(a) return a and a:IsValid() and not a:IsActorBeingDestroyed() end
local function addr(o) return valid(o) and o:GetAddress() or 0 end
local function bit(b) return b and 1 or 0 end

local function controlModule(file)
    local load,reason=loadfile(dir.."Scripts/"..file..".lua")
    if load then
        local ok,callback=pcall(load)
        if ok and type(callback)=="function" then return callback end
        reason=callback
    end
    print("[APBUTabLite] Host module unavailable "..file..": "..tostring(reason).."\n")
end
local cabinPlan=assert(loadfile(dir.."Scripts/layout.lua"))()
local cabin=controlModule("cabin")
local seating=controlModule("seating")

local function hostMode(pc,world)
    if not pc:HasAuthority() or not pc:IsLocalController() then return end
    local gm=FindFirstOf("TJGameMode")
    if not alive(gm) or not gm:HasAuthority() then return end
    local owner=gm:GetWorld()
    if valid(owner) and owner:GetAddress()==world:GetAddress() then return gm end
end

-- Only cache numeric IDs. Refresh on travel, day changes, new planes and seat respawns.
local layout
local function pilotLayout(worldAddr, gs)
    local main = addr(gs.Plane)
    if layout and layout.world==worldAddr and layout.day==gs.Day and layout.main==main and layout.ttl>0 then
        layout.ttl = layout.ttl - 1
        return layout
    end
    local planes = {}
    for _,p in ipairs(FindAllOf("TJPlane") or {}) do
        if alive(p) and addr(p:GetWorld())==worldAddr and not p.F.bCrashed then
            local yaw = math.rad(p:K2_GetActorRotation().Yaw)
            local pos = p:K2_GetActorLocation()
            local info = {id=addr(p), x=pos.X, y=pos.Y, z=pos.Z, co=math.cos(yaw), si=math.sin(yaw), left=0, right=0}
            info.stockL,info.stockR = cabinPlan.stockPair(p)
            if info.id==main then table.insert(planes,1,info) else planes[#planes+1]=info end
        end
    end
    local map = {world=worldAddr,day=gs.Day,main=main,roles={},header="0 0 0 1",ttl=0}
    if #planes==0 then return map end
    for _,st in ipairs(FindAllOf("TJStation") or {}) do
        if alive(st) and addr(st:GetWorld())==worldAddr and (st.Kind==1 or st.Kind==2) then
            local sid,parent=addr(st),addr(st:GetAttachParentActor())
            for _,p in ipairs(planes) do
                local stock = sid==(st.Kind==1 and p.stockL or p.stockR)
                if p.stockL==nil and (parent==0 or parent==p.id) then
                    -- Unmodified aircraft in Lite have no host layout builder.
                    local q=st:K2_GetActorLocation()
                    local dx,dy=q.X-p.x,q.Y-p.y
                    local x,y=dx*p.co+dy*p.si,dy*p.co-dx*p.si
                    stock=math.abs(x-1153)<1 and math.abs(y-(st.Kind==1 and -60 or 60))<1 and math.abs(q.Z-p.z)<1
                end
                if stock then
                    if st.Kind==1 then p.left=sid else p.right=sid end
                    map.roles[sid]=st.Kind
                    break
                end
            end
        end
    end
    local first=planes[1]
    map.header=string.format("%x %x %x %d",first.id,first.left,first.right,1)
    map.ttl=7
    for i,p in ipairs(planes) do
        if i>1 then map.header=map.header..string.format(" %x %x",p.left,p.right) end
        if p.left==0 or p.right==0 then map.ttl=0 end
    end
    layout=map
    return map
end

local function parsePacket(pkt)
    local state = {
        toggles = { doors=false, seat=false, tools=false },
        filters = {
            doors = { mode=0, checked={} },
            seat  = { mode=0, checked={} },
            tools = { mode=0, checked={} },
        },
        cmds = {}
    }
    if type(pkt)~="string" or pkt=="" then return state end
    state.edition=pkt:match("\nEDITION (%a+)\n")
    for line in pkt:gmatch("[^\r\n]+") do
        local d, s, t = line:match("^TOGGLES (%d+) (%d+) (%d+)$")
        if d then
            state.toggles.doors = (d=="1")
            state.toggles.seat  = (s=="1")
            state.toggles.tools = (t=="1")
        else
            local rule, mode, rest = line:match("^FILTER (%a+) (%d+)(.*)$")
            if rule and state.filters[rule] then
                state.filters[rule].mode = tonumber(mode) or 0
                local chk = {}
                for hex in rest:gmatch("%x+") do
                    local n = tonumber(hex, 16)
                    if n then chk[n] = true end
                end
                state.filters[rule].checked = chk
            else
                local cmd = line:match("^CMD (.+)$")
                if cmd then state.cmds[#state.cmds+1] = cmd end
            end
        end
    end
    return state
end

local function handleSessionKick(cmd, gm, hostPC, players)
    local kind, psHex = cmd:match("^(%a+) (%x+)$")
    if kind~="kick" and kind~="ban" then return false end
    local targetPsAddr = tonumber(psHex, 16)
    if not targetPsAddr then return true end
    local targetPC, targetPS
    for _,pc in ipairs(players) do
        local ps = valid(pc) and pc.PlayerState or nil
        if valid(ps) and addr(ps)==targetPsAddr then
            targetPC, targetPS = pc, ps
            break
        end
    end
    if not valid(targetPC) or not valid(targetPS) then
        report("Player not found in session")
        return true
    end
    if addr(targetPC)==addr(hostPC) or targetPS.bHost or targetPC:IsLocalController() then
        report("Skipped: Host cannot be kicked")
        return true
    end
    local pname = targetPS:GetPlayerName():ToString()
    if pname=="" then pname = "Player "..tostring(targetPS.PlayerId) end
    if kind=="ban" then
        -- Native session permanent kick (adds to UTJGameInstance ban list for this session)
        local ok, err = pcall(function() hostPC:ServerKick(targetPS) end)
        if ok then
            report("Session-banned "..pname.." (blocked until room restarts)")
            print("[APBUTabLite] Session-banned player".."\n")
        else
            report("Ban failed: "..tostring(err))
        end
    else
        -- Temporary kick: disconnects without adding to UTJGameInstance ban list, so player CAN rejoin!
        pcall(function() targetPC:ClientKick(FText("Kicked by host (you may rejoin)"), false) end)
        local savedPC = targetPC
        ExecuteWithDelay(200, function()
            ExecuteInGameThread(function()
                if valid(savedPC) then
                    local okMenu = pcall(function()
                        savedPC:ClientReturnToMainMenuWithTextReason(FText("Kicked by host (you may rejoin)"))
                    end)
                    local okSess = false
                    if valid(gm) and valid(gm.GameSession) then
                        okSess = pcall(function()
                            gm.GameSession:KickPlayer(savedPC, FText("Kicked by host (you may rejoin)"))
                        end)
                    end
                    if not okMenu and not okSess then
                        pcall(function() savedPC:K2_DestroyActor() end)
                    end
                end
            end)
        end)
        report("Kicked "..pname.." (can rejoin)")
        print("[APBUTabLite] Temporary kick player".."\n")
    end
    return true
end

local lastFault = {}
local function runModule(key, fn, state, cmds, gm, players, hostPC, isAffected)
    if not fn then return end
    local ok, msg = pcall(fn, state, cmds, gm, players, hostPC, isAffected)
    if not ok then
        local detail = tostring(msg)
        if #cmds>0 or lastFault[key]~=detail then
            print("[APBUTabLite] Host control "..key.." failed: "..detail.."\n")
            lastFault[key] = detail
            report("Control failed. See UE4SS log.")
        end
        return
    end
    lastFault[key] = nil
    if type(msg)=="string" and msg~="" then
        report((msg:gsub("[%c]"," ")))
    end
end

local hostWorld
local function changeHost(nextWorld)
    if nextWorld~=hostWorld then
        if hostWorld and cabin then pcall(cabin, nil, {}, nil, {}, nil, nil) end
        if hostWorld and seating then pcall(seating, nil, {}, nil, {}, nil, nil) end
        hostWorld = nextWorld
    end
end

local lastError
local function update()
    local controllers = FindAllOf("TJPlayerController") or {}
    local pc
    for _,p in ipairs(controllers) do
        if alive(p) and p:IsLocalController() then pc=p; break end
    end
    if not pc then
        changeHost(nil)
        publish(alive(FindFirstOf("TJMenuGameMode")) and "0 menu" or "0")
        return
    end
    local world = pc:GetWorld()
    local gs = valid(world) and world.GameState
    if not alive(gs) or not gs:IsA(StaticFindObject("/Script/TrashJet.TJGameState")) then
        changeHost(nil)
        publish(alive(FindFirstOf("TJMenuGameMode")) and "0 menu" or "0")
        return
    end
    local worldAddr = addr(world)
    local mine = pc.PlayerState
    local uid = addr(mine)
    local gm = hostMode(pc, world)
    changeHost(gm and worldAddr or nil)

    local pilots = gm and pilotLayout(worldAddr,gs) or {header="0 0 0 0",roles={}}
    local crewClass = StaticFindObject("/Script/TrashJet.TJCrew")
    local psToCrew = {}
    local players = {}
    for _,a in ipairs(controllers) do
        if alive(a) and addr(a:GetWorld())==worldAddr then
            if gm and a:HasAuthority() then players[#players+1] = a end
            local ps = a.PlayerState
            local pawn = a.Pawn
            if alive(ps) and alive(pawn) and pawn:IsA(crewClass) then
                psToCrew[addr(ps)] = pawn
            end
        end
    end

    local access = gm and (1 + 2*bit(cabin) + 4*bit(seating)) or 0
    local rows = { "" }
    gs.PlayerArray:ForEach(function(_,item)
        local ps = item:get()
        if alive(ps) and not ps.bIsInactive and not ps.bIsABot then
            local psId = addr(ps)
            local name = ps:GetPlayerName():ToString():gsub("[%c]"," ")
            if name=="" then name = "Player "..tostring(ps.PlayerId) end
            local crew = psToCrew[psId]
            local crewId = addr(crew)
            local seatRole = 0
            if valid(crew) and valid(crew.Seat) then
                local sid = addr(crew.Seat)
                seatRole = pilots.roles[sid] or 3
            end
            rows[#rows+1] = string.format("%x %x %d %d %d %d %s",
                psId, crewId, bit(uid==psId), bit(ps.bHost),
                bit(ps.bIsSpectator or ps.bOnlySpectator), seatRole, name)
        end
    end)

    local session = gm and gm.GameSession
    local current = gm and valid(session) and session.MaxPlayers or 0
    local present = math.max(1,#players,#rows-1)
    rows[1] = string.format("%x %d %d %d %s",addr(gs),access,current,present,pilots.header)
    local pkt = publish(table.concat(rows,"\n"))
    if gm then
        local limit = type(pkt)=="string" and tonumber(pkt:match("^LIMIT (%d+)"))
        if limit and limit>=present and limit<=250 and valid(session) and current~=limit then
            session.MaxPlayers = limit
            print("[APBUTabLite] Host GameSession MaxPlayers="..tostring(session.MaxPlayers).." present="..present.."\n")
        end
        local seated,err = pcall(seatNewArrivals,gm,players)
        if not seated and not lastError then
            lastError=tostring(err)
            print("[APBUTabLite] Arrival error "..lastError.."\n")
        end
    end
    if gm and (cabin or seating) then
        local state = parsePacket(pkt)
        state.stockRoles = pilots.roles
        local hostPsAddr = uid
        local controllerClass = StaticFindObject("/Script/Engine.PlayerController")
        local function isAffected(ruleName, targetPcOrPs)
            if not valid(targetPcOrPs) then return false end
            local ps = targetPcOrPs
            if targetPcOrPs:IsA(controllerClass) then
                if addr(targetPcOrPs)==addr(pc) or targetPcOrPs:IsLocalController() then return false end
                ps = targetPcOrPs.PlayerState
            end
            if not valid(ps) then return false end
            local psAddr = addr(ps)
            if psAddr==hostPsAddr or ps.bHost then return false end
            local rule = state.filters[ruleName]
            if not rule then return false end
            if rule.mode==0 or (ruleName~="tools" and not next(rule.checked)) then return true end
            local checked = rule.checked[psAddr] == true
            if rule.mode==1 then return not checked end -- Whitelist: checked = immune
            return checked -- Blacklist: checked = targeted
        end

        local cabinCmds, seatCmds = {}, {}
        for _,cmd in ipairs(state.cmds) do
            if not handleSessionKick(cmd, gm, pc, players) then
                if cmd=="service" then
                    cabinCmds[#cabinCmds+1] = cmd
                else
                    seatCmds[#seatCmds+1] = cmd
                end
            end
        end
        runModule("cabin", cabin, state, cabinCmds, gm, players, pc, isAffected)
        runModule("seating", seating, state, seatCmds, gm, players, pc, isAffected)
    end
end

local function poll()
    local ok,err = pcall(update)
    if not ok then
        changeHost(nil)
        publish("0")
        if lastError~=tostring(err) then print("[APBUTabLite] Roster error "..tostring(err).."\n"); lastError=tostring(err) end
    else lastError = nil end
end
-- Schedule the next pass only after the current game-thread callback returns.
-- This bounds pending work to one callback even on slow frames.
local function tick()
    poll()
    ExecuteWithDelay(230, function() ExecuteInGameThread(tick) end)
end
local function onTabKey()
    ExecuteInGameThread(backupKey)
end
-- Anchor callbacks in module table so Lua GC never collects UE4SS registry refs.
_G.__APBUTabLiteRefs = { poll=poll, tick=tick, onTabKey=onTabKey, cabin=cabin, seating=seating }

local settings=io.open(dir.."panel-settings.txt","r")
local key=Key.TAB
if settings then
    local _,k=settings:read("*n","*n")
    settings:close()
    if k and ((k>=65 and k<=90) or (k>=112 and k<=123) or (k>=33 and k<=36) or k==45 or k==20) then
        key=math.tointeger(k) or Key.TAB
    end
end
RegisterKeyBind(key, onTabKey)
ExecuteWithDelay(230, function() ExecuteInGameThread(tick) end)
print("[APBUTabLite] Initialized shared roster & host controls\n")
