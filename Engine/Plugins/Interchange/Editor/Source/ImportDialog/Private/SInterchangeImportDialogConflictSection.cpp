// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogConflictSection.h"

#include "InterchangeImportDialogStyle.h"
#include "InterchangePipelineBase.h"
#include "SInterchangeImportDialogWithPreset.h"

#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	void SInterchangeImportDialogConflictSection::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		SImportDialogSectionBase::Construct(SImportDialogSectionBase::FArguments{}, InOwnerWidgetWeakPtr, InPresetAsset);

		SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SInterchangeImportDialogConflictSection::GetSectionVisibility));

		ChildSlot
		[
			SNew(SExpandableArea)
			.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
			.BodyBorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.HeaderContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Warning"))
					.ColorAndOpacity(FStyleColors::Warning)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &SInterchangeImportDialogConflictSection::GetHeaderText)
					.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalBoldFont"))
				]
			]
			.BodyContent()
			[
				SAssignNew(ConflictRows, SVerticalBox)
			]
		];

		RebuildConflictRows();
	}

	bool SInterchangeImportDialogConflictSection::IsSectionEmpty() const
	{
		return GetConflictCount() == 0;
	}

	void SInterchangeImportDialogConflictSection::SetSearchText(const FText& InSearchText)
	{
		SearchText = InSearchText;
		RebuildConflictRows();
	}

	void SInterchangeImportDialogConflictSection::OnConflictsChanged()
	{
		RebuildConflictRows();
	}

	TSharedRef<SWidget> SInterchangeImportDialogConflictSection::MakeConflictRow(const FInterchangeConflictInfo& ConflictInfo) const
	{
		const FText ConflictDisplayName{ FText::FromString(ConflictInfo.DisplayName) };

		// The conflict struct holds the pipeline without reporting it to the GC, so the button only keeps a weak reference
		const TWeakObjectPtr WeakPipeline{ ConflictInfo.Pipeline.Get() };
		const FGuid ConflictId{ ConflictInfo.UniqueId };

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 5.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Error"))
				.ColorAndOpacity(FStyleColors::Warning)
				.ToolTipText(FText::FromString(ConflictInfo.Description))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(ConflictDisplayName)
				.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
				.ColorAndOpacity(FStyleColors::Warning)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(NSLOCTEXT("ConflictSection", "ConflictSection_Show", "Show Conflict"))
				.IsEnabled_Lambda([OwnerWeak = OwnerWidgetWeakPtr]()
				{
					const FImportDialogWithPresetPtr Owner = OwnerWeak.Pin();
					return Owner.IsValid() && !Owner->HasChanges();
				})
				.ToolTipText_Lambda([OwnerWeak = OwnerWidgetWeakPtr, ConflictDisplayName]()
				{
					const FImportDialogWithPresetPtr Owner = OwnerWeak.Pin();
					if (Owner.IsValid() && Owner->HasChanges())
					{
						return NSLOCTEXT("ConflictSection", "ConflictSection_PendingToolTip", "Apply the pending changes to update this conflict.");
					}
					return FText::Format(NSLOCTEXT("ConflictSection", "ConflictSection_ToolTip", "Show Conflict for {0}"), ConflictDisplayName);
				})
				.OnClicked_Lambda([WeakPipeline, ConflictId]()
				{
					if (UInterchangePipelineBase* Pipeline = WeakPipeline.Get())
					{
						Pipeline->ShowConflictDialog(ConflictId);
					}
					return FReply::Handled();
				})
			];
	}

	void SInterchangeImportDialogConflictSection::RebuildConflictRows()
	{
		if (!ConflictRows.IsValid())
		{
			return;
		}

		ConflictRows->ClearChildren();

		const FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		if (!OwnerWidget.IsValid())
		{
			return;
		}

		const FString SearchStr = SearchText.ToString();

		for (const FInterchangeConflictInfo& ConflictInfo : OwnerWidget->GetConflictInfos())
		{
			if (!SearchStr.IsEmpty() && !ConflictInfo.DisplayName.Contains(SearchStr))
			{
				continue;
			}

			ConflictRows->AddSlot()
			.AutoHeight()
			.Padding(8.f, 2.f)
			[
				MakeConflictRow(ConflictInfo)
			];
		}
	}

	EVisibility SInterchangeImportDialogConflictSection::GetSectionVisibility() const
	{
		return IsSectionEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
	}

	FText SInterchangeImportDialogConflictSection::GetHeaderText() const
	{
		return FText::Format(NSLOCTEXT("ConflictSection", "ConflictSection_Header", "Conflicts ({0})"), GetConflictCount());
	}

	int32 SInterchangeImportDialogConflictSection::GetConflictCount() const
	{
		const FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		return OwnerWidget.IsValid() ? OwnerWidget->GetConflictInfos().Num() : 0;
	}
}
