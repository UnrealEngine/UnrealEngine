// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialFunctionInstanceEditorEvents.h"

#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Engine/ToonProfile.h"
#include "Materials/MaterialFunctionInstanceBuildData.h"
#include "Materials/MaterialInstanceSupport.h"
#include "RenderAssetsLogs.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "VT/RuntimeVirtualTexture.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialFunctionInstanceEditorEvents)

#if WITH_EDITOR
void FMaterialFunctionInstanceEditorEvents::PostLoadEditorOnly()
{
	// Same rule as material instances under a final parent, the overrides are stashed and the content is reported
	UMaterialFunctionInstance& Instance = GetOwner();
	FMaterialFunctionInstanceBuildData& BuildData = Instance.GetPartial<FMaterialFunctionInstanceBuildData>();
	BuildData.EnforceFinal();
	if (BuildData.HasStashedStaticPermutationOverrides())
	{
		UE_LOGF(LogMaterial, Warning, "Material function instance '%ls' derives from final '%ls', so its static parameter overrides are blocked.",
			*Instance.GetPathName(), *GetPathNameSafe(BuildData.FindFinalAncestor()));
	}
}

void FMaterialFunctionInstanceEditorEvents::EnforceFinal()
{
	GetOwner().GetPartial<FMaterialFunctionInstanceBuildData>().EnforceFinal();
}

void FMaterialFunctionInstanceEditorEvents::EnforceFinalOnDescendants()
{
	GetOwner().GetPartial<FMaterialFunctionInstanceBuildData>().EnforceFinalOnDescendants();
}

bool FMaterialFunctionInstanceEditorEvents::GetParameterOverrideValue(EMaterialParameterType Type, const FName& ParameterName, FMaterialParameterMetadata& OutValue, FMFRecursionGuard RecursionGuard) const
{
	const UMaterialFunctionInstance& Instance = GetOwner();
	const FMemoryImageMaterialParameterInfo ParameterInfo(ParameterName);

	bool bResult = false;
	switch (Type)
	{
	case EMaterialParameterType::Scalar: bResult = GameThread_GetParameterValue(Instance.ScalarParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::Vector: bResult = GameThread_GetParameterValue(Instance.VectorParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::DoubleVector: bResult = GameThread_GetParameterValue(Instance.DoubleVectorParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::Texture: bResult = GameThread_GetParameterValue(Instance.TextureParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::TextureCollection: bResult = GameThread_GetParameterValue(Instance.TextureCollectionParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::RuntimeVirtualTexture: bResult = GameThread_GetParameterValue(Instance.RuntimeVirtualTextureParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::SparseVolumeTexture: bResult = GameThread_GetParameterValue(Instance.SparseVolumeTextureParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::ToonProfile: bResult = GameThread_GetParameterValue(Instance.ToonProfileParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::MaterialCacheField: bResult = GameThread_GetParameterValue(Instance.MaterialCacheFieldParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::Font: bResult = GameThread_GetParameterValue(Instance.FontParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::StaticSwitch: bResult = GameThread_GetParameterValue(Instance.StaticSwitchParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::ParameterCollection: bResult = GameThread_GetParameterValue(Instance.ParameterCollectionParameterValues, ParameterInfo, OutValue); break;
	case EMaterialParameterType::StaticComponentMask: bResult = GameThread_GetParameterValue(Instance.StaticComponentMaskParameterValues, ParameterInfo, OutValue); break;
	default: checkNoEntry(); break;
	}

	if (!bResult && Instance.Parent && !RecursionGuard.Contains(&Instance))
	{
		RecursionGuard.Set(&Instance);
		bResult = Instance.Parent->GetParameterOverrideValue(Type, ParameterName, OutValue, RecursionGuard);
	}

	return bResult;
}

void FMaterialFunctionInstanceEditorEvents::AddAssetRegistryTags(FAssetRegistryTagsContext& Context) const
{
	using FAssetRegistryTag = UObject::FAssetRegistryTag;

	// Emitted only when true, a missing tag means false, so ordinary function instances carry no extra tag
	const UMaterialFunctionInstance& Instance = GetOwner();
	if (Instance.bFinal)
	{
		Context.AddTag(FAssetRegistryTag(GET_MEMBER_NAME_CHECKED(UMaterialFunctionInstance, bFinal), TEXT("True"), FAssetRegistryTag::TT_Alphabetical));
	}

	// Always emitted, so a missing tag means the asset was saved before the tag existed. Describes this asset alone, overrides
	// stashed for a final ancestor count, they are still authored on it.
	const FMaterialFunctionInstanceBuildData& BuildData = Instance.GetPartial<FMaterialFunctionInstanceBuildData>();
	const bool bHasOverrides = BuildData.HasStaticPermutationOverrides() || BuildData.HasStashedStaticPermutationOverrides();
	Context.AddTag(FAssetRegistryTag("HasStaticPermutationOverrides", bHasOverrides ? TEXT("True") : TEXT("False"), FAssetRegistryTag::TT_Alphabetical));
}

bool FMaterialFunctionInstanceEditorEvents::ValidateData(FDataValidationContext& Context) const
{
	const UMaterialFunctionInstance& Instance = GetOwner();
	const FMaterialFunctionInstanceBuildData& BuildData = Instance.GetPartial<FMaterialFunctionInstanceBuildData>();
	if (!BuildData.HasStashedStaticPermutationOverrides())
	{
		return true;
	}

	Context.AddError(FText::Format(NSLOCTEXT("MaterialFunctionInstance", "StaticOverrideUnderFinal", "{0} derives from final {1}, so its static parameter overrides are blocked. Clear them with Clear Blocked Overrides in the material function instance editor."),
		FText::FromString(Instance.GetPathName()), FText::FromString(GetPathNameSafe(BuildData.FindFinalAncestor()))));
	return false;
}
#endif // WITH_EDITOR
