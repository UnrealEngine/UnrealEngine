// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicAssetDataColumnBaseWidget.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "SHyperlinkAssetPreviewWidget.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataStructs.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/SBoxPanel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DynamicAssetDataColumnBaseWidget)

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
//                                   Factory
//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

void UDynamicAssetDataColumnWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle TooltipRow = UE::TedsAssetData::AssetWidgetFactoryHelper::FindTooltipPurpose(DataStorageUi);
	const RowHandle GeneralRow = DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID());

	// Asset-reference tag columns that render as a dynamic asset hyperlink in the cell and a "Label: Value" row in the tooltip. 
	static const FName AssetReferenceColumnIdentifiers[] =
	{
		FName("ParentClass"),
		FName("PhysicsAsset"),
		FName("ShadowPhysicsAsset"),
		FName("Skeleton"),
		FName("SourceTexture"),
	};

	for (const FName& Identifier : AssetReferenceColumnIdentifiers)
	{
		DataStorageUi.RegisterWidgetFactory<FDynamicAssetDataColumnBaseWidgetConstructor>(
			GeneralRow, TColumn<FItemStringAttributeColumn_Experimental>(Identifier));
		DataStorageUi.RegisterWidgetFactory<FDynamicAssetDataColumnTooltipWidgetConstructor>(
			TooltipRow, TColumn<FItemStringAttributeColumn_Experimental>(Identifier));
	}
}

namespace UE::DynamicColumn::Utilities
{
	FAssetData GetAssetData(const FString& InRawPath)
	{
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		FSoftObjectPath ObjectPath = FSoftObjectPath(InRawPath);
		FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(ObjectPath);
		if (!AssetData.IsValid())
		{
			// If not valid try to get it again if it is a Generated BP
			FString ObjectPathAsString = ObjectPath.ToString();
			if (ObjectPathAsString.RemoveFromEnd(TEXT("_C")))
			{
				AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(ObjectPathAsString));
			}
		}
		return AssetData;
	}
}

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
//                                    Base
//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

FDynamicAssetDataColumnBaseWidgetConstructor::FDynamicAssetDataColumnBaseWidgetConstructor()
	: FDynamicAssetDataColumnBaseWidgetConstructor(StaticStruct())
{
}

FDynamicAssetDataColumnBaseWidgetConstructor::FDynamicAssetDataColumnBaseWidgetConstructor(const UScriptStruct* InTypeInfo)
	: FAssetDataWidgetConstructorBase(InTypeInfo)
{
}

TSharedPtr<SWidget> FDynamicAssetDataColumnBaseWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	FName* DynamicTemplates = MatchedDynamicTemplates.Find(FItemStringAttributeColumn_Experimental::StaticStruct());

	if (!DynamicTemplates)
	{
		return SNullWidget::NullWidget;
	}

	const TAttribute<FAssetData>& AssetDataAttribute = Binder.BindData(*DynamicTemplates, &FItemStringAttributeColumn_Experimental::Value, [DataStorage] (const FString& InValue)
		{
			const FMapKey ReferencedAssetRowKey = FMapKey(FSoftObjectPath(InValue));
			const RowHandle ReferencedRow = DataStorage->LookupMappedRow(UE::Editor::AssetData::MappingDomain, ReferencedAssetRowKey);
			if (ReferencedRow != InvalidRowHandle)
			{
				FAttributeBinder Binder(ReferencedRow, DataStorage);
				return Binder.BindData(&FAssetDataColumn_Experimental::AssetData, FAssetData()).Get();
			}
			// Fallback to try to get the asset data from the Path
			return UE::DynamicColumn::Utilities::GetAssetData(InValue);
		});

	const FOnNavigateAsset& OnNavigate = FOnNavigateAsset::CreateLambda([] (const FAssetData& InAssetData)
		{
			IContentBrowserSingleton::Get().SyncBrowserToAssets({ InAssetData });
		});

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SHyperlinkAssetPreviewWidget)
			.AssetData(AssetDataAttribute)
			.OnNavigateAsset(OnNavigate)
		];
}

FText FDynamicAssetDataColumnBaseWidgetConstructor::CreateWidgetDisplayNameText(
	UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row) const
{
	if (const FName* DynamicTemplate = MatchedDynamicTemplates.Find(FItemStringAttributeColumn_Experimental::StaticStruct()))
	{
		if (const FItemStringAttributeColumn_Experimental* Column =
			DataStorage->GetColumn<FItemStringAttributeColumn_Experimental>(Row, *DynamicTemplate))
		{
			if (Column->AttributeMetadata.IsValid() && !Column->AttributeMetadata->DisplayName.IsEmpty())
			{
				return Column->AttributeMetadata->DisplayName;
			}

			// No cached metadata: derive a readable label from the column identifier (e.g. "PhysicsAsset" -> "Physics Asset").
			return FText::AsCultureInvariant(FName::NameToDisplayString(DynamicTemplate->ToString(), /*bIsBool*/false));
		}
	}

	return FAssetDataWidgetConstructorBase::CreateWidgetDisplayNameText(DataStorage, Row);
}

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
//                                  Tooltip
//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

FDynamicAssetDataColumnTooltipWidgetConstructor::FDynamicAssetDataColumnTooltipWidgetConstructor()
	: FDynamicAssetDataColumnTooltipWidgetConstructor(StaticStruct())
{
}

FDynamicAssetDataColumnTooltipWidgetConstructor::FDynamicAssetDataColumnTooltipWidgetConstructor(const UScriptStruct* InTypeInfo)
	: FDynamicAssetDataColumnBaseWidgetConstructor(InTypeInfo)
{
}

FName FDynamicAssetDataColumnTooltipWidgetConstructor::GetStyleName() const
{
	static const FName Tooltip("Tooltip");
	return Tooltip;
}

TSharedPtr<SWidget> FDynamicAssetDataColumnTooltipWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FName* DynamicTemplates = MatchedDynamicTemplates.Find(FItemStringAttributeColumn_Experimental::StaticStruct());

	if (!DynamicTemplates)
	{
		return SNullWidget::NullWidget;
	}

	FAttributeBinder Binder(TargetRow, DataStorage);

	return TedsAssetDataHelper::MakeHorizontalLabelValueRow(
		CreateWidgetDisplayNameText(DataStorage, TargetRow),
		Binder.BindText(*DynamicTemplates, &FItemStringAttributeColumn_Experimental::Value),
		GetStyleName());
}
