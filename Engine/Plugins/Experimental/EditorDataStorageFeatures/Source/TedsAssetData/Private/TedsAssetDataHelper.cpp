// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsAssetDataHelper.h"

#include "AssetRegistry/AssetData.h"
#include "AssetThumbnail.h"
#include "ContentBrowserModule.h"
#include "Experimental/ContentBrowserExtensionUtils.h"
#include "Fonts/SlateFontInfo.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Styling/AppStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleDefaults.h"
#include "Templates/UnrealTemplate.h"
#include "Types/SlateStructs.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataStructs.h"
#include "TedsAssetDataStyle.h"
#include "TedsAssetDataWidgetColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/WidgetPurposeColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TedsAssetDataHelpers"

namespace TedsAssetDataHelper
{
	namespace MetaDataNames
	{
		static const FLazyName ThumbnailStatus("bAllowAssetStatusThumbnailOverlay");
		static const FLazyName ThumbnailFadeIn("bAllowFadeIn");
		static const FLazyName ThumbnailHintText("bAllowHintText");
		static const FLazyName ThumbnailRealTimeOnHovered("bAllowRealTimeOnHovered");
		static const FLazyName ThumbnailSizeOffset("ThumbnailSizeOffset");
		static const FLazyName ThumbnailCanDisplayEditModePrimitiveTools("CanDisplayEditModePrimitiveTools");

		FName GetThumbnailStatusMetaDataName() { return ThumbnailStatus; }
		FName GetThumbnailFadeInMetaDataName() { return ThumbnailFadeIn; }
		FName GetThumbnailHintTextMetaDataName() { return ThumbnailHintText; }
		FName GetThumbnailRealTimeOnHoveredMetaDataName() { return ThumbnailRealTimeOnHovered; }
		FName GetThumbnailSizeOffsetMetaDataName() { return ThumbnailSizeOffset; }
		FName GetThumbnailCanDisplayEditModePrimitiveTools() { return ThumbnailCanDisplayEditModePrimitiveTools; }
	}

	namespace TableView
	{
		static FLazyName TableViewerWidgetTableName("Editor_TableViewerWidgetTable");

		FName GetWidgetTableName() { return TableViewerWidgetTableName; }
	}

	FString RemoveSlashFromStart(const FString& InStringToModify)
	{
		FString StringToReturn = InStringToModify;
		int32 StartingSlashToRemoveIndex = INDEX_NONE;

		for (int32 Index = 0; Index < StringToReturn.Len(); ++Index)
		{
			if (StringToReturn[Index] == TEXT('/'))
			{
				// Add 1 since we later use RightChop which use the count and not the index
				StartingSlashToRemoveIndex = Index + 1;
			}
			else
			{
				break;
			}
		}

		if (StartingSlashToRemoveIndex != INDEX_NONE)
		{
			StringToReturn = StringToReturn.RightChop(StartingSlashToRemoveIndex);
		}

		return StringToReturn;
	}

	FString RemoveAllFromLastSlash(const FString& InStringToModify)
	{
		int32 LastSlashToRemoveIndex = INDEX_NONE;
		InStringToModify.FindLastChar(TEXT('/'), LastSlashToRemoveIndex);

		if (LastSlashToRemoveIndex != INDEX_NONE)
		{
			return InStringToModify.Left(LastSlashToRemoveIndex);
		}

		return InStringToModify;
	}

	const FSlateBrush* GetFolderIconBrush(EFolderType FolderType)
	{
		switch (FolderType)
		{
			case EFolderType::Developer:
				return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedDeveloper")));

			case EFolderType::PluginRoot:
				return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedPluginRoot")));

			// TODO: Cpp and Virtual are not currently checked, see TedsAssetData PopulatePathDataTableRow for more info
			case EFolderType::Code:
				return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedCode")));

			case EFolderType::CustomVirtual:
				return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.AssetTreeFolderClosedVirtual")));

			case EFolderType::Normal:
			default:
				return FAppStyle::GetBrush(FName(TEXT("ContentBrowser.ColumnViewFolderIcon")));
		}
	}

	float ThumbnailSizeToBoxSize(EThumbnailSize InThumbnailSize, ETableViewMode::Type InViewType)
	{
		const bool bTile = (InViewType == ETableViewMode::Tile);
		switch (InThumbnailSize)
		{
		case EThumbnailSize::Tiny:   return bTile ? 64.f : 16.f;
		case EThumbnailSize::Small:  return bTile ? 80.f : 24.f;
		case EThumbnailSize::Medium: return bTile ? 96.f : 32.f;
		case EThumbnailSize::Large:  return bTile ? 112.f : 48.f;
		case EThumbnailSize::XLarge: return bTile ? 128.f : 64.f;
		case EThumbnailSize::Huge:   return bTile ? 136.f : 80.f;
		default:                     return bTile ? 96.f : 32.f;
		}
	}

	FMargin ThumbnailSizeToPadding(EThumbnailSize InThumbnailSize)
	{
		constexpr float ListViewThumbnailPadding = 2.f;
		return InThumbnailSize == EThumbnailSize::Tiny ? FMargin(0.f) : FMargin(0.f, ListViewThumbnailPadding);
	}

	FText ThumbnailSizeToDisplayName(EThumbnailSize InThumbnailSize)
	{
		switch (InThumbnailSize)
		{
		case EThumbnailSize::Tiny:   return LOCTEXT("TinyThumbnailSize", "Tiny");
		case EThumbnailSize::Small:  return LOCTEXT("SmallThumbnailSize", "Small");
		case EThumbnailSize::Medium: return LOCTEXT("MediumThumbnailSize", "Medium");
		case EThumbnailSize::Large:  return LOCTEXT("LargeThumbnailSize", "Large");
		case EThumbnailSize::XLarge: return LOCTEXT("XLargeThumbnailSize", "X Large");
		case EThumbnailSize::Huge:   return LOCTEXT("HugeThumbnailSize", "Huge");
		default:                     return FText::GetEmpty();
		}
	}

}

namespace UE::TedsAssetData::Private
{
	const ISlateStyle* GetStyleSet()
	{
		return FSlateStyleRegistry::FindSlateStyle(FTedsAssetDataStyle::GetTedsAssetDataStyleSetName());
	}

	FSlateFontInfo StyleFont(FName StyleName)
	{
		if (const ISlateStyle* Style = GetStyleSet())
		{
			return Style->GetFontStyle(ISlateStyle::Join(StyleName, ".AssetFont"));
		}
		return FStyleDefaults::GetFontInfo(10);
	}

	FSlateColor StyleColor(FName StyleName, const ANSICHAR* Key, const FSlateColor& Default)
	{
		const ISlateStyle* Style = GetStyleSet();
		return Style ? Style->GetSlateColor(ISlateStyle::Join(StyleName, Key), nullptr, Default) : Default;
	}

	FMargin StyleMargin(FName StyleName, const ANSICHAR* Key, const FMargin& Default)
	{
		const ISlateStyle* Style = GetStyleSet();
		return Style ? Style->GetMargin(ISlateStyle::Join(StyleName, Key), nullptr, Default) : Default;
	}

	float StyleFloat(FName StyleName, const ANSICHAR* Key, float Default)
	{
		const ISlateStyle* Style = GetStyleSet();
		return Style ? Style->GetFloat(ISlateStyle::Join(StyleName, Key), nullptr, Default) : Default;
	}

	bool IsAssetTagDisplayed(const UE::Editor::AssetData::FItemAttributeMetadata& Metadata)
	{
		return Metadata.TagType != UObject::FAssetRegistryTag::TT_Hidden && !Metadata.DisplayName.IsEmpty();
	}

	// Structural row builders
	TSharedRef<SWidget> MakeValueRowImpl(
		const TAttribute<FText>& Value,
		const TAttribute<FSlateFontInfo>& Font,
		const TAttribute<FSlateColor>& ValueColor,
		const TAttribute<FMargin>& ValuePadding)
	{
		return SNew(SBox)
			.Padding(ValuePadding)
			[
				SNew(STextBlock)
				.Font(Font)
				.ColorAndOpacity(ValueColor)
				.Text(Value)
				.ToolTipText(Value)
			];
	}

	TSharedRef<SWidget> MakeIconValueRowImpl(
		const FSlateBrush* Icon,
		const FSlateColor& IconColor,
		const TAttribute<FText>& Value,
		const TAttribute<FSlateFontInfo>& Font,
		const TAttribute<FSlateColor>& TextColor,
		const TAttribute<FOptionalSize>& IconExtent,
		const TAttribute<FMargin>& LabelPadding)
	{
		return SNew(SBox)
			.Padding(LabelPadding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(FMargin(0.0f, 0.0f, 4.f, 0.0f))
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(IconExtent)
					.HeightOverride(IconExtent)
					[
						SNew(SImage)
						.Image(Icon)
						.ColorAndOpacity(IconColor)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(FMargin(0.0f, 0.0f, 4.f, 0.0f))
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(Font)
					.ColorAndOpacity(TextColor)
					.Text(Value)
				]
			];
	}

	TSharedRef<SWidget> MakeIconOverlayValueRowImpl(
		const FSlateBrush* Icon,
		const FSlateBrush* Overlay,
		const FSlateColor& IconColor,
		const TAttribute<FText>& Value,
		const TAttribute<FSlateFontInfo>& Font,
		const TAttribute<FSlateColor>& TextColor,
		const TAttribute<FOptionalSize>& IconExtent,
		const TAttribute<FMargin>& LabelPadding)
	{
		const TSharedRef<SOverlay> IconStack = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SImage)
				.Image(Icon)
				.ColorAndOpacity(IconColor)
			];

		if (Overlay)
		{
			IconStack->AddSlot()
			[
				SNew(SImage)
				.Image(Overlay)
			];
		}

		return SNew(SBox)
			.Padding(LabelPadding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(IconExtent)
					.HeightOverride(IconExtent)
					[
						IconStack
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(Font)
					.ColorAndOpacity(TextColor)
					.Text(Value)
				]
			];
	}

	TSharedRef<SWidget> MakeLabelValueRowImpl(
		const FText& Label,
		const TAttribute<FText>& Value,
		EOrientation Orientation,
		const TAttribute<FSlateFontInfo>& Font,
		const TAttribute<FSlateColor>& LabelColor,
		const TAttribute<FSlateColor>& ValueColor,
		const TAttribute<FMargin>& LabelPadding,
		const TAttribute<FMargin>& ValuePadding)
	{
		const TSharedRef<STextBlock> LabelBlock = SNew(STextBlock)
			.Font(Font)
			.ColorAndOpacity(LabelColor)
			.Text(FText::Format(LOCTEXT("AssetCellLabelFormat", "{0}:"), Label));

		const TSharedRef<STextBlock> ValueBlock = SNew(STextBlock)
			.Font(Font)
			.ColorAndOpacity(ValueColor)
			.Text(Value);

		if (Orientation == Orient_Vertical)
		{
			const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
			Box->AddSlot()
			.AutoHeight()
			.Padding(LabelPadding)[ 
				LabelBlock
			];
			Box->AddSlot()
			.AutoHeight()
			.Padding(ValuePadding)[ 
				ValueBlock
			];
			return Box;
		}

		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		Box->AddSlot()
		.AutoWidth()
		.Padding(LabelPadding)
		[
			LabelBlock
		];
		Box->AddSlot()
		.AutoWidth()
		.Padding(ValuePadding)[ 
			ValueBlock
		];
		return Box;
	}

	// Label+value
	TSharedRef<SWidget> MakeLabelValueRow(const FText& Label, const TAttribute<FText>& Value, FName StyleName, EOrientation Orientation)
	{
		return MakeLabelValueRowImpl(Label, Value, Orientation,
			StyleFont(StyleName),
			StyleColor(StyleName, ".LabelColor", FTedsAssetDataStyle::GetDefaultLabelColor()),
			StyleColor(StyleName, ".ValueColor", FTedsAssetDataStyle::GetDefaultValueColor()),
			StyleMargin(StyleName, ".LabelPadding", FTedsAssetDataStyle::GetDefaultLabelPadding()),
			StyleMargin(StyleName, ".ValuePadding", FTedsAssetDataStyle::GetDefaultValuePadding()));
	}
}

namespace UE::TedsAssetData
{
	namespace AssetWidgetFactoryHelper
	{
		UE::Editor::DataStorage::RowHandle FindTooltipPurpose(UE::Editor::DataStorage::IUiProvider& DataStorageUi)
		{
			using namespace UE::Editor::DataStorage;
			return DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("General", "Cell", "Tooltip").GeneratePurposeID());
		}
	}
}

namespace TedsAssetDataHelper
{
	using namespace UE::TedsAssetData::Private;
	using UE::TedsAssetData::FTedsAssetDataStyle;

	TSharedRef<SWidget> MakeHorizontalLabelValueRow(const FText& Label, const TAttribute<FText>& Value, FName StyleName)
	{
		return MakeLabelValueRow(Label, Value, StyleName, Orient_Horizontal);
	}

	TSharedRef<SWidget> MakeVerticalLabelValueRow(const FText& Label, const TAttribute<FText>& Value, FName StyleName)
	{
		return MakeLabelValueRow(Label, Value, StyleName, Orient_Vertical);
	}

	TSharedRef<SWidget> MakeValueRow(const TAttribute<FText>& Value, FName StyleName)
	{
		return MakeValueRowImpl(Value,
			StyleFont(StyleName),
			StyleColor(StyleName, ".ValueColor", FTedsAssetDataStyle::GetDefaultValueColor()),
			StyleMargin(StyleName, ".ValuePadding", FTedsAssetDataStyle::GetDefaultValuePadding()));
	}

	TSharedRef<SWidget> MakeIconValueRow(const FSlateBrush* Icon, const FSlateColor& IconColor, const TAttribute<FText>& Value, FName StyleName)
	{
		return MakeIconValueRowImpl(Icon, IconColor, Value,
			StyleFont(StyleName),
			StyleColor(StyleName, ".LabelColor", FTedsAssetDataStyle::GetDefaultLabelColor()),
			FOptionalSize(StyleFloat(StyleName, ".IconSize", FTedsAssetDataStyle::GetDefaultIconSize())),
			StyleMargin(StyleName, ".LabelPadding", FTedsAssetDataStyle::GetDefaultLabelPadding()));
	}

	TSharedRef<SWidget> MakeIconOverlayValueRow(const FSlateBrush* Icon, const FSlateBrush* Overlay, const FSlateColor& IconColor, const TAttribute<FText>& Value, FName StyleName)
	{
		return MakeIconOverlayValueRowImpl(Icon, Overlay, IconColor, Value,
			StyleFont(StyleName),
			StyleColor(StyleName, ".LabelColor", FTedsAssetDataStyle::GetDefaultLabelColor()),
			FOptionalSize(StyleFloat(StyleName, ".IconSize", FTedsAssetDataStyle::GetDefaultIconSize())),
			StyleMargin(StyleName, ".LabelPadding", FTedsAssetDataStyle::GetDefaultLabelPadding()));
	}

	FText GetAssetTagDisplayValue(const UE::Editor::AssetData::FItemAttributeMetadata& Metadata, const FText& Value)
	{
		if (!IsAssetTagDisplayed(Metadata) || Value.IsEmpty())
		{
			return FText::GetEmpty();
		}

		if (Metadata.Suffix.IsEmpty())
		{
			return Value;
		}
		return FText::Format(LOCTEXT("DisplayTagSuffixFmt", "{0} {1}"), Value, Metadata.Suffix);
	}

	FText GetAssetTagDisplayValue(const UE::Editor::AssetData::FItemAttributeMetadata& Metadata, const FString& RawValue, const FAssetData& AssetData, FName TagName)
	{
		if (!IsAssetTagDisplayed(Metadata))
		{
			return FText::GetEmpty();
		}

		FText Value;
		if (!FTextStringHelper::IsComplexText(*RawValue) || !FTextStringHelper::ReadFromBuffer(*RawValue, Value))
		{
			Value = UE::Editor::ContentBrowser::ExtensionUtils::FormatAssetTagValueForDisplay(Metadata.TagType, Metadata.DisplayFlags, RawValue, AssetData, TagName);
		}
		return GetAssetTagDisplayValue(Metadata, Value);
	}
}

#undef LOCTEXT_NAMESPACE


