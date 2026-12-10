// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/UEOps.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/StructOpsTypeTraits.h"

#include <type_traits>

#include "RowHandle.generated.h"

class FOutputDevice;
class FString;
class UObject;

/*
 * FTedsRowHandle is a strongly typed wrapper around UE::Editor::DataStorage::RowHandle and should only be used in cases where you need the extra info.
 * E.g for reflection/UHT or for template specializing something that needs to know the semantics of the row handle.
 * For all other cases, you should use the regular UE::Editor::DataStorage::RowHandle
 */
USTRUCT()
struct FTedsRowHandle
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 RowHandle = 0;

	constexpr uint64 AsNumber() const
	{
		return RowHandle;
	}

	constexpr explicit operator uint64() const
	{
		return RowHandle;
	}

	bool operator==(const FTedsRowHandle&) const = default;

	// UEOps synthesizes <, <=, > and >= from this; a defaulted operator<=> needs <compare>, which not every platform SDK has.
	[[nodiscard]] constexpr bool UEOpLessThan(const FTedsRowHandle& Other) const
	{
		return RowHandle < Other.RowHandle;
	}

	friend uint32 GetTypeHash(const FTedsRowHandle& Key)
	{
		return GetTypeHash(Key.RowHandle);
	}

	/**
	 * Writes the handle as its decimal number, so every text and JSON serializer writes a string such as "123" instead of
	 * "(RowHandle=123)" or a JSON number, which can't hold every uint64.
	 */
	TYPEDELEMENTFRAMEWORK_API bool ExportTextItem(
		FString& ValueStr, const FTedsRowHandle& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;

	/** Reads a decimal number. Other text, such as "(RowHandle=123)", falls back to the reflected import. */
	TYPEDELEMENTFRAMEWORK_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
};

static_assert(sizeof(FTedsRowHandle) == sizeof(uint64), "FTedsRowHandle must stay the size of the uint64 it wraps");
// The MSVC x64 ABI, which clang-cl also follows, returns a struct in RAX only while it stays an aggregate. A constructor,
// a private member or a base class makes every by-value return go through a hidden pointer instead.
static_assert(std::is_aggregate_v<FTedsRowHandle> && std::is_trivially_copyable_v<FTedsRowHandle>, "FTedsRowHandle must stay a trivially copyable aggregate to be as cheap as a uint64");
// FRowHandleArray reads FTedsRowHandle arrays through uint64 pointers, which is only defined while the struct is standard-layout.
static_assert(std::is_standard_layout_v<FTedsRowHandle>, "FTedsRowHandle must stay standard-layout so a pointer to it can be cast to a pointer to its uint64");
static_assert(FTedsRowHandle{}.AsNumber() == 0, "TIsZeroConstructType<FTedsRowHandle> relies on the empty handle being all zeroes");

template<> struct TIsZeroConstructType<FTedsRowHandle> { enum { Value = true }; };
template<> struct TTypeTraits<FTedsRowHandle> : public TTypeTraitsBase<FTedsRowHandle> { enum { IsBytewiseComparable = true }; };

template<>
struct TStructOpsTypeTraits<FTedsRowHandle> : public TStructOpsTypeTraitsBase2<FTedsRowHandle>
{
	enum
	{
		WithZeroConstructor = true,
		WithIdenticalViaEquality = true,
		WithExportTextItem = true,
		WithImportTextItem = true,
	};
};

namespace UE::Editor::DataStorage
{
	// Temporary aliases so code still written against RowHandle and InvalidRowHandle compiles after this merges to Main. Use
	// FTedsRowHandle and FTedsRowHandle{} in new code; the aliases are removed once Main is moved over.
	using RowHandle = FTedsRowHandle;
	inline constexpr RowHandle InvalidRowHandle{};
} // namespace UE::Editor::DataStorage
