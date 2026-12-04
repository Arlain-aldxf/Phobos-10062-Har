#include "Body.h"

#include <Ext/UnitType/Body.h>
#include <BuildingClass.h>
#include <HouseClass.h>

// DockAllies - let a harvester consider allied refineries when it picks a dock.
//
// The vanilla dock search (0x4DEE80, one call per building type in Type->Dock) bails out early:
//
//   4DEEA5  call 0x49fae0            ; "does my house own any building of this type?"
//   4DEEAA  test eax, eax
//   4DEEAC  je   0x4DF02F            ; no -> return 0 without searching anything
//
// That early exit means a unit whose Dock list contains no type its own house owns would never
// reach the normal replacement point (0x4DF021). Two hooks therefore:
//
//   Hook A (0x4DF021): engine searched and maybe found its own refinery -> replace with an ally one.
//   Hook B (0x4DEEAC): engine is about to bail out -> do the allied search ourselves and return it.
//
// UnitTypeExt::DockAllies: 0 = vanilla, 1 = own first / allies as fallback, 2 = allies only.

namespace
{
	bool DockListContains(UnitTypeClass* pType, BuildingTypeClass* pCandidate)
	{
		if (!pType || !pCandidate)
			return false;

		for (int i = 0; i < pType->Dock.Count; ++i)
		{
			if (pType->Dock.GetItem(i) == pCandidate)
				return true;
		}

		return false;
	}

	// Nearest allied building whose type is in the unit's Dock list.
	BuildingClass* FindBestAlliedBuilding(UnitClass* pUnit, double& distanceOut)
	{
		distanceOut = 0.0;

		if (!pUnit)
			return nullptr;

		const auto pOwner = pUnit->Owner;

		if (!pOwner)
			return nullptr;

		BuildingClass* pBest = nullptr;

		for (auto const pHouse : HouseClass::Array)
		{
			if (!pHouse || pHouse->Defeated || pHouse == pOwner || !pOwner->IsAlliedWith(pHouse))
				continue;

			for (auto const pBuilding : pHouse->Buildings)
			{
				if (!pBuilding || !pBuilding->IsAlive || pBuilding->InLimbo)
					continue;

				if (!DockListContains(pUnit->Type, pBuilding->Type))
					continue;

				const double distance = pUnit->DistanceFrom(pBuilding);

				if (!pBest || distance < distanceOut)
				{
					pBest = pBuilding;
					distanceOut = distance;
				}
			}
		}

		return pBest;
	}
}

// Hook A: the engine finished its own-house search for one building type.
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

	double distance = 0.0;
	auto const pAlliedBest = FindBestAlliedBuilding(pUnit, distance);

	if (!pAlliedBest)
		return 0;

	pBest = pAlliedBest;

	if (auto const pDistanceOut = reinterpret_cast<int*>(R->EBX()))
		*pDistanceOut = static_cast<int>(distance);

	return 0;
}

// Hook B: the engine found no building of this type under our own house and wants to bail out.
// Returning 0 here is never correct because the branch decision lives in the stolen bytes,
// so every path returns an explicit address.
DEFINE_HOOK(0x4DEEAC, UnitClass_FindDock_FallBackToAlliedRefineries, 0x6)
{
	enum
	{
		ContinueSearch = 0x4DEEB2, // engine result was non-zero: run its normal loop
		ReturnZero = 0x4DF02F,     // give up for this type
		ReturnBuilding = 0x4DF031  // return result already placed in EAX
	};

	// EAX holds "does my house own a building of this type?" - non-zero means no bail-out.
	if (R->EAX() != 0)
		return ContinueSearch;

	GET(FootClass*, pFoot, ESI);
	GET_STACK(BuildingTypeClass*, pSearchType, 0x3C);
	GET_STACK(int*, pDistanceOut, 0x48);

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);

	if (!pUnit || !pSearchType)
		return ReturnZero;

	auto const pTypeExt = UnitTypeExt::TryFetch(pUnit->Type);

	if (!pTypeExt || pTypeExt->DockAllies <= 0)
		return ReturnZero;

	double distance = 0.0;
	auto const pAlliedBest = FindBestAlliedBuilding(pUnit, distance);

	if (!pAlliedBest)
		return ReturnZero;

	if (pDistanceOut)
		*pDistanceOut = static_cast<int>(distance);

	R->EAX(reinterpret_cast<DWORD>(pAlliedBest));

	return ReturnBuilding;
}
