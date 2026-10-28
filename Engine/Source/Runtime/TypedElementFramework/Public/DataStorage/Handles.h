// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/NumericLimits.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/StructOpsTypeTraits.h"

#include <type_traits>

#include "DataStorage/RowHandle.h"
#include "DataStorage/QueryHandle.h"

#include "Handles.generated.h"

namespace UE::Editor::DataStorage
{
	using TableHandle = uint64;
	inline constexpr TableHandle InvalidTableHandle = TNumericLimits<TableHandle>::Max();

	/**
	 * Handle to a registered relation type.
	 * Relation types define how two rows can be connected (e.g., SubclassOf, ImplementsInterface).
	 */
	using RelationTypeHandle = uint64;
	inline constexpr RelationTypeHandle InvalidRelationTypeHandle = TNumericLimits<RelationTypeHandle>::Max();

	struct FHierarchyHandle
	{
		uint64 Reserved = 0;
		bool operator==(FHierarchyHandle Other) const
		{
			return Reserved == Other.Reserved;
		}
	};
} // namespace UE::Editor::DataStorage

/*
 * FTedsTableHandle is a strongly typed wrapper around UE::Editor::DataStorage::TableHandle and should only be used in cases where you need the extra info.
 * E.g for reflection/UHT or for template specializing something that needs to know the semantics of the table handle.
 * For all other cases, you should use the regular UE::Editor::DataStorage::TableHandle
 */
USTRUCT()
struct FTedsTableHandle
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 TableHandle = UE::Editor::DataStorage::InvalidTableHandle;

	operator UE::Editor::DataStorage::TableHandle() const
	{
		return TableHandle;
	}

	FTedsTableHandle& operator=(UE::Editor::DataStorage::TableHandle InTableHandle)
	{
		TableHandle = InTableHandle;
		return *this;
	}

	bool IsValid() const
	{
		return TableHandle != UE::Editor::DataStorage::InvalidTableHandle;
	}

	bool operator==(const FTedsTableHandle&) const = default;

	friend uint32 GetTypeHash(const FTedsTableHandle& Key)
	{
		return GetTypeHash(Key.TableHandle);
	}
};

static_assert(sizeof(FTedsTableHandle::TableHandle) == sizeof(UE::Editor::DataStorage::TableHandle), "TableHandle and TableHandle wrapper sizes should match");
static_assert(std::is_aggregate_v<FTedsTableHandle> && std::is_trivially_copyable_v<FTedsTableHandle>, "FTedsTableHandle must stay a trivially copyable aggregate to be as cheap as a uint64 TableHandle");

// No TIsZeroConstructType or WithZeroConstructor: InvalidTableHandle is all ones, so a zeroed FTedsTableHandle isn't invalid.
template<> struct TTypeTraits<FTedsTableHandle> : public TTypeTraitsBase<FTedsTableHandle> { enum { IsBytewiseComparable = true }; };

template<>
struct TStructOpsTypeTraits<FTedsTableHandle> : public TStructOpsTypeTraitsBase2<FTedsTableHandle>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};
