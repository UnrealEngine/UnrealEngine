// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The Substrate expressions' GatherSubstrateMaterialInfo: what a material's Front Material graph connects, shades with and refers to.

#if WITH_EDITOR

#include "Engine/SpecularProfile.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/ToonProfile.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitions.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/SubstrateMaterialInfo.h"

// Adds what Substrate shades a shading model selected on a converted material as.
static void AddSelectedShadingModel(FSubstrateMaterialInfo& SubstrateMaterialInfo, EMaterialShadingModel ShadingModel)
{
	switch (ShadingModel)
	{
	case MSM_Unlit: SubstrateMaterialInfo.AddShadingModel(SSM_Unlit); break;
	case MSM_DefaultLit: SubstrateMaterialInfo.AddShadingModel(SSM_DefaultLit); break;
	case MSM_Subsurface: SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceWrap); break;
	case MSM_PreintegratedSkin: SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceWrap); break;
	case MSM_ClearCoat: SubstrateMaterialInfo.AddShadingModel(SSM_ClearCoat); break;
	case MSM_SubsurfaceProfile: SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceProfile); break;
	case MSM_TwoSidedFoliage: SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceThinTwoSided); break;
	case MSM_Hair: SubstrateMaterialInfo.AddShadingModel(SSM_Hair); break;
	case MSM_Cloth: SubstrateMaterialInfo.AddShadingModel(SSM_Cloth); break;
	case MSM_Eye: SubstrateMaterialInfo.AddShadingModel(SSM_Eye); break;
	case MSM_SingleLayerWater: SubstrateMaterialInfo.AddShadingModel(SSM_SingleLayerWater); break;
	case MSM_ThinTranslucent: SubstrateMaterialInfo.AddShadingModel(SSM_ThinTranslucent); break;
	default: break;
	}
}

void UMaterialExpressionSubstrateShadingModels::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected input
	if (BaseColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	if (Metallic.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Metallic); }
	if (Specular.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Specular); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (Anisotropy.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Anisotropy); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (Normal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }
	if (Tangent.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Tangent); }
	if (SubSurfaceColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_SubsurfaceColor); }
	if (ClearCoat.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData0); }
	if (ClearCoatRoughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData1); }
	if (Opacity.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Opacity); }

	if (ShadingModel.IsConnected())
	{
		SubstrateMaterialInfo.AddPropertyConnected(MP_ShadingModel);

		// If the ShadingModel pin is plugged in, we must use a shading model from expression path.
		SubstrateMaterialInfo.SetShadingModelFromExpression(true);
	}
	else
	{
		// If the ShadingModel pin is NOT plugged in, we simply use the shading model selected on the root node drop box.
		AddSelectedShadingModel(SubstrateMaterialInfo, ShadingModelOverride);
	}

	if (SubsurfaceProfile)
	{
		SubstrateMaterialInfo.AddSubsurfaceProfile(SubsurfaceProfile);
	}
}

void UMaterialExpressionSubstrateSlabBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected inputs
	if (DiffuseAlbedo.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_DiffuseColor); }
	if (F0.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_SpecularColor); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (Anisotropy.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Anisotropy); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (Normal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }
	if (Tangent.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Tangent); }
	if (SSSMFP.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_SubsurfaceColor); }

	if (HasSSS())
	{
		// We still do not know if this is going to be a real SSS node because it is only possible for BSDF at the bottom of the stack. Nevertheless, we take the worst case into account.
		if (SubsurfaceProfile)
		{
			// When a profile is specified, Substrate request the SubsurfaceProfile shading model.
			SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceProfile);
			SubstrateMaterialInfo.AddSubsurfaceProfile(SubsurfaceProfile);
		}
		else
		{
			// Without a profile, the sub-surface type selects the shading model the material is classified as. This mirrors ConvertSlabExpressionMaterialSubSurfaceType.
			switch (SubSurfaceType)
			{
			case EMaterialSubSurfaceType::MSS_Wrap:
				SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceWrap);
				break;
			case EMaterialSubSurfaceType::MSS_TwoSidedWrap:
				SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceThinTwoSided);
				break;
			default:
				// Diffusion and SimpleVolume types rely on the subsurface post process, so they are classified as MFP base subsurafce diffusion. (resolving to SubsurfaceProfile in RebuildShadingModelField).
				SubstrateMaterialInfo.AddShadingModel(SSM_SubsurfaceMFP);
				break;
			}
		}
	}
	else
	{
		SubstrateMaterialInfo.AddShadingModel(SSM_DefaultLit);
	}

	if (HasSpecularProfile())
	{
		SubstrateMaterialInfo.AddSpecularProfile(SpecularProfile);
	}

	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateSimpleClearCoatBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected inputs
	if (DiffuseAlbedo.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	SubstrateMaterialInfo.AddPropertyConnected(MP_Metallic); // Metallic is always connected with Diffuse/F0 parameterisation
	if (F0.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Specular); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (Normal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }

	SubstrateMaterialInfo.AddShadingModel(SSM_ClearCoat);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateVolumetricFogCloudBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_VolumetricFogCloud);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateLightFunction::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_LightFunction);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstratePostProcess::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_PostProcess);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateUI::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_UI);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateConvertToDecal::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInput = DecalMaterial.GetTracedInput();
	if (TracedInput.Expression)
	{
		TracedInput.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInput.OutputIndex);
	}
	SubstrateMaterialInfo.AddShadingModel(SSM_Decal);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateUnlitBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	SubstrateMaterialInfo.AddShadingModel(SSM_Unlit);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateHairBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected inputs
	if (BaseColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	if (Specular.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Specular); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (Tangent.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); } // Hair tangent is specified on MP_Normal pin. So the world space normal is the default tangent, we keep this to have it match the legacy behavior.

	SubstrateMaterialInfo.AddShadingModel(SSM_Hair);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateEyeBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected inputs
	if (DiffuseColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (CorneaNormal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }
	if (IrisNormal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Tangent); }
	if (IrisPlaneNormal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Tangent); }
	if (IrisMask.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData0); }
	if (IrisDistance.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData1); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (SubsurfaceProfile)
	{
		SubstrateMaterialInfo.AddSubsurfaceProfile(SubsurfaceProfile);
	}
	SubstrateMaterialInfo.AddShadingModel(SSM_Eye);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateSingleLayerWaterBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// Track connected inputs
	if (BaseColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	if (Metallic.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Metallic); }
	if (Specular.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Specular); }
	if (Roughness.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (EmissiveColor.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (Normal.IsConnected()) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }

	SubstrateMaterialInfo.AddShadingModel(SSM_SingleLayerWater);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateToonBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_Toon);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	FExpressionInput TracedToonProfile = ToonProfile.GetTracedInput();
	if (TracedToonProfile.Expression)
	{
		TracedToonProfile.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedToonProfile.OutputIndex);
	}

	if (Anisotropy.IsConnected())
	{
		SubstrateMaterialInfo.AddPropertyConnected(MP_Anisotropy);
	}
}

void UMaterialExpressionSubstrateVolumetric6AxisBSDF::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	SubstrateMaterialInfo.AddShadingModel(SSM_Volumetric6Axis);
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

void UMaterialExpressionSubstrateToonProfileParameter::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (ToonProfile != nullptr)
	{
		SubstrateMaterialInfo.AddToonProfile(ToonProfile, ParameterName);
	}
}

void UMaterialExpressionSubstrateSelectToonProfile::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	// No need to push / pop the substrate stack tree as this is not used to build the substrate tree.
	// We only need to parse the graph to gather ToonProfile Parameters.

	FExpressionInput TracedInputA = A.GetTracedInput();
	FExpressionInput TracedInputB = B.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	if (TracedInputB.Expression)
	{
		TracedInputB.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputB.OutputIndex);
	}
}

void UMaterialExpressionSubstrateHorizontalMixing::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputA = Foreground.GetTracedInput();
	FExpressionInput TracedInputB = Background.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	if (TracedInputB.Expression)
	{
		TracedInputB.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputB.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateVerticalLayering::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputTop = Top.GetTracedInput();
	FExpressionInput TracedInputBase = Base.GetTracedInput();
	if (TracedInputTop.Expression)
	{
		TracedInputTop.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputTop.OutputIndex);
	}
	if (TracedInputBase.Expression)
	{
		TracedInputBase.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputBase.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateAdd::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputA = A.GetTracedInput();
	FExpressionInput TracedInputB = B.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	if (TracedInputB.Expression)
	{
		TracedInputB.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputB.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateWeight::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputA = A.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateSelect::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputA = A.GetTracedInput();
	FExpressionInput TracedInputB = B.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	if (TracedInputB.Expression)
	{
		TracedInputB.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputB.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

void UMaterialExpressionSubstrateMetallicCorrection::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	if (!SubstrateMaterialInfo.PushSubstrateTreeStack())
	{
		return;
	}

	FExpressionInput TracedInputA = A.GetTracedInput();
	if (TracedInputA.Expression)
	{
		TracedInputA.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, TracedInputA.OutputIndex);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);

	SubstrateMaterialInfo.PopSubstrateTreeStack();
}

uint64 UMaterialExpressionSubstrateConvertMaterialAttributes::GetConnectedMaterialAttributesInputs(const UMaterial* InMaterial)
{
	return InMaterial ? FMaterialAttributeDefinitions::GetConnectedMaterialAttributesBitmask(InMaterial->GetPartial<FMaterialBuildData>().GetExpressions()) : 0;
}

void UMaterialExpressionSubstrateConvertMaterialAttributes::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	const uint64 Cached = GetConnectedMaterialAttributesInputs(Material);

	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_BaseColor)) { SubstrateMaterialInfo.AddPropertyConnected(MP_BaseColor); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Metallic)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Metallic); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Specular)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Specular); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Roughness)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Roughness); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Anisotropy)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Anisotropy); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_EmissiveColor)) { SubstrateMaterialInfo.AddPropertyConnected(MP_EmissiveColor); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Normal)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Normal); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Tangent)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Tangent); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_SubsurfaceColor)) { SubstrateMaterialInfo.AddPropertyConnected(MP_SubsurfaceColor); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_CustomData0)) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData0); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_CustomData1)) { SubstrateMaterialInfo.AddPropertyConnected(MP_CustomData1); }
	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_Opacity)) { SubstrateMaterialInfo.AddPropertyConnected(MP_Opacity); }

	if (FMaterialAttributeDefinitions::IsAttributeInBitmask(Cached, MP_ShadingModel) || ShadingModelOverride == MSM_FromMaterialExpression)
	{
		SubstrateMaterialInfo.AddPropertyConnected(MP_ShadingModel);

		// If the ShadingModel pin is plugged in, we must use a shading model from expression path.
		SubstrateMaterialInfo.SetShadingModelFromExpression(true);
	}
	else
	{
		// If the ShadingModel pin is NOT plugged in, we simply use the shading model selected on the root node drop box.
		AddSelectedShadingModel(SubstrateMaterialInfo, ShadingModelOverride);
	}

	if (SubsurfaceProfile)
	{
		SubstrateMaterialInfo.AddSubsurfaceProfile(SubsurfaceProfile);
	}
	SubstrateMaterialInfo.AddGuid(MaterialExpressionGuid);
}

#endif // WITH_EDITOR
