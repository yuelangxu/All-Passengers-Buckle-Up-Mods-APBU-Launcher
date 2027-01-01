-- Host-only recovery, invoked on the game thread. State belongs to a controller, not a seat
-- or player name. Rebuild the live controller/crew index before each pass.
return function(valid, address, location, log)
    local cache, worldId, airborne, settling = {}, 0, {}, 0
    local function playable(c)
        return valid(c) and valid(c.RootComponent) and valid(c.CharacterMovement)
            and not c:IsActorBeingDestroyed()
    end
    local function reset()
        cache, worldId, airborne, settling = {}, 0, {}, 0
    end
    local function same(a,b)
        return valid(a) and valid(b) and address(a) == address(b)
    end
    local function spectator(pc,ps)
        return ps.bIsSpectator or ps.bOnlySpectator or pc.StateName:ToString() == "Spectating"
    end
    local function inside(cl,p)
        if not cl then return false, false end
        local dx,dy,z=cl.X-p.x,cl.Y-p.y,cl.Z-p.z
        local x,y=dx*p.co+dy*p.si,dy*p.co-dx*p.si
        local cabin=x>=-1510 and x<=1310 and math.abs(y)<=221 and z>=-39 and z<=267
        local body=x>=-1800 and x<=1650 and math.abs(y)<=263 and z>=-65 and z<=500
        local wing=math.abs(x)<=625 and math.abs(y)<=1310 and z>=-65 and z<=350
        return cabin,body or wing
    end
    -- Stock remote characters ignore motion of runtime-created floor boxes.
    -- Use the plane actor's replicated relative transform, preserving walking
    -- and turning. Never move an apron pawn with the world or steal a seat.
    local function ride(c,p,r)
        local parent=c:GetAttachParentActor()
        if p and same(parent,p.actor) then return end
        if valid(parent) and address(parent)==r.carrier and address(c)==r.rider then
            c:K2_DetachFromActor(1,1,1)
            c:ForceNetUpdate()
            parent=c:GetAttachParentActor()
        end
        r.carrier,r.rider=nil,nil
        if p and not valid(parent) and not valid(c.ClimbLadder) and not c.bRagdoll then
            if c:K2_AttachToActor(p.actor,FName("None"),1,1,1,false) then
                r.carrier,r.rider=address(p.actor),address(c)
                c:ForceNetUpdate()
            end
        end
    end
    -- Coordinates use the aircraft frame, including the second aircraft.
    -- The ladder starts on the wing at (-115,251,71) and bends in over the roof.
    local function atLadder(pos,p)
        if not pos then return false end
        local dx,dy=pos.X-p.x,pos.Y-p.y
        local x,y,z=dx*p.co+dy*p.si,dy*p.co-dx*p.si,pos.Z-p.z
        return math.abs(x+115)<=88 and y>=-52 and y<=357 and z>=20 and z<=490
            and (y>=194 or z>=268)
    end
    local function retainFooting(c,climbing)
        c.bLost=false
        c:OnRep_Lost()
        c:SetActorHiddenInGame(false)
        c:SetActorEnableCollision(true)
        local mc=c.CharacterMovement
        if valid(mc) and (climbing or mc.MovementMode==0) then
            mc:SetMovementMode(climbing and 5 or 1,0)
        end
        c:ForceNetUpdate()
    end
    local function restore(c,p,attempt)
        -- OnRep_Lost reverses the game's hidden, collision and disabled-movement changes.
        -- A lone bLost=false leaves the host unable to walk.
        if valid(c.Seat) then
            local seat=c.Seat
            if same(seat.Occupant,c) then seat.Occupant=nil; seat:ForceNetUpdate() end
            c.Seat=nil
            c:OnRep_Seat()
        end
        if valid(c.ClimbLadder) then c:ServerClimbOff(0) end
        if c.bRagdoll then c.bRagdoll=false; c:OnRep_Ragdoll() end
        c.bLost=false
        c:OnRep_Lost()
        c:SetActorHiddenInGame(false)
        c:SetActorEnableCollision(true)
        local mc=c.CharacterMovement
        if valid(mc) then
            mc:StopMovementImmediately()
            mc:SetMovementMode(1,0)
        end
        local x=({0,105,-105,210,-210,315,-315,420,-420,525,-525,630,-630})[1+((attempt+p.slot)%13)]
        p.slot=p.slot+1
        local to={X=p.x+p.co*x,Y=p.y+p.si*x,Z=p.z+69}
        c:K2_SetActorLocation(to,false,{},true)
        c:ForceNetUpdate()
        local here=location(c)
        return here and math.abs(here.X-to.X)<30 and math.abs(here.Y-to.Y)<30 and math.abs(here.Z-to.Z)<45
    end
    local function recover(pc,gm,live,planes,homes,seatPlane,drop)
        local ps=pc.PlayerState
        if not valid(ps) or ps.bIsInactive or ps.bIsABot or not pc:HasAuthority() then return end
        local key=address(pc)
        local r=cache[key]
        if not r or r.ps~=address(ps) then
            r={ps=address(ps),tries=0,missing=0}
            cache[key]=r
        end
        r.seen=true
        local c=live[address(pc.Pawn)]
        local spec=spectator(pc,ps)
        local lost=c and c.bLost
        local loc=c and location(c)
        local seated=c and valid(c.Seat)
        if seated and not spec and not lost and not seatPlane(c.Seat) then
            if r.carrier then ride(c,nil,r) end
            homes[address(c)]=nil
            r.home,r.onboard,r.pending,r.detachedAt=nil,false,false,nil
            return
        end
        local home=c and homes[address(c)] or r.home
        local climbing=c and valid(c.ClimbLadder)
        local nearest,best,contact,boarded,departure,departDistance,ladder
        for i,p in pairs(planes) do
            local cabin,on=inside(loc,p)
            if c and not seated and not spec and atLadder(loc,p) then ladder=i end
            local d=loc and ((loc.X-p.x)^2+(loc.Y-p.y)^2+(loc.Z-p.z)^2) or 0
            if not best or d<best or (d==best and i<nearest) then nearest,best=i,d end
            if p.air and (p.departing or not r.initialized) and (not departDistance or d<departDistance or (d==departDistance and i<departure)) then
                departure,departDistance=i,d
            end
            if not lost and not spec and not r.pending then
                if cabin and (not boarded or i==home) then boarded=i end
                if on then contact=true end
            end
        end
        -- Never cancel a climb or teleport a healthy pawn on the landing.
        -- If a transient lost flag disabled movement here, restore it in place.
        if ladder and same(c.Controller,pc) then
            r.home,r.crew,r.onboard,r.initialized=ladder,address(c),true,true
            homes[r.crew]=ladder
            r.pending,r.tries,r.missing=false,0,0
            r.detachedAt,r.ladderUntil=nil,os.clock()+1.25
            if lost then retainFooting(c,climbing) end
            return
        end
        if seated and not spec and not lost then
            local idx=seatPlane(c.Seat)
            home=idx or boarded or home or nearest
            r.onboard=idx~=nil or boarded~=nil
        elseif boarded then
            home=boarded
            r.onboard=true
        end
        -- A player on the apron has no aircraft. Never assign them to a parked plane just
        -- because its origin is closer than the departing one. Keep genuine passengers with it.
        local boardNow=departure and not seated and not boarded and not contact and not r.pending
            and (not r.onboard or not planes[home] or not planes[home].air)
        if climbing then boardNow=false end
        if boardNow then home=departure end
        r.initialized=true
        if not home then home=nearest end
        if home and planes[home] then r.home=home end
        local idx=planes[home] and home or nearest
        local target=planes[idx]
        if not target then return end
        if c then
            r.crew=address(c)
            homes[r.crew]=home
            r.missing=0
        else
            r.missing=r.missing+1
            if valid(pc.Pawn) and not spec and not same(pc.Pawn,pc.SpectatorPawn) and not pc.Pawn:IsA(StaticFindObject("/Script/TrashJet.TJCrew")) then return end
            if not spec and r.missing < (r.crew and 2 or 7) then return end
        end
        if c and (planes[2] or r.carrier) then
            local carrier
            if not lost and not spec and not valid(c.ClimbLadder)
                and (seated or target.air or target.moving) then
                if seated then
                    if seatPlane(c.Seat) then carrier=target end
                elseif inside(loc,target) then carrier=target end
            end
            ride(c,carrier,r)
        end
        local below=loc and (loc.Z<target.z-(target.air and drop or math.max(225,drop)))
        -- A missed contact sample during a jump is not a fall. A real drop
        -- below the recovery level still bypasses the grace period.
        local detached=c and not seated and not climbing and target.air and
            not contact and (r.onboard or #planes==1)
        local now=os.clock()
        r.detachedAt=detached and (r.detachedAt or now) or nil
        local fallen=c and not seated and not climbing and
            (((target.air or r.onboard) and below) or
             (detached and now-r.detachedAt>=0.65 and now>=(r.ladderUntil or 0)))
        if r.pending and c and not lost and not spec and (boarded or inside(loc,target) or seated)
           and same(pc.Pawn,c) and same(c.Controller,pc) and c:GetActorEnableCollision()
           and not c.bHidden and pc.StateName:ToString()=="Playing" and not pc:IsMoveInputIgnored() and (seated or (valid(c.CharacterMovement) and c.CharacterMovement.MovementMode~=0)) then
            r.pending=false
            log(string.format("RECOVERY verified controller=%x crew=%x plane=%d attempts=%d reason=%s",key,r.crew,idx,r.tries,r.reason))
            r.tries=0
            return
        end
        if seated and not lost and not spec then return end
        if not (boardNow or spec or lost or fallen or not c or r.pending) then
            if not target.air and not contact then r.onboard=false end
            return
        end
        if not r.pending then
            r.reason=spec and "spectator" or (lost and "lost" or (not c and "no-pawn" or (boardNow and "takeoff" or "fall")))
            r.pending=true
        end
        r.tries=r.tries+1
        if r.tries>4 and r.tries%5~=0 then return end
        if spec then
            ps.bOnlySpectator=false
            ps.bIsSpectator=false
            ps:ForceNetUpdate()
        end
        local changed=false
        if not c then
            local old=live[r.crew]
            if old and (old:GetActorEnableCollision() or old.bLost) and not valid(old.Controller) and (not valid(old.PlayerState) or same(old.PlayerState,ps)) then
                pc:Possess(old)
            else
                if valid(pc.Pawn) then pc:UnPossess() end
                gm:RestartPlayer(pc)
                log("RECOVERY RestartPlayer controller="..key.." pawn="..address(pc.Pawn))
            end
            c=pc.Pawn
            if not valid(c) or not c:IsA(StaticFindObject("/Script/TrashJet.TJCrew")) or not playable(c) then
                if r.tries==1 or r.tries%25==0 then log("RECOVERY waiting for playable pawn controller="..key) end
                return
            end
            changed=true
        end
        r.home,r.crew,r.onboard=idx,address(c),true
        homes[r.crew]=idx
        local moved=restore(c,target,r.tries-1)

        -- A destroyed actor can stay in UE4SS searches until GC, even with a valid pointer.
        -- Do not keep possessing a pawn stripped of its collision and world transform.
        if not moved and not c:GetActorEnableCollision() and r.tries>=2 then
            pc:UnPossess()
            r.crew=nil
            r.missing=7
            log("RECOVERY discarded nonfunctional pawn controller="..key)
            return
        end
        if planes[2] and moved and not pc:IsLocalController() and not changed and not spec and (r.tries==1 or r.tries==5) then
            -- Re-acknowledge possession once on a remote rescue. Otherwise
            -- queued pre-fall movement can overwrite both sides of a warp.
            pc:UnPossess()
            pc:Possess(c)
            changed=true
        end
        if spec or changed or lost or r.tries>1 then
            if pc.StateName:ToString()=="Spectating" then
                pc:UnPossess()
                pc:Possess(c)
            end
            pc:ResetIgnoreInputFlags()
            pc:SetViewTargetWithBlend(c,0.0,0,0.0,false)
            pc:ClientRestart(c)
        end
        -- The autonomous client may send its old apron position back after
        -- possession. Move the owner too, after the pawn and view have been restored.
        if not pc:IsLocalController() then
            local here=location(c)
            local rot=pc:GetControlRotation()
            local ok,err=pcall(function() pc:ClientSetLocation(here,rot) end)
            if not ok then log("RPC error "..tostring(err)) end
        end
        if moved and planes[2] and target.moving then ride(c,target,r) end
        if r.tries==1 or r.tries%25==0 then
            log(string.format("RECOVERY return controller=%x crew=%x plane=%d reason=%s moved=%s attempt=%d",key,r.crew,idx,r.reason,tostring(moved),r.tries))
        end
    end
    local function tick(pcs,crews,actors,telemetry,homes,seatPlane,drop)
        local gm=FindFirstOf("TJGameMode")
        if not valid(gm) or not gm:HasAuthority() then reset(); return end
        local w=gm:GetWorld()
        if not valid(w) then return end
        if address(w)~=worldId then reset(); worldId=address(w) end
        local planes,live={},{}
        local moving=false
        for i,slot in ipairs(actors) do
            local a=slot.actor
            local t=telemetry[i] or {}
            if valid(a) and same(w,a:GetWorld()) and not a.F.bCrashed then
                local p=location(a)
                if p then
                    local yaw=math.rad(a:K2_GetActorRotation().Yaw)
                    -- Read the live flight struct. Full's slower IPC snapshot can be four ticks old.
                    local air=a.F.bAirborne and not a.F.bLanded
                    planes[i]={actor=a,x=p.X,y=p.Y,z=p.Z,co=math.cos(yaw),si=math.sin(yaw),
                        air=air,departing=air and not airborne[i],slot=0}
                    moving=moving or air or math.abs(a.F.Speed)>0.1 or math.abs(a.F.Throttle)>0.01
                    airborne[i]=air
                end
            end
        end
        if not next(planes) then return end
        -- Release walking characters at a standstill. Allow the final
        -- transform and the stop to reach clients before releasing them.
        if moving then settling=4 elseif settling>0 then settling=settling-1 end
        for _,p in pairs(planes) do p.moving=moving or settling>0 end
        for _,c in ipairs(crews) do
            if playable(c) and same(w,c:GetWorld()) then live[address(c)]=c end
        end
        for _,r in pairs(cache) do r.seen=false end
        for _,pc in ipairs(pcs) do
            if valid(pc) and same(w,pc:GetWorld()) then
                local ok,err=pcall(recover,pc,gm,live,planes,homes,seatPlane,drop)
                if not ok then log("RECOVERY error "..tostring(err)) end
            end
        end
        for k,r in pairs(cache) do if not r.seen then cache[k]=nil end end
    end
    return {tick=tick,reset=reset}
end
