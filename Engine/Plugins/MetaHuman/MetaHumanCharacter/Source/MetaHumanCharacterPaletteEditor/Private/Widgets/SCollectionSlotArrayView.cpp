// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SCollectionSlotArrayView.h"

#include "Widgets/SCharacterPartsView.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteEditorLog.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionPipeline.h"

#include "Logging/StructuredLog.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteEditor"

void SCollectionSlotArrayView::Construct(const FArguments& Args)
{
	check(Args._MetaHumanInstance);
	MetaHumanInstance = TStrongObjectPtr(Args._MetaHumanInstance);
	MetaHumanCollection = TStrongObjectPtr(Args._MetaHumanCollection);
	bIsCollectionEditable = Args._IsCollectionEditable;
	OnSelectionChangedDelegate = Args._OnSelectionChanged;
	OnMouseButtonDoubleClickDelegate = Args._OnMouseButtonDoubleClick;
	OnCollectionModifiedDelegate = Args._OnCollectionModified;

	if (!MetaHumanCollection)
	{
		MetaHumanCollection = TStrongObjectPtr(MetaHumanInstance->GetMetaHumanCollection());
		check(MetaHumanCollection);
	}

	TSharedPtr<SVerticalBox> Box;
		
	this->ChildSlot
	[
		SAssignNew(Box, SVerticalBox)
	];

	const UMetaHumanCollectionPipeline* Pipeline = MetaHumanCollection->GetPipeline();
	if (Pipeline)
	{
		TNotNull<const UMetaHumanCharacterPipelineSpecification*> Spec = Pipeline->GetSpecification();
		for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& Slot : Spec->Slots)
		{
			if (!Slot.Value.bVisibleToUser)
			{
				continue;
			}

			Box->AddSlot()
			.AutoHeight()
			.Padding(2)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Slot.Key.ToString()))
			];

			Box->AddSlot()
			.Padding(2)
			[
				SNew(SCharacterPartsView)
				.MetaHumanInstance(Args._MetaHumanInstance)
				.MetaHumanCollection(MetaHumanCollection.Get())
				.IsCollectionEditable(Args._IsCollectionEditable)
				.OnSelectionChanged(Args._OnSelectionChanged)
				.OnMouseButtonDoubleClick(this, &SCollectionSlotArrayView::OnSlotDoubleClick, Slot.Key)
				.OnCollectionModified(Args._OnCollectionModified)
				.VirtualSlotName(Slot.Key)
			];
		}
	}
}

void SCollectionSlotArrayView::WriteItemToCollection(const FMetaHumanPaletteItemKey& OriginalItemKey, const TSharedRef<FMetaHumanCharacterPaletteItem>& ModifiedItem)
{
	if (!bIsCollectionEditable)
	{
		return;
	}

	if (!MetaHumanCollection->TryReplaceItem(OriginalItemKey, ModifiedItem.Get()))
	{
		UE_LOGFMT(LogMetaHumanCharacterPaletteEditor, Error, "Failed to update item {Key} in Collection {Collection}",
			OriginalItemKey.ToDebugString(), MetaHumanCollection->GetPathName());
		return;
	}

	OnCollectionModifiedDelegate.ExecuteIfBound();
}

void SCollectionSlotArrayView::OnSlotDoubleClick(TSharedPtr<FMetaHumanCharacterPaletteItem> Item, FName SlotName)
{
	OnMouseButtonDoubleClickDelegate.ExecuteIfBound(Item, SlotName);
}

#undef LOCTEXT_NAMESPACE
