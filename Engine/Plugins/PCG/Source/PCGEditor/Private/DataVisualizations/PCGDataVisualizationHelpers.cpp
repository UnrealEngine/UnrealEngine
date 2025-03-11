// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataVisualizations/PCGDataVisualizationHelpers.h"

#include "Widgets/SPCGEditorGraphAttributeListView.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#define LOCTEXT_NAMESPACE "PCGDataVisualizationHelpers"

namespace PCGDataVisualizationConstants
{
	const FString NoneAttributeId = TEXT("@None");

	/** Names of the columns in the attribute list. */
	const FName NAME_Index = FName(TEXT("$Index"));

	/** Labels of the columns. */
	const FText TEXT_Index = LOCTEXT("Index", "$Index");
}

namespace PCGDataVisualizationHelpers
{
	FPCGTableVisualizerColumnInfo CreateColumnInfo(const UPCGData* Data, FName Id, const FText& Label, TFunction<TSharedPtr<const IPCGAttributeAccessor>()> CreateAccessorFunc)
	{
		FPCGTableVisualizerColumnInfo ColumnInfo;
		ColumnInfo.Id = Id;
		ColumnInfo.Label = Label;

		FPCGAttributePropertyInputSelector Selector = FPCGAttributePropertySelector::CreateSelectorFromString<FPCGAttributePropertyInputSelector>(Id.ToString());
		ColumnInfo.Accessor = CreateAccessorFunc ? CreateAccessorFunc() : TSharedPtr<const IPCGAttributeAccessor>(PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector).Release());

		if (ensure(ColumnInfo.Accessor))
		{
			ColumnInfo.Tooltip = FText::FromString(PCG::Private::GetTypeName(ColumnInfo.Accessor->GetUnderlyingType()));
		}

		return ColumnInfo;
	}

	FPCGTableVisualizerColumnInfo CreateMetadataColumnInfo(const FPCGMetadataDomain* MetadataDomain, const FPCGMetadataAttributeBase* Attribute, const FName& Id, EPCGMetadataTypes MetadataType, const TCHAR* PostFix = nullptr)
	{
		FString OriginalId = Id.ToString();
		if (PostFix)
		{
			OriginalId.Append(PostFix);
		}

		FString IdString(OriginalId);
		FText Label;

		if (Id == NAME_None)
		{
			IdString = FString::Printf(TEXT("%s%s"), *PCGDataVisualizationConstants::NoneAttributeId, PostFix);
			Label = FText::Format(LOCTEXT("NoneLabelFormat", "None{1} ({0})"), UEnum::GetDisplayValueAsText(MetadataType), FText::FromString(PostFix));
		}
		else if (Label.IsEmpty())
		{
			Label = FText::FromString(IdString);
		}

		FPCGTableVisualizerColumnInfo ColumnInfo;
		ColumnInfo.Id = FName(IdString);
		ColumnInfo.Label = Label;

		if (MetadataType == EPCGMetadataTypes::String)
		{
			ColumnInfo.CellAlignment = EPCGTableVisualizerCellAlignment::Left;
			ColumnInfo.Width = PCGEditorGraphAttributeListView::MaxColumnWidth;
		}

		if (MetadataDomain && Attribute)
		{
			FPCGAttributePropertyInputSelector Selector;
			Selector.Update(OriginalId);

			// Need this gymnastic for the chain accessor
			TUniquePtr<IPCGAttributeAccessor> Accessor = TUniquePtr<IPCGAttributeAccessor>(const_cast<IPCGAttributeAccessor*>(PCGAttributeAccessorHelpers::CreateConstAccessor(Attribute, MetadataDomain).Release()));

			bool bSuccess = false;
			ColumnInfo.Accessor = TSharedPtr<const IPCGAttributeAccessor>(PCGAttributeAccessorHelpers::CreateChainAccessor(std::move(Accessor), Selector, bSuccess, /*bQuiet=*/true).Release());

			if (bSuccess && ColumnInfo.Accessor)
			{
				ColumnInfo.Tooltip = FText::FromString(PCG::Private::GetTypeName(ColumnInfo.Accessor->GetUnderlyingType()));
			}
		}

		return ColumnInfo;
	}

	void CreateMetadataColumnInfos(const UPCGData* Data, TArray<FPCGTableVisualizerColumnInfo>& OutColumnInfos, const FPCGMetadataDomainID& DomainID)
	{
		const UPCGMetadata* Metadata = Data->ConstMetadata();
		if (!Metadata)
		{
			return;
		}

		const FPCGMetadataDomain* MetadataDomain = Metadata->GetConstMetadataDomain(DomainID);
		if (!MetadataDomain)
		{
			return;
		}

		TArray<FName> AttributeNames;
		TArray<EPCGMetadataTypes> AttributeTypes;
		MetadataDomain->GetAttributes(AttributeNames, AttributeTypes);

		for (int32 I = 0; I < AttributeNames.Num(); I++)
		{
			const FName& AttributeName = AttributeNames[I];
			const EPCGMetadataTypes AttributeType = AttributeTypes[I];
			FName ColumnName = AttributeName;
			const FPCGMetadataAttributeBase* Attribute = MetadataDomain->GetConstAttribute(AttributeName);
			check(Attribute);

			switch (AttributeType)
			{
			case EPCGMetadataTypes::Float:
			case EPCGMetadataTypes::Double:
			case EPCGMetadataTypes::Integer32:
			case EPCGMetadataTypes::Integer64:
			case EPCGMetadataTypes::Boolean:
			case EPCGMetadataTypes::String:
			case EPCGMetadataTypes::Name:
			case EPCGMetadataTypes::SoftObjectPath:
			case EPCGMetadataTypes::SoftClassPath:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT("")));
				break;
			}
			case EPCGMetadataTypes::Vector2:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".X")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Y")));
				break;
			}
			case EPCGMetadataTypes::Vector:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".X")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Y")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Z")));
				break;
			}
			case EPCGMetadataTypes::Vector4:
			case EPCGMetadataTypes::Quaternion:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".X")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Y")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Z")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".W")));
				break;
			}
			case EPCGMetadataTypes::Rotator:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Roll")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Pitch")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Yaw")));
				break;
			}
			case EPCGMetadataTypes::Transform:
			{
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Position.X")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Position.Y")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Position.Z")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Rotation.Roll")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Rotation.Pitch")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Rotation.Yaw")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Scale.X")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Scale.Y")));
				OutColumnInfos.Add(CreateMetadataColumnInfo(MetadataDomain, Attribute, ColumnName, AttributeType, TEXT(".Scale.Z")));
				break;
			}
			default:
				break;
			}
		}
	}

	FPCGTableVisualizerInfo CreateDefaultMetadataColumnInfos(const UPCGData* Data, const FPCGMetadataDomainID& DomainID)
	{
		const UPCGMetadata* Metadata = Data->ConstMetadata();
		const FPCGMetadataDomain* MetadataDomain = Metadata ? Metadata->GetConstMetadataDomain(DomainID) : nullptr;
		if (!MetadataDomain)
		{
			return {};
		}
		
		FPCGTableVisualizerInfo Info;
		Info.Data = Data;
		Info.ColumnInfos.Add(CreateColumnInfo(Data, PCGDataVisualizationConstants::NAME_Index, PCGDataVisualizationConstants::TEXT_Index));
		Info.SortingColumn = PCGDataVisualizationConstants::NAME_Index;

		
		const bool bAddDefaultValueIfEmpty = DomainID == PCGMetadataDomainID::Data;
		Info.AccessorKeys = MakeShared<const FPCGAttributeAccessorKeysEntries>(MetadataDomain, /*bAddDefaultValueIfEmpty=*/bAddDefaultValueIfEmpty);

		// Add Metadata Columns
		CreateMetadataColumnInfos(Data, Info.ColumnInfos, DomainID);

		return Info;
	}
}

#undef LOCTEXT_NAMESPACE
