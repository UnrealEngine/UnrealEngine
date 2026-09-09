// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneViewStateReference.h"
#include "EngineModule.h"
#include "RendererInterface.h"
#include "SceneManagement.h"

FSceneViewStateReference::~FSceneViewStateReference()
{
	checkf(ShareOriginRefCount == 0, TEXT("FSceneViewStateReference:  ShareOrigin view states must be destroyed before their target."));

	if (ShareOriginTarget)
	{
		ShareOriginTarget->ShareOriginRefCount--;
		ShareOriginTarget = nullptr;
	}

	Destroy();
}

void FSceneViewStateReference::AllocateInternal(EShaderPlatform InShaderPlatform)
{
	FSceneViewStateInterface* ShareOriginInterface = nullptr;
	if (ShareOriginTarget)
	{
		check(ShareOriginTarget->Reference);
		ShareOriginInterface = ShareOriginTarget->Reference;
	}

	Reference = GetRendererModule().AllocateViewState(InShaderPlatform, ShareOriginInterface);
}

void FSceneViewStateReference::Allocate(EShaderPlatform InShaderPlatform)
{
	check(!Reference);

	AllocateInternal(InShaderPlatform);
}

void FSceneViewStateReference::Allocate(ERHIFeatureLevel::Type FeatureLevel)
{
	Allocate(GetFeatureLevelShaderPlatform(FeatureLevel));
}

void FSceneViewStateReference::ShareOrigin(FSceneViewStateReference* Target)
{
	checkf(ShareOriginTarget == nullptr, TEXT("FSceneViewStateReference:  Cannot call ShareOrigin twice."));
	checkf(ShareOriginRefCount == 0 && Target->ShareOriginTarget == nullptr, TEXT("FSceneViewStateReference:  ShareOrigin references cannot nest."));
	checkf(Reference == nullptr, TEXT("FSceneViewStateReference:  Must call ShareOrigin before calling Allocate."));

	ShareOriginTarget = Target;
	Target->ShareOriginRefCount++;
}

void FSceneViewStateReference::Destroy()
{
	if (Reference)
	{
		Reference->Destroy();
		Reference = nullptr;
	}
}
