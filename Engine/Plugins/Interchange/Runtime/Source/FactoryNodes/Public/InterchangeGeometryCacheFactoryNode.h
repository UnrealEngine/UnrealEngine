// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GeometryCache.h"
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
};
