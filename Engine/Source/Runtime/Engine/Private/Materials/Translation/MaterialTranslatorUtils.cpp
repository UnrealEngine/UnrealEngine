// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialSharedPrivate.h"

#if WITH_EDITOR

#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Texture.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionUserSceneTexture.h"
#include "Misc/AsciiSet.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderCooker/TextureBuildData.h"
#include "RenderUtils.h"
#include "RHIShaderFormatDefinitions.inl"
#include "SubstrateDefinitions.h"

namespace UE::MaterialTranslatorUtils
{

const TCHAR* GetVTAddressMode(TextureAddress Address)
{
	switch (Address)
	{
		case TA_Wrap: return TEXT("VTADDRESSMODE_WRAP");
		case TA_Clamp: return TEXT("VTADDRESSMODE_CLAMP");
		case TA_Mirror: return TEXT("VTADDRESSMODE_MIRROR");
		default: checkNoEntry(); return nullptr;
	}
}

void GetTextureAddressForSamplerSource(const UTexture* InTexture, ESamplerSourceMode InSamplerSource, TextureAddress& OutStaticAddressX, TextureAddress& OutStaticAddressY, TextureAddress& OutStaticAddressZ)
{
	// StaticAddress mode at time of compile
	// This may not be 100% correct, if SamplerSource is set to 'SSM_FromTextureAsset', as texture parameter may change the address mode in a derived instance
	OutStaticAddressX = TA_Wrap;
	OutStaticAddressY = TA_Wrap;
	OutStaticAddressZ = TA_Wrap;

	if (InTexture && InTexture->GetPartial<FTextureBuildData>().Source.GetNumBlocks() > 1)
	{
		// UDIM (multi-block) texture are forced to use wrap address mode
		// This is important for supporting VT stacks made from UDIMs with differing number of blocks, as this requires wrapping vAddress for certain layers
		OutStaticAddressX = TA_Wrap;
		OutStaticAddressY = TA_Wrap;
		OutStaticAddressZ = TA_Wrap;
	}
	else
	{
		switch (InSamplerSource)
		{
			case SSM_FromTextureAsset:
				if (InTexture)
				{
					OutStaticAddressX = InTexture->GetTextureAddressX();
					OutStaticAddressY = InTexture->GetTextureAddressY();
					OutStaticAddressZ = InTexture->GetTextureAddressZ();
				}
				break;
			case SSM_Wrap_WorldGroupSettings:
				OutStaticAddressX = TA_Wrap;
				OutStaticAddressY = TA_Wrap;
				OutStaticAddressZ = TA_Wrap;
				break;
			case SSM_Clamp_WorldGroupSettings:
			case SSM_TerrainWeightmapGroupSettings:
				OutStaticAddressX = TA_Clamp;
				OutStaticAddressY = TA_Clamp;
				OutStaticAddressZ = TA_Clamp;
				break;
			default:
				checkNoEntry();
				break;
			}
	}
}

bool IsLWCEnabled()
{
	static IConsoleVariable* CVarLWCIsEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MaterialEditor.LWCEnabled"));
	const bool bLWCIsEnabled = CVarLWCIsEnabled ? CVarLWCIsEnabled->GetBool() : true;
	return bLWCIsEnabled;
}

int32 GetLWCTruncateMode()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MaterialEditor.LWCTruncateMode"));
	const int32 LWCTruncateValue = CVar ? CVar->GetValueOnAnyThread() : 0;
	return LWCTruncateValue;
}

EMaterialCommonBasis GetMaterialCommonBasis(EMaterialVectorCoordTransformSource X)
{
	static const EMaterialCommonBasis ConversionTable[] = {
		MCB_Tangent,					// TRANSFORMSOURCE_Tangent
		MCB_Local,						// TRANSFORMSOURCE_Local
		MCB_World,						// TRANSFORMSOURCE_World
		MCB_View,						// TRANSFORMSOURCE_View
		MCB_Camera,						// TRANSFORMSOURCE_Camera
		MCB_MeshParticle,				// TRANSFORMSOURCE_Particle
		MCB_Instance,					// TRANSFORMSOURCE_Instance
	};
	static_assert(
		EMaterialVectorCoordTransformSource::TRANSFORMSOURCE_MAX == UE_ARRAY_COUNT(ConversionTable),
		"Mapping of enum EMaterialVectorCoordTransformSource to EMaterialCommonBasis is out of sync; ConversionTable[] array needs to be updated!");
	return ConversionTable[X];
}

EMaterialCommonBasis GetMaterialCommonBasis(EMaterialVectorCoordTransform X)
{
	static const EMaterialCommonBasis ConversionTable[] = {
		MCB_Tangent,					// TRANSFORM_Tangent
		MCB_Local,						// TRANSFORM_Local
		MCB_World,						// TRANSFORM_World
		MCB_View,						// TRANSFORM_View
		MCB_Camera,						// TRANSFORM_Camera
		MCB_MeshParticle,				// TRANSFORM_Particle
		MCB_Instance,					// TRANSFORM_Instance
	};
	static_assert(
		EMaterialVectorCoordTransform::TRANSFORM_MAX == UE_ARRAY_COUNT(ConversionTable),
		"Mapping of enum EMaterialVectorCoordTransform to EMaterialCommonBasis is out of sync; ConversionTable[] array needs to be updated!");
	return ConversionTable[X];
}

EMaterialCommonBasis GetMaterialCommonBasis(EMaterialPositionTransformSource X)
{
	static const EMaterialCommonBasis ConversionTable[] = {
		MCB_Local,						// TRANSFORMPOSSOURCE_Local
		MCB_World,						// TRANSFORMPOSSOURCE_World
		MCB_PeriodicWorld,				// TRANSFORMPOSSOURCE_PeriodicWorld
		MCB_TranslatedWorld,			// TRANSFORMPOSSOURCE_TranslatedWorld
		MCB_FirstPerson,				// TRANSFORMPOSSOURCE_FirstPersonTranslatedWorld
		MCB_View,						// TRANSFORMPOSSOURCE_View
		MCB_Camera,						// TRANSFORMPOSSOURCE_Camera
		MCB_MeshParticle,				// TRANSFORMPOSSOURCE_Particle
		MCB_Instance,					// TRANSFORMPOSSOURCE_Instance
	};
	static_assert(
		EMaterialPositionTransformSource::TRANSFORMPOSSOURCE_MAX == UE_ARRAY_COUNT(ConversionTable),
		"Mapping of enum EMaterialPositionTransformSource to EMaterialCommonBasis is out of sync; ConversionTable[] array needs to be updated!");
	return ConversionTable[X];
}

bool IsFloatPowerOfTwo(float InValue)
{
	return ((*reinterpret_cast<int*>(&InValue)) & 0x007FFFFF) == 0; // zero mantisse
}

} // namespace UE::MaterialTranslatorUtils


namespace UE::MaterialTranslatorUtils
{

FString GenerateUserSceneTextureRemapHLSLDefines(const FMaterialCompilationOutput& CompilationOutput)
{
	if (CompilationOutput.UserSceneTextureInputs.IsEmpty())
	{
		return TEXT("");
	}

	FString UserSceneTextureEnumRemap;
	FString UserSceneTextureNameRemap;
	int32 PostProcessIndex = 0;
	for (int32 UserIndex = 0; UserIndex < CompilationOutput.UserSceneTextureInputs.Num();)
	{
		if (PostProcessIndex >= kPostProcessMaterialInputCountMax)
		{
			// If we run out of slots, go ahead and generate something that will still compile -- this should be detected and fail earlier.
			UserSceneTextureEnumRemap.Appendf(TEXT("#define PPI_UserSceneTexture%d -1\n"), UserIndex);
			UserIndex++;
		}
		else if (CompilationOutput.IsSceneTextureUsed((ESceneTextureId)(PPI_PostProcessInput0 + PostProcessIndex)))
		{
			// This slot is used by a SceneTexture node somewhere else in the material, skip over it
			PostProcessIndex++;
		}
		else
		{
			UserSceneTextureEnumRemap.Appendf(TEXT("#define PPI_UserSceneTexture%d PPI_PostProcessInput%d\n"), UserIndex, PostProcessIndex);

			// If the name is a token, add another define including the name.  This allows custom HLSL to easily reference a named input,
			// without worrying about the remapping of the name.
			constexpr FAsciiSet TokenStartChars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
			constexpr FAsciiSet TokenContinueChars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

			FString UserInputName = CompilationOutput.UserSceneTextureInputs[UserIndex].ToString();
			if (TokenStartChars.Test(UserInputName[0]) && FAsciiSet::HasOnly(UserInputName, TokenContinueChars))
			{
				UserSceneTextureNameRemap.Appendf(TEXT("#define PPIUser_%s PPI_PostProcessInput%d\n"), *UserInputName, PostProcessIndex);
			}

			UserIndex++;
			PostProcessIndex++;
		}
	}

	return UserSceneTextureEnumRemap + TEXT("\n") + UserSceneTextureNameRemap;
}

FString SceneTextureIdToHLSLString(ESceneTextureId TexId)
{
	// PPI_UserSceneTexture0-6 are emitted as symbols rather than numbers, so they can be remapped later using defines generated by the function above.
	if (TexId >= PPI_UserSceneTexture0 && TexId <= PPI_UserSceneTexture6)
	{
		return FString::Printf(TEXT("PPI_UserSceneTexture%d"), TexId - PPI_UserSceneTexture0);
	}
	else
	{
		return FString::Printf(TEXT("%d"), TexId);
	}
}

EWorldPositionIncludedOffsets GetWorldPositionTypeWithOrigin(EPositionOrigin PositionOrigin, bool IncludeOffsets)
{
	switch (PositionOrigin)
	{
	case EPositionOrigin::Absolute: return IncludeOffsets ? WPT_Default : WPT_ExcludeAllShaderOffsets;
	case EPositionOrigin::CameraRelative: return IncludeOffsets ? WPT_CameraRelative : WPT_CameraRelativeNoOffsets;
	default: checkNoEntry();
	}
	return WPT_Default;
}

FName GetWorldPositionInputName(EPositionOrigin PositionOrigin)
{
	switch (PositionOrigin)
	{
	case EPositionOrigin::CameraRelative: return TEXT("Translated World Position");
	case EPositionOrigin::Absolute: return TEXT("World Position");
	default: checkNoEntry();
	}
	return FName();
}

// FMaterialResource::IsTranslucencyAfterDOFEnabled
static bool IsTranslucencyAfterDOFEnabled(UMaterial* Material)
{
	return Material->TranslucencyPass == MTP_AfterDOF
		&& !Material->IsUIMaterial()
		&& !Material->IsDeferredDecal();
}

// FMaterialResource::IsTranslucencyAfterMotionBlurEnabled
static bool IsTranslucencyAfterMotionBlurEnabled(UMaterial* Material)
{
	return Material->TranslucencyPass == MTP_AfterMotionBlur
		&& !Material->IsUIMaterial()
		&& !Material->IsDeferredDecal();
}

EMaterialValueType GetTexturePropertyValueType(EMaterialValueType TextureType)
{
	return (TextureType == MCT_VolumeTexture || TextureType == MCT_Texture2DArray || TextureType == MCT_SparseVolumeTexture) ? MCT_Float3 : MCT_Float2;
}

void FinalCompileValidation(
	UMaterial* Material,
	const FMaterialCompilationOutput& MaterialCompilationOutput,
	FMaterialShadingModelField MaterialShadingModels,
	EBlendMode BlendMode,
	ETranslucencyLightingMode TranslucencyLightingMode,
	bool bHasFrontMaterialExpr,
	EShaderPlatform Platform,
	TArray<FString>& OutErrors)
{
	const bool bSubstrateEnabled = Substrate::IsSubstrateEnabled();
	const bool bSubstrateHiddenConversionEnabled = Substrate::IsHiddenMaterialAssetConversionEnabled();
	const bool bSubstrateFrontMaterialPluggedIn = bHasFrontMaterialExpr;
	const EMaterialDomain Domain = Material->MaterialDomain;

	// If Substrate is enabled or if this is a Substrate material cooked/used in non-Substrate mode, 
	// we disable this warning as Substrate supports 'colored transmittance only' mode (i.e, modulate).
	if (!bSubstrateEnabled && !bHasFrontMaterialExpr && IsModulateBlendMode(BlendMode) && MaterialShadingModels.IsLit() && !Material->IsDeferredDecal())
	{
		OutErrors.Add(TEXT("Dynamically lit translucency is not supported for BLEND_Modulate materials."));
	}

	if (Domain == MD_Surface)
	{
		if (IsModulateBlendMode(BlendMode) && IsTranslucencyAfterDOFEnabled(Material) && !(RHISupportsDualSourceBlending(Platform) || IsMobilePlatform(Platform)))
		{
			OutErrors.Add(TEXT("Translucency after DOF with BLEND_Modulate is only allowed on mobile platforms or desktop platforms that support dual-blending. Consider using BLEND_Translucent with black emissive"));
		}
	}

	if (MaterialCompilationOutput.RequiresSceneColorCopy())
	{
		if (Domain != MD_Surface)
		{
			OutErrors.Add(TEXT("Only 'surface' material domain can use the scene color node."));
		}
		else if (!IsTranslucentBlendMode(BlendMode))
		{
			OutErrors.Add(TEXT("Only translucent materials can use the scene color node."));
		}
	}

	if (IsAlphaHoldoutBlendMode(BlendMode) && !Material->IsPostProcessMaterial())
	{
		if (!MaterialShadingModels.IsUnlit())
		{
			OutErrors.Add(TEXT("Alpha Holdout blend mode must use unlit shading model."));
		}

		const int32 FnMainVersion = Material->GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID);

		// Note: As a retroactive fix for content failing to cook, we use the closest fn main version change to constrain the error only to recently created materials.
		if (FnMainVersion > FFortniteMainBranchObjectVersion::LandscapeTargetLayersInLandscapeActor)
		{
			if (IsTranslucencyAfterDOFEnabled(Material) || IsTranslucencyAfterMotionBlurEnabled(Material))
			{
				// We must write into the alpha channel of the SceneColor now for later translucents rendered after DOF to be able to be affected by the alpha.
				OutErrors.Add(TEXT("Alpha Holdout blend mode must use BeforeDOF under Translucency / Advanced / Translucency Pass."));
			}
		}
	}

	if (Domain == MD_Volume && BlendMode != BLEND_Additive)
	{
		OutErrors.Add(TEXT("Volume materials must use an Additive blend mode."));
	}
	if (Domain == MD_Volume && Material->GetUsageByFlag(MATUSAGE_SkeletalMesh))
	{
		OutErrors.Add(TEXT("Volume materials are not compatible with skinned meshes: they are voxelised as boxes anyway. Please disable UsedWithSkeletalMesh on the material."));
	}

	if (Domain == MD_LightFunction && !IsOpaqueBlendMode(BlendMode))
	{
		OutErrors.Add(TEXT("Light function materials must be opaque."));
	}

	if (Domain == MD_LightFunction && MaterialShadingModels.IsLit())
	{
		OutErrors.Add(TEXT("Light function materials must use unlit."));
	}

	if (Domain == MD_PostProcess && MaterialShadingModels.IsLit())
	{
		OutErrors.Add(TEXT("Post process materials must use unlit."));
	}

	if (Material->bAllowNegativeEmissiveColor && MaterialShadingModels.IsLit())
	{
		OutErrors.Add(TEXT("Only unlit materials can output negative emissive color."));
	}

	if (Material->bIsSky && (!MaterialShadingModels.IsUnlit() || !(IsOpaqueOrMaskedBlendMode(BlendMode))))
	{
		OutErrors.Add(TEXT("Sky materials must be opaque or masked, and unlit. They are expected to completely replace the background."));
	}

	if (MaterialShadingModels.HasShadingModel(MSM_SingleLayerWater))
	{
		if (!IsOpaqueOrMaskedBlendMode(BlendMode))
		{
			OutErrors.Add(TEXT("SingleLayerWater materials must be opaque or masked."));
		}
		if (!MaterialShadingModels.HasOnlyShadingModel(MSM_SingleLayerWater))
		{
			OutErrors.Add(TEXT("SingleLayerWater materials cannot be combined with other shading models.")); // Simply untested for now
		}

		if (!Material->HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSingleLayerWaterMaterialOutput>()
			&& (!bSubstrateEnabled || (bSubstrateHiddenConversionEnabled && !bSubstrateFrontMaterialPluggedIn))
			)
		{
			OutErrors.Add(TEXT("SingleLayerWater materials requires the use of SingleLayerWaterMaterial output node."));
		}
	}

	if (MaterialShadingModels.HasShadingModel(MSM_ThinTranslucent))
	{
		if (!IsTranslucentOnlyBlendMode(BlendMode))
		{
			OutErrors.Add(TEXT("ThinTranslucent materials must be translucent."));
		}

		if (TranslucencyLightingMode != ETranslucencyLightingMode::TLM_SurfacePerPixelLighting)
		{
			OutErrors.Add(TEXT("ThinTranslucent materials must use Surface Per Pixel Lighting (Translucency->LightingMode=Surface ForwardShading).\n"));
		}
		if (!MaterialShadingModels.HasOnlyShadingModel(MSM_ThinTranslucent))
		{
			OutErrors.Add(TEXT("ThinTranslucent materials cannot be combined with other shading models.")); // Simply untested for now
		}
		if (!Material->HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionThinTranslucentMaterialOutput>())
		{
			OutErrors.Add(TEXT("ThinTranslucent materials requires the use of ThinTranslucentMaterial output node."));
		}
		if (IsTranslucencyAfterMotionBlurEnabled(Material))
		{
			// We don't currently have a separate translucency modulation pass for After Motion Blur
			OutErrors.Add(TEXT("ThinTranslucent materials are not currently supported in the \"After Motion Blur\" translucency pass."));
		}
	}

	if (Material->HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionAbsorptionMediumMaterialOutput>())
	{
		// User placed an AbsorptionMedium node, make sure default lit is being used
		if (!MaterialShadingModels.HasShadingModel(MSM_DefaultLit))
		{
			OutErrors.Add(TEXT("AbsorptionMedium custom output requires Default Lit shading model."));
		}
		if (Material->RefractionMethod != RM_IndexOfRefraction && Material->RefractionMethod != RM_IndexOfRefractionFromF0)
		{
			OutErrors.Add(TEXT("AbsorptionMedium custom output requires \"Index of Refraction\" as the \"Refraction Mode\"."));
		}
	}

	if (Domain == MD_DeferredDecal && !(IsTranslucentOnlyBlendMode(BlendMode) || BlendMode == BLEND_AlphaComposite || IsModulateBlendMode(BlendMode)))
	{
		// We could make the change for the user but it would be confusing when going to DeferredDecal and back
		// or we would have to pay a performance cost to make the change more transparently.
		// The change saves performance as with translucency we don't need to test for MeshDecals in all opaque rendering passes
		const TCHAR* AllowedBlendModes = bSubstrateEnabled ? 
			TEXT("TranslucentGreyTransmittance, TranslucentColorTransmittance, AlphaComposite (Premultiplied Alpha), or ColoredTransmittanceOnly.") :
			TEXT("Translucent, AlphaComposite(Premultiplied Alpha), or Modulate.");

		OutErrors.Add(FString::Printf(TEXT("Material using the DeferredDecal domain can only use the Blend Modes %s"), AllowedBlendModes));
	}

	int32 NumPostProcessInputs = MaterialCompilationOutput.GetNumPostProcessInputsUsed();
	if (NumPostProcessInputs > kPostProcessMaterialInputCountMax)
	{
		OutErrors.Add(FString::Printf(TEXT("Maximum Scene Texture post process inputs exceeded (%d > %d), between SceneTexture nodes with PostProcessInputs or UserSceneTexture nodes."), NumPostProcessInputs, kPostProcessMaterialInputCountMax));
	}

	if (IsModulateBlendMode(BlendMode) && IsTranslucencyAfterMotionBlurEnabled(Material))
	{
		// We don't currently have a separate translucency modulation pass for After Motion Blur
		OutErrors.Add(TEXT("Blend Mode \"Modulate\" materials are not currently supported in the \"After Motion Blur\" translucency pass."));
	}
}

enum class AsciiFlags
{
	TerminatorOrSlash = (1 << 0),	// Null terminator OR slash
	Whitespace = (1 << 1),			// Includes other special characters below 32 (in addition to tab / newline)
	Other = (1 << 2),				// Anything else not one of the other types
	SymbolStart = (1 << 3),			// Letters plus underscore (anything that can start a symbol)
	Digit = (1 << 4),
	Dot = (1 << 5),
	Quote = (1 << 6),
	Hash = (1 << 7),
};

static uint8 AsciiFlagTable[256] =
{
	1,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2,		// Treat all special characters as whitespace

	2,4,64,128,4,4,4,4,			// 34 == Quote  35 == Hash
	4,4,4,4,4,4,32,1,			// 46 == Dot    47 == Slash
	16,16,16,16,16,16,16,16,	// Digits 0-7
	16,16,4,4,4,4,4,4,			// Digits 8-9

	4,8,8,8,8,8,8,8, 8,8,8,8,8,8,8,8, 8,8,8,8,8,8,8,8, 8,8,8,4,4,4,4,8,		// Upper case letters,  95 == Underscore
	4,8,8,8,8,8,8,8, 8,8,8,8,8,8,8,8, 8,8,8,8,8,8,8,8, 8,8,8,4,4,4,4,4,		// Lower case letters

	4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4,		// Treat all non-ASCII characters as Other
	4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4,
	4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4,
	4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4, 4,4,4,4,4,4,4,4,
};

const TCHAR* FindHlslIdentifierInCode(const TCHAR*& Code, const TCHAR* Identifier, TArray<FStringView>& OutCompoundTokens)
{
	FStringView RootIdentifier;
	OutCompoundTokens.Empty();

	#define FETCH_ASCII_FLAG_TABLE(CHARACTER) AsciiFlagTable[(uint8)FMath::Min(CHARACTER, (TCHAR)UINT8_MAX)]

	const TCHAR* SearchChar = Code;
	uint8 SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
	bool bInCompoundIdentifier = false;

	// Scanning loop
	while (1)
	{
		static constexpr uint8 AsciiFlagsSymbol = (uint8)AsciiFlags::SymbolStart | (uint8)AsciiFlags::Digit;
		static constexpr uint8 AsciiFlagsStartNumberOrDirective = (uint8)AsciiFlags::Digit | (uint8)AsciiFlags::Dot | (uint8)AsciiFlags::Hash;
		static constexpr uint8 AsciiFlagsEndNumberOrDirective = (uint8)AsciiFlags::Whitespace | (uint8)AsciiFlags::Other | (uint8)AsciiFlags::Quote | (uint8)AsciiFlags::TerminatorOrSlash;

		if (SearchCharFlag & (uint8)AsciiFlags::Whitespace)
		{
			// Always skip over whitespace
			SearchChar++;
			SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
		}
		else if (SearchChar[0] == '/' && (SearchChar[1] == '/' || SearchChar[1] == '*'))
		{
			// Always skip over comments
			if (SearchChar[1] == '/')
			{
				SearchChar += 2;
				while (*SearchChar && *SearchChar != '\r' && *SearchChar != '\n')
				{
					SearchChar++;
				}

				// Could be end of string, if not, skip over newline
				if (*SearchChar)
				{
					SearchChar++;
				}
			}
			else
			{
				SearchChar += 2;
				while (*SearchChar && (SearchChar[0] != '*' || SearchChar[1] != '/'))
				{
					SearchChar++;
				}

				// Could be end of string, if not, skip over comment terminator
				if (*SearchChar)
				{
					SearchChar += 2;
				}
			}
			SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
		}
		else if (!RootIdentifier.IsEmpty() && (SearchCharFlag & ((uint8)AsciiFlags::Dot)))
		{
			// Dot after an identifier starts a compound identifier
			bInCompoundIdentifier = true;
			SearchChar++;
			SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
		}
		else if (!RootIdentifier.IsEmpty() && !bInCompoundIdentifier)
		{
			// Any other character besides whitespace, comment, or dot terminates an identifier.  Check if it matches what we are searching for.
			if (RootIdentifier == Identifier)
			{
				Code = SearchChar;
				return RootIdentifier.GetData();
			}

			// Clear the state
			RootIdentifier = FStringView();
			OutCompoundTokens.Empty();

			// Don't advance character -- restart loop, no longer tracking an identifier
		}
		else if (SearchCharFlag & (uint8)AsciiFlags::SymbolStart)
		{
			// Start of an identifier, determine the bounds of the identifier
			const TCHAR* IdentifierStart = SearchChar;

			SearchChar++;
			while ((SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar)) & AsciiFlagsSymbol)
			{
				SearchChar++;
			}

			FStringView IdentifierView(IdentifierStart, SearchChar - IdentifierStart);

			// Add identifier as a compound identifier or the root identifier
			if (bInCompoundIdentifier)
			{
				OutCompoundTokens.Add(IdentifierView);
				bInCompoundIdentifier = false;
			}
			else
			{
				check(RootIdentifier.IsEmpty());
				RootIdentifier = IdentifierView;
			}
		}
		else if (!RootIdentifier.IsEmpty())
		{
			// If we reach this point, we are in an invalid syntax compound identifier, where an identifier token and dot are not followed
			// by another identifier.  Clear the state and restart parsing.
			bInCompoundIdentifier = false;
			RootIdentifier = FStringView();
			OutCompoundTokens.Empty();

			// Don't advance character -- restart loop, no longer tracking an identifier.
		}
		else if ((SearchCharFlag & (uint8)AsciiFlags::Other) || (*SearchChar == '/'))
		{
			// Not in an identifier or comment -- skip over various characters with no special handling
			SearchChar++;
			SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
		}
		else if (SearchCharFlag & AsciiFlagsStartNumberOrDirective)
		{
			// Number or directive, skip to Whitespace, Other, or Quote (numbers may contain letters or #, i.e. "1.#INF" for infinity, or "e" for an exponent)
			SearchChar++;
			while (!((SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar)) & AsciiFlagsEndNumberOrDirective))
			{
				SearchChar++;
			}
		}
		else if (SearchCharFlag & (uint8)AsciiFlags::Quote)
		{
			// Quote, skip to next Quote (or maybe end of string if text is malformed), ignoring the quote if it's escaped
			SearchChar++;
			while (*SearchChar && (*SearchChar != '\"' || *(SearchChar - 1) == '\\'))
			{
				SearchChar++;
			}

			// Could be end of string or the quote -- skip over the quote if not the null terminator
			if (*SearchChar)
			{
				SearchChar++;
			}
			SearchCharFlag = FETCH_ASCII_FLAG_TABLE(*SearchChar);
		}
		// Must be null terminator -- we've tested all other possibilities
		else
		{
			// End of string
			Code = SearchChar;
			OutCompoundTokens.Empty();
			return nullptr;
		}
	}

	#undef FETCH_ASCII_FLAG_TABLE
}

// Fixup for SceneTexture and UserSceneTexture inputs to custom HLSL.  Returns a new string, rather than modifying a Code FString
// in place, to allow the code to be shared with the HLSL tree code path (MaterialExpressionHLSL.cpp), which uses TStringBuilder.
// An empty string is returned if no fixup was required (the common case), avoiding reallocation.  OutSceneTextureInfo tracks
// which inputs are SceneTexture or UserSceneTexture (left empty if no scene textures).  A -1 indicates a scene texture input not
// directly used as a symbol in the custom HLSL, allowing the fetch to be dead stripped, while 1 is an actually used input.
//
// The goal is to allow the scene texture ID to be automatically generated in the code, without the user needing to manually
// insert the correct identifier based on settings in the connected node.  Without this fixup, the user needs to change the
// custom HLSL any time the input node changes, which is tedious and error prone.  For SceneTexture, if they (for example) change
// SceneColor to Depth, they need to change PPI_SceneColor to PPI_Depth.  For UserSceneTexture, if the name is changed from Input
// to NewInput, they need to change PPIUser_Input to PPIUser_NewInput.  Similar manual changes are also required if a completely
// different SceneTexture node is linked.  Besides substituting the ID, minimalist shorthand ".Fetch" function call style syntax
// is provided for offset fetches (accepts either float2 or two floats).  The original syntax of referencing "Input" without the
// ".ID" or ".Fetch" suffixes still works for fetching a non-offset sample.
//
//		Input.ID -> Replace text with ID enum of connected input (PPI_* or PPIUser_*)
//			Example usage:	SceneTextureFetch(Input.ID, float2(0,0))
//							SceneTextureFetch(/*Input.ID=*/ PPI_SceneColor, float2(0,0))
//
//		Input.Fetch(*) -> Replace with SceneTextureFetchFunc(Parameters, ID, *)
//			Example usage:	Input.Fetch(1,-1)
//							SceneTextureFetchFunc(Parameters, /*Input=*/ PPI_SceneColor, 1,-1)
//
// Note that this text replacement happens before preprocessor macro substitution, and so it's not possible to use the shorthand
// syntax with the user specified "InputName" as a macro argument, but you can pass "InputName.ID", for example:
//
//		// Shorthand syntax will not work, because substitution of "InputName" as the "Input" macro argument happens later in preprocess
//		#define WEIGHTED_FETCH_SCENE_TEXTURE(Input, SampleIndex) \
//			(Input.Fetch(Offsets[SampleIndex], 0) * Weights[SampleIndex])
//
//		Color += WEIGHTED_FETCH_SCENE_TEXTURE(InputName, SampleIndex);
//
//		// But the syntax that accepts a scene texture ID works fine
//		#define WEIGHTED_FETCH_SCENE_TEXTURE(InputID, SampleIndex) \
//			(SceneTextureFetch(InputID, float2(Offsets[SampleIndex], 0)) * Weights[SampleIndex])
//
//		Color += WEIGHTED_FETCH_SCENE_TEXTURE(InputName.ID, SampleIndex);
//
//		// This also works fine, because InputName is inside the macro, and not a macro argument
//		#define WEIGHTED_FETCH_SCENE_TEXTURE(SampleIndex) \
//			(InputName.Fetch(Offsets[SampleIndex], 0) * Weights[SampleIndex])

// Helpers gated by `#if NEEDS_SCENE_TEXTURES`. Artists inline these in Custom HLSL without wiring a SceneTexture pin, so
// scanning for them lets us set the define + mark the right textures used even when no scene-texture node survives analysis.
static const TCHAR* const GCustomHLSLGatedSceneTextureHelperNames[] = {
	TEXT("SceneTextureLookup"),
	TEXT("SceneTextureLookupCommon"),
	TEXT("SceneTextureFetch"),
	TEXT("SceneTextureFetchFunc"),
	TEXT("MobileSceneTextureLookup"),
};

// The UV/size helpers (GetDefaultSceneTextureUV/ClampSceneTextureUV/GetSceneTextureBufferSize/ViewSize) are intentionally
// not scanned: they compute UVs/sizes from view uniforms rather than sampling, so they need neither the define nor binding.

// Skip HLSL whitespace, line comments, and block comments. Advances Cursor in place.
static void CustomHLSL_SkipWhitespaceAndComments(const TCHAR*& Cursor)
{
	while (*Cursor)
	{
		if (FChar::IsWhitespace(*Cursor))
		{
			++Cursor;
			continue;
		}
		if (Cursor[0] == TEXT('/') && Cursor[1] == TEXT('/'))
		{
			Cursor += 2;
			while (*Cursor && *Cursor != TEXT('\n'))
			{
				++Cursor;
			}
			continue;
		}
		if (Cursor[0] == TEXT('/') && Cursor[1] == TEXT('*'))
		{
			Cursor += 2;
			while (*Cursor && !(Cursor[0] == TEXT('*') && Cursor[1] == TEXT('/')))
			{
				++Cursor;
			}
			if (*Cursor)
			{
				Cursor += 2;
			}
			continue;
		}
		break;
	}
}

// Resolve a PPI_* token to its ESceneTextureId integer value, or INDEX_NONE if unknown.
static int32 CustomHLSL_ResolvePPIToken(FStringView Token)
{
	if (!Token.StartsWith(TEXT("PPI_")))
	{
		return INDEX_NONE;
	}
	const UEnum* Enum = StaticEnum<ESceneTextureId>();
	const int64 Value = Enum ? Enum->GetValueByNameString(FString(Token)) : INDEX_NONE;
	return Value != INDEX_NONE ? static_cast<int32>(Value) : INDEX_NONE;
}

// Constant propagation: map `<ident> = <int-literal | PPI_*>` so a call whose index is a local constant (e.g.
// `int BufferIndex = 2`) still resolves to the actual texture. Idents with an unresolvable or conflicting assignment are
// poisoned to INDEX_NONE so a genuinely dynamic index is never mistaken for a constant.
static void CustomHLSL_CollectConstSceneTextureIds(const TCHAR* Code, TMap<FString, int32>& OutConstIds)
{
	const TCHAR* Cursor = Code;
	while (*Cursor)
	{
		CustomHLSL_SkipWhitespaceAndComments(Cursor);
		if (!*Cursor)
		{
			break;
		}

		// Only identifiers can be assignment targets; skip any other single character.
		if (!(FChar::IsAlpha(*Cursor) || *Cursor == TEXT('_')))
		{
			++Cursor;
			continue;
		}

		// Read the identifier token. Type keywords like `int` land here too but aren't followed by `=`, so they're ignored.
		const TCHAR* NameStart = Cursor;
		while (FChar::IsAlnum(*Cursor) || *Cursor == TEXT('_'))
		{
			++Cursor;
		}
		FString VarName(FStringView(NameStart, Cursor - NameStart));

		// Require a single `=` (assignment), rejecting `==` and compound operators (`+=`, `<=`, ...).
		CustomHLSL_SkipWhitespaceAndComments(Cursor);
		if (*Cursor != TEXT('=') || Cursor[1] == TEXT('='))
		{
			continue;
		}
		++Cursor;
		CustomHLSL_SkipWhitespaceAndComments(Cursor);

		int32 ResolvedValue = INDEX_NONE;
		if (FChar::IsDigit(*Cursor))
		{
			int32 Value = 0;
			while (FChar::IsDigit(*Cursor))
			{
				Value = Value * 10 + (*Cursor - TEXT('0'));
				++Cursor;
			}
			// Reject floats and type-suffixed literals (1.0f, 2u, ...).
			const bool bPlainInt = !(*Cursor == TEXT('.')
				|| *Cursor == TEXT('f') || *Cursor == TEXT('F')
				|| *Cursor == TEXT('u') || *Cursor == TEXT('U')
				|| FChar::IsAlnum(*Cursor) || *Cursor == TEXT('_'));
			if (bPlainInt)
			{
				ResolvedValue = Value;
			}
		}
		else if (FChar::IsAlpha(*Cursor) || *Cursor == TEXT('_'))
		{
			const TCHAR* ValStart = Cursor;
			while (FChar::IsAlnum(*Cursor) || *Cursor == TEXT('_'))
			{
				++Cursor;
			}
			ResolvedValue = CustomHLSL_ResolvePPIToken(FStringView(ValStart, Cursor - ValStart));
		}

		// Poison on any conflicting or unresolvable assignment so a dynamic reassignment isn't mistaken for a constant.
		if (int32* Existing = OutConstIds.Find(VarName))
		{
			if (*Existing != ResolvedValue)
			{
				*Existing = INDEX_NONE;
			}
		}
		else
		{
			OutConstIds.Add(VarName, ResolvedValue);
		}
	}
}

// Cursor points just after a helper identifier. Resolve the call's SceneTextureIndex arg — an integer literal, PPI_* /
// PPIUser_* token, or local constant (via ConstIds) — into OutRef. Returns false if no id could be resolved.
static bool CustomHLSL_TryResolveSceneTextureIdFromCall(const TCHAR*& Cursor, const TMap<FString, int32>& ConstIds, FCustomHLSLSceneTextureRef& OutRef)
{
	CustomHLSL_SkipWhitespaceAndComments(Cursor);
	if (*Cursor != TEXT('('))
	{
		return false;
	}
	++Cursor;

	bool bFoundId = false;
	int32 ParenDepth = 0;

	while (*Cursor)
	{
		CustomHLSL_SkipWhitespaceAndComments(Cursor);
		if (!*Cursor)
		{
			break;
		}

		if (*Cursor == TEXT('('))
		{
			++ParenDepth;
			++Cursor;
			continue;
		}
		if (*Cursor == TEXT(')'))
		{
			if (ParenDepth == 0)
			{
				++Cursor;
				return bFoundId;
			}
			--ParenDepth;
			++Cursor;
			continue;
		}

		// Only inspect tokens at the outer paren depth. Nested expressions are walked through.
		if (ParenDepth > 0 || bFoundId)
		{
			++Cursor;
			continue;
		}

		// Decimal integer literal = direct SceneTextureId; reject floats and type-suffixed literals (1.0f, 2u).
		if (FChar::IsDigit(*Cursor))
		{
			int32 Value = 0;
			while (FChar::IsDigit(*Cursor))
			{
				Value = Value * 10 + (*Cursor - TEXT('0'));
				++Cursor;
			}
			if (*Cursor == TEXT('.')
				|| *Cursor == TEXT('f') || *Cursor == TEXT('F')
				|| *Cursor == TEXT('u') || *Cursor == TEXT('U')
				|| FChar::IsAlpha(*Cursor))
			{
				while (FChar::IsAlnum(*Cursor) || *Cursor == TEXT('.') || *Cursor == TEXT('_'))
				{
					++Cursor;
				}
				continue;
			}
			OutRef.bIsUserSceneTexture = false;
			OutRef.SceneTextureId = static_cast<ESceneTextureId>(Value);
			bFoundId = true;
			continue;
		}

		// Identifier — must be PPI_* (standard) or PPIUser_<Name> (UserSceneTexture).
		if (FChar::IsAlpha(*Cursor) || *Cursor == TEXT('_'))
		{
			const TCHAR* IdStart = Cursor;
			while (FChar::IsAlnum(*Cursor) || *Cursor == TEXT('_'))
			{
				++Cursor;
			}
			FStringView Id(IdStart, Cursor - IdStart);

			if (Id.StartsWith(TEXT("PPIUser_")))
			{
				FStringView UserName = Id.RightChop(8);
				if (!UserName.IsEmpty())
				{
					OutRef.bIsUserSceneTexture = true;
					OutRef.UserSceneTexture = FName(UserName);
					bFoundId = true;
				}
				continue;
			}
			if (Id.StartsWith(TEXT("PPI_")))
			{
				const int32 Value = CustomHLSL_ResolvePPIToken(Id);
				if (Value != INDEX_NONE)
				{
					OutRef.bIsUserSceneTexture = false;
					OutRef.SceneTextureId = static_cast<ESceneTextureId>(Value);
					bFoundId = true;
				}
				continue;
			}
			// Plain identifier: resolve via constant propagation. A poisoned (INDEX_NONE) entry means dynamic — keep scanning.
			if (const int32* ConstValue = ConstIds.Find(FString(Id)))
			{
				if (*ConstValue != INDEX_NONE)
				{
					OutRef.bIsUserSceneTexture = false;
					OutRef.SceneTextureId = static_cast<ESceneTextureId>(*ConstValue);
					bFoundId = true;
				}
				continue;
			}
			// Some other identifier (Parameters, NewUV, etc.) — keep scanning.
			continue;
		}

		++Cursor;
	}

	return bFoundId;
}

// Scan the Custom HLSL for inline gated-helper calls, emitting one ref per call with its resolved SceneTextureId so it
// drives validation + UsedSceneTextures like a wired SceneTexture node; unresolvable ids fall back to a force-needs ref.
// Runs on the pre-fixup source — fixup-substituted lookups are already tracked via OutSceneTextureInfo, not here.
static void ScanCustomHLSLForSceneTextureRefs(const TCHAR* Code, TArray<FCustomHLSLSceneTextureRef>& OutRefs)
{
	if (!Code || !*Code)
	{
		return;
	}

	// Map of local `int Foo = <literal|PPI_*>` constants, used to resolve index args that aren't literals themselves.
	TMap<FString, int32> ConstIds;
	CustomHLSL_CollectConstSceneTextureIds(Code, ConstIds);

	TArray<FStringView> CompoundTokens;
	for (const TCHAR* HelperName : GCustomHLSLGatedSceneTextureHelperNames)
	{
		const TCHAR* Cursor = Code;
		while (FindHlslIdentifierInCode(Cursor, HelperName, CompoundTokens))
		{
			// A compound identifier like `Foo.SceneTextureLookupCommon` is never a real call to the helper, skip it.
			if (CompoundTokens.Num() != 0)
			{
				continue;
			}

			FCustomHLSLSceneTextureRef Ref;
			if (CustomHLSL_TryResolveSceneTextureIdFromCall(Cursor, ConstIds, Ref))
			{
				OutRefs.AddUnique(Ref);
			}
			else
			{
				// Dynamic/unresolvable id: can't validate or mark a specific texture, but still force the define so it compiles.
				FCustomHLSLSceneTextureRef ForceRef;
				ForceRef.bForceNeedsSceneTextures = true;
				OutRefs.AddUnique(ForceRef);
			}
		}
	}
}

FString CustomExpressionSceneTextureInputFixup(
	const UMaterialExpressionCustom* Custom,
	const TCHAR* Code,
	TArray<int8>& OutSceneTextureInfo,
	TArray<FCustomHLSLSceneTextureRef>& OutScannedSceneTextureRefs)
{
	// Catch inline scene-texture helper calls that don't go through a wired SceneTexture pin.
	ScanCustomHLSLForSceneTextureRefs(Code, OutScannedSceneTextureRefs);

	// No translation-warning channel exists, so log the unresolved-index case: it still builds but skips validation and
	// UsedSceneTextures binding, so results may be wrong. Author should use a literal/const PPI_* id or a SceneTexture node.
	for (const FCustomHLSLSceneTextureRef& Ref : OutScannedSceneTextureRefs)
	{
		if (Ref.bForceNeedsSceneTextures)
		{
			UE_LOGF(LogMaterial, Warning,
				"Custom HLSL expression '%ls' calls a scene-texture function with a SceneTextureId that could not be resolved statically (dynamic index). Forcing NEEDS_SCENE_TEXTURES, but scene-texture validation and UsedSceneTextures binding are skipped and results may be incorrect. Use a literal or 'const int' PPI_* index, or wire a SceneTexture node.",
				Custom ? *Custom->Description : TEXT("<unknown>"));
			break;
		}
	}

	// Allocated when required fixup is first encountered
	FString ModifiedCode;

	for (int32 InputIndex = 0; InputIndex < Custom->Inputs.Num(); InputIndex++)
	{
		const FCustomInput& Input = Custom->Inputs[InputIndex];

		if (Input.InputName.IsNone())
		{
			continue;
		}

		FExpressionInput ExpressionInput = Input.Input.GetTracedInput();
		const UMaterialExpression* Expression = ExpressionInput.Expression;
		if (!Expression || ExpressionInput.OutputIndex != 0 || !(Expression->IsA<UMaterialExpressionSceneTexture>() || Expression->IsA<UMaterialExpressionUserSceneTexture>()))
		{
			continue;
		}

		FString InputNameString = Input.InputName.ToString();
		FString InputIDString;

		if (const UMaterialExpressionSceneTexture* SceneTextureExpression = Cast<UMaterialExpressionSceneTexture>(Expression))
		{
			InputIDString = StaticEnum<ESceneTextureId>()->GetNameStringByValue(static_cast<int>(SceneTextureExpression->SceneTextureId));
		}
		else
		{
			const UMaterialExpressionUserSceneTexture* UserSceneTextureExpression = Cast<UMaterialExpressionUserSceneTexture>(Expression);
			InputIDString = TEXT("PPIUser_") + UserSceneTextureExpression->UserSceneTexture.ToString();
		}

		// We've encountered a scene texture, allocate our info array
		if (!OutSceneTextureInfo.Num())
		{
			OutSceneTextureInfo.SetNumZeroed(Custom->Inputs.Num());
		}

		// Mark with -1 to indicate that it's a scene texture input, but might not be directly used in the source.
		OutSceneTextureInfo[InputIndex] = -1;

		int32 CodeOffset = 0;
		while (1)
		{
			TArray<FStringView> CompoundTokens;
			const TCHAR* CodeStart = ModifiedCode.IsEmpty() ? Code : *ModifiedCode;
			const TCHAR* CodeString = &CodeStart[CodeOffset];
			const TCHAR* FoundInputName = FindHlslIdentifierInCode(CodeString, *InputNameString, CompoundTokens);

			if (!FoundInputName)
			{
				break;
			}

			CodeOffset = FoundInputName - CodeStart;

			int32 OriginalCodeOffset = CodeOffset;
			if (CompoundTokens.Num() == 1)
			{
				// Check if this is using the "Fetch" function call shorthand syntax.  If so, replace it with the corresponding fetch function.
				if (CompoundTokens[0] == TEXT("Fetch") && *CodeString == '(')
				{
					FString ReplacementText = FString::Printf(TEXT("SceneTextureFetchFunc(Parameters, /*%s=*/ %s, "), *InputNameString, *InputIDString);

					if (ModifiedCode.IsEmpty())
					{
						ModifiedCode.Reserve(FCString::Strlen(Code) + ReplacementText.Len());
						ModifiedCode = Code;
					}

					// Add one character to amount removed, as we are overwriting the open parentheses as well
					ModifiedCode.RemoveAt(CodeOffset, CodeString - FoundInputName + 1, EAllowShrinking::No);
					ModifiedCode.InsertAt(CodeOffset, ReplacementText);

					CodeOffset += ReplacementText.Len();
				}
				else if (CompoundTokens[0] == TEXT("ID"))
				{
					// Replace "Input.ID" identifier with ID (including comment for readability if there are compile errors)
					FString ReplacementText = FString::Printf(TEXT("/*%s.ID=*/ %s"), *InputNameString, *InputIDString);

					if (ModifiedCode.IsEmpty())
					{
						ModifiedCode.Reserve(FCString::Strlen(Code) + ReplacementText.Len());
						ModifiedCode = Code;
					}

					ModifiedCode.RemoveAt(CodeOffset, CompoundTokens[0].GetData() + CompoundTokens[0].Len() - FoundInputName, EAllowShrinking::No);
					ModifiedCode.InsertAt(CodeOffset, ReplacementText);

					CodeOffset += ReplacementText.Len();
				}
			}

			// If we didn't insert and skip over replacement code, skip over the token that was found (CodeString will have
			// been set past the end of the token by the function "FindHlslIdentifierInCode").
			if (CodeOffset == OriginalCodeOffset)
			{
				CodeOffset = CodeString - CodeStart;

				// Scene Texture input pin symbol was directly used by the custom HLSL, mark it with a 1, as the input pin expression needs to be compiled in
				OutSceneTextureInfo[InputIndex] = 1;
			}
		}
	}

	return ModifiedCode;
}

bool IsDevelopmentFeatureEnabled(const FName& FeatureName, EShaderPlatform Platform, UMaterial* Material)
{
	if (FeatureName == NAME_SelectionColor)
	{
		// This is an editor-only feature (see FDefaultMaterialInstance::GetVectorValue).

		// Determine if we're sure the editor will never run using the target shader platform.
		// The list below may not be comprehensive enough, but it definitely includes platforms which won't use selection color for sure.
		const bool bEditorMayUseTargetShaderPlatform = IsPCPlatform(Platform);
		static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.CompileShadersForDevelopment"));
		const bool bCompileShadersForDevelopment = (CVar && CVar->GetValueOnAnyThread() != 0);

		return
			// Does the material explicitly forbid development features?
			Material->bAllowDevelopmentShaderCompile
			// Can the editor run using the current shader platform?
			&& bEditorMayUseTargetShaderPlatform
			// Are shader development features globally disabled?
			&& bCompileShadersForDevelopment;
	}

	return true;
}

}  // namespace UE::MaterialTranslatorUtils


#endif // WITH_EDITOR
