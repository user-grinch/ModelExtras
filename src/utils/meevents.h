#pragma once
#include <Events.h>
#include <game_sa/CModelInfo.h>
#include <Patch.h>

namespace MEEvents
{
    using namespace plugin;
    // vehicle
    static inline ThiscallEvent<AddressList<0x6C4523, H_CALL>, PRIORITY_AFTER, ArgPickN<CVehicle *, 0>, void(CVehicle *)> heliRenderEvent;
    static inline ThiscallEvent<AddressList<0x6D0E89, H_JUMP>, PRIORITY_BEFORE, ArgPickN<CVehicle *, 0>, void(CVehicle *)> vehRenderEvent;
    // Vehicle PreRender hooks: CAutomobile (0x6AAB8B), CBike (0x6BD3A8), CBoat (0x6F119E), CHeli (0x6C543D), CPlane (0x6C94F6), CTrain (0x6F5573)
    static inline ThiscallEvent<AddressList<0x6AAB8B, H_CALL, 0x6BD3A8, H_CALL, 0x6F119E, H_CALL, 0x6C543D, H_CALL, 0x6C94F6, H_CALL, 0x6F5573, H_CALL>, PRIORITY_AFTER, ArgPickN<CVehicle *, 0>, void(CVehicle *)> vehPreRenderEvent;
    // Pay 'n' Spray respray completion (CGarage::Update -> CVehicle::SetRemap(-1) after writing all 4 color slots)
    static inline ThiscallEvent<AddressList<0x44B184, H_CALL>, PRIORITY_AFTER, ArgPickN<CVehicle *, 0>, void(CVehicle *, int)> vehResprayEvent;
}