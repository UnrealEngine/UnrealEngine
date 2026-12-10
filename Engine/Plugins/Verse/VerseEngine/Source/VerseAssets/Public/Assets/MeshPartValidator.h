// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	virtual bool IsValid(FName PartName, const TSet<FName>& InterfaceNames, FText* ErrorMessage = nullptr) const = 0;

	virtual FName GetValidatorName() const = 0;

	friend FMeshPartValidatorCumulative;
};

class FMeshPartValidatorPhysics : public IMeshPartValidator
{
public:
	using FBodyIndex = int32;
	using FShapeIndex = int32;

	UE_API explicit FMeshPartValidatorPhysics(const UMeshPartAssetUserData* UserData);

	virtual ~FMeshPartValidatorPhysics() = default;

	// Speculative checks: returns true if the addition would NOT create overlapping mesh parts.
	// InterfacesOverlap: injected callback - "do these two parts share any interface?"
	// PartName is the part being modified.
	UE_API bool SpeculativeAddBodyToAll(FBodyIndex BodyIndex, FName BodyName, TConstArrayView<FName> PartNames,
		TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage = nullptr) const;
	UE_API bool SpeculativeAddShapeToAll(FBodyIndex BodyIndex, FName BodyName, FShapeIndex ShapeIndex, FName ShapeName,
		TConstArrayView<FName> PartNames, TFunctionRef<bool(FName, FName)> InterfacesOverlap, FText* ErrorMessage = nullptr) const;

	UE_API virtual bool IsValid(FName PartName, const TSet<FName>& InterfaceNames, FText* ErrorMessage = nullptr) const override;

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

	struct FBodyData
	{
		bool bComplexAsSimple = false;
	};

	// Map of body index to body data which is relevant for validation
	TMap<FBodyIndex, FBodyData> BodyDataMap;
};

class FMeshPartValidatorOrigin : public IMeshPartValidator
{
public:
	UE_API explicit FMeshPartValidatorOrigin(const UMeshPartAssetUserData* UserData);

	virtual ~FMeshPartValidatorOrigin() = default;

private:
	// Begin IMeshPartValidator interface
	UE_API virtual void AddPart(const struct FMeshPartAssetAssociation& Part) override;
	UE_API virtual bool DoPartsOverlapAssociations(FName PartA, FName PartB) const override;
	UE_API virtual bool IsValid(FName PartName, const TSet<FName>& InterfaceNames, FText* ErrorMessage = nullptr) const override;
	virtual FName GetValidatorName() const override { return FName("Origin Validator"); }
	// End IMeshPartValidator interface

	// Origin socket per part.
	TMap<FName, FName> OriginSockets;
};

class FMeshPartValidatorMaterial : public IMeshPartValidator
{
public:
	UE_API explicit FMeshPartValidatorMaterial(const UMeshPartAssetUserData* UserData);

	virtual ~FMeshPartValidatorMaterial() = default;

	UE_API bool FindSharedMaterialSlot(FName PartA, FName PartB, FName& OutMaterialSlot) const;

private:
	// Begin IMeshPartValidator interface
	UE_API virtual void AddPart(const struct FMeshPartAssetAssociation& Part) override;
	UE_API virtual bool DoPartsOverlapAssociations(FName PartA, FName PartB) const override;
	UE_API virtual bool IsValid(FName PartName, const TSet<FName>& InterfaceNames, FText* ErrorMessage = nullptr) const override;
	virtual FName GetValidatorName() const override { return FName("Material Validator"); }
	// End IMeshPartValidator interface

	TMap<FName, TSet<FName>> StoredParts;
};

// Gathers all association-domain validators to check that an asset is valid in terms of mesh parts
class FMeshPartValidatorCumulative // Intentionally not IMeshPartValidator
{
public:
	UE_API explicit FMeshPartValidatorCumulative(const UMeshPartAssetUserData* UserData);

	// Non-copyable and non-movable: Validators holds a pointer into this object's own ValidatorPhysics and ValidatorOrigin
	// members, so a memberwise copy/move would leave that pointer aimed at the source object's storage
	// (dangling once the source is destroyed or moved-from).
	FMeshPartValidatorCumulative(const FMeshPartValidatorCumulative&) = delete;
	FMeshPartValidatorCumulative& operator=(const FMeshPartValidatorCumulative&) = delete;
	FMeshPartValidatorCumulative(FMeshPartValidatorCumulative&&) = delete;
	FMeshPartValidatorCumulative& operator=(FMeshPartValidatorCumulative&&) = delete;

	// Specific validator accessors
	UE_API const FMeshPartValidatorPhysics& GetValidatorPhysics() const;

	// Returns false if either: any pair of parts has both overlapping interfaces and overlapping
	// associations; or a single part fails per-part validation (e.g. combining has_dynamics with a
	// complex-as-simple body).
	UE_API bool IsValid(FText* ErrorMessage = nullptr) const;

	// Do two parts share any interface?
	// Used as the InterfacesOverlap callback for FMeshPartValidatorPhysics::SpeculativeAddBody/Shape.
	UE_API bool DoPartsOverlapInterfaces(FName PartA, FName PartB) const;

	// Speculative: would adding Interface to PartName result in overlapping mesh parts?
	// Conflict = PartName would gain interface overlap with a part that already has association overlap with PartName.
	UE_API bool SpeculativeAddInterface(FName Interface, TConstArrayView<FName> PartNames, FText* ErrorMessage = nullptr) const;

private:
	TArray<IMeshPartValidator*> Validators;
	FMeshPartValidatorPhysics ValidatorPhysics;
	FMeshPartValidatorOrigin ValidatorOrigin;
	FMeshPartValidatorMaterial ValidatorMaterial;

	// Interface data per part
	TMap<FName, TSet<FName>> PartInterfaces;
};

#undef UE_API
