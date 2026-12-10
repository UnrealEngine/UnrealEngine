// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mesh/MassEngineMeshFragments.h"

#include "InstancedStaticMeshSceneProxyDesc.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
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
	: StaticMeshSceneProxyDesc(MakeShared<FStaticMeshSceneProxyDesc>())
{
}

FMassRenderStaticMeshFragment::FMassRenderStaticMeshFragment(const TSharedRef<FStaticMeshSceneProxyDesc>& InStaticMeshSceneProxyDesc)
	: StaticMeshSceneProxyDesc(InStaticMeshSceneProxyDesc)
{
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

HTypeElementHandleHitProxy::HTypeElementHandleHitProxy(const FMassEntityManager& InEntityManager, const FMassEntityHandle InEntityHandle
	, const int32 InMaterialIndex, const int32 InSectionIndex)
	: HHitProxy(HPP_World)
	, SectionIndex(InSectionIndex)
	, MaterialIndex(InMaterialIndex)
	, EntityManager(InEntityManager.AsWeak())
	, EntityHandle(InEntityHandle)
{
}

FTypedElementHandle HTypeElementHandleHitProxy::GetElementHandle() const
{
	const TSharedPtr<const FMassEntityManager> PinnedEntityManager = EntityManager.Pin();
	if (!PinnedEntityManager.IsValid() || !PinnedEntityManager->IsEntityActive(EntityHandle))
	{
		return FTypedElementHandle();
	}

	const FMassTypeElementFragment* TypeElementFragment = PinnedEntityManager->GetFragmentDataPtr<FMassTypeElementFragment>(EntityHandle);
	return TypeElementFragment != nullptr ? TypeElementFragment->TypeElementHandle : FTypedElementHandle();
}

EMouseCursor::Type HTypeElementHandleHitProxy::GetMouseCursor()
{
	return EMouseCursor::Crosshairs;
}
#endif // WITH_EDITOR

//----------------------------------------------------------------------//
// FMassRenderISMFragment
//----------------------------------------------------------------------//
FMassRenderISMFragment::FMassRenderISMFragment()
	: InstancedStaticMeshSceneProxyDesc(MakeShared<FInstancedStaticMeshSceneProxyDesc>())
{
}

FMassRenderISMFragment::FMassRenderISMFragment(const TSharedRef<FInstancedStaticMeshSceneProxyDesc>& InInstancedStaticMeshSceneProxyDesc)
	: InstancedStaticMeshSceneProxyDesc(InInstancedStaticMeshSceneProxyDesc)
{
}

UStaticMesh* FMassRenderISMFragment::GetStaticMesh()
{
	return InstancedStaticMeshSceneProxyDesc ? InstancedStaticMeshSceneProxyDesc->StaticMesh : nullptr;
}

const UStaticMesh* FMassRenderISMFragment::GetStaticMesh() const
{
	return InstancedStaticMeshSceneProxyDesc ? InstancedStaticMeshSceneProxyDesc->StaticMesh : nullptr;
}