-- Keep the game's interaction actor, moving parts, state and animations intact.
-- All coordinates are relative to this aircraft. Never reposition exit doors.
local galley = {}
local stations = {
    [0]={kind=11,x=950, y=152, z=95},
    [1]={kind=12,x=770, y=157, z=0},
    [2]={kind=14,x=866, y=154, z=95},
    [3]={kind=15,x=965, y=-185,z=125},
    [4]={kind=17,x=752, y=-150,z=0},
    [5]={kind=17,x=-392,y=-158,z=0},
    [18]={kind=28,x=-830,y=148,z=0}
}
local kinds = {[11]=true,[12]=true,[14]=true,[15]=true,[17]=true,[28]=true}
local function live(a, world)
    if not a or not a:IsValid() or a:IsActorBeingDestroyed() then return false end
    local w = a:GetWorld()
    return w and w:IsValid() and w:GetAddress() == world and a:HasAuthority()
end

local function frame(plane)
    local origin = plane:K2_GetActorLocation()
    local angle = plane:K2_GetActorRotation().Yaw
    return origin, math.cos(math.rad(angle)), math.sin(math.rad(angle)), angle
end

local function relative(a, origin, co, si)
    local pos = a:K2_GetActorLocation()
    local x,y = pos.X-origin.X, pos.Y-origin.Y
    return x*co+y*si, y*co-x*si, pos.Z-origin.Z
end

local function findStations(plan,plane,world,disabled,invisible)
    local out = {}
    local origin,co,si = frame(plane)
    for _,actor in ipairs(FindAllOf("TJStation") or {}) do
        if live(actor,world) and kinds[actor.Kind] then
            local x,y,z = relative(actor,origin,co,si)
            for i, stock in pairs(stations) do
                if (plan[i] or disabled[i] or invisible[i]) and actor.Kind == stock.kind and math.abs(x-stock.x)<5
                    and math.abs(y-stock.y)<5 and math.abs(z-stock.z)<5 then
                    out[i] = actor
                end
            end
        end
    end
    return out
end

local function moveStation(a,plane,pos,stock)
    a:K2_AttachToActor(plane,FName("None"),1,1,1,false)
    a:K2_SetActorRelativeLocation({X=pos.x,Y=pos.y,Z=pos.z or stock.z},false,{},true)
    a:K2_SetActorRelativeRotation({Pitch=pos.pitch or 0,Yaw=pos.yaw,Roll=pos.roll or 0},false,{},true)
    a.bAlwaysRelevant = true
    a:SetReplicateMovement(true)
    a:ForceNetUpdate()
end

function galley.apply(plan,plane,log,_,flipModel)
    local poses, remove = plan.galley or {}, plan.remove or {}
    local world = plane:GetWorld():GetAddress()
    local disabled = {}
    for id,stock in pairs(stations) do
        disabled[id]=remove[stock.kind] or (plan.disabledFixtures and plan.disabledFixtures[id])
    end
    local wanted={}
    for id in pairs(plan.invisible or {}) do wanted[id]=true end
    for id in pairs(plan.flipped or {}) do wanted[id]=true end
    local actors = findStations(poses,plane,world,disabled,wanted)
    if galley.world ~= world then galley.world, galley.disabled = world, {} end
    for id,removed in pairs(disabled) do
        local actor=actors[id]
        if removed and not actor then
            log("ERROR: Original fixture unavailable for removal "..id)
        elseif removed then
            -- Keep the native registry entry, but disable access on both peers.
            actor:K2_AttachToActor(plane,FName("None"),1,1,1,false)
            actor:K2_SetActorRelativeLocation({X=0,Y=0,Z=-500},false,{},true)
            actor:SetActorHiddenInGame(true)
            actor:SetActorEnableCollision(false)
            actor:SetReplicateMovement(true)
            actor:ForceNetUpdate()
            galley.disabled[actor:GetAddress()] = true
            log("Disabled original fixture "..id.." (kind "..actor.Kind..")")
        end
    end
    local applied, requested = 0,0
    for i,pos in pairs(poses) do
        if not disabled[i] then
            requested = requested+1
            local ok, err = pcall(function()
                moveStation(assert(actors[i],"station unavailable"),plane,pos,stations[i])
            end)
            if ok then applied = applied+1
            else log("ERROR: Cannot move fixture "..i..": "..tostring(err)) end
        end
    end
    for id,spec in pairs(plan.flipped or {}) do
        if not disabled[id] then
            local actor=assert(actors[id],"missing station for flip "..id)
            if not poses[id] then actor:K2_AttachToActor(plane,FName("None"),1,1,1,false) end
            actor.bAlwaysRelevant=true
            flipModel(actor,spec)
        end
    end
    -- Suppress rendering only. The original location, interaction and collision stay active.
    for id in pairs(plan.invisible or {}) do
        local actor=actors[id]
        if actor then
            actor.bAlwaysRelevant=true
            actor:SetActorHiddenInGame(true)
            actor:ForceNetUpdate()
            galley.disabled[actor:GetAddress()]=true
        else log("ERROR: Original fixture unavailable for visibility "..id) end
    end
    plane:ForceNetUpdate()
    log(string.format("Interior fixtures applied: %d/%d",applied,requested))
end

return galley
