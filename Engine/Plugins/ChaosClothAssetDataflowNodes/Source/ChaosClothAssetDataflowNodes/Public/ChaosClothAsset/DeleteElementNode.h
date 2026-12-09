// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ChaosClothAsset/SelectionNode.h"
#include "ChaosClothAsset/ConnectableValue.h"
#include "DeleteElementNode.generated.h"

/** Delete the meshes, a whole group, a list of elements, or the elements of a selection set from a cloth collection. */
USTRUCT(Meta = (DataflowCloth))
struct FChaosClothAssetDeleteElementNode_v2 : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetDeleteElementNode_v2, "DeleteElement", "Cloth", "Cloth Simulation Delete Element")

public:

	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Delete the sim mesh. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteSimMesh = false;

	/** Delete the render mesh. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteRenderMesh = false;

	/** Delete all the elements of a group. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteGroup = false;

	/** Group to delete all the elements from. */
	UPROPERTY(EditAnywhere, Category = "Delete Element", Meta = (EditCondition = "bDeleteGroup", GroupFilter = "Seams,SimPatterns,RenderPatterns,SimFaces,SimVertices2D,SimVertices3D,RenderFaces,RenderVertices,Fabrics"))
	FChaosClothAssetNodeSelectionGroup Group;

	/** Delete a list of elements. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteElements = false;

	/** Group of the elements to delete. */
	UPROPERTY(EditAnywhere, Category = "Delete Element", Meta = (EditCondition = "bDeleteElements", GroupFilter = "Seams,SimPatterns,RenderPatterns,SimFaces,SimVertices2D,SimVertices3D,RenderFaces,RenderVertices,Fabrics"))
	FChaosClothAssetNodeSelectionGroup ElementGroup;

	/** List of the elements to delete from the element group. Nothing is deleted if left empty. */
	UPROPERTY(EditAnywhere, Category = "Delete Element", Meta = (EditCondition = "bDeleteElements"))
	TArray<int32> Elements;

	/** Delete the elements of a selection set. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteSelectedElements = false;

	/** Selection set of the elements to delete. */
	UPROPERTY(EditAnywhere, Category = "Delete Element", Meta = (EditCondition = "bDeleteSelectedElements"))
	FChaosClothAssetConnectableIStringValue SelectionName = {""};

	/** Delete the elements of the selection group that are not in the selection set instead. */
	UPROPERTY(EditAnywhere, Category = "Delete Element", Meta = (DataflowInput, EditCondition = "bDeleteSelectedElements"))
	bool bInvertSelection = false;

	FChaosClothAssetDeleteElementNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
USTRUCT(Meta = (DataflowCloth, Deprecated = "6.0"))
struct UE_DEPRECATED(6.0, "Use the newer version of this node instead.") FChaosClothAssetDeleteElementNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetDeleteElementNode, "DeleteElement", "Cloth", "Cloth Simulation Delete Element")

public:

	UPROPERTY(Meta = (Dataflowinput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Delete the sim mesh. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteSimMesh = false;

	/** Delete the render mesh. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	bool bDeleteRenderMesh = false;

	/** Delete specific elements.*/
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	FChaosClothAssetNodeSelectionGroup Group = {UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D.ToString()};

	/** List of Elements to delete from Group. All Elements will be used if left empty. */
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	TArray<int32> Elements;

	/** Set of Elements to delete. This selection set will be deleted from the downstream collection since it will now be empty.*/
	UPROPERTY(EditAnywhere, Category = "Delete Element")
	FChaosClothAssetConnectableIStringValue SelectionName = {""};

	FChaosClothAssetDeleteElementNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS
