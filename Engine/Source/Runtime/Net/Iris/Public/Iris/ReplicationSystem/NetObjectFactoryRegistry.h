// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Iris/Core/BitTwiddling.h"

// Define this to increase the maximum amount of NetObjectFactories that can exist
#ifndef UE_IRIS_MAX_NETOBJECT_FACTORIES
	#define UE_IRIS_MAX_NETOBJECT_FACTORIES 16
#endif

namespace UE::Net
{

typedef uint8 FNetObjectFactoryId;
enum { InvalidNetObjectFactoryId = MAX_uint8 };

static_assert((uint32)UE_IRIS_MAX_NETOBJECT_FACTORIES < (uint32)InvalidNetObjectFactoryId, "We currently don't support more then 255 unique factories");

/**
 * How a factory is placed in the table when it is canonicalized at registration lock.
 * Factory ids are serialized in every creation header and routed by index on the receiving
 * side, so the locked table must be identical on server and client. Module load order is not
 * guaranteed to match across targets (a plugin factory can register at GameFeature-mount time),
 * which is why ids are derived from the registered set instead of from registration order.
 */
enum class ENetObjectFactoryOrder : uint8
{
	/**
	 * Placed after all Pinned factories, ordered by case-insensitive lexical name comparison.
	 * Deterministic regardless of module load order. The default for all non-engine factories.
	 */
	NameSorted,

	/**
	 * Keeps registration order, ahead of all NameSorted factories. Reserved for engine-core
	 * factories that register from a single call site before any plugin can register.
	 */
	Pinned,
};

/**
 * Keeps track of Iris NetObjectFactory templates
 * NetObjectFactories must all be registered before any Iris ReplicationSystem is created.
 * Assigned factory ids are provisional until registration is locked by the first Iris
 * NetDriver, which canonicalizes the table (see ENetObjectFactoryOrder); resolve ids by name
 * at point of use, or only cache them while a lock is in effect.
 */
class FNetObjectFactoryRegistry
{
public:

	/** Register a UNetObjectFactory class and associate with a specific name. */
	IRISCORE_API static void RegisterFactory(UClass* FactoryClass, FName FactoryName, ENetObjectFactoryOrder Order = ENetObjectFactoryOrder::NameSorted);

	/** Unregister the UNetObjectFactory class associated with the name */
	IRISCORE_API static void UnregisterFactory(FName FactoryName);

	/** Find the FNetFactoryID that was assigned to name on registration */
	IRISCORE_API static FNetObjectFactoryId GetFactoryIdFromName(FName FactoryName);

	IRISCORE_API static bool IsValidFactoryId(FNetObjectFactoryId Id);

	/**
	 * The engine sets this false after it created an Iris replication system since its now illegal to register new factories.
	 * The unlocked->locked transition canonicalizes the table: holes left by unregistered
	 * factories are compacted and ids are reassigned per ENetObjectFactoryOrder, so the locked
	 * ids are a pure function of the registered factory set. Ids cached before the lock can go
	 * stale across this transition.
	 */
	IRISCORE_API static void SetFactoryRegistrationAllowed(bool bAllowed);

	/** Limit how many factories can be registered */
	static constexpr uint32 MaxFactories = UE_IRIS_MAX_NETOBJECT_FACTORIES;

	/** The amount of bits to serialize FNetFactoryIds with  */
	static consteval uint32 GetMaxBits() { return UE::Net::GetBitsNeeded(MaxFactories-1); }

	struct FFactoryData
	{
		/** Name associated with this factory class */
		FName Name;
		/** FactoryId assigned to this factory */
		FNetObjectFactoryId Id = InvalidNetObjectFactoryId;
		/** Where this factory is placed when the table is canonicalized at registration lock */
		ENetObjectFactoryOrder Order = ENetObjectFactoryOrder::NameSorted;
		/** Class representing a concrete UNetObjectFactory */
		TWeakObjectPtr<UClass> NetFactoryClass;
	};

	/** The registered factories ready to be instantiated by the replication bridge */
	IRISCORE_API static TConstArrayView<FFactoryData> GetRegisteredFactories();

private:

	FNetObjectFactoryRegistry() = delete;
	~FNetObjectFactoryRegistry() = delete;

	/**
	 * Compact unregistered holes and reassign ids so the table is a pure function of the
	 * registered set: Pinned factories first in registration order, then the rest in
	 * case-insensitive lexical name order. Runs on the unlocked->locked transition, before any
	 * bridge reads the table; the table cannot change again until registration reopens.
	 */
	static void CanonicalizeFactoryTable();

	/**
	 * Index of the factory registered under the name, INDEX_NONE when not found. Shared lookup
	 * for GetFactoryIdFromName and UnregisterFactory: a linear walk while registration is open
	 * (the table is in registration order and may contain holes), a pinned-prefix walk plus a
	 * binary search of the name-sorted remainder once the table is locked and canonical.
	 */
	static int32 GetFactoryIndexFromName(FName FactoryName);

private:

	static TArray<FFactoryData, TFixedAllocator<MaxFactories>> NetFactories;
};

} // end namespace UE::Net