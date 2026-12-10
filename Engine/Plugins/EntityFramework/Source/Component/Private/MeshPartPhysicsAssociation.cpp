// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartPhysicsAssociation.h"
#include "Assets/MeshPartAssetUserData.h"
#include "Algo/Find.h"
#include <limits>

namespace verse
{
	FMeshPartPhysicsAssociation::FMeshPartPhysicsAssociation()
	{
	}

	FMeshPartPhysicsAssociation::FMeshPartPhysicsAssociation(const FMeshPartPhysicsAssociation& Other)
		: PerBodyData(Other.PerBodyData)
	{
	}

	FMeshPartPhysicsAssociation::FMeshPartPhysicsAssociation(const TArray<FMeshPartAssetBodyAssociation>& AssetBodyAssociations)
	{
		PerBodyData.Reserve(AssetBodyAssociations.Num());
		for (const FMeshPartAssetBodyAssociation& Association : AssetBodyAssociations)
		{
			PerBodyData.Add({ Association.BodyIndex, true, Association.ShapeIndices });
		}
	}

	FMeshPartPhysicsAssociation::FMeshPartPhysicsAssociation(const TArray<FMeshPartAssetPhysicsBodyAssociation>& BodyAssociations, const TArray<FMeshPartAssetPhysicsShapeAssociation>& ShapeAssociations)
	{
		// TODO: PerBodyData should maybe be split up into body and shape as separate concepts instead of keeping them merged together. 
		// This was why the deprecated FMeshPartAssetBodyAssociation was split into FMeshPartAssetPhysicsBodyAssociation + FMeshPartAssetPhysicsShapeAssociation
		// While this still works, it should better match the serialized data in future

		// An association whose body or shape is no longer on the mesh is stored with INDEX_NONE. The editor keeps it
		// for the user to release, but it claims nothing, matching FMeshPartValidatorPhysics::AddPart.
		PerBodyData.Reserve(BodyAssociations.Num());
		for (const FMeshPartAssetPhysicsBodyAssociation& BodyAssoc : BodyAssociations)
		{
			if (BodyAssoc.BodyIndex == INDEX_NONE)
			{
				continue;
			}

			PerBodyData.Add({ BodyAssoc.BodyIndex, true, TArray<int32>{} });
		}

		for (const FMeshPartAssetPhysicsShapeAssociation& ShapeAssoc : ShapeAssociations)
		{
			if (ShapeAssoc.BodyIndex == INDEX_NONE || ShapeAssoc.ShapeIndex == INDEX_NONE)
			{
				continue;
			}

			FPerBody* Existing = Algo::FindBy(PerBodyData, ShapeAssoc.BodyIndex, &FPerBody::BodyIndex);
			if (Existing)
			{
				Existing->ShapeIndices.Add(ShapeAssoc.ShapeIndex);
			}
			else
			{
				PerBodyData.Add({ ShapeAssoc.BodyIndex, false, TArray<int32>{ ShapeAssoc.ShapeIndex } });
			}
		}
	}

	FMeshPartPhysicsAssociation::FMeshPartPhysicsAssociation(int64 BodyIndex, const TArray<int64>& ShapeIndices)
	{
		checkf(BodyIndex <= static_cast<int64>(std::numeric_limits<int32>::max()) && BodyIndex >= 0, TEXT("Invalid BodyIndex"));
		const int32 UE_BodyIndex = static_cast<int32>(BodyIndex);
		TArray<int32> UE_ShapeIndices;
		UE_ShapeIndices.Reserve(ShapeIndices.Num());
		for (const int64 ShapeIndex : ShapeIndices)
		{
			checkf(ShapeIndex <= static_cast<int64>(std::numeric_limits<int32>::max()) && ShapeIndex >= 0, TEXT("Invalid ShapeIndex"));
			UE_ShapeIndices.Add(static_cast<int32>(ShapeIndex));
		}

		PerBodyData = { { UE_BodyIndex, true, UE_ShapeIndices } };
	}

	FMeshPartPhysicsAssociation::FBodyRange FMeshPartPhysicsAssociation::GetBodies(TObjectPtr<mesh_part> Part)
	{
		// PhysicsAssociation is null until mesh_part::OnInitializedInternal, so a part has no bodies before that
		if (Part && Part->PhysicsAssociation.Get())
		{
			const FMeshPartPhysicsAssociation& Association = *Part->PhysicsAssociation.Get();
			mesh_component* MeshComp = Part->Owner;
			return FBodyRange(MeshComp, &Association, Association.PerBodyData.Num());
		}

		return { nullptr, nullptr, 0 };
	}

	TSet<TNonNullPtr<verse::mesh_part>> FMeshPartPhysicsAssociation::FindMeshPartsForBody(const TObjectPtr<mesh_component>& MeshComponent, const FVerseRigidBody* RigidBody, const int32 ShapeIndex)
	{
		if (RigidBody)
		{
			// GetPhysicsObject rather than GetAllPhysicsObjects, which returns its one element in a
			// TArray by value and so allocated once per call on this per-hit path.
			if (Chaos::FPhysicsObject* PhysicsObject = RigidBody->GetPhysicsObject())
			{
				return FindMeshPartsForPhysicsObject(MeshComponent, PhysicsObject, ShapeIndex);
			}
		}

		return {};

		/*
		TSet<TNonNullPtr<verse::mesh_part>> MeshParts;
		UVerseClass* CurrentClass = Cast<UVerseClass>(MeshComponent.GetClass());
		while (CurrentClass != nullptr)
		{
			for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				if (const FProperty* Prop = *It)
				{
					const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Prop);
					if (ObjectProperty && ObjectProperty->PropertyClass->IsChildOf<verse::mesh_part>())
					{
						if (verse::mesh_part* MeshPart = Cast<mesh_part>(ObjectProperty->GetObjectPropertyValue_InContainer(MeshComponent)))
						{
							for (const FPerBodyAccessor PerBody : GetBodies(MeshPart))
							{
								if (PerBody.RigidBody == RigidBody)
								{
									// Finally, after we know that this mesh part contains this body, we need
									// to check to see if we're filtering for shape indices. If we are, check
									// to see if this mesh part contains the filter shape index.
									if (ShapeIndex == INDEX_NONE || (PerBody.ShapeIndices && PerBody.ShapeIndices->Contains(ShapeIndex)))
									{
										MeshParts.Add(MeshPart);
									}
								}
							}
						}
					}
				}
			}

			CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
		}

		// Return the list of filtered mesh parts
		return MeshParts;
		*/
	}

	TSet<TNonNullPtr<verse::mesh_part>> FMeshPartPhysicsAssociation::FindMeshPartsForPhysicsObject(const TObjectPtr<mesh_component>& MeshComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, const int32 ShapeIndex)
	{
		TSet<TNonNullPtr<verse::mesh_part>> MeshParts;
		if (!MeshComponent)
		{
			return MeshParts;
		}

		// Visits the mesh_part properties the component's class declares. This used to repeat that
		// class-chain walk here rather than calling ForEachMeshPart. Note ForEachMeshPart is itself
		// uncached, so the walk still happens per query result - see the TODO on it.
		MeshComponent->ForEachMeshPart([&MeshParts, &PhysicsObject, ShapeIndex](verse::mesh_part& VisitedMeshPart, const FProperty&)
		{
			verse::mesh_part* MeshPart = &VisitedMeshPart;
			for (const FPerBodyAccessor PerBody : GetBodies(MeshPart))
			{
				if (PerBody.RigidBody)
				{
					if (PerBody.RigidBody->OwnsPhysicsObject(PhysicsObject))
					{
						// Finally, after we know that this mesh part contains this body, we need
						// to check to see if we're filtering for shape indices.
						if (ShapeIndex != INDEX_NONE)
						{
							// A specific shape was reported, so the part is involved only if it claims
							// that shape. Shape and body claims are independent - they drive
							// has_collision and has_dynamics respectively, see the note on
							// FPerBodyAccessor - so a body claim is not matched by a shape report.
							if (PerBody.ShapeIndices && PerBody.ShapeIndices->Contains(ShapeIndex))
							{
								MeshParts.Add(MeshPart);
							}
						}
						else if (PerBody.bBodyAssociated)
						{
							// No shape was reported, so which shape was touched is unknown and shape
							// claims cannot be matched. A part that claims the whole body stands for all
							// of it, so a contact anywhere on the body involves that part regardless of
							// which shape it was.
							MeshParts.Add(MeshPart);
						}
					}
				}
			}
			return mesh_component::EVisitResult::Continue;
		});

		// Return the list of filtered mesh parts
		return MeshParts;
	}
}