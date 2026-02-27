// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassEngineMeshFragments.h"

#include "InstancedStaticMeshSceneProxyDesc.h"
#include "MassEntityFragments.h"
#include "StaticMeshSceneProxyDesc.h"

struct FTransformFragment;

//----------------------------------------------------------------------//
// FMassStaticMeshFragment
//----------------------------------------------------------------------//
FMassStaticMeshFragment::FMassStaticMeshFragment(TNotNull<const UStaticMesh*> InMesh)
	: Mesh(InMesh)
{
}

FMassRenderStaticMeshFragment::FMassRenderStaticMeshFragment()
	: StaticMeshSceneProxyDesc(new FStaticMeshSceneProxyDesc())
	, bOwnProxyDesc(true)
{
}

FMassRenderStaticMeshFragment::FMassRenderStaticMeshFragment(TNotNull<FStaticMeshSceneProxyDesc*> InStaticMeshSceneProxyDesc)
	: StaticMeshSceneProxyDesc(InStaticMeshSceneProxyDesc)
	, bOwnProxyDesc(false)
{
}

FMassRenderStaticMeshFragment::~FMassRenderStaticMeshFragment()
{
	if (bOwnProxyDesc)
	{
		delete StaticMeshSceneProxyDesc;
	}
}

FMassRenderStaticMeshFragment::FMassRenderStaticMeshFragment(FMassRenderStaticMeshFragment&& Other)
	: FMassFragment(MoveTemp(Other))
	, StaticMeshSceneProxyDesc(Other.StaticMeshSceneProxyDesc)
	, bOwnProxyDesc(Other.bOwnProxyDesc)
{
	Other.bOwnProxyDesc = false;
	Other.StaticMeshSceneProxyDesc = nullptr;
}

UStaticMesh* FMassRenderStaticMeshFragment::GetStaticMesh()
{
	return StaticMeshSceneProxyDesc ? StaticMeshSceneProxyDesc->StaticMesh : nullptr;
}

const UStaticMesh* FMassRenderStaticMeshFragment::GetStaticMesh() const
{
	return StaticMeshSceneProxyDesc ? StaticMeshSceneProxyDesc->StaticMesh : nullptr;
}

#if WITH_EDITOR
//----------------------------------------------------------------------//
// HTypeElementHandleHitProxy
//----------------------------------------------------------------------//
IMPLEMENT_HIT_PROXY(HTypeElementHandleHitProxy, HHitProxy);

EMouseCursor::Type HTypeElementHandleHitProxy::GetMouseCursor()
{
	return EMouseCursor::Crosshairs;
}
#endif // WITH_EDITOR

//----------------------------------------------------------------------//
// FMassRenderISMFragment
//----------------------------------------------------------------------//
FMassRenderISMFragment::FMassRenderISMFragment()
	: InstancedStaticMeshSceneProxyDesc(new FInstancedStaticMeshSceneProxyDesc())
	, bOwnProxyDesc(true)
{
}

FMassRenderISMFragment::FMassRenderISMFragment(TNotNull<FInstancedStaticMeshSceneProxyDesc*> InInstancedStaticMeshSceneProxyDesc)
	: InstancedStaticMeshSceneProxyDesc(InInstancedStaticMeshSceneProxyDesc)
	, bOwnProxyDesc(false)
{
}

FMassRenderISMFragment::~FMassRenderISMFragment()
{
	if (bOwnProxyDesc)
	{
		delete InstancedStaticMeshSceneProxyDesc;
	}
}

FMassRenderISMFragment::FMassRenderISMFragment(FMassRenderISMFragment&& Other)
: FMassFragment(MoveTemp(Other))
#if WITH_EDITORONLY_DATA
, PerInstanceHitProxy(MoveTemp(Other.PerInstanceHitProxy))
#endif // WITH_EDITORONLY_DATA
, PerInstanceSMData(MoveTemp(Other.PerInstanceSMData))
, PerInstanceSMCustomData(MoveTemp(Other.PerInstanceSMCustomData))
, AdditionalRandomSeeds(MoveTemp(Other.AdditionalRandomSeeds))
, InstancedStaticMeshSceneProxyDesc(Other.InstancedStaticMeshSceneProxyDesc)
, InstancingRandomSeed(Other.InstancingRandomSeed)
, bOwnProxyDesc(Other.bOwnProxyDesc)
{
	Other.bOwnProxyDesc = false;
	Other.InstancedStaticMeshSceneProxyDesc = nullptr;
}

UStaticMesh* FMassRenderISMFragment::GetStaticMesh()
{
	return InstancedStaticMeshSceneProxyDesc ? InstancedStaticMeshSceneProxyDesc->StaticMesh : nullptr;
}

const UStaticMesh* FMassRenderISMFragment::GetStaticMesh() const
{
	return InstancedStaticMeshSceneProxyDesc ? InstancedStaticMeshSceneProxyDesc->StaticMesh : nullptr;
}