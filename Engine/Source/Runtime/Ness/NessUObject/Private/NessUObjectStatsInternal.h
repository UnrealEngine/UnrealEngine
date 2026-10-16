// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include <atomic>

namespace UE::Ness
{

// Load diagnostics for the on-screen message and the roundtrip report. Packages load async, hence the atomics.
struct FUObjectLoadStats
{
	// Packages whose load got a FLoadingHooks, i.e. that carry a Ness payload.
	std::atomic<uint32> NumHookedPackages = 0;
	// Objects, meta types included, whose data was read from a Ness packet.
	std::atomic<uint32> NumLoadedObjects = 0;
	// Objects left to the regular serializer
	std::atomic<uint32> NumSkippedObjects = 0;
	// Property bag descriptions decoded from packets.
	std::atomic<uint32> NumLoadedPropertyBags = 0;
	// Parametric property schemas and property bag structs bound on demand while loading.
	std::atomic<uint32> NumBoundMetaSchemas = 0;
	// UpdateLoadPlans calls, needed once newly bound schemas must be loadable.
	std::atomic<uint32> NumUpdatedLoadPlans = 0;
};

FUObjectLoadStats& GetUObjectLoadStats();

} // namespace UE::Ness
