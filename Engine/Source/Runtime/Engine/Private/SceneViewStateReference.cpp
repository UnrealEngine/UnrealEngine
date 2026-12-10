// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneViewStateReference.h"
#include "EngineModule.h"
#include "RendererInterface.h"
#include "Engine/World.h"
#include "SceneManagement.h"

FSceneViewStateReference::FSceneViewStateReference(FSceneViewStateReference&& Other)
	: Reference(Other.Reference)
	, CachedWorld_DontAccess(MoveTemp(Other.CachedWorld_DontAccess))
	, ShareOriginViewKey(Other.ShareOriginViewKey)
{
	Other.Reference = nullptr;
	Other.CachedWorld_DontAccess.Reset();
	Other.ShareOriginViewKey = 0;
}

FSceneViewStateReference::~FSceneViewStateReference()
{
	Destroy();
}

void FSceneViewStateReference::SetWorld(UWorld* InWorld, FSceneViewStateReference* ShareOrigin)
{
	GetForWorld(InWorld, ShareOrigin);
}

FSceneViewStateInterface* FSceneViewStateReference::GetForWorld(UWorld* InWorld, FSceneViewStateReference* ShareOrigin)
{
	FSceneViewStateInterface* OriginState = nullptr;
	if (ShareOrigin)
	{
		checkf(ShareOrigin != this && ShareOrigin->ShareOriginViewKey == 0, TEXT("FSceneViewStateReference: ShareOrigin references cannot nest."));
		OriginState = ShareOrigin->GetForWorld(InWorld);
	}

	// Dropping the origin on one call site would rebuild this state every time the call sites alternate.
	ensureMsgf(ShareOrigin || ShareOriginViewKey == 0, TEXT("FSceneViewStateReference: a reference allocated with a ShareOrigin was fetched without one. Pass the same ShareOrigin on every call."));

	// View keys come from a process-wide counter and are never reused, so a key mismatch reliably means the origin was re-created.
	const uint32 OriginViewKey = OriginState ? OriginState->GetViewKey() : 0;

	if (Reference && (!CachedWorld_DontAccess.HasSameIndexAndSerialNumber(TWeakObjectPtr<const UWorld>(InWorld)) || OriginViewKey != ShareOriginViewKey))
	{
		Destroy();
	}

	if (!Reference)
	{
		const EShaderPlatform ShaderPlatform = InWorld ? InWorld->GetShaderPlatform() : GMaxRHIShaderPlatform;

		Reference = GetRendererModule().AllocateViewState(ShaderPlatform, OriginState);
		CachedWorld_DontAccess = InWorld;
		ShareOriginViewKey = OriginViewKey;
	}

	return Reference;
}

void FSceneViewStateReference::Allocate(ERHIFeatureLevel::Type FeatureLevel)
{
	checkNoEntry();
}

void FSceneViewStateReference::ShareOrigin(FSceneViewStateReference* Target)
{
	checkNoEntry();
}

void FSceneViewStateReference::Destroy()
{
	if (Reference)
	{
		Reference->Destroy();
		Reference = nullptr;
	}
	CachedWorld_DontAccess.Reset();
	ShareOriginViewKey = 0;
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
