#include "Body.h"

#include <Ext/UnitType/Body.h>
#include <BuildingClass.h>
#include <HouseClass.h>

#include <cstdarg>
#include <cstdio>
#include <fstream>

// DockAllies - let a harvester consider allied refineries when it picks a dock.
//
// Debug build: writes an ABSOLUTE path log so we can always find it.
//   D:\DockAllies-debug.txt
//
// Probe 1: 0x4DF040 (TryNearestDockBuilding) entry - tells us whether the engine
//          even starts the "return to refinery" dock search.
// Probe 2: 0x4DF021 (end of FindCloserDockBuilding 0x4DEE80) - the actual replacement.
//
// UnitTypeExt::DockAllies: 0 = vanilla, 1 = own first / allies as fallback, 2 = allies only.

namespace
{
	int g_Calls040 = 0;
	int g_Calls021 = 0;

	void DebugLog(const char* fmt, ...)
	{
		char buffer[512];
		va_list args;
		va_start(args, fmt);
		std::vsnprintf(buffer, sizeof(buffer), fmt, args);
		va_end(args);

		std::ofstream file("D:\\DockAllies-debug.txt", std::ios::app);
		if (file)
			file << buffer << "\n";
	}

	// Proof that our code actually runs at DLL load (before any hook fires).
	struct LoadMarker
	{
		LoadMarker() { DebugLog("=== DockAllies build loaded ==="); }
	};

	LoadMarker g_LoadMarker;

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

// Probe 1: does the engine start the dock search at all?
DEFINE_HOOK(0x4DF040, UnitClass_TryNearestDockBuilding_Probe, 0x6)
{
	if (g_Calls040 < 200)
	{
		GET(FootClass*, pThis, ECX);
		GET_STACK(TypeList<BuildingTypeClass*>*, pList, 0x4);

		++g_Calls040;

		auto const pUnit = abstract_cast<UnitClass*>(pThis);
		auto const pTypeExt = pUnit ? UnitTypeExt::TryFetch(pUnit->Type) : nullptr;

		DebugLog("040 call=%d unit=%p type=%s flag=%d dockTypes=%d",
			g_Calls040, pUnit, pUnit ? pUnit->Type->ID : "?", pTypeExt ? pTypeExt->DockAllies : -1,
			pList ? pList->Count : -1);
	}

	return 0;
}

// Probe 2: replace the chosen building with an allied one.
DEFINE_HOOK(0x4DF021, UnitClass_FindDock_IncludeAlliedRefineries, 0x5)
{
	GET(FootClass*, pFoot, ESI);
	GET_STACK(BuildingTypeClass*, pSearchType, 0x40);
	REF_STACK(BuildingClass*, pBest, 0x14);

	++g_Calls021;

	auto const pUnit = abstract_cast<UnitClass*>(pFoot);
	auto const pTypeExt = pUnit ? UnitTypeExt::TryFetch(pUnit->Type) : nullptr;
	const int flag = pTypeExt ? pTypeExt->DockAllies : -1;

	if (!pUnit || !pSearchType || !pTypeExt || flag <= 0)
	{
		if (g_Calls021 <= 40)
			DebugLog("021 call=%d unit=%p flag=%d best=%p argType=%p (skip)", g_Calls021, pUnit, flag, pBest, pSearchType);

		return 0;
	}

	// Tier 1: keep the engine's own refinery whenever it found one.
	if (flag != 2 && pBest)
	{
		DebugLog("021 call=%d flag=1 own ref found, keep best=%p", g_Calls021, pBest);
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

	DebugLog("021 call=%d flag=%d best=%p argType=%p allyHouses=%d allyBlds=%d match=%d -> %p",
		g_Calls021, flag, pBest, pSearchType, allyHouses, allyBuildings, matching, pAlliedBest);

	if (!pAlliedBest)
		return 0;

	pBest = pAlliedBest;

	if (auto const pDistanceOut = reinterpret_cast<int*>(R->EBX()))
		*pDistanceOut = static_cast<int>(bestDistance);

	return 0;
}
