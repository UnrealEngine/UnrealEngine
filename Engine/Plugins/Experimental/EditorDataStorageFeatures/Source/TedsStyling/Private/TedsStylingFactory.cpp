// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsStylingFactory.h"

#include "Columns/TedsStylingColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Fonts/SlateFontInfo.h"
#include "HAL/IConsoleManager.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

#define LOCTEXT_NAMESPACE "TedsStylingFactory"

namespace UE::TedsStylingFactory::Local
{
	static const FName TableName("Editor_StyleTable");
	
	static FAutoConsoleCommand RegisterStylesCommand
	(
		TEXT("TEDS.Feature.AddSlateStyleRows"),
		TEXT("Add all slate styles found in all registered stylesheets to TEDS"),
		FConsoleCommandDelegate::CreateLambda([]() { UTedsStylingFactory::RegisterAllKnownStyles(); })
	);

}

void UTedsStylingFactory::RegisterTables(IEditorDataStorageProvider& DataStorage)
{
	DataStorage.RegisterTable(TTypedElementColumnTypeList<FNameColumn>(), UE::TedsStylingFactory::Local::TableName);
}

void UTedsStylingFactory::RegisterWidgetPurposes(IEditorDataStorageUiProvider& DataStorageUi) const
{
	DataStorageUi.RegisterWidgetPurpose(FName(TEXT("SlateGallery.Color")), IEditorDataStorageUiProvider::EPurposeType::UniqueByName,
	LOCTEXT("SlateGalleryColorPurpose", "Specific purpose display a color in the slate gallery."));
	
	DataStorageUi.RegisterWidgetPurpose(FName(TEXT("SlateGallery.Icons")), IEditorDataStorageUiProvider::EPurposeType::UniqueByName,
	LOCTEXT("SlateGalleryIconsPurpose", "Specific purpose display Icons in the slate gallery."));
	
	DataStorageUi.RegisterWidgetPurpose(FName(TEXT("SlateGallery.Font")), IEditorDataStorageUiProvider::EPurposeType::UniqueByName,
	LOCTEXT("SlateGalleryFontsPurpose", "Specific purpose display Fonts in the slate gallery."));
}

void UTedsStylingFactory::RegisterAllKnownStyles()
{
	using namespace UE::Editor::DataStorage;
	IEditorDataStorageProvider* Interface = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);

	auto RegisterBrushesForStyle = [Interface](const ISlateStyle& Style)
	{
		// Get all styles belonging to this styleset
		TSet<FName> StyleKeys = Style.GetStyleKeys();
		const TSet<FName>& WidgetStyleNames = Style.GetWidgetStyleNames();

		static auto IsValidBrush = [](const FSlateBrush* Brush, const ISlateStyle& Style)
		{
			if (Brush == Style.GetDefaultBrush() || Brush->GetResourceName() == Style.GetDefaultBrush()->GetResourceName())
			{
				return false;
			}

			if (Brush->GetResourceName().IsNone())
			{
				return false;
			}

			return true;
		};

		for (const FName& StyleKey : StyleKeys)
		{
			// Since there is no way to check which type of style a specific key is, we just go through each one by one and check for now
			// This is not the most performant and can be improved in the future by exposing more internals from ISlateStyle if needed
			// We also only support brushes and colors currently

			// Check if this style key is a brush
			if (const FSlateBrush* Brush = Style.GetBrush(StyleKey))
			{
				if (IsValidBrush(Brush, Style))
				{
					RegisterBrush(Interface, StyleKey, Brush, Style);
					continue;
				}
			}

			// Check if this style key is a color
			FSlateColor Color = Style.GetSlateColor(StyleKey);
				
			if (Color != FStyleDefaults::GetSlateColor())
			{
				RegisterColor(Interface, StyleKey, Color, Style);
				continue;
			}

			FSlateFontInfo Font = Style.GetFontStyle(StyleKey);

			if (Font != FStyleDefaults::GetFontInfo())
			{
				RegisterFont(Interface, StyleKey, Font, Style);
				continue;
			}

			// Ignore Float, Vector, Margin and LinearColor for now but still early out if we detect them to skip expensive widget style code
			{
				float FloatValue = Style.GetFloat(StyleKey);
				FVector2D VectorValue = Style.GetVector(StyleKey);
				FMargin MarginValue = Style.GetMargin(StyleKey);
				FLinearColor ColorValue = Style.GetColor(StyleKey);
				
				if (FloatValue != FStyleDefaults::GetFloat() || VectorValue != FStyleDefaults::GetVector2D() ||
					MarginValue != FStyleDefaults::GetMargin() || ColorValue != FStyleDefaults::GetColor())
				{
					continue;
				}
			}

			// Check if this key is any of the known widget styles
			for (const FName& WidgetStyleName : WidgetStyleNames)
			{
				if (const FSlateWidgetStyle* WidgetStyle =
						Style.GetWidgetStyle(WidgetStyleName, StyleKey, nullptr, nullptr, false))
				{
					RegisterWidgetStyle(Interface, WidgetStyleName, WidgetStyle, StyleKey, Style);
				}
			}
			
		}
	};

	// Iterate all known style sheets and register all their members
	FSlateStyleRegistry::IterateAllStyles(
		[RegisterBrushesForStyle](const ISlateStyle& Style)
		{
			RegisterBrushesForStyle(Style);
			return true;
		}
	);
}

void UTedsStylingFactory::RegisterBrush(IEditorDataStorageProvider* DataStorage, const FName& StyleName, const FSlateBrush* Brush, const ISlateStyle& OwnerStyle)
{
	// We currently don't store the FSlateBrush* itself to avoid storing a raw pointer that we can query on demand anyways in case we want to support
	// swapping brushes or unloading styles on demand in the future
	const UE::Editor::DataStorage::RowHandle Row = AddOrGetStyleRow(DataStorage, StyleName, OwnerStyle);
	
	if (DataStorage->IsRowAssigned(Row))
	{
		const FName ResourceName = Brush->GetResourceName();

		if (ResourceName != NAME_None)
		{
			DataStorage->AddColumn(Row, FSlateStylePathColumn{.StylePath = ResourceName});
		}

		if (Brush->GetDrawType() == ESlateBrushDrawType::Image)
		{
			DataStorage->AddColumn<FSlateStyleTag>(Row, "Icon");
		}

		if (!Brush->GetImageSize().IsZero())
		{
			DataStorage->AddColumn(Row, FIconSizeColumn{.IconSize = Brush->GetImageSize()});
		}

		DataStorage->AddColumn<FSlateStyleTag>(Row, "Brush");
	}
}

void UTedsStylingFactory::RegisterColor(IEditorDataStorageProvider* DataStorage, const FName& StyleName, const FSlateColor& Color,
	const ISlateStyle& OwnerStyle)
{
	const UE::Editor::DataStorage::RowHandle Row = AddOrGetStyleRow(DataStorage, StyleName, OwnerStyle);

	// Check if the StyleName starts with "Color" to see if it is a Default color
	const FString DisplayName = FName::NameToDisplayString(StyleName.ToString().Replace(TEXT("."), TEXT("")), false);
	
	if (DataStorage->IsRowAssigned(Row))
	{
		DataStorage->AddColumn(Row, FSlateColorColumn{.Color = Color});
		DataStorage->AddColumn<FSlateStyleTag>(Row, "Color");
		DataStorage->AddColumn(Row, FDisplayNameColumn
			{ 
				.DisplayName = DisplayName.StartsWith("Colors") ? FText::FromString(DisplayName.RightChop(7)) : FText::FromString(DisplayName)
			});
		
		if (DisplayName.StartsWith("Colors"))
		{
			DataStorage->AddColumn<FStyleColorTag>(Row);
		}
	}
}

void UTedsStylingFactory::RegisterFont(IEditorDataStorageProvider* DataStorage, const FName& StyleName, const FSlateFontInfo& Font,
	const ISlateStyle& OwnerStyle)
{
	const UE::Editor::DataStorage::RowHandle Row = AddOrGetStyleRow(DataStorage, StyleName, OwnerStyle);
	
	if (DataStorage->IsRowAssigned(Row))
	{
		DataStorage->AddColumn(Row, FSlateFontColumn{.FontInfo = Font});
		DataStorage->AddColumn<FSlateStyleTag>(Row, "Font");
	}
}

void UTedsStylingFactory::RegisterWidgetStyle(IEditorDataStorageProvider* DataStorage, const FName& WidgetStyleName,
	const FSlateWidgetStyle* WidgetStyle, const FName& StyleName, const ISlateStyle& OwnerStyle)
{
	const UE::Editor::DataStorage::RowHandle Row = AddOrGetStyleRow(DataStorage, StyleName, OwnerStyle);
	
	if (DataStorage->IsRowAssigned(Row))
	{
		DataStorage->AddColumn(Row, WidgetStyleName, FSlateWidgetStyleColumn{.WidgetStyle = WidgetStyle});
		DataStorage->AddColumn<FSlateStyleTag>(Row, "WidgetStyle");
	}
}

UE::Editor::DataStorage::RowHandle UTedsStylingFactory::AddOrGetStyleRow(IEditorDataStorageProvider* DataStorage,
                                                                         const FName& StyleName, const ISlateStyle& OwnerStyle)
{
	const FName StyleSetName = OwnerStyle.GetStyleSetName();
	const UE::Editor::DataStorage::FMapKey Key = UE::Editor::DataStorage::FMapKey(ISlateStyle::Join(StyleSetName, TCHAR_TO_ANSI(*StyleName.ToString())));
	UE::Editor::DataStorage::RowHandle Row = DataStorage->LookupMappedRow(Key);

	if (!DataStorage->IsRowAssigned(Row))
	{
		static UE::Editor::DataStorage::RowHandle Table = DataStorage->FindTable(UE::TedsStylingFactory::Local::TableName);
		Row = DataStorage->AddRow(Table);
		DataStorage->MapRow(Key, Row);

		DataStorage->GetColumn<FNameColumn>(Row)->Name = StyleName;
		DataStorage->AddColumn<FSlateStyleSetTag>(Row, StyleSetName);
		DataStorage->AddColumn(Row, FSlateStyleSetColumn{.StyleSetName = StyleSetName});
	}

	return Row;
}

#undef LOCTEXT_NAMESPACE
