// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialInstanceEditorEvents.h"

#include "Materials/Material.h"
#include "Materials/MaterialCachedDataAnalysis.h"
#include "Materials/MaterialInstanceParameterUpdate.h"
#include "Materials/MaterialInterfaceEditorOnlyData.h"
#include "Materials/MaterialInterfaceExtension.h"
#include "Materials/MaterialLayerPaletteKey.h"
#include "Serialization/Archive.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstanceEditorEvents)

#if WITH_EDITOR

void FMaterialInstanceEditorEvents::SerializeEditor(FArchive& Ar)
{
	UMaterialInstance& Instance = GetOwner();
	FStaticParameterSet& LegacyParameters = Instance.GetPartial<FMaterialInstanceLegacyBuildData>().StaticParameters_DEPRECATED;
	if (Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::MaterialLayerStacksAreNotParameters)
	{
		LegacyParameters.UpdateLegacyMaterialLayersData();
	}

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::TerrainLayerWeightsAreNotParameters)
	{
		LegacyParameters.UpdateLegacyTerrainLayerWeightData();
	}

	if (Ar.IsLoading() && !LegacyParameters.IsEmpty())
	{
		Instance.StaticParametersRuntime = MoveTemp(LegacyParameters.GetRuntime());
		Instance.GetEditorOnlyData()->StaticParameters = MoveTemp(LegacyParameters.EditorOnly);
		LegacyParameters.Empty();
	}
}

void FMaterialInstanceEditorEvents::SerializeLegacyStaticParameters(FArchive& Ar)
{
	UMaterialInstance& Instance = GetOwner();
	FStaticParameterSet LegacyParameters;
	LegacyParameters.SerializeLegacy(Ar);
	Instance.StaticParametersRuntime = MoveTemp(LegacyParameters.GetRuntime());
	Instance.GetEditorOnlyData()->StaticParameters = MoveTemp(LegacyParameters.EditorOnly);
}

void FMaterialInstanceEditorEvents::ValidateCachedExpressionData(FMaterialCachedExpressionData& CachedData)
{
	UE::MaterialBuild::ValidateMaterialCachedExpressionData(CachedData, GetOwner());
}

void FMaterialInstanceEditorEvents::AppendMaterialLayerPaletteToShaderMapId(const FMaterialLayerPalette& Palette, EShaderPlatform ShaderPlatform, FMaterialShaderMapId& ShaderMapId) const
{
	FMaterialLayerPaletteKey::AppendToShaderMapId(Palette, ShaderPlatform, ShaderMapId);
}

bool FMaterialInstanceEditorEvents::UpdateParameters()
{
	UMaterialInstance& Instance = GetOwner();
	UMaterialInstanceEditorOnlyData* EditorOnly = Instance.GetEditorOnlyData();
	if (Instance.IsTemplate(RF_ClassDefaultObject) || !EditorOnly)
	{
		return false;
	}

	// The base material at the end of the parent chain.
	UMaterialInterface* Base = Instance.Parent;
	while (UMaterialInstance* ParentInstance = Cast<UMaterialInstance>(Base))
	{
		Base = ParentInstance->Parent;
	}

	bool bChanged = false;
	if (UMaterial* BaseMaterial = Cast<UMaterial>(Base))
	{
		bChanged = FMaterialInstanceParameterUpdate::UpdateParameterSets(Instance, Instance.StaticParametersRuntime.StaticSwitchParameters, BaseMaterial);
	}

	if (Instance.StaticParametersRuntime.bHasMaterialLayers && Instance.Parent)
	{
		FMaterialLayersFunctions ParentLayers;
		if (Instance.Parent->GetMaterialLayers(ParentLayers))
		{
			TArray<int32> RemapLayerIndices;
			if (FMaterialLayersFunctions::ResolveParent(ParentLayers,
				ParentLayers.EditorOnly,
				Instance.StaticParametersRuntime.MaterialLayers,
				EditorOnly->StaticParameters.MaterialLayers,
				RemapLayerIndices))
			{
				Instance.RemapLayerParameterIndices(RemapLayerIndices);
				bChanged = true;
			}
		}
	}

	if (bChanged)
	{
		Instance.GetPartial<FMaterialInterfaceExtension>().OnEditorMaterialChanged();
	}
	return bChanged;
}

#endif // WITH_EDITOR
