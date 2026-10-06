// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneViewStateReference.h"
#include "EngineModule.h"
#include "RendererInterface.h"
#include "Engine/World.h"
#include "SceneManagement.h"

FSceneViewStateReference::FSceneViewStateReference(FSceneViewStateReference&& Other)
	: Reference(Other.Reference)
	, CachedWorld_DontAccess(Other.CachedWorld_DontAccess)
	, ShareOriginTarget(Other.ShareOriginTarget)
	, ShareOriginRefCount(Other.ShareOriginRefCount)
{
	Other.Reference = nullptr;
	Other.CachedWorld_DontAccess = nullptr;
	Other.ShareOriginTarget = nullptr;
	Other.ShareOriginRefCount = 0;
}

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

void FSceneViewStateReference::AllocateInternal(UWorld* InWorld)
{
	check(CachedWorld_DontAccess == nullptr && Reference == nullptr);

	const EShaderPlatform ShaderPlatform = InWorld ? InWorld->GetShaderPlatform() : GMaxRHIShaderPlatform;

	FSceneViewStateInterface* ShareOriginInterface = nullptr;
	if (ShareOriginTarget)
	{
		ShareOriginInterface = ShareOriginTarget->GetForWorld(InWorld);
		check(ShareOriginInterface);
	}

	Reference = GetRendererModule().AllocateViewState(ShaderPlatform, ShareOriginInterface);
	CachedWorld_DontAccess = InWorld;
}

void FSceneViewStateReference::SetWorld(UWorld* InWorld)
{
	if (Reference && InWorld != CachedWorld_DontAccess)
	{
		Destroy();
	}

	if (!Reference)
	{
		AllocateInternal(InWorld);
	}
}

FSceneViewStateInterface* FSceneViewStateReference::GetForWorld(UWorld* InWorld)
{
	if (Reference && InWorld != CachedWorld_DontAccess)
	{
		Destroy();
	}

	if (!Reference)
	{
		AllocateInternal(InWorld);
	}

	return Reference;
}

void FSceneViewStateReference::Allocate(ERHIFeatureLevel::Type FeatureLevel)
{
	checkNoEntry();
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
	CachedWorld_DontAccess = nullptr;
}

void FSceneViewStateReference::AddReferencedObjects(FReferenceCollector& Collector)
{
	if (Reference)
	{
		Reference->AddReferencedObjects(Collector);
	}
}

void FSceneViewStateReference::ClearObjectReferences(FStringView PackagePrefix)
{
	if (Reference)
	{
		Reference->ClearMIDPool(PackagePrefix);
	}
}

void FSceneViewStateReference::ResetViewState_Debug()
{
	if (Reference)
	{
		Reference->ResetViewState();
	}
}
