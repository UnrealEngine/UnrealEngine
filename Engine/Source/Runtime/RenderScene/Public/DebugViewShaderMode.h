// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * Debug view shader modes and the platform checks for them
 */

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "RenderSceneDefines.h"

#define UE_API RENDERSCENE_API

#define WITH_DEBUG_VIEW_MODES UE_ENABLE_DEBUG_DRAWING

enum EShaderPlatform : uint16;

/**
 * Enumeration for different Quad Overdraw visualization mode.
 */
enum EDebugViewShaderMode
{
	DVSM_None,						// No debug view.
	DVSM_ShaderComplexity,			// Default shader complexity viewmode
	DVSM_ShaderComplexityContainedQuadOverhead,	// Show shader complexity with quad overdraw scaling the PS instruction count.
	DVSM_ShaderComplexityBleedingQuadOverhead,	// Show shader complexity with quad overdraw bleeding the PS instruction count over the quad.
	DVSM_QuadComplexity,			// Show quad overdraw only.
	DVSM_PrimitiveDistanceAccuracy,	// Visualize the accuracy of the primitive distance computed for texture streaming.
	DVSM_MeshUVDensityAccuracy,		// Visualize the accuracy of the mesh UV densities computed for texture streaming.
	DVSM_MaterialTextureScaleAccuracy, // Visualize the accuracy of the material texture scales used for texture streaming.
	DVSM_OutputMaterialTextureScales,  // Outputs the material texture scales.
	DVSM_RequiredTextureResolution, // Visualize the accuracy of the streamed texture resolution.
	DVSM_LODColoration,				// Visualize primitive LOD .
	DVSM_VisualizeGPUSkinCache,		// Visualize various properties of Skin Cache.
	DVSM_LWCComplexity,				// Visualize usage of LWC functions in materials.
	DVSM_ShadowCasters,				// Visualize shadow casters
	DVSM_FarShadowCasters,			// Visualize far shadow casters
	DVSM_StreamingDeficit,			// Visualize asset streaming deficit (texture mips or mesh LODs)
	DVSM_SampledTextures,			// List the material and textures sampled at the pixel under the screen-center reticle
	DVSM_MAX
};

UE_API const TCHAR* DebugViewShaderModeToString(EDebugViewShaderMode InShaderMode);

#if WITH_DEBUG_VIEW_MODES
/** Returns true if debug view shaders are only ODSC compiled (in editor or cooked builds). Returns false if they are can also be compiled for editor only shader maps as well as ODSC. */
UE_API bool IsDebugViewShaderModeODSCOnly();
/** DEPRECATED 5.8 - Returns true if any debug view rendering is supported. Can be used as input for shader cooking. */
UE_DEPRECATED(5.8, "SupportDebugViewModes is deprecated, please use ForceEnableDebugViewSupport/ForceDisableDebugViewSupport instead.")
UE_API bool SupportDebugViewModes();
/** Returns true if a specific debug view supported for a platform. Can be used as input for shader cooking. */
UE_API bool SupportDebugViewShaderMode(EDebugViewShaderMode ShaderMode, EShaderPlatform Platform);
/** Returns true if we are forcing debug view support even for non editor or ODSC use cases. */
UE_API bool ForceEnableDebugViewSupport(EShaderPlatform Platform);
/** Returns true if we are force disabling debug view support even for editor use cases. */
UE_API bool ForceDisableDebugViewSupport(EShaderPlatform Platform);

#else
inline bool IsDebugViewShaderModeODSCOnly() { return false; }
/** DEPRECATED 5.8 - Returns true if any debug view rendering is supported. Can be used as input for shader cooking. */
UE_DEPRECATED(5.8, "SupportDebugViewModes is deprecated, please use ForceEnableDebugViewSupport/ForceDisableDebugViewSupport instead.")
inline bool SupportDebugViewModes() { return false; }
inline bool SupportDebugViewShaderMode(EDebugViewShaderMode ShaderMode, EShaderPlatform Platform) { return false; }
inline bool ForceEnableDebugViewSupport(EShaderPlatform Platform) { return false; }
inline bool ForceDisableDebugViewSupport(EShaderPlatform Platform) { return false; }
#endif

#undef UE_API
