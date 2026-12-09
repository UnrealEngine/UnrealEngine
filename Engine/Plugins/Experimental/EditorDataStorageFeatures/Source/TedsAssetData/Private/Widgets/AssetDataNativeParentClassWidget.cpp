// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/AssetDataNativeParentClassWidget.h"

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleColors.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDataNativeParentClassWidget)

#define LOCTEXT_NAMESPACE "AssetDataNativeParentClassWidget"

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
//                                   Factory
//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

void UAssetDataNativeParentClassWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetDataNativeParentClassTooltipWidgetConstructor>(
		UE::TedsAssetData::AssetWidgetFactoryHelper::FindTooltipPurpose(DataStorageUi),
		TColumn<FItemStringAttributeColumn_Experimental>("NativeParentClass"));
	DataStorageUi.RegisterWidgetFactory<FDynamicAssetDataColumnBaseWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FItemStringAttributeColumn_Experimental>("NativeParentClass"));
}

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
//                                  Tooltip
//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

FAssetDataNativeParentClassTooltipWidgetConstructor::FAssetDataNativeParentClassTooltipWidgetConstructor()
	: FDynamicAssetDataColumnTooltipWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetDataNativeParentClassTooltipWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	const FName* DynamicTemplate = MatchedDynamicTemplates.Find(FItemStringAttributeColumn_Experimental::StaticStruct());
	if (!DynamicTemplate)
	{
		return SNullWidget::NullWidget;
	}

	const FItemStringAttributeColumn_Experimental* NativeParentCol =
		DataStorage->GetColumn<FItemStringAttributeColumn_Experimental>(TargetRow, *DynamicTemplate);
	if (!NativeParentCol || NativeParentCol->Value.IsEmpty())
	{
		return SNullWidget::NullWidget;
	}

	// Resolve the stored class-path string (possibly export-text wrapped, e.g. Class'/Script/Engine.PlayerController',
	// or a Blueprint generated class ending in _C) to its UClass. Mirrors the content browser, which loads the
	// class and shows its display name rather than the raw tag value.
	const FSoftClassPath ClassPath(FPackageName::ExportTextPathToObjectPath(NativeParentCol->Value));
	const UClass* NativeParentClass = ClassPath.ResolveClass();
	if (!NativeParentClass)
	{
		NativeParentClass = ClassPath.TryLoadClass<UObject>();
	}

	// Icon: prefer the asset definition brush (mirrors the content browser asset tooltip), fall back to the
	// class icon finder. Tinted with White (neutral multiplier) so each icon keeps its native color, matching
	// the content browser status rows (AssetThumbnail.cpp).
	FText DisplayName;
	const FSlateColor IconColor = FStyleColors::White;
	const FSlateBrush* IconBrush = FAppStyle::GetDefaultBrush();
	if (NativeParentClass)
	{
		DisplayName = NativeParentClass->GetDisplayNameText();
		if (const UAssetDefinitionRegistry* AssetDefinitionRegistry = UAssetDefinitionRegistry::Get())
		{
			if (const UAssetDefinition* AssetDefinition = AssetDefinitionRegistry->GetAssetDefinitionForClass(NativeParentClass))
			{
				if (const FSlateBrush* DefinitionIcon = AssetDefinition->GetIconBrush(FAssetData(), NativeParentClass->GetFName()))
				{
					IconBrush = DefinitionIcon;
				}
			}
		}

		if (IconBrush == nullptr || IconBrush == FAppStyle::GetDefaultBrush())
		{
			IconBrush = FSlateIconFinder::FindIconForClass(NativeParentClass).GetIcon();
		}
	}

	if (DisplayName.IsEmpty())
	{
		// Fall back to the raw stored value when the class can't be resolved.
		DisplayName = FText::FromString(NativeParentCol->Value);
	}

	return TedsAssetDataHelper::MakeIconValueRow(IconBrush, IconColor, DisplayName, GetStyleName());
}

#undef LOCTEXT_NAMESPACE
