// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapePatchEditLayer.h"

#include "Algo/AnyOf.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Landscape.h"
#include "LandscapeEditLayerMergeRenderContext.h"
#include "LandscapePatchLogging.h"
#include "LandscapePatchSettings.h"
#include "LandscapePatchUtil.h"
#include "CoreGlobals.h" // UE::GetIsEditorLoadingPackage()

#include "LandscapePatchComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LandscapePatchEditLayer)

#if WITH_EDITOR
namespace LandscapePatchEditLayerLocals
{
	auto PatchSortPredicateRaw = [](const ULandscapePatchComponent* A, const ULandscapePatchComponent* B)
	{
		if (!ensure(A && B))
		{
			return false;
		}

		// If priorities are different, sort on priority
		return A->GetPriority() != B->GetPriority() ? A->GetPriority() < B->GetPriority()

			// If priorities are the same, use the full name hash. The comparison is meaningless, but gives
			//  a deterministic ordering across runs, regardless of registration order.
			: A->GetFullNameHash() != B->GetFullNameHash() ? A->GetFullNameHash() < B->GetFullNameHash()

			// Hopefully we don't actually have to do full name string comparison, but that's the fallback.
			: A->GetFullName() < B->GetFullName();
	};

	auto PatchSortPredicate = [](const TSoftObjectPtr<ULandscapePatchComponent>& ASoft, const TSoftObjectPtr<ULandscapePatchComponent>& BSoft)
	{
		return PatchSortPredicateRaw(ASoft.Get(), BSoft.Get());
	};

	bool ArePatchesSorted(const TArray<TSoftObjectPtr<ULandscapePatchComponent>>& InPatches)
	{
		bool bSorted = true;
		for (int32 Index = 1; Index < InPatches.Num(); ++Index)
		{
			const ULandscapePatchComponent* Previous = InPatches[Index - 1].Get();
			const ULandscapePatchComponent* Current = InPatches[Index].Get();
			// This function is mostly used for validation purposes, be resilient to null entries (e.g. objects being GCed)
			if ((Previous != nullptr) && (Current != nullptr) && !PatchSortPredicateRaw(Previous, Current))
			{
				return false;
			}
		}
		return true;
	}

	FString GetPatchPointerString(ULandscapePatchComponent* InPatch)
	{
		if (!InPatch)
		{
			return FString(TEXT("nullptr"));
		}

		TSoftObjectPtr<ULandscapePatchComponent> SoftPatch(InPatch);
		ULandscapePatchComponent* PatchPtr = SoftPatch.Get();
		return FString::Printf(TEXT("InPatch = 0x%p, SoftPatchPath = %s, PatchPtr = 0x%p, Patch->IsPatchInWorld() = %i"), InPatch, *SoftPatch.ToSoftObjectPath().ToString(), PatchPtr, (int32)InPatch->IsPatchInWorld());
}
} // namespace LandscapePatchEditLayerLocals

void ULandscapePatchEditLayer::RegisterPatchForEditLayer(ULandscapePatchComponent* Patch)
{
	using namespace LandscapePatchEditLayerLocals;

	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - Begin : Patch (%ls)", __FUNCTION__, *GetPatchPointerString(Patch));

	if (!ShouldPatchBeIncludedInList(Patch))
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (!ShouldPatchBeIncludedInList(Patch))", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	// See if we already have the patch
	check(IsValidChecked(Patch));
	if (RegisteredPatches.Contains(Patch))
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (RegisteredPatches.Contains(Patch))", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	Modify();

	// See where this patch goes. If the list is up to date, we can get the actual insertion index
	//  via a binary search. Otherwise we can just put on the end since we will resort anyway.
	int32 InsertionIndex = GetInsertionIndex(Patch);
	RegisteredPatches.Insert(Patch, InsertionIndex);

	ensure(ArePatchesSorted(RegisteredPatches));

	if (Patch->IsEnabled() && Patch->CanAffectLandscape())
	{
		RequestLandscapeUpdate();
	}

	UpdateHighestKnownPriority();
	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (RegisteredPatches.Insert(Patch, InsertionIndex = %i);)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch), InsertionIndex);
}

void ULandscapePatchEditLayer::NotifyOfPatchRemoval(ULandscapePatchComponent* Patch)
{
	using namespace LandscapePatchEditLayerLocals;

	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - Begin : Patch (%ls)", __FUNCTION__, *GetPatchPointerString(Patch));

	if (Patch == nullptr)
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) : ", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	// Find the patch by object path since NotifyOfPatchRemoval can be called in BeginDestroy, when the soft object ptr cannot be resolved anymore : 
	const int32 RemoveIndex = RegisteredPatches.IndexOfByPredicate([Path = FSoftObjectPath(Patch)](const TSoftObjectPtr<ULandscapePatchComponent>& InPtr)
	{
			return InPtr.ToSoftObjectPath() == Path;
		});

	if (RemoveIndex == INDEX_NONE)
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (RemoveIndex == INDEX_NONE)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	ON_SCOPE_EXIT { RequestLandscapeUpdate(); };

	Modify();
	RegisteredPatches.RemoveAt(RemoveIndex);

	ensure(ArePatchesSorted(RegisteredPatches));

	UpdateHighestKnownPriority();

	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (RemoveIndex == %i)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch), RemoveIndex);
}

void ULandscapePatchEditLayer::NotifyOfPriorityChange(ULandscapePatchComponent* Patch)
{
	using namespace LandscapePatchEditLayerLocals;

	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - Begin : Patch (%ls)", __FUNCTION__, *GetPatchPointerString(Patch));

	if ((Patch == nullptr) || !Patch->IsPatchInWorld())
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) ((Patch == nullptr) || !Patch->IsPatchInWorld())", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	int32 OriginalIndex = RegisteredPatches.IndexOfByKey(Patch);
	if (OriginalIndex == INDEX_NONE)
	{
		UE_LOGF(LogLandscapePatch, Warning, "LandscapePatchEditLayer: Received NotifyOfPriorityChange call for an unregistered patch.");
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (OriginalIndex == INDEX_NONE)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	ON_SCOPE_EXIT{ RequestLandscapeUpdate(); };

	// See if the patch is already in the proper place. Note that we only need to consider priority because only
	//  priority changed (not the patch full name).
	double Priority = Patch->GetPriority();
	bool bPreviousPatchIsEqualOrLess = OriginalIndex == 0 
		|| (RegisteredPatches[OriginalIndex - 1].IsLoaded() && RegisteredPatches[OriginalIndex - 1]->GetPriority() <= Priority);
	bool bNextPatchIsEqualOrMore = OriginalIndex == RegisteredPatches.Num() - 1
		|| (RegisteredPatches[OriginalIndex + 1].IsLoaded() && RegisteredPatches[OriginalIndex + 1]->GetPriority() >= Priority);
	if (bPreviousPatchIsEqualOrLess && bNextPatchIsEqualOrMore)
	{
		// VeryVerbose, for debugging purposes : 
		UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (bPreviousPatchIsEqualOrLess && bNextPatchIsEqualOrMore)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch));
		return;
	}

	Modify();
	RegisteredPatches.RemoveAt(OriginalIndex);
	int32 InsertionIndex = GetInsertionIndex(Patch);
	RegisteredPatches.Insert(Patch, InsertionIndex);
	
	ensure(ArePatchesSorted(RegisteredPatches));

	UpdateHighestKnownPriority();
	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : Patch (%ls) (OriginalIndex = %i, InsertionIndex = %i)", __FUNCTION__, __LINE__, *GetPatchPointerString(Patch), OriginalIndex, InsertionIndex);
}

void ULandscapePatchEditLayer::UpdateHighestKnownPriority()
{
	if (RegisteredPatches.Num() == 0)
	{
		HighestKnownPriority = PATCH_PRIORITY_BASE;
	}
	else if (RegisteredPatches.Last().IsLoaded())
	{
		HighestKnownPriority = FMath::Max(RegisteredPatches.Last()->GetPriority(), PATCH_PRIORITY_BASE);
	}
	// If the last patch was invalid, then it seems likely that multiple patches managed
	//  to become invalid at the same time, and we haven't yet removed the last one while
	//  processing the NotifyOfPatchRemoval call for a previous one. 
	// There are a few ways we could handle the situation, but for now we will just leave
	//  the highest priority unchanged, under the assumption that it will be updated in an
	//  upcoming NotifyOfPatchRemoval call, when that patch is properly removed.
}

void ULandscapePatchEditLayer::UpdatePatchList()
{
	using namespace LandscapePatchEditLayerLocals;

	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s: Begin : RegisteredPatches.Num() = %i", __FUNCTION__, RegisteredPatches.Num());

	// Filter out any patches that are no longer associated with this layer
	RegisteredPatches.RemoveAll([this](TSoftObjectPtr<ULandscapePatchComponent> PatchSoft) 
	{
		ULandscapePatchComponent* Patch = PatchSoft.Get();
		return !ShouldPatchBeIncludedInList(Patch);
	});

	// Sort by priority
	Algo::Sort(RegisteredPatches, PatchSortPredicate);

	ensure(ArePatchesSorted(RegisteredPatches));

	UpdateHighestKnownPriority();
	// VeryVerbose, for debugging purposes : 
	UE_LOGF(LogLandscapePatch, VeryVerbose, "%s - End[%d] : : RegisteredPatches.Num() = %i", __FUNCTION__, __LINE__, RegisteredPatches.Num());
}

double ULandscapePatchEditLayer::GetHighestPatchPriority()
{
	return HighestKnownPriority;
}
#endif // WITH_EDITOR

void ULandscapePatchEditLayer::GetRenderDependencies(TSet<UObject*>& OutDependencies) const
{
	Super::GetRenderDependencies(OutDependencies);

#if WITH_EDITOR
	for (const TSoftObjectPtr<ULandscapePatchComponent>& PatchSoft : RegisteredPatches)
	{
		ULandscapePatchComponent* Patch = PatchSoft.Get();
		if (ShouldPatchBeIncludedInList(Patch))
		{
			Patch->GetRenderDependencies(OutDependencies);
		}
	}
#endif
}

void ULandscapePatchEditLayer::OnLayerRemoved()
{
#if WITH_EDITOR
	Modify();
	// TODO: If we end up keeping this pointer, it should probably be reset in the base class implementation
	// of OnLayerRemoved.
	OwningLandscape.Reset();

	// Iterate through a copy so that patches can deregister themselves in NotifyOfBoundLayerDeletion
	//  without messing up our iteration.
	TArray<TSoftObjectPtr<ULandscapePatchComponent>> PatchesCopy = RegisteredPatches;
	for (TSoftObjectPtr<ULandscapePatchComponent> PatchSoft : PatchesCopy)
	{
		ULandscapePatchComponent* Patch = PatchSoft.Get();
		if (ShouldPatchBeIncludedInList(Patch))
		{
			Patch->NotifyOfBoundLayerDeletion(this);
		}
	}
#endif
}

bool ULandscapePatchEditLayer::SupportsTargetType(ELandscapeToolTargetType InType) const
{
	return InType != ELandscapeToolTargetType::Invalid;
}

#if WITH_EDITOR
// Called in batched merge path to apply the patches
TArray<UE::Landscape::EditLayers::FEditLayerRendererState> ULandscapePatchEditLayer::GetEditLayerRendererStates(const UE::Landscape::EditLayers::FMergeContext* InMergeContext)
{
	TArray<FEditLayerRendererState> RendererStates;
	RendererStates.Reserve(RegisteredPatches.Num());
	for (TSoftObjectPtr<ULandscapePatchComponent>& PatchSoft : RegisteredPatches)
	{
		ULandscapePatchComponent* Patch = PatchSoft.Get();
		if (!Patch)
		{
			continue;
		}

		FEditLayerRendererState& RendererState = RendererStates.Emplace_GetRef(InMergeContext, Patch);
		if (InMergeContext->ShouldSkipProceduralRenderers() || !Patch->IsEnabled())
		{
			RendererState.DisableTargetTypeMask(ELandscapeToolTargetTypeFlags::All);
		}
	}

	return RendererStates;
}

void ULandscapePatchEditLayer::PostEditUndo()
{
	Super::PostEditUndo();

	UpdatePatchList();
}

void ULandscapePatchEditLayer::RequestLandscapeUpdate(bool bInUserTriggered /* = false */, bool bInAllowDebounce /* = false */)
{
	if (!OwningLandscape.IsValid())
	{
		return;
	}

	// Debouncing is only applied if both the caller allows it and the project setting enables it.
	bInAllowDebounce &= GetDefault<ULandscapePatchSettings>()->IsLandscapePatchDebounceEnabled();

	// TODO: Consider passing a parameter down to say when we're not updating height, only weights, when that is the case
	OwningLandscape->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, bInUserTriggered && !UE::GetIsEditorLoadingPackage(), bInAllowDebounce);
}

bool ULandscapePatchEditLayer::ShouldPatchBeIncludedInList(const ULandscapePatchComponent* Patch) const
{
	return Patch && Patch->IsPatchInWorld() && Patch->GetEditLayerGuid() == GetGuid();
}

// Binary search to find the insertion index for a patch
int32 ULandscapePatchEditLayer::GetInsertionIndex(ULandscapePatchComponent* Patch) const
{
	using namespace LandscapePatchEditLayerLocals;

	return Algo::UpperBound(RegisteredPatches, TSoftObjectPtr<ULandscapePatchComponent>(Patch), PatchSortPredicate);
}

#endif // WITH_EDITOR
