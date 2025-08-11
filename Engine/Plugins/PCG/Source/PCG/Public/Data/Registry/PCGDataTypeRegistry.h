// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"

#include "Data/Registry/PCGDataTypeIdentifier.h"
#include "StructUtils/InstancedStruct.h"

class FPCGDataTypeRegistry;
// Friend for tests
class FPCGDataTypeRegistryTestBase;
class FPCGHierarchyTest;
class FPCGModule;

namespace PCGDataTypeHierarchy
{
	struct FTree;
}

enum class EPCGDataTypeCompatibilityResult
{
	// Types are not compatible, they can't be connected together.
	NotCompatible = 0,

	// Types are fully compatible, they can be connected as-is.
	Compatible = 1,

	// Types are compatible, but requires a filter to be added for the connection.
	RequireFilter = 2,

	// Types are compatible, but require conversion nodes to be added for the connection.
	RequireConversion = 3,

	// Error if the identifier is not found
	UnknownType = 4
};

namespace PCGDataTypeCompatibilityResult
{
	inline bool IsValid(const EPCGDataTypeCompatibilityResult Result)
	{
		return Result != EPCGDataTypeCompatibilityResult::NotCompatible && Result != EPCGDataTypeCompatibilityResult::UnknownType;
	}
}

/**
 * Registry to hold PCG data types and the hierarchy.
 */
class FPCGDataTypeRegistry
{
public:
	// Moveable but not copyable
	FPCGDataTypeRegistry();
	FPCGDataTypeRegistry(const FPCGDataTypeRegistry&) = delete;
	FPCGDataTypeRegistry(FPCGDataTypeRegistry&&) = default;
	FPCGDataTypeRegistry& operator=(const FPCGDataTypeRegistry&) = delete;
	FPCGDataTypeRegistry& operator=(FPCGDataTypeRegistry&&) = default;
	
	~FPCGDataTypeRegistry();

	/** Is it possible to connect the InType into a OutType. */
	PCG_API EPCGDataTypeCompatibilityResult IsCompatible(const FPCGDataTypeIdentifier& InType, const FPCGDataTypeIdentifier& OutType) const;

	/** Return the type info, to allow to call virtual functions. */
	PCG_API const FPCGDataTypeInfo* GetTypeInfo(const FPCGDataTypeBaseId& ID) const;

	/** Returns the data type for the union of all the identifiers passed as input. It is the common ancestor of all of them. */
	PCG_API FPCGDataTypeIdentifier GetIdentifiersUnion(TConstArrayView<FPCGDataTypeIdentifier> Identifiers) const;

	/** Returns the data type for the composition of all the identifiers passed as input. It will be simplified if possible (like composition of spline and landscape spline gives a polyline). */
	PCG_API FPCGDataTypeIdentifier GetIdentifiersComposition(TConstArrayView<FPCGDataTypeIdentifier> Identifiers) const;
	
private:
	friend FPCGDataTypeRegistryTestBase;
	friend FPCGHierarchyTest;
	friend FPCGModule;
	
	void RegisterKnownTypes();
	void RegisterEntry(const FPCGDataTypeBaseId& BaseID);
	
	bool IsRegistered(const FPCGDataTypeBaseId& BaseID) const { return Mapping.Contains(BaseID); }
	
	TMap<FPCGDataTypeBaseId, TInstancedStruct<FPCGDataTypeInfo>> Mapping;
	// Can't be a UniquePtr because of incomplete type.
	PCGDataTypeHierarchy::FTree* HierarchyTree = nullptr;
};

