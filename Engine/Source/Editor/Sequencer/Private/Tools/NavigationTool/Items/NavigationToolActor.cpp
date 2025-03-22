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

#define LOCTEXT_NAMESPACE "NavigationToolActor"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolActor::FNavigationToolActor(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const FMovieSceneBinding& InBinding
	, UObject* const InObject
	, const FNavigationToolItemPtr& InReferencingItem)
	: Super(InTool
	, InParentItem
	, InBinding
	, InObject
	, InReferencingItem)
{
}

void FNavigationToolActor::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	AActor* const ThisBoundActor = GetActor();
	if (!IsValid(ThisBoundActor))
	{
		return;
	}

	const TSharedPtr<FNavigationToolSequence> SequenceParentItem = StaticCastSharedPtr<FNavigationToolSequence>(WeakReferencingItem.Pin());
	if (!SequenceParentItem.IsValid())
	{
		return;
	}

	UMovieSceneSequence* const Sequence = SequenceParentItem->GetSequence();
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

	const TSharedRef<FNavigationToolBinding> SharedThisRef = SharedThis(this);

	TArray<FMovieSceneBinding>& Bindings = MovieScene->GetBindings();
	Bindings.Sort([](const FMovieSceneBinding& InA, const FMovieSceneBinding& InB)
		{
			return InA.GetSortingOrder() < InB.GetSortingOrder();
		});

	for (const FMovieSceneBinding& CurrentBinding : Bindings)
	{
		UObject* const BoundObject = Sequencer->FindSpawnedObjectOrTemplate(CurrentBinding.GetObjectGuid());
		if (IsValid(BoundObject))
		{
			UActorComponent* const Component = Cast<UActorComponent>(BoundObject);
			if (IsValid(Component) && Component->GetOwner() == ThisBoundActor)
			{
				const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolComponent>(GetProvider(), SharedThisRef, CurrentBinding, BoundObject, SharedThisRef);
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
	const bool bIsAllowed = ToolPrivate.IsObjectAllowedInTool(GetActor());
	return bIsAllowed;
}

ENavigationToolItemViewMode FNavigationToolActor::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	return ENavigationToolItemViewMode::ItemTree | ENavigationToolItemViewMode::HorizontalItemList;
}

FText FNavigationToolActor::GetDisplayName() const
{
	if (const AActor* const UnderlyingActor = GetActor())
	{
		return FText::FromString(UnderlyingActor->GetActorLabel());
	}
	return FText::GetEmpty();
}

TArray<FName> FNavigationToolActor::GetTags() const
{
	if (AActor* const UnderlyingActor = GetActor())
	{
		return UnderlyingActor->Tags;
	}
	return Super::GetTags();
}

bool FNavigationToolActor::GetVisibility() const
{
	if (const AActor* const UnderlyingActor = GetActor())
	{
		return !UnderlyingActor->IsTemporarilyHiddenInEditor(true);
	}
	return false;
}

void FNavigationToolActor::OnVisibilityChanged(const bool bInNewVisibility)
{
	if (AActor* const UnderlyingActor = GetActor())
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
	return WeakObject.IsValid() ? Cast<AActor>(WeakObject.Get(IsIgnoringPendingKill())) : nullptr;
}

}

#undef LOCTEXT_NAMESPACE
