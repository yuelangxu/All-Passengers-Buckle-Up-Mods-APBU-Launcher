-- Optional initial meal loadout. The game retains ownership of the meal actors.
local pantry = {}
local function valid(o) return o and o:IsValid() end
local function available(o)
    return valid(o) and not o:IsActorBeingDestroyed() and o:HasAuthority()
end
local function point(p,x,y,z,yaw)
    local angle = math.rad(yaw)
    local c,s = math.cos(angle),math.sin(angle)
    return {X=p.X+x*c-y*s,Y=p.Y+x*s+y*c,Z=p.Z+z}
end
local function spawn(world,kind,position,yaw)
    local item = world:SpawnActor(StaticFindObject("/Script/TrashJet.TJItem"),position,{Pitch=0,Yaw=yaw,Roll=0})
    assert(available(item),"native item unavailable")
    item.Kind=kind
    item:OnRep_Kind()
    item.bAlwaysRelevant=true
    item:SetReplicateMovement(true)
    item:ForceNetUpdate()
    return item
end


-- A stock cargo rack has no item attachment API. Let native physics settle the
-- initial meals on its shelf, just as it does for a meal set down by the crew.
function pantry.apply(plan,plane,log,added)
    if not plan.pantry or not available(plane) then return end
    local world=plane:GetWorld()
    local origin=plane:K2_GetActorLocation()
    local yaw=plane:K2_GetActorRotation().Yaw
    local racks,items={},{}
    local cs=plane:K2_GetComponentsByClass(StaticFindObject("/Script/Engine.StaticMeshComponent"))
    for i=1,#cs do
        local c=cs[i]
        pcall(function()c=c:get()end)
        if valid(c) and valid(c.StaticMesh) and c.StaticMesh:GetFName():ToString()=="SM_CargoRack"
            and c:IsVisible() and c:GetCollisionEnabled()~=0 then
            racks[#racks+1]=c
        end
    end
    for _,it in ipairs(FindAllOf("TJItem") or {}) do
        if available(it) and it:GetWorld():GetAddress()==world:GetAddress() then items[#items+1]=it end
    end
    local count=0
    local function fill(rack,mode)
        if not valid(rack) or not rack:IsVisible() or rack:GetCollisionEnabled()==0 then return end
        local angle=yaw+rack.RelativeRotation.Yaw
        local r=rack.RelativeLocation
        local base=point(origin,r.X,r.Y,r.Z,yaw)
        for i=1,2 do
            local kind=(mode==2 or (mode==3 and i==2)) and 6 or 5
            local p=point(base,i==1 and -38 or 38,0,108,angle)
            local free=true
            for _,it in ipairs(items) do
                local q=it:K2_GetActorLocation()
                local dx,dy=q.X-p.X,q.Y-p.Y
                if dx*dx+dy*dy<34^2 and math.abs(q.Z-p.Z)<77 then free=false;break end
            end
            if free then
                items[#items+1]=spawn(world,kind,p,angle)
                count=count+1
            end
        end
    end
    for _,spec in ipairs(plan.pantry) do
        if spec.target==2 then
            for _,rack in ipairs(racks) do
                local p=rack.RelativeLocation
                if math.abs(p.X-spec.x)<2 and math.abs(p.Y-spec.y)<2 then fill(rack,spec.mode);break end
            end
        end
    end
    for i=4,#plan.cargo do
        local mode=plan.cargo[i].mealMode
        if mode then fill(added and added[i],mode) end
    end
    log(string.format("Cargo shelf stocked with %d meals",count))
end

-- A shelf is a static aircraft component. Keep the native item, let the game
-- release the hand normally and move only a confirmed gentle drop.
local scene, main, twin, restricted, extraRacks
local tickets, installed, lastProblem = {}, false, nil
local function addr(o) return o:GetAddress() end
local function live(o)
    return available(o) and addr(o:GetWorld())==scene
end
local function meal(item)
    return live(item) and (item.Kind==5 or item.Kind==6)
        and item.ClosetSlot<0 and item.CargoLot<0 and not item.bSecured
        and not valid(item.StowCart) and (not item.CargoTie or item.CargoTie.Cells==0)
end
local function relative(q,origin,c,s)
    local x,y=q.X-origin.X,q.Y-origin.Y
    return c*x+s*y,c*y-s*x,q.Z-origin.Z
end
-- A layout record only authorizes a shelf. Resolve it against a live mesh
-- on this particular plane at drop time, never against another plane's copy.
local function rackPresent(plane,rx,ry,rz,yaw,stock)
    local function matches(c)
        if not valid(c) or not valid(c.StaticMesh) or c.StaticMesh:GetFName():ToString()~="SM_CargoRack"
            or not c:IsVisible() or c:GetCollisionEnabled()~=3 then return false end
        local p,r=c.RelativeLocation,c.RelativeRotation
        return math.abs(p.X-rx)<.1 and math.abs(p.Y-ry)<.1 and math.abs(p.Z-rz)<.1
            and math.abs((r.Yaw-yaw+180)%360-180)<.01 and math.abs(r.Pitch)<.01 and math.abs(r.Roll)<.01
    end
    if stock then
        local comps=plane:K2_GetComponentsByClass(StaticFindObject("/Script/Engine.StaticMeshComponent"))
        for i=1,#comps do
            local c=comps[i]
            pcall(function()c=c:get()end)
            if matches(c) then return true end
        end
    else
        for _,actor in ipairs(FindAllOf("StaticMeshActor") or {}) do
            if live(actor) and not actor.bHidden and actor:GetActorEnableCollision() then
                local parent=actor:GetAttachParentActor()
                if valid(parent) and addr(parent)==addr(plane) and matches(actor.StaticMeshComponent) then
                    return true
                end
            end
        end
    end
    return false
end
local function choose(crew,pc,plane)
    if not live(plane) then return end
    local origin=plane:K2_GetActorLocation()
    local yaw=plane:K2_GetActorRotation().Yaw
    local a=math.rad(yaw)
    local c,s=math.cos(a),math.sin(a)
    local pos=crew:K2_GetActorLocation()
    local x,y,z=relative(pos,origin,c,s)
    if x< -1380 or x>1235 or math.abs(y)>1140 or z< -16 or z>663 then return end
    local view=pc:GetControlRotation()
    local pitch=(view.Pitch+180)%360-180
    if pitch< -66 or pitch>47 then return end
    local camera=pc.PlayerCameraManager
    if not valid(camera) then return end
    local eye=camera:GetCameraLocation()
    local ex,ey,ez=relative(eye,origin,c,s)
    if (ex-x)^2+(ey-y)^2+(ez-z)^2>180^2 then return end
    local slope=math.tan(math.rad(pitch))
    -- Local +Y is the open face. Aim at the closest shelf plane in front
    -- of the player. Slots lie along its local X axis, regardless of yaw.
    local best,nearest
    local function consider(rx,ry,rz,heading,stock)
        if rz>=316 then
            if z<300 or math.abs(y)>106 then return end
        elseif math.abs(ry)>185 then
            if y*(ry>0 and 1 or -1)<210 or z>=300 then return end
        elseif math.abs(y)>193 or z>=245 then return end
        if z>rz+207 or (x-rx)^2+(y-ry)^2>241^2 then return end
        local dx,dy=ex-rx,ey-ry
        local phi=math.rad(heading)
        local u,v=math.cos(phi),math.sin(phi)
        local side,front=dx*u+dy*v,dy*u-dx*v
        if front<16 then return end
        local angle=math.rad(view.Yaw-yaw-heading)
        local facing=math.sin(angle)
        if facing>=-.18 then return end
        local range=-front/facing
        if range>241 or (nearest and range>=nearest) then return end
        local aim=side+math.cos(angle)*range
        local height=ez+slope*range-rz
        if math.abs(aim)>84 or height<65 or height>132 then return end
        nearest=range
        local worldYaw=yaw+heading
        best={origin=point(origin,rx,ry,rz,yaw),yaw=worldYaw,eye=eye,
            x=rx,y=ry,z=rz,heading=heading,stock=stock,
            c=math.cos(math.rad(worldYaw)),s=math.sin(math.rad(worldYaw)),first=aim<0 and -38 or 38}
    end
    consider(-1044,-136,0,0,true)
    consider(-876,-136,0,0,true)
    if extraRacks then
        for i=4,#extraRacks do
            local rack=extraRacks[i]
            if rack.kind==1 and not rack.tilted then
                consider(rack.x,rack.y,rack.z or 0,rack.yaw)
            end
        end
    end
    if best and rackPresent(plane,best.x,best.y,best.z,best.heading,best.stock) then return best end
end
local function target(crew,item)
    if not scene or not live(crew) or not meal(item) or valid(crew.Seat) then return end
    local pc=crew.Controller
    if not live(pc) or (restricted and restricted(crew)) then return end
    local plane=crew:GetWorld().GameState.Plane
    if not live(plane) or main~=addr(plane) then return end
    local dest=choose(crew,pc,plane)
    if not dest and twin then
        for _,other in ipairs(FindAllOf("TJPlane") or {}) do
            if live(other) and addr(other)~=main then
                dest=choose(crew,pc,other)
                if dest then break end
            end
        end
    end
    return dest
end
local function empty(dest,held)
    local a,b=dest.first,-dest.first
    for _,it in ipairs(FindAllOf("TJItem") or {}) do
        if live(it) and addr(it)~=addr(held) and not valid(it.Holder) then
            local x,y,z=relative(it:K2_GetActorLocation(),dest.origin,dest.c,dest.s)
            if math.abs(y)<46 and z>49 and z<162 then
                if a and math.abs(x-a)<56 then a=nil end
                if b and math.abs(x-b)<56 then b=nil end
                if not a and not b then return end
            end
        end
    end
    return a or b
end
local function before(context,power)
    if not scene then return end
    local crew=context:get()
    if not live(crew) then return end
    local key=addr(crew)
    tickets[key]=nil
    local force=power:get()
    if type(force)~="number" or math.abs(force)>.001 then return end
    local item=crew.Held
    local dest=target(crew,item)
    if not dest then return end
    local x=empty(dest,item)
    if not x then return end
    -- Aim at the selected open slot, above the shelf. Any other piece of
    -- geometry in the way must leave the game's original release untouched.
    local sys=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
    local clear={R=0,G=0,B=0,A=0}
    local spot=point(dest.origin,x,0,108,dest.yaw)
    if sys:LineTraceSingle(crew,dest.eye,spot,0,true,{crew,item},0,{},false,clear,clear,0) then return end
    tickets[key]={item=item,spot=spot,yaw=dest.yaw}
end
local function after(context)
    if not scene or not next(tickets) then return end
    local crew=context:get()
    if not live(crew) then return end
    local key=addr(crew)
    local job=tickets[key]
    if not job then return end
    tickets[key]=nil
    local item=job.item
    if valid(crew.Held) or not meal(item) or valid(item.Holder) then return end
    local body=item.Mesh
    if valid(body) and body:IsSimulatingPhysics(FName("None")) then
        local zero={X=0,Y=0,Z=0}
        body:SetPhysicsLinearVelocity(zero,false,FName("None"))
        body:SetPhysicsAngularVelocityInDegrees(zero,false,FName("None"))
    end
    if item:K2_SetActorLocationAndRotation(job.spot,{Pitch=0,Yaw=job.yaw,Roll=0},false,{},true) then
        item:ForceNetUpdate()
    end
end
local function guard(fn,...)
    local ok,err=pcall(fn,...)
    if not ok and lastProblem~=tostring(err) then
        lastProblem=tostring(err);print("[APBUTabLite] Meal rack: "..lastProblem.."\n")
    end
end
local function start(context,power) guard(before,context,power) end
local function finish(context) guard(after,context) end
function pantry.reset()
    scene,main,twin,restricted,extraRacks=nil,nil,nil,nil,nil
    tickets={}
end
function pantry.poll(world,plane,full,skip,cargo)
    if not available(plane) then pantry.reset();return end
    if not installed then
        local ok,why=pcall(RegisterHook,"/Script/TrashJet.TJCrew:ServerRelease",start,finish)
        if not ok then
            installed="failed"
            print("[APBUTabLite] Meal rack hook unavailable: "..tostring(why).."\n")
            return
        end
        installed=true
        _G.__APBUMealDrop={start,finish}
    elseif installed~=true then return end
    scene,main,twin,restricted,extraRacks=world,addr(plane),full,skip,cargo
end
return pantry
