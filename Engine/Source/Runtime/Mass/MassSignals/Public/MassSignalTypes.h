// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"
#include "Mass/EntityManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMassSignals, Log, All)

/**
 * MassSignalNameLookup stores list of Signal names for each entity. The names are stored per entity as a bitmask,
 * you can allocate new name using GetOrAddSignalName(). This limits the names to 64.
 */
struct FMassSignalNameLookup
{
	/** Max number of names each entity can contain */
	static constexpr int32 MaxSignalNames = 64;
	static_assert(MaxSignalNames <= 64, "Signal flags are stored in a uint64, one bit per signal name.");

	/** 
	 * Retrieve if it is already registered or adds new signal to the lookup and return the bitflag for that Signal
	 * @SignalName is the name of the signal to retrieve or add to the lookup.
	 * @return bitflag describing the name, or 0 if max names is reached. 
	 */
	MASSSIGNALS_API uint64 GetOrAddSignalName(const FName SignalName);

	/**
	 * Adds specified Signal name bitflag to an entity 
	 * @param Entity is the entity where the signal has been raised
	 * @param SignalFlag is the actual bitflag describing the signal
	 */
	MASSSIGNALS_API void AddSignalToEntity(const FMassEntityHandle Entity, const uint64 SignalFlag);

	/** 
	 * Retrieve for a specific entity the raised signal this frame
	 * @return Array of signal names raised for this entity 
	 */
	MASSSIGNALS_API void GetSignalsForEntity(const FMassEntityHandle Entity, TArray<FName>& OutSignals) const;

	/**
	 * The bitflag of a signal name registered in this lookup, without registering it.
	 * @return the bitflag, or 0 when the name is not registered.
	 */
	MASSSIGNALS_API uint64 FindSignalFlag(FName SignalName) const;

	/**
	 * The signals raised for an entity as a bitmask of the flags GetOrAddSignalName and FindSignalFlag return.
	 * Cheaper than GetSignalsForEntity for a caller that only tests which signals are present.
	 * @return the bitmask, or 0 when the entity raised no signal.
	 */
	MASSSIGNALS_API uint64 GetSignalFlagsForEntity(FMassEntityHandle Entity) const;

	/**
	 * The bitmask of every signal name registered in this lookup.
	 * A caller whose signals of interest cover the whole mask knows every entity of the lookup raised only such signals, without a lookup per entity.
	 * @return the bitmask, or 0 when no name is registered.
	 */
	MASSSIGNALS_API uint64 GetRegisteredSignalFlags() const;

	/** Empties the name lookup and entity signals */
	MASSSIGNALS_API void Reset();

protected:
	/** Array of Signal names */
	TArray<FName> SignalNames;

	/** Map from entity id to name bitmask */
	TMap<FMassEntityHandle, uint64> EntitySignals;
};
