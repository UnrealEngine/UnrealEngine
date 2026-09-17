// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "ICharacterEditToolsEditorModule.h"

// Core
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "UObject/UnrealType.h"

// Engine
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditConfig)

#define LOCTEXT_NAMESPACE "CharacterMaterialEditConfig"

namespace
{
	/**
	 * Collects dot-separated paths to InStruct's leaf properties, descending grouping structs. InMetaDataKey
	 * filters leaves (NAME_None = all); metadata filters return no matches when metadata is unavailable.
	 */
	void CollectPropertyPaths(TNotNull<const UScriptStruct*> InStruct, const FName InMetaDataKey, const FString& InPrefix, TArray<FName>& OutPaths)
	{
		for (TFieldIterator<FProperty> PropertyIt(InStruct); PropertyIt; ++PropertyIt)
		{
			const FString PropertyPath = InPrefix.IsEmpty() ? PropertyIt->GetName() : InPrefix + TEXT(".") + PropertyIt->GetName();

			if (const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt))
			{
				if (!UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct))
				{
					CollectPropertyPaths(StructProperty->Struct, InMetaDataKey, PropertyPath, OutPaths);
					continue;
				}
			}

#if WITH_METADATA
			const bool bInclude = InMetaDataKey.IsNone() || PropertyIt->HasMetaData(InMetaDataKey);
#else
			const bool bInclude = InMetaDataKey.IsNone();
#endif
			if (bInclude)
			{
				OutPaths.Add(FName(*PropertyPath));
			}
		}
	}

	/** Leaf property paths of InStruct, filtered by InMetaDataKey (NAME_None = all). See CollectPropertyPaths. */
	TArray<FName> GetPropertyNamesWithMetaData(TNotNull<const UScriptStruct*> InStruct, const FName InMetaDataKey)
	{
		TArray<FName> Options;
		CollectPropertyPaths(InStruct, InMetaDataKey, FString(), Options);
		return Options;
	}

	/** Every leaf of InPropertiesStruct for a direct mapping's PropertyName combobox; empty when null. */
	TArray<FName> CollectDirectMappingPropertyOptions(const UScriptStruct* InPropertiesStruct)
	{
		if (!InPropertiesStruct)
		{
			return TArray<FName>();
		}

		return GetPropertyNamesWithMetaData(InPropertiesStruct, NAME_None);
	}

	/** Collects dot-separated paths to InStruct's float/double leaves -- the scalars a UV channel can drive. */
	void CollectScalarPropertyPaths(TNotNull<const UScriptStruct*> InStruct, const FString& InPrefix, TArray<FName>& OutPaths)
	{
		for (TFieldIterator<FProperty> PropertyIt(InStruct); PropertyIt; ++PropertyIt)
		{
			const FString PropertyPath = InPrefix.IsEmpty() ? PropertyIt->GetName() : InPrefix + TEXT(".") + PropertyIt->GetName();

			if (const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt))
			{
				if (!UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct))
				{
					CollectScalarPropertyPaths(StructProperty->Struct, PropertyPath, OutPaths);
					continue;
				}
			}

			if (PropertyIt->IsA<FFloatProperty>() || PropertyIt->IsA<FDoubleProperty>())
			{
				OutPaths.Add(FName(*PropertyPath));
			}
		}
	}

	/** Returns the dot-separated paths to InStruct's float/double leaves. Empty when null. */
	TArray<FName> CollectScalarPropertyOptions(const UScriptStruct* InStruct)
	{
		TArray<FName> Options;
		if (InStruct)
		{
			CollectScalarPropertyPaths(InStruct, FString(), Options);
		}
		return Options;
	}
}

#if WITH_EDITOR
void UCharacterMaterialEditConfig::PostInitProperties()
{
	Super::PostInitProperties();
	SetupEditorData();
}

void UCharacterMaterialEditConfig::PostLoad()
{
	Super::PostLoad();
	SetupEditorData();
}

void UCharacterMaterialEditConfig::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	SetupEditorData();
}

void UCharacterMaterialEditConfig::PostEditImport()
{
	Super::PostEditImport();
	SetupEditorData();
}

void UCharacterMaterialEditConfig::SetupEditorData()
{
	if (IsTemplate() || HasAnyFlags(RF_NeedLoad) || PropertyHierarchy)
	{
		return;
	}
	if (ICharacterEditToolsEditorModule* EditorModule = ICharacterEditToolsEditorModule::Get())
	{
		EditorModule->InitializeHierarchy(this);
	}
}
#endif

bool UCharacterMaterialEditConfig::IsPropertyBagBacked() const
{
	// An empty bag reports false so an unauthored config has no schema.
	const UPropertyBag* BagStruct = CustomPropertiesStruct.GetPropertyBagStruct();
	return BagStruct && !BagStruct->GetPropertyDescs().IsEmpty();
}

const UScriptStruct* UCharacterMaterialEditConfig::GetPropertiesStruct() const
{
	return CustomPropertiesStruct.GetPropertyBagStruct();
}

TArray<FName> UCharacterMaterialEditConfig::GetPropertyOptions() const
{
	return CollectDirectMappingPropertyOptions(GetPropertiesStruct());
}

TArray<FName> UCharacterMaterialEditConfig::GetScalarFloatOptions() const
{
	return CollectScalarPropertyOptions(GetPropertiesStruct());
}

bool UCharacterMaterialEditConfig::IsLeafValueStruct(const UScriptStruct* InStruct)
{
	return InStruct == TBaseStructure<FLinearColor>::Get();
}

TArray<FName> UCharacterMaterialEditConfig::GetTextureSelectionOptions() const
{
	const UScriptStruct* EffectiveStruct = GetPropertiesStruct();
	if (!EffectiveStruct)
	{
		return TArray<FName>();
	}

	// Tagged leaves win; when nothing is tagged (property-bag path), offer every leaf instead.
	TArray<FName> TaggedOptions = GetPropertyNamesWithMetaData(EffectiveStruct, TEXT("TextureSelection"));
	if (!TaggedOptions.IsEmpty())
	{
		return TaggedOptions;
	}
	return GetPropertyNamesWithMetaData(EffectiveStruct, NAME_None);
}

#if WITH_EDITOR
void FCharacterMaterialReferenceMesh::SyncSlotMaterialsFromMesh()
{
	const USkinnedAsset* SkinnedAsset = Mesh.LoadSynchronous();
	if (!IsValid(SkinnedAsset))
	{
		return;
	}

	// Keep existing assignments; seed new slots from the reference asset's materials.
	TMap<FName, TSoftObjectPtr<UMaterialInterface>> NewSlotMaterials;
	for (const FSkeletalMaterial& SkeletalMaterial : SkinnedAsset->GetMaterials())
	{
		const TSoftObjectPtr<UMaterialInterface>* ExistingMaterial = SlotMaterials.Find(SkeletalMaterial.MaterialSlotName);
		NewSlotMaterials.Add(
			SkeletalMaterial.MaterialSlotName,
			ExistingMaterial ? *ExistingMaterial : TSoftObjectPtr<UMaterialInterface>(SkeletalMaterial.MaterialInterface));
	}
	SlotMaterials = MoveTemp(NewSlotMaterials);
}

void UCharacterMaterialEditConfigSet::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Re-seed slot keys from the mesh. Syncing every entry is cheap and avoids identifying which one changed.
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FCharacterMaterialReferenceMesh, Mesh))
	{
		for (TPair<FName, FCharacterMaterialReferenceMesh>& MeshPair : ReferenceMeshes)
		{
			MeshPair.Value.SyncSlotMaterialsFromMesh();
		}
	}
}
#endif

UCharacterMaterialEditConfig* UCharacterMaterialEditConfigSet::FindConfig(FName InToolName) const
{
	const TObjectPtr<UCharacterMaterialEditConfig>* FoundConfig = Configs.Find(InToolName);
	return FoundConfig ? *FoundConfig : nullptr;
}

#undef LOCTEXT_NAMESPACE
