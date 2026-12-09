// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorBase.h"

#include "PCGElement.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/PCGMeshSpawnerContextBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorBase)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorBase"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FPCGMeshInstanceList::FPCGMeshInstanceList(const FPCGSoftISMComponentDescriptor& InDescriptor)
{
	DescriptorWrapper.InitializeAs<FPCGStaticMeshDescriptorWrapper>(InDescriptor);
}

FPCGMeshInstanceList::FPCGMeshInstanceList(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor)
{
	DescriptorWrapper.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>(InDescriptor);
}

FPCGMeshInstanceList::FPCGMeshInstanceList(const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& InDescriptorWrapper)
	: DescriptorWrapper(InDescriptorWrapper)
{
}

bool UPCGMeshSelectorBase::SelectMeshInstances(
	FPCGStaticMeshSpawnerContext& Context,
	const UPCGStaticMeshSpawnerSettings* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	// This method should be overwritten by the subclasses.
	const UPCGPointData* TypedInPointData = Cast<UPCGPointData>(InPointData);
	UPCGPointData* TypedOutPointData = Cast<UPCGPointData>(OutPointData);

	const FText Message = FText::Format(LOCTEXT("SelectMeshInstancesNotImplemented", "MeshSelector class '{0}' needs to implement SelectMeshInstances"), FText::FromString(GetClass()->GetName()));
	if (TypedInPointData && TypedOutPointData)
	{
		PCGE_LOG_C(Warning, GraphAndLog, &Context, Message);
		return true;
	}
	else
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, Message);
		return true;
	}
}

bool FPCGMeshSelectorLegacyObjectStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	const UPCGStaticMeshSpawnerSettings* SpawnerSettings = Cast<UPCGStaticMeshSpawnerSettings>(Settings);
	UPCGMeshSelectorBase* LegacySelector = SpawnerSettings ? SpawnerSettings->MeshSelectorParameters.Get() : nullptr;

	if (!LegacySelector)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("MissingLegacySelector", "The legacy mesh selector is missing. Rebuild the selection using one of the built-in mesh selectors."));
		return true;
	}

	return LegacySelector->SelectMeshInstances(static_cast<FPCGStaticMeshSpawnerContext&>(Context), SpawnerSettings, InPointData, OutMeshInstances, OutPointData);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPCGMeshMaterialOverrideHelper::Initialize(
	FPCGContext& InContext,
	bool bInUseMaterialOverrideAttributes,
	const TArray<TSoftObjectPtr<UMaterialInterface>>& InStaticMaterialOverrides,
	const TArray<FName>& InMaterialOverrideAttributeNames,
	const UPCGMetadata* InMetadata
)
{
	check(!bIsInitialized);

	bUseMaterialOverrideAttributes = bInUseMaterialOverrideAttributes;
	StaticMaterialOverrides = InStaticMaterialOverrides;
	MaterialOverrideAttributeNames = InMaterialOverrideAttributeNames;
	Metadata = InMetadata;

	Initialize(InContext);

	bIsInitialized = true;
}

void FPCGMeshMaterialOverrideHelper::Initialize(
	FPCGContext& InContext,
	bool bInByAttributeOverride,
	const TArray<FName>& InMaterialOverrideAttributeNames,
	const UPCGMetadata* InMetadata
)
{
	check(!bIsInitialized);

	bUseMaterialOverrideAttributes = bInByAttributeOverride;
	MaterialOverrideAttributeNames = InMaterialOverrideAttributeNames;
	Metadata = InMetadata;

	Initialize(InContext);

	bIsInitialized = true;
}

void FPCGMeshMaterialOverrideHelper::Initialize(FPCGContext& InContext)
{
	// Perform data setup & validation up-front
	if (bUseMaterialOverrideAttributes)
	{
		if (!Metadata)
		{
			PCGE_LOG_C(Error, GraphAndLog, &InContext, LOCTEXT("MetadataMissing", "Data has no metadata"));
			return;
		}

		for (const FName& MaterialOverrideAttributeName : MaterialOverrideAttributeNames)
		{
			if (!Metadata->HasAttribute(MaterialOverrideAttributeName))
			{
				PCGE_LOG_C(Warning, GraphAndLog, &InContext, FText::Format(LOCTEXT("AttributeMissing", "Attribute '{0}' for material overrides is not present in the metadata"), FText::FromName(MaterialOverrideAttributeName)));
				continue;
			}

			const FPCGMetadataAttributeBase* MaterialAttributeBase = Metadata->GetConstAttribute(MaterialOverrideAttributeName);
			check(MaterialAttributeBase);
			
			if (!PCG::Private::IsOfTypes<FSoftObjectPath, FString>(MaterialAttributeBase->GetTypeId()))
			{
				PCGE_LOG_C(Error, GraphAndLog, &InContext, LOCTEXT("AttributeInvalidType", "Material override attribute is not of valid type (FSoftObjectPath or FString)."));
				return;
			}

			MaterialAttributes.Add(MaterialAttributeBase);
		}

		ValueKeyToOverrideMaterials.SetNum(MaterialOverrideAttributeNames.Num());
		WorkingMaterialOverrides.Reserve(MaterialOverrideAttributeNames.Num());
	}

	bIsValid = true;
}

void FPCGMeshMaterialOverrideHelper::Reset()
{
	MaterialAttributes.Reset();
	ValueKeyToOverrideMaterials.Reset();
	WorkingMaterialOverrides.Reset();
	bIsInitialized = false;
	bIsValid = false;
	bUseMaterialOverrideAttributes = false;
	StaticMaterialOverrides.Reset();
	MaterialOverrideAttributeNames.Reset();
	Metadata = nullptr;
}

const TArray<TSoftObjectPtr<UMaterialInterface>>& FPCGMeshMaterialOverrideHelper::GetMaterialOverrides(PCGMetadataEntryKey EntryKey)
{
	check(bIsValid);
	if (bUseMaterialOverrideAttributes)
	{
		WorkingMaterialOverrides.Reset();

		for (int32 MaterialIndex = 0; MaterialIndex < MaterialAttributes.Num(); ++MaterialIndex)
		{
			const FPCGMetadataAttributeBase* MaterialAttribute = MaterialAttributes[MaterialIndex];
			PCGMetadataValueKey MaterialValueKey = MaterialAttribute->GetValueKey(EntryKey);
			TSoftObjectPtr<UMaterialInterface>* NewMaterial = ValueKeyToOverrideMaterials[MaterialIndex].Find(MaterialValueKey);
			TSoftObjectPtr<UMaterialInterface> Material = nullptr;

			if (!NewMaterial)
			{
				FSoftObjectPath MaterialPath;
				if (MaterialAttribute->GetTypeId() == PCG::Private::MetadataTypes<FSoftObjectPath>::Id)
				{
					MaterialPath = static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(MaterialAttribute)->GetValue(MaterialValueKey);
				}
				else if (MaterialAttribute->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id)
				{
					MaterialPath = FSoftObjectPath(static_cast<const FPCGMetadataAttribute<FString>*>(MaterialAttribute)->GetValue(MaterialValueKey));
				}
				else
				{
					ensure(false);
					continue;
				}

				Material = TSoftObjectPtr<UMaterialInterface>(MaterialPath);
				ValueKeyToOverrideMaterials[MaterialIndex].Add(MaterialValueKey, Material);
			}
			else
			{
				Material = *NewMaterial;
			}

			WorkingMaterialOverrides.Add(Material);
		}

		return WorkingMaterialOverrides;
	}
	else
	{
		return StaticMaterialOverrides;
	}
}

#undef LOCTEXT_NAMESPACE
