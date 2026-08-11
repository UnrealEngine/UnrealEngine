// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "MeshPartAssetUserData.generated.h"

#define UE_API VERSEASSETS_API

class FMeshPartValidator;
class FMeshPartValidatorCumulative;

USTRUCT(MinimalAPI)
struct FMeshPartAssetBodyAssociation
{
	GENERATED_BODY()

	UPROPERTY()
	int32 BodyIndex = 0;

	UPROPERTY()
	TArray<int32> ShapeIndices;

	// So we can update BodyIndex if the body indices shift
	UPROPERTY()
	FName BodyName;

	// So we can update ShapeIndices if the shape indices shift
	UPROPERTY()
	TArray<FName> ShapeNames;
};

USTRUCT(MinimalAPI)
struct FMeshPartAssetPhysicsBodyAssociation
{
	GENERATED_BODY()

	// Name of the physics body (used to re-resolve BodyIndex if bodies are renamed/reindexed)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName BodyName;

	UPROPERTY()
	int32 BodyIndex = INDEX_NONE;

	// Identity keyed by BodyName - allows safe in-place mutation of BodyIndex during re-resolution.
	friend uint32 GetTypeHash(const FMeshPartAssetPhysicsBodyAssociation& Assoc)
	{
		return GetTypeHash(Assoc.BodyName);
	}

	bool operator==(const FMeshPartAssetPhysicsBodyAssociation& Other) const
	{
		return BodyName == Other.BodyName;
	}
};

USTRUCT(MinimalAPI)
struct FMeshPartAssetPhysicsShapeAssociation
{
	GENERATED_BODY()

	// Name of the body (used to re-resolve BodyIndex if bodies are renamed/reindexed)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName BodyName;

	// Name of the shape (used to re-resolve ShapeIndex if shapes are renamed/reindexed)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName ShapeName;

	UPROPERTY()
	int32 BodyIndex = INDEX_NONE;
	UPROPERTY()
	int32 ShapeIndex = INDEX_NONE;

	// Identity keyed by (BodyName, ShapeName) - allows safe in-place mutation of indices during re-resolution.
	friend uint32 GetTypeHash(const FMeshPartAssetPhysicsShapeAssociation& Assoc)
	{
		return HashCombine(GetTypeHash(Assoc.BodyName), GetTypeHash(Assoc.ShapeName));
	}

	bool operator==(const FMeshPartAssetPhysicsShapeAssociation& Other) const
	{
		return BodyName == Other.BodyName && ShapeName == Other.ShapeName;
	}
};

USTRUCT(MinimalAPI)
struct FMeshPartAssetSocketAssociation
{
	GENERATED_BODY()

	// Name of the static mesh socket this mesh_part follows.
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName SocketName;

	// Identity keyed by SocketName - allows the editor to add/remove claims and the validator to detect overlap.
	friend uint32 GetTypeHash(const FMeshPartAssetSocketAssociation& Assoc)
	{
		return GetTypeHash(Assoc.SocketName);
	}

	bool operator==(const FMeshPartAssetSocketAssociation& Other) const
	{
		return SocketName == Other.SocketName;
	}
};

USTRUCT(MinimalAPI)
struct FMeshPartAssetMaterialAssociation
{
	GENERATED_BODY()

	// Name of the material slot this mesh_part is associated with (for showable).
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName MaterialSlotName;

	friend uint32 GetTypeHash(const FMeshPartAssetMaterialAssociation& Assoc)
	{
		return GetTypeHash(Assoc.MaterialSlotName);
	}

	bool operator==(const FMeshPartAssetMaterialAssociation& Other) const
	{
		return MaterialSlotName == Other.MaterialSlotName;
	}
};

USTRUCT(MinimalAPI)
struct FMeshPartAssetAssociation
{
	GENERATED_BODY()

	UE_API FMeshPartAssetAssociation();
	UE_API ~FMeshPartAssetAssociation();
	UE_API FMeshPartAssetAssociation(const FMeshPartAssetAssociation&);
	UE_API FMeshPartAssetAssociation(FMeshPartAssetAssociation&&);
	UE_API FMeshPartAssetAssociation& operator=(const FMeshPartAssetAssociation&);
	UE_API FMeshPartAssetAssociation& operator=(FMeshPartAssetAssociation&&);

	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	FName Name;

	UE_DEPRECATED(5.8, "Use PhysicsBodyAssociations and PhysicsShapeAssociations instead")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use PhysicsBodyAssociations and PhysicsShapeAssociations instead"))
	TArray<FMeshPartAssetBodyAssociation> BodyAssociations;

	UE_DEPRECATED(5.8, "Old FString interfaces array. Use InterfaceNames instead")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Old FString interfaces array. Use InterfaceNames instead"))
	TArray<FString> Interfaces;

	// Body claims (e.g. for has_dynamics)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	TArray<FMeshPartAssetPhysicsBodyAssociation> PhysicsBodyAssociations;

	// Shape claims (e.g. for has_collision)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	TArray<FMeshPartAssetPhysicsShapeAssociation> PhysicsShapeAssociations;

	// Socket claims (e.g. for has_origin)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	TArray<FMeshPartAssetSocketAssociation> SocketAssociations;

	// Material slot claims (e.g. for showable)
	UPROPERTY(EditAnywhere, Category="Mesh Parts")
	TArray<FMeshPartAssetMaterialAssociation> MaterialAssociations;

	UPROPERTY(EditAnywhere, Category = "Mesh Parts")
	TArray<FName> InterfaceNames;
};

UCLASS(MinimalAPI)
class UMeshPartAssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Mesh Parts")
	TArray<FMeshPartAssetAssociation> MeshPartAssetAssociations;

	UE_API bool IsValid(FText* ErrorMessage = nullptr) const;

	virtual void Serialize(FArchive& Ar) override;

	virtual void PostLoad() override;
};

#undef UE_API