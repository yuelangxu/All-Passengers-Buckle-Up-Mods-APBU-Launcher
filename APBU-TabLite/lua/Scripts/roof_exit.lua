-- Called once on the occupied-to-empty edge of a custom roof seat.
-- A stock passenger exit steps sideways beyond the walkable roof strip.
-- Keep a valid exit (including the twin-plane native correction) untouched.
return function(crew, seat, origin, current, co, si, move)
    if current and current.Z >= origin.Z + 375 then
        local dx, dy = current.X - origin.X, current.Y - origin.Y
        local x, y = dx * co + dy * si, dy * co - dx * si
        if x >= -100 and x <= 900 and math.abs(y) <= 40 then return end
    end
    -- Step along the ridge, clear of the seat and away from either end.
    -- Let character movement settle the capsule and retain its velocity.
    local x = seat.relX
    x = math.max(-95, math.min(895, x + (x < 0 and 80 or -80)))
    move(crew, origin.X + x * co, origin.Y + x * si, origin.Z + 398)
end
