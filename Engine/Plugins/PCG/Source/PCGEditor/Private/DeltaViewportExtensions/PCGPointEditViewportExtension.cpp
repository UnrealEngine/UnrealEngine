// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeltaViewportExtensions/PCGPointEditViewportExtension.h"
#include "DeltaViewportExtensions/PCGDeltaViewportExtensionHelpers.h"
#include "SPCGManualEditPanel.h"

#include "PCGComponent.h"
#include "Graph/DataOverride/PCGDataOverrideHelpers.h"
#include "Graph/DataOverride/PCGDataOverridePoints.h"

#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#include "KismetPins/SVectorSlider.h"

#define LOCTEXT_NAMESPACE "PCGPointEditViewportExtension"

namespace PCGPointEditDelta::Constants
{
	constexpr FLinearColor SelectedColor(1.0f, 0.8f, 0.3f, 0.5f);
	constexpr FLinearColor NormalColor(0.75f, 0.45f, 0.0f, 0.3f);
}

TSharedRef<SWidget> FPCGPointEditViewportExtension::CreateWidget(FPCGDeltaViewportCallbacks Callbacks)
{
	CachedCallbacks = MoveTemp(Callbacks);

	return SNew(SVerticalBox)
		// Override checkboxes — which transform components the edit delta writes back
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.MinDesiredWidth(60.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("OverrideLabel", "Override:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() -> ECheckBoxState
				{
					return (bOverridePosition) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
				{
					bOverridePosition = (NewState == ECheckBoxState::Checked);
					UpdateDeltaOverrideFlags();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("OverridePositionCheckbox", "Pos"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() -> ECheckBoxState
				{
					return (bOverrideRotation) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
				{
					bOverrideRotation = (NewState == ECheckBoxState::Checked);
					UpdateDeltaOverrideFlags();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("OverrideRotationCheckbox", "Rot"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() -> ECheckBoxState
				{
					return (bOverrideScale) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
				{
					bOverrideScale = (NewState == ECheckBoxState::Checked);
					UpdateDeltaOverrideFlags();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("OverrideScaleCheckbox", "Sca"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				]
			]
		]
		// Edits list section
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 8.0f, 0.0f, 2.0f)
		[
			SAssignNew(EditListSection, SVerticalBox)
			.Visibility(EVisibility::Collapsed)
			// Header row: "Edits" + "Remove All"
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("EditsHeader", "Edits"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.OnClicked_Lambda([this]() -> FReply
					{
						RemoveAllEdits();
						RefreshLists(CachedContext);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("RemoveAllEditsButton", "Remove All"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					]
				]
			]
			// Edit list view
			+ SVerticalBox::Slot()
			.AutoHeight()
			.MaxHeight(150.0f)
			[
				SAssignNew(EditListView, SListView<TSharedPtr<FPCGPointEditDeltaEntry>>)
				.ListItemsSource(&EditEntries)
				.OnGenerateRow_Lambda([this](TSharedPtr<FPCGPointEditDeltaEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable) -> TSharedRef<ITableRow>
				{
					return OnGenerateEditRow(Entry, OwnerTable);
				})
				.SelectionMode(ESelectionMode::None)
			]
		];
}

void FPCGPointEditViewportExtension::RefreshLists(const FPCGDeltaViewportContext& Context)
{
	CachedContext = Context;

	TArray<TSharedPtr<FPCGPointEditDeltaEntry>> NewEntries;

	if (UPCGComponent* PCGComponent = Context.ActivePCGComponent.Get())
	{
		if (FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer())
		{
			const FConstSharedStruct SharedStruct = DataContainer->Get<FPCGDeltaCollection>(Context.ActiveStorageKey);
			if (const FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<const FPCGDeltaCollection>() : nullptr)
			{
				Collection->ForEachDelta([&NewEntries](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& DeltaValue) -> bool
				{
					if (const FPCGPointEditDelta* EditDelta = DeltaValue.GetPtr<FPCGPointEditDelta>())
					{
						TSharedPtr<FPCGPointEditDeltaEntry> Entry = MakeShared<FPCGPointEditDeltaEntry>();
						Entry->Key = DeltaKey;
						Entry->OriginalElementIndex = EditDelta->ElementIndex;
						Entry->Location = EditDelta->TransformOverride.GetLocation();
						NewEntries.Add(Entry);
					}

					return true;
				});
			}
		}
	}

	bool bListChanged = NewEntries.Num() != EditEntries.Num();
	if (!bListChanged)
	{
		for (int32 i = 0; i < NewEntries.Num(); ++i)
		{
			if (NewEntries[i]->Key != EditEntries[i]->Key
				|| NewEntries[i]->OriginalElementIndex != EditEntries[i]->OriginalElementIndex
				|| !NewEntries[i]->Location.Equals(EditEntries[i]->Location))
			{
				bListChanged = true;
				break;
			}
		}
	}

	// @todo_pcg: Separate data diffing from UI updates. RefreshLists should return whether the list changed,
	// and the caller should handle widget visibility and RequestListRefresh.
	if (bListChanged)
	{
		EditEntries = MoveTemp(NewEntries);

		if (EditListView.IsValid())
		{
			EditListView->RequestListRefresh();
		}
	}

	const bool bHasEdits = EditEntries.Num() > 0;
	if (EditListSection.IsValid())
	{
		EditListSection->SetVisibility(bHasEdits ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
}

FLinearColor FPCGPointEditViewportExtension::GetDisplayColor(const bool bIsSelected) const
{
	return bIsSelected ? PCGPointEditDelta::Constants::SelectedColor : PCGPointEditDelta::Constants::NormalColor;
}

FTransform FPCGPointEditViewportExtension::GetDisplayTransform(const FTransform& SourceElementTransform, const FConstStructView DeltaStruct) const
{
	if (const FPCGPointEditDelta* EditDelta = DeltaStruct.GetPtr<const FPCGPointEditDelta>())
	{
		return EditDelta->TransformOverride;
	}

	return SourceElementTransform;
}

bool FPCGPointEditViewportExtension::MatchesSourceElement(const FTransform& SourceElementTransform, const FConstStructView DeltaStruct, const double SpatialTolerance) const
{
	const FPCGPointEditDelta* EditDelta = DeltaStruct.GetPtr<const FPCGPointEditDelta>();
	if (!EditDelta)
	{
		return false;
	}

	if (!CachedContext.NodeConfiguration)
	{
		return false;
	}

	const FPCGDeltaKey SourceKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
		SourceElementTransform,
		SpatialTolerance,
		CachedContext.NodeConfiguration->bSignaturePosition,
		CachedContext.NodeConfiguration->bSignatureRotation,
		CachedContext.NodeConfiguration->bSignatureScale);

	const FPCGDeltaKey DeltaKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
		EditDelta->OriginalTransform,
		SpatialTolerance,
		CachedContext.NodeConfiguration->bSignaturePosition,
		CachedContext.NodeConfiguration->bSignatureRotation,
		CachedContext.NodeConfiguration->bSignatureScale);

	return SourceKey == DeltaKey;
}

bool FPCGPointEditViewportExtension::ApplyGizmoTransform(const FTransform& NewTransform, TInstancedStruct<FPCGDeltaBase>& DeltaStruct, int32 ElementIndex) const
{
	if (FPCGPointEditDelta* EditDelta = DeltaStruct.GetMutablePtr<FPCGPointEditDelta>())
	{
		EditDelta->TransformOverride = NewTransform;

		return true;
	}

	return false;
}

void FPCGPointEditViewportExtension::CreateNewDelta(
	const FPCGDeltaKey& DeltaKey,
	FPCGDeltaCollection& Collection,
	const FTransform& OriginalTransform,
	const FTransform& NewTransform,
	const FPCGDeltaCreateContext& Context) const
{
	FPCGPointEditDelta NewDelta;
	NewDelta.OriginalTransform = OriginalTransform;
	NewDelta.TransformOverride = NewTransform;
	NewDelta.Bounds = Context.ComponentBounds;
	NewDelta.bOverridePosition = bOverridePosition;
	NewDelta.bOverrideRotation = bOverrideRotation;
	NewDelta.bOverrideScale = bOverrideScale;

	NewDelta.ElementIndex = Context.OriginalElementIndex;

	Collection.Add(DeltaKey, TInstancedStruct<FPCGPointEditDelta>::Make(MoveTemp(NewDelta)));
}

FTransform FPCGPointEditViewportExtension::GetOriginalTransform(const FConstStructView DeltaStruct) const
{
	if (const FPCGPointEditDelta* EditDelta = DeltaStruct.GetPtr<const FPCGPointEditDelta>())
	{
		return EditDelta->OriginalTransform;
	}

	return FTransform::Identity;
}

void FPCGPointEditViewportExtension::HandleDeletePressed()
{
	UPCGComponent* PCGComponent = CachedContext.ActivePCGComponent.Get();
	if (!PCGComponent)
	{
		return;
	}

	FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(CachedContext.ActiveStorageKey);
	FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
	if (!Collection)
	{
		return;
	}

	if (CachedContext.bSelectionActive && CachedContext.SelectionDeltaKey.Hash != 0)
	{
		if (!CachedContext.NodeConfiguration)
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("ConvertEditToDeletion", "PCG Manual Edit: Convert Edit to Deletion"));
		PCGComponent->Modify();

		TInstancedStruct<FPCGDeltaBase>* ExistingDelta = Collection->Find(CachedContext.SelectionDeltaKey);

		FTransform OriginalTransform = CachedContext.SelectionTransform;
		if (ExistingDelta)
		{
			const FConstStructView DeltaView(ExistingDelta->GetScriptStruct(), ExistingDelta->GetMemory());
			OriginalTransform = GetOriginalTransform(DeltaView);
			Collection->Remove(CachedContext.SelectionDeltaKey);
		}

		FPCGPointDeletionDelta DeletionDelta;
		DeletionDelta.OriginalTransform = OriginalTransform;
		DeletionDelta.Bounds = PCGComponent->GetTotalBounds();
		DeletionDelta.ElementIndex = CachedContext.OriginalElementIndex;

		const FPCGDeltaKey DeletionKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
			OriginalTransform,
			CachedContext.NodeConfiguration->SignatureTolerance,
			CachedContext.NodeConfiguration->bSignaturePosition,
			CachedContext.NodeConfiguration->bSignatureRotation,
			CachedContext.NodeConfiguration->bSignatureScale,
			FPCGPointDeletionDelta::GetDeltaNameStatic());

		Collection->Add(DeletionKey, TInstancedStruct<FPCGPointDeletionDelta>::Make(MoveTemp(DeletionDelta)));

		PCG::DeltaViewportExtension::MarkComponentDirty(PCGComponent, DataContainer);

		if (CachedCallbacks.ClearSelection)
		{
			CachedCallbacks.ClearSelection();
		}
	}

	RefreshLists(CachedContext);
}

TSharedRef<ITableRow> FPCGPointEditViewportExtension::OnGenerateEditRow(TSharedPtr<FPCGPointEditDeltaEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	TWeakPtr<FPCGPointEditDeltaEntry> WeakEntry = Entry;
	FPCGDeltaKey EntryKey = Entry->Key;

	return SNew(STableRow<TSharedPtr<FPCGPointEditDeltaEntry>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 1.0f, 2.0f, 1.0f)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(Entry->OriginalElementIndex))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(2.0f, 1.0f)
			[
				SNew(SVectorSlider<double>, /*bIsRotator=*/false, /*InProperty=*/nullptr)
				.VisibleText_0_Lambda([WeakEntry]() -> FString
				{
					TSharedPtr<FPCGPointEditDeltaEntry> Pinned = WeakEntry.Pin();
					return Pinned ? FString::SanitizeFloat(Pinned->Location.X) : FString();
				})
				.VisibleText_1_Lambda([WeakEntry]() -> FString
				{
					TSharedPtr<FPCGPointEditDeltaEntry> Pinned = WeakEntry.Pin();
					return Pinned ? FString::SanitizeFloat(Pinned->Location.Y) : FString();
				})
				.VisibleText_2_Lambda([WeakEntry]() -> FString
				{
					TSharedPtr<FPCGPointEditDeltaEntry> Pinned = WeakEntry.Pin();
					return Pinned ? FString::SanitizeFloat(Pinned->Location.Z) : FString();
				})
				.OnNumericCommitted_Box_0(SVectorSlider<double>::FOnNumericValueCommitted::CreateLambda(
					[this, EntryKey](const double V, ETextCommit::Type) { OnEditComponentCommitted(EntryKey, 0, V); }))
				.OnNumericCommitted_Box_1(SVectorSlider<double>::FOnNumericValueCommitted::CreateLambda(
					[this, EntryKey](const double V, ETextCommit::Type) { OnEditComponentCommitted(EntryKey, 1, V); }))
				.OnNumericCommitted_Box_2(SVectorSlider<double>::FOnNumericValueCommitted::CreateLambda(
					[this, EntryKey](const double V, ETextCommit::Type) { OnEditComponentCommitted(EntryKey, 2, V); }))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(1, 0))
				.ToolTipText(LOCTEXT("SelectEditTooltip", "Select this edited point"))
				.OnClicked_Lambda([this, EntryKey]() -> FReply
				{
					if (CachedCallbacks.SelectElement)
					{
						CachedCallbacks.SelectElement(EntryKey, INDEX_NONE);
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Search"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(1, 0))
				.ToolTipText(LOCTEXT("RemoveEditTooltip", "Remove this edit override"))
				.OnClicked_Lambda([this, EntryKey]() -> FReply
				{
					RemoveEditEntry(EntryKey);
					RefreshLists(CachedContext);
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];
}

void FPCGPointEditViewportExtension::OnEditComponentCommitted(const FPCGDeltaKey& EntryKey, const int32 AxisIndex, const double NewValue)
{
	for (const TSharedPtr<FPCGPointEditDeltaEntry>& Entry : EditEntries)
	{
		if (Entry && Entry->Key == EntryKey)
		{
			Entry->Location[AxisIndex] = NewValue;
			UpdateEditDeltaLocation(EntryKey, Entry->Location);
			return;
		}
	}
}

void FPCGPointEditViewportExtension::UpdateEditDeltaLocation(const FPCGDeltaKey& DeltaKey, const FVector& NewLocation)
{
	UPCGComponent* PCGComponent = CachedContext.ActivePCGComponent.Get();
	if (!PCGComponent)
	{
		return;
	}

	FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(CachedContext.ActiveStorageKey);
	FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
	if (!Collection)
	{
		return;
	}

	TInstancedStruct<FPCGDeltaBase>* DeltaStruct = Collection->Find(DeltaKey);
	if (!DeltaStruct)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("UpdateEditDeltaLocation", "PCG Manual Edit: Update Edit Location"));
	PCGComponent->Modify();

	if (FPCGPointEditDelta* EditDelta = DeltaStruct->GetMutablePtr<FPCGPointEditDelta>())
	{
		EditDelta->TransformOverride.SetLocation(NewLocation);
	}

	PCG::DeltaViewportExtension::MarkComponentDirty(PCGComponent, DataContainer);

	if (CachedCallbacks.SelectElement)
	{
		CachedCallbacks.SelectElement(DeltaKey, INDEX_NONE);
	}
}

void FPCGPointEditViewportExtension::RemoveEditEntry(const FPCGDeltaKey& EntryKey)
{
	UPCGComponent* PCGComponent = CachedContext.ActivePCGComponent.Get();
	if (!PCGComponent)
	{
		return;
	}

	FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(CachedContext.ActiveStorageKey);
	FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
	if (!Collection)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveEditDelta", "PCG Manual Edit: Remove Edit"));
	PCGComponent->Modify();

	Collection->Remove(EntryKey);
	PCG::DeltaViewportExtension::MarkComponentDirty(PCGComponent, DataContainer);
}

void FPCGPointEditViewportExtension::RemoveAllEdits()
{
	UPCGComponent* PCGComponent = CachedContext.ActivePCGComponent.Get();
	if (!PCGComponent)
	{
		return;
	}

	FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(CachedContext.ActiveStorageKey);
	FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
	if (!Collection)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveAllEditDeltas", "PCG Manual Edit: Remove All Edits"));
	PCGComponent->Modify();

	TArray<FPCGDeltaKey> EditKeys;
	Collection->ForEachDelta([&EditKeys](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& DeltaValue) -> bool
	{
		if (DeltaValue.GetPtr<FPCGPointEditDelta>())
		{
			EditKeys.Add(DeltaKey);
		}
		return true;
	});

	for (const FPCGDeltaKey& Key : EditKeys)
	{
		Collection->Remove(Key);
	}

	PCG::DeltaViewportExtension::MarkComponentDirty(PCGComponent, DataContainer);
}

void FPCGPointEditViewportExtension::UpdateDeltaOverrideFlags()
{
	UPCGComponent* PCGComponent = CachedContext.ActivePCGComponent.Get();
	if (!PCGComponent)
	{
		return;
	}

	FPCGSourceDataContainer* DataContainer = PCGComponent->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(CachedContext.ActiveStorageKey);
	FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
	if (!Collection)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("UpdateEditDeltaOverrideFlags", "PCG Manual Edit: Update Override Flags"));
	PCGComponent->Modify();

	const bool bPosition = bOverridePosition;
	const bool bRotation = bOverrideRotation;
	const bool bScale = bOverrideScale;

	bool bModified = false;
	Collection->ForEachDelta([&bModified, bPosition, bRotation, bScale](const FPCGDeltaKey& DeltaKey, TInstancedStruct<FPCGDeltaBase>& DeltaValue) -> bool
	{
		if (FPCGPointEditDelta* EditDelta = DeltaValue.GetMutablePtr<FPCGPointEditDelta>())
		{
			if (EditDelta->bOverridePosition != bPosition || EditDelta->bOverrideRotation != bRotation || EditDelta->bOverrideScale != bScale)
			{
				EditDelta->bOverridePosition = bPosition;
				EditDelta->bOverrideRotation = bRotation;
				EditDelta->bOverrideScale = bScale;
				bModified = true;
			}
		}
		return true;
	});

	if (bModified)
	{
		PCG::DeltaViewportExtension::MarkComponentDirty(PCGComponent, DataContainer);
	}
}

#undef LOCTEXT_NAMESPACE
