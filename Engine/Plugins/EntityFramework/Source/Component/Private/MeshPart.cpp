// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"
#include "HasCollisionInterface.h"
#include "HasDynamicsInterface.h"
#include "HasUEPhysicsProperties.h"
#include "HasOriginInterface.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentBaseImpl.h"
#include "SceneGraphNetAPI.h"
#include "Assets/MeshPartAssetUserData.h"
#include "Engine/StaticMesh.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "VerseDiagnostic.h"
#include "Misc/StringBuilder.h"
#include "TransformEntityComponent.h"
#include "SceneGraph.has_mesh_part_support.gen.ipp"
#include "SceneGraph.mesh_part.gen.ipp"

namespace verse
{
	MESH_PART_IMPL();

	void mesh_part::OnInitializedInternal(const FName InName)
	{
		// Store the name of the part on the owning component
		Name = InName;

		// Create physics associations from the userassetdata
		if (const UMeshPartAssetUserData* AssetUserData = GetAssetUserData())
		{
			for (const FMeshPartAssetAssociation& AssetAssociation : AssetUserData->MeshPartAssetAssociations)
			{
				if (AssetAssociation.Name == Name)
				{
					PhysicsAssociation = MakeUnique<FMeshPartPhysicsAssociation>(AssetAssociation.PhysicsBodyAssociations, AssetAssociation.PhysicsShapeAssociations);

					// A mesh part can follow at most one origin socket.
					OriginSocketName = AssetAssociation.OriginSocket;

					// N:1 material slots per part (for showable)
					HideMaterialSlotNames.Reset(AssetAssociation.MaterialAssociations.Num());
					for (const FMeshPartAssetMaterialAssociation& MaterialAssoc : AssetAssociation.MaterialAssociations)
					{
						HideMaterialSlotNames.Add(MaterialAssoc.MaterialSlotName);
					}

					break;
				}
			}
		}

		// Make the mesh part a replicated sub object of the owning entity
		mesh_component* MeshComponent = Owner;
		UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(MeshComponent, this);

		// Run initialization on all interface impls. Their Owner is set in Verse (InitializerSelf), so only check it here.
		auto EnsureImplOwner = [this](const UObject* Impl, const TNonNullPtr<mesh_part>& ImplOwner)
		{
			const mesh_part* ImplOwnerPtr = ImplOwner.IsInitialized() ? ImplOwner.Get() : nullptr;
			ensureMsgf(ImplOwnerPtr == this, TEXT("Mesh part impl %s has owner %s, expected %s"),
				*GetFullNameSafe(Impl), *GetFullNameSafe(ImplOwnerPtr), *GetFullNameSafe(this));
		};
		if (GetClass()->ImplementsInterface(verse::has_collision::StaticClass()))
		{
			EnsureImplOwner(HasCollisionImpl.Get().Get(), HasCollisionImpl->Owner.Get());
			HasCollisionImpl.Get()->OnInitializedInternal();
		}
		if (GetClass()->ImplementsInterface(verse::has_dynamics::StaticClass()))
		{
			EnsureImplOwner(HasDynamicsImpl.Get().Get(), HasDynamicsImpl->Owner.Get());
			HasDynamicsImpl.Get()->OnInitializedInternal();
		}
		if (GetClass()->ImplementsInterface(verse::has_ue_physics_properties::StaticClass()))
		{
			EnsureImplOwner(HasUEPhysicsPropertiesImpl.Get().Get(), HasUEPhysicsPropertiesImpl->Owner.Get());
			HasUEPhysicsPropertiesImpl.Get()->OnInitializedInternal();
		}
		if (GetClass()->ImplementsInterface(verse::has_origin::StaticClass()))
		{
			EnsureImplOwner(HasOriginImpl.Get().Get(), HasOriginImpl->Owner.Get());
		}
	}

	void mesh_part::OnBeginSimulationInternal()
	{
		if (GetClass()->ImplementsInterface(verse::has_collision::StaticClass()))
		{
			HasCollisionImpl.Get()->OnBeginSimulationInternal();
		}
		if (GetClass()->ImplementsInterface(verse::has_dynamics::StaticClass()))
		{
			HasDynamicsImpl.Get()->OnBeginSimulationInternal();
		}
		if (GetClass()->ImplementsInterface(verse::has_ue_physics_properties::StaticClass()))
		{
			HasUEPhysicsPropertiesImpl.Get()->OnBeginSimulationInternal();
		}
	}
	
	void mesh_part::OnEndSimulationInternal()
	{
		if (GetClass()->ImplementsInterface(verse::has_collision::StaticClass()))
		{
			HasCollisionImpl.Get()->OnEndSimulationInternal();
		}
	}

	bool mesh_part::IsSupportedForNetworking() const
	{
		return true;
	}

	const UMeshPartAssetUserData* mesh_part::GetAssetUserData() const
	{
		if (UObject* AssetObject = Owner->GetUEAsset())
		{
			if (IInterface_AssetUserData* AssetUserDataInterface = Cast<IInterface_AssetUserData>(AssetObject))
			{
				if (UMeshPartAssetUserData* UserData = Cast<UMeshPartAssetUserData>(AssetUserDataInterface->GetAssetUserDataOfClass(UMeshPartAssetUserData::StaticClass())))
				{
					return UserData;
				}
			}
		}

		return nullptr;
	}

	void mesh_part::GetMeshPartTransform(FVTransform& Result) const
	{
		// Because only single-body is supported for now, any mesh_part's origin would just be the entity's origin
		if (const TVal<TNonNullPtr<entity>> Entity = Owner->Entity)
		{
			if (const transform_component* TransformComponent = Entity->GetComponentByType<transform_component>())
			{
				Result = TransformComponent->GetGlobalTransform();
				return;
			}
		}

		Result = FVTransform{};
	}

	void mesh_part::ApplyShow(bool bNewShown)
	{
		const bool bHidden = !bNewShown;
		for (const FName& SlotName : HideMaterialSlotNames)
		{
			// TEMP DISABLE TO UNBLOCK MERGING
			#if 0
			IPrimitiveComponent* Prim = Owner->GetPrimitiveComponentInterface();
			if (FMeshEntityComponentBaseImpl* Impl = Prim ? Cast<FMeshEntityComponentBaseImpl>(Prim->GetUObject()) : nullptr)
			{
				Impl->SetMaterialSlotHidden(SlotName, bHidden);
			}
			#endif
		}
	}

	TNonNullPtr<diagnostic> mesh_part::GetDiagnostic() const
	{
		TStringBuilder<2048> Builder;
		Builder << GetFullNameSafe(this) << "\n";

		// print debug info for physics associations
		Builder << "Associations: \n";
		if (const FMeshPartPhysicsAssociation* Association = PhysicsAssociation.Get())
		{
			int32 NumBodies = Association->PerBodyData.Num();
			int32 NumShapes = 0;
			for (int32 I = 0; I < NumBodies; ++I)
			{
				NumShapes += Association->PerBodyData[I].ShapeIndices.Num();
			}
			Builder << "-> Physics: [ " << NumBodies << " Bodies, " << NumShapes << " Shapes ]\n";
		}

		//
		// todo: debug info for other association types
		//

		// print debug info showing which interfaces exist on this mesh part
		Builder << "Interfaces: \n";
		if (GetClass()->ImplementsInterface(verse::has_collision::StaticClass()))
		{
			Builder << "-> has_collision\n";
		}

		if (GetClass()->ImplementsInterface(verse::has_dynamics::StaticClass()))
		{
			Builder << "-> has_dynamics\n";
		}

		if (GetClass()->ImplementsInterface(verse::has_ue_physics_properties::StaticClass()))
		{
			Builder << "-> has_ue_physics_properties\n";
		}

		if (GetClass()->ImplementsInterface(verse::has_origin::StaticClass()))
		{
			Builder << "-> has_origin\n";
		}

		return diagnostic::New(FStringToVerseString(Builder.ToString()));
	}
}
