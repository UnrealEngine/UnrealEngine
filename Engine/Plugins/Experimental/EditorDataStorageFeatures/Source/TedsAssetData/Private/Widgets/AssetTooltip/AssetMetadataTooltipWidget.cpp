// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/AssetTooltip/AssetMetadataTooltipWidget.h"

#include "AssetRegistry/AssetData.h"
#include "Blueprint/BlueprintSupport.h"
#include "CB/TagsMetadataCache.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Blueprint.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataModule.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetMetadataTooltipWidget)

namespace AssetMetadataTooltipWidget::Private
{
	using FTagsMetadataCache = UE::Editor::AssetData::Private::FTagsMetadataCache;

	const FTagsMetadataCache::FClassPropertiesCache* FindBlueprintParentClassTags(FTagsMetadataCache& TagsMetadataCache, const FAssetData& AssetData)
	{
		if (!AssetData.IsInstanceOf<UBlueprint>())
		{
			return nullptr;
		}

		const FAssetTagValueRef ParentClassRef = AssetData.TagsAndValues.FindTag(FBlueprintTags::ParentClassPath);
		if (ParentClassRef.IsSet())
		{
			if (const FTagsMetadataCache::FClassPropertiesCache* ParentClassTags = TagsMetadataCache.FindOrCacheClass(ParentClassRef.AsExportPath().ToTopLevelAssetPath()))
			{
				return ParentClassTags;
			}
		}

		const FAssetTagValueRef NativeParentClassRef = AssetData.TagsAndValues.FindTag(FBlueprintTags::NativeParentClassPath);
		if (NativeParentClassRef.IsSet())
		{
			return TagsMetadataCache.FindOrCacheClass(NativeParentClassRef.AsExportPath().ToTopLevelAssetPath());
		}
		return nullptr;
	}
} // namespace AssetMetadataTooltipWidget::Private

void UAssetMetadataTooltipWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetMetadataTooltipWidgetConstructor>(
		UE::TedsAssetData::AssetWidgetFactoryHelper::FindTooltipPurpose(DataStorageUi),
		TColumn<FAssetDataColumn_Experimental>());
}

FAssetMetadataTooltipWidgetConstructor::FAssetMetadataTooltipWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetMetadataTooltipWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::AssetData;
	using namespace AssetMetadataTooltipWidget::Private;

	// Tags are already stored as attribute columns in TEDS, so the host renders those instead.
	FTedsAssetDataModule& TedsAssetDataModule = FTedsAssetDataModule::GetChecked();
	if (TedsAssetDataModule.IsAssetDataMetadataStorageEnabled())
	{
		return SNullWidget::NullWidget;
	}

	const FAssetDataColumn_Experimental* AssetDataColumn = DataStorage->GetColumn<FAssetDataColumn_Experimental>(TargetRow);
	if (!AssetDataColumn)
	{
		return SNullWidget::NullWidget;
	}

	const FAssetData& AssetData = AssetDataColumn->AssetData;
	FTagsMetadataCache& TagsMetadataCache = TedsAssetDataModule.GetTagsMetadataCache();
	const FTagsMetadataCache::FClassPropertiesCache* ClassTags = TagsMetadataCache.FindOrCacheClass(AssetData.AssetClassPath);
	const FTagsMetadataCache::FClassPropertiesCache* ParentClassTags = FindBlueprintParentClassTags(TagsMetadataCache, AssetData);
	if (!ClassTags && !ParentClassTags)
	{
		return SNullWidget::NullWidget;
	}

	static const FName TooltipStyle("Tooltip");
	TSharedPtr<SVerticalBox> TagRows;
	for (const TPair<FName, FAssetTagValueRef>& TagAndValue : AssetData.TagsAndValues)
	{
		TSharedPtr<const FItemAttributeMetadata> Metadata;
		if (ParentClassTags)
		{
			Metadata = ParentClassTags->GetCacheForTag(TagAndValue.Key);
		}
		if (!Metadata && ClassTags)
		{
			Metadata = ClassTags->GetCacheForTag(TagAndValue.Key);
		}
		if (!Metadata)
		{
			continue;
		}

		FText TagText;
		const FText Value = TagAndValue.Value.TryGetAsText(TagText)
			? TedsAssetDataHelper::GetAssetTagDisplayValue(*Metadata, TagText)
			: TedsAssetDataHelper::GetAssetTagDisplayValue(*Metadata, TagAndValue.Value.AsString(), AssetData, TagAndValue.Key);
		if (Value.IsEmpty())
		{
			continue;
		}

		if (!TagRows)
		{
			TagRows = SNew(SVerticalBox);
		}
		TagRows->AddSlot()
			.AutoHeight()
			.Padding(0.f)
			[
				TedsAssetDataHelper::MakeHorizontalLabelValueRow(Metadata->DisplayName, Value, TooltipStyle)
			];
	}

	if (!TagRows)
	{
		return SNullWidget::NullWidget;
	}
	return TagRows;
}
