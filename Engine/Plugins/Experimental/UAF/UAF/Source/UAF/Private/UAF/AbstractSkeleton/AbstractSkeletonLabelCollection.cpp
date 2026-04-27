// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AbstractSkeleton/AbstractSkeletonLabelCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbstractSkeletonLabelCollection)

#if WITH_EDITOR

void UAbstractSkeletonLabelCollection::PostEditUndo()
{
	Super::PostEditUndo();

	OnLabelsChanged();
}

bool UAbstractSkeletonLabelCollection::AddLabel(const FName InLabel)
{
	if (HasLabel(InLabel))
	{
		return false;
	}

	Modify();
	Labels.Add(InLabel);
	OnLabelsChanged();
	
	return true;
}

bool UAbstractSkeletonLabelCollection::MoveLabelBefore(const FName LabelToInsert, const FName ExistingLabel)
{
	if (!HasLabel(ExistingLabel))
	{
		return false;
	}

	Modify();
	Labels.Remove(LabelToInsert);
	const int32 ExistingLabelIndex = Labels.IndexOfByKey(ExistingLabel);
	Labels.Insert(LabelToInsert, ExistingLabelIndex);
	OnLabelsChanged();

	return true;
}

bool UAbstractSkeletonLabelCollection::MoveLabelAfter(const FName LabelToInsert, const FName ExistingLabel)
{
	if (!HasLabel(ExistingLabel))
	{
		return false;
	}

	Modify();
	Labels.Remove(LabelToInsert);
	const int32 ExistingLabelIndex = Labels.IndexOfByKey(ExistingLabel);
	Labels.Insert(LabelToInsert, ExistingLabelIndex + 1);
	OnLabelsChanged();

	return true;
}

bool UAbstractSkeletonLabelCollection::SwapLabels(const FName LabelA, const FName LabelB)
{
	const int32 LabelAIndex = Labels.IndexOfByKey(LabelA);
	const int32 LabelBIndex = Labels.IndexOfByKey(LabelB);

	if (LabelAIndex == INDEX_NONE || LabelBIndex == INDEX_NONE)
	{
		return false;
	}

	Modify();
	Labels.Swap(LabelAIndex, LabelBIndex);
	OnLabelsChanged();

	return true;
}

bool UAbstractSkeletonLabelCollection::RenameLabel(const FName OldLabel, const FName NewLabel)
{
	const int32 OldLabelIndex = Labels.IndexOfByKey(OldLabel);
	if (OldLabelIndex == INDEX_NONE)
	{
		return false;
	}

	if (HasLabel(NewLabel))
	{
		return false;
	}

	Modify();
	Labels[OldLabelIndex] = NewLabel;
	OnLabelsChanged();

	return true;
}

bool UAbstractSkeletonLabelCollection::RemoveLabel(const FName InLabel)
{
	if (!HasLabel(InLabel))
	{
		return false;
	}
	
	Modify();
	Labels.Remove(InLabel);
	OnLabelsChanged();
	
	return true;
}

FDelegateHandle UAbstractSkeletonLabelCollection::RegisterOnLabelsChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate)
{
	return OnLabelsChangedDelegate.Add(InDelegate);
}

bool UAbstractSkeletonLabelCollection::UnregisterOnLabelsChanged(const FDelegateHandle InHandle)
{
	return OnLabelsChangedDelegate.Remove(InHandle);
}

#endif // WITH_EDITOR

bool UAbstractSkeletonLabelCollection::HasLabel(const FName InLabel) const
{
	return Labels.Contains(InLabel);
}

TConstArrayView<FName> UAbstractSkeletonLabelCollection::GetLabels() const
{
	return Labels;
}

void UAbstractSkeletonLabelCollection::OnLabelsChanged() const
{
#if WITH_EDITOR
	OnLabelsChangedDelegate.Broadcast();	
#endif // WITH_EDITOR
}

