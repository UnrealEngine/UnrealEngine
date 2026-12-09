// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdGraph/EdGraphNode.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "Logging/TokenizedMessage.h"

#include "UAFAnimTreeEdGraphNode.generated.h"

#define UE_API UAFANIMNODEUNCOOKEDONLY_API

class UUAFAnimTreeEdGraph;

/** One problem the last compile reported against a node. */
USTRUCT()
struct FUAFAnimTreeNodeMessage
{
	GENERATED_BODY()

	FUAFAnimTreeNodeMessage() = default;

	FUAFAnimTreeNodeMessage(EMessageSeverity::Type InSeverity, FString InMessage)
		: Severity(InSeverity)
		, Message(MoveTemp(InMessage))
	{
	}

	/** An EMessageSeverity::Type. Stored as an int to match UEdGraphNode::ErrorType, since it is not a UENUM. */
	UPROPERTY()
	int32 Severity = EMessageSeverity::Info;

	UPROPERTY()
	FString Message;
};

/**
 * One FUAFAnimNodeDesc in an anim tree graph.
 * The descriptor held on the node is the authoritative authored data (Compilation creates actual NodeDesc hierarchy)
 * Children are not stored on the descriptor, they are stored as pin connections
 */
UCLASS(MinimalAPI)
class UUAFAnimTreeEdGraphNode : public UEdGraphNode
{
	GENERATED_BODY()

public:
	UE_API UUAFAnimTreeEdGraphNode();

	/** Name of anim desc pose output pins */
	static UE_API const FName PosePinName;

	/** The authored descriptor  */
	UPROPERTY(EditAnywhere, Category = "Node", meta = (ExcludeBaseStruct))
	TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> NodeData;

	/** Show all properties inline in node (not just those tagged ShowOnNode) */
	UPROPERTY()
	bool bPropertiesExpanded = false;

	/** The output pin carrying this node's pose. */
	UE_API UEdGraphPin* GetOutputPin() const;

	/** Get the input pin for the named child node entry */
	UE_API UEdGraphPin* GetInputPin(FName EntryName) const;

	/** Gets the input pins in node order: child node entries in property order, then sub tree inputs in bag order. */
	UE_API void GetInputPins(TArray<UEdGraphPin*>& OutPins) const;

	/**
	 * Gets the names of the descriptor's sub tree inputs, in bag order.
	 * A sub tree input is a Parameter variable of type FUAFSubTreeInput on the asset that an Anim Tree, State Tree or Layer Stack node instances.
	 * Each sub tree input gets a pose input pin, like a child node entry.
	 * The node linked to that pin compiles into the parameter's constant.
	 * Resets OutNames first, and leaves it empty when the descriptor has no parameter bindings.
	 */
	UE_API void GetSubTreeInputNames(TArray<FName>& OutNames) const;

	/**
	 * Returns whether Pin is the input pin of a sub tree input rather than of a child node entry.
	 * Returns false for an output pin and for a pin of another node.
	 */
	UE_API bool IsSubTreeInputPin(const UEdGraphPin& Pin) const;

	/**
	 * Clears all child node properties and sub tree input constants from this node's AnimNodeDesc.
	 * Also writes this node's name into the desc (see SyncNodeName).
	 */
	UE_API void SanitizeChildNodeEntries();

	/**
	 * Reconstructs the node when its input pins are out of date.
	 * The input pins are out of date when they no longer match the descriptor's child node entries and sub tree inputs.
	 * This happens, e.g., when the referenced asset gains or loses a sub tree input.
	 * Calls Modify before it reconstructs, and then notifies the graph so that open panels rebuild.
	 * Pins match by name only, so a link on a pin that no longer exists is dropped rather than moved to another pin.
	 * @param	OutDroppedLinks		Receives the names of the linked input pins that the reconstruct removed. May be null.
	 * @return true if the node was reconstructed.
	 */
	UE_API bool SyncInputPins(TArray<FName>* OutDroppedLinks = nullptr);

	/** Writes this node's name into its descriptor's NodeName, as it is whenever the node is made, renamed or edited. */
	void SyncNodeName();

	/**
	 * Replaces the descriptor with the one old content should hold, when it asks to be replaced.
	 *
	 * Runs from PostLoad. A descriptor that lost a pose input reads the link this node still holds on the
	 * pin that input used to create, because a pin outlives the entry that created it.
	 */
	UE_API void UpgradeNodeData();

	/** Flags the graph as needing a rebake and lets the asset auto-recompile if that is enabled. */
	UE_API void MarkGraphModifiedForCompile();

	/**
	 * Brings the descriptor's parameter bindings in line with the Parameter variables of the asset it references.
	 * Does nothing for descriptors without parameter bindings.
	 * Anim Tree, State Tree and Layer Stack nodes have parameter bindings.
	 * A descriptor with a null asset clears its bindings.
	 * Calls Modify before it changes the node, so the change dirties the package, and a transaction around the refresh can undo it.
	 * @param	OutDroppedBindings	Receives the names of the parameters that lost their binding. May be null.
	 * @return true if the bindings changed.
	 */
	bool RefreshParameterBindings(TArray<FName>* OutDroppedBindings = nullptr);

	/**
	 * Refreshes the parameter bindings as RefreshParameterBindings does, but keeps them when the descriptor's asset is null.
	 * A compile can't tell a cleared asset from one that failed to load.
	 * @param	OutDroppedBindings	Receives the names of the parameters that lost their binding. May be null.
	 * @param	OutDroppedPoseLinks	Receives the names of the sub tree inputs whose pin link was dropped, because the parameter no longer exists. May be null.
	 * @return true if the bindings changed.
	 */
	bool RefreshParameterBindingsForCompile(TArray<FName>* OutDroppedBindings = nullptr, TArray<FName>* OutDroppedPoseLinks = nullptr);

	/** The graph this node belongs to. */
	UE_API UUAFAnimTreeEdGraph* GetAnimTreeGraph() const;

	/** The asset this node's descriptor is built around, or null for a descriptor that is not asset backed. */
	UE_API const UObject* GetNodeAsset() const;

	/** Name of the descriptor property holding the node's asset, or NAME_None when the descriptor is not asset backed. */
	UE_API FName GetAssetPropertyName() const;

	/** Whether this node's descriptor is built around an asset */
	UE_API bool IsAssetBacked() const;

	/** Whether an asset backed descriptor wants its asset selector shown in its current state */
	UE_API bool ShowAssetWidget() const;

	/** Problems the last compile reported against this node. Empty means the node is fine. */
	const TArray<FUAFAnimTreeNodeMessage>& GetCompilerMessages() const
	{
		return CompilerMessages;
	}

	/** Records a problem against this node.  Supporting multiple messages (where the base UEdGraphNode only allows one) */
	UE_API void AddCompilerMessage(EMessageSeverity::Type Severity, FString Message);

	/** Drops every recorded problem. Called at the start of each compile. */
	UE_API void ClearCompilerMessages();

	// UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditUndo() override;
	UE_API virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	UE_API virtual void PostRename(UObject* OldOuter, const FName OldName) override;
	UE_API virtual void PostDuplicate(bool bDuplicateForPIE) override;

	// UEdGraphNode interface
	UE_API virtual void AllocateDefaultPins() override;
	UE_API virtual void PostPlacedNewNode() override;
	UE_API virtual void PostPasteNode() override;
	UE_API virtual void ReconstructNode() override;
	UE_API virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	UE_API virtual FText GetTooltipText() const override;
	UE_API virtual FText GetPinDisplayName(const UEdGraphPin* Pin) const override;
	UE_API virtual bool CanDuplicateNode() const override;
	UE_API virtual void PinConnectionListChanged(UEdGraphPin* Pin) override;
	UE_API virtual void AutowireNewNode(UEdGraphPin* FromPin) override;

private:
	/** Mirrors CompilerMessages onto the single message UEdGraphNode understands. */
	void RefreshInheritedCompilerMessage();

	// Gets the names of every input pin the node should have: child node entries, then sub tree inputs.
	void GetInputPinNames(TArray<FName>& OutNames) const;

	// Runs InRefresh on a copy of NodeData, and calls Modify before it replaces NodeData with a changed copy.
	bool RefreshParameterBindingsWith(bool (*InRefresh)(UE::UAF::FUAFAnimNodeDesc&, TArray<FName>*), TArray<FName>* OutDroppedBindings,
		TArray<FName>* OutDroppedPoseLinks = nullptr);

	UPROPERTY()
	TArray<FUAFAnimTreeNodeMessage> CompilerMessages;

	// Set while SyncInputPins reconstructs the node.
	// ReconstructNode then skips carrying a lone unmatched link over to a lone free pin.
	// That carry-over suits a descriptor type change, but here it would move a removed sub tree input's link onto another sub tree input.
	bool bMatchInputPinsByName = false;
};

#undef UE_API
