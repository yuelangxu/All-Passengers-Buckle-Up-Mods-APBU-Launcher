-- Read one immutable, plane-relative layout per hosted world. No file polling.
-- The launcher supplies centimetres in the horizontal plane and clockwise yaw.
-- Optional heights are absolute offsets from the aircraft origin.
local layout = {}
local maxBytes, maxSeats = 8192, 48
local rotationLimits = {S=maxSeats,C=20,G=18,A=28}

-- Only rotatable attachments accept decimal degrees. Keep equipment, bins,
-- stock fixtures and wall-mounted parts on their native axes.
local function parseAngle(text)
    if not text then return nil end
    if not text:match("^%d+$") and not text:match("^%d+%.%d%d?%d?$") then return nil end
    local yaw = tonumber(text)
    if yaw and yaw >= 0 and yaw < 360 then return yaw end
end

-- Each attached rotation axis uses a 16-bit turn.
-- Snap only after validating the exact input, so fixed parts stay locked.
local function networkAngle(degrees)
    local tick = math.floor(degrees * (65536 / 360) + 0.5) % 65536
    return tick * (360 / 65536)
end

local function parseTilt(text)
    if not text then return end
    local sign,absolute = text:match("^([+-]?)([%d.]+)$")
    local degrees = parseAngle(absolute)
    if not degrees or degrees>180 then return end
    local snapped = networkAngle(degrees)
    return sign=="-" and -snapped or snapped
end

local function validYaw(yaw)
    return yaw == 0 or yaw == 90 or yaw == 180 or yaw == 270
end

local function dispenserFacesInward(y,yaw)
    return (y == -185 and yaw == 90) or (y == 185 and yaw == 270)
end

-- The editor checks the full footprint against walls, doors and equipment.
-- Coordinates here are attachment pivots in plane-local centimetres.
local function inCabin(x,y)
    return x>=-1136 and x<=990 and y>=-185 and y<=185
end

local function floorAt(x,y,z)
    if y < -895 or y > 895 then return end
    local side = math.abs(y)
    -- A short record always denotes a cabin seat. A roof seat carries its
    -- absolute height even if another seat shares the same XY position.
    if z and z>=165 then
        if x>=-100 and x<=900 and side<=40 then return 316 end
        return
    end
    if inCabin(x,y) then return 0 end
    if x>=-90 and x<=140 and side>=285 and side<=405 then return -15 end
    if x>=-50 and x<=115 and side>=650 and side<=895 then
        return math.floor(-14+(side-625)*0.05225+0.5)
    end
end

-- Cabin appliances retain their original height range. An external attachment
-- uses the seat surface, with no pilot-seat pivot adjustment. Wing placements
-- require an explicit height even where the surface lies below the cabin deck.
local function fixturePosition(x,y,z)
    if inCabin(x,y) and (not z or (z>=0 and z<=190)) then return true end
    if not z then return false end
    local floor=floorAt(x,y,z)
    return floor and z>=floor and z<=floor+140
end

local extraKinds = {[11]=true,[12]=true,[14]=true,[17]=true,[28]=true}

local function addSeat(plan, x, y, kind, yaw, z, hidden, exterior, scale)
    local target = kind == 18 and plan.passengers or plan.pilots
    target[#target+1] = {x=x,y=y,kind=kind,yaw=yaw,z=z,hidden=hidden,
        exterior=exterior,scale=scale}
    return target[#target]
end

-- The four basic tools retain their legacy fields. Optional kind/count pairs
-- leave unmentioned stock alone. The game fills three other slots with pillows.
local toolDefaults = {[45]=1,[46]=1,[47]=0,[49]=0,[50]=0,[51]=0,[52]=0,[53]=1}
local function parseTools(line)
    local auto,a,b,c,d,tail = line:match("^T%s+0%s+([01])%s+(%d+)%s+(%d+)%s+(%d+)%s+(%d+)(.*)$")
    if not auto then return end
    local counts = {tonumber(a),tonumber(b),tonumber(c),tonumber(d)}
    local total = counts[1]+counts[2]+counts[3]+counts[4]
    if total > 14 then return end
    if tail ~= "" then
        while tail ~= "" do
            local kind,count,nextTail = tail:match("^%s+(%d+)%s+(%d+)(.*)$")
            kind,count = tonumber(kind),tonumber(count)
            if not toolDefaults[kind] or counts[kind] then return end
            counts[kind],tail = count,nextTail
        end
        for kind,stock in pairs(toolDefaults) do total = total + (counts[kind] or stock) end
        if total > 11 then return end
    end
    return {yaw=0,autoReplace=auto=="1",counts=counts}
end

function layout.parse(text)
    if not text or #text > maxBytes then return nil, "empty or oversized file" end
    local plan = {passengers={}, pilots={}, bins={}, cargo={}, custom=true}
    local seatOrder, rotations = {}, {S={},C={},G={},A={}}
    local lineno, extraDispensers = 0, 0
    local meals = {}
    for line in (text .. "\n"):gmatch("([^\n]*)\n") do
        lineno = lineno + 1
        line = line:gsub("%s+$", "")
        if lineno == 1 then
            if line == "APBU_CABIN DEFAULT" then return nil end
            if line ~= "APBU_CABIN 1" then return nil, "unrecognized header" end
        elseif line:sub(1,1) == "S" then
            local x, y, kind, yaw, suffix = line:match("^S%s+(%-?%d+)%s+(%-?%d+)%s+(%d+)%s+([%d.]+)(.*)$")
            x, y, kind, yaw = tonumber(x), tonumber(y), tonumber(kind), parseAngle(yaw)
            if not yaw or (kind ~= 18 and kind ~= 1 and kind ~= 2) then
                return nil, "invalid seat type or direction at line " .. lineno
            end
            local z, hidden, scale
            if suffix ~= "" then
                local height, hide, percent = suffix:match("^%s+(%-?%d+)%s+([01])%s+(%d+)$")
                if percent then
                    scale = tonumber(percent)
                    if scale < 65 or scale > 125 then return nil,"invalid seat scale at line " .. lineno end
                else
                    height, hide = suffix:match("^%s+(%-?%d+)%s+([01])$")
                end
                -- Accept the legacy visibility flag, but always display user seats.
                z, hidden = tonumber(height), false
            end
            local forward = x>=991 and x<=(kind==18 and 1115 or 1100) and math.abs(y)<=117
            local floor = forward and 0 or floorAt(x,y,z)
            if not floor then return nil, "unsupported seat location at line " .. lineno end
            local exterior = floor==316 or math.abs(y)>185
            local base = floor + (kind == 18 and 0 or -20)
            if suffix ~= "" then
                if not z or z < base or z > base+140 then
                    return nil, "invalid seat height or flags at line " .. lineno
                end
            elseif exterior then
                return nil, "exterior seat requires a height at line " .. lineno
            end
            if #plan.passengers + #plan.pilots >= maxSeats then return nil, "too many seats" end
            seatOrder[#seatOrder+1] = addSeat(plan,x,y,kind,networkAngle(yaw),z,hidden,exterior,scale)
        elseif line:sub(1,1) == "F" then
            local group,id,mask=line:match("^F%s+([SGACO])%s+(%d+)%s+([123])$")
            id,mask=tonumber(id),tonumber(mask)
            local target
            if group=="S" then target=seatOrder[id]
            elseif group=="C" and id>3 and plan.cargoEnabled then target=plan.cargo[id]
            elseif group=="A" and plan.additions then target=plan.additions[id]
            elseif group=="O" and (id==1 or id==2) then
                plan.cockpit=plan.cockpit or {}
                plan.cockpit[id]=plan.cockpit[id] or {x=1153,scale=100}
                target=plan.cockpit[id]
            elseif group=="G" and (id<=5 or id==18) then
                plan.flipped=plan.flipped or {}
                plan.flipped[id]=plan.flipped[id] or {}
                target=plan.flipped[id]
            end
            if not target or target.flip then return nil,"invalid model flip at line "..lineno end
            target.flip=mask
        elseif line:sub(1,1) == "V" then
            local group,id=line:match("^V%s+([SGAO])%s+(%d+)$")
            id=tonumber(id)
            local target
            if group=="S" then target=seatOrder[id]
            elseif group=="O" and (id==1 or id==2) then
                plan.cockpit=plan.cockpit or {}
                plan.cockpit[id]=plan.cockpit[id] or {x=1153,scale=100}
                target=plan.cockpit[id]
            elseif group=="A" and plan.additions then target=plan.additions[id]
            elseif group=="G" and (id<=5 or id==18) then
                plan.invisible=plan.invisible or {}
                plan.invisible[id]=plan.invisible[id] or {}
                target=plan.invisible[id]
            end
            if not target or target.hidden then return nil,"invalid visibility setting at line "..lineno end
            target.hidden=true
        elseif line:sub(1,1) == "W" then
            local id=tonumber(line:match("^W%s+(%d+)$"))
            local target=id==0 and plan or (plan.additions and plan.additions[id])
            if not target or (id~=0 and target.kind~=22) or target.canSit==false then
                return nil,"invalid toilet selection at line "..lineno
            end
            target.canSit=false
        elseif line:sub(1,1) == "R" then
            local group,index,pitch,roll,z = line:match("^R%s+([SCGA])%s+(%d+)%s+(%S+)%s+(%S+)%s+(%-?%d+)$")
            local tilted=tonumber(pitch)~=0 or tonumber(roll)~=0
            index,pitch,roll,z = tonumber(index),parseTilt(pitch),parseTilt(roll),tonumber(z)
            if not index or index<(group=="G" and 0 or 1) or index>rotationLimits[group] or
                not pitch or not roll or rotations[group][index] or
                (group~="S" and (z< -15 or z>456)) or
                (group=="G" and (index==3 or not plan.galley or not plan.galley[index])) then
                return nil,"invalid or duplicate rotation at line "..lineno
            end
            rotations[group][index] = {pitch=pitch,roll=roll,z=z,line=lineno,tilted=tilted}
        elseif line:sub(1,1) == "O" then
            local side,x,scale = line:match("^O%s+([12])%s+(%d+)%s+(%d+)$")
            side,x,scale = tonumber(side),tonumber(x),tonumber(scale)
            plan.cockpit = plan.cockpit or {}
            if not side or plan.cockpit[side] or x < 1133 or x > 1165 or scale < 80 or scale > 105 then
                return nil,"invalid original cockpit seat at line " .. lineno
            end
            plan.cockpit[side] = {x=x,scale=scale}
        elseif line:sub(1,1) == "B" then
            local slot, yaw = line:match("^B%s+(%d+)%s+(%d+)$")
            slot, yaw = tonumber(slot), tonumber(yaw)
            if yaw ~= 90 or slot < 100 or slot > 117 or plan.bins[slot] ~= nil then
                return nil, "invalid or duplicate luggage slot at line " .. lineno
            end
            plan.bins[slot] = yaw
        elseif line:sub(1,1) == "T" then
            local tools = parseTools(line)
            if plan.tools or not tools then
                return nil, "invalid or duplicate equipment row at line " .. lineno
            end
            plan.tools = tools
        elseif line:sub(1,1) == "L" then
            local x, y, yaw, door = line:match("^L%s+(%-?%d+)%s+(%-?%d+)%s+(%d+)%s+([01])$")
            x, y, yaw = tonumber(x), tonumber(y), tonumber(yaw)
            if plan.lavatory or yaw ~= 0 or x ~= -650 or y ~= 137 then
                return nil, "invalid or duplicate lavatory at line " .. lineno
            end
            plan.lavatory = {x=x, y=y, yaw=yaw, door=door == "1"}
        elseif line:sub(1,1) == "H" then
            local enabled = line:match("^H%s+([01])$")
            if plan.cargoEnabled ~= nil or not enabled then
                return nil, "invalid or duplicate cargo setting at line " .. lineno
            end
            plan.cargoEnabled = enabled == "1"
        elseif line:sub(1,1) == "C" then
            local x, y, kind, yaw = line:match("^C%s+(%-?%d+)%s+(%-?%d+)%s+([12])%s+([%d.]+)$")
            x, y, kind, yaw = tonumber(x), tonumber(y), tonumber(kind), parseAngle(yaw)
            if not yaw or #plan.cargo >= 20 then
                return nil, "invalid cargo position or count at line " .. lineno
            end
            plan.cargo[#plan.cargo+1] = {x=x, y=y, kind=kind, yaw=yaw}
        elseif line:sub(1,1) == "D" then
            local id=tonumber(line:match("^D%s+([0345])$"))
            plan.disabledFixtures=plan.disabledFixtures or {}
            if not id or plan.disabledFixtures[id] then return nil,"invalid fixture removal at line "..lineno end
            plan.disabledFixtures[id]=true
        elseif line:sub(1,1) == "G" then
            local i, x, y, yaw = line:match("^G%s+(%d+)%s+(%-?%d+)%s+(%-?%d+)%s+([%d.]+)$")
            i, x, y, yaw = tonumber(i), tonumber(x), tonumber(y), parseAngle(yaw)
            plan.galley = plan.galley or {}
            if not yaw or (i > 5 and i ~= 18) or plan.galley[i] then
                return nil, "invalid or duplicate fixture at line " .. lineno
            end
            if i == 3 and (x < -1050 or x > 1000 or not dispenserFacesInward(y,yaw)) then
                return nil, "bag dispenser must face inwards at line " .. lineno
            end
            plan.galley[i] = {x=x, y=y, yaw=networkAngle(yaw)}
        elseif line:sub(1,1) == "M" then
            local index,mode = line:match("^M%s+(%d+)%s+([123])$")
            index=tonumber(index)
            if not index or index<4 or index>20 or meals[index] then
                return nil,"invalid or duplicate meal rack at line "..lineno
            end
            meals[index]=tonumber(mode)
        elseif line:sub(1,1) == "U" then
            local target, x, y, yaw, mode = line:match("^U%s+(2)%s+(%-?%d+)%s+(%-?%d+)%s+(%d+)%s+([123])$")
            target, x, y, yaw, mode = tonumber(target), tonumber(x), tonumber(y), tonumber(yaw), tonumber(mode)
            plan.pantry = plan.pantry or {}
            if not validYaw(yaw) or x < -1050 or x > 1000 or y < -185 or y > 185 or #plan.pantry >= 6 then
                return nil, "invalid pantry setting at line " .. lineno
            end
            plan.pantry[#plan.pantry+1] = {target=target, x=x, y=y, yaw=yaw, mode=mode}
        elseif line:sub(1,1) == "A" then
            local kind,x,y,yaw = line:match("^A%s+(%-?%d+)%s+(%-?%d+)%s+(%-?%d+)%s+([%d.]+)$")
            kind,x,y,yaw = tonumber(kind),tonumber(x),tonumber(y),parseAngle(yaw)
            plan.additions,plan.remove = plan.additions or {},plan.remove or {}
            if not yaw then return nil,"invalid station orientation at line "..lineno end
            if kind == -12 or kind == -14 or kind == -28 then
                if x ~= 0 or y ~= 0 or yaw ~= 0 or plan.remove[-kind] then return nil,"invalid station removal at line "..lineno end
                plan.remove[-kind] = true
            elseif kind == 15 then
                -- Preserve the clearances around both overwing hatches and the port door.
                if extraDispensers >= 12 or x < -1050 or x > 1000 or not dispenserFacesInward(y,yaw)
                    or math.abs(x-85) <= 68 or (y < 0 and math.abs(x-860) <= 91) then
                    return nil,"invalid additional bag dispenser at line "..lineno
                end
                extraDispensers = extraDispensers+1
                plan.additions[#plan.additions+1] = {kind=kind,x=x,y=y,yaw=yaw}
            elseif (extraKinds[kind] or ((kind==22 or kind==35) and inCabin(x,y))) and #plan.additions-extraDispensers<16 then
                plan.additions[#plan.additions+1] = {kind=kind,x=x,y=y,yaw=networkAngle(yaw)}
            else return nil,"invalid additional fixture at line "..lineno end
        elseif line ~= "" then
            return nil, "unknown record at line " .. lineno
        end
    end
    for i in pairs(plan.invisible or {}) do
        local kind=({[1]=12,[2]=14,[18]=28})[i]
        if (plan.disabledFixtures and plan.disabledFixtures[i]) or (kind and plan.remove and plan.remove[kind]) then
            return nil,"removed fixture cannot also be invisible"
        end
    end
    -- S, C and positive A records use one-based file order. G uses the
    -- original station index. Resolve these before reordering stock cargo.
    local targets = {S=seatOrder,C=plan.cargo,G=plan.galley,A=plan.additions}
    for group,entries in pairs(rotations) do
        local items = targets[group]
        for index,r in pairs(entries) do
            local obj = items and items[index]
            if not obj or (group=="C" and not plan.cargoEnabled)
                or (group=="A" and (obj.kind==15 or obj.kind==35 or (obj.kind==22 and (r.tilted or r.z<0 or r.z>157)))) then
                return nil,"missing or fixed rotation target at line "..r.line
            end
            if group=="S" and r.z~=(obj.z or (obj.kind==18 and 0 or -20)) then
                return nil,"seat height mismatch at line "..r.line
            end
            obj.pitch,obj.roll,obj.z = r.pitch,r.roll,r.z
            if group=="C" and r.tilted then obj.tilted=true end
        end
    end
    -- Resolve coordinates only after associating optional R rows. Wall bags
    -- and floor-mounted items have their own mounting rules and do not accept R rows.
    for _,group in ipairs({"C","G","A"}) do
        for index,obj in pairs(targets[group] or {}) do
            if not (group=="G" and index==3) and obj.kind~=15 and obj.kind~=22
                and not fixturePosition(obj.x,obj.y,obj.z) then
                return nil,"invalid attachment position for "..group.." "..index
            end
        end
    end
    -- The stock dispenser may be moved by a G record after the A records.
    if extraDispensers > 0 then
        local mounts = {}
        if not (plan.disabledFixtures and plan.disabledFixtures[3]) then
            mounts[1]=(plan.galley and plan.galley[3]) or {x=965,y=-185}
        end
        for _,obj in ipairs(plan.additions) do
            if obj.kind == 15 then
                for _,other in ipairs(mounts) do
                    if obj.y == other.y and math.abs(obj.x-other.x) < 28 then
                        return nil,"overlapping bag dispensers"
                    end
                end
                mounts[#mounts+1] = obj
            end
        end
    end
    -- Resolve M against the original C order, before canonicalizing stock.
    for index,mode in pairs(meals) do
        local rack=plan.cargo[index]
        if not plan.cargoEnabled or not rack or rack.kind~=1 or rack.tilted then
            return nil,"missing or tilted meal rack "..index
        end
        rack.mealMode=mode
        plan.pantry=plan.pantry or {}
    end
    -- Native cargo fixtures exist on every client. Only add to that inventory.
    if plan.cargoEnabled then
        local ordered = {}
        for _,stock in ipairs({{-1044,-136,1},{-876,-136,1},{-1002,94,2}}) do
            local found
            for i,c in ipairs(plan.cargo) do
                if c.x == stock[1] and c.y == stock[2] and c.kind == stock[3] and c.yaw == 0 then
                    if c.pitch ~= nil or c.mealMode or c.flip then return nil,"stock cargo cannot rotate or use M" end
                    found = i
                    break
                end
            end
            if not found then return nil,"stock cargo must be retained" end
            ordered[#ordered+1] = table.remove(plan.cargo,found)
        end
        for _,c in ipairs(plan.cargo) do
            c.yaw = networkAngle(c.yaw)
            ordered[#ordered+1] = c
        end
        plan.cargo = ordered
    end
    return plan
end

function layout.read(path)
    local file, _, code = io.open(path, "rb")
    if not file then
        if code == 2 then return nil end
        return nil, "cannot open cabin-layout.txt"
    end
    local text = file:read(maxBytes + 1)
    file:close()
    return layout.parse(text)
end

-- Attached stations replicate their scale with the attachment. Replicating
-- their root separately can leave client-created doors at positive scale.
local staticFlips={}
local nextViewerCheck=0
local viewers={}
local function flipModel(actor,spec,mesh)
    if not spec or not spec.flip then return end
    local v=actor.RootComponent.RelativeScale3D
    local scale={X=spec.flip>=2 and -v.X or v.X,Y=spec.flip%2==1 and -v.Y or v.Y,Z=v.Z}
    if mesh then
        -- A late join may process its initial mesh before the plane attachment.
        -- Refresh the component scale once the client has a pawn.
        staticFlips[#staticFlips+1]={actor=actor,scale=scale,due=os.clock()+2}
        actor.RootComponent:SetRelativeScale3D(scale)
        return
    end
    actor:SetActorRelativeScale3D(scale)
    actor:SetReplicateMovement(true)
    actor:ForceNetUpdate()
end

-- Only load extensions that are present in the current layout.
local function applyModule(name, dir, plan, plane, log, racks)
    local ok, err = pcall(function()
        if not layout[name] then
            layout[name] = assert(loadfile(dir .. "../APBUTabLite/Scripts/" .. name .. ".lua"))()
        end
        return layout[name].apply(plan, plane, log, racks, flipModel)
    end)
    if not ok then log("ERROR: Cannot apply " .. name .. ": " .. tostring(err));return end
    return err
end

-- A saved crew seat uses a -20 cm datum. Align only added seats by the
-- measured cushion centers and the network-quantized vertical mesh scale.
function layout.addedPilotZ(tc,scale,baseZ,paxScale)
    return (tc.z or baseZ)+20+41.2493*(paxScale.Z/0.92)-77.8951*scale.Z
end

-- Attachment scale replicates in hundredths. Use the same values on the host.
function layout.seatScale(tc,base)
    if not tc.scale or tc.scale==100 then return base end
    local function axis(v) return math.floor(v*tc.scale+0.5)/100 end
    return {X=axis(base.X), Y=axis(base.Y), Z=axis(base.Z)}
end

-- Register the actual pair before either host mod spawns custom stations.
-- Only numbers and names cross the independent UE4SS Lua states.
local function cockpitKey(plane)
    return string.format("APBU.stock.%x.%x.%s",plane:GetWorld():GetAddress(),plane:GetAddress(),plane:GetFName():ToString())
end
function layout.stockPair(plane)
    local pair=ModRef:GetSharedVariable(cockpitKey(plane))
    if type(pair)~="string" then return end
    local l,r=pair:match("^(%d+) (%d+)$")
    return tonumber(l),tonumber(r)
end
function layout.adjustCockpit(plan,plane,metadata,log)
    local stock={0,0}
    local origin = plane:K2_GetActorLocation()
    local angle = math.rad(plane:K2_GetActorRotation().Yaw)
    local co,si = math.cos(angle),math.sin(angle)
    local world = plane:GetWorld():GetAddress()
    for _,st in ipairs(FindAllOf("TJStation") or {}) do
        if st and st:IsValid() and not st:IsActorBeingDestroyed() and st:HasAuthority()
            and (st.Kind==1 or st.Kind==2) and st:GetWorld():GetAddress()==world then
            local q=st:K2_GetActorLocation()
            local dx,dy=q.X-origin.X,q.Y-origin.Y
            local x,y=dx*co+dy*si,dy*co-dx*si
            local spec = plan.cockpit and plan.cockpit[st.Kind]
            if math.abs(x-1153)<1 and math.abs(y-(st.Kind==1 and -60 or 60))<1 and math.abs(q.Z-origin.Z)<1 then
                stock[st.Kind]=st:GetAddress()
                if spec then
                    local ok,err=pcall(function()
                        st:K2_AttachToActor(plane,FName("None"),1,1,1,false)
                        st:K2_SetActorRelativeLocation({X=spec.x,Y=y,Z=0},false,{},true)
                        local scale=spec.scale/100
                        st:SetActorScale3D({X=scale,Y=scale,Z=scale})
                        flipModel(st,spec)
                        st:SetReplicateMovement(true)
                        st:ForceNetUpdate()
                        local meta=metadata[st:GetAddress()]
                        if meta then meta.relX,meta.hidden = spec.x,spec.hidden end
                        if spec.hidden then
                            st:SetActorHiddenInGame(true)
                            st:ForceNetUpdate()
                        end
                    end)
                    if not ok then log("ERROR: Cannot adjust cockpit seat: "..tostring(err)) end
                end
            end
        end
    end
    ModRef:SetSharedVariable(cockpitKey(plane),string.format("%d %d",stock[1],stock[2]))
    log(string.format("Original cockpit registered L=%x R=%x",stock[1],stock[2]))
end

function layout.applyExtras(dir, plan, plane, log)
    local racks
    if plan.cargoEnabled then racks=applyModule("cargo",dir,plan,plane,log) end
    if plan.flipped or plan.galley or plan.additions or plan.disabledFixtures or plan.invisible then applyModule("galley",dir,plan,plane,log) end
    if plan.pantry then applyModule("pantry",dir,plan,plane,log,racks) end
end

function layout.forHost(dir, log, rows, pilotRows, leftInner, rightInner, leftOuter, rightOuter)
    local plan, reason = layout.read(dir .. "cabin-layout.txt")
    if plan then
        log(string.format("Custom cabin loaded: %d passengers, %d pilots", #plan.passengers, #plan.pilots))
        return plan
    end
    if reason then log("WARNING: Cabin layout ignored, using configured defaults: " .. reason) end
    local defaults = {passengers={}, pilots={}, custom=false}
    for _, x in ipairs(rows) do
        addSeat(defaults,x,leftInner,18,0)
        addSeat(defaults,x,rightInner,18,0)
    end
    for _, x in ipairs(pilotRows) do
        if x < -20 or x > 60 then
            addSeat(defaults,x,leftOuter,1,0)
            addSeat(defaults,x,rightOuter,2,0)
        end
    end
    return defaults
end

-- Hiding the actor replicates its render state without disabling the
-- visibility trace used by native interaction. Pawn collision is independent.
function layout.applySeatFlags(st,tc,meta,patchCollision,pending)
    flipModel(st,tc)
    if meta then meta.hidden,meta.exterior = tc.hidden,tc.exterior end
    if tc.hidden then
        st:SetActorHiddenInGame(true)
        st:ForceNetUpdate()
    end
    if tc.kind == 18 then return 0 end
    pending[#pending+1] = st
    return patchCollision(st)
end

local function offset(x, y, yaw, dx, dy)
    if yaw == 90 then return x - dy, y + dx end
    if yaw == 180 then return x - dx, y - dy end
    if yaw == 270 then return x + dy, y - dx end
    if not yaw or yaw == 0 then return x + dx, y + dy end
    local angle = math.rad(yaw)
    local co, si = math.cos(angle), math.sin(angle)
    return x + dx*co - dy*si, y + dx*si + dy*co
end

function layout.toiletExit(meta)
    local x, y = offset(meta.relX, meta.relY, meta.yaw, 60, 0)
    if meta.yaw ~= nil then
        -- If the fixture faces a wall, step back towards the aisle.
        if math.abs(y) > 165 then y = meta.relY > 0 and meta.relY - 60 or meta.relY + 60 end
        return math.max(-1030, math.min(680, x)), y
    end
    return math.max(-680, math.min(680, x)), math.max(-165, math.min(165, y))
end

local function originalMesh(plane,meshName)
    local class = StaticFindObject("/Script/Engine.StaticMeshComponent")
    local components = plane:K2_GetComponentsByClass(class)
    for i=1,#components do
        local component = components[i]
        pcall(function() component = component:get() end)
        if component and component:IsValid() then
            local mesh = component.StaticMesh
            if mesh and mesh:IsValid() and mesh:GetFName():ToString() == meshName then
                return component
            end
        end
    end
end

-- Additional lavatories use the original toilet mesh and the same native
-- passenger interaction as the existing fixture. The built-in walls stay fixed.
local function spawnFixtureMesh(plane,obj,meshName)
    local original = assert(originalMesh(plane,meshName),meshName.." missing")
    local cls = StaticFindObject("/Script/Engine.StaticMeshActor")
    -- A joining client can receive the initial world transform first.
    local loc,rot = plane:K2_GetActorLocation(),plane:K2_GetActorRotation()
    local x,y=offset(loc.X,loc.Y,rot.Yaw,obj.x,obj.y)
    local actor=plane:GetWorld():SpawnActor(cls,{X=x,Y=y,Z=loc.Z+(obj.z or 0)},{Pitch=0,Yaw=rot.Yaw+obj.yaw,Roll=0})
    assert(actor and actor:IsValid(),"Could not create "..meshName)
    local ok, reason = pcall(function()
        local c=actor.StaticMeshComponent
        c:SetMobility(2)
        c:SetStaticMesh(original.StaticMesh)
        c:SetCollisionProfileName(original:GetCollisionProfileName(),true)
        actor:K2_AttachToActor(plane,FName("None"),1,1,1,false)
        flipModel(actor,obj,true)
        actor.bAlwaysRelevant=true
        actor:SetReplicates(true)
        c:SetIsReplicated(true)
        actor:SetReplicateMovement(true)
        -- Mark the transform dirty after replication starts, including on late join.
        c:K2_SetRelativeLocation({X=obj.x,Y=obj.y,Z=obj.z or 0},false,{},true)
        c:K2_SetRelativeRotation({Pitch=0,Yaw=obj.yaw,Roll=0},false,{},true)
        if obj.hidden then actor:SetActorHiddenInGame(true) end
        actor:ForceNetUpdate()
    end)
    if not ok then actor:K2_DestroyActor(); error(reason) end
    return actor
end

-- Loose physics items use world transforms. Never attach them to a fixture
-- or pull an in-use cart back into its parking space.
local docks = {}
local function alive(a)
    return a and a:IsValid() and not a:IsActorBeingDestroyed()
end

-- The stock bay is handled by TJItem. Extra bays are separate mesh actors.
-- Parked=2 directs the native return animation to the single stock bay.
-- Keep the game's brake (1) and track the chosen custom bay separately.
local function dockPose(bay)
    local p=bay.dock:K2_GetActorLocation()
    return {X=p.X,Y=p.Y,Z=p.Z+.5}
end

local function moveCart(item,p,yaw)
    item:K2_SetActorLocation(p,false,{},true)
    item:K2_SetActorRotation({Pitch=0,Yaw=yaw,Roll=0},true)
    item:ForceNetUpdate()
end

local function available(bay,slot)
    return not bay.occupant and alive(bay.dock) and alive(bay.plane)
        and bay.plane:GetAddress()==slot.plane:GetAddress()
end

local function openBay(slot,p)
    -- Ignore sub-millimetre solver drift on the 65 cm boundary.
    local best,dist=nil,64.99^2
    for _,bay in ipairs(docks) do
        if available(bay,slot) then
            local q=dockPose(bay)
            local d=(p.X-q.X)^2+(p.Y-q.Y)^2
            if math.abs(p.Z-q.Z)<10 and d<dist then best,dist=bay,d end
        end
    end
    return best
end

local function parkCart(slot,state)
    local item=slot.cart
    if not alive(item) or item.Kind~=35 or alive(item.Holder) or item.Parked~=1 then
        if slot.at and slot.at.occupant==slot then slot.at.occupant=nil end
        slot.at=nil
        slot.slide=nil
        return
    end
    local slide=slot.slide
    if slide then
        if not alive(slide.bay.dock) then slot.slide=nil;return end
        local dest=dockPose(slide.bay)
        local t=math.min(1,(os.clock()-slide.start)/.2)
        local a=1-(1-t)^2
        local p=slide.p
        moveCart(item,{X=p.X+a*(dest.X-p.X),Y=p.Y+a*(dest.Y-p.Y),Z=p.Z+a*(dest.Z-p.Z)},
            slide.yaw+a*slide.turn)
        if t>=1 then slot.slide=nil end
        return
    end
    if slot.at or not state or not state:IsValid() then return end
    local p=item:K2_GetActorLocation()
    local bay=openBay(slot,p)
    if not bay then return end
    local heading=bay.dock:K2_GetActorRotation().Yaw
    local yaw=item:K2_GetActorRotation().Yaw
    local turn=(heading-yaw+90)%180-90
    slot.at=bay
    bay.occupant=slot
    slot.slide={bay=bay,start=os.clock(),yaw=yaw,turn=turn,p={X=p.X,Y=p.Y,Z=p.Z}}
    item:ForceNetUpdate()
    state:MultiSound(FName("belt_click"),{X=p.X,Y=p.Y,Z=p.Z+50},.7,.8)
end

local function issueCart(slot)
    local plane=slot.plane
    -- Another cart can have taken this bay before the day reset.
    local bay=slot
    if not available(slot,slot) then
        for _,other in ipairs(docks) do
            if available(other,slot) then bay=other;break end
        end
        assert(available(bay,slot),"All trolley bays occupied")
    end
    local pos=dockPose(bay)
    local yaw={Pitch=0,Yaw=bay.dock:K2_GetActorRotation().Yaw,Roll=0}
    local item=plane:GetWorld():SpawnActor(StaticFindObject("/Script/TrashJet.TJItem"),pos,yaw)
    assert(alive(item),"Trolley spawn failed")
    local ok,reason=pcall(function()
        item.Kind=35
        item:OnRep_Kind()
        item.Mesh:SetSimulatePhysics(false)
        item.Parked=1
        item:K2_SetActorLocation(pos,false,{},true)
        item:K2_SetActorRotation(yaw,true)
        item.bAlwaysRelevant=true
        item:SetReplicateMovement(true)
        if slot.obj.flip then item.RootComponent:SetIsReplicated(true);flipModel(item,slot.obj) end
        if slot.obj.hidden then item:SetActorHiddenInGame(true) end
        item:ForceNetUpdate()
    end)
    if not ok then item:K2_DestroyActor();error(reason) end
    slot.cart=item
    bay.occupant=slot
    slot.at=bay
    slot.slide=nil
    slot.log(string.format("Trolley issued at dock (%d,%d)",bay.obj.x,bay.obj.y))
end

local function addTrolley(plane,obj,dock,log)
    assert(plane:HasAuthority(),"Host required")
    local slot={plane=plane,obj=obj,dock=dock,day=plane:GetWorld().GameState.Day,log=log}
    issueCart(slot)
    docks[#docks+1]=slot
end

function layout.isAddedCart(item)
    for _,slot in ipairs(docks) do
        if alive(slot.cart) and slot.cart:GetAddress()==item:GetAddress() then return true end
    end
    return false
end

local function refreshFlips()
    if #staticFlips==0 then return end
    local now=os.clock()
    if now>=nextViewerCheck then
        nextViewerCheck=now+1
        local seen={}
        for _,pc in ipairs(FindAllOf("TJPlayerController") or {}) do
            if alive(pc) and not pc:IsLocalController() and alive(pc.Pawn) then
                local id=pc:GetAddress()
                seen[id]=pc.Pawn:GetAddress()
                if viewers[id]~=seen[id] then
                    for _,entry in ipairs(staticFlips) do if not entry.restore then entry.due=now+1.5 end end
                end
            end
        end
        viewers=seen
    end
    for i=#staticFlips,1,-1 do
        local e=staticFlips[i]
        if not alive(e.actor) then table.remove(staticFlips,i)
        elseif e.due and now>=e.due then
            local v=e.scale
            if not e.restore then
                -- Dirty the scale without a visible jump, then send the exact
                -- dimensions again. This also handles a newly resolved parent.
                e.actor.RootComponent:SetRelativeScale3D({X=v.X,Y=v.Y,Z=v.Z-.0005})
                e.restore=true;e.due=now+.2
            else
                e.actor.RootComponent:SetRelativeScale3D(v)
                e.restore=nil;e.due=nil
            end
            e.actor:ForceNetUpdate()
        end
    end
end

function layout.checkTrolleys()
    refreshFlips()
    for i=#docks,1,-1 do
        local slot=docks[i]
        if not alive(slot.plane) or not alive(slot.dock) then
            if slot.at and slot.at.occupant==slot then slot.at.occupant=nil end
            if slot.occupant then slot.occupant.slide=nil;slot.occupant.at=nil end
            table.remove(docks,i)
        else
            local state=slot.plane:GetWorld().GameState
            if state and state:IsValid() and state.Day~=slot.day then
                slot.day=state.Day
                slot.pending=4
            end
            local ok,why=pcall(parkCart,slot,state)
            if not ok then slot.log("ERROR: Trolley docking: "..tostring(why)) end
            if slot.pending then
                slot.pending=slot.pending>1 and slot.pending-1 or nil
                if not alive(slot.cart) then
                    slot.pending=nil
                    local ok,why=pcall(issueCart,slot)
                    if not ok then slot.log("ERROR: Cannot replace trolley: "..tostring(why)) end
                end
            end
        end
    end
end

function layout.addStations(plan,plane,spawn,metadata,ipc,log)
    for i,obj in ipairs(plan.additions or {}) do
        local bowl, station
        local ok, reason = pcall(function()
            if obj.kind==35 then
                local dock=spawnFixtureMesh(plane,obj,"SM_TrolleyDock")
                local placed,why=pcall(addTrolley,plane,obj,dock,log)
                if not placed then dock:K2_DestroyActor();error(why) end
                return
            end
            local toilet = obj.kind==22
            if toilet then
                bowl=spawnFixtureMesh(plane,obj,"SM_Toilet")
                if obj.canSit==false then
                    log("Added toilet without seat at fixture "..i)
                    return
                end
            end
            local scale = toilet and {X=0.5,Y=0.5,Z=0.5} or nil
            local z = obj.z or (obj.kind==15 and 125 or (obj.kind==11 or obj.kind==14) and 95 or 0)
            station = assert(spawn(i,obj,toilet and 18 or obj.kind,z,scale),
                "Station creation failed")
            if not toilet then flipModel(station,obj) end
            if toilet then
                local addr = station:GetAddress()
                metadata[addr].isToilet, metadata[addr].hidden = true,true
                ipc[#ipc+1] = string.format("MAP_TOILET %x",addr)
                station:SetActorHiddenInGame(true)
            elseif obj.hidden then
                local entry=metadata[station:GetAddress()]
                if entry then entry.hidden=true end
                station:SetActorHiddenInGame(true)
            end
            station:ForceNetUpdate()
            log(string.format("Added fixture %d at (%d,%d)",obj.kind,obj.x,obj.y))
        end)
        if not ok then
            if bowl then pcall(function() bowl:K2_DestroyActor() end) end
            log("ERROR: Additional fixture "..i.." unavailable: "..tostring(reason))
        end
    end
end

-- Use only this aircraft's native fixtures. The hinge is 70 cm forward and
-- 76.5 cm to port of the bowl in the stock orientation.
function layout.placeLavatory(config, plane, door, preset, log)
    layout.customLavatory = config ~= nil
    if not config then return preset end
    local rot = {Pitch=0, Yaw=0, Roll=0}
    local dx, dy = offset(config.x, config.y, config.yaw, 70, -76.5)
    local moved, why = pcall(function()
        assert(door and door:IsValid() and door.Kind == 22, "native lavatory door missing")
        door:K2_AttachToActor(plane, FName("None"), 1, 1, 1, false)
        -- Actor collision is local. Move a disabled door out of reach as well
        -- so an unmodified client will never collide with an invisible barrier.
        door:K2_SetActorRelativeLocation({X=dx, Y=dy, Z=config.door and 0 or -500},false,{},true)
        door:K2_SetActorRelativeRotation(rot,false,{},true)
        if not config.door then
            -- Keep the station registered for native day resets, but make it inert.
            door:SetActorEnableCollision(false)
            door:SetActorHiddenInGame(true)
        end
        pcall(function() door:SetReplicateMovement(true) end)
        pcall(function() door:ForceNetUpdate() end)
    end)
    if not moved then log("ERROR: Cannot place lavatory door: " .. tostring(why)) end
    log(string.format("Lavatory at (%d,%d), yaw=%d, door=%s",config.x,config.y,config.yaw,tostring(config.door)))
    return {x=config.x, y=config.y, z=0, yaw=config.yaw, doorHidden=moved and not config.door,
        doorX=dx, doorY=dy}
end

-- Let the user's menu binding take precedence over legacy mod shortcuts.
local menuKey
function layout.bind(dir, key, callback)
    if not menuKey then
        local file = io.open(dir .. "../APBUTabLite/panel-settings.txt", "r")
        if file then
            local _, value = file:read("*n","*n")
            file:close()
            menuKey = value
        end
        menuKey = menuKey or Key.TAB
    end
    if menuKey ~= key then RegisterKeyBind(key, callback) end
end

return layout
