// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidators.h"

#include "AssetRegistry/AssetDataToken.h"
#include "Logging/TokenizedMessage.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidators)

#define LOCTEXT_NAMESPACE "MaterialValidation"

bool UEditorValidator_MaterialPermutation::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	return Cast<UMaterial>(InAsset) != nullptr;
}

EDataValidationResult UEditorValidator_MaterialPermutation::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	if (UMaterial* Material = Cast<UMaterial>(InAsset))
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		for (UMaterialValidationGroup* Group : Groups)
		{
			if (!UMaterialValidationLibrary::ValidateMaterialInGroup(Group, Material))
			{
				UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
				const EMessageSeverity::Type MessageSeverity = Config->ValidationLevel == EMaterialValidationLevel::DisplayOnly ? EMessageSeverity::Info : EMessageSeverity::Error;

				TWeakObjectPtr<UMaterial> WeakMaterialPtr = MakeWeakObjectPtr(Material);
				TWeakObjectPtr<UMaterialValidationGroup> WeakGroupPtr = MakeWeakObjectPtr(Group);

				TSharedRef<FTokenizedMessage> Message = AssetMessage(MessageSeverity);
				Message->AddText(LOCTEXT("EditorValidation_Fail", "This is an unapproved new material in:"));
				Message->AddToken(FAssetDataToken::Create(Group));
			}
		}
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}

	return GetValidationResult();
}

bool UEditorValidator_MaterialInstancePermutation::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	return Cast<UMaterialInstanceConstant>(InAsset) != nullptr;
}

EDataValidationResult UEditorValidator_MaterialInstancePermutation::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	if (UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(InAsset))
	{
		TArray<UMaterialValidationGroup*> Groups;
		UMaterialValidationLibrary::GetAllGroups(Groups, /*bInSyncLoad*/true);

		for (UMaterialValidationGroup* Group : Groups)
		{
			if (!UMaterialValidationLibrary::ValidateMaterialInstanceInGroup(Group, MaterialInstance))
			{
				UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
				const EMessageSeverity::Type MessageSeverity = Config->ValidationLevel == EMaterialValidationLevel::DisplayOnly ? EMessageSeverity::Info : EMessageSeverity::Error;

				TWeakObjectPtr<UMaterialInstance> WeakMaterialInstancePtr = MakeWeakObjectPtr(MaterialInstance);
				TWeakObjectPtr<UMaterialValidationGroup> WeakGroupPtr = MakeWeakObjectPtr(Group);

				TSharedRef<FTokenizedMessage> Message = AssetMessage(MessageSeverity);
				Message->AddText(LOCTEXT("EditorValidation_Fail", "The material instance creates a new material permutation in:"));
				Message->AddToken(FAssetDataToken::Create(Group));
			}
		}
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}

	return GetValidationResult(); 
}

/** 
 * Get the number of shaders associated with a material instance.
 * These _may_ be deduplicated with other material instances, so this is an upper
 * limit estimate of the cost.
 * todo: Calculate for other platforms, or at least the current preview platform.
 * todo: Can we get an estimate of memory cost too?
 */
static int32 GetShaderCount(UMaterialInstance* InMaterialInstance)
{
	TArray<FDebugShaderTypeInfo> ShaderInfos;
	InMaterialInstance->GetShaderTypes(GMaxRHIShaderPlatform, nullptr, ShaderInfos);
	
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
