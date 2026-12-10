// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMUniqueString.h"
#include "Async/UniqueLock.h"
#include "Containers/Set.h"
#include "VerseVM/Inline/VVMArrayBaseInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMGlobalHeapCensusRoot.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VUniqueString);
DEFINE_TRIVIAL_VISIT_REFERENCES(VUniqueString);
TGlobalTrivialEmergentTypePtr<&VUniqueString::StaticCppClassInfo> VUniqueString::GlobalTrivialEmergentType;

// A weak set of VUniqueStrings, but hashed and compared by value instead of by identity.
//
// The set cannot run the read barrier before hashing or comparing strings, because this
// would cause keys to change their values out from underneath the data structure.
//
// This is safe because we still run the read barrier before returning a VUniqueString,
// and the strings themselves will not be swept until after census removes them from the set.
struct AUTORTFM_DISABLE FUniqueStringPool : FGlobalHeapCensusRoot
{
	struct FKeyFuncs : BaseKeyFuncs<VUniqueString*, VUniqueString*, false>
	{
		typedef FUtf8StringView KeyInitType;

		static KeyInitType GetSetKey(ElementInitType Element) { return Element->AsStringView(); }
		static bool Matches(KeyInitType A, KeyInitType B) { return A.Equals(B, ESearchCase::CaseSensitive); }
		static uint32 GetKeyHash(KeyInitType Key) { return GetTypeHash(Key); }
	};

	UE::FMutex Mutex;
	TSet<VUniqueString*, FKeyFuncs> UniqueStrings;

	VUniqueString& Intern(FAllocationContext Context, FUtf8StringView String)
	{
		uint32 Hash = FKeyFuncs::GetKeyHash(String);

		UE::TUniqueLock Lock(Mutex);
		if (VUniqueString** Element = UniqueStrings.FindByHash(Hash, String))
		{
			// The GC may have already decided to free the string, but not yet removed it from the set.
			if (VCell* UniqueString = Context.RunWeakReadBarrier(*Element))
			{
				return static_cast<VUniqueString&>(*UniqueString);
			}
		}

		VUniqueString* UniqueString = new (Context.AllocateFastCell(sizeof(VUniqueString))) VUniqueString(Context, String);
		UniqueStrings.AddByHash(Hash, UniqueString);
		return *UniqueString;
	}

	virtual void ConductCensus() override
	{
		UE::TUniqueLock Lock(Mutex);
		for (auto It = UniqueStrings.CreateIterator(); It; ++It)
		{
			if (!FHeap::IsMarked(*It))
			{
				It.RemoveCurrent();
			}
		}
	}
};
TLazyInitialized<FUniqueStringPool> UniqueStringPool;

VUniqueString& VUniqueString::New(FAllocationContext Context, FUtf8StringView String)
{
	return UniqueStringPool->Intern(Context, String);
}

VUniqueString::VUniqueString(FAllocationContext Context, FUtf8StringView String)
	: VArray(Context, String, &GlobalTrivialEmergentType.Get(Context))
{
}

void VUniqueString::SerializeLayout(FAllocationContext Context, VUniqueString*& This, FStructuredArchiveVisitor& Visitor)
{
	FUtf8String String;
	if (!Visitor.IsLoading())
	{
		String = This->AsStringView();
	}

	Visitor.Visit(String, TEXT("Value"));
	if (Visitor.IsLoading())
	{
		This = &VUniqueString::New(Context, String);
	}
}

void VUniqueString::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
}

DEFINE_DERIVED_VCPPCLASSINFO(VUniqueStringSet);
TGlobalTrivialEmergentTypePtr<&VUniqueStringSet::StaticCppClassInfo> VUniqueStringSet::GlobalTrivialEmergentType;

// A weak set of VUniqueStringSets, but hashed and compared by value instead of by identity.
struct AUTORTFM_DISABLE FUniqueStringSetPool : FGlobalHeapCensusRoot
{
	struct FKeyFuncs : BaseKeyFuncs<VUniqueStringSet*, VUniqueStringSet*, false>
	{
		typedef const TSet<TWriteBarrier<VUniqueString>>& KeyInitType;

		static KeyInitType GetSetKey(ElementInitType Element) { return Element->GetStrings(); }

		template <typename ComparableKey>
		static bool Matches(KeyInitType A, const ComparableKey& B)
		{
			if (A.Num() != B.Num())
			{
				return false;
			}
			for (const auto& String : B)
			{
				// String may either be a TWriteBarrier or a raw pointer.
				// Normalize to a reference so we can call ContainsByHash without a write barrier.
				VUniqueString& UniqueString = *String;
				if (!A.ContainsByHash(GetTypeHash(UniqueString), &UniqueString))
				{
					return false;
				}
			}
			return true;
		}

		template <typename ComparableKey>
		static uint32 GetKeyHash(const ComparableKey& Key)
		{
			uint32 Result = 0;
			for (const auto& String : Key)
			{
				Result ^= GetTypeHash(*String);
			}
			return Result;
		}
	};

	UE::FMutex Mutex;
	TSet<VUniqueStringSet*, FKeyFuncs> UniqueStringSets;

	VUniqueStringSet& Intern(FAllocationContext Context, TArrayView<VUniqueString*> Strings)
	{
		uint32 Hash = FKeyFuncs::GetKeyHash(Strings);

		UE::TUniqueLock Lock(Mutex);
		if (VUniqueStringSet** Element = UniqueStringSets.FindByHash(Hash, Strings))
		{
			if (VCell* UniqueStringSet = Context.RunWeakReadBarrier(*Element))
			{
				return static_cast<VUniqueStringSet&>(*UniqueStringSet);
			}
		}

		VUniqueStringSet* UniqueStringSet = new (Context.Allocate(FHeap::DestructorSpace, sizeof(VUniqueStringSet))) VUniqueStringSet(Context, Strings);
		UniqueStringSets.AddByHash(Hash, UniqueStringSet);
		return *UniqueStringSet;
	}

	virtual void ConductCensus() override
	{
		UE::TUniqueLock Lock(Mutex);
		for (auto It = UniqueStringSets.CreateIterator(); It; ++It)
		{
			if (!FHeap::IsMarked(*It))
			{
				It.RemoveCurrent();
			}
		}
	}
};
TLazyInitialized<FUniqueStringSetPool> UniqueStringSetPool;

VUniqueStringSet& VUniqueStringSet::New(FAllocationContext Context, TArrayView<VUniqueString*> Strings)
{
	return UniqueStringSetPool->Intern(Context, Strings);
}

VUniqueStringSet::VUniqueStringSet(FAllocationContext Context, TArrayView<VUniqueString*> InStrings)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
{
	Strings.Reserve(InStrings.Num());
	for (VUniqueString* String : InStrings)
	{
		bool bIsAlreadyInSet = false;
		Strings.Add({Context, String}, &bIsAlreadyInSet);
		V_DIE_IF(bIsAlreadyInSet);
	}
}

template <typename TVisitor>
void VUniqueStringSet::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Strings, TEXT("Strings"));
}

void VUniqueStringSet::AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth)
{
	int Index = 0;
	for (const TWriteBarrier<VUniqueString>& String : Strings)
	{
		if (Index++ != 0)
		{
			Builder.Append(UTF8TEXT(", "));
		}
		Builder.Append(UTF8TEXT("("));
		String->AppendToString(Context, Builder, Format, VisitedObjects, RecursionDepth + 1);
		Builder.Append(UTF8TEXT(")"));
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
