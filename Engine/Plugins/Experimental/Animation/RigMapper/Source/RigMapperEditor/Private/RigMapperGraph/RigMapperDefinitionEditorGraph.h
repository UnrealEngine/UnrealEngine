// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "RigMapperDefinitionEditorGraph.generated.h"

#define UE_API RIGMAPPEREDITOR_API

enum class ERigMapperFeatureType : uint8;
class URigMapperDefinitionEditorGraphNode;
class URigMapperDefinition;
class UEdGraphNode_Comment;

DECLARE_MULTICAST_DELEGATE(FOnGraphStructureUpdated);
DECLARE_MULTICAST_DELEGATE(FOnDefinitionDirtyStateChanged);
DECLARE_DELEGATE_OneParam(FOnFocusNodeRequested, URigMapperDefinitionEditorGraphNode*);

/**
 * 
 */
UCLASS(MinimalAPI)
class URigMapperDefinitionEditorGraph : public UEdGraph
{
	GENERATED_UCLASS_BODY()

public:
	UE_API void Initialize(URigMapperDefinition* InDefinition);
	UE_API virtual void PostEditUndo() override;
	
	FOnGraphStructureUpdated OnGraphStructureUpdated;
	/** Broadcast when the graph starts or stops holding changes that have not been applied to the definition. */
	FOnDefinitionDirtyStateChanged OnDefinitionDirtyStateChanged;
	FOnFocusNodeRequested OnFocusNodeRequested;

	/**
	 * Applies graph nodes state to the definition this graph was initialized with, discarding its
	 * previous state.
	 * Intended to call only on save and close so it does not call Modify() in order not to dirty the state of Definition again.
	 * If needed elsewhere, in order to preserve the undo stack, call Modify outside this method.
	 */
	UE_API void ApplyToDefinition();

	/**
	 * Applies graph nodes state to an arbitrary target definition, discarding its previous state.
	 *
	 * Added for the cross-rig live preview (see FRigMapperPreviewViewModel::RefreshFromGraph): while the
	 * asset editor is open, the graph is ahead of whatever was last saved to WeakDefinition's asset, and
	 * the preview must never write into that live asset outside of an explicit save. Passing a
	 * transient scratch definition here compiles the CURRENT, possibly-unsaved graph state without
	 * touching the saved one. The no-arg overload above is exactly this call targeting WeakDefinition.
	 */
	UE_API void ApplyToDefinition(URigMapperDefinition* InTargetDefinition);
	UE_API void RebuildGraph();

	/**
	 * Brings the graph back in sync with the definition when its content changed outside the graph
	 * (bake, JSON import) since the graph was last built or applied. No-op when the content hash
	 * matches. If current graph content already matches the definition, only the sync baseline changes.
	 * When the graph holds unapplied edits AND the definition changed, the graph is kept and a warning
	 * is logged (see HasSyncConflictWithDefinition) - the caller resolves the conflict explicitly.
	 * Only with no unapplied edits does this fall through to a full RebuildGraph (node positions are
	 * not preserved).
	 */
	UE_API void SyncGraphFromDefinition();

	/**
	 * True when the definition changed outside this graph (bake, JSON import) while the graph holds
	 * unapplied edits of its own. SyncGraphFromDefinition refuses to rebuild in that state - the
	 * definition would silently discard artist work; the caller must resolve the conflict explicitly.
	 * Pure: no pin resolution, no baseline update, no package dirtied.
	 */
	UE_API bool HasSyncConflictWithDefinition() const;
	void RequestRefreshLayout(bool bInRefreshLayout) { bRefreshLayout = bInRefreshLayout; }
	bool NeedsRefreshLayout() const { return bRefreshLayout; }

	/**
	 * True while the graph holds changes ApplyToDefinition has not yet written to the asset definition.
	 * The runtime processor evaluates the definition, so this is exactly the state a Blueprint-like
	 * compile/dirty indicator should surface.
	 */
	bool IsDefinitionOutOfSync() const { return bDefinitionOutOfSync; }

	/** Marks the graph as holding unapplied changes. No-op while RebuildGraph is constructing nodes. */
	UE_API void MarkDefinitionOutOfSync();

	/**
	 * Recomputes the out-of-sync flag by compiling the current graph into a transient definition
	 * and comparing its content hash to SyncedDefinitionContentHash. The transactional flag cannot
	 * be trusted after save: ApplyToDefinition clears it without Modify(), so undo of a later edit
	 * would restore Applied while the graph no longer matches the saved definition.
	 */
	UE_API void RecomputeDefinitionOutOfSync();

	UE_API void LayoutNodes() const;
	
	URigMapperDefinition* GetDefinition() const { return WeakDefinition.Get(); };

	void GetExistingNodeNames(const ERigMapperFeatureType InNodeType, TArray<FString>& OutExistingNames);

	UE_API URigMapperDefinitionEditorGraphNode* CreateGraphNode(const ERigMapperFeatureType InNodeType, UEdGraphPin* InFromPin, const FVector2f& InLocation, bool bSelectNewNode = true, const FString InDesiredNodeName = TEXT(""));

	/**
	 * Deletes the given nodes the same way the graph editor does: schema neighbour cleanup,
	 * DestroyNode, maps, unapplied flag. Comments do not mark the definition out of sync.
	 */
	UE_API void RemoveNodes(const TArray<UEdGraphNode*>& InNodes);
	UE_API TArray<URigMapperDefinitionEditorGraphNode*> GetNodesByName(const TArray<FString>& Inputs, const TArray<FString>& Features, const TArray<FString>& Outputs, const TArray<FString>& NullOutputs) const;
	/** Retrieves first feature node that matches the InNodeName (assumes node names are unique and includes input nodes) */
	UE_API URigMapperDefinitionEditorGraphNode* FindFeatureNodeByName(const FString& InNodeName);
	/** Retrieves first output node that matches the InNodeName (assumes output node names are unique and includes nulloutput nodes) */
	UE_API URigMapperDefinitionEditorGraphNode* FindOutputNodeByName(const FString& InNodeName);
	/** Retrieves all names of requested type nodes */
	UE_API TArray<FString> GetNodesByType(ERigMapperFeatureType InNodeType) const;
	/** Updates the key in the node map when the node is renamed (assumes new name is unique) */
	UE_API bool UpdateNodeNameInMap(const FString& InOldName, const FString& InNewName, const ERigMapperFeatureType InNodeType);
	/** Removes node from the map when deleted */
	UE_API bool RemoveNodeFromMap(const FString& InNodeName, const ERigMapperFeatureType InNodeType);
	/** Rebuilds node map from graph nodes **/
	UE_API void RebuildNodeMaps();
	/**
	 * Inputs compile in Nodes order (see ConstructNodes). Graphs saved before inputs were constructed
	 * first can hold them output-first; while the graph is in sync its input names match the definition,
	 * so this moves input nodes into definition order within their existing Nodes slots. No-op otherwise.
	 */
	UE_API void NormalizeInputNodeOrder();
	/** Gets the next available node position. Input types are placed in the input column; all other types in the output column. */
	UE_API FVector2D GetNextNodeSlotPosition(ERigMapperFeatureType InNodeType) const;
	/** Gets the position for the next node below the given node **/
	UE_API FVector2D GetNextNodeSlotPositionFromNode(const URigMapperDefinitionEditorGraphNode* InNode) const;

private:
	/** Advances the nontransactional sync baseline only when both current representations already agree. */
	bool TryReconcileMatchingDefinition();
	UE_API void ConstructNodes();
	/** Removes every node built from the definition; graph-only comment boxes are kept. */
	UE_API void RemoveDefinitionNodes();
	/**
	 * Definition nodes each comment encloses: the nodes recorded by the last RebuildGraph when there are any,
	 * otherwise those whose center lies inside the comment box.
	 */
	TArray<TPair<UEdGraphNode_Comment*, TArray<UEdGraphNode*>>> CollectCommentContents() const;
	UE_API URigMapperDefinitionEditorGraphNode* ConstructGraphNode(const FString& NodeName, const ERigMapperFeatureType NodeType);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructGraphNodesRec(URigMapperDefinition* Definition, const FString& InNodeName, bool bIsOutputNode);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructOutputNode(URigMapperDefinition* Definition, const FString& NodeName);
	UE_API URigMapperDefinitionEditorGraphNode* ConstructFeatureNode(URigMapperDefinition* Definition, const FString& NodeName);
	static UE_API void LinkGraphNodes(URigMapperDefinitionEditorGraphNode* InNode, URigMapperDefinitionEditorGraphNode* OutNode);
	UE_API void LayoutNodeRec(URigMapperDefinitionEditorGraphNode* InNode, double InputsWidth, double PosY, TArray<URigMapperDefinitionEditorGraphNode*>& LayedOutNodes) const;
	
	void AddNodeToMap(const ERigMapperFeatureType NodeType, const FString& NodeName, URigMapperDefinitionEditorGraphNode* Node);

private:
	TWeakObjectPtr<URigMapperDefinition> WeakDefinition;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> InputNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> SDKNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> WSNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> MultiplyNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> MathNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> OutputNodes;
	TMap<FString, URigMapperDefinitionEditorGraphNode*> NullOutputNodes;

	bool bRefreshLayout = false;

	using FRebuiltNodeKey = TPair<ERigMapperFeatureType, FString>;
	/** Nodes (by type and name) each comment enclosed before RebuildGraph recreated them; consumed by the next layout. */
	mutable TMap<TWeakObjectPtr<UEdGraphNode_Comment>, TArray<FRebuiltNodeKey>> RebuiltCommentContents;

	/**
	 * True while the graph holds changes ApplyToDefinition has not yet written to the asset definition.
	 * Serialized (not transactional) so a conflict save - a package written with an unapplied graph
	 * next to an externally changed definition - still reports unapplied work after reload; without
	 * it, the first SyncGraphFromDefinition would rebuild from the definition and discard that work.
	 * Save clears it without Modify(), so undo recomputes it from content rather than restoring a
	 * snapshot (see RecomputeDefinitionOutOfSync).
	 */
	UPROPERTY(NonTransactional)
	bool bDefinitionOutOfSync = false;

	/** Set while RebuildGraph constructs nodes so construction-time pin links are not read as user edits. */
	bool bIsRebuildingGraph = false;

	UE_API void SetDefinitionOutOfSync(bool bOutOfSync);

	/**
	 * Content hash of the definition the graph is currently in sync with
	 * (see URigMapperDefinition::ComputeContentHash). Updated by RebuildGraph, SyncGraphFromDefinition
	 * and ApplyToDefinition on the asset definition. Zero on old assets, which forces one harmless
	 * resync the first time they are opened after this was introduced.
	 */
	UPROPERTY(NonTransactional)
	uint32 SyncedDefinitionContentHash = 0;
};

#undef UE_API
