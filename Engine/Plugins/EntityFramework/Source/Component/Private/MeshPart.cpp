// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "SceneGraph.mesh_part_collision_element.gen.ipp"

namespace verse
{
	MESH_PART_IMPL();

	void mesh_part::OnInitializedInternal(TObjectPtr<mesh_component> InOwner, const FName InName)
	{
		// Store the mesh_component that owns this part
		Owner = InOwner;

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

					// 1:1 socket per part (for has_origin). Stored here so has_origin_impl can resolve it without re-reading asset data.
					if (AssetAssociation.SocketAssociations.Num() > 0)
					{
						OriginSocketName = AssetAssociation.SocketAssociations[0].SocketName;
					}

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

		if (Owner)
		{
			// Build the association from the mesh's mesh_part user data

			// Make the mesh part a replicated sub object of the owning entity
			UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(Owner, this);
		}

		// Run initialization on all interface impls
		if (GetClass()->ImplementsInterface(verse::has_collision::StaticClass()))
		{
			HasCollisionImpl.Get()->OnInitializedInternal(this);
		}
		if (GetClass()->ImplementsInterface(verse::has_dynamics::StaticClass()))
		{
			HasDynamicsImpl.Get()->OnInitializedInternal(this);
		}
		if (GetClass()->ImplementsInterface(verse::has_ue_physics_properties::StaticClass()))
		{
			HasUEPhysicsPropertiesImpl.Get()->OnInitializedInternal(this);
		}
		if (GetClass()->ImplementsInterface(verse::has_origin::StaticClass()))
		{
			HasOriginImpl.Get()->OnInitializedInternal(this);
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

	TObjectPtr<mesh_component> mesh_part::GetOwner()
	{
		return Owner;
	}

	const TObjectPtr<mesh_component> mesh_part::GetOwner() const
	{
		return Owner;
	}

	const UMeshPartAssetUserData* mesh_part::GetAssetUserData() const
	{
		if (Owner)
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
		}

		return nullptr;
	}

	void mesh_part::GetMeshPartTransform(FVTransform& Result) const
	{
		// Because only single-body is supported for now, any mesh_part's origin would just be the entity's origin
		if (Owner)
		{
			if (const TVal<TNonNullPtr<entity>> Entity = Owner->Entity)
			{
				if (const transform_component* TransformComponent = Entity->GetComponentByType<transform_component>())
				{
					Result = TransformComponent->GetGlobalTransform();
					return;
				}
			}
		}

		Result = FVTransform{};
	}

	void mesh_part::ApplyShow(bool bNewShown)
	{
		const bool bHidden = !bNewShown;
		for (const FName& SlotName : HideMaterialSlotNames)
		{
			if (mesh_component* MeshComp = GetOwner())
			{
				// TEMP DISABLE TO UNBLOCK MERGING
				#if 0 
				IPrimitiveComponent* Prim = MeshComp->GetPrimitiveComponentInterface();
				if (FMeshEntityComponentBaseImpl* Impl = Prim ? Cast<FMeshEntityComponentBaseImpl>(Prim->GetUObject()) : nullptr)
				{
					Impl->SetMaterialSlotHidden(SlotName, bHidden);
				}
				#endif
			}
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

	MESH_PART_COLLISION_ELEMENT_IMPL();
}
