// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GeometryCache.h"
#include "InterchangeMeshDefinitions.h"
#include "InterchangeMeshFactoryNode.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "InterchangeGeometryCacheFactoryNode.generated.h"

UCLASS(BlueprintType)
class INTERCHANGEFACTORYNODES_API UInterchangeGeometryCacheFactoryNode : public UInterchangeMeshFactoryNode
{
	GENERATED_BODY()

public:
	UInterchangeGeometryCacheFactoryNode();

	/**
	 * Initialize node data.
	 * @param UniqueID - The unique ID for this node.
	 * @param DisplayLabel - The name of the node.
	 * @param InAssetClass - The class the GeometryCache factory will create for this node.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	void InitializeGeometryCacheNode(const FString& UniqueID, const FString& DisplayLabel, const FString& InAssetClass);

	/** For the following, see GEOMETRY_CACHES_CATEGORY Properties in InterchangeGenericMeshPipeline for more details */

	/** Get whether to merge all geometries into a single mesh */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomFlattenTracks(bool& AttributeValue) const;

	/** Set whether to merge all geometries into a single mesh */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomFlattenTracks(const bool& AttributeValue);

	/** Get the precision used for compressing vertex positions */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomPositionPrecision(float& AttributeValue) const;

	/** Set the precision used for compressing vertex positions */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomPositionPrecision(const float& AttributeValue);

	/** Get the number of bits for compressing the UV into */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomNumBitsForUVs(int32& AttributeValue) const;

	/** Set the number of bits for compressing the UV into */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomNumBitsForUVs(const int32& AttributeValue);

	/** Get the start frame index of the animation */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomStartFrame(int32& AttributeValue) const;

	/** Set the start frame index of the animation */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomStartFrame(const int32& AttributeValue);

	/** Get the end frame index of the animation */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomEndFrame(int32& AttributeValue) const;

	/** Set the end frame index of the animation */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomEndFrame(const int32& AttributeValue);

	/** Get how the motion vectors are managed */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomMotionVectorsImport(EInterchangeMotionVectorsHandling& AttributeValue) const;

	/** Set how the motion vectors are managed */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomMotionVectorsImport(EInterchangeMotionVectorsHandling AttributeValue);

	/** Get whether constant topology optimization is applied */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomApplyConstantTopologyOptimization(bool& AttributeValue) const;

	/** Get whether constant topology optimization is applied */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomApplyConstantTopologyOptimization(const bool& AttributeValue);

	/** Get whether vertex numbers from DCC are stored in the geometry cache */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomStoreImportedVertexNumbers(bool& AttributeValue) const;

	/** Set whether vertex numbers from DCC are stored in the geometry cache */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomStoreImportedVertexNumbers(const bool& AttributeValue);

	/** Get whether to optimize the index buffers when building the geometry cache */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool GetCustomOptimizeIndexBuffers(bool& AttributeValue) const;

	/** Set whether to optimize the index buffers when building the geometry cache */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | GeometryCache")
	bool SetCustomOptimizeIndexBuffers(const bool& AttributeValue);

	/**
	 * Return the node type name of the class. This is used when reporting errors.
	 */
	virtual FString GetTypeName() const override;

	/** Get the class this node creates. */
	virtual class UClass* GetObjectClass() const override;

private:
	virtual void FillAssetClassFromAttribute() override;
	virtual bool SetNodeClassFromClassAttribute() override;

protected:
	TSubclassOf<UGeometryCache> AssetClass = nullptr;

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(FlattenTracks);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(PositionPrecision);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(NumBitsForUVs);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(OverrideTimeRange);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(StartFrame);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(EndFrame);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(MotionVectors);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ApplyConstantTopologyOptimization);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(StoreImportedVertexNumbers);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(OptimizeIndexBuffers);
};
