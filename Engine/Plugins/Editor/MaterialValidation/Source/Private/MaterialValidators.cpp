// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidators.h"

#include "AssetRegistry/AssetDataToken.h"
#include "Editor.h"
#include "Logging/TokenizedMessage.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationLibrary.h"
#include "Misc/DataValidation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidators)

#define LOCTEXT_NAMESPACE "MaterialValidation"

/**
 * Get the number of shaders associated with a material instance.
 * These _may_ be deduplicated with other material instances, so this is an upper
 * limit estimate of the cost.
 * todo: Calculate for other platforms, or at least the current preview platform.
 * todo: Can we get an estimate of memory cost too?
 */
static int32 GetShaderCount(UMaterialInterface* InMaterial)
{
	TArray<FDebugShaderTypeInfo> ShaderInfos;
	InMaterial->GetShaderTypes(GMaxRHIShaderPlatform, nullptr, ShaderInfos);

	int NumShaders = 0;
	for (FDebugShaderTypeInfo const& ShaderInfo : ShaderInfos)
	{
		NumShaders += ShaderInfo.ShaderTypes.Num();
		for (FDebugShaderPipelineInfo const& PipelineInfo : ShaderInfo.Pipelines)
		{
			NumShaders += PipelineInfo.ShaderTypes.Num();
		}
	}
	return NumShaders;
}

bool UEditorValidator_MaterialPermutation::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	const EDataValidationUsecase Usecase = InContext.GetValidationUsecase();
	if (Usecase != EDataValidationUsecase::Commandlet && Usecase != EDataValidationUsecase::PreSubmit)
	{
		return false;
	}
	if (Cast<UMaterialInstanceConstant>(InAsset) == nullptr && Cast<UMaterial>(InAsset) == nullptr)
	{
		return false;
	}
	return true;
}

EDataValidationResult UEditorValidator_MaterialPermutation::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	UMaterial* Material = Cast<UMaterial>(InAsset);
	UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(InAsset);

	if (Material || MaterialInstance)
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		int32 NumShaders = 0;

		for (UMaterialValidationGroup* Group : Groups)
		{
			if (Material && !UMaterialValidationLibrary::ValidateMaterialInGroup(Group, Material))
			{
				NumShaders = GetShaderCount(Material);
				break;
			}
			
			if (MaterialInstance && !UMaterialValidationLibrary::ValidateMaterialInstanceInGroup(Group, MaterialInstance))
			{
				NumShaders = GetShaderCount(MaterialInstance);
				break;
			}
		}

		if (NumShaders > 0)
		{
			AccumulatedShaderCount += NumShaders;

			// Need to register callback to reset AccumulatedShaderCount after validation is complete.
			if (!OnPostValidationHandle.IsValid())
			{
				OnPostValidationHandle = FEditorDelegates::OnPostAssetValidation.AddUObject(this, &UEditorValidator_MaterialPermutation::OnPostValidation);
			}

			AssetMessage(EMessageSeverity::Info)->AddText(LOCTEXT("ShaderBudget_Info", "Adds new shaders: {0}"), FText::AsNumber(NumShaders));
			AssetMessage(EMessageSeverity::Info)->AddText(LOCTEXT("ShaderBudget_Delta", "ShaderBudgetDelta: {0}"), FText::AsNumber(AccumulatedShaderCount));

			UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
			const int32 Threshold = Config->ShaderBudgetThreshold;
			if (Threshold > 0 && AccumulatedShaderCount >= Threshold)
			{
				AssetMessage(EMessageSeverity::Info)->AddText(LOCTEXT("ShaderBudget_IntegrationRequest", "ShaderBudgetIntegrationRequest"));
			}
		}
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}

	return GetValidationResult();
}

void UEditorValidator_MaterialPermutation::OnPostValidation()
{
	AccumulatedShaderCount = 0;

	// Remove delegate until next validation.
	FEditorDelegates::OnPostAssetValidation.Remove(OnPostValidationHandle);
	OnPostValidationHandle.Reset();
}

bool UMaterialEditorValidator_Permutation::Validate(UMaterialInterface* InMaterial, FMaterialEditorValidatorContext& InContext) const
{
	if (UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(InMaterial))
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/false);

		for (UMaterialValidationGroup const* Group : Groups)
		{
			if (!UMaterialValidationLibrary::ValidateMaterialInstanceInGroup(Group, MaterialInstance))
			{
				UMaterial const* BaseMaterial = MaterialInstance->GetMaterial();
				const int32 NumShaders = GetShaderCount(MaterialInstance);

				InContext.Message = FText::Format(
					LOCTEXT("MaterialEditorValidation_Warn", "This material instance creates a new permutation of Base Material '{0}'.\nA permutation of this material is likely to generate {1} unique shaders.\nCan you use an existing permutation instead?"),
					FText::FromString(BaseMaterial->GetName()),
					FText::AsNumber(NumShaders));

				return false;
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
