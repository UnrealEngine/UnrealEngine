// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeVolumeNode.generated.h"

namespace UE::Interchange
{
	struct INTERCHANGENODES_API FInterchangeVolumeNodeStaticData : public FBaseNodeStaticData
	{
		static const FAttributeKey& GetGridDependenciesBaseKey();
	};
}

/**
 * Represents a file that contains volume data in the form of (potentially multiple) grids,
 * which are represented as UInterchangeVolumeGridNode dependencies
 */
UCLASS(BlueprintType)
class INTERCHANGENODES_API UInterchangeVolumeNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:
	UInterchangeVolumeNode();

	virtual FString GetTypeName() const override;

public:
	/**
	 * Gets the filename of the file with volume data (e.g. "C:/MyFolder/File.vdb").
	 *
	 * This is stored on the translated node as well as the source data, as a volume import may discover other
	 * additional files in order to handle animated volume imports.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomFileName(FString& AttributeValue) const;

	/**
	 * Sets the filename of the file with volume data (e.g. "C:/MyFolder/File.vdb").
	 *
	 * This is stored on the translated node as well as the source data, as a volume import may discover other
	 * additional files in order to handle animated volume imports.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomFileName(const FString& AttributeValue);

	/**
	 * Gets the number of UInterchangeVolumeGridNodes declared as dependencies by this volume node
	 * (in other words, returns the number of volume grids contained in this file)
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	int32 GetGridDependeciesCount() const;

	/** Gets the Node IDs of UInterchangeVolumeGridNodes declared as dependencies by this volume node */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	void GetGridDependencies(TArray<FString>& OutDependencies) const;

	/** Gets the Node ID of an UInterchangeVolumeGridNode dependency */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	void GetGridDependency(const int32 Index, FString& OutDependency) const;

	/** Sets the Node ID of an UInterchangeVolumeGridNode dependency */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool AddGridDependencyUid(const FString& DependencyUid);

	/** Removes the Node ID of an UInterchangeVolumeGridNode dependency */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool RemoveGridDependencyUid(const FString& DependencyUid);

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(FileName);

	UE::Interchange::TArrayAttributeHelper<FString> GridDependencies;
};

UENUM(Blueprintable)
enum class EVolumeGridElementType : uint8
{
	Unknown,
	Half,
	Float,
	Double
};

/**
 * Represents a single grid (essentially a 3d texture) within a volumetric file
 */
UCLASS(BlueprintType)
class INTERCHANGENODES_API UInterchangeVolumeGridNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:
	virtual FString GetTypeName() const override;

public:
	/** Gets the datatype of the value of each voxel in the grid */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Texture")
	bool GetCustomElementType(EVolumeGridElementType& AttributeValue) const;

	/** Sets the datatype of the value of each voxel in the grid */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomElementType(const EVolumeGridElementType& AttributeValue);

	/** Gets the number of components of each voxel of the grid (e.g. 3 components for a vector grid) */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomNumComponents(int32& NumComponents) const;

	/** Sets the number of components of each voxel of the grid (e.g. 3 components for a vector grid) */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomNumComponents(const int32& NumComponents);

	/** Gets the grid transform contained in the volume file */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomGridTransform(FTransform& AttributeValue) const;

	/** Sets the grid transform contained in the volume file */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomGridTransform(const FTransform& AttributeValue);

	/** Gets the min X, Y and Z of the grid's active axis-aligned bounding box. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomGridActiveAABBMin(FIntVector& AttributeValue) const;

	/** Sets the min X, Y and Z of the grid's active axis-aligned bounding box. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomGridActiveAABBMin(const FIntVector& AttributeValue);

	/** Gets the max X, Y and Z of the grid's active axis-aligned bounding box. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomGridActiveAABBMax(FIntVector& AttributeValue) const;

	/** Sets the max X, Y and Z of the grid's active axis-aligned bounding box. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomGridActiveAABBMax(const FIntVector& AttributeValue);

	/** Gets the size of the grid, in voxels. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool GetCustomGridActiveDimensions(FIntVector& AttributeValue) const;

	/** Sets the size of the grid, in voxels. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Volume")
	bool SetCustomGridActiveDimensions(const FIntVector& AttributeValue);

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ElementType);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(NumComponents);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(GridTransform);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(GridActiveAABBMin);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(GridActiveAABBMax);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(GridActiveDim);
};
