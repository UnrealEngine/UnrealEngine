// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugViewShaderMode.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RenderUtils.h"
#include "ShaderPlatformCachedIniValue.h"

const TCHAR* DebugViewShaderModeToString(EDebugViewShaderMode InShaderMode)
{
	switch (InShaderMode)
	{
	case DVSM_None:
		return TEXT("DVSM_None");
	case DVSM_ShaderComplexity:
		return TEXT("DVSM_ShaderComplexity");
	case DVSM_ShaderComplexityContainedQuadOverhead:
		return TEXT("DVSM_ShaderComplexityContainedQuadOverhead");
	case DVSM_ShaderComplexityBleedingQuadOverhead:
		return TEXT("DVSM_ShaderComplexityBleedingQuadOverhead");
	case DVSM_QuadComplexity:
		return TEXT("DVSM_QuadComplexity");
	case DVSM_PrimitiveDistanceAccuracy:
		return TEXT("DVSM_PrimitiveDistanceAccuracy");
	case DVSM_MeshUVDensityAccuracy:
		return TEXT("DVSM_MeshUVDensityAccuracy");
	case DVSM_MaterialTextureScaleAccuracy:
		return TEXT("DVSM_MaterialTextureScaleAccuracy");
	case DVSM_OutputMaterialTextureScales:
		return TEXT("DVSM_OutputMaterialTextureScales");
	case DVSM_RequiredTextureResolution:
		return TEXT("DVSM_RequiredTextureResolution");
	case DVSM_LODColoration:
		return TEXT("DVSM_LODColoration");
	case DVSM_VisualizeGPUSkinCache:
		return TEXT("DVSM_VisualizeGPUSkinCache");
	case DVSM_LWCComplexity:
		return TEXT("DVSM_LWCComplexity");
	case DVSM_ShadowCasters:
		return TEXT("DVSM_ShadowCasters");
	case DVSM_FarShadowCasters:
		return TEXT("DVSM_FarShadowCasters");
	case DVSM_StreamingDeficit:
		return TEXT("DVSM_StreamingDeficit");
	case DVSM_SampledTextures:
		return TEXT("DVSM_SampledTextures");
	default:
		return TEXT("DVSM_None");
	}
}

#if WITH_DEBUG_VIEW_MODES

bool IsDebugViewShaderModeODSCOnly()
{
	// If we return true here then the debug mode shaders would _only_ compile through ODSC.
	// This would save on always compiling the debug shader types for any loaded materials in render commandlets (where ODSC is off).
	// BUT the DVSM_OutputMaterialTextureScales mode _is_ used in commandlets to build texture streaming data, so we can't take advantage of this (yet).
	return false;
}

// UE_DEPRECATED(5.8, "SupportDebugViewModes is deprecated, please use ForceEnableDebugViewSupport/ForceDisableDebugViewSupport instead.")
bool SupportDebugViewModes()
{
	// Allow command line disable of debug view modes.
	// This is intended only for a very specific commandlet case where we can demand debug view shaders through ODSC even when they are not actually needed.
	// Setting this command line avoids _any_ potential overhead from debug shader compilation.
	static const bool bForceDisableDebugViewModes = FParse::Param(FCommandLine::Get(), TEXT("forceDisableDebugViewModes"));
	return !bForceDisableDebugViewModes;
}


/** Returns true if we are forcing debug view support even for non editor or ODSC use cases. */
bool ForceEnableDebugViewSupport(EShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<int32> CVar(TEXT("r.ForceDebugViewModes"));
	return CVar.Get(Platform) == 1;
}

/** Returns true if we are force disabling debug view support even for editor use cases. */
bool ForceDisableDebugViewSupport(EShaderPlatform Platform)
{
	// Allow command line disable of debug view modes.
	// This is intended only for a very specific commandlet case where we can demand debug view shaders through ODSC even when they are not actually needed.
	// Setting this command line avoids _any_ potential overhead from debug shader compilation.
	static const bool bForceDisableDebugViewModes = FParse::Param(FCommandLine::Get(), TEXT("forceDisableDebugViewModes"));
	return bForceDisableDebugViewModes;
}

bool SupportDebugViewShaderMode(EDebugViewShaderMode ShaderMode, EShaderPlatform Platform)
{
	if (ForceDisableDebugViewSupport(Platform))
	{
		return false;
	}

	// Quad modes don't compile/work on Metal < SM6 or Playstation.
	const bool bSupportQuadComplexityModes =
		!FDataDrivenShaderPlatformInfo::GetIsLanguageSony(Platform) &&
		(!FDataDrivenShaderPlatformInfo::GetIsLanguageMetal(Platform) || IsMetalSM6Platform(Platform)) &&
		FDataDrivenShaderPlatformInfo::GetSupportsTextureAtomics(Platform);

	switch (ShaderMode)
	{
	case DVSM_LODColoration:
	case DVSM_VisualizeGPUSkinCache:
	case DVSM_FarShadowCasters:
	case DVSM_StreamingDeficit:
		return true;

	case DVSM_SampledTextures:
		// Does not require editor data so works in client.
		// The sampled textures UAV write path lives in the desktop base pass only so not available on mobile.
		return !IsMobilePlatform(Platform);

	case DVSM_ShadowCasters:
		return DoesPlatformSupportVirtualShadowMaps(Platform);

	case DVSM_QuadComplexity:
		return bSupportQuadComplexityModes;

#if WITH_EDITORONLY_DATA
	// All shader complexity modes requires editor data.
	case DVSM_ShaderComplexity:
	case DVSM_LWCComplexity:
		return true;
	case DVSM_ShaderComplexityContainedQuadOverhead:
	case DVSM_ShaderComplexityBleedingQuadOverhead:
		return bSupportQuadComplexityModes;

	// All texture streaming modes require editor data and are not supported on mobile.
	case DVSM_PrimitiveDistanceAccuracy:
	case DVSM_MeshUVDensityAccuracy:
	case DVSM_MaterialTextureScaleAccuracy:
	case DVSM_RequiredTextureResolution:
	case DVSM_OutputMaterialTextureScales:
		return !IsMobilePlatform(Platform);
#endif

	default:
		return false;
	}
}

#endif // WITH_DEBUG_VIEW_MODES
