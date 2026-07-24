// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneInterface.h"
#include "RenderGraphBuilder.h"
#include "SceneTypes.h"
#include "SceneUtils.h"
#include "DataDrivenShaderPlatformInfo.h"

static thread_local FSceneInterface::IPrimitiveTransformUpdater* PrimitiveTransformUpdaterInstanceTLS = nullptr;

FSceneInterface::IPrimitiveTransformUpdater* FSceneInterface::IPrimitiveTransformUpdater::SetInstanceTLS(IPrimitiveTransformUpdater* Instance)
{
	IPrimitiveTransformUpdater* PreviousInstance = PrimitiveTransformUpdaterInstanceTLS;
	PrimitiveTransformUpdaterInstanceTLS = Instance;
	return PreviousInstance;
}

FSceneInterface::IPrimitiveTransformUpdater* FSceneInterface::IPrimitiveTransformUpdater::GetInstanceTLS()
{
	return PrimitiveTransformUpdaterInstanceTLS;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FSceneInterface::FSceneInterface(ERHIFeatureLevel::Type InFeatureLevel)
	: FeatureLevel(InFeatureLevel)
	, ShaderPlatform(GShaderPlatformForFeatureLevel[InFeatureLevel])
{
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FSceneInterface::FSceneInterface(EShaderPlatform InShaderPlatform)
	: FeatureLevel(GetMaxSupportedFeatureLevel(InShaderPlatform))
	, ShaderPlatform(InShaderPlatform)
{
}

void FSceneInterface::UpdateAllPrimitiveSceneInfos(FRHICommandListImmediate& RHICmdList)
{
	FRDGBuilder GraphBuilder(RHICmdList, FRDGEventName(TEXT("UpdateAllPrimitiveSceneInfos")));
	UpdateAllPrimitiveSceneInfos(GraphBuilder);
	GraphBuilder.Execute();
}


EShadingPath FSceneInterface::GetShadingPath(ERHIFeatureLevel::Type InFeatureLevel)
{
	return GetFeatureLevelShadingPath(InFeatureLevel);
}

void FSceneInterface::InitializeScenePrimitiveDataEngineImpl(const FScenePrimitiveDataEngine* InScenePrimitiveDataEngineImpl)
{
	check(ScenePrimitiveDataEngineImpl == nullptr);
	check(InScenePrimitiveDataEngineImpl != nullptr);
	ScenePrimitiveDataEngineImpl = InScenePrimitiveDataEngineImpl;
}