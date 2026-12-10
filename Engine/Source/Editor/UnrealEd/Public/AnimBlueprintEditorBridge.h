// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

class FText;
class UAnimBlueprint;
class UBlueprint;
class UClass;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;
class UEdGraphSchema;
class UFactory;
class UFunction;
class UPoseWatch;
class USkeletalMesh;
class USkeleton;
struct FBPInterfaceDescription;

/** Classification of a graph within an anim blueprint, mirroring the AnimGraph module's graph class hierarchy. */
enum class EAnimBlueprintGraphKind : uint8
{
	/** Not a graph type owned by the AnimGraph module */
	None,
	AnimGraph,
	StateMachine,
	State,
	TransitionRule,
	Conduit,
	BlendSpace,
	BlendSpaceSample,
	CustomTransition,
};

/**
 * Bridge to the anim-blueprint editor functionality that UnrealEd and Kismet need by symbol.
 * Implemented and registered by the AnimGraph module.
 */
class IAnimBlueprintEditorBridge
{
public:
	virtual ~IAnimBlueprintEditorBridge() = default;

	/** Creates a new animation graph (UAnimationGraph / UAnimationGraphSchema) named GraphName inside InBlueprint. */
	virtual UEdGraph* CreateAnimationGraph(UBlueprint* InBlueprint, FName GraphName) = 0;

	/** Promotes any linked-input-pose nodes in the graph from their interface override state. */
	virtual void PromoteInterfaceLinkedInputPoseNodes(UEdGraph* InInterfaceGraph) = 0;

	virtual void ConformAnimLayersByGuid(const UAnimBlueprint* InAnimBlueprint, const FBPInterfaceDescription& CurrentInterfaceDesc) = 0;

	virtual void ConformAnimGraphToInterface(UBlueprint* InBlueprint, UEdGraph& InGraph, UFunction* InFunction) = 0;

	/** Handles old anim blueprints (transition graphs with the wrong schema, missing/superfluous anim graph). */
	virtual void UpdateOutOfDateAnimBlueprint(UAnimBlueprint* InAnimBlueprint) = 0;

	/** Sets the layer group on an animation graph's root node; no-op for non-animation graphs. */
	virtual void SetAnimationGraphLayerGroup(UEdGraph* InGraph, const FText& InGroupName) = 0;

	/** True if the graph is a UAnimationGraph (or subclass). */
	virtual bool IsAnimationGraph(const UEdGraph* InGraph) = 0;

	virtual EAnimBlueprintGraphKind GetGraphKind(const UEdGraph* InGraph) = 0;

	/** True if the schema class is an animation graph schema or the animation state machine schema. */
	virtual bool IsAnimBlueprintGraphSchemaClass(const UClass* InSchemaClass) = 0;

	/** True if the schema instance is an animation state machine schema. */
	virtual bool IsAnimationStateMachineSchema(const UEdGraphSchema* InSchema) = 0;

	/** Watchability of a pin owned by an anim-graph-schema node; unset if the pin's schema is not an animation graph schema. */
	virtual TOptional<bool> CanWatchAnimGraphPin(const UBlueprint* InBlueprint, const UEdGraphPin* InPin, const TArray<FName>& InPathToProperty) = 0;

	/** Returns the node if it is an anim graph node, otherwise nullptr. */
	virtual const UEdGraphNode* GetAnimGraphNode(const UEdGraphNode* InNode) = 0;

	/** If the graph is a state machine graph, outputs its owning state machine node (may be null) and returns true. */
	virtual bool GetStateMachineDuplicationNode(const UEdGraph* InGraph, UEdGraphNode*& OutOwnerNode) = 0;

	/** Removes a pose watch whose node is an anim graph node; broadcasts AnimationEditorUtils::OnPoseWatchesChanged */
	virtual void RemovePoseWatch(UPoseWatch* PoseWatch, UAnimBlueprint* AnimBlueprintIfKnown) = 0;

	/** Creates a UAnimBlueprintFactory (owned by the AnimGraph module) with the target skeleton and preview mesh preset. */
	virtual UFactory* CreateAnimBlueprintFactory(USkeleton* InTargetSkeleton, USkeletalMesh* InPreviewSkeletalMesh) = 0;
};

UNREALED_API void SetAnimBlueprintEditorBridge(IAnimBlueprintEditorBridge* InBridge);

/** Returns the registered bridge, loading the AnimGraph module (which registers it) if needed. Can be null only during engine shutdown. */
UNREALED_API IAnimBlueprintEditorBridge* GetAnimBlueprintEditorBridge();
