// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#include "AutoRTFM.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_PackedMesh.h"
#include "MeshEntityComponentPhysicsImpl_PackedMesh.h"
#include "PackedMesh.h"
#include "PackedMeshBatchRenderState.h"
#include "PackedMeshReflection.h"
#include "PackedMeshRetiredRenderStates.h"
#include "VersePackedMesh.h"

#if WITH_EDITORONLY_DATA
#include "MetaData/MeshMaterialSlots.h"

/**
 * The slot reader of UPackedMesh, registered under the key of its implementation factory: the material slots are the packed mesh's unique
 * materials, as FMeshEntityComponentImpl_PackedMesh reads them (GetNumMaterials, GetMaterialSlotIndex).
 */
static UE::SceneGraph::MeshMaterialSlots::FSlotReader MakePackedMeshSlotReader()
{
	UE::SceneGraph::MeshMaterialSlots::FSlotReader SlotReader;
	SlotReader.GetNumSlots = [](const UObject& Asset) -> int32
	{
		const UPackedMesh* PackedMesh = Cast<UPackedMesh>(&Asset);
		return PackedMesh != nullptr ? PackedMesh->UniqueMaterials.Num() : 0;
	};
	SlotReader.GetSlotIndex = [](const UObject& Asset, FName SlotName) -> int32
	{
		const UPackedMesh* PackedMesh = Cast<UPackedMesh>(&Asset);
		return PackedMesh != nullptr ? PackedMesh->GetUniqueMaterialSlotIndex(SlotName) : INDEX_NONE;
	};
	SlotReader.GetSlotMaterial = [](const UObject& Asset, int32 SlotIndex) -> UMaterialInterface*
	{
		const UPackedMesh* PackedMesh = Cast<UPackedMesh>(&Asset);
		return PackedMesh != nullptr && PackedMesh->UniqueMaterials.IsValidIndex(SlotIndex) ? PackedMesh->UniqueMaterials[SlotIndex].Get() : nullptr;
	};
	return SlotReader;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_VERSE_COMPILER
#include "ISolarisModule.h"
#endif

class FPackedMeshModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	FName PackedMeshImplKey;
	FComponentInterfaceImplementerHandle PrimitiveComponentImplementer;
	FComponentInterfaceImplementerHandle StaticMeshComponentImplementer;
#if WITH_VERSE_COMPILER
	TUniquePtr<Verse::AssetReflection::FRegistrar> AssetReflectionRegistrar;
#endif
};

void FPackedMeshModule::StartupModule()
{
	PackedMeshImplKey = UPackedMesh::StaticClass()->GetFName();
	verse::mesh_component::RegisterDefaultImplementation(PackedMeshImplKey, [](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
	{
		return MakeUnique<FMeshEntityComponentImpl_PackedMesh>(Owner);
	});
	verse::mesh_component::RegisterDefaultPhysicsImplementation(PackedMeshImplKey, [](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentPhysicsImpl>
	{
		return MakeUnique<FMeshEntityComponentPhysicsImpl_PackedMesh>(Owner);
	});
#if WITH_EDITORONLY_DATA
	UE::SceneGraph::MeshMaterialSlots::RegisterSlotReader(PackedMeshImplKey, MakePackedMeshSlotReader());
#endif // WITH_EDITORONLY_DATA

	// The batch render states are the component's primitives; Component resolves the single-primitive implementations.
	UClass* MeshComponentClass = verse::mesh_component::StaticClass();
	PrimitiveComponentImplementer = IPrimitiveComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IPrimitiveComponent*>
	{
		TArray<IPrimitiveComponent*> Interfaces;
		verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
		if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl_PackedMesh>() : nullptr)
		{
			for (const TUniquePtr<FPackedMeshBatchRenderState>& RenderState : PackedMeshImpl->GetRenderStates())
			{
				Interfaces.Add(&RenderState->AsPrimitive());
			}
		}
		return Interfaces;
	}});
	StaticMeshComponentImplementer = IStaticMeshComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IStaticMeshComponent*>
	{
		TArray<IStaticMeshComponent*> Interfaces;
		verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
		if (FMeshEntityComponentImpl_PackedMesh* PackedMeshImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl_PackedMesh>() : nullptr)
		{
			for (const TUniquePtr<FPackedMeshBatchRenderState>& RenderState : PackedMeshImpl->GetRenderStates())
			{
				Interfaces.Add(RenderState.Get());
			}
		}
		return Interfaces;
	}});

#if WITH_VERSE_COMPILER
	// Registered here rather than in the editor module: a server target builds its Verse digest without any editor module
	// loaded, and would otherwise emit the epic_internal packed_mesh type for a packed mesh instead of its mesh_component subclass.
	AutoRTFM::Open([this]()
	{
		AssetReflectionRegistrar = MakeUnique<Verse::AssetReflection::FRegistrar>();
		AssetReflectionRegistrar->RegisterInstancedAssets(
		{
			MakeShared<verse::MeshReflection::PackedMeshInstancedReflection>(verse::packed_mesh::StaticClass()->GetName()),
		});
	});
#endif
}

void FPackedMeshModule::ShutdownModule()
{
#if WITH_VERSE_COMPILER
	AutoRTFM::Open([this]()
	{
		if (AssetReflectionRegistrar.IsValid())
		{
			AssetReflectionRegistrar->Unregister();
			AssetReflectionRegistrar.Reset();
		}
	});
#endif

	IPrimitiveComponent::RemoveImplementer(PrimitiveComponentImplementer);
	IStaticMeshComponent::RemoveImplementer(StaticMeshComponentImplementer);

	// Also unregisters the per-frame release, which calls into this module, and keeps a component that uninitializes later
	// from registering it again.
	UE::SceneGraph::PackedMesh::ShutdownRetiredBatchRenderStates();
	UE::SceneGraph::PackedMesh::ShutdownRetiredBodyInstanceOwners();

#if WITH_EDITORONLY_DATA
	UE::SceneGraph::MeshMaterialSlots::UnregisterSlotReader(PackedMeshImplKey);
#endif // WITH_EDITORONLY_DATA
	verse::mesh_component::UnregisterDefaultPhysicsImplementation(PackedMeshImplKey);
	verse::mesh_component::UnregisterDefaultImplementation(PackedMeshImplKey);
}

IMPLEMENT_MODULE(FPackedMeshModule, PackedMesh)
