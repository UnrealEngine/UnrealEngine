// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGGraphExecutionStateInterface.h"
#include "DeltaViewportExtensions/PCGDeltaViewportExtension.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Graph/PCGStackContext.h"

#include "Delegates/Delegate.h"
#include "InputCoreTypes.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakInterfacePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FPositionVertexBuffer;
class FPrimitiveDrawInterface;
class FSceneView;
class UPCGNode;
class UStaticMesh;

namespace PCG::ComponentVisualizer
{
	extern bool GEnableCulling;
	extern float GCullingDistance2D;
	extern bool GFrustumCulling;
}

namespace PCG::ManualEdit
{
	/** Index and position buffers of a debug mesh, drawn as a wireframe for every element of a node. */
	struct FCachedMeshWireframe
	{
		const UStaticMesh* Mesh = nullptr;
		TArray<uint32> Indices;
		const FPositionVertexBuffer* PositionBuffer = nullptr;
		uint32 NumVertices = 0;
		FBox LocalBounds = FBox(ForceInit);

		bool IsValid() const { return Mesh && PositionBuffer && !Indices.IsEmpty(); }

		/** Returns the triangle count of the mesh's LOD 0, or 0 if the mesh has no valid render data. */
		static int32 GetTriangleCount(const UStaticMesh* InMesh);

		bool TryCache(const UStaticMesh* InMesh);
		void Reset();
	};

	PCGEDITOR_API void DrawMeshWireframe(FPrimitiveDrawInterface& PDI, const FTransform& Transform, const FCachedMeshWireframe& Wireframe, const FLinearColor& Color);
}

/** Names one element drawn by Manual Edit: a point of the inspected data, or an element inserted by a delta. */
struct FPCGManualEditElementId
{
	FPCGStack PinStack;
	int32 DataIndex = INDEX_NONE;
	int32 PointIndex = INDEX_NONE;

	bool bIsInsertedElement = false;
	FPCGDeltaKey InsertedDeltaKey;
	int32 InsertedElementIndex = INDEX_NONE;
};

struct FPCGManualEditDrawElement
{
	FTransform Transform = FTransform::Identity;
	FLinearColor Color = FLinearColor::White;
	int32 DataIndex = INDEX_NONE;
	int32 PointIndex = INDEX_NONE;

	bool bIsInsertedElement = false;
	FPCGDeltaKey InsertedDeltaKey;
	int32 InsertedElementIndex = INDEX_NONE;

	/** The gizmo preview drawn during a drag cannot be clicked. */
	bool bPickable = true;
};

/** The delta a record call last changed for one element. Delta keys outlive edits and undo, so the next record of that element finds its delta by key. */
struct FPCGManualEditRecordedDelta
{
	FPCGDeltaKey DeltaKey;

	/** The transform written to the element when DeltaKey names an insertion delta. Removing another inserted element shifts indices, so the element is found by it. */
	FTransform InsertedTransform = FTransform::Identity;
};

/** Elements of one pin stack, all drawn with the same wireframe. */
struct FPCGManualEditDrawBatch
{
	FPCGStack PinStack;
	const PCG::ManualEdit::FCachedMeshWireframe* Wireframe = nullptr;
	TArray<FPCGManualEditDrawElement> Elements;

	PCGEDITOR_API FPCGManualEditElementId MakeElementId(const FPCGManualEditDrawElement& Element) const;
};

/**
 * Manual Edit logic shared by every viewport front end: the point and delta lookups, the edit selection and the delta writes.
 * Works on any execution source. Front ends own the drawing, the picking and the gizmo.
 */
class FPCGManualEditController : public TSharedFromThis<FPCGManualEditController>
{
public:
	FPCGManualEditController();
	~FPCGManualEditController();

	FPCGManualEditController(const FPCGManualEditController&) = delete;
	FPCGManualEditController& operator=(const FPCGManualEditController&) = delete;

	/** Returns the controller owned by the PCG editor module, or nullptr if the module is not loaded. */
	PCGEDITOR_API static FPCGManualEditController* Get();

	/**
	 * Refreshes the source's executed stacks, pushes its edit context to the panel and fills the elements visible from View. Call once per frame per view.
	 * Returns true if Source has executed nodes, even when no element is visible.
	 */
	PCGEDITOR_API bool BuildDrawList(IPCGGraphExecutionSource& Source, const FSceneView& View, TArray<FPCGManualEditDrawBatch>& OutBatches);

	/** Pushes the edit context of the panel's active node on Source to the panel, as BuildDrawList does, for front ends that draw no elements. */
	PCGEDITOR_API void UpdatePanelContext(IPCGGraphExecutionSource& Source);

	/** Selects a clicked element. With bAltDown, inserts a copy of a source point at click time. Returns true if the click was handled. */
	PCGEDITOR_API bool SelectElement(IPCGGraphExecutionSource& Source, const FPCGManualEditElementId& ElementId, bool bAltDown);

	/** Selects an existing delta, as the panel lists do. ElementIndex picks one element of an insertion delta. */
	PCGEDITOR_API void SelectDelta(const FPCGDeltaKey& DeltaKey, int32 ElementIndex = INDEX_NONE);

	/** Moves the selection preview during a drag. Writes nothing until EndTransform. */
	PCGEDITOR_API void UpdateTransform(const FTransform& NewTransform);

	/** Writes the final transform of a drag into the delta collection, in one undo transaction. */
	PCGEDITOR_API void EndTransform(const FTransform& FinalTransform);

	/** Runs the active extension's binding for Key. Returns true if a binding ran. */
	PCGEDITOR_API bool HandleKey(const FKey& Key);

	PCGEDITOR_API void RestoreDelta(const FPCGDeltaKey& Key);
	PCGEDITOR_API void RestoreAllDeltas();

	/** Removes every delta of the active node's collection. */
	PCGEDITOR_API void RemoveAllDeltas();
	PCGEDITOR_API void RemoveSelectedDeltas();

	/** Drops the selection. A delta created by the selection but never edited is removed. */
	PCGEDITOR_API void ClearSelection();

	/**
	 * Stores NewTransform as the transform delta of the point last generated at GeneratedTransform, in the StorageKey collection of Source.
	 * Joins the caller's transaction and does not regenerate. Returns true if a delta changed, and then sets InOutRecordedDelta to it.
	 */
	PCGEDITOR_API bool RecordTransformDelta(
		IPCGGraphExecutionSource& Source,
		const FPCGSourceDataStorageKey& StorageKey,
		const FTransform& GeneratedTransform,
		const FTransform& NewTransform,
		int32 ElementIndex,
		FPCGManualEditRecordedDelta& InOutRecordedDelta);

	/** Stores a deletion delta for the point last generated at GeneratedTransform, as RecordTransformDelta does, and drops its transform delta. */
	PCGEDITOR_API bool RecordDeletionDelta(
		IPCGGraphExecutionSource& Source,
		const FPCGSourceDataStorageKey& StorageKey,
		const FTransform& GeneratedTransform,
		int32 ElementIndex,
		const FPCGManualEditRecordedDelta& RecordedDelta);

	/** Ends editing of Source, or of the last drawn source if Source is null. Clears the temporary editing flags unless the panel is externally controlled. */
	PCGEDITOR_API void EndEditing(const IPCGGraphExecutionSource* Source);

	PCGEDITOR_API bool HasSelection() const;

	/** Returns the source of the current selection, or nullptr. */
	PCGEDITOR_API IPCGGraphExecutionSource* GetSelectedSource() const;

	/** Returns true if the selection is moved with a transform gizmo. */
	PCGEDITOR_API bool IsSelectionUsingGizmo() const;

	/** Returns the world transform of the selection, or identity if there is none. */
	PCGEDITOR_API FTransform GetSelectionTransform() const;

	/** Broadcast after the selection is set, replaced or cleared. Front ends rebuild their gizmo from it. */
	FSimpleMulticastDelegate& OnSelectionChanged() { return SelectionChangedEvent; }

private:
	/** Executed stacks of one source, rebuilt when its executed stacks generation changes. */
	struct FSourceCache
	{
		struct FNodeStacks
		{
			TWeakObjectPtr<const UPCGNode> Node;
			TArray<FPCGStack> Stacks;
		};

		FDelegateHandle GraphGeneratedHandle;
		FDelegateHandle GraphCleanedHandle;

		uint64 PreviousStacksGeneration = 0;
		bool bDirty = true;

		TArray<FNodeStacks> ExecutedNodeStacks;
	};

	/** Delta collection of the active node, resolved during BuildDrawList for the panel actions. */
	struct FCachedDeltaContext
	{
		FPCGSourceDataContainer* DataContainer = nullptr;
		FPCGSourceDataStorageKey StorageKey;
		FPCGStack PinStack;
		TWeakInterfacePtr<IPCGGraphExecutionSource> Source;

		bool IsValid() const { return DataContainer != nullptr && Source.IsValid(); }
		void Reset() { *this = {}; }
	};

	/** The selected element, its delta and the extension that edits it. */
	struct FEditState
	{
		TWeakInterfacePtr<IPCGGraphExecutionSource> Source;
		FPCGStack Stack;
		FPCGSourceDataStorageKey StorageKey;
		FPCGDeltaKey DeltaKey;
		bool bWasInDelta = false;
		FTransform Transform;
		FTransform OriginalTransform;

		bool bModified = false;

		/** Gates the drag preview. */
		bool bGizmoDragging = false;

		/** The delta is only stored on the first release of the gizmo. */
		bool bDeltaDeferred = false;

		/** Null while a deferred delta has no extension yet. */
		IPCGDeltaViewportExtension* ActiveExtension = nullptr;

		const UScriptStruct* DeltaStructType = nullptr;

		/** Element of an insertion delta. */
		int32 SelectedElementIndex = INDEX_NONE;

		/** Point index in the source data when the element was selected. */
		int32 OriginalPointIndex = INDEX_NONE;
	};

	FSourceCache* FindOrCreateSourceCache(IPCGGraphExecutionSource& Source);
	void SetupSourceCacheCallbacks(FSourceCache& Cache, IPCGGraphExecutionSource& Source);
	void TeardownSourceCacheCallbacks(FSourceCache& Cache, UObject* SourceObject);
	void BuildExecutedNodeStacksCache(FSourceCache& Cache, const IPCGGraphExecutionSource& Source);

	/** Rebuilds the executed stacks of Cache when the executed stacks generation of Source changed. Waits while Source generates. */
	void RefreshExecutedNodeStacks(FSourceCache& Cache, const IPCGGraphExecutionSource& Source);

	/** Returns the cached wireframe of the node's debug mesh, falling back to the default point mesh. */
	const PCG::ManualEdit::FCachedMeshWireframe* FindOrCacheWireframe(const UPCGNode& Node);

	/** Drops the selection if its delta left the container, as an undo can do. */
	void ValidateSelection();

	void SetSelection(FEditState&& NewSelection);
	void ResetSelection();
	void RefreshKeyBindings(IPCGDeltaViewportExtension* Extension);

	TOptional<FEditState> EditTarget;
	FCachedDeltaContext CachedDeltaContext;
	TWeakObjectPtr<const UPCGNode> ActiveEditingNode;
	TWeakInterfacePtr<IPCGGraphExecutionSource> LastSource;

	TArray<FPCGDeltaKeyBinding> ActiveKeyBindings;

	TMap<TWeakObjectPtr<UObject>, FSourceCache> SourceCaches;
	/** Draw batches point at these entries, so each one keeps its address while the map grows. */
	TMap<TWeakObjectPtr<const UStaticMesh>, TUniquePtr<PCG::ManualEdit::FCachedMeshWireframe>> Wireframes;
	TWeakObjectPtr<UStaticMesh> CachedDefaultPointMesh;

	FSimpleMulticastDelegate SelectionChangedEvent;
};
