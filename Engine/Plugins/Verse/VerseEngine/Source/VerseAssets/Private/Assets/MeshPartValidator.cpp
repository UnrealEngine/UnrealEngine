// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/MeshPartValidator.h"
#include "Assets/MeshPartAssetUserData.h"

#define LOCTEXT_NAMESPACE "VerseMeshPartValidator"

FMeshPartValidatorPhysics::FMeshPartValidatorPhysics(const UMeshPartAssetUserData* UserData)
{
	check(UserData);
	for (const FMeshPartAssetAssociation& Association : UserData->MeshPartAssetAssociations)
	{
		AddPart(Association);
	}
}

void FMeshPartValidatorPhysics::AddPart(const FMeshPartAssetAssociation& Part)
{
	FStoredPart& StoredPart = StoredParts.FindOrAdd(Part.Name);

	for (const FMeshPartAssetPhysicsBodyAssociation& BodyAssoc : Part.PhysicsBodyAssociations)
	{
		StoredPart.BodyClaims.Add(BodyAssoc.BodyIndex);
	}

	for (const FMeshPartAssetPhysicsShapeAssociation& ShapeAssoc : Part.PhysicsShapeAssociations)
	{
		StoredPart.ShapeClaims.FindOrAdd(ShapeAssoc.BodyIndex).Add(ShapeAssoc.ShapeIndex);
	}
}

bool FMeshPartValidatorPhysics::DoPartsOverlapAssociations(const FName PartA, const FName PartB) const
{
	const FStoredPart* A = StoredParts.Find(PartA);
	const FStoredPart* B = StoredParts.Find(PartB);
	if (!A || !B)
	{
		return false;
	}
	return DoStoredPartsOverlapAssociations(*A, *B);
}

bool FMeshPartValidatorPhysics::DoStoredPartsOverlapAssociations(const FStoredPart& A, const FStoredPart& B)
{
	// Body-claim overlap: any shared body index in the explicit body claims
	for (const FBodyIndex BodyIndex : A.BodyClaims)
	{
		if (B.BodyClaims.Contains(BodyIndex))
		{
			return true;
		}
	}

	// Shape-claim overlap: for each body that both parts have shapes on, check if
	// either part has a whole-body shape claim (empty TSet) or they share a specific shape
	for (const TPair<FBodyIndex, TSet<FShapeIndex>>& APair : A.ShapeClaims)
	{
		const FBodyIndex BodyIndex = APair.Key;
		const TSet<FShapeIndex>* BShapes = B.ShapeClaims.Find(BodyIndex);
		if (!BShapes)
		{
			continue;
		}

		for (const FShapeIndex ShapeIndex : APair.Value)
		{
			if (BShapes->Contains(ShapeIndex))
			{
				return true;
			}
		}
	}

	// BodyClaims and ShapeClaims are intentionally not cross-checked. 
	// This is valid: 
	// mesh_part Dynamics = Body0, has_dynamics
	// mesh_part Left = Body0's Shape0, has_collision
	// mesh_part Right = Body0's Shape1, has_collision
	return false;
}

bool FMeshPartValidatorPhysics::SpeculativeAddBodyToAll(const FBodyIndex BodyIndex, const FName BodyName,
	TConstArrayView<FName> PartNames, TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage) const
{
	TMap<FName, FStoredPart> TempParts = StoredParts;
	for (const FName& PartName : PartNames)
	{
		TempParts.FindOrAdd(PartName).BodyClaims.Add(BodyIndex);
	}

	for (const FName& PartName : PartNames)
	{
		const FStoredPart& ModifiedPart = TempParts[PartName];
		for (const TPair<FName, FStoredPart>& OtherPair : TempParts)
		{
			if (OtherPair.Key == PartName)
			{
				continue;
			}

			if (DoStoredPartsOverlapAssociations(ModifiedPart, OtherPair.Value) && InterfacesOverlap(PartName, OtherPair.Key))
			{
				if (ErrorMessage)
				{
					*ErrorMessage = FText::Format(
						LOCTEXT("BodyConflict", "Body \"{BodyName}\" is already associated with mesh part \"{ConflictingPart}\""),
						FFormatNamedArguments{
							{ TEXT("BodyName"), FText::FromName(BodyName) },
							{ TEXT("ConflictingPart"), FText::FromName(OtherPair.Key) }
						}
					);
				}
				return false;
			}
		}
	}

	if (ErrorMessage)
	{
		*ErrorMessage = FText::GetEmpty();
	}
	return true;
}

bool FMeshPartValidatorPhysics::SpeculativeAddShapeToAll(const FBodyIndex BodyIndex, const FName BodyName,
	const FShapeIndex ShapeIndex, const FName ShapeName, TConstArrayView<FName> PartNames,
	TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage) const
{
	TMap<FName, FStoredPart> TempParts = StoredParts;
	for (const FName& PartName : PartNames)
	{
		TempParts.FindOrAdd(PartName).ShapeClaims.FindOrAdd(BodyIndex).Add(ShapeIndex);
	}

	for (const FName& PartName : PartNames)
	{
		const FStoredPart& ModifiedPart = TempParts[PartName];
		for (const TPair<FName, FStoredPart>& OtherPair : TempParts)
		{
			if (OtherPair.Key == PartName)
			{
				continue;
			}

			if (DoStoredPartsOverlapAssociations(ModifiedPart, OtherPair.Value) && InterfacesOverlap(PartName, OtherPair.Key))
			{
				if (ErrorMessage)
				{
					*ErrorMessage = FText::Format(
						LOCTEXT("ShapeConflict", "Shape \"{ShapeName}\" is already associated with mesh part \"{ConflictingPart}\""),
						FFormatNamedArguments{
							{ TEXT("ShapeName"), FText::FromName(ShapeName) },
							{ TEXT("ConflictingPart"), FText::FromName(OtherPair.Key) }
						}
					);
				}
				return false;
			}
		}
	}

	if (ErrorMessage)
	{
		*ErrorMessage = FText::GetEmpty();
	}
	return true;
}

FMeshPartValidatorCumulative::FMeshPartValidatorCumulative(const UMeshPartAssetUserData* UserData)
{
	check(UserData);

	// See note above IMeshPartValidator. Better pattern will be looked into later due to tight deadlines at the moment. 
	Validators.Add(MakeUnique<FMeshPartValidatorPhysics>(UserData));

	for (const FMeshPartAssetAssociation& Association : UserData->MeshPartAssetAssociations)
	{
		TSet<FName>& Interfaces = PartInterfaces.FindOrAdd(Association.Name);
		for (const FName& Interface : Association.InterfaceNames)
		{
			Interfaces.Add(Interface);
		}
	}
}

bool FMeshPartValidatorCumulative::IsValid(FString* ErrorMessage) const
{
	TArray<FName> PartNames;
	PartInterfaces.GetKeys(PartNames);

	for (int32 PartAIndex = 0; PartAIndex < PartNames.Num(); ++PartAIndex)
	{
		for (int32 PartBIndex = PartAIndex + 1; PartBIndex < PartNames.Num(); ++PartBIndex)
		{
			const FName& PartA = PartNames[PartAIndex];
			const FName& PartB = PartNames[PartBIndex];

			if (!DoPartsOverlapInterfaces(PartA, PartB))
			{
				continue;
			}

			for (const TUniquePtr<IMeshPartValidator>& Validator : Validators)
			{
				if (Validator->DoPartsOverlapAssociations(PartA, PartB))
				{
					if (ErrorMessage)
					{
						*ErrorMessage = FString::Printf(TEXT("Mesh parts \"%s\" and \"%s\" have overlapping interfaces and overlapping associations"),
							*PartA.ToString(), *PartB.ToString());
					}
					return false;
				}
			}
		}
	}

	if (ErrorMessage)
	{
		ErrorMessage->Empty();
	}
	return true;
}

bool FMeshPartValidatorCumulative::DoPartsOverlapInterfaces(const FName PartA, const FName PartB) const
{
	const TSet<FName>* InterfacesA = PartInterfaces.Find(PartA);
	const TSet<FName>* InterfacesB = PartInterfaces.Find(PartB);
	if (!InterfacesA || !InterfacesB)
	{
		return false;
	}
	return !InterfacesA->Intersect(*InterfacesB).IsEmpty();
}

bool FMeshPartValidatorCumulative::SpeculativeAddInterfaceToAll(
	const FName Interface, TConstArrayView<FName> PartNames, FText* ErrorMessage) const
{
	// Collect all parts that will have this interface after the operation:
	// existing parts that already have it, plus the incoming PartNames
	TArray<FName> PartsWithInterface;
	for (const TPair<FName, TSet<FName>>& Pair : PartInterfaces)
	{
		if (Pair.Value.Contains(Interface))
		{
			PartsWithInterface.Add(Pair.Key);
		}
	}
	for (const FName& PartName : PartNames)
	{
		PartsWithInterface.AddUnique(PartName);
	}

	// Check every pair of parts that will share this interface for association overlap
	for (int32 PartAIndex = 0; PartAIndex < PartsWithInterface.Num(); ++PartAIndex)
	{
		for (int32 PartBIndex = PartAIndex + 1; PartBIndex < PartsWithInterface.Num(); ++PartBIndex)
		{
			const FName& PartA = PartsWithInterface[PartAIndex];
			const FName& PartB = PartsWithInterface[PartBIndex];

			for (const TUniquePtr<IMeshPartValidator>& Validator : Validators)
			{
				if (Validator->DoPartsOverlapAssociations(PartA, PartB))
				{
					if (ErrorMessage)
					{
						*ErrorMessage = FText::Format(
							LOCTEXT("InterfaceConflict", "Interface \"{Interface}\" is already associated with mesh part \"{ConflictingPart}\""),
							FFormatNamedArguments{
								{ TEXT("Interface"), FText::FromName(Interface) },
								{ TEXT("ConflictingPart"), FText::FromName(PartB) }
							}
						);
					}
					return false;
				}
			}
		}
	}

	if (ErrorMessage)
	{
		*ErrorMessage = FText::GetEmpty();
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
