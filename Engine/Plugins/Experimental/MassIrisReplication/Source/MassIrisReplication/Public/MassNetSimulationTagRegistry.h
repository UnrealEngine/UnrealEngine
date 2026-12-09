// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#define UE_API MASSIRISREPLICATION_API

class UScriptStruct;

/**
 * Process-wide registry naming FMassTag-derived simulation tags that should be stripped from
 * client-side entities spawned via UMassNetObjectFactory's template path. Removing a tag stops
 * server-managed simulation processors (movement, AI, animation, abilities) from matching the
 * client entity, so their local-write paths don't overwrite replicated state.
 *
 * The MassIrisReplication core module registers FMassCodeDrivenMovementTag in StartupModule so
 * default crowd-entity behaviour is preserved. Downstream gameplay modules add their own tags
 * the same way:
 *
 *     // In MyGameModule::StartupModule:
 *     FMassNetSimulationTagRegistry::Get().Register(FMyServerAuthoritativeTag::StaticStruct());
 *
 * Validates at Register that the type is a child of FMassTag (FMassSparseTag derivatives are
 * accepted via inheritance). Non-tag types are rejected with a Warning and not added.
 *
 * Same shape as FMassNetFragmentSerializerRegistry (see MassNetFragmentSerializer.h).
 */
class FMassNetSimulationTagRegistry
{
public:
	static UE_API FMassNetSimulationTagRegistry& Get();

	/**
	 * Register a simulation tag to be stripped from client-side entities after template
	 * spawning. Logs Warning + no-ops on null arguments or on types that are not FMassTag
	 * descendants. Re-registering an already-registered type is a no-op.
	 */
	UE_API void Register(const UScriptStruct* TagType);

	/** Unregister. Safe to call with an unregistered type (no-op). */
	UE_API void Unregister(const UScriptStruct* TagType);

	/** Read-only view of the registered tags. */
	TConstArrayView<const UScriptStruct*> GetTags() const
	{
		return Tags;
	}

	/**
	 * Monotonic counter bumped on every successful Register/Unregister. Cache keys must gate on
	 * this rather than GetTags().Num(): an Unregister(A)+Register(B) pair leaves Num() unchanged
	 * but changes the tag SET, so a count-based cache would return a stale descriptor.
	 */
	uint32 GetGeneration() const
	{
		return Generation;
	}

	/** True if TagType is currently registered. */
	UE_API bool IsRegistered(const UScriptStruct* TagType) const;

private:
	TArray<const UScriptStruct*> Tags;
	uint32 Generation = 0;
};

#undef UE_API
