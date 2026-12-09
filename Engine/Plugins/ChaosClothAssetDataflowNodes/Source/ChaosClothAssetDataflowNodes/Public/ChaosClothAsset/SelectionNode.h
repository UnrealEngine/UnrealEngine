// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "Dataflow/DataflowToolNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ChaosClothAsset/AddWeightMapNode.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "SelectionNode.generated.h"

namespace UE_DEPRECATED(5.5, "Use UE::Dataflow instead.") Dataflow {}

/** What type of element is selected in the Selection */
UENUM()
enum class UE_DEPRECATED(5.4, "Use FChaosClothAssetNodeSelectionGroup instead") EChaosClothAssetSelectionType : uint8
{
	/** 2D simulation vertices */
	SimVertex2D,

	/** 3D simulation vertices */
	SimVertex3D,

	/** Render vertices */
	RenderVertex,

	/** Simulation faces (2D/3D are the same) */
	SimFace,

	/** Render faces */
	RenderFace,

	/** Deprecated marker */
	Deprecated UMETA(Hidden)
};

/**
 * The managed array collection group used in the selection.
 * This separate structure is required to allow for customization of the UI.
 */
USTRUCT()
struct FChaosClothAssetNodeSelectionGroup
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = "Selection Group")
	FString Name;
};

/** How the sets stored on the SelectionNode should be applied to an existing set. If no set exists, it is treated as empty.*/
UENUM()
enum class EChaosClothAssetSelectionOverrideType : uint8
{
	/** Replace the existing set with values in [Secondary]Indices.*/
	ReplaceAll,
	/** Append values in [Secondary]Indices. Remove values in [Secondary]RemoveIndices.*/
	Modify
};

/**
* Cloth Selection Node for creating custom selection from an interactive tool
* This node support data snapshots 
* If the input topology changes from the last snapshot data will be automatically transferred for the supported groups
*/
USTRUCT(Meta = (DataflowCloth))
struct FChaosClothAssetSelectionNode_v2 final : public FDataflowToolNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetSelectionNode_v2, "Selection", "Cloth", "Cloth Selection")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender", FName("FClothCollection"), "Collection")

public:

	UPROPERTY(Meta = (Dataflowinput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** The collection used to transfer sets from. */
	UPROPERTY(Meta = (DataflowInput))
	FManagedArrayCollection TransferCollection;

	/** The name to be use as a selection. */
	UPROPERTY(EditAnywhere, Category = "Selection")
	FChaosClothAssetConnectableOStringValue OutputName;

	/** The name to populate this set from and override based on Selection Override Type. Output Name will be used if Input Name is empty.*/
	UPROPERTY(EditAnywhere, Category = "Selection")
	FChaosClothAssetConnectableIStringValue InputName;

	/** How to apply this node's Indices onto existing sets. Changing this value will change the output set.
	 *  To change how the node's stored indices are calculated, change the equivalent value on the Selection Tool context.*/
	UPROPERTY(EditAnywhere, Category = "Selection")
	EChaosClothAssetSelectionOverrideType SelectionOverrideType = EChaosClothAssetSelectionOverrideType::ReplaceAll;

	/** The type of element the selection refers to */
	UPROPERTY(EditAnywhere, Category = "Selection")
	FChaosClothAssetNodeSelectionGroup Group = {UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D.ToString()};

	/** 
	* Selected element indices - Data stored predates the support for Snapshots
	* It is used by the tool if no snapshot exists, future changes by the tool will be stored in the snapshot set (see FDataflowToolNode)
	*/
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ClampMin = "0"))
	TSet<int32> Indices;

	/** 
	* Indices to remove from the Input selection - Data stored predates the support for Snapshots
	* It is used by the tool if no snapshot exists, future changes by the tool will be stored in the snapshot set (see FDataflowToolNode)
	*/
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ClampMin = "0", EditCondition = "SelectionOverrideType == EChaosClothAssetSelectionOverrideType::Modify"))
	TSet<int32> RemoveIndices;

	/** Import (replace) the current selection from the input Collection's selection with the given Input Name (or Output Name if Input Name is empty). */
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ButtonImage = "Icons.Refresh"))
	FDataflowFunctionProperty Import;

	/**
	 * Import (replace) the current selection from the input Collection's secondary selection with the given Input Name (or Output Name if Input Name is empty).
	 * Secondary selections are only supported in v1 of this node. This function is provided as a migration tool to this current version.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ButtonImage = "Icons.Refresh"))
	FDataflowFunctionProperty ImportSecondary;

	/**
	 * The type of transfer used to transfer the sim mesh sets when a TransferCollection is connected.
	 * This property is disabled when no TransferCollection input has been connected.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer")
	EChaosClothAssetWeightMapTransferType SimTransferType = EChaosClothAssetWeightMapTransferType::Use2DSimMesh;

	/**
	 * Selections are internally converted to maps in order to do the transfer and then converted back.
	 * This value is used to do the conversion back. Decrease this value to (possibly) expand the converted selection.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer", Meta = (ClampMin = "0", ClampMax = "1"))
	float TransferSelectionThreshold = 0.95f;

	/** Detect if the vertex positions have changed from the last snapshot and if so trigger an automatic transfer */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer")
	bool bDetectVertexPositionChange = true;

	/** Transfer the selection from the connected Transfer Collection containing a selection with Input Name (or Output Name if Input Name is empty). */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer", Meta = (ButtonImage = "Icons.Convert"))
	FDataflowFunctionProperty Transfer;

	FChaosClothAssetSelectionNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	/**
	 * Fetch the active-snapshot indices, falling back to the legacy Indices and RemoveIndices UPROPERTYs when no snapshot exists
	 * (e.g. an asset saved before this node was reparented onto FDataflowToolNode).
	 */
	void CHAOSCLOTHASSETDATAFLOWNODES_API GetIndicesFromActiveSnapshot(UE::Dataflow::FContext& Context, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const;

	/** Add a fresh snapshot holding the given indices; called from the selection tool's data provider on accept. */
	void CHAOSCLOTHASSETDATAFLOWNODES_API SaveIndicesToNewSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InIndices, const TSet<int32>& InRemoveIndices);

	/**
	 * Snapshot-aware equivalent of CalculateFinalSet: composes the final set from the active snapshot
	 * (falling back to legacy Indices/RemoveIndices when no snapshot exists) instead of always reading the legacy UPROPERTYs.
	 */
	void CHAOSCLOTHASSETDATAFLOWNODES_API CalculateFinalSetFromActiveSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InputSet, TSet<int32>& FinalSet) const;

	/**
	 * Snapshot-aware equivalent of SetIndices: decomposes (InputSet, FinalSet) into (Indices, RemoveIndices)
	 * per SelectionOverrideType, then writes the result to a fresh snapshot instead of the legacy UPROPERTYs.
	 */
	void CHAOSCLOTHASSETDATAFLOWNODES_API SaveFinalSelectionToSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InputSet, const TSet<int32>& FinalSet);

	/** The effective input name ( InputName if set, otherwise OutputName ) */
	FName CHAOSCLOTHASSETDATAFLOWNODES_API GetInputName(UE::Dataflow::FContext& Context) const;

private:
	friend class UClothMeshSelectionTool;

	class FSelectionNodeChange;

	void CHAOSCLOTHASSETDATAFLOWNODES_API SetIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet);
	void CHAOSCLOTHASSETDATAFLOWNODES_API CalculateFinalSet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const;
	static TUniquePtr<class FToolCommandChange> CHAOSCLOTHASSETDATAFLOWNODES_API MakeSelectedNodeChange(FChaosClothAssetSelectionNode_v2& Node, TSharedPtr<UE::Dataflow::FContext> Context);

	enum class ESnapshotLoadOutcome : uint8
	{
		Loaded,          // Snapshot's source group matches current Group and topology matches or no topoly was found -- direct load
		Transferred,     // Snapshot's source group matches current Group but topology drifted -- spatial weight-map transfer applied
		GroupMismatch,   // Snapshot's source group doesn't match current Group, or current Group isn't a supported group -- snapshot is discarded and a warning is emitted
		TransferFailed,  // Group matches but the transfer couldn't be performed (snapshot missing required data, or current collection lacks the mesh needed to project onto) -- snapshot is discarded and a warning is emitted
	};

	ESnapshotLoadOutcome GetIndicesFromSnapshot(const FManagedArrayCollection& InCollection, const FDataflowToolNodeSnapshot& Snapshot, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const;
	ESnapshotLoadOutcome LoadIndicesFromActiveSnapshot(UE::Dataflow::FContext& Context, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const;
	void StoreIndicesInSnapshot(const FManagedArrayCollection& InCollection, const TSet<int32>& InIndices, const TSet<int32>& InRemoveIndices, FDataflowToolNodeSnapshot& OutSnapshot) const;

	/**
	 * Only called from Evaluate, never from a tool reading the snapshot.
	 * The editor keeps a warning logged outside an evaluation until the node evaluates a second time.
	 */
	void ReportSnapshotLoadOutcome(UE::Dataflow::FContext& Context, ESnapshotLoadOutcome Outcome) const;

	//~ Begin FDataflowToolNode implementation
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowToolNode implementation

	void OnImport(UE::Dataflow::FContext& Context);
	void OnImportSecondary(UE::Dataflow::FContext& Context);
	void OnTransfer(UE::Dataflow::FContext& Context);
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS  // For EChaosClothAssetSelectionType

/** Integer index set selection node. */
USTRUCT(Meta = (DataflowCloth, Deprecated = "5.5"))
struct UE_DEPRECATED(5.5, "Use the newer version of this node instead.") FChaosClothAssetSelectionNode : public FDataflowTerminalNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetSelectionNode, "Selection", "Cloth", "Cloth Selection")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender", FName("FClothCollection"), "Collection")

public:

	UPROPERTY(Meta = (Dataflowinput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/**
	 * The collection used to transfer sets from.
	 * Connecting a collection containing a set with Input Name (or Name if Input Name is empty) and compatible Group
	 * will transfer the set to the input collection topology.
	 * Note this operation only happens once when the TransferCollection is first connected, or updated.
	 * Changing the InputName or the TransferType will also redo the transfer operation.
	 */
	UPROPERTY(Meta = (DataflowInput))
	FManagedArrayCollection TransferCollection;

	/** The name to give the selection attribute */
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (DataflowOutput))
	FString Name;

	/** The name to populate this set from and override based on Selection Override Type. Name will be used if Input Name is empty.*/
	UPROPERTY(EditAnywhere, Category = "Selection")
	FChaosClothAssetConnectableIStringValue InputName = { TEXT("") };

	/** How to apply this node's Indices onto existing sets. Changing this value will change the output set.
	 *  To change how the node's stored indices are calculated, change the equivalent value on the Selection Tool context.*/
	UPROPERTY(EditAnywhere, Category = "Selection")
	EChaosClothAssetSelectionOverrideType SelectionOverrideType = EChaosClothAssetSelectionOverrideType::ReplaceAll;

	/** The type of element the selection refers to */
	UE_DEPRECATED(5.4, "Use Group instead")
	UPROPERTY()
	EChaosClothAssetSelectionType Type_DEPRECATED = EChaosClothAssetSelectionType::Deprecated;

	/** The type of element the selection refers to */
	UPROPERTY(EditAnywhere, Category = "Selection")
	FChaosClothAssetNodeSelectionGroup Group = {UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D.ToString()};

	/** Selected element indices */
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ClampMin = "0"))
	TSet<int32> Indices;

	/** Indices to remove from the Input selection */
	UPROPERTY(EditAnywhere, Category = "Selection", Meta = (ClampMin = "0", EditCondition = "SelectionOverrideType == EChaosClothAssetSelectionOverrideType::Modify"))
	TSet<int32> RemoveIndices;

	/** The type of element the secondary selection refers to */
	UPROPERTY(EditAnywhere, Category = "Secondary Selection")
	FChaosClothAssetNodeSelectionGroup SecondaryGroup = {UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D.ToString()};

	/** Secondary set of element indices */
	UPROPERTY(EditAnywhere, Category = "Secondary Selection", Meta = (ClampMin = "0"))
	TSet<int32> SecondaryIndices;

	/** Secondary set indices to remove from the Input selection */
	UPROPERTY(EditAnywhere, Category = "Secondary Selection", Meta = (ClampMin = "0", EditCondition = "SelectionOverrideType == EChaosClothAssetSelectionOverrideType::Modify"))
	TSet<int32> RemoveSecondaryIndices;

	/**
	 * The type of transfer used to transfer the sim mesh sets when a TransferCollection is connected.
	 * This property is disabled when no TransferCollection input has been connected.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer", Meta = (EditCondition = "TransferCollectionHash != 0"))
	EChaosClothAssetWeightMapTransferType SimTransferType = EChaosClothAssetWeightMapTransferType::Use2DSimMesh;

	/**
	 * Selections are internally converted to maps in order to do the transfer and then converted back.
	 * This value is used to do the conversion back. Decrease this value to (possibly) expand the converted selection.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection Transfer", Meta = (EditCondition = "TransferCollectionHash != 0", ClampMin = "0", ClampMax = "1"))
	float TransferSelectionThreshold = 0.95f;

	FChaosClothAssetSelectionNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	/** Return a cached array of all the groups used by the input collection during at the time of the latest evaluation. */
	UE_DEPRECATED(5.5, "This function is deprecated and will now return an empty array.")
	const TArray<FName>& GetCachedCollectionGroupNames() const { return CachedCollectionGroupNames; }

	FName CHAOSCLOTHASSETDATAFLOWNODES_API GetInputName(UE::Dataflow::FContext& Context) const;

	// Set Indices based on SelectionOverrideType
	void CHAOSCLOTHASSETDATAFLOWNODES_API SetIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet);
	UE_DEPRECATED(5.6, "Secondary selection sets are no longer supported.")
	void CHAOSCLOTHASSETDATAFLOWNODES_API SetSecondaryIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet);

	void CHAOSCLOTHASSETDATAFLOWNODES_API CalculateFinalSet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const;
	UE_DEPRECATED(5.6, "Secondary selection sets are no longer supported.")
	void CHAOSCLOTHASSETDATAFLOWNODES_API CalculateFinalSecondarySet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const;

private:
	virtual void SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const override;
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	UE_DEPRECATED(5.5, "This function is deprecated and will not be called on selection/deselection.")
	virtual void OnSelected(UE::Dataflow::FContext& /*Context*/) {}
	UE_DEPRECATED(5.5, "This function is deprecated and will not be called on selection/deselection.")
	virtual void OnDeselected() {}
	virtual void Serialize(FArchive& Ar) override;

	TArray<FName> CachedCollectionGroupNames;

	UPROPERTY()
	uint32 TransferCollectionHash = 0;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS  // For EChaosClothAssetSelectionType

