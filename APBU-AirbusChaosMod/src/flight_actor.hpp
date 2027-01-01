#pragma once
// Shared build-27809580 flight data adapter.
void ReadFlightFromActor(void* plane, apbu::FlightState& st) {
    if (!plane) return;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(plane);
        uint8_t* F = base + kOff_Plane_Flight;
        std::memcpy(&st.X,            F + 0x00, 4);
        std::memcpy(&st.Y,            F + 0x04, 4);
        std::memcpy(&st.Alt,          F + 0x08, 4);
        std::memcpy(&st.Heading,      F + 0x0c, 4);
        std::memcpy(&st.APHeading,    F + 0x10, 4);
        std::memcpy(&st.APAltitude,   F + 0x14, 4);
        std::memcpy(&st.Pitch,        F + 0x18, 4);
        std::memcpy(&st.Roll,         F + 0x1c, 4);
        std::memcpy(&st.Speed,        F + 0x20, 4);
        std::memcpy(&st.VS,           F + 0x24, 4);
        std::memcpy(&st.Throttle,     F + 0x28, 4);
        std::memcpy(&st.Fuel,         F + 0x2c, 4);
        std::memcpy(&st.Hull,         F + 0x30, 4);
        std::memcpy(&st.Turb,         F + 0x34, 4);
        std::memcpy(&st.GLoad,        F + 0x38, 4);
        std::memcpy(&st.GFeel,        F + 0x3c, 4);
        std::memcpy(&st.IceL,         F + 0x40, 4);
        std::memcpy(&st.IceR,         F + 0x44, 4);
        std::memcpy(&st.YokeX,        F + 0x48, 4);
        std::memcpy(&st.YokeY,        F + 0x4c, 4);
        std::memcpy(&st.DestX,        F + 0x50, 4);
        st.Weather = F[0x54];
        std::memcpy(&st.WeatherPower, F + 0x58, 4);
        uint8_t f0 = base[kOff_Plane_Flags0];
        uint8_t f1 = base[kOff_Plane_Flags1];
        st.bAirborne = (f0 & 0x01) != 0;
        st.bGear     = (f0 & 0x02) != 0;
        st.bFlaps    = (f0 & 0x04) != 0;
        st.bAP       = (f0 & 0x08) != 0;
        st.bBelt     = (f0 & 0x10) != 0;
        st.bPower    = (f0 & 0x20) != 0;
        st.bEng0     = (f0 & 0x40) != 0;
        st.bEng1     = (f0 & 0x80) != 0;
        st.bStall    = (f1 & 0x01) != 0;
        st.bCrashed  = (f1 & 0x02) != 0;
        st.bLanded   = (f1 & 0x04) != 0;
        st.bDoorOpen = (f1 & 0x10) != 0;
        st.bDitched  = (f1 & 0x20) != 0;
        st.bBoost       = (f1 & 0x40) != 0;
        st.bVanillaGpws = (f1 & 0x80) != 0;
        st.bGpws        = st.bVanillaGpws;
        float terrAlt = 0.0f;
        std::memcpy(&terrAlt, base + kOff_Plane_TerrainAlt, 4);
        if (std::isfinite(terrAlt)) st.terrainAltM = terrAlt;
        if (st.ridgeAlt <= 0.0f) {
            float rx = 0.0f, ra = 0.0f;
            std::memcpy(&rx, base + kOff_Plane_RidgeX, 4);
            std::memcpy(&ra, base + kOff_Plane_RidgeAlt, 4);
            if (std::isfinite(rx) && std::isfinite(ra) && ra > 0.0f) {
                st.ridgeX = rx;
                st.ridgeAlt = ra;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void WriteFlightToActor(void* plane, const apbu::FlightState& st) {
    if (!plane) return;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(plane);
        auto writeStruct = [&](uint8_t* dst) {
            std::memcpy(dst + 0x00, &st.X,        4);
            std::memcpy(dst + 0x04, &st.Y,        4);
            std::memcpy(dst + 0x08, &st.Alt,      4);
            std::memcpy(dst + 0x0c, &st.Heading,  4);
            std::memcpy(dst + 0x10, &st.APHeading,4);
            std::memcpy(dst + 0x14, &st.APAltitude,4);
            std::memcpy(dst + 0x18, &st.Pitch,    4);
            std::memcpy(dst + 0x1c, &st.Roll,     4);
            std::memcpy(dst + 0x20, &st.Speed,    4);
            std::memcpy(dst + 0x24, &st.VS,       4);
            std::memcpy(dst + 0x28, &st.Throttle, 4);
            std::memcpy(dst + 0x2c, &st.Fuel,     4);
            std::memcpy(dst + 0x30, &st.Hull,     4);
            std::memcpy(dst + 0x34, &st.Turb,     4);
            std::memcpy(dst + 0x38, &st.GLoad,    4);
            std::memcpy(dst + 0x3c, &st.GFeel,    4);
            std::memcpy(dst + 0x40, &st.IceL,     4);
            std::memcpy(dst + 0x44, &st.IceR,     4);
            std::memcpy(dst + 0x48, &st.YokeX,    4);
            std::memcpy(dst + 0x4c, &st.YokeY,    4);
            std::memcpy(dst + 0x50, &st.DestX,    4);
            dst[0x54] = st.Weather;
            std::memcpy(dst + 0x58, &st.WeatherPower, 4);
        };
        // Write to BOTH authoritative FTJFlight (+0x2cc) AND visual/HUD/OutsideWorld copy (+0x3f8)
        // so ATJOutsideWorld::Tick and DrawHUD observe BET state on the exact same frame (zero 1-frame jitter!).
        writeStruct(base + kOff_Plane_Flight);
        writeStruct(base + kOff_Plane_VisualFlight);
        std::memcpy(base + kOff_Plane_PrevVS, &st.VS, 4);
        uint8_t f0 = base[kOff_Plane_Flags0];
        uint8_t f1 = base[kOff_Plane_Flags1];
        f0 = st.bAirborne ? (f0 | 0x01) : (f0 & ~0x01);
        f0 = st.bAP       ? (f0 | 0x08) : (f0 & ~0x08); // sync AP bit so cockpit AUTO light reflects alarm auto-disconnect!
        f1 = st.bStall    ? (f1 | 0x01) : (f1 & ~0x01);
        f1 = st.bCrashed  ? (f1 | 0x02) : (f1 & ~0x02);
        f1 = st.bLanded   ? (f1 | 0x04) : (f1 & ~0x04);
        f1 = apbu::SetDoorOpenFlagBit(f1, st.bDoorOpen);
        f1 = st.bBoost    ? (f1 | 0x40) : (f1 & ~0x40);
        // Keep authoritative Flags1 (+0x331) bit 0x80 pure vanilla so bVanillaGpws never self-latches;
        // mirror combined mod+vanilla GPWS onto VisualFlags1 (+0x45d) for HUD/cockpit display!
        uint8_t vf1 = st.bGpws ? (f1 | 0x80) : (f1 & ~0x80);
        base[kOff_Plane_Flags0]       = f0;
        base[kOff_Plane_Flags1]       = f1;
        base[kOff_Plane_VisualFlags0] = f0;
        base[kOff_Plane_VisualFlags1] = vf1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

