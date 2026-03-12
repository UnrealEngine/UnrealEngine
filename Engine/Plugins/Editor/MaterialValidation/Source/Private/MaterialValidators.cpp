// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidators.h"

#include "Editor.h"
#include "Logging/TokenizedMessage.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationLibrary.h"
#include "Misc/DataValidation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidators)

#define LOCTEXT_NAMESPACE "MaterialValidation"

bool UEditorValidator_MaterialPermutation::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	const EDataValidationUsecase Usecase = InContext.GetValidationUsecase();
	if (Usecase != EDataValidationUsecase::Commandlet && Usecase != EDataValidationUsecase::PreSubmit)
	{
		return false;
	}
	if (Cast<UMaterialInstanceConstant>(InAsset) == nullptr && Cast<UMaterial>(InAsset) == nullptr && Cast<UMaterialFunction>(InAsset) == nullptr)
	{
		return false;
	}
	return true;
}

EDataValidationResult UEditorValidator_MaterialPermutation::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	UMaterial* Material = Cast<UMaterial>(InAsset);
	UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InAsset);
	UMaterialFunction* MaterialFunction = Cast<UMaterialFunction>(InAsset);

	if (Material || MaterialInstance)
	{
		int32 NumShaders = 0;

		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		for (UMaterialValidationGroup* Group : Groups)
		{
			if (Material)
			{
				bool bIsInGroupPath = false;
				bool bIsInGroup = false;
				UMaterialValidationLibrary::IsMaterialInGroup(Group, Material, bIsInGroupPath, bIsInGroup);
				
				if (bIsInGroupPath)
				{
					BaseMaterials.AddUnique(Material);
					ModifiedObjects.Add(Material);

					if (!bIsInGroup)
					{
						NumShaders = UMaterialEditingLibrary::GetNumShaderTypes(Material);
					}
					break;
				}
			}
			
			if (MaterialInstance && MaterialInstance->bHasStaticPermutationResource)
			{
				bool bMaterialInGroup = false;
				bool bMaterialPermutationInGroup = false;
				UMaterialValidationLibrary::IsMaterialInstanceInGroup(Group, MaterialInstance, bMaterialInGroup, bMaterialPermutationInGroup);

				if (bMaterialInGroup) 
				{
					BaseMaterials.AddUnique(MaterialInstance->GetMaterial());
					ModifiedObjects.Add(MaterialInstance);

					if (!bMaterialPermutationInGroup)
					{
						NumShaders = UMaterialEditingLibrary::GetNumShaderTypes(MaterialInstance);
					}
					break;
				}
			}
		}

		if (NumShaders > 0)
		{
			AssetMessage(EMessageSeverity::Info)->AddText(FText::Format(LOCTEXT("ShaderBudget_Info", "New permutation with {0} shaders"), FText::AsNumber(NumShaders)));
		}
	}

	if (MaterialFunction)
	{
		// Add the base materials that use the material function for later valiation.
		// Note this will require loading UMaterial assets which could be slow for very commonly used material functions.
		TArray<FAssetData> MaterialAssetDatas;
		UMaterialEditingLibrary::GetMaterialsReferencingFunction(MaterialFunction, MaterialAssetDatas);
		for (FAssetData const& AssetData : MaterialAssetDatas)
		{
			if (UMaterial* BaseMaterial = Cast<UMaterial>(AssetData.GetAsset()))
			{
				BaseMaterials.AddUnique(BaseMaterial);
			}
		}
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}

	return GetValidationResult();
}

void UEditorValidator_MaterialPermutation::PostAssetValidation(TArray<TSharedRef<FTokenizedMessage>>& OutMessages)
{
	// Now that we have all the touched materials for the changelist we can get the shader delta per base material hierarchy.
	// We sum these to get the final shader delta to report for validation.
	int32 NumShaders = 0;

	UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
	const int32 ShowThreshold = Config->ShaderBudgetShowThreshold;
	const int32 ApprovalThreshold = Config->ShaderBudgetApprovalThreshold;

	// Only do the work of calculating the shader delta if we have one of the thresholds set.
	if (ShowThreshold > 0 || ApprovalThreshold > 0)
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		for (UMaterial* BaseMaterial : BaseMaterials)
		{
			for (UMaterialValidationGroup* Group : Groups)
			{
				bool bIsInGroupPath = false;
				bool bIsInGroup = false;
				UMaterialValidationLibrary::IsMaterialInGroup(Group, BaseMaterial, bIsInGroupPath, bIsInGroup);

				if (bIsInGroupPath)
				{
					NumShaders -= UMaterialValidationLibrary::GetShaderCount(Group, BaseMaterial);
					NumShaders += UMaterialValidationLibrary::GetModifiedShaderCount(Group, BaseMaterial, MutableView(ModifiedObjects), {}, false /*bForceLoadObjects*/);
				}
			}
		}
	}

	if (ShowThreshold > 0 && FMath::Abs(NumShaders) >= ShowThreshold)
	{
		FNumberFormattingOptions NumberFormat;
		NumberFormat.UseGrouping = false;
		OutMessages.Add(FTokenizedMessage::Create(EMessageSeverity::Info, FText::Format(INVTEXT("ShaderBudgetDelta: {0}"), FText::AsNumber(NumShaders, &NumberFormat))));
	}

	if (ApprovalThreshold > 0 && NumShaders >= ApprovalThreshold)
	{
		OutMessages.Add(FTokenizedMessage::Create(EMessageSeverity::Info, INVTEXT("ShaderBudgetIntegrationRequest")));
	}

	BaseMaterials.Reset();
	ModifiedObjects.Reset();
}

bool UMaterialEditorValidator_Permutation::Validate(UMaterialInterface* InMaterial, FMaterialEditorValidatorContext& InContext) const
{
	if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InMaterial))
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/false);

		for (UMaterialValidationGroup const* Group : Groups)
		{
			bool bIsMaterialInstanceInGroup = false;
			bool bIsMaterialPermutationInGroup = false;
			UMaterialValidationLibrary::IsMaterialInstanceInGroup(Group, MaterialInstance, bIsMaterialInstanceInGroup, bIsMaterialPermutationInGroup);

			if (bIsMaterialPermutationInGroup)
			{
				continue;
			}

			UMaterial* BaseMaterial = MaterialInstance->GetMaterial();

			bool bIsBaseMaterialInGroupPath = false;
			bool bIsBaseMaterialInGroup = false;
			UMaterialValidationLibrary::IsMaterialInGroup(Group, BaseMaterial, bIsBaseMaterialInGroupPath, bIsBaseMaterialInGroup);

			if (!bIsBaseMaterialInGroupPath)
			{
				continue;
			}

			// bHasStaticPermutation will be false if the material instance has no overrides.
			// If we get here with that condition and the base material is in the group then there are no shaders to count.
			const bool bHasStaticPermutation = MaterialInstance->bHasStaticPermutationResource;
			if (!bHasStaticPermutation && bIsBaseMaterialInGroup)
			{
				continue;
			}

			// If there is no static permutation then the base material is in the group path but isn't in the group yet.
			// In that case report the shader count from the base material shader count.
			const int32 NumShaders = bHasStaticPermutation ? UMaterialEditingLibrary::GetNumShaderTypes(MaterialInstance) : UMaterialEditingLibrary::GetNumShaderTypes(BaseMaterial);

			InContext.Message = FText::Format(
				LOCTEXT("MaterialEditorValidation_Warn", "This material instance creates a new permutation of Base Material '{0}'.\nA permutation of this material is likely to generate {1} unique shaders.\nCan you use an existing permutation instead?"),
				FText::FromString(BaseMaterial->GetName()),
				FText::AsNumber(NumShaders));

			return false;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
