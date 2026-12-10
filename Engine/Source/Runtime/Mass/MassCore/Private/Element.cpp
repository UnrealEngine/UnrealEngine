// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/Element.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "Mass/TestableEnsures.h"

namespace UE::Mass
{
	DEFINE_TYPEBITSET(FElementBitSetBase);

	namespace Private
	{
		[[maybe_unused]] static const TCHAR* ToString(const EElementType ElementType)
		{
			switch (ElementType)
			{
			case EElementType::Fragment:            return TEXT("Fragment");
			case EElementType::Tag:                 return TEXT("Tag");
			case EElementType::ChunkFragment:       return TEXT("ChunkFragment");
			case EElementType::SharedFragment:      return TEXT("SharedFragment");
			case EElementType::ConstSharedFragment: return TEXT("ConstSharedFragment");
			default:                                return TEXT("<invalid>");
			}
		}
	}

	void RegisterElementTypeUnloadParticipant()
	{
		// Function-local like the system and static-registry latches: constructed at the first runtime call, after
		// the ledger's namespace-scope statics, so its destructor's Unregister runs before theirs at static teardown.
		static FLatchedUnloadParticipant Participant;
		Participant.Register(
			[](const EModuleUnloadStage Stage, const FModuleUnloadContext& Context)
			{
				if (Stage != EModuleUnloadStage::TypeInvalidation)
				{
					return;
				}

				// the tracker's death watch is opt-in and off by default, so this sweep is the only quarantine trigger here
				Private::QuarantineUnloadingTrackerTypes(FElementBitSetBaseStructTrackerWrapper::StructTracker
					, Context, TEXT("element"));
			}
			, TEXT("MassElementTypeTracker"));
	}

	FElementBitSet GatherUnloadingElementTypes(const FModuleUnloadContext& Context)
	{
		FElementBitSet DyingElements;
		FElementBitSetBaseStructTrackerWrapper::StructTracker.ForEachRegisteredStructType(
			[&Context, &DyingElements](const int32 Index, const UStruct& Type)
			{
				const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(&Type);
				if (ScriptStruct && Context.IsAffected(ScriptStruct))
				{
					DyingElements.AddAtIndex(Index);
				}
			});
		return DyingElements;
	}

	TStaticArray<FElementBitSetBase, static_cast<uint8>(EElementType::MAX)> FElementBitSet::ElementTypeBitArrays;
	FElementBitSet FElementBitSet::AllSharedFragmentsBitSet;
	FElementBitSet FElementBitSet::AllFragmentsAndTagsBitSet;
	FElementBitSet FElementBitSet::AllSparseElementsBitSet;
	FDelegateHandle FElementBitSet::OnTypeRegisteredDelegateHandle;

	bool FElementBitSet::IsClassificationConsistent(const TNotNull<const UStruct*> Type, const int32 Index)
	{
		const EElementType ElementType = DetermineElementType(Type);
		for (uint8 CategoryIndex = 0; CategoryIndex < static_cast<uint8>(EElementType::MAX); ++CategoryIndex)
		{
			if (CategoryIndex != static_cast<uint8>(ElementType) && ElementTypeBitArrays[CategoryIndex].IsBitSet(Index))
			{
				return false;
			}
		}
		const bool bIsSparse = (ElementType == EElementType::Fragment || ElementType == EElementType::Tag) && IsSparse(Type);
		// an index the type's own category never claimed has no recorded classification to contradict
		// a claimed one must keep its sparseness
		return !GetTypeBitArray(ElementType).IsBitSet(Index) || AllSparseElementsBitSet.IsBitSet(Index) == bIsSparse;
	}

	void FElementBitSet::OnTypeRegistered(const TNotNull<const UStruct*> Type, int32 Index)
	{
		const EElementType ElementType = DetermineElementType(Type);

		// A reclassifying rebind reaches here only from direct calls - the revival gate refuses it in production.
		// The tables have to stay single-valued: derived views recompute against them at use time.
		bool bReclassified = false;
		for (uint8 CategoryIndex = 0; CategoryIndex < static_cast<uint8>(EElementType::MAX); ++CategoryIndex)
		{
			if (CategoryIndex != static_cast<uint8>(ElementType) && ElementTypeBitArrays[CategoryIndex].IsBitSet(Index))
			{
				testableEnsureMsgf(false
					, "%ls registered at index %d as %ls, which %ls already claims - a reload changed the type's classification."
					, *Type->GetName(), Index, Private::ToString(ElementType)
					, Private::ToString(static_cast<EElementType>(CategoryIndex)));
				ElementTypeBitArrays[CategoryIndex].RemoveAtIndex(Index);
				bReclassified = true;
			}
		}
		const bool bIsSparseNow = (ElementType == EElementType::Fragment || ElementType == EElementType::Tag) && IsSparse(Type);
		const bool bWasClassified = bReclassified || GetTypeBitArray(ElementType).IsBitSet(Index);
		if (bWasClassified && AllSparseElementsBitSet.IsBitSet(Index) != bIsSparseNow)
		{
			testableEnsureMsgf(false
				, "%ls registered at index %d flips the index's sparse classification - a reload changed the type's storage."
				, *Type->GetName(), Index);
			bReclassified = true;
		}
		if (bReclassified)
		{
			AllFragmentsAndTagsBitSet.RemoveAtIndex(Index);
			AllSharedFragmentsBitSet.RemoveAtIndex(Index);
			AllSparseElementsBitSet.RemoveAtIndex(Index);
		}

		GetTypeBitArray(ElementType).AddAtIndex(Index);

		switch (ElementType)
		{
		case EElementType::Fragment: [[fallthrough]];
		case EElementType::Tag:
			AllFragmentsAndTagsBitSet.AddAtIndex(Index);
			if (IsSparse(Type))
			{
				AllSparseElementsBitSet.AddAtIndex(Index);
			}
			break;
		case EElementType::ChunkFragment:
			break;
		case EElementType::SharedFragment: [[fallthrough]];
		case EElementType::ConstSharedFragment:
			AllSharedFragmentsBitSet.AddAtIndex(Index);
			break;
		}
	}

	void FElementBitSet::OnModuleInitialized()
	{
		FStructTracker& Tracker = FElementBitSetBaseStructTrackerWrapper::StructTracker;
		OnTypeRegisteredDelegateHandle = Tracker.OnTypeRegistered.AddStatic(&FElementBitSet::OnTypeRegistered);
		Tracker.SetRevivalValidation([](const UStruct& Type, const int32 Index)
			{
				return IsClassificationConsistent(&Type, Index);
			});

		// Never released: every ShutdownModule of a merged-library unmount runs before the removal broadcast that
		// drives the sweep.
		// The participant's code, the gate and these tables live in MassCore, which outlives MassEntity.
		RegisterElementTypeUnloadParticipant();

		// also check if there's already something registered in FElementBitSet's FStructTracker
		// in case there were types registered before this function call
		const int32 NumTypes = Tracker.Num();
		for (int32 Index = 0; Index < NumTypes; ++Index)
		{
			if (const UStruct* Type = Tracker.GetStructType(Index))
			{
				// OnTypeRegistered uses AddAtIndex, which is idempotent.
				OnTypeRegistered(Type, Index);
			}
		}
	}

	void FElementBitSet::OnModuleShutdown()
	{
		FElementBitSetBaseStructTrackerWrapper::StructTracker.OnTypeRegistered.Remove(OnTypeRegisteredDelegateHandle);
	}
} // namespace UE::Mass
