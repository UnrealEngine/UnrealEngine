// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/MeshPartAssetUserData.h"
#include "Assets/MeshPartValidator.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

#define LOCTEXT_NAMESPACE "MeshPartAssetUserData"

bool UMeshPartAssetUserData::IsValid(FString* ErrorMessage) const
{
	FMeshPartValidatorCumulative Validator(this);
	return Validator.IsValid(ErrorMessage);
}

void UMeshPartAssetUserData::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);

	Super::Serialize(Ar);

	if (Ar.IsLoading())
	{
		// Migrate legacy Interfaces (FString) to InterfaceNames (FName)
		if (Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::MeshPartAssetUserDataBodyShapeSeparateAndInterfaceFNameAndUniqueShapeNames)
		{
			for (FMeshPartAssetAssociation& Association : MeshPartAssetAssociations)
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				if (!Association.Interfaces.IsEmpty() && Association.InterfaceNames.IsEmpty())
				{
					Association.InterfaceNames.Reserve(Association.Interfaces.Num());
					Algo::Transform(Association.Interfaces, Association.InterfaceNames,
						[](const FString& InterfaceStr)
						{
							return FName(InterfaceStr);
						}
					);
					Association.Interfaces.Empty();
				}
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}
		}
	}
}

static FName GetUniqueShapeNameForMigration(const UBodySetup* BodySetup)
{
	constexpr const char* BaseName = "Shape";
	FName Name(BaseName);
	int32 Number = 0;

	while (BodySetup->AggGeom.GetElementIndexByName(Name) != INDEX_NONE)
	{
		++Number;
		Name.SetNumber(Number);
	}

	return Name;
}

void UMeshPartAssetUserData::PostLoad()
{
	Super::PostLoad();

	if (GetLinkerCustomVersion(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::MeshPartAssetUserDataBodyShapeSeparateAndInterfaceFNameAndUniqueShapeNames)
	{
		// It's possible internal teams are using the old FMeshPartAssetAssociation BodyAssociations
		// 
		// Issues with the old way: 
		// 1) We only serialized body/shape indices (not names), which is less stable. 
		// I'd rather serialize both just in case until Chaos++ gives us a more stable way to do this. 
		// 2) Serialized body/shape indices together, meaning I can't represent "a mesh_part that's only associated with the body". 
		// Now we have PhysicsBodyAssociations and PhysicsShapeAssociations instead of just BodyAssociations

		bool bIsOldBodyAssociationsAsset = false;
		for (FMeshPartAssetAssociation& MeshPart : MeshPartAssetAssociations)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			if (!MeshPart.BodyAssociations.IsEmpty())
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			{
				bIsOldBodyAssociationsAsset = true;
				break;
			}
			// If there are no old body/shape associations, we don't even need to rename shapes in AggGeom. 
			// There's no physics associated with the mesh_part, so we can stop. 
		}
		if (bIsOldBodyAssociationsAsset)
		{
			const UStaticMesh* StaticMesh = Cast<UStaticMesh>(GetOuter());
			if (!StaticMesh)
			{
				return;
			}

			UBodySetup* BodySetup = StaticMesh->GetBodySetup();
			if (!BodySetup)
			{
				return;
			}

			// Auto-name any default-name NAME_None shapes in AggGeom (new shapes added via the physics panel default to NAME_None)
			// No need to do this with bodies; At the point in development where internal devs could've started populating BodyAssociations, we only supported static meshes. 
			// Static meshes = 1 body = the body's name is unique. 
			for (int32 ShapeIndex = 0; ShapeIndex < BodySetup->AggGeom.GetElementCount(); ++ShapeIndex)
			{
				if (FKShapeElem* Elem = BodySetup->AggGeom.GetElement(ShapeIndex))
				{
					if (Elem->GetName().IsNone())
					{
						Elem->SetName(GetUniqueShapeNameForMigration(BodySetup));
					}
				}
			}

			// Migrate legacy BodyAssociations to PhysicsBodyAssociations + PhysicsShapeAssociations
			const FName BodySetupName = FName(BodySetup->GetName());
			for (FMeshPartAssetAssociation& MeshPart : MeshPartAssetAssociations)
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				if (MeshPart.BodyAssociations.IsEmpty())
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
				{
					continue; // mesh_part with no associations
				}

				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				for (const FMeshPartAssetBodyAssociation& OldBodyAssoc : MeshPart.BodyAssociations)
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
				{
					FMeshPartAssetPhysicsBodyAssociation BodyAssoc;
					BodyAssoc.BodyIndex = OldBodyAssoc.BodyIndex;
					BodyAssoc.BodyName = BodySetupName;
					MeshPart.PhysicsBodyAssociations.Add(BodyAssoc);

					for (int32 ShapeIdx = 0; ShapeIdx < OldBodyAssoc.ShapeIndices.Num(); ++ShapeIdx)
					{
						const int32 ShapeIndex = OldBodyAssoc.ShapeIndices[ShapeIdx];
						bool bDroppedShape = true;

						// Get real shape name from AggGeom (they're now unique)
						if (ShapeIndex != INDEX_NONE && BodySetup->AggGeom.GetElementCount() > ShapeIndex)
						{
							if (const FKShapeElem* Elem = BodySetup->AggGeom.GetElement(ShapeIndex))
							{
								FMeshPartAssetPhysicsShapeAssociation ShapeAssoc;
								ShapeAssoc.BodyIndex = OldBodyAssoc.BodyIndex;
								ShapeAssoc.BodyName = BodySetupName;
								ShapeAssoc.ShapeIndex = ShapeIndex;
								ShapeAssoc.ShapeName = Elem->GetName();
								MeshPart.PhysicsShapeAssociations.Add(ShapeAssoc);
								bDroppedShape = false;
							}
						}

						// Intentionally no fallback if we can't find the element; The association is bad, we drop it
						// The entry would've been stale in the old system too, and there's not enough information to recover from that
						// Case in point of exactly why the new system serializes both name + indices 
						if (bDroppedShape)
						{
							UE_LOGF(LogTemp, Warning, "Auto-migrating legacy BodyAssociations dropped ShapeIndex %d", ShapeIndex);
						}
					}
				}

				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				MeshPart.BodyAssociations.Empty();
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}

			// Intentionally no asset dirtying
		}
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FMeshPartAssetAssociation::FMeshPartAssetAssociation() = default;
FMeshPartAssetAssociation::~FMeshPartAssetAssociation() = default;
FMeshPartAssetAssociation::FMeshPartAssetAssociation(const FMeshPartAssetAssociation&) = default;
FMeshPartAssetAssociation::FMeshPartAssetAssociation(FMeshPartAssetAssociation&&) = default;
FMeshPartAssetAssociation& FMeshPartAssetAssociation::operator=(const FMeshPartAssetAssociation&) = default;
FMeshPartAssetAssociation& FMeshPartAssetAssociation::operator=(FMeshPartAssetAssociation&&) = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
