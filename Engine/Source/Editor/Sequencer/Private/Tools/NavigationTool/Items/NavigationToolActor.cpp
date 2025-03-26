// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolActor.h"
#include "Editor/EditorEngine.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Tools/NavigationTool/Items/NavigationToolComponent.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/ItemProxies/NavigationToolComponentProxy.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolSettings.h"
#include "Tools/NavigationTool/Utils/NavigationToolMiscUtils.h"
#include "Tools/NavigationTool/Utils/NavigationToolMovieSceneUtils.h"

#define LOCTEXT_NAMESPACE "NavigationToolActor"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolActor::FNavigationToolActor(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
	, const FMovieSceneBinding& InBinding)
	: Super(InTool, InParentItem, InParentSequenceItem, InBinding)
{
}

void FNavigationToolActor::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	const AActor* const ThisActor = GetActor();
	if (!IsValid(ThisActor))
	{
		return;
	}

	const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin();
	if (!ParentSequenceItem.IsValid())
	{
		return;
	}

	UMovieSceneSequence* const Sequence = ParentSequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedRef<FNavigationToolActor> SharedThisRef = SharedThis(this);

	const TArray<FMovieSceneBinding> Bindings = ParentSequenceItem->GetSortedBindings();
	for (const FMovieSceneBinding& CurrentBinding : Bindings)
	{
		const FGuid& CurrentBindingGuid = CurrentBinding.GetObjectGuid();
		const UClass* const CurrentObjectClass = GetBindingObjectClass(*MovieScene, CurrentBindingGuid);
		if (CurrentObjectClass && CurrentObjectClass->IsChildOf<UActorComponent>())
		{
			const TArrayView<TWeakObjectPtr<>> WeakBoundObjects = ResolveBoundObjects(*Sequencer, Sequence, CurrentBindingGuid);
			const TWeakObjectPtr<> CurrentBoundObject = WeakBoundObjects.IsEmpty() ? nullptr : WeakBoundObjects[0];

			const UActorComponent* const CurrentBoundActorComponent = Cast<UActorComponent>(CurrentBoundObject);
			if (IsValid(CurrentBoundActorComponent) && CurrentBoundActorComponent->GetOwner() == ThisActor)
			{
				const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolComponent>(GetProvider()
					, SharedThisRef, WeakParentSequenceItem.Pin(), CurrentBinding);
				OutChildren.Add(NewItem);
				if (bInRecursive)
				{
					NewItem->FindChildren(OutChildren, bInRecursive);
				}
			}
		}
	}
}

void FNavigationToolActor::GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies)
{
	Super::GetItemProxies(OutItemProxies);

	if (const TSharedPtr<FNavigationToolItemProxy> ComponentItemProxy = Tool.GetOrCreateItemProxy<FNavigationToolComponentProxy>(SharedThis(this)))
	{
		OutItemProxies.Add(ComponentItemProxy);
	}
}

bool FNavigationToolActor::IsAllowedInTool() const
{
	FNavigationTool& ToolPrivate = static_cast<FNavigationTool&>(Tool);

	const AActor* const UnderlyingActor = GetActor();
	if (!IsValid(UnderlyingActor))
	{
		// Always allow unbound binding items
		return true;
	}

	const bool bActorAllowed = ToolPrivate.IsObjectAllowedInTool(UnderlyingActor);

	return bActorAllowed;
}

ENavigationToolItemViewMode FNavigationToolActor::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	return ENavigationToolItemViewMode::ItemTree | ENavigationToolItemViewMode::HorizontalItemList;
}

TArray<FName> FNavigationToolActor::GetTags() const
{
	const AActor* const UnderlyingActor = GetActor();
	if (IsValid(UnderlyingActor))
	{
		return UnderlyingActor->Tags;
	}
	return Super::GetTags();
}

bool FNavigationToolActor::GetVisibility() const
{
	const AActor* const UnderlyingActor = GetActor();
	if (IsValid(UnderlyingActor))
	{
		return !UnderlyingActor->IsTemporarilyHiddenInEditor(true);
	}
	return false;
}

void FNavigationToolActor::OnVisibilityChanged(const bool bInNewVisibility)
{
	AActor* const UnderlyingActor = GetActor();
	if (IsValid(UnderlyingActor))
	{
		UnderlyingActor->SetIsTemporarilyHiddenInEditor(!bInNewVisibility);
	}
}

bool FNavigationToolActor::CanRename() const
{
	return Super::CanRename() && IsValid(GetActor());
}

bool FNavigationToolActor::Rename(const FString& InName)
{
	AActor* const UnderlyingActor = GetActor();
	const bool bIsActorLabelEditable = IsValid(UnderlyingActor) && UnderlyingActor->IsActorLabelEditable();

	bool bRenamed = false;
	
	if (bIsActorLabelEditable && !InName.Equals(UnderlyingActor->GetActorLabel(), ESearchCase::CaseSensitive))
	{
		const FScopedTransaction Transaction(LOCTEXT("NavigationToolRenameActor", "Rename Actor"));

		FActorLabelUtilities::RenameExistingActor(UnderlyingActor, InName);

		Super::Rename(InName);

		bRenamed = true;
	}

	return bRenamed;
}

AActor* FNavigationToolActor::GetActor() const
{
	return WeakBoundObject.IsValid() ? Cast<AActor>(GetCachedBoundObject()) : nullptr;
}

}

#undef LOCTEXT_NAMESPACE
