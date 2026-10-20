// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "ICharacterEditToolsEditorModule.h"

// Core
#include "Algo/Find.h"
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
	bool ReconcileCustomTextures(FStructView InOutState, FConstStructView InDefaults)
	{
		check(InOutState.IsValid() && InDefaults.IsValid());
		check(InOutState.GetScriptStruct() == InDefaults.GetScriptStruct());

		bool bChanged = false;
		if (InOutState.GetScriptStruct() == FCharacterMaterialEditTextureSelectionState::StaticStruct())
		{
			FCharacterMaterialEditTextureSelectionState& State = InOutState.Get<FCharacterMaterialEditTextureSelectionState>();
			const FCharacterMaterialEditTextureSelectionState& Defaults = InDefaults.Get<FCharacterMaterialEditTextureSelectionState>();
			const int32 NumRemoved = State.CustomTextures.RemoveAll([&Defaults](const FCharacterMaterialEditCustomTexture& Texture)
			{
				return Texture.TextureName.IsNone()
					|| !Algo::FindBy(Defaults.CustomTextures, Texture.TextureName, &FCharacterMaterialEditCustomTexture::TextureName);
			});
			bChanged = NumRemoved > 0;

			for (const FCharacterMaterialEditCustomTexture& DefaultTexture : Defaults.CustomTextures)
			{
				if (!DefaultTexture.TextureName.IsNone()
					&& !Algo::FindBy(State.CustomTextures, DefaultTexture.TextureName, &FCharacterMaterialEditCustomTexture::TextureName))
				{
					State.CustomTextures.Add(DefaultTexture);
					bChanged = true;
				}
			}
			return bChanged;
		}

		for (TFieldIterator<FStructProperty> PropertyIt(InOutState.GetScriptStruct()); PropertyIt; ++PropertyIt)
		{
			const FStructProperty* Property = *PropertyIt;
			if (Property->ArrayDim != 1
				|| (UCharacterMaterialEditConfig::IsLeafValueStruct(Property->Struct)
					&& Property->Struct != FCharacterMaterialEditTextureSelectionState::StaticStruct()))
			{
				continue;
			}

			const FStructView ChildState(Property->Struct, Property->ContainerPtrToValuePtr<uint8>(InOutState.GetMemory()));
			const FConstStructView ChildDefaults(Property->Struct, Property->ContainerPtrToValuePtr<uint8>(InDefaults.GetMemory()));
			if (ReconcileCustomTextures(ChildState, ChildDefaults))
			{
				bChanged = true;
			}
		}
		return bChanged;
	}

	/**
	 * Collects direct-source leaf paths, descending grouping structs and excluding selection states. InMetaDataKey
	 * filters leaves (NAME_None = all); metadata filters return no matches when metadata is unavailable.
	 */
	void CollectPropertyPaths(TNotNull<const UScriptStruct*> InStruct, const FName InMetaDataKey, const FString& InPrefix, TArray<FName>& OutPaths)
	{
		for (TFieldIterator<FProperty> PropertyIt(InStruct); PropertyIt; ++PropertyIt)
		{
			const FString PropertyPath = InPrefix.IsEmpty() ? PropertyIt->GetName() : InPrefix + TEXT(".") + PropertyIt->GetName();

			if (const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt))
			{
				// Selection states have their own mapping type; neither the state nor its fields are direct sources.
				if (StructProperty->Struct == FCharacterMaterialEditTextureSelectionState::StaticStruct())
				{
					continue;
				}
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

	/** Direct-source leaves of InPropertiesStruct for a mapping's PropertyName combobox; empty when null. */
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

	/** Collects selection-state properties as whole values, descending only scalar grouping structs. */
	void CollectTextureSelectionPropertyPaths(TNotNull<const UScriptStruct*> InStruct, const FString& InPrefix, TArray<FName>& OutPaths)
	{
		for (TFieldIterator<FProperty> PropertyIt(InStruct); PropertyIt; ++PropertyIt)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt);
			if (!StructProperty || StructProperty->ArrayDim != 1)
			{
				continue;
			}

			const FString PropertyPath = InPrefix.IsEmpty() ? StructProperty->GetName() : InPrefix + TEXT(".") + StructProperty->GetName();
			if (StructProperty->Struct == FCharacterMaterialEditTextureSelectionState::StaticStruct())
			{
				OutPaths.Add(FName(*PropertyPath));
			}
			else if (!UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct))
			{
				CollectTextureSelectionPropertyPaths(StructProperty->Struct, PropertyPath, OutPaths);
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

bool UCharacterMaterialEditConfig::ReconcileState(FInstancedPropertyBag& InOutState) const
{
	const UPropertyBag* ConfigBagStruct = CustomPropertiesStruct.GetPropertyBagStruct();
	if (!ConfigBagStruct || !InOutState.GetPropertyBagStruct())
	{
		return false;
	}

	const bool bSchemaChanged = InOutState.GetPropertyBagStruct() != ConfigBagStruct;
	if (bSchemaChanged)
	{
		InOutState.MigrateToNewBagInstance(CustomPropertiesStruct);
	}

	// Named texture entries are values, not schema: reconcile their membership even when the bag layout is unchanged.
	const bool bTexturesChanged = ReconcileCustomTextures(InOutState.GetMutableValue(), CustomPropertiesStruct.GetValue());
	return bSchemaChanged || bTexturesChanged;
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
	return InStruct == TBaseStructure<FLinearColor>::Get()
		|| InStruct == FCharacterMaterialEditTextureSelectionState::StaticStruct();
}

TArray<FName> UCharacterMaterialEditConfig::GetTextureSelectionOptions() const
{
	TArray<FName> Options;
	if (const UScriptStruct* PropertiesStruct = GetPropertiesStruct())
	{
		CollectTextureSelectionPropertyPaths(PropertiesStruct, FString(), Options);
	}
	return Options;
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
