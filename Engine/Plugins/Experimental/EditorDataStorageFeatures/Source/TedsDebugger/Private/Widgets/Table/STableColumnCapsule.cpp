// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/STableColumnCapsule.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Internationalization/Text.h"
#include "Mass/EntityRelations.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/Class.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TableColumnCapsule"

namespace UE::Editor::DataStorage::Debug
{
	void STableColumnCapsule::Construct(const FArguments& InArgs, const UScriptStruct* ColumnType, EState State)
	{
		const FCapsuleStyle Style = GetCapsuleStyle(ColumnType);

		// A column both tables have says nothing about how they differ, so it keeps its shape but drops out of the foreground.
		const bool bIsShared = State == EState::Shared;
		const FSlateColor Accent = bIsShared ? FSlateColor::UseSubduedForeground() : Style.Accent;
		const FSlateColor Outline = bIsShared ? FStyleColors::Secondary : Style.Accent;
		CapsuleBrush = FSlateRoundedBoxBrush(FStyleColors::Header, CapsuleCornerRadius, Outline, CapsuleOutlineWidth);

		// The object name of a script struct drops the F, so the C++ name has to be asked for separately.
		const FText CppName = FText::FromString(ColumnType->GetStructCPPName());
		const FText Description = ColumnUtils::GetColumnDescription(ColumnType, ColumnUtils::EDescriptionLineBreaks::Collapse);
		const FText StateDescription = GetStateDescription(State);

		FTextBuilder TooltipBuilder;
		TooltipBuilder.AppendLine(CppName);
		TooltipBuilder.AppendLine(Style.Description);
		if (!StateDescription.IsEmpty())
		{
			TooltipBuilder.AppendLine(StateDescription);
		}
		if (!Description.IsEmpty())
		{
			TooltipBuilder.AppendLine();
			TooltipBuilder.AppendLine(Description);
		}

		TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
		if (const FSlateBrush* Marker = GetStateMarker(State))
		{
			// Gained and lost are told apart by the color behind the glyph, since a plus and a minus are a thin line apart.
			MarkerBrush = FSlateRoundedBoxBrush(GetStateMarkerBackground(State), MarkerCornerRadius);
			Content->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, MarkerToIconSpacing, 0.0f)
				[
					SNew(SBorder)
					.BorderImage(&MarkerBrush)
					.Padding(MarkerPadding)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.DesiredSizeOverride(FVector2D(MarkerSize, MarkerSize))
						.ColorAndOpacity(FStyleColors::White)
						.Image(Marker)
					]
				];
		}
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.DesiredSizeOverride(FVector2D(IconSize, IconSize))
				.ColorAndOpacity(Accent)
				.Image(Style.Icon)
			];
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(IconToNameSpacing, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(ColumnType->GetDisplayNameText())
				.ColorAndOpacity(bIsShared ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground())
			];

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(&CapsuleBrush)
			.Padding(CapsulePadding)
			.ToolTipText(TooltipBuilder.ToText())
			[
				Content
			]
		];
	}

	STableColumnCapsule::FCapsuleStyle STableColumnCapsule::GetCapsuleStyle(const UScriptStruct* ColumnType)
	{
		// A generated column keeps the template it came from as its super struct, so the template still answers for its kind.
		const bool bIsRelation = ColumnType->IsChildOf(FMassRelation::StaticStruct());
		const bool bIsTag = ColumnType->IsChildOf(FEditorDataStorageTag::StaticStruct());
		const bool bIsDynamic = ColumnUtils::IsDerivedFromDynamicTemplate(ColumnType);

		// Each dynamic kind sits one step around the color wheel from its base kind, so the two read as related but distinct.
		FCapsuleStyle Style;
		if (bIsRelation)
		{
			Style.Icon = FAppStyle::GetBrush("Icons.Link");
			Style.Accent = FStyleColors::AccentOrange;
			Style.Description = LOCTEXT("RelationTagColumn", "Relation tag, marks the rows of one relation.");
		}
		else if (bIsTag && bIsDynamic)
		{
			Style.Icon = FAppStyle::GetBrush("Icons.TagCollection");
			Style.Accent = FStyleColors::AccentYellow;
			Style.Description = LOCTEXT("DynamicTagColumn", "Tag generated from a template, carries no data of its own.");
		}
		else if (bIsTag)
		{
			Style.Icon = FAppStyle::GetBrush("Icons.Tag");
			Style.Accent = FStyleColors::AccentGreen;
			Style.Description = LOCTEXT("TagColumn", "Tag, carries no data of its own.");
		}
		else if (bIsDynamic)
		{
			Style.Icon = FAppStyle::GetBrush("Icons.Duplicate");
			Style.Accent = FStyleColors::AccentPurple;
			Style.Description = LOCTEXT("DynamicDataColumn", "Data column generated from a template.");
		}
		else
		{
			Style.Icon = FAppStyle::GetBrush("Icons.Details");
			Style.Accent = FStyleColors::AccentBlue;
			Style.Description = LOCTEXT("DataColumn", "Data column.");
		}
		return Style;
	}

	const FSlateBrush* STableColumnCapsule::GetStateMarker(EState State)
	{
		const FSlateBrush* Marker = nullptr;
		if (State == EState::Added)
		{
			Marker = FAppStyle::GetBrush("Icons.Plus");
		}
		else if (State == EState::Removed)
		{
			Marker = FAppStyle::GetBrush("Icons.Minus");
		}
		return Marker;
	}

	FSlateColor STableColumnCapsule::GetStateMarkerBackground(EState State)
	{
		return State == EState::Removed ? FStyleColors::AccentRed : FStyleColors::AccentGreen;
	}

	FText STableColumnCapsule::GetStateDescription(EState State)
	{
		FText Description;
		switch (State)
		{
		case EState::Shared:
			Description = LOCTEXT("SharedColumn", "The first selected table has this column too.");
			break;
		case EState::Added:
			Description = LOCTEXT("AddedColumn", "Not on the first selected table.");
			break;
		case EState::Removed:
			Description = LOCTEXT("RemovedColumn", "On the first selected table but not on this one.");
			break;
		default:
			break;
		}
		return Description;
	}
} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
