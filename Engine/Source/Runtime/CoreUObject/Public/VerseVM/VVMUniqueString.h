// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"

namespace Verse
{
enum class EValueStringFormat;
struct FUniqueStringPool;
struct FUniqueStringSetPool;

/// A unique string that lives in the global string intern pool.
struct AUTORTFM_DISABLE VUniqueString final : VArray
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VArray);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	// Get or create the single VUniqueString with the given value.
	COREUOBJECT_API static VUniqueString& New(FAllocationContext Context, FUtf8StringView String);

	AUTORTFM_ENABLE friend bool operator==(const VUniqueString& A, const VUniqueString& B)
	{
		return &A == &B;
	}

	AUTORTFM_ENABLE friend uint32 GetTypeHash(const VUniqueString& String)
	{
		return PointerHash(&String);
	}

	// Shadow `VArrayBase::AsStringView`, avoiding type test.
	AUTORTFM_ENABLE FUtf8StringView AsStringView() const
	{
		return FUtf8StringView(GetData<UTF8CHAR>(), Num());
	}

	static constexpr bool SerializeIdentity = false;
	static void SerializeLayout(FAllocationContext Context, VUniqueString*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	friend FUniqueStringPool;

	VUniqueString(FAllocationContext Context, FUtf8StringView String);
};

/// A unique string set that lives in the global string set pool.
struct AUTORTFM_DISABLE VUniqueStringSet : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	// Get or create the single VUniqueStringSet with the given strings.
	// This will assert that there are no duplicates in Strings.
	COREUOBJECT_API static VUniqueStringSet& New(FAllocationContext Context, TArrayView<VUniqueString*> Strings);

	friend bool operator==(const VUniqueStringSet& A, const VUniqueStringSet& B)
	{
		return &A == &B;
	}

	friend uint32 GetTypeHash(const VUniqueStringSet& Set)
	{
		return PointerHash(&Set);
	}

	const TSet<TWriteBarrier<VUniqueString>>& GetStrings() const
	{
		return Strings;
	}

	void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);

private:
	friend FUniqueStringSetPool;

	VUniqueStringSet(FAllocationContext Context, TArrayView<VUniqueString*> InStrings);

	TSet<TWriteBarrier<VUniqueString>> Strings;
};

} // namespace Verse
#endif // WITH_VERSE_VM
