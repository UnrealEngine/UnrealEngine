// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GBufferAccess.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShaderCore.h"
#include "ShaderPlatformCaps.h"

FGBufferAccessParameters GetGBufferAccessParameters(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FSceneTextures& SceneTextures, EGBufferAccess Access)
{
	FGBufferAccessParameters Parameters;
	Parameters.Access = Access;
	Parameters.SceneTextures = SceneTextures.GetSceneTextureShaderParameters(View.GetFeatureLevel());
	Parameters.Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);

	// Substrate, blendable included, doesn't bind GBufferA as a normal texture; its passes read the GBuffer through GBufferAccess.ush.
	if (Access == EGBufferAccess::Sampled && SceneTextures.Config.ShadingPath != EShadingPath::Mobile && !Substrate::IsSubstrateEnabled())
	{
		Parameters.GBufferA = GetIfProduced(SceneTextures.GBufferA);
	}

	return Parameters;
}

void ModifyGBufferAccessCompilationEnvironment(EShaderPlatform Platform, FShaderCompilerEnvironment& OutEnvironment)
{
	const FShaderPlatformCaps Caps = GetShaderPlatformCaps(Platform);
	if (Caps.bMobileRenderer && Caps.bMobileDeferredShading)
	{
		// Same value as the mobile base pass (MobileBasePassRendering.cpp): without custom data the mobile GBuffer has no shading model id.
		OutEnvironment.SetDefine(TEXT("ENABLE_SHADINGMODEL_SUPPORT_MOBILE_DEFERRED"), Caps.bMobileGBufferCustomData ? 1 : 0);
	}
}
