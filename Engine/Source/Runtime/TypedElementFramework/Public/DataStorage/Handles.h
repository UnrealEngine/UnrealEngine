// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/NumericLimits.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/StructOpsTypeTraits.h"

#include <type_traits>

#include "DataStorage/RowHandle.h"
#include "DataStorage/QueryHandle.h"

#include "Handles.generated.h"

class FOutputDevice;
class FString;
class UObject;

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

	/**
	 * Writes the handle as its decimal number, so every text and JSON serializer writes a string such as "123" instead of
	 * "(TableHandle=123)" or a JSON number, which can't hold every uint64, including InvalidTableHandle.
	 */
	TYPEDELEMENTFRAMEWORK_API bool ExportTextItem(
		FString& ValueStr, const FTedsTableHandle& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;

	/** Reads a decimal number. Other text, such as "(TableHandle=123)", falls back to the reflected import. */
	TYPEDELEMENTFRAMEWORK_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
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
		WithExportTextItem = true,
		WithImportTextItem = true,
	};
};
