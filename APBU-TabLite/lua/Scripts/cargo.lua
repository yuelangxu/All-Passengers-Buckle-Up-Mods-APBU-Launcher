-- Reuse native aircraft cargo meshes and their original collision profiles.
-- Called once for each plane, on the game thread.
local cargo = {}
local kinds = { SM_CargoRack = 1, SM_CargoFloorTrack = 2 }

local function unwrap(component)
    local ok, obj = pcall(function() return component:get() end)
    if ok and obj then return obj end
    return component
end

local function extra(plane, template, obj, flipModel)
    local world = plane:GetWorld()
    local cls = StaticFindObject("/Script/Engine.StaticMeshActor")
    -- A late join can receive the initial world pose before the replicated
    -- attachment. Spawn at the intended location on the parked aircraft.
    local loc,rot = plane:K2_GetActorLocation(),plane:K2_GetActorRotation()
    local co,si = math.cos(math.rad(rot.Yaw)),math.sin(math.rad(rot.Yaw))
    local origin = {X=loc.X+obj.x*co-obj.y*si,Y=loc.Y+obj.x*si+obj.y*co,Z=loc.Z+(obj.z or 0)}
    local rotation = {Pitch=obj.pitch or 0,Yaw=rot.Yaw+obj.yaw,Roll=obj.roll or 0}
    local actor = world:SpawnActor(cls,origin,rotation)
    assert(actor and actor:IsValid(), "could not spawn cargo mesh")
    local ok, result = pcall(function()
        local c = actor.StaticMeshComponent
        c:SetMobility(2)
        c:SetStaticMesh(template.StaticMesh)
        assert(c.StaticMesh and c.StaticMesh:IsValid(), "cargo mesh unavailable")
        for n = 0,template:GetNumMaterials()-1 do
            local m = template:GetMaterial(n)
            if m and m:IsValid() then c:SetMaterial(n,m) end
        end
        c:SetCollisionProfileName(template:GetCollisionProfileName(),true)
        actor:K2_AttachToActor(plane,FName("None"),1,1,1,false)
        if obj.flip then flipModel(actor,obj,true) end
        actor.bAlwaysRelevant = true
        actor:SetReplicates(true)
        c:SetIsReplicated(true)
        actor:SetReplicateMovement(true)
        return c
    end)
    if not ok then
        pcall(function() actor:K2_DestroyActor() end)
        error(result)
    end
    return result, actor
end

-- Keep the engine's native cargo identifiers free for the stock fixtures.
-- Each added rack or floor track owns its own independent reservation table.
local scene, registered, problem
local fixtures, jobs, cargoById = {}, {}, {}
local function valid(o) return o and o:IsValid() end
local function active(o)
    if not valid(o) or o:IsActorBeingDestroyed() then return false end
    local w=o:GetWorld()
    return valid(w) and w:GetAddress()==scene
end
local function guard(fn,...)
    local ok,err=pcall(fn,...)
    if not ok and problem~=tostring(err) then
        problem=tostring(err)
        print("[APBU] Freight: "..problem.."\n")
    end
end

-- Timers retain object names and addresses, never raw engine object references.
local function identity(a)
    return {path=assert(a:GetFullName():match("^[^ ]+ (.*)$")),id=a:GetAddress()}
end
local function resolve(ref)
    if not ref then return end
    local a=StaticFindObject(ref.path)
    if active(a) and a:GetAddress()==ref.id then return a end
end
local function loose(item)
    if not active(item) or item.bHidden or item.bSecured or item.Parked~=0
        or item.CargoTie.Cells~=0 or item.ClosetSlot>=0 or valid(item.StowCart)
        or not valid(item.Mesh) or not valid(item.Mesh.StaticMesh) then return false end
    local k=item.Kind
    if k>=20 and k<=24 then return true end
    -- Mission lots can include special consignments outside the ordinary bag range.
    return item.CargoLot>=0
end
local function dot(a,b) return a.X*b.X+a.Y*b.Y+a.Z*b.Z end
local function relative(v,space)
    local d={X=v.X-space.origin.X,Y=v.Y-space.origin.Y,Z=v.Z-space.origin.Z}
    return dot(d,space.x),dot(d,space.y),dot(d,space.z)
end
local function point(t,x,y,z)
    return {
        X=t.origin.X+x*t.x.X+y*t.y.X+z*t.z.X,
        Y=t.origin.Y+x*t.x.Y+y*t.y.Y+z*t.z.Y,
        Z=t.origin.Z+x*t.x.Z+y*t.y.Z+z*t.z.Z
    }
end
local function present(actor,slot)
    if not slot or not active(actor) or actor.bHidden or not actor:GetActorEnableCollision() then return end
    local parent=actor:GetAttachParentActor()
    if not active(parent) or parent:GetAddress()~=slot.plane then return end
    local mesh=actor.StaticMeshComponent
    return valid(mesh) and mesh:IsVisible() and mesh:GetCollisionEnabled()==3 and valid(mesh.StaticMesh)
        and kinds[mesh.StaticMesh:GetFName():ToString()]==slot.kind
end
-- Compare the other mesh's projected bounds with the load, including loose
-- cargo and meals in the same bay. An actor pivot can sit at floor level.
local function overlaps(other,t,x,y,z,size)
    local m=other.Mesh
    if not valid(m) or not valid(m.StaticMesh) or not m:IsVisible() then return false end
    local u,v,w=relative(other:K2_GetActorLocation(),t)
    if math.abs(u-x)>320 or math.abs(v-y)>240 or math.abs(w-z)>280 then return false end
    local a,b,c=other:GetActorForwardVector(),other:GetActorRightVector(),other:GetActorUpVector()
    local bounds=m.StaticMesh:GetBounds()
    local o,r=bounds.Origin,bounds.BoxExtent
    local function near(axis,dist,extent)
        local i,j,k=dot(a,axis),dot(b,axis),dot(c,axis)
        local reach=math.abs(i)*r.X+math.abs(j)*r.Y+math.abs(k)*r.Z
        return math.abs(dist+o.X*i+o.Y*j+o.Z*k)<extent+reach-.35
    end
    return near(t.x,u-x,size.X) and near(t.y,v-y,size.Y) and near(t.z,w-z,size.Z)
end

-- Clients already have this yellow grip. Its local X axis runs along the
-- webbing. Use its built-in finish because material overrides are local.
local grip="/Game/TJ/Meshes/Plane/SM_RampSelectorArm.SM_RampSelectorArm"
local function straps(j,item)
    local asset=StaticFindObject(grip)
    assert(valid(asset),"Yellow strap mesh unavailable")
    local cls=StaticFindObject("/Script/Engine.StaticMeshActor")
    local world=item:GetWorld()
    local function bar(y,z,dy,dz)
        local length=math.sqrt(dy*dy+dz*dz)
        local a=world:SpawnActor(cls,item:K2_GetActorLocation(),item:K2_GetActorRotation())
        assert(valid(a),"Cannot create cargo strap")
        j.parts[#j.parts+1]=identity(a)
        local c=a.StaticMeshComponent
        c:SetMobility(2)
        c:SetStaticMesh(asset)
        c:SetCollisionEnabled(0)
        a:SetActorEnableCollision(false)
        a:K2_AttachToActor(item,FName("None"),1,1,1,false)
        local p=a:GetAttachParentActor()
        assert(active(p) and p:GetAddress()==j.item.id,"Cannot attach cargo strap")
        local width,depth=1.04,.09
        local r=15.3*depth
        a:K2_SetActorRelativeLocation({
            X=j.strapX+5.25*width,Y=y+dy/2+dz/length*r,Z=z+dz/2-dy/length*r
        },false,{},true)
        a:K2_SetActorRelativeRotation({Pitch=math.deg(math.atan(dz,dy)),Yaw=90,Roll=0},false,{},true)
        a:SetActorRelativeScale3D({X=(length+1.5)/11.6,Y=width,Z=depth})
        a.bAlwaysRelevant=true
        a:SetReplicates(true)
        c:SetIsReplicated(true)
        a:SetReplicateMovement(true)
        a:ForceNetUpdate()
    end
    local edge,half=math.max(37,j.half),j.half
    bar(j.strapY-edge,j.bottom,edge-half,j.top-j.bottom)
    bar(j.strapY-half,j.top,half*2,0)
    bar(j.strapY+half,j.top,edge-half,j.bottom-j.top)
end
local function removeParts(parts)
    for _,ref in ipairs(parts) do
        local a=resolve(ref)
        if a then a:K2_DestroyActor() end
    end
end
local function forget(j)
    if cargoById[j.item.id]~=j then return end
    cargoById[j.item.id]=nil
    local f=fixtures[j.fixture.id]
    if f then
        for k=j.first,j.first+j.span-1 do if f.used[k]==j then f.used[k]=nil end end
    end
    removeParts(j.parts)
end
local function attached(item,j)
    local p=item:GetAttachParentActor()
    return active(p) and p:GetAddress()==j.fixture.id
end
local function release(j,item)
    forget(j)
    if not item then return end
    local wasAttached=attached(item,j)
    if wasAttached then item:K2_DetachFromActor(1,1,1) end
    local mesh=item.Mesh
    if valid(mesh) then
        if (wasAttached or j.stopped) and not valid(item.Holder) and loose(item) then mesh:SetSimulatePhysics(true) end
    end
    item:ForceNetUpdate()
end

-- Remove remaining parts when the game retires a mission item or its plane.
local nextSweep=0
local pending={}
-- A joining client can receive the initial scale before it resolves the
-- attachment parent. Once its pawn exists, refresh only the visual pieces.
-- Batch arrivals and spread the work across ticks, leaving cargo untouched.
local viewers, refreshAt, redraw = nil, nil, {}
local function checkViewers(now)
    local seen,joined={},false
    for _,pc in ipairs(FindAllOf("TJPlayerController") or {}) do
        if active(pc) and not pc:IsLocalController() and active(pc.Pawn) then
            local id=pc:GetAddress()
            local name=pc:GetFName():ToString()
            seen[id]=name
            if viewers and viewers[id]~=name then joined=true end
        end
    end
    viewers=seen
    if joined and not refreshAt then refreshAt=now+1.5 end
end
local function refresh(j)
    if not j.ready or cargoById[j.item.id]~=j then return end
    local item=resolve(j.item)
    if not item or valid(item.Holder) or item.bHidden or not attached(item,j) then return end
    local old=j.parts
    j.parts={}
    local ok,err=pcall(straps,j,item)
    if not ok then
        local partial=j.parts
        j.parts=old
        removeParts(partial)
        error(err)
    end
    removeParts(old)
end
local function sweep()
    for _,j in pairs(cargoById) do
        local i=resolve(j.item)
        if not i or not resolve(j.fixture) or valid(i.Holder) or i.bHidden
            or (j.ready and not attached(i,j)) then release(j,i) end
    end
end
local function aim(crew,item)
    local pc=crew.Controller
    if not active(pc) or not valid(pc.PlayerCameraManager) or valid(crew.Seat) then return end
    local eye=pc.PlayerCameraManager:GetCameraLocation()
    local pos=crew:K2_GetActorLocation()
    if (pos.X-eye.X)^2+(pos.Y-eye.Y)^2+(pos.Z-eye.Z)^2>180^2 then return end
    local view=pc:GetControlRotation()
    local pitch,yaw=math.rad(view.Pitch),math.rad(view.Yaw)
    local forward={X=math.cos(pitch)*math.cos(yaw),Y=math.cos(pitch)*math.sin(yaw),Z=math.sin(pitch)}
    local best
    for _,actor in ipairs(FindAllOf("StaticMeshActor") or {}) do
        local slot=valid(actor) and fixtures[actor:GetAddress()]
        if slot and present(actor,slot) then
            local t={actor=actor,origin=actor:K2_GetActorLocation(),kind=slot.kind,
                x=actor:GetActorForwardVector(),y=actor:GetActorRightVector(),z=actor:GetActorUpVector()}
            local x,y,z=relative(eye,t)
            local dx,dy,dz=dot(forward,t.x),dot(forward,t.y),dot(forward,t.z)
            local dist
            if t.kind==1 and y>16 and dy<-.15 then dist=-y/dy
            elseif t.kind==2 and z>20 and dz<-.1 then dist=(16-z)/dz end
            if dist and dist<=220 and (not best or dist<best.distance) then
                local hitX,hitY,hitZ=x+dx*dist,y+dy*dist,z+dz*dist
                if t.kind==1 and math.abs(hitX)<=84 and hitZ>=0 and hitZ<=165 then
                    t.sx,t.sy,t.sz=hitX<0 and -42 or 42,0,hitZ>78 and 93.55 or 13.55
                elseif t.kind==2 and math.abs(hitX)<=130 and math.abs(hitY)<=78 then
                    t.sx,t.sy,t.sz=hitX<-44 and -88 or hitX>44 and 88 or 0,hitY<0 and -40 or 40,8.55
                end
                if t.sx then t.distance=dist;best=t end
            end
        end
    end
    if not best then return end
    local x,y,z=best.sx,best.sy,best.sz
    local bounds=item.Mesh.StaticMesh:GetBounds()
    local size=bounds.BoxExtent
    local half=best.kind==1 and 42 or 44
    if size.X<=0 or size.Y<=0 or size.Z<=0 then return end
    local tolerance=0.5
    if size.Y>40+tolerance or (best.kind==1 and size.Z>39+tolerance) then return end
    local span=math.max(1,math.ceil((size.X-tolerance)/half))
    if span>(best.kind==1 and 2 or 3) then return end
    if span==3 then x=0 elseif span==2 then
        if best.kind==1 then x=0 else x=x<0 and -half or half end
    end
    local center=bounds.Origin
    local aimpoint=point(best,x,y,z+26)
    best.sx=x-center.X;best.sy=y-center.Y;best.sz=z+size.Z-center.Z
    local localIndex=best.kind==1 and (x<0 and 1 or 2)+(z>78 and 2 or 0)
        or (x<-44 and 1 or x>44 and 3 or 2)+(y>0 and 3 or 0)
    local first=(span==1 and localIndex or (best.kind==1 and (z>78 and 3 or 1) or
        (y>0 and 4 or 1)+(span==2 and x>0 and 1 or 0)))
    local ids=fixtures[best.actor:GetAddress()].used
    if (pos.X-aimpoint.X)^2+(pos.Y-aimpoint.Y)^2+(pos.Z-aimpoint.Z)^2>220^2 then return end
    local sys=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
    local clear={R=0,G=0,B=0,A=0}
    if sys:LineTraceSingle(crew,eye,aimpoint,0,true,{crew,item},0,{},false,clear,clear,0) then return end
    for k=first,first+span-1 do
        local owner=ids[k]
        if owner and resolve(owner.item) then return end
    end
    for _,other in ipairs(FindAllOf("TJItem") or {}) do
        if active(other) and other:GetAddress()~=item:GetAddress() and not other.bHidden
            and not valid(other.Holder) and overlaps(other,best,x,y,z+size.Z,size) then return end
    end
    return {item=identity(item),fixture=identity(best.actor),first=first,span=span,
        xyz={X=best.sx,Y=best.sy,Z=best.sz},parts={},
        strapX=center.X+math.min(6,size.X*.30),strapY=center.Y,
        half=math.min(size.Y+.4,39.5),bottom=center.Z-size.Z,top=center.Z+size.Z+.5}
end
local function before(context,power)
    if not scene or not next(fixtures) then return end
    local crew=context:get()
    if not active(crew) or not crew:HasAuthority() then return end
    local key=crew:GetAddress()
    jobs[key]=nil
    local force=power:get()
    if type(force)~="number" or math.abs(force)>.001 then return end
    local item=crew.Held
    if loose(item) then jobs[key]=aim(crew,item) end
end

-- A client must first observe the release. If the two updates coalesce,
-- its native release callback starts physics after the new attachment.
local function secure(j)
    if cargoById[j.item.id]~=j then return end
    local item,actor=resolve(j.item),resolve(j.fixture)
    local f=fixtures[j.fixture.id]
    if not loose(item) or valid(item.Holder) or valid(item:GetAttachParentActor())
        or not present(actor,f) then release(j,item);return end
    local mesh=item.Mesh
    local ok,err=pcall(function()
        if not j.stopped then
            -- Replicate the stationary world pose before the relative attachment.
            -- Otherwise an old attachment can survive a quick grab and drop.
            mesh:SetSimulatePhysics(false)
            j.stopped=true
            local t={origin=actor:K2_GetActorLocation(),x=actor:GetActorForwardVector(),
                y=actor:GetActorRightVector(),z=actor:GetActorUpVector()}
            item:K2_SetActorLocationAndRotation(point(t,j.xyz.X,j.xyz.Y,j.xyz.Z),actor:K2_GetActorRotation(),false,{},true)
            item:ForceNetUpdate()
            j.due=os.clock()+.15
            pending[j]=true
            return
        end
        item:K2_AttachToActor(actor,FName("None"),1,1,1,false)
        assert(attached(item,j),"Cargo attachment failed")
        item:K2_SetActorRelativeLocation(j.xyz,false,{},true)
        item:K2_SetActorRelativeRotation({Pitch=0,Yaw=0,Roll=0},false,{},true)
        item:SetReplicateMovement(true)
        item:ForceNetUpdate()
        straps(j,item)
        j.ready=true
    end)
    if not ok then
        release(j,item)
        if loose(item) and not valid(item.Holder) then mesh:SetSimulatePhysics(true) end
        error(err)
    end
end
local function after(context)
    if not next(jobs) then return end
    local crew=context:get()
    if not active(crew) then return end
    local key=crew:GetAddress()
    local j=jobs[key]
    if not j then return end
    jobs[key]=nil
    local item,actor=resolve(j.item),resolve(j.fixture)
    local f=fixtures[j.fixture.id]
    if valid(crew.Held) or not loose(item) or valid(item.Holder) or not present(actor,f)
        or cargoById[j.item.id] then return end
    local mesh=item.Mesh
    local t={origin=actor:K2_GetActorLocation(),x=actor:GetActorForwardVector(),
        y=actor:GetActorRightVector(),z=actor:GetActorUpVector()}
    local p=point(t,j.xyz.X,j.xyz.Y,j.xyz.Z)
    if mesh:IsSimulatingPhysics(FName("None")) then
        local zero={X=0,Y=0,Z=0}
        mesh:SetPhysicsLinearVelocity(zero,false,FName("None"))
        mesh:SetPhysicsAngularVelocityInDegrees(zero,false,FName("None"))
    end
    item:K2_SetActorLocationAndRotation(p,actor:K2_GetActorRotation(),false,{},true)
    item:SetReplicateMovement(true)
    item:ForceNetUpdate()
    for k=j.first,j.first+j.span-1 do f.used[k]=j end
    cargoById[j.item.id]=j
    j.due=os.clock()+.18
    pending[j]=true
end
-- Only remove the strap once the game has actually accepted the grab.
local function grabbed(context)
    if not next(cargoById) then return end
    local crew=context:get()
    if not active(crew) or not crew:HasAuthority() then return end
    local item=crew.Held
    if not active(item) then return end
    local j=cargoById[item:GetAddress()]
    if j then release(j,item) end
end
local function start(context,power) guard(before,context,power) end
local function finish(context) guard(after,context) end
-- Reuse the edition's game-thread tick. Never call Unreal from a timer thread.
function cargo.tick()
    if not next(pending) and not next(cargoById) then
        if viewers or refreshAt or next(redraw) then
            viewers,refreshAt,redraw,nextSweep=nil,nil,{},0
        end
        return
    end
    local now=os.clock()
    for j in pairs(pending) do
        if now>=j.due then
            guard(secure,j)
            if j.due<=now then pending[j]=nil end
        end
    end
    if now>=nextSweep then
        nextSweep=now+1.2
        guard(sweep)
        if next(cargoById) then guard(checkViewers,now) end
    end
    if refreshAt and now>=refreshAt then
        refreshAt=nil
        for _,j in pairs(cargoById) do
            if j.ready then redraw[j]=true end
        end
    end
    local j=next(redraw)
    if j then
        redraw[j]=nil
        guard(refresh,j)
    end
end
local function picking() end
local function picked(context) guard(grabbed,context) end
local function ownFixtures(plane,actors,plan)
    local world=plane:GetWorld():GetAddress()
    if world~=scene then
        scene,fixtures,jobs,cargoById,pending=world,{},{},{},{}
        viewers,refreshAt,redraw,nextSweep=nil,nil,{},0
    end
    local owner=plane:GetAddress()
    for key,slot in pairs(fixtures) do
        if slot.plane==owner then
            for _,j in pairs(slot.used) do release(j,resolve(j.item)) end
            fixtures[key]=nil
        end
    end
    for i,actor in ipairs(actors) do
        fixtures[actor:GetAddress()]={kind=plan.cargo[i+3].kind,plane=owner,used={}}
    end
    if not registered and #actors>0 then
        _G.__APBUFreight={start,finish,picking,picked}
        RegisterHook("/Script/TrashJet.TJCrew:ServerGrab",picking,picked)
        RegisterHook("/Script/TrashJet.TJCrew:ServerRelease",start,finish)
        registered=true
    end
end

function cargo.apply(plan, plane, log, _, flipModel)
    local comps = plane:K2_GetComponentsByClass(StaticFindObject("/Script/Engine.StaticMeshComponent"))
    local stock, used = {{},{}}, {0,0}
    for i = 1,#comps do
        local c = unwrap(comps[i])
        if c and c:IsValid() and c.StaticMesh and c.StaticMesh:IsValid() then
            local kind = kinds[c.StaticMesh:GetFName():ToString()]
            if kind then table.insert(stock[kind], c) end
        end
    end
    assert(stock[1][1] and stock[2][1],"aircraft has no recognized cargo meshes")
    local spawned,racks = {},{}
    used = {2,1}
    local ok,err = pcall(function()
        for i=4,#plan.cargo do
            local obj = plan.cargo[i]
            local k = obj.kind
            local c,actor = extra(plane,stock[k][1],obj,flipModel)
            spawned[#spawned+1] = actor
            c:K2_SetRelativeLocation({X=obj.x,Y=obj.y,Z=obj.z or 0},false,{},true)
            c:K2_SetRelativeRotation({Pitch=obj.pitch or 0,Yaw=obj.yaw,Roll=obj.roll or 0},false,{},true)
            if k==1 then racks[i]=c end
            actor:ForceNetUpdate()
            used[k] = used[k]+1
        end
    end)
    if not ok then
        for _,actor in ipairs(spawned) do pcall(function() actor:K2_DestroyActor() end) end
        error(err)
    end
    ownFixtures(plane,spawned,plan)
    log(string.format("Cargo layout applied: %d racks, %d floor tracks",used[1],used[2]))
    return racks
end
return cargo
