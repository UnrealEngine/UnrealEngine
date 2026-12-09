// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshEntityComponentPhysicsImpl_PackedMesh.h"

#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_PackedMesh.h"

FMeshEntityComponentImpl_PackedMesh* FMeshEntityComponentPhysicsImpl_PackedMesh::GetPackedMeshImpl() const
{
	return Owner->GetImplementationAs<FMeshEntityComponentImpl_PackedMesh>();
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::AddToPhysicsScene(const FTransform& /*InTransform*/)
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->AddToPhysicsScene();
	}
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::RemoveFromPhysicsScene()
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->RemoveFromPhysicsScene();
	}
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::SetTransform(const FTransform& /*InTransform*/)
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->UpdatePhysicsTransform();
	}
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::SetIsCollidable(bool /*bInCollidable*/)
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->OnCollisionSettingsChanged();
	}
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::SetIsQueryable(bool /*bInQueryable*/)
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->OnCollisionSettingsChanged();
	}
}

void FMeshEntityComponentPhysicsImpl_PackedMesh::SetCanAffectNavigation(bool /*bInCanAffectNavigation*/)
{
	if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl())
	{
		PackedMeshImpl->OnNavigationSettingsChanged();
	}
}

IPhysicsBodyInstanceOwner* FMeshEntityComponentPhysicsImpl_PackedMesh::ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = GetPackedMeshImpl();
	return PackedMeshImpl ? PackedMeshImpl->ResolvePhysicsBodyInstanceOwner(PhysicsObject) : nullptr;
}
