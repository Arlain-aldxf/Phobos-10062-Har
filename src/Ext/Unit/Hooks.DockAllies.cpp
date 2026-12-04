#include "Body.h"

#include <Ext/UnitType/Body.h>
#include <BuildingClass.h>
#include <HouseClass.h>

#include <cstdio>
#include <fstream>

// DockAllies - let a harvester consider allied refineries when it picks a dock.
// Hooked at the tail of the per-building-type dock search (0x4DEE80), right before
// the engine loads its result:
//   4DF021  mov eax, [esp+0x14]   <- chosen building (we may replace this slot)
//   4DF025  pop ebx               <- EBX still holds the distance out-pointer
// Returning 0 lets Syringe replay the stolen bytes, so writing the slot is enough.
//
// UnitTypeExt::DockAllies: 0 = vanilla, 1 = own first / allies as fallback, 2 = allies only.
//
// NOTE: temporary build with file logging (DockAllies-debug.txt) for the first in-game test.

namespace
{
	int g_Calls = 0;

	void DebugLog(const char* fmt, ...)
	{
		if (g_Calls > 400)
			return;

		char buffer[512];
		va_list args;
		va_start(args, fmt);
		std::vsnprintf(buffer, sizeof(buffer), fmt, args);
		va_end(args);

		std::ofstream file("DockAllies-debug.txt", std::ios::app);
		if (file)
			file << buffer << "\n";
	}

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
}

DEFINE_HOOK(0x4DF021, UnitClass_FindDock_IncludeAlliedRefineries, 0x5)
{
	GET(FootClass*, pFoot, ESI);
	GET_STACK(BuildingTypeClass*, pSearchType, 0x40);
	REF_STACK(BuildingClass*, pBest, 0x14);

	++g_Calls;

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);
	auto const pTypeExt = pUnit ? UnitTypeExt::TryFetch(pUnit->Type) : nullptr;
	const int flag = pTypeExt ? pTypeExt->DockAllies : -1;

	if (!pUnit || !pSearchType || !pTypeExt || flag <= 0)
	{
		if (g_Calls <= 30)
			DebugLog("call=%d unit=%p flag=%d best=%p argType=%p (skip)", g_Calls, pUnit, flag, pBest, pSearchType);

		return 0;
	}

	// Tier 1: keep the engine's own refinery whenever it found one.
	if (flag != 2 && pBest)
	{
		DebugLog("call=%d flag=1 own ref found, keep best=%p", g_Calls, pBest);
		return 0;
	}

	const auto pOwner = pUnit->Owner;
	BuildingClass* pAlliedBest = nullptr;
	double bestDistance = 0.0;
	int allyHouses = 0;
	int allyBuildings = 0;
	int matching = 0;

	if (pOwner)
	{
		for (auto const pHouse : HouseClass::Array)
		{
			if (!pHouse || pHouse->Defeated || pHouse == pOwner || !pOwner->IsAlliedWith(pHouse))
				continue;

			++allyHouses;

			for (auto const pBuilding : pHouse->Buildings)
			{
				if (!pBuilding)
					continue;

				++allyBuildings;

				if (!pBuilding->IsAlive || pBuilding->InLimbo || !DockListContains(pUnit->Type, pBuilding->Type))
					continue;

				++matching;

				const double distance = pUnit->DistanceFrom(pBuilding);

				if (!pAlliedBest || distance < bestDistance)
				{
					pAlliedBest = pBuilding;
					bestDistance = distance;
				}
			}
		}
	}

	DebugLog("call=%d flag=%d best=%p argType=%p allyHouses=%d allyBlds=%d match=%d -> %p",
		g_Calls, flag, pBest, pSearchType, allyHouses, allyBuildings, matching, pAlliedBest);

	if (!pAlliedBest)
		return 0;

	pBest = pAlliedBest;

	if (auto const pDistanceOut = reinterpret_cast<int*>(R->EBX()))
		*pDistanceOut = static_cast<int>(bestDistance);

	return 0;
}
