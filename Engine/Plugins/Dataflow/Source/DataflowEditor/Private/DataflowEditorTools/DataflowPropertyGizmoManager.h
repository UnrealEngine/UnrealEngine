// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractiveGizmo.h"
#include "DataflowPropertyGizmoManager.generated.h"

#define UE_API DATAFLOWEDITOR_API

class UCombinedTransformGizmo;
class UDataflowEdNode;
class UInteractiveToolManager;
class UTransformProxy;

/**
 * Manages viewport gizmos for UPROPERTY-annotated properties on a selected dataflow node.
 *
 * Node authors opt in by adding meta=(GizmoType="Translate"|"Rotate"|"Scale"|"Transform") to a UPROPERTY.
 * When a node is selected in the graph, Setup() creates one gizmo per annotated property.
 * Gizmo manipulations write back to the node property and invalidate the node for re-evaluation.
 *
 * Example usage in a node struct:
 *   UPROPERTY(EditAnywhere, Category="Transform", meta=(GizmoType="Translate"))
 *   FVector Origin = FVector::ZeroVector;
 *
 *   UPROPERTY(EditAnywhere, Category="Transform", meta=(GizmoType="Rotate"))
 *   FQuat Orientation = FQuat::Identity;
 */
UCLASS(MinimalAPI)
class UDataflowPropertyGizmoManager : public UObject
{
	GENERATED_BODY()

public:

	/** Create gizmos for all GizmoType-annotated properties on the given node. Call when a node is selected. */
	UE_API void Setup(UInteractiveToolManager* ToolManager, UDataflowEdNode* EdNode);

	/** Destroy all active gizmos. Call when the node is deselected or the editor closes. */
	UE_API void Teardown(UInteractiveToolManager* ToolManager);

	/** Sync gizmo world transforms to match the current node property values.
	 *  Call after an external property edit (e.g. via the details panel). */
	UE_API void SyncGizmosFromNodeProperties();

	bool HasActiveGizmos() const { return TransformProxies.Num() > 0; }

private:

	/** Parallel-array entry tying a reflected property to its gizmo/proxy indices. */
	struct FPropertyGizmoEntry
	{
		FProperty* Property = nullptr;
		int32 ArrayIndex = INDEX_NONE;
	};

	FTransform ReadPropertyAsTransform(const FProperty* Property, const void* NodeMemory) const;
	void WriteTransformToProperty(const FProperty* Property, void* NodeMemory, const FTransform& NewTransform) const;

	static ETransformGizmoSubElements GizmoTypeStringToSubElements(const FString& GizmoTypeStr);
	static bool IsPropertyEditable(const FProperty* Property, const UScriptStruct* ScriptStruct, const void* NodeMemory);

	void OnEndTransformEdit(UTransformProxy* Proxy);

	TArray<FPropertyGizmoEntry> PropertyEntries;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTransformProxy>> TransformProxies;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UCombinedTransformGizmo>> TransformGizmos;

	TWeakObjectPtr<UDataflowEdNode> TrackedEdNode;
};

#undef UE_API
