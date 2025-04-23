// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolAvaSequence.h"
#include "AvaEditorCoreStyle.h"
#include "AvaSequence.h"
#include "AvaSequencer.h"
#include "AvaSequencerUtils.h"
#include "IAvaSequencer.h"
#include "ISequencer.h"
#include "ScopedTransaction.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemParameters.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"

#define LOCTEXT_NAMESPACE "NavigationToolAvaSequence"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolAvaSequence::FNavigationToolAvaSequence(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UAvaSequence* const InAvaSequence)
	: FNavigationToolSequence(InTool
	, InParentItem
	, InAvaSequence
	, nullptr
	, 0)
{
}

bool FNavigationToolAvaSequence::AddChild(const FNavigationToolAddItemParams& InAddItemParams)
{
	if (!CanAddChild(InAddItemParams.Item))
	{
		return false;
	}

	const FNavigationToolAvaSequence* const AvaSequenceItemToAdd = InAddItemParams.Item->CastTo<FNavigationToolAvaSequence>();
	if (!AvaSequenceItemToAdd)
	{
		return false;
	}

	AddChildChecked(InAddItemParams);

	UAvaSequence* const ParentAvaSequence = GetAvaSequence();
	UAvaSequence* const AvaSequenceToAdd = AvaSequenceItemToAdd->GetAvaSequence();

	const TArray<TWeakObjectPtr<UAvaSequence>> TargetChildren = ParentAvaSequence->GetChildren();
	if (TargetChildren.Contains(AvaSequenceToAdd))
	{
		return false;
	}

	// Remove the sequence from any parent it's a child of
	UAvaSequence* const AvaSequenceToMoveParent = AvaSequenceToAdd->GetParent();
	if (IsValid(AvaSequenceToMoveParent))
	{
		AvaSequenceToMoveParent->RemoveChild(AvaSequenceToAdd);
	}

	// Process moving sequence if it's parent is the target
	if (ParentAvaSequence == AvaSequenceToAdd->GetParent())
	{
		ParentAvaSequence->RemoveChild(AvaSequenceToAdd);

		if (UAvaSequence* const TargetParent = ParentAvaSequence->GetParent())
		{
			TargetParent->AddChild(AvaSequenceToAdd);
		}

		return true;
	}

	// Check if the Target Item is a Child of Sequence Item (to prevent cycle)
	UAvaSequence* CurrentItem = ParentAvaSequence;
	while (CurrentItem)
	{
		if (CurrentItem->GetParent() == AvaSequenceToAdd)
		{
			AvaSequenceToAdd->RemoveChild(CurrentItem);
			CurrentItem->SetParent(AvaSequenceToAdd->GetParent());

			break;
		}

		CurrentItem = CurrentItem->GetParent();
	}

	ParentAvaSequence->AddChild(AvaSequenceToAdd);

	return true;
}

bool FNavigationToolAvaSequence::RemoveChild(const FNavigationToolRemoveItemParams& InRemoveItemParams)
{
	// Check that we're removing a child item that is directly under us, and not a grandchild
	if (!InRemoveItemParams.Item.IsValid() || !Children.Contains(InRemoveItemParams.Item))
	{
		return false;
	}

	if (const FNavigationToolAvaSequence* const AvaSequenceItemToRemove = InRemoveItemParams.Item->CastTo<FNavigationToolAvaSequence>())
	{
		UAvaSequence* const AvaSequenceToRemove = AvaSequenceItemToRemove->GetAvaSequence();
		if (IsValid(AvaSequenceToRemove))
		{
			// Remove the sequence from any parent it's a child of
			UAvaSequence* const AvaSequenceToRemoveParent = AvaSequenceToRemove->GetParent();
			if (IsValid(AvaSequenceToRemoveParent))
			{
				AvaSequenceToRemoveParent->RemoveChild(AvaSequenceToRemove);
			}
		}
	}

	return RemoveChildChecked(InRemoveItemParams.Item);
}

void FNavigationToolAvaSequence::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, bool bRecursive)
{
	FNavigationToolSequence::FindChildren(OutChildren, bRecursive);

	UAvaSequence* const AvaSequence = GetAvaSequence();
	if (!IsValid(AvaSequence))
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<FNavigationToolProvider> Provider = GetProvider();
	if (!Provider.IsValid())
	{
		return;
	}

	TArray<TWeakObjectPtr<UAvaSequence>> ChildSequences = AvaSequence->GetChildren();
	ChildSequences.RemoveAll([](const TWeakObjectPtr<UAvaSequence>& InChild)
		{
			return !InChild.IsValid();
		});
	ChildSequences.Sort([](const TWeakObjectPtr<UAvaSequence>& InA, const TWeakObjectPtr<UAvaSequence>& InB)
		{
			return InA->GetDisplayName().CompareTo(InB->GetDisplayName()) > 0;
		});

	const TSharedRef<FNavigationToolAvaSequence> SharedThisRef = SharedThis(this);

	for (const TWeakObjectPtr<UAvaSequence>& SequenceWeak : ChildSequences)
	{
		const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolAvaSequence>(Provider
			, SharedThisRef, SequenceWeak.Get());
		OutChildren.Add(NewItem);
		if (bRecursive)
		{
			NewItem->FindChildren(OutChildren, bRecursive);
		}
	}
}

void FNavigationToolAvaSequence::GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies)
{
	FNavigationToolSequence::GetItemProxies(OutItemProxies);
}

bool FNavigationToolAvaSequence::CanRename() const
{
	return IsValid(GetAvaSequence());
}

bool FNavigationToolAvaSequence::Rename(const FString& InName)
{
	UAvaSequence* const UnderlyingSequence = GetAvaSequence();
	if (!IsValid(UnderlyingSequence))
	{
		return false;
	}

	bool bRenamed = false;

	if (!InName.Equals(UnderlyingSequence->GetLabel().ToString(), ESearchCase::CaseSensitive))
	{
		const FScopedTransaction Transaction(LOCTEXT("AvaSequenceRename", "Rename Sequence"));

		UnderlyingSequence->Modify();
		UnderlyingSequence->SetLabel(FName(InName));

		Tool.NotifyToolItemRenamed(SharedThis(this));

		bRenamed = true;
	}

	return bRenamed;
}

bool FNavigationToolAvaSequence::CanDelete() const
{
	return IsValid(GetAvaSequence());
}

bool FNavigationToolAvaSequence::Delete()
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return false;
	}

	UAvaSequence* const AvaSequence = GetAvaSequence();
	if (!IsValid(AvaSequence))
	{
		return false;
	}

	const TSharedPtr<FAvaSequencer> AvaSequencer = StaticCastSharedPtr<FAvaSequencer>(FAvaSequencerUtils::GetAvaSequencer(Sequencer.ToSharedRef()));
	if (!AvaSequencer.IsValid())
	{
		return false;
	}

	AvaSequencer->DeleteSequences({ AvaSequence });

	return true;
}

FText FNavigationToolAvaSequence::GetDisplayName() const
{
	UAvaSequence* const AvaSequence = GetAvaSequence();
	if (IsValid(AvaSequence))
	{
		return AvaSequence->GetDisplayName();
	}
	return FText::GetEmpty();
}

FSlateIcon FNavigationToolAvaSequence::GetIcon() const
{
	return FSlateIcon(FAvaEditorCoreStyle::Get().GetStyleSetName(), TEXT("Icons.MotionDesign"));
}

FSlateColor FNavigationToolAvaSequence::GetIconColor() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return FStyleColors::Foreground;
	}

	const UMovieSceneSequence* const RootSequence = Sequencer->GetRootMovieSceneSequence();
	if (!IsValid(RootSequence))
	{
		return FStyleColors::Foreground;
	}

	if (GetAvaSequence() == RootSequence)
	{
		return FStyleColors::AccentGreen;
	}

	return FStyleColors::Foreground;
}

void FNavigationToolAvaSequence::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolAvaSequence::OnDoubleClick()
{
	UAvaSequence* const AvaSequence = GetAvaSequence();
	if (!IsValid(AvaSequence))
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<IAvaSequencer> AvaSequencer = FAvaSequencerUtils::GetAvaSequencer(Sequencer.ToSharedRef());
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	AvaSequencer->SetViewedSequence(AvaSequence);
}

UAvaSequence* FNavigationToolAvaSequence::GetAvaSequence() const
{
	return Cast<UAvaSequence>(GetSequence());
}

FNavigationToolItemId FNavigationToolAvaSequence::CalculateItemId() const
{
	return FNavigationToolItemId(GetParent(), GetAvaSequence());
}

TOptional<FColor> FNavigationToolAvaSequence::GetColor() const
{
	return Tool.FindItemColor(SharedThis(const_cast<FNavigationToolAvaSequence*>(this)));
}

void FNavigationToolAvaSequence::SetColor(const TOptional<FColor>& InColor)
{
	Tool.SetItemColor(SharedThis(this), InColor.Get(FColor()));
}

} // UE::Sequencer::NavigationTool

#undef LOCTEXT_NAMESPACE
