// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "CoreTypes.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"

#include <atomic>

class UObject;

namespace UE::Ness
{

// Load diagnostics for the on-screen message and the roundtrip report. Packages load async, hence the atomics.
struct FUObjectLoadStats
{
	// Packages whose load got a FLoadingHooks, i.e. that carry a Ness payload.
	std::atomic<uint32> NumHookedPackages = 0;
	// Exports, meta types included, whose data was read from a Ness packet.
	std::atomic<uint32> NumLoadedExports = 0;
	// Exports with no Ness payload, left to the regular serializer
	std::atomic<uint32> NumSkippedExports = 0;
	// Exports saved as incomplete, they reach unsupported structs and are left to the regular serializer
	std::atomic<uint32> NumIncompleteExports = 0;
	// Property bag descriptions decoded from packets.
	std::atomic<uint32> NumLoadedPropertyBags = 0;
	// Parametric property schemas and property bag structs bound on demand while loading.
	std::atomic<uint32> NumBoundMetaSchemas = 0;
	// UpdateLoadPlans calls, needed once newly bound schemas must be loadable.
	std::atomic<uint32> NumUpdatedLoadPlans = 0;
	// Dropped bindings handed to the drain queue.
	std::atomic<uint32> NumFreedBindings = 0;
	// Freed bindings destroyed at once because no read schemas were mounted.
	std::atomic<uint32> NumImmediateBindingFrees = 0;
	// Freed bindings parked because live load plans could still reference them.
	std::atomic<uint32> NumParkedBindings = 0;
	// Parked bindings destroyed once no read schemas were mounted.
	std::atomic<uint32> NumDrainedBindings = 0;
	std::atomic<uint32> PeakParkedBindings = 0;
};

FUObjectLoadStats& GetUObjectLoadStats();

// Optional report for SaveUObjectPacket
struct FUObjectPacketReport
{
	void AddPropertyLessSkip(FBindId Class);
	void AddIncomplete(const TSet<FBindId>& UnsupportedStructs, const UObject* Object);
	void Print() const;

	// Distinct unsupported struct bind id -> number of incomplete objects that reached it.
	TMap<FBindId, int32>				UnsupportedStructObjectCounts;
	// Distinct unsupported struct bind id -> path of one example object that reached it.
	TMap<FBindId, FString>				UnsupportedStructExampleOwners;
	// Distinct unbound property-less class bind id -> number of objects skipped because the class has no schema.
	TMap<FBindId, int32>				PropertyLessClassObjectCounts;
	// Total number of objects saved as incomplete because they reach an unsupported struct binding.
	int32								NumIncompleteObjects = 0;
	// Total number of objects skipped during save because their property-less class is unbound.
	int32								NumPropertyLessObjects = 0;
};

} // namespace UE::Ness
