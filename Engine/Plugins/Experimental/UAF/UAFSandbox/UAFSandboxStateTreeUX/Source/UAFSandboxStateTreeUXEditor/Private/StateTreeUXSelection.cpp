// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXSelection.h"

#include "Containers/Map.h"
#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::UAF::StateTreeUX::TransitionSelection
{
namespace Private
{
	struct FEntry
	{
		FGuid TransitionID;
		TWeakObjectPtr<UStateTreeState> Owner;
	};

	TMap<TWeakObjectPtr<const UStateTree>, FEntry>& GetEntries()
	{
		static TMap<TWeakObjectPtr<const UStateTree>, FEntry> Entries;
		return Entries;
	}

	bool bSelecting = false;
}

void Select(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const FGuid& TransitionID)
{
	const UStateTree* StateTree = Owner.GetTypedOuter<UStateTree>();
	if (StateTree == nullptr)
	{
		return;
	}
	TMap<TWeakObjectPtr<const UStateTree>, Private::FEntry>& Entries = Private::GetEntries();
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	Entries.Add(StateTree, { TransitionID, &Owner });

	TGuardValue<bool> Guard(Private::bSelecting, true);
	FStateTreeViewModel::FSelectInfo SelectInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	SelectInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	ViewModel.SetSelection(TArray<TWeakObjectPtr<UStateTreeState>>({ &Owner }), SelectInfo);
	OnChanged().Broadcast();
}

void Clear(const UStateTree& StateTree)
{
	if (Private::GetEntries().Remove(&StateTree) > 0)
	{
		OnChanged().Broadcast();
	}
}

FGuid GetSelected(const UStateTree& StateTree)
{
	const Private::FEntry* Entry = Private::GetEntries().Find(&StateTree);
	const UStateTreeState* Owner = Entry ? Entry->Owner.Get() : nullptr;
	// A transition removed without clearing the selection (row delete, undo) must not stay selected
	const bool bStillExists = Owner && Owner->Transitions.ContainsByPredicate([Entry](const FStateTreeTransition& Transition)
	{
		return Transition.ID == Entry->TransitionID;
	});
	return bStillExists ? Entry->TransitionID : FGuid();
}

UStateTreeState* GetOwner(const UStateTree& StateTree)
{
	const Private::FEntry* Entry = Private::GetEntries().Find(&StateTree);
	return Entry ? Entry->Owner.Get() : nullptr;
}

bool IsSelected(const UStateTree& StateTree, const FGuid& TransitionID)
{
	return TransitionID.IsValid() && GetSelected(StateTree) == TransitionID;
}

bool HasSelection(const UStateTree& StateTree)
{
	return GetSelected(StateTree).IsValid();
}

bool IsSelecting()
{
	return Private::bSelecting;
}

FSimpleMulticastDelegate& OnChanged()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}
}
