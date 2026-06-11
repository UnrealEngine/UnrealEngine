// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "CoreTypes.h"
#include "Misc/StringBuilder.h"

#define UE_API VERSEASSETS_API

class UMeshPartAssetUserData;
class FMeshPartValidatorCumulative;

// Note: Remember to add new mesh part validator classes to FMeshPartValidatorCumulative::FMeshPartValidatorCumulative
// TODO: There should be some auto-registration or factory pattern here. This will be looked into later due to tight deadlines at the moment. 
class IMeshPartValidator
{
public:
	virtual ~IMeshPartValidator() = default;

private:
	// Note: Only for state-building; doesn't check validity
	virtual void AddPart(const struct FMeshPartAssetAssociation& Part) = 0;

	// Do two already-added parts overlap in this validator's association domain?
	// Interface-agnostic: checks only structural association overlap, not interface data.
	virtual bool DoPartsOverlapAssociations(FName PartA, FName PartB) const = 0;

	virtual FName GetValidatorName() const = 0;

	friend FMeshPartValidatorCumulative;
};

class FMeshPartValidatorPhysics : public IMeshPartValidator
{
public:
	using FBodyIndex = int32;
	using FShapeIndex = int32;

	FMeshPartValidatorPhysics() = default;
	UE_API explicit FMeshPartValidatorPhysics(const UMeshPartAssetUserData* UserData);

	virtual ~FMeshPartValidatorPhysics() = default;

	// Speculative checks: returns true if the addition would NOT create overlapping mesh parts.
	// InterfacesOverlap: injected callback - "do these two parts share any interface?"
	// PartName is the part being modified.
	UE_API bool SpeculativeAddBodyToAll(FBodyIndex BodyIndex, FName BodyName, TConstArrayView<FName> PartNames,
		TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage = nullptr) const;
	UE_API bool SpeculativeAddShapeToAll(FBodyIndex BodyIndex, FName BodyName, FShapeIndex ShapeIndex, FName ShapeName,
		TConstArrayView<FName> PartNames, TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage = nullptr) const;

private:
	// Begin IMeshPartValidator interface
	UE_API virtual void AddPart(const struct FMeshPartAssetAssociation& Part) override;
	UE_API virtual bool DoPartsOverlapAssociations(FName PartA, FName PartB) const override;
	virtual FName GetValidatorName() const override { return FName("Physics Validator"); }
	// End IMeshPartValidator interface

	struct FStoredPart
	{
		TSet<FBodyIndex> BodyClaims;                        // from PhysicsBodyAssociations
		TMap<FBodyIndex, TSet<FShapeIndex>> ShapeClaims;    // from PhysicsShapeAssociations
	};

	static bool DoStoredPartsOverlapAssociations(const FStoredPart& A, const FStoredPart& B);

	TMap<FName, FStoredPart> StoredParts;
};

// Gathers all association-domain validators to check that an asset is valid in terms of mesh parts
class FMeshPartValidatorCumulative // Intentionally not IMeshPartValidator
{
public:
	FMeshPartValidatorCumulative() = default; // Fine if no UMeshPartAssetUserData on the asset yet; This validator just ends up saying that's valid
	UE_API explicit FMeshPartValidatorCumulative(const UMeshPartAssetUserData* UserData);

	// Returns false if any pair of parts has both overlapping interfaces and overlapping associations.
	UE_API bool IsValid(FString* ErrorMessage = nullptr) const;

	// Do two parts share any interface?
	// Used as the InterfacesOverlap callback for FMeshPartValidatorPhysics::SpeculativeAddBody/Shape.
	UE_API bool DoPartsOverlapInterfaces(FName PartA, FName PartB) const;

	// Speculative: would adding Interface to PartName result in overlapping mesh parts?
	// Conflict = PartName would gain interface overlap with a part that already has association overlap with PartName.
	UE_API bool SpeculativeAddInterface(FName Interface, FName PartName, FText* ErrorMessage = nullptr) const;
	UE_API bool SpeculativeAddInterfaceToAll(FName Interface, TConstArrayView<FName> PartNames, FText* ErrorMessage = nullptr) const;

private:
	TArray<TUniquePtr<IMeshPartValidator>> Validators;

	// Interface data per part
	TMap<FName, TSet<FName>> PartInterfaces;
};

#undef UE_API
