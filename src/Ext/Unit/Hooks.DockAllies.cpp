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
// So two hooks:
//   Hook A (0x4DF021): engine searched its own buildings for one type -> maybe replace with an ally.
//   Hook B (0x4DEEAC): engine is about to bail out -> do the allied search ourselves.
//
// IMPORTANT about tier 1: the engine calls this once per building type and then picks the nearest
// among the results. Tier 1 therefore answers a different question: "does my own house have ANY
// usable dock building at all?" - if yes, we stay completely out of the way and the engine's own
// result wins, so vanilla behaviour is preserved exactly.
//
// UnitTypeExt::DockAllies:
//   0 - vanilla, own refineries only (default, zero effect)
//   1 - own first, fall back to allies when the house has no own dock at all
//   2 - allies first, fall back to own when no ally has a dock
//   3 - allies only, never fall back to own (the unit idles when no ally has a dock)
//
// Tiers 1/2 are existence checks ("do I have any dock on that side?"), not distance comparisons
// between candidates - see the note in Hook A.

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

	// Does the unit's own house own any building it could dock at?
	bool HasOwnDockBuilding(UnitClass* pUnit)
	{
		if (!pUnit || !pUnit->Owner)
			return false;

		for (auto const pBuilding : pUnit->Owner->Buildings)
		{
			if (pBuilding && pBuilding->IsAlive && !pBuilding->InLimbo
				&& DockListContains(pUnit->Type, pBuilding->Type))
			{
				return true;
			}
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
	auto const pDistanceOut = reinterpret_cast<int*>(R->EBX());

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);

	if (!pUnit || !pSearchType)
		return 0;

	auto const pTypeExt = UnitTypeExt::TryFetch(pUnit->Type);

	if (!pTypeExt || pTypeExt->DockAllies <= 0)
		return 0;

	const int tier = pTypeExt->DockAllies;

	// Tier 1: own first - stay completely out of the way while the house still has a dock.
	if (tier == 1 && HasOwnDockBuilding(pUnit))
		return 0;

	double distance = 0.0;
	auto const pAlliedBest = FindBestAlliedBuilding(pUnit, distance);

	if (!pAlliedBest)
	{
		// Tier 3 wants allies only: drop the engine's own result, and make the distance the
		// engine already wrote unusable so that it cannot win any comparison.
		// Tiers 1 and 2 keep the engine's result as their fallback.
		if (tier == 3)
		{
			pBest = nullptr;

			if (pDistanceOut)
				*pDistanceOut = INT32_MAX;
		}

		return 0;
	}

	pBest = pAlliedBest;

	// The engine compares the results of different building types by squared 2D distance
	// (0x5F6500 returns dx * dx + dy * dy). TechnoClass::DistanceFrom returns a distance to
	// the building edge, which is much smaller than such a squared value. Writing it here is
	// intentional: it makes an allied result win the cross-type comparison, which is exactly
	// what tiers 2 and 3 ask for. Do not turn this into a squared distance without also
	// rethinking the tier semantics.
	if (pDistanceOut)
		*pDistanceOut = static_cast<int>(distance);

	return 0;
}

// Hook B: the engine is about to give up on this building type (the house owns none of it),
// or tier 3 wants to skip the own-house search entirely.
// Returning 0 is never correct here because the stolen bytes are the branch itself,
// so every path returns an explicit address.
DEFINE_HOOK(0x4DEEAC, UnitClass_FindDock_FallBackToAlliedRefineries, 0x6)
{
	enum
	{
		ContinueSearch = 0x4DEEB2, // own house has this type: run the normal loop
		ReturnZero = 0x4DF02F,     // give up for this type
		ReturnBuilding = 0x4DF031  // return the building already placed in EAX
	};

	GET(FootClass*, pFoot, ESI);
	GET_STACK(BuildingTypeClass*, pSearchType, 0x3C);
	GET_STACK(int*, pDistanceOut, 0x48);

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);
	const bool ownsType = R->EAX() != 0;

	if (!pUnit || !pSearchType)
		return ownsType ? ContinueSearch : ReturnZero;

	auto const pTypeExt = UnitTypeExt::TryFetch(pUnit->Type);

	if (!pTypeExt || pTypeExt->DockAllies <= 0)
		return ownsType ? ContinueSearch : ReturnZero;

	const int tier = pTypeExt->DockAllies;

	// Tiers 1 and 2 leave a building of this type that the house owns to the engine search.
	// Tier 3 wants an allied one even when the house has a building of this type, so the own
	// search is skipped and the allied search below runs instead.
	if (ownsType && tier != 3)
		return ContinueSearch;

	// Tier 1: if our own house has a dock of some other type, its result must win - stay out.
	if (tier == 1 && HasOwnDockBuilding(pUnit))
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
