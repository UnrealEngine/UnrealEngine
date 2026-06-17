// Copyright Epic Games, Inc. All Rights Reserved.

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

		PerBodyData.Reserve(BodyAssociations.Num());
		for (const FMeshPartAssetPhysicsBodyAssociation& BodyAssoc : BodyAssociations)
		{
			PerBodyData.Add({ BodyAssoc.BodyIndex, true, TArray<int32>{} });
		}

		for (const FMeshPartAssetPhysicsShapeAssociation& ShapeAssoc : ShapeAssociations)
		{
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
		if (Part)
		{
			if (TObjectPtr<mesh_component> MeshComp = Part->GetOwner())
			{
				if (Part->PhysicsAssociation.Get())
				{
					const FMeshPartPhysicsAssociation& Association = *Part->PhysicsAssociation.Get();
					return FBodyRange(MeshComp.Get(), &Association, Association.PerBodyData.Num());
				}
			}
		}

		return { nullptr, nullptr, 0 };
	}

	TSet<TNonNullPtr<verse::mesh_part>> FMeshPartPhysicsAssociation::FindMeshPartsForBody(const TObjectPtr<mesh_component>& MeshComponent, const FVerseRigidBody* RigidBody, const int32 ShapeIndex)
	{
		if (RigidBody)
		{
			TArray<Chaos::FPhysicsObject*> Objects = RigidBody->GetAllPhysicsObjects();
			if (Objects.Num() > 0)
			{
				if (Chaos::FPhysicsObject* Object0 = Objects[0])
				{
					return FindMeshPartsForPhysicsObject(MeshComponent, Object0, ShapeIndex);
				}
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
								if (PerBody.RigidBody)
								{
									if (PerBody.RigidBody->GetAllPhysicsObjects().Contains(PhysicsObject))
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
			}

			CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
		}

		// Return the list of filtered mesh parts
		return MeshParts;
	}
}