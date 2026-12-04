#include "Body.h"

#include <Ext/UnitType/Body.h>
#include <BuildingClass.h>
#include <HouseClass.h>

// DockAllies - let a harvester consider allied refineries when it picks a dock.
//
// Hooked at the tail of the per-building-type dock search (UnitClass vtable + 0x52C = 0x4DEE80),
// right before the result is loaded into EAX:
//
//   4DF021  mov eax, [esp+0x14]   <- the building the engine picked (our chance to replace it)
//   4DF025  pop ebx               <- EBX still holds the pointer where the distance is reported
//   4DF026  pop edi               <- (resume point; stolen bytes are 6 bytes total, size = 5)
//
// Returning 0 makes Syringe replay the stolen bytes, so writing [esp+0x14] and the distance
// through EBX is enough - no need to fake registers or branch manually.
//
// UnitTypeExt::DockAllies:
//   0 = vanilla, own refineries only
//   1 = own refineries first, allied refineries as a fallback
//   2 = allied refineries only (falls back to the engine's result if no ally has one)
DEFINE_HOOK(0x4DF021, UnitClass_FindDock_IncludeAlliedRefineries, 0x5)
{
	GET(FootClass*, pFoot, ESI);
	GET_STACK(BuildingTypeClass*, pSearchType, 0x40);
	REF_STACK(BuildingClass*, pBest, 0x14);

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);

	if (!pUnit || !pSearchType)
		return 0;

	auto const pTypeExt = UnitTypeExt::TryFetch(pUnit->Type);

	if (!pTypeExt || pTypeExt->DockAllies <= 0)
		return 0;

	// Tier 1: keep the engine's own refinery whenever it found one.
	if (pTypeExt->DockAllies != 2 && pBest)
		return 0;

	const auto pOwner = pUnit->Owner;

	if (!pOwner)
		return 0;

	BuildingClass* pAlliedBest = nullptr;
	double bestDistance = 0.0;

	for (auto const pHouse : HouseClass::Array)
	{
		if (!pHouse || pHouse->Defeated || pHouse == pOwner || !pOwner->IsAlliedWith(pHouse))
			continue;

		for (auto const pBuilding : pHouse->Buildings)
		{
			if (!pBuilding || !pBuilding->IsAlive || pBuilding->InLimbo || pBuilding->Type != pSearchType)
				continue;

			const double distance = pUnit->DistanceFrom(pBuilding);

			if (!pAlliedBest || distance < bestDistance)
			{
				pAlliedBest = pBuilding;
				bestDistance = distance;
			}
		}
	}

	if (!pAlliedBest)
		return 0;

	pBest = pAlliedBest;

	if (auto const pDistanceOut = reinterpret_cast<int*>(R->EBX()))
		*pDistanceOut = static_cast<int>(bestDistance);

	return 0;
}
