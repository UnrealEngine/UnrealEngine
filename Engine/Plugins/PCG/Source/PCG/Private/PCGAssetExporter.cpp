// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGAssetExporter.h"

#include "PCGModule.h"

#include "AssetRegistry/AssetData.h"
#include "Misc/Base64.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor/AssetReferenceFilter.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Misc/PackageName.h"
#include "UObject/SoftObjectPath.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAssetExporter)

#if WITH_EDITOR
namespace PCGAssetExporter
{
	TAutoConsoleVariable<bool> CVarRemoveDisallowedReferences(
		TEXT("pcg.AssetExporter.RemoveDisallowedReferences"),
		true,
		TEXT("Clears soft object path attribute values rejected by the editor asset reference filter when exporting PCG assets."));

	void RemoveDisallowedPaths(UPCGMetadata* Metadata, const FPCGAttributeIdentifier& AttributeIdentifier, TFunctionRef<bool(const FSoftObjectPath&)> IsReferenceAllowed)
	{
		const FPCGMetadataAttributeBase* Attribute = Metadata->GetConstAttribute(AttributeIdentifier);
		// @todo_pcg: We should support arrays/set too, but at the moment the default exporter is not producing those attributes. 
		if (!Attribute || !Attribute->IsOfType<FSoftObjectPath>())
		{
			return;
		}

		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Attribute);
		const int32 NumKeys = Keys ? Keys->GetNum() : 0;

		TArray<PCGMetadataEntryKey> EntryKeys;
		if (NumKeys > 0)
		{
			TArray<const PCGMetadataEntryKey*> EntryKeyPtrs;
			EntryKeyPtrs.SetNumUninitialized(NumKeys);
			if (Keys->GetKeys<PCGMetadataEntryKey>(/*InStart=*/0, MakeArrayView(EntryKeyPtrs)))
			{
				EntryKeys.Reserve(NumKeys);
				for (const PCGMetadataEntryKey* EntryKeyPtr : EntryKeyPtrs)
				{
					EntryKeys.Add(*EntryKeyPtr);
				}
			}
		}

		FSoftObjectPath DefaultValue = Attribute->GetValueFromItemKey<FSoftObjectPath>(PCGInvalidEntryKey);
		const bool bIsDefaultValueAllowed = IsReferenceAllowed(DefaultValue);
		if (!bIsDefaultValueAllowed)
		{
			DefaultValue.Reset();
		}

		const TArray<FPCGAttributePartitionIndices> Partition = Attribute->AttributePartition<FPCGAttributePartitionIndices>(EntryKeys);

		TArray<PCGMetadataEntryKey> FirstEntryKeys;
		FirstEntryKeys.Reserve(Partition.Num());
		for (const FPCGAttributePartitionIndices& Indices : Partition)
		{
			FirstEntryKeys.Add(EntryKeys[Indices[0]]);
		}

		TArray<FSoftObjectPath> UniqueValues;
		UniqueValues.SetNum(Partition.Num());
		Attribute->GetValuesFromItemKeys<FSoftObjectPath>(MakeConstArrayView(FirstEntryKeys), MakeArrayView(UniqueValues));

		bool bHasDisallowedValues = false;
		for (FSoftObjectPath& Value : UniqueValues)
		{
			if (!IsReferenceAllowed(Value))
			{
				Value.Reset();
				bHasDisallowedValues = true;
			}
		}

		if (!bHasDisallowedValues)
		{
			if (!bIsDefaultValueAllowed)
			{
				Metadata->GetMutableAttribute(AttributeIdentifier)->SetDefaultValue(DefaultValue);
			}

			return;
		}

		// The disallowed values would still be saved in the attribute value storage, so the attribute is recreated with only the values its entries use.
		const bool bAllowsInterpolation = Attribute->AllowsInterpolation();
		Metadata->DeleteAttribute(AttributeIdentifier);

		FPCGMetadataAttribute<FSoftObjectPath>* NewAttribute = Metadata->CreateAttribute<FSoftObjectPath>(AttributeIdentifier, DefaultValue, bAllowsInterpolation, /*bOverrideParent=*/true);
		if (!ensure(NewAttribute))
		{
			return;
		}

		const TArray<PCGMetadataValueKey> UniqueValueKeys = NewAttribute->AddValues(MakeConstArrayView(UniqueValues));

		TArray<PCGMetadataEntryKey> EntryKeysToWrite;
		TArray<PCGMetadataValueKey> ValueKeysToWrite;
		EntryKeysToWrite.Reserve(EntryKeys.Num());
		ValueKeysToWrite.Reserve(EntryKeys.Num());

		for (int32 PartitionIndex = 0; PartitionIndex < Partition.Num(); ++PartitionIndex)
		{
			for (const int32 EntryIndex : Partition[PartitionIndex])
			{
				if (EntryKeys[EntryIndex] != PCGInvalidEntryKey)
				{
					EntryKeysToWrite.Add(EntryKeys[EntryIndex]);
					ValueKeysToWrite.Add(UniqueValueKeys[PartitionIndex]);
				}
			}
		}

		NewAttribute->SetValuesFromValueKeys(MakeConstArrayView(EntryKeysToWrite), MakeConstArrayView(ValueKeysToWrite));
	}

	void RemoveDisallowedReferences(UPCGDataAsset* Asset)
	{
		if (!Asset || !GEditor || !CVarRemoveDisallowedReferences.GetValueOnAnyThread())
		{
			return;
		}

		FAssetReferenceFilterContext FilterContext;
		FilterContext.AddReferencingAsset(Asset);
		// Some filters (e.g. UEFN) only enforce their restrictions for the validation role.
		FilterContext.AddRole(EAssetReferenceFilterRole::Validation);

		const TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(FilterContext);
		if (!Filter)
		{
			return;
		}

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		TMap<FSoftObjectPath, bool> CachedResults;

		auto IsReferenceAllowed = [Asset, &Filter, &AssetRegistry, &CachedResults](const FSoftObjectPath& Path) -> bool
		{
			if (Path.IsNull())
			{
				return true;
			}

			const FSoftObjectPath AssetPath = Path.GetWithoutSubPath();
			if (const bool* bCachedResult = CachedResults.Find(AssetPath))
			{
				return *bCachedResult;
			}

			FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(AssetPath, /*bIncludeOnlyOnDiskAssets=*/false);
			const FString PackageName = AssetPath.GetLongPackageName();
			if (!AssetData.IsValid() && FPackageName::IsScriptPackage(PackageName))
			{
				AssetData = FAssetData(PackageName, PackageName, UPackage::StaticClass()->GetClassPathName());
			}

			FText Reason;
			bool bAllowed = false;
			if (!AssetData.IsValid())
			{
				Reason = NSLOCTEXT("PCGAssetExporter", "ReferenceNotFound", "Asset not found in the asset registry.");
			}
			else
			{
				bAllowed = Filter->PassesFilter(AssetData, &Reason);
			}

			if (!bAllowed)
			{
				UE_LOGF(LogPCG, Warning, "Removed reference to '%ls' from PCG asset '%ls': %ls", *AssetPath.ToString(), *Asset->GetPathName(), *Reason.ToString());
			}

			CachedResults.Add(AssetPath, bAllowed);
			return bAllowed;
		};

		for (const FPCGTaggedData& TaggedData : Asset->Data.TaggedData)
		{
			if (!TaggedData.Data)
			{
				continue;
			}

			TaggedData.Data->VisitDataNetwork([Asset, &IsReferenceAllowed](const UPCGData* InData)
			{
				// Data outered elsewhere is not saved in this asset and must not be modified.
				if (!InData || InData->GetOuter() != Asset)
				{
					return;
				}

				UPCGMetadata* Metadata = const_cast<UPCGData*>(InData)->MutableMetadata();
				if (!Metadata)
				{
					return;
				}

				TArray<FPCGAttributeIdentifier> AttributeIdentifiers;
				TArray<EPCGMetadataTypes> AttributeTypes;
				Metadata->GetAllAttributes(AttributeIdentifiers, AttributeTypes);

				for (const FPCGAttributeIdentifier& AttributeIdentifier : AttributeIdentifiers)
				{
					RemoveDisallowedPaths(Metadata, AttributeIdentifier, IsReferenceAllowed);
				}
			});
		}
	}
}
#endif // WITH_EDITOR

TSubclassOf<UPCGDataAsset> UPCGAssetExporter::BP_GetAssetType_Implementation() const
{
	return UPCGDataAsset::StaticClass();
}

TSubclassOf<UPCGDataAsset> UPCGAssetExporter::GetAssetType() const
{
	return BP_GetAssetType();
}

bool UPCGAssetExporter::BP_ExportToAsset_Implementation(UPCGDataAsset* Asset)
{
	// TODO in BP derived exporter classes
	return false;
}

UPackage* UPCGAssetExporter::Update(const FAssetData& PCGAsset)
{
#if WITH_EDITOR
	SerializeMetadataFromAsset(PCGAsset);
	if (UPackage* Package = UpdateAsset(PCGAsset))
	{
		PCGAssetExporter::RemoveDisallowedReferences(Cast<UPCGDataAsset>(PCGAsset.GetAsset()));
		SerializeMetadataToAsset(PCGAsset);
		Package->MarkPackageDirty();
		return Package;
	}
	else
	{
		UE_LOGF(LogPCG, Warning, "Updating the '%ls' PCG asset failed.", *PCGAsset.AssetName.ToString())
		return nullptr;
	}
#else
	UE_LOGF(LogPCG, Error, "PCG Asset update is not supported in non-editor builds.");
	return nullptr;
#endif
}

UPackage* UPCGAssetExporter::UpdateAsset(const FAssetData& PCGAsset)
{
	// Default implementation will load the asset and call the BP update method
	UPCGDataAsset* LoadedAsset = Cast<UPCGDataAsset>(PCGAsset.GetAsset());

	if (LoadedAsset && BP_ExportToAsset(LoadedAsset))
	{
		return LoadedAsset->GetPackage();
	}
	else
	{
		return nullptr;
	}
}

bool UPCGAssetExporter::Export(const FString& PackageName, UPCGDataAsset* Asset)
{
#if WITH_EDITOR
	if (Asset)
	{
		Asset->ExporterClass = GetClass();
		if (ExportAsset(PackageName, Asset))
		{
			DuplicateAndReOuterData(Asset);
			PCGAssetExporter::RemoveDisallowedReferences(Asset);
			SerializeMetadataToAsset(Asset);
			Asset->MarkPackageDirty();
			return true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		return false;
	}
#else
	UE_LOGF(LogPCG, Error, "PCG Asset export should not be used in non-editor builds.");
	return false;
#endif
}

bool UPCGAssetExporter::ExportAsset(const FString& PackageName, UPCGDataAsset* Asset)
{
	return BP_ExportToAsset(Asset);
}

void UPCGAssetExporter::SerializeMetadataFromAsset(const FAssetData& PCGAsset)
{
#if WITH_EDITOR
	const FString ExporterMetadata = PCGAsset.GetTagValueRef<FString>(GET_MEMBER_NAME_CHECKED(UPCGDataAsset, ExporterMetadata));
	
	TArray<uint8> PayloadData;
	if (FBase64::Decode(ExporterMetadata, PayloadData))
	{
		FMemoryReader PayloadAr(PayloadData, /*bIsPersistent=*/true);

		// Read custom versions
		FCustomVersionContainer CustomVersions;
		CustomVersions.Serialize(PayloadAr);
		PayloadAr.SetCustomVersions(CustomVersions);

		SerializeMetadata(PayloadAr);
	}
#endif // WITH_EDITOR
}

void UPCGAssetExporter::SerializeMetadataToAsset(const FAssetData& PCGAsset)
{
#if WITH_EDITOR
	// Asset is expected to be in memory at this point, but this might trigger loading otherwise
	UPCGDataAsset* Asset = Cast<UPCGDataAsset>(PCGAsset.GetAsset());

	if (!Asset)
	{
		return;
	}

	TArray<uint8> PayloadData;
	FMemoryWriter PayloadAr(PayloadData, /*bIsPersistent=*/true);

	SerializeMetadata(PayloadAr);

	// Serialize custom versions
	TArray<uint8> HeaderData;
	FMemoryWriter HeaderAr(HeaderData);
	FCustomVersionContainer CustomVersions = PayloadAr.GetCustomVersions();
	CustomVersions.Serialize(HeaderAr);

	TArray<uint8> SerializedMetadata = MoveTemp(HeaderData);
	SerializedMetadata.Append(PayloadData);

	Asset->ExporterMetadata = FBase64::Encode(SerializedMetadata);
#endif // WITH_EDITOR
}

void UPCGAssetExporter::DuplicateAndReOuterData(UPCGDataAsset* Asset)
{
	if (!Asset)
	{
		return;
	}

	// Implementation note: we can't easily update the contents of data even through visit data
	// because it doesn't allow changing its parts.
	for (FPCGTaggedData& TaggedData : Asset->Data.TaggedData)
	{
		if (TaggedData.Data && TaggedData.Data->GetOuter() == GetTransientPackage())
		{
			UPCGData* DuplicatedData = TaggedData.Data->DuplicateData(nullptr);
			DuplicatedData->Rename(nullptr, Asset);

			DuplicatedData->VisitDataNetwork([Asset](const UPCGData* InData)
			{
				if (InData && InData->GetOuter() == Asset)
				{
					const_cast<UPCGData*>(InData)->Flatten();
				}
			});

			TaggedData.Data = DuplicatedData;
		}
	}
}
