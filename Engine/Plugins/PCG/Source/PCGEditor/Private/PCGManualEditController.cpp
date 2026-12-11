// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGManualEditController.h"

#include "PCGComponent.h"
#include "PCGDebug.h"
#include "PCGEditorModule.h"
#include "PCGGraph.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "SPCGManualEditPanel.h"
#include "Data/PCGBasePointData.h"
#include "DeltaViewportExtensions/PCGDeltaViewportExtensionHelpers.h"
#include "Graph/DataOverride/PCGDataOverrideHelpers.h"
#include "Graph/DataOverride/PCGDataOverridePoints.h"

#include "PrimitiveDrawInterface.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "StaticMeshResources.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

// Keeps the localization keys the actor visualizer used before the controller existed.
#define LOCTEXT_NAMESPACE "PCGComponentVisualizer"

namespace PCG::ComponentVisualizer
{
	bool GEnableCulling = true;
	float GCullingDistance2D = 10000.0f;
	bool GFrustumCulling = true;

	FAutoConsoleVariableRef CVarEnableCulling(
		TEXT("pcg.ComponentVisualizer.EnableCulling"),
		GEnableCulling,
		TEXT("If we should cull the debug meshes based on camera position. Distance can be controlled with 'pcg.ComponentVisualizer.CullingDistance2D'"));

	FAutoConsoleVariableRef CVarCullingDistance2D(
		TEXT("pcg.ComponentVisualizer.CullingDistance2D"),
		GCullingDistance2D,
		TEXT("Culling distance for the debug meshes in 2D based on camera position. 100m by default."));

	FAutoConsoleVariableRef CVarCullingMethod(
		TEXT("pcg.ComponentVisualizer.CullingMethod"),
		GFrustumCulling,
		TEXT("If culling is enabled, can on top of distance culling do a frustum culling. Can cull too much on the edge of the screen."));
}

// @todo_pcg: Revisit making this a user preference instead of a CVar.
static TAutoConsoleVariable<int32> CVarPCGManualEditMeshComplexityThreshold(
	TEXT("pcg.Editor.ManualEdit.MeshComplexityThreshold"),
	1000,
	TEXT("Maximum triangle count for rendering custom debug meshes as wireframe in viewport editing. Meshes exceeding this fall back to the default point mesh."),
	ECVF_Default);

namespace PCG::ManualEdit
{
	int32 FCachedMeshWireframe::GetTriangleCount(const UStaticMesh* InMesh)
	{
		if (!InMesh)
		{
			return 0;
		}

		const FStaticMeshRenderData* RenderData = InMesh->GetRenderData();
		if (!RenderData || RenderData->LODResources.IsEmpty())
		{
			return 0;
		}

		return RenderData->LODResources[0].GetNumTriangles();
	}

	bool FCachedMeshWireframe::TryCache(const UStaticMesh* InMesh)
	{
		const FStaticMeshRenderData* RenderData = InMesh ? InMesh->GetRenderData() : nullptr;
		const FStaticMeshLODResources* LOD = (RenderData && !RenderData->LODResources.IsEmpty()) ? &RenderData->LODResources[0] : nullptr;

		// A mesh rebuild replaces the render data while the mesh pointer stays the same, and the new buffers can reuse the old addresses.
		if (InMesh == Mesh
			&& LOD
			&& PositionBuffer == &LOD->VertexBuffers.PositionVertexBuffer
			&& NumVertices == PositionBuffer->GetNumVertices()
			&& static_cast<int32>(LOD->IndexBuffer.GetNumIndices()) == Indices.Num())
		{
			return IsValid();
		}

		Reset();
		Mesh = InMesh;

		if (!LOD || LOD->IndexBuffer.GetNumIndices() == 0)
		{
			return false;
		}

		LOD->IndexBuffer.GetCopy(Indices);
		PositionBuffer = &LOD->VertexBuffers.PositionVertexBuffer;
		NumVertices = PositionBuffer->GetNumVertices();
		LocalBounds = Mesh->GetBoundingBox();
		return IsValid();
	}

	void FCachedMeshWireframe::Reset()
	{
		Mesh = nullptr;
		Indices.Empty();
		PositionBuffer = nullptr;
		NumVertices = 0;
		LocalBounds = FBox(ForceInit);
	}

	void DrawMeshWireframe(FPrimitiveDrawInterface& PDI, const FTransform& Transform, const FCachedMeshWireframe& Wireframe, const FLinearColor& Color)
	{
		TArray<FVector, TInlineAllocator<256>> TransformedVertices;
		TransformedVertices.SetNumUninitialized(Wireframe.PositionBuffer->GetNumVertices());
		for (uint32 i = 0; i < Wireframe.PositionBuffer->GetNumVertices(); ++i)
		{
			TransformedVertices[i] = Transform.TransformPosition(FVector(Wireframe.PositionBuffer->VertexPosition(i)));
		}

		for (int32 i = 0; i + 2 < Wireframe.Indices.Num(); i += 3)
		{
			const FVector& P0 = TransformedVertices[Wireframe.Indices[i]];
			const FVector& P1 = TransformedVertices[Wireframe.Indices[i + 1]];
			const FVector& P2 = TransformedVertices[Wireframe.Indices[i + 2]];

			PDI.DrawLine(P0, P1, Color, SDPG_World);
			PDI.DrawLine(P1, P2, Color, SDPG_World);
			PDI.DrawLine(P2, P0, Color, SDPG_World);
		}
	}

	namespace ControllerHelpers
	{
		constexpr FLinearColor NoDeltaColor(0.0f, 0.55f, 0.45f, 0.3f);
		constexpr FLinearColor NoDeltaSelectedColor(0.4f, 1.0f, 0.9f, 0.5f);

		FLinearColor GetNoDeltaColor(const bool bIsSelected)
		{
			return bIsSelected ? NoDeltaSelectedColor : NoDeltaColor;
		}

		/** Result of looking up an element's delta state in a collection. */
		struct FDeltaStateResult
		{
			FPCGDeltaKey Key = {};
			IPCGDeltaViewportExtension* Extension = nullptr;
			FConstStructView DeltaView;
		};

		/** Looks up an element's delta in the collection through the extension registry. */
		FDeltaStateResult FindDeltaFromCollection(const FPCGDeltaCollection& Collection, const FTransform& Transform, const FPCGDeltaViewportExtensionRegistry& Registry)
		{
			FDeltaStateResult Result;

			// @todo_pcg: Consider caching the extension and view per DeltaKey to avoid resolving struct types on every lookup.
			Collection.ForEachDelta([&Result, &Transform, &Registry, &Collection](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& DeltaValue) -> bool
			{
				const UScriptStruct* ScriptStruct = DeltaValue.GetScriptStruct();
				IPCGDeltaViewportExtension* Extension = Registry.GetExtension(ScriptStruct);
				if (!Extension)
				{
					return true;
				}

				// A const view lets the extension inspect the delta without a concrete type cast.
				const FConstStructView View(ScriptStruct, DeltaValue.GetMemory());
				if (Extension->MatchesSourceElement(Transform, View, Collection.Settings.SpatialTolerance))
				{
					Result.Key = DeltaKey;
					Result.Extension = Extension;
					Result.DeltaView = View;
					return false;
				}

				return true;
			});

			return Result;
		}

		struct FNodeAndPinFromStack
		{
			const UPCGNode* Node = nullptr;
			const UPCGPin* Pin = nullptr;

			bool IsValid() const { return Node != nullptr && Pin != nullptr; }
		};

		FNodeAndPinFromStack ExtractNodeAndPinFromStack(const FPCGStack& InPinStack)
		{
			FNodeAndPinFromStack Result;

			const TArray<FPCGStackFrame>& Frames = InPinStack.GetStackFrames();
			if (Frames.Num() < 2)
			{
				return Result;
			}

			Result.Node = Frames[Frames.Num() - 2].GetObject_AnyThread<UPCGNode>();
			Result.Pin = Frames.Last().GetObject_AnyThread<UPCGPin>();
			return Result;
		}

		FPCGDeltaCollection* FindOrAddSpatialCollection(FPCGSourceDataContainer& DataContainer, const FPCGSourceDataStorageKey& StorageKey)
		{
			FSharedStruct SharedStruct = DataContainer.GetMutable<FPCGDeltaCollection>(StorageKey);
			if (FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr)
			{
				return Collection;
			}

			FPCGDeltaCollection NewCollection;
			NewCollection.Settings.KeyPolicy = EPCGDataOverrideKeyPolicy::Spatial;
			NewCollection.Settings.KeyTarget = EPCGSpatialKeyTarget::Position;
			NewCollection.Settings.SpatialTolerance = PCG::DataOverride::Constants::SpatialToleranceDefault;
			DataContainer.Store(StorageKey, NewCollection);

			SharedStruct = DataContainer.GetMutable<FPCGDeltaCollection>(StorageKey);
			return SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
		}

		/**
		 * Returns the key of the point delta whose applied position, or else whose original point, is in the same cell as Transform, or an empty key.
		 * Unlike the extension lookups, this does not depend on the node configuration the panel shows.
		 */
		FPCGDeltaKey FindPointDeltaKey(const FPCGDeltaCollection& Collection, const FTransform& Transform)
		{
			using PCG::DataOverride::Keys::ComputePositionHash;

			const double Tolerance = Collection.Settings.SpatialTolerance;
			const FXxHash64 CellHash = ComputePositionHash(Transform.GetLocation(), Tolerance);

			FPCGDeltaKey OverrideMatch;
			FPCGDeltaKey OriginalMatch;
			Collection.ForEachDelta([&OverrideMatch, &OriginalMatch, &CellHash, Tolerance](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& Delta) -> bool
			{
				const FPCGPointDeltaBase* PointDelta = Delta.GetPtr<FPCGPointDeltaBase>();
				if (!PointDelta)
				{
					return true;
				}

				const FPCGPointTransformDelta* TransformDelta = Delta.GetPtr<FPCGPointTransformDelta>();
				// A delta that keeps the position stores an unused override location, so only the original location matches it.
				if (TransformDelta && TransformDelta->bOverridePosition && ComputePositionHash(TransformDelta->TransformOverride.GetLocation(), Tolerance) == CellHash)
				{
					OverrideMatch = DeltaKey;
					return false;
				}

				// An offset point was generated at its original position plus the offset, which is where its spawned object is.
				const FPCGPointTransformOffsetDelta* OffsetDelta = Delta.GetPtr<FPCGPointTransformOffsetDelta>();
				const FVector OffsetLocation = OffsetDelta ? PointDelta->OriginalTransform.GetLocation() + OffsetDelta->TransformOffset.GetLocation() : FVector::ZeroVector;
				if (OffsetDelta && OffsetDelta->bOffsetPosition && ComputePositionHash(OffsetLocation, Tolerance) == CellHash)
				{
					OverrideMatch = DeltaKey;
					return false;
				}

				if (OriginalMatch.Hash == 0 && ComputePositionHash(PointDelta->OriginalTransform.GetLocation(), Tolerance) == CellHash)
				{
					OriginalMatch = DeltaKey;
				}

				return true;
			});

			return OverrideMatch.Hash != 0 ? OverrideMatch : OriginalMatch;
		}

		/** A point added by an insertion delta: the key of that delta and the index of the point in it. */
		struct FInsertedPointRef
		{
			FPCGDeltaKey DeltaKey;
			int32 PointIndex = INDEX_NONE;
		};

		/** Returns the inserted point generated at Transform. No other delta resolves against a point that an insertion adds, so its edits change the insertion. */
		TOptional<FInsertedPointRef> FindInsertedPoint(const FPCGDeltaCollection& Collection, const FTransform& Transform)
		{
			using PCG::DataOverride::Keys::ComputePositionHash;

			const double Tolerance = Collection.Settings.SpatialTolerance;
			const FXxHash64 CellHash = ComputePositionHash(Transform.GetLocation(), Tolerance);

			TOptional<FInsertedPointRef> Result;
			Collection.ForEachDelta([&Result, &CellHash, Tolerance](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& Delta) -> bool
			{
				const FPCGPointInsertionDelta* InsertionDelta = Delta.GetPtr<FPCGPointInsertionDelta>();
				const int32 PointIndex = InsertionDelta ? InsertionDelta->InsertedPoints.IndexOfByPredicate([&CellHash, Tolerance](const FPCGPoint& Point)
				{
					return ComputePositionHash(Point.Transform.GetLocation(), Tolerance) == CellHash;
				}) : INDEX_NONE;

				if (PointIndex != INDEX_NONE)
				{
					Result = FInsertedPointRef{ DeltaKey, PointIndex };
				}

				return !Result.IsSet();
			});

			return Result;
		}

		/**
		 * Finds the delta of the element generated at GeneratedTransform: the one RecordedDelta names if it is still stored, else the one found by position.
		 * Sets at most one of OutInsertedPoint and OutPointDeltaKey.
		 */
		void FindElementDelta(
			const FPCGDeltaCollection& Collection,
			const FPCGManualEditRecordedDelta& RecordedDelta,
			const FTransform& GeneratedTransform,
			TOptional<FInsertedPointRef>& OutInsertedPoint,
			FPCGDeltaKey& OutPointDeltaKey)
		{
			// A delta that the last record moved away from GeneratedTransform no longer matches it by position until the next generation.
			if (const TInstancedStruct<FPCGDeltaBase>* Delta = RecordedDelta.DeltaKey.Hash != 0 ? Collection.Find(RecordedDelta.DeltaKey) : nullptr)
			{
				const FPCGPointInsertionDelta* InsertionDelta = Delta->GetPtr<FPCGPointInsertionDelta>();
				const int32 PointIndex = InsertionDelta ? InsertionDelta->InsertedPoints.IndexOfByPredicate([&RecordedDelta](const FPCGPoint& Point)
				{
					return Point.Transform.Equals(RecordedDelta.InsertedTransform);
				}) : INDEX_NONE;

				if (PointIndex != INDEX_NONE)
				{
					OutInsertedPoint = FInsertedPointRef{ RecordedDelta.DeltaKey, PointIndex };
					return;
				}

				if (!InsertionDelta && Delta->GetPtr<FPCGPointDeltaBase>())
				{
					OutPointDeltaKey = RecordedDelta.DeltaKey;
					return;
				}
			}

			OutInsertedPoint = FindInsertedPoint(Collection, GeneratedTransform);
			if (!OutInsertedPoint.IsSet())
			{
				OutPointDeltaKey = FindPointDeltaKey(Collection, GeneratedTransform);
			}
		}

		/** Returns true if storing NewTransform for the point of ExistingDelta, or for a point without a delta generated at GeneratedTransform, changes nothing. */
		bool IsSameTransform(const TInstancedStruct<FPCGDeltaBase>* ExistingDelta, const FTransform& GeneratedTransform, const FTransform& NewTransform)
		{
			if (!ExistingDelta)
			{
				return NewTransform.Equals(GeneratedTransform);
			}

			const FPCGPointTransformDelta* TransformDelta = ExistingDelta->GetPtr<FPCGPointTransformDelta>();
			const bool bOverridesWholeTransform = TransformDelta && TransformDelta->bOverridePosition && TransformDelta->bOverrideRotation && TransformDelta->bOverrideScale;
			return bOverridesWholeTransform && NewTransform.Equals(TransformDelta->TransformOverride);
		}

		FPCGDeltaCollection* FindMutableCollection(FPCGSourceDataContainer& DataContainer, const FPCGSourceDataStorageKey& StorageKey)
		{
			FSharedStruct SharedStruct = DataContainer.GetMutable<FPCGDeltaCollection>(StorageKey);
			return SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
		}

		TSharedPtr<SPCGManualEditPanel> GetPanel()
		{
			const FPCGEditorModule* EditorModule = FModuleManager::GetModulePtr<FPCGEditorModule>("PCGEditor");
			return EditorModule ? EditorModule->GetManualEditPanel() : nullptr;
		}

		bool IsPanelExternallyControlled()
		{
			const TSharedPtr<SPCGManualEditPanel> Panel = GetPanel();
			return Panel && Panel->GetMode() == EPCGManualEditPanelMode::ExternallyControlled;
		}

		bool IsPanelSource(const IPCGGraphExecutionSource& Source)
		{
			const FPCGEditorModule* EditorModule = FModuleManager::GetModulePtr<FPCGEditorModule>("PCGEditor");
			const IPCGGraphExecutionSource* TrackedSource = EditorModule ? EditorModule->GetManualEditTrackedSource() : nullptr;
			return !TrackedSource || TrackedSource == &Source;
		}
	}
}

FPCGManualEditElementId FPCGManualEditDrawBatch::MakeElementId(const FPCGManualEditDrawElement& Element) const
{
	FPCGManualEditElementId Id;
	Id.PinStack = PinStack;
	Id.DataIndex = Element.DataIndex;
	Id.PointIndex = Element.PointIndex;
	Id.bIsInsertedElement = Element.bIsInsertedElement;
	Id.InsertedDeltaKey = Element.InsertedDeltaKey;
	Id.InsertedElementIndex = Element.InsertedElementIndex;
	return Id;
}

FPCGManualEditController::FPCGManualEditController() = default;

FPCGManualEditController::~FPCGManualEditController()
{
	for (TPair<TWeakObjectPtr<UObject>, FSourceCache>& Entry : SourceCaches)
	{
		TeardownSourceCacheCallbacks(Entry.Value, Entry.Key.Get());
	}
}

FPCGManualEditController* FPCGManualEditController::Get()
{
	const FPCGEditorModule* EditorModule = FModuleManager::GetModulePtr<FPCGEditorModule>("PCGEditor");
	return EditorModule ? EditorModule->GetManualEditController() : nullptr;
}

FPCGManualEditController::FSourceCache* FPCGManualEditController::FindOrCreateSourceCache(IPCGGraphExecutionSource& Source)
{
	const TWeakObjectPtr<UObject> Key(Cast<UObject>(&Source));
	if (FSourceCache* FoundCache = SourceCaches.Find(Key))
	{
		return FoundCache;
	}

	for (auto It = SourceCaches.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			TeardownSourceCacheCallbacks(It.Value(), It.Key().Get());
			It.RemoveCurrent();
		}
	}

	FSourceCache& NewCache = SourceCaches.Add(Key);
	SetupSourceCacheCallbacks(NewCache, Source);
	return &NewCache;
}

void FPCGManualEditController::SetupSourceCacheCallbacks(FSourceCache& Cache, IPCGGraphExecutionSource& Source)
{
	// Only the legacy component notifies its generation and cleanup. The other sources rely on the executed stacks generation.
	UPCGComponent* LegacyComponent = Cast<UPCGComponent>(&Source);
	if (!LegacyComponent)
	{
		return;
	}

	auto MarkDirty = [this](const UPCGComponent* Component)
	{
		if (FSourceCache* Found = SourceCaches.Find(TWeakObjectPtr<UObject>(const_cast<UPCGComponent*>(Component))))
		{
			Found->bDirty = true;
		}
	};

	Cache.GraphGeneratedHandle = LegacyComponent->OnPCGGraphGeneratedDelegate.AddSPLambda(this, MarkDirty);
	Cache.GraphCleanedHandle = LegacyComponent->OnPCGGraphCleanedDelegate.AddSPLambda(this, MarkDirty);
}

void FPCGManualEditController::TeardownSourceCacheCallbacks(FSourceCache& Cache, UObject* SourceObject)
{
	if (UPCGComponent* LegacyComponent = Cast<UPCGComponent>(SourceObject))
	{
		if (Cache.GraphGeneratedHandle.IsValid())
		{
			LegacyComponent->OnPCGGraphGeneratedDelegate.Remove(Cache.GraphGeneratedHandle);
		}

		if (Cache.GraphCleanedHandle.IsValid())
		{
			LegacyComponent->OnPCGGraphCleanedDelegate.Remove(Cache.GraphCleanedHandle);
		}
	}

	Cache.GraphGeneratedHandle.Reset();
	Cache.GraphCleanedHandle.Reset();
}

void FPCGManualEditController::BuildExecutedNodeStacksCache(FSourceCache& Cache, const IPCGGraphExecutionSource& Source)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGManualEditController::BuildExecutedNodeStacksCache);

	Cache.ExecutedNodeStacks.Reset();
	Cache.bDirty = false;

	const FPCGGraphExecutionInspection& Inspection = Source.GetExecutionState().GetInspection();

	Inspection.ForEachExecutedNodeStack(
		[&Cache](const UPCGNode* Node, const TSet<FPCGGraphExecutionInspection::FNodeExecutedNotificationData>& NotificationDataSet)
		{
			FSourceCache::FNodeStacks& Entry = Cache.ExecutedNodeStacks.AddDefaulted_GetRef();
			Entry.Node = Node;
			Entry.Stacks.Reserve(NotificationDataSet.Num());

			for (const FPCGGraphExecutionInspection::FNodeExecutedNotificationData& StackData : NotificationDataSet)
			{
				Entry.Stacks.Add(StackData.Stack);
			}

			return true;
		});
}

void FPCGManualEditController::RefreshExecutedNodeStacks(FSourceCache& Cache, const IPCGGraphExecutionSource& Source)
{
	const IPCGGraphExecutionState& ExecutionState = Source.GetExecutionState();
	if (ExecutionState.IsGenerating())
	{
		return;
	}

	const uint64 CurrentStacksGeneration = ExecutionState.GetInspection().GetExecutedStacksGeneration();
	if (CurrentStacksGeneration != Cache.PreviousStacksGeneration)
	{
		Cache.bDirty = true;
		Cache.PreviousStacksGeneration = CurrentStacksGeneration;
	}

	if (Cache.bDirty)
	{
		BuildExecutedNodeStacksCache(Cache, Source);
	}
}

void FPCGManualEditController::UpdatePanelContext(IPCGGraphExecutionSource& Source)
{
	using namespace PCG::ManualEdit::ControllerHelpers;

	const TSharedPtr<SPCGManualEditPanel> Panel = GetPanel();
	if (!Panel || !IsPanelSource(Source))
	{
		return;
	}

	ActiveEditingNode.Reset();
	CachedDeltaContext.Reset();

	FPCGSourceDataContainer* DataContainer = Source.GetExecutionState().GetSourceDataContainer();
	FSourceCache* Cache = DataContainer ? FindOrCreateSourceCache(Source) : nullptr;
	if (!Cache)
	{
		return;
	}

	ValidateSelection();
	RefreshExecutedNodeStacks(*Cache, Source);
	LastSource = &Source;

	const UPCGNode* PanelActiveNode = Panel->GetActiveNode();
	const FSourceCache::FNodeStacks* Entry = PanelActiveNode ? Cache->ExecutedNodeStacks.FindByPredicate([PanelActiveNode](const FSourceCache::FNodeStacks& Candidate)
	{
		return Candidate.Node.Get() == PanelActiveNode;
	}) : nullptr;
	const TArray<TObjectPtr<UPCGPin>>* Pins = Entry ? PCG::DataOverride::Helpers::GetOverridePins(PanelActiveNode) : nullptr;
	if (!Pins || Pins->IsEmpty() || Entry->Stacks.IsEmpty())
	{
		return;
	}

	const FPCGStack& Stack = Entry->Stacks[0];
	const UPCGPin* PinUsed = (*Pins)[0];
	const FXxHash64 PinOverrideKey = PCG::DataOverride::Helpers::ComputePinOverrideKey(Stack, PanelActiveNode, PinUsed->Properties.Label);
	const FPCGSourceDataStorageKey StorageKey(PCG::DataOverride::Constants::DefaultOverrideLabel, PinOverrideKey.Hash);

	ActiveEditingNode = PanelActiveNode;

	Panel->SetDeltaContext(&Source, StorageKey);
	if (EditTarget.IsSet() && GetSelectedSource() == &Source)
	{
		Panel->SetSelectionState(true, EditTarget->DeltaKey, EditTarget->Transform, EditTarget->SelectedElementIndex, EditTarget->OriginalPointIndex);
	}
	else
	{
		Panel->SetSelectionState(false, FPCGDeltaKey{});
	}

	FPCGStack PinStack = Stack;
	PinStack.PushFrame(PanelActiveNode);
	PinStack.PushFrame(PinUsed);

	CachedDeltaContext.DataContainer = DataContainer;
	CachedDeltaContext.StorageKey = StorageKey;
	CachedDeltaContext.PinStack = MoveTemp(PinStack);
	CachedDeltaContext.Source = &Source;
}

const PCG::ManualEdit::FCachedMeshWireframe* FPCGManualEditController::FindOrCacheWireframe(const UPCGNode& Node)
{
	using namespace PCG::ManualEdit;

	// @todo_pcg: Allow selecting the debug mesh via a attribute selector for the selection proxy.
	const FPCGDebugVisualizationSettings& DebugSettings = Node.GetSettingsInterface()->DebugSettings;
	const UStaticMesh* DebugMesh = DebugSettings.PointMesh.Get();
	if (!DebugMesh)
	{
		if (!CachedDefaultPointMesh.IsValid())
		{
			CachedDefaultPointMesh = Cast<UStaticMesh>(TSoftObjectPtr<UStaticMesh>(PCGDebugVisConstants::DefaultPointMesh).LoadSynchronous());
		}

		DebugMesh = CachedDefaultPointMesh.Get();
	}

	const int32 ComplexityThreshold = CVarPCGManualEditMeshComplexityThreshold.GetValueOnGameThread();
	if (ComplexityThreshold > 0 && FCachedMeshWireframe::GetTriangleCount(DebugMesh) > ComplexityThreshold)
	{
		DebugMesh = CachedDefaultPointMesh.Get();
	}

	if (!DebugMesh)
	{
		return nullptr;
	}

	TUniquePtr<FCachedMeshWireframe>& Wireframe = Wireframes.FindOrAdd(TWeakObjectPtr<const UStaticMesh>(DebugMesh));
	if (!Wireframe)
	{
		Wireframe = MakeUnique<FCachedMeshWireframe>();
	}

	return Wireframe->TryCache(DebugMesh) ? Wireframe.Get() : nullptr;
}

bool FPCGManualEditController::BuildDrawList(IPCGGraphExecutionSource& Source, const FSceneView& View, TArray<FPCGManualEditDrawBatch>& OutBatches)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGManualEditController::BuildDrawList);

	using namespace PCG::ManualEdit;
	using namespace PCG::ManualEdit::ControllerHelpers;

	OutBatches.Reset();

	IPCGGraphExecutionState& ExecutionState = Source.GetExecutionState();
	FPCGSourceDataContainer* DataContainer = ExecutionState.GetSourceDataContainer();
	if (!DataContainer)
	{
		return false;
	}

	const TSharedPtr<SPCGManualEditPanel> Panel = GetPanel();
	const UPCGNode* PanelActiveNode = Panel ? Panel->GetActiveNode() : nullptr;
	const bool bPanelIsExternallyControlled = Panel && Panel->GetMode() == EPCGManualEditPanelMode::ExternallyControlled;

	FSourceCache* Cache = FindOrCreateSourceCache(Source);

	// Other sources running the same graph still draw, but must not overwrite the panel context or the edit cache of the source the panel follows.
	const bool bIsPanelSource = IsPanelSource(Source);

	// These need to be reset each frame. They are members used outside of this scope.
	if (bIsPanelSource)
	{
		ActiveEditingNode.Reset();
		CachedDeltaContext.Reset();
	}

	if (!Cache)
	{
		return false;
	}

	ValidateSelection();

	const FPCGGraphExecutionInspection& Inspection = ExecutionState.GetInspection();

	RefreshExecutedNodeStacks(*Cache, Source);

	if (Cache->ExecutedNodeStacks.IsEmpty())
	{
		return false;
	}

	if (bIsPanelSource)
	{
		LastSource = &Source;
	}

	const FPCGDeltaViewportExtensionRegistry& ExtensionRegistry = FPCGEditorModule::GetConstDeltaViewportExtensionRegistry();

	const bool bEnableCulling = PCG::ComponentVisualizer::GEnableCulling;
	const double CullingDistance2DSquared = PCG::ComponentVisualizer::GCullingDistance2D * PCG::ComponentVisualizer::GCullingDistance2D;
	const bool bFrustumCulling = PCG::ComponentVisualizer::GFrustumCulling;
	const FVector ViewOrigin = View.ViewMatrices.GetViewOrigin();
	const FVector ViewDirection = View.GetViewDirection().GetSafeNormal();
	const FConvexVolume& CullingFrustum = View.GetCullingFrustum();

	auto IsCulled = [bEnableCulling, bFrustumCulling, CullingDistance2DSquared, ViewOrigin, ViewDirection, &CullingFrustum](const FVector& Position)
	{
		if (!bEnableCulling)
		{
			return false;
		}

		const double Dist2D = FVector::DistSquaredXY(ViewOrigin, Position);
		if (Dist2D > CullingDistance2DSquared)
		{
			return true;
		}

		if (ViewDirection.Dot(Position - ViewOrigin) < 0)
		{
			return true;
		}

		return bFrustumCulling && !CullingFrustum.IntersectPoint(Position);
	};

	for (const FSourceCache::FNodeStacks& Entry : Cache->ExecutedNodeStacks)
	{
		const UPCGNode* Node = Entry.Node.Get();
		const UPCGSettingsInterface* NodeSettings = Node ? Node->GetSettingsInterface() : nullptr;
		if (!NodeSettings)
		{
			continue;
		}

		const bool bHasManualEditFlag = NodeSettings->IsTemporaryManualEditingEnabled() || NodeSettings->IsMarkedForManualEditing();
		const bool bIsActiveNode = (Node == PanelActiveNode);
		if (!bIsActiveNode && !(bPanelIsExternallyControlled && bHasManualEditFlag))
		{
			continue;
		}

		FPCGElementPtr Element = Node->GetSettings() ? Node->GetSettings()->GetElement() : nullptr;
		if (!Element)
		{
			continue;
		}

		// Only override pre or post execute.
		const EPCGDataOverridePhase Phase = Element->GetDataOverridePhase();
		if (Phase != EPCGDataOverridePhase::PrepareData && Phase != EPCGDataOverridePhase::PostExecute)
		{
			continue;
		}

		const bool bDrivesPanel = bIsActiveNode && bIsPanelSource;
		if (bDrivesPanel)
		{
			ActiveEditingNode = Node;
		}

		const FCachedMeshWireframe* Wireframe = FindOrCacheWireframe(*Node);
		if (!Wireframe)
		{
			continue;
		}

		const TArray<TObjectPtr<UPCGPin>>& Pins = (Phase == EPCGDataOverridePhase::PrepareData) ? Node->GetInputPins() : Node->GetOutputPins();
		if (Pins.IsEmpty())
		{
			continue;
		}

		for (const FPCGStack& Stack : Entry.Stacks)
		{
			const UPCGPin* PinUsed = Pins[0];
			const FName PinLabel = PinUsed->Properties.Label;

			FPCGSourceDataStorageKey StorageKey(PCG::DataOverride::Constants::DefaultOverrideLabel, PCG::DataOverride::Helpers::ComputePinOverrideKey(Stack, Node, PinLabel).Hash);

			if (bDrivesPanel && Panel)
			{
				Panel->SetDeltaContext(&Source, StorageKey);
				// A selection on another source would point the panel actions of this source at that source's delta.
				if (EditTarget.IsSet() && GetSelectedSource() == &Source)
				{
					Panel->SetSelectionState(true, EditTarget->DeltaKey, EditTarget->Transform, EditTarget->SelectedElementIndex, EditTarget->OriginalPointIndex);
				}
				else
				{
					Panel->SetSelectionState(false, FPCGDeltaKey{});
				}
			}

			FPCGStack PinStack = Stack;
			PinStack.PushFrame(Node);
			PinStack.PushFrame(PinUsed);

			if (bDrivesPanel)
			{
				CachedDeltaContext.DataContainer = DataContainer;
				CachedDeltaContext.StorageKey = StorageKey;
				CachedDeltaContext.PinStack = PinStack;
				CachedDeltaContext.Source = &Source;
			}

			const FConstSharedStruct SharedStruct = DataContainer->Get<FPCGDeltaCollection>(StorageKey);
			const FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<const FPCGDeltaCollection>() : nullptr;
			const TSharedPtr<FPCGInspectionData> InspectionData = Inspection.GetInspectionDataPtr(PinStack);
			if (!InspectionData || !InspectionData->Data)
			{
				continue;
			}

			FPCGManualEditDrawBatch& Batch = OutBatches.AddDefaulted_GetRef();
			Batch.PinStack = PinStack;
			Batch.Wireframe = Wireframe;

			const TArray<FPCGTaggedData>& DataArray = InspectionData->Data->GetAllInputs();

			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGManualEditController::BuildDrawList::PrepareElementsToDraw);
			for (int32 DataIndex = 0; DataIndex < DataArray.Num(); ++DataIndex)
			{
				// @todo_pcg: For now only point data is supported. On a future pass, this should be expanded to include other data types.
				const UPCGBasePointData* BasePointData = Cast<UPCGBasePointData>(DataArray[DataIndex].Data);
				if (!BasePointData)
				{
					continue;
				}

				const TConstPCGValueRange<FTransform> TransformRange = BasePointData->GetConstTransformValueRange();
				Batch.Elements.Reserve(Batch.Elements.Num() + BasePointData->GetNumPoints());
				for (int32 Index = 0; Index < BasePointData->GetNumPoints(); ++Index)
				{
					const FTransform& SourceElementTransform = TransformRange[Index];

					FDeltaStateResult StateResult;
					if (Collection)
					{
						StateResult = FindDeltaFromCollection(*Collection, SourceElementTransform, ExtensionRegistry);
					}

					const bool bHasDelta = StateResult.Key.Hash != 0;
					const bool bIsSelectedDelta = bHasDelta && EditTarget && EditTarget->DeltaKey == StateResult.Key && EditTarget->Stack == PinStack;
					const bool bIsSelectedSource = !bHasDelta && EditTarget && EditTarget->OriginalPointIndex == Index && EditTarget->Stack == PinStack;
					const bool bIsSelected = bIsSelectedDelta || bIsSelectedSource;

					// @todo_pcg: Sync the gizmo after external delta changes, such as a regenerate. Needs an extension method that reads the transform from the delta.

					// The drag preview is drawn in addition to the element at its stored transform.
					if (bIsSelected && EditTarget && EditTarget->bGizmoDragging && ActiveEditingNode.IsValid())
					{
						FPCGManualEditDrawElement& DragElement = Batch.Elements.AddDefaulted_GetRef();
						DragElement.Transform = EditTarget->Transform;
						const IPCGDeltaViewportExtension* DragExtension = EditTarget->ActiveExtension;
						DragElement.Color = DragExtension ? DragExtension->GetDisplayColor(/*bIsSelected=*/true) : GetNoDeltaColor(/*bIsSelected=*/true);
						DragElement.bPickable = false;
					}

					// The extension provides the display transform. Deletions show at the original location.
					const IPCGDeltaViewportExtension* Extension = StateResult.Extension;
					const FTransform Transform = Extension ? Extension->GetDisplayTransform(SourceElementTransform, StateResult.DeltaView) : SourceElementTransform;
					if (IsCulled(Transform.GetLocation()))
					{
						continue;
					}

					FPCGManualEditDrawElement& DrawElement = Batch.Elements.AddDefaulted_GetRef();
					DrawElement.Transform = Transform;
					DrawElement.Color = StateResult.Extension ? StateResult.Extension->GetDisplayColor(bIsSelected) : GetNoDeltaColor(bIsSelected);
					DrawElement.DataIndex = DataIndex;
					DrawElement.PointIndex = Index;
				}

				if (!Collection)
				{
					continue;
				}

				TArray<FInsertedViewportElement> InsertedElements;
				for (const UScriptStruct* DeltaType : ExtensionRegistry.GetRegisteredDeltaTypes())
				{
					IPCGDeltaViewportExtension* Extension = ExtensionRegistry.GetExtension(DeltaType);
					if (!Extension)
					{
						continue;
					}

					InsertedElements.Reset();
					Extension->GetInsertedElements(*Collection, InsertedElements);
					Batch.Elements.Reserve(Batch.Elements.Num() + InsertedElements.Num());

					for (const FInsertedViewportElement& Inserted : InsertedElements)
					{
						if (IsCulled(Inserted.Transform.GetLocation()))
						{
							continue;
						}

						const bool bIsInsertedSelected = EditTarget
							&& EditTarget->ActiveExtension == Extension
							&& EditTarget->DeltaKey == Inserted.DeltaKey
							&& EditTarget->SelectedElementIndex == Inserted.ElementIndex;

						FPCGManualEditDrawElement& DrawElement = Batch.Elements.AddDefaulted_GetRef();
						DrawElement.Transform = Inserted.Transform;
						DrawElement.Color = Extension->GetDisplayColor(bIsInsertedSelected);
						DrawElement.bIsInsertedElement = true;
						DrawElement.InsertedDeltaKey = Inserted.DeltaKey;
						DrawElement.InsertedElementIndex = Inserted.ElementIndex;
					}
				}
			}
		}

		// UserControlled draws a single eligible node. ExternallyControlled iterates them all.
		if (!bPanelIsExternallyControlled)
		{
			break;
		}
	}

	return true;
}

bool FPCGManualEditController::SelectElement(IPCGGraphExecutionSource& Source, const FPCGManualEditElementId& ElementId, const bool bAltDown)
{
	using namespace PCG::DataOverride;
	using namespace PCG::DataOverride::Helpers;
	using namespace PCG::ManualEdit::ControllerHelpers;

	FPCGSourceDataContainer* DataContainer = Source.GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return false;
	}

	const FNodeAndPinFromStack Selected = ExtractNodeAndPinFromStack(ElementId.PinStack);
	if (!Selected.IsValid())
	{
		return false;
	}

	const TSharedPtr<SPCGManualEditPanel> Panel = GetPanel();

	// When the panel is pinned, a click syncs the panel highlight to show which spawner is being edited.
	if (Panel && Panel->GetMode() == EPCGManualEditPanelMode::ExternallyControlled && Panel->GetActiveNode() != Selected.Node)
	{
		Panel->SelectNode(Selected.Node);
	}

	const FName HitPinLabel = Selected.Pin->Properties.Label;
	FPCGStack HitExecutionStack = ElementId.PinStack;
	HitExecutionStack.PopFrame();
	HitExecutionStack.PopFrame();
	const FPCGSourceDataStorageKey StorageKey(Constants::DefaultOverrideLabel, ComputePinOverrideKey(HitExecutionStack, Selected.Node, HitPinLabel).Hash);

	FEditState NewSelection;
	NewSelection.Source = &Source;
	NewSelection.Stack = ElementId.PinStack;
	NewSelection.StorageKey = StorageKey;

	// @todo_pcg: Delegate click handling to extensions to decouple behavior from the visualizer.
	if (ElementId.bIsInsertedElement)
	{
		FPCGDeltaCollection* Collection = FindMutableCollection(*DataContainer, StorageKey);
		if (!Collection)
		{
			return false;
		}

		TInstancedStruct<FPCGDeltaBase>* DeltaInstancedStruct = Collection->Find(ElementId.InsertedDeltaKey);
		if (!DeltaInstancedStruct)
		{
			return false;
		}

		const UScriptStruct* DeltaStructType = DeltaInstancedStruct->GetScriptStruct();
		IPCGDeltaViewportExtension* Extension = FPCGEditorModule::GetMutableDeltaViewportExtensionRegistry().GetExtension(DeltaStructType);
		if (!Extension)
		{
			return false;
		}

		FTransform InsertedTransform = FTransform::Identity;
		TArray<FInsertedViewportElement> InsertedElements;
		Extension->GetInsertedElements(*Collection, InsertedElements);
		for (const FInsertedViewportElement& Inserted : InsertedElements)
		{
			if (Inserted.DeltaKey == ElementId.InsertedDeltaKey && Inserted.ElementIndex == ElementId.InsertedElementIndex)
			{
				InsertedTransform = Inserted.Transform;
				break;
			}
		}

		NewSelection.DeltaKey = ElementId.InsertedDeltaKey;
		NewSelection.bWasInDelta = true;
		NewSelection.Transform = InsertedTransform;
		NewSelection.OriginalTransform = InsertedTransform;
		NewSelection.ActiveExtension = Extension;
		NewSelection.DeltaStructType = DeltaStructType;
		NewSelection.SelectedElementIndex = ElementId.InsertedElementIndex;

		SetSelection(MoveTemp(NewSelection));
		return true;
	}

	const FPCGGraphExecutionInspection& Inspection = Source.GetExecutionState().GetInspection();
	const TSharedPtr<FPCGInspectionData> InspectionData = Inspection.GetInspectionDataPtr(ElementId.PinStack);
	if (!InspectionData || !InspectionData->Data)
	{
		return false;
	}

	const TArray<FPCGTaggedData>& DataArray = InspectionData->Data->GetAllInputs();
	if (!ensure(DataArray.IsValidIndex(ElementId.DataIndex)))
	{
		return false;
	}

	// @todo_pcg: For now only point data is supported. On a future pass, this should be expanded to include other data types.
	const UPCGBasePointData* BasePointData = Cast<UPCGBasePointData>(DataArray[ElementId.DataIndex].Data);
	if (!BasePointData)
	{
		return false;
	}

	const FPCGPointTransform::ConstValueRange TransformRange = BasePointData->GetConstTransformValueRange();
	if (!ensure(TransformRange.IsValidIndex(ElementId.PointIndex)))
	{
		return false;
	}

	const FTransform& CurrentTransform = TransformRange[ElementId.PointIndex];
	FPCGDeltaCollection* Collection = FindMutableCollection(*DataContainer, StorageKey);
	FPCGDeltaKey DeltaKey = {};
	bool bWasInDelta = false;
	FDeltaStateResult StateResult;

	if (Collection)
	{
		StateResult = FindDeltaFromCollection(*Collection, CurrentTransform, FPCGEditorModule::GetConstDeltaViewportExtensionRegistry());
		DeltaKey = StateResult.Key;
		bWasInDelta = (DeltaKey.Hash != 0);
	}

	// Alt+click duplicates the clicked element as an inserted point.
	if (bAltDown)
	{
		Collection = FindOrAddSpatialCollection(*DataContainer, StorageKey);
		check(Collection);

		// The duplicate takes the displayed transform, so a deleted point is copied at its original scale and not at zero scale.
		const FTransform SourceTransform = (StateResult.Extension && StateResult.DeltaView.IsValid())
			? StateResult.Extension->GetDisplayTransform(CurrentTransform, StateResult.DeltaView)
			: CurrentTransform;

		const UScriptStruct* AltDragDeltaType = Panel ? Panel->GetActiveDeltaType() : nullptr;
		IPCGDeltaViewportExtension* AltDragExtension = AltDragDeltaType ? FPCGEditorModule::GetMutableDeltaViewportExtensionRegistry().GetExtension(AltDragDeltaType) : nullptr;
		if (!AltDragExtension)
		{
			return false;
		}

		FScopedTransaction Transaction(LOCTEXT("InsertPointDelta", "PCG Manual Edit: Insert Point"));
		CastChecked<UObject>(&Source)->Modify();

		FPCGDeltaKey InsertionDeltaKey;
		const int32 NewElementIndex = AltDragExtension->OnAltDrag(*Collection, SourceTransform, InsertionDeltaKey);
		if (NewElementIndex == INDEX_NONE)
		{
			return false;
		}

		const TInstancedStruct<FPCGDeltaBase>* FoundDelta = Collection->Find(InsertionDeltaKey);

		NewSelection.DeltaKey = InsertionDeltaKey;
		NewSelection.bWasInDelta = true;
		NewSelection.Transform = SourceTransform;
		NewSelection.OriginalTransform = SourceTransform;
		NewSelection.ActiveExtension = AltDragExtension;
		NewSelection.DeltaStructType = FoundDelta ? FoundDelta->GetScriptStruct() : nullptr;
		NewSelection.SelectedElementIndex = NewElementIndex;
		NewSelection.bModified = true;

		PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(&Source);
		SetSelection(MoveTemp(NewSelection));
		return true;
	}

	// A click on an element whose delta does not use a TRS gizmo selects that delta.
	if (bWasInDelta && StateResult.Extension && !StateResult.Extension->UsesTRSGizmo())
	{
		const FTransform DisplayTransform = StateResult.Extension->GetDisplayTransform(CurrentTransform, StateResult.DeltaView);

		NewSelection.DeltaKey = DeltaKey;
		NewSelection.bWasInDelta = true;
		NewSelection.Transform = DisplayTransform;
		NewSelection.OriginalTransform = DisplayTransform;
		NewSelection.ActiveExtension = StateResult.Extension;
		NewSelection.DeltaStructType = StateResult.DeltaView.GetScriptStruct();
		NewSelection.OriginalPointIndex = ElementId.PointIndex;

		SetSelection(MoveTemp(NewSelection));
		return true;
	}

	IPCGDeltaViewportExtension* DeferredExtension = nullptr;
	const UScriptStruct* DeferredDeltaType = nullptr;

	if (!bWasInDelta)
	{
		Collection = FindOrAddSpatialCollection(*DataContainer, StorageKey);
		check(Collection);

		// The delta is created only on a gizmo drag, the Delete key or the Insert button. The panel's delta type gives the extension for the key.
		FName DeltaName = NAME_None;
		if (const UScriptStruct* DeltaType = Panel ? Panel->GetActiveDeltaType() : nullptr)
		{
			DeferredExtension = FPCGEditorModule::GetMutableDeltaViewportExtensionRegistry().GetExtension(DeltaType);
			DeferredDeltaType = DeltaType;
			if (DeferredExtension)
			{
				DeltaName = DeferredExtension->GetDeltaName();
			}
		}

		bool bSignaturePosition = true;
		bool bSignatureRotation = false;
		bool bSignatureScale = false;
		double SignatureTolerance = Collection->Settings.SpatialTolerance;
		if (const TSharedPtr<const FPCGManualEditNodeConfiguration> NodeConfiguration = Panel ? Panel->GetOrCreateConfigurationForNode(Selected.Node) : nullptr)
		{
			bSignaturePosition = NodeConfiguration->bSignaturePosition;
			bSignatureRotation = NodeConfiguration->bSignatureRotation;
			bSignatureScale = NodeConfiguration->bSignatureScale;
			SignatureTolerance = NodeConfiguration->SignatureTolerance;
		}

		DeltaKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
			CurrentTransform,
			SignatureTolerance,
			bSignaturePosition,
			bSignatureRotation,
			bSignatureScale,
			DeltaName);
	}

	NewSelection.DeltaKey = DeltaKey;
	NewSelection.bWasInDelta = bWasInDelta;
	NewSelection.Transform = CurrentTransform;
	NewSelection.OriginalTransform = CurrentTransform;
	NewSelection.OriginalPointIndex = ElementId.PointIndex;

	if (bWasInDelta && StateResult.Extension)
	{
		NewSelection.ActiveExtension = StateResult.Extension;
		NewSelection.DeltaStructType = StateResult.DeltaView.GetScriptStruct();
	}
	else if (!bWasInDelta)
	{
		NewSelection.bDeltaDeferred = true;
		NewSelection.ActiveExtension = DeferredExtension;
		NewSelection.DeltaStructType = DeferredDeltaType;
	}

	SetSelection(MoveTemp(NewSelection));
	return true;
}

void FPCGManualEditController::SelectDelta(const FPCGDeltaKey& DeltaKey, const int32 ElementIndex)
{
	IPCGGraphExecutionSource* Source = CachedDeltaContext.Source.Get();
	if (!CachedDeltaContext.DataContainer || !Source)
	{
		return;
	}

	FPCGDeltaCollection* Collection = PCG::ManualEdit::ControllerHelpers::FindMutableCollection(*CachedDeltaContext.DataContainer, CachedDeltaContext.StorageKey);
	if (!Collection)
	{
		return;
	}

	TInstancedStruct<FPCGDeltaBase>* DeltaStruct = Collection->Find(DeltaKey);
	if (!DeltaStruct)
	{
		return;
	}

	const UScriptStruct* DeltaStructType = DeltaStruct->GetScriptStruct();
	IPCGDeltaViewportExtension* Extension = FPCGEditorModule::GetMutableDeltaViewportExtensionRegistry().GetExtension(DeltaStructType);
	if (!Extension)
	{
		return;
	}

	FTransform ElementTransform = FTransform::Identity;
	const FConstStructView DeltaView(DeltaStructType, DeltaStruct->GetMemory());

	if (ElementIndex != INDEX_NONE)
	{
		TArray<FInsertedViewportElement> InsertedElements;
		Extension->GetInsertedElements(*Collection, InsertedElements);
		for (const FInsertedViewportElement& Inserted : InsertedElements)
		{
			if (Inserted.DeltaKey == DeltaKey && Inserted.ElementIndex == ElementIndex)
			{
				ElementTransform = Inserted.Transform;
				break;
			}
		}
	}
	else
	{
		// A delta of a single element carries its own transform.
		ElementTransform = Extension->GetDisplayTransform(FTransform::Identity, DeltaView);
	}

	FEditState NewSelection;
	NewSelection.Source = Source;
	NewSelection.Stack = CachedDeltaContext.PinStack;
	NewSelection.StorageKey = CachedDeltaContext.StorageKey;
	NewSelection.DeltaKey = DeltaKey;
	NewSelection.bWasInDelta = true;
	NewSelection.Transform = ElementTransform;
	NewSelection.OriginalTransform = ElementTransform;
	NewSelection.ActiveExtension = Extension;
	NewSelection.DeltaStructType = DeltaStructType;
	NewSelection.SelectedElementIndex = ElementIndex;

	SetSelection(MoveTemp(NewSelection));
}

void FPCGManualEditController::UpdateTransform(const FTransform& NewTransform)
{
	if (FEditState* Selection = EditTarget.GetPtrOrNull())
	{
		Selection->Transform = NewTransform;
		Selection->bGizmoDragging = true;
	}
}

void FPCGManualEditController::EndTransform(const FTransform& FinalTransform)
{
	FEditState* Selection = EditTarget.GetPtrOrNull();
	IPCGGraphExecutionSource* Source = Selection ? Selection->Source.Get() : nullptr;
	if (!Source)
	{
		return;
	}

	Selection->bGizmoDragging = false;
	Selection->Transform = FinalTransform;

	FScopedTransaction Transaction(LOCTEXT("MovePointDelta", "PCG Manual Edit: Move Point"));
	CastChecked<UObject>(Source)->Modify();

	FPCGSourceDataContainer* DataContainer = Source->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	FPCGDeltaCollection* Collection = PCG::ManualEdit::ControllerHelpers::FindMutableCollection(*DataContainer, Selection->StorageKey);

	// The first release of the gizmo stores the deferred delta through the extension.
	if (Selection->bDeltaDeferred && Collection && Selection->ActiveExtension)
	{
		Selection->bDeltaDeferred = false;

		FPCGDeltaCreateContext CreateContext;
		const FVector OriginalLocation = Selection->OriginalTransform.GetLocation();
		CreateContext.SourceBounds = PCG::DeltaViewportExtension::Helpers::MakePointDeltaBounds(*Source, OriginalLocation, Collection->Settings.SpatialTolerance);
		CreateContext.OriginalElementIndex = Selection->OriginalPointIndex;

		Selection->ActiveExtension->CreateNewDelta(Selection->DeltaKey, *Collection, Selection->OriginalTransform, FinalTransform, CreateContext);
	}

	TInstancedStruct<FPCGDeltaBase>* DeltaInstancedStruct = Collection ? Collection->Find(Selection->DeltaKey) : nullptr;
	IPCGDeltaViewportExtension* ActiveExtension = Selection->ActiveExtension;
	if (DeltaInstancedStruct && ActiveExtension && ActiveExtension->ApplyGizmoTransform(FinalTransform, *DeltaInstancedStruct, Selection->SelectedElementIndex))
	{
		Selection->bModified = true;
		PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(Source);
	}
}

bool FPCGManualEditController::HandleKey(const FKey& Key)
{
	if (!EditTarget.IsSet())
	{
		return false;
	}

	for (const FPCGDeltaKeyBinding& Binding : ActiveKeyBindings)
	{
		if (Binding.Key == Key && Binding.Action)
		{
			Binding.Action();
			return true;
		}
	}

	return false;
}

void FPCGManualEditController::RestoreDelta(const FPCGDeltaKey& Key)
{
	IPCGGraphExecutionSource* Source = CachedDeltaContext.Source.Get();
	if (!CachedDeltaContext.DataContainer || !Source)
	{
		return;
	}

	FPCGDeltaCollection* Collection = PCG::ManualEdit::ControllerHelpers::FindMutableCollection(*CachedDeltaContext.DataContainer, CachedDeltaContext.StorageKey);
	if (!Collection)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RestoreDelta", "PCG Manual Edit: Restore Element"));
	CastChecked<UObject>(Source)->Modify();

	if (Collection->Remove(Key))
	{
		if (EditTarget.IsSet() && EditTarget->DeltaKey == Key)
		{
			ResetSelection();
		}

		PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(Source);
	}
}

void FPCGManualEditController::RestoreAllDeltas()
{
	IPCGGraphExecutionSource* Source = CachedDeltaContext.Source.Get();
	if (!CachedDeltaContext.DataContainer || !Source)
	{
		return;
	}

	FPCGDeltaCollection* Collection = PCG::ManualEdit::ControllerHelpers::FindMutableCollection(*CachedDeltaContext.DataContainer, CachedDeltaContext.StorageKey);
	if (!Collection)
	{
		return;
	}

	TArray<FPCGDeltaKey> RestorableKeys;
	const FPCGDeltaViewportExtensionRegistry& Registry = FPCGEditorModule::GetConstDeltaViewportExtensionRegistry();
	for (const UScriptStruct* DeltaType : Registry.GetRegisteredDeltaTypes())
	{
		if (IPCGDeltaViewportExtension* Extension = Registry.GetExtension(DeltaType))
		{
			Extension->CollectRestorableKeys(*Collection, RestorableKeys);
		}
	}

	if (RestorableKeys.IsEmpty())
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RestoreAllElements", "PCG Manual Edit: Restore All Elements"));
	CastChecked<UObject>(Source)->Modify();

	for (const FPCGDeltaKey& Key : RestorableKeys)
	{
		Collection->Remove(Key);
	}

	if (EditTarget.IsSet() && RestorableKeys.Contains(EditTarget->DeltaKey))
	{
		ResetSelection();
	}

	PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(Source);
}

void FPCGManualEditController::RemoveAllDeltas()
{
	// @todo_pcg: Only removes deltas for the active node's storage key. Enumerate all storage keys to clear every edited node.
	if (IPCGGraphExecutionSource* Source = CachedDeltaContext.IsValid() ? CachedDeltaContext.Source.Get() : nullptr)
	{
		FScopedTransaction Transaction(LOCTEXT("RemoveAllElements", "PCG Manual Edit: Remove All Elements"));
		CastChecked<UObject>(Source)->Modify();

		CachedDeltaContext.DataContainer->Remove(CachedDeltaContext.StorageKey);
		PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(Source);
		CachedDeltaContext.Reset();
	}

	ClearSelection();
}

void FPCGManualEditController::RemoveSelectedDeltas()
{
	IPCGGraphExecutionSource* Source = EditTarget.IsSet() ? EditTarget->Source.Get() : nullptr;
	if (!Source)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveSelectedElement", "PCG Manual Edit: Remove Selected Element"));
	CastChecked<UObject>(Source)->Modify();

	FPCGSourceDataContainer* DataContainer = Source->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return;
	}

	if (FPCGDeltaCollection* Collection = PCG::ManualEdit::ControllerHelpers::FindMutableCollection(*DataContainer, EditTarget->StorageKey))
	{
		Collection->Remove(EditTarget->DeltaKey);
	}

	EditTarget.Reset();
	ClearSelection();

	PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(Source);
}

void FPCGManualEditController::ClearSelection()
{
	// A delta stored by the selection but never edited is noise in the collection.
	if (EditTarget.IsSet() && !EditTarget->bWasInDelta && !EditTarget->bModified && !EditTarget->bDeltaDeferred)
	{
		RemoveSelectedDeltas();
	}

	ResetSelection();
}

bool FPCGManualEditController::RecordTransformDelta(
	IPCGGraphExecutionSource& Source,
	const FPCGSourceDataStorageKey& StorageKey,
	const FTransform& GeneratedTransform,
	const FTransform& NewTransform,
	const int32 ElementIndex,
	FPCGManualEditRecordedDelta& InOutRecordedDelta)
{
	using namespace PCG::ManualEdit::ControllerHelpers;
	using PCG::DeltaViewportExtension::Helpers::MakePointDeltaBounds;

	FPCGSourceDataContainer* DataContainer = Source.GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return false;
	}

	// A const lookup, so an edit that changes nothing adds no collection and no undo record.
	const FConstSharedStruct StoredCollection = static_cast<const FPCGSourceDataContainer*>(DataContainer)->Get<FPCGDeltaCollection>(StorageKey);
	const FPCGDeltaCollection* ExistingCollection = StoredCollection.GetPtr<const FPCGDeltaCollection>();
	TOptional<FInsertedPointRef> InsertedPoint;
	FPCGDeltaKey ExistingKey;
	const TInstancedStruct<FPCGDeltaBase>* StoredDelta = nullptr;
	if (ExistingCollection)
	{
		FindElementDelta(*ExistingCollection, InOutRecordedDelta, GeneratedTransform, InsertedPoint, ExistingKey);
		if (InsertedPoint.IsSet())
		{
			const FPCGPointInsertionDelta& Insertion = ExistingCollection->Find(InsertedPoint->DeltaKey)->Get<FPCGPointInsertionDelta>();
			if (Insertion.InsertedPoints[InsertedPoint->PointIndex].Transform.Equals(NewTransform))
			{
				return false;
			}
		}
		else if (ExistingKey.Hash != 0)
		{
			StoredDelta = ExistingCollection->Find(ExistingKey);
		}
	}

	if (!InsertedPoint.IsSet() && IsSameTransform(StoredDelta, GeneratedTransform, NewTransform))
	{
		return false;
	}

	CastChecked<UObject>(&Source)->Modify();

	FPCGDeltaCollection* Collection = FindOrAddSpatialCollection(*DataContainer, StorageKey);
	if (!Collection)
	{
		return false;
	}

	if (InsertedPoint.IsSet())
	{
		Collection->Find(InsertedPoint->DeltaKey)->GetMutable<FPCGPointInsertionDelta>().InsertedPoints[InsertedPoint->PointIndex].Transform = NewTransform;
		InOutRecordedDelta = FPCGManualEditRecordedDelta{ InsertedPoint->DeltaKey, NewTransform };
		DataContainer->MarkDirty();
		return true;
	}

	FTransform OriginalTransform = GeneratedTransform;
	if (TInstancedStruct<FPCGDeltaBase>* ExistingDelta = ExistingKey.Hash != 0 ? Collection->Find(ExistingKey) : nullptr)
	{
		if (FPCGPointTransformDelta* TransformDelta = ExistingDelta->GetMutablePtr<FPCGPointTransformDelta>())
		{
			// The edit sets the whole transform, whatever parts the panel showed when the delta was made.
			TransformDelta->TransformOverride = NewTransform;
			TransformDelta->ElementIndex = ElementIndex;
			TransformDelta->bOverridePosition = true;
			TransformDelta->bOverrideRotation = true;
			TransformDelta->bOverrideScale = true;
			TransformDelta->Bounds = MakePointDeltaBounds(Source, TransformDelta->OriginalTransform.GetLocation(), Collection->Settings.SpatialTolerance);
			InOutRecordedDelta = FPCGManualEditRecordedDelta{ ExistingKey };
			DataContainer->MarkDirty();
			return true;
		}

		// Any other delta of the point is replaced, since a transform delta sets the whole transform.
		OriginalTransform = ExistingDelta->Get<FPCGPointDeltaBase>().OriginalTransform;
		Collection->Remove(ExistingKey);
	}

	const FPCGDeltaKey DeltaKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
		OriginalTransform,
		Collection->Settings.SpatialTolerance,
		/*bPosition=*/true,
		/*bRotation=*/false,
		/*bScale=*/false,
		FPCGPointTransformDelta::GetDeltaNameStatic());

	FPCGPointTransformDelta TransformDelta;
	TransformDelta.OriginalTransform = OriginalTransform;
	TransformDelta.TransformOverride = NewTransform;
	TransformDelta.ElementIndex = ElementIndex;
	TransformDelta.Bounds = MakePointDeltaBounds(Source, OriginalTransform.GetLocation(), Collection->Settings.SpatialTolerance);
	Collection->Add(DeltaKey, TInstancedStruct<FPCGPointTransformDelta>::Make(MoveTemp(TransformDelta)));
	InOutRecordedDelta = FPCGManualEditRecordedDelta{ DeltaKey };

	// A regenerate here would replace the edited element while its edit is still in progress.
	DataContainer->MarkDirty();
	return true;
}

bool FPCGManualEditController::RecordDeletionDelta(
	IPCGGraphExecutionSource& Source,
	const FPCGSourceDataStorageKey& StorageKey,
	const FTransform& GeneratedTransform,
	const int32 ElementIndex,
	const FPCGManualEditRecordedDelta& RecordedDelta)
{
	using namespace PCG::ManualEdit::ControllerHelpers;
	using PCG::DeltaViewportExtension::Helpers::MakePointDeltaBounds;

	FPCGSourceDataContainer* DataContainer = Source.GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return false;
	}

	CastChecked<UObject>(&Source)->Modify();

	FPCGDeltaCollection* Collection = FindOrAddSpatialCollection(*DataContainer, StorageKey);
	if (!Collection)
	{
		return false;
	}

	TOptional<FInsertedPointRef> InsertedPoint;
	FPCGDeltaKey ExistingKey;
	FindElementDelta(*Collection, RecordedDelta, GeneratedTransform, InsertedPoint, ExistingKey);
	if (InsertedPoint.IsSet())
	{
		TArray<FPCGPoint>& InsertedPoints = Collection->Find(InsertedPoint->DeltaKey)->GetMutable<FPCGPointInsertionDelta>().InsertedPoints;
		InsertedPoints.RemoveAt(InsertedPoint->PointIndex);
		if (InsertedPoints.IsEmpty())
		{
			Collection->Remove(InsertedPoint->DeltaKey);
		}

		DataContainer->MarkDirty();
		return true;
	}

	FTransform OriginalTransform = GeneratedTransform;
	if (const TInstancedStruct<FPCGDeltaBase>* ExistingDelta = ExistingKey.Hash != 0 ? Collection->Find(ExistingKey) : nullptr)
	{
		OriginalTransform = ExistingDelta->Get<FPCGPointDeltaBase>().OriginalTransform;
		Collection->Remove(ExistingKey);
	}

	FPCGPointDeletionDelta DeletionDelta;
	DeletionDelta.OriginalTransform = OriginalTransform;
	DeletionDelta.ElementIndex = ElementIndex;
	DeletionDelta.Bounds = MakePointDeltaBounds(Source, OriginalTransform.GetLocation(), Collection->Settings.SpatialTolerance);

	const FPCGDeltaKey DeletionKey = PCG::DataOverride::Keys::FPCGCompositeTransformDeltaKey(
		OriginalTransform,
		Collection->Settings.SpatialTolerance,
		/*bPosition=*/true,
		/*bRotation=*/false,
		/*bScale=*/false,
		FPCGPointDeletionDelta::GetDeltaNameStatic());

	Collection->Add(DeletionKey, TInstancedStruct<FPCGPointDeletionDelta>::Make(MoveTemp(DeletionDelta)));

	DataContainer->MarkDirty();
	return true;
}

void FPCGManualEditController::EndEditing(const IPCGGraphExecutionSource* Source)
{
	const IPCGGraphExecutionSource* EndedSource = Source ? Source : LastSource.Get();

	// Another source may still be in use, so only its own selection and cached context are dropped.
	if (!Source || GetSelectedSource() == Source)
	{
		ActiveKeyBindings.Empty();
		ClearSelection();
	}

	// In ExternallyControlled mode an external owner controls the lifetime of the temporary flags.
	bool bAnyFlagCleared = false;
	const UPCGGraph* PCGGraph = EndedSource ? EndedSource->GetExecutionState().GetGraph() : nullptr;
	if (PCGGraph && !PCG::ManualEdit::ControllerHelpers::IsPanelExternallyControlled())
	{
		for (UPCGNode* Node : PCGGraph->GetNodes())
		{
			UPCGSettingsInterface* Settings = Node ? Node->GetSettingsInterface() : nullptr;
			if (Settings && Settings->IsTemporaryManualEditingEnabled())
			{
				Settings->SetTemporaryManualEditingEnabled(false);
				Node->OnNodeChangedDelegate.Broadcast(Node, EPCGChangeType::Cosmetic);
				bAnyFlagCleared = true;
			}
		}
	}

	// Avoid disrupting the panel's active node state during normal editing.
	if (bAnyFlagCleared)
	{
		if (FPCGEditorModule* EditorModule = FModuleManager::GetModulePtr<FPCGEditorModule>("PCGEditor"))
		{
			EditorModule->UpdateManualEditPanelVisibility();
		}
	}

	if (!Source || LastSource.Get() == Source)
	{
		ActiveEditingNode.Reset();
		CachedDeltaContext.Reset();
		LastSource.Reset();
	}
}

bool FPCGManualEditController::HasSelection() const
{
	return EditTarget.IsSet() && EditTarget->Source.IsValid();
}

IPCGGraphExecutionSource* FPCGManualEditController::GetSelectedSource() const
{
	return EditTarget.IsSet() ? EditTarget->Source.Get() : nullptr;
}

bool FPCGManualEditController::IsSelectionUsingGizmo() const
{
	return HasSelection() && (!EditTarget->ActiveExtension || EditTarget->ActiveExtension->UsesTRSGizmo());
}

FTransform FPCGManualEditController::GetSelectionTransform() const
{
	return EditTarget.IsSet() ? EditTarget->Transform : FTransform::Identity;
}

void FPCGManualEditController::ValidateSelection()
{
	if (!EditTarget.IsSet() || EditTarget->bDeltaDeferred || EditTarget->bGizmoDragging)
	{
		return;
	}

	IPCGGraphExecutionSource* Source = EditTarget->Source.Get();
	const FPCGSourceDataContainer* DataContainer = Source ? Source->GetExecutionState().GetSourceDataContainer() : nullptr;
	if (!DataContainer)
	{
		ResetSelection();
		return;
	}

	// A selection of a source point with no delta has nothing to lose.
	if (!EditTarget->bWasInDelta && !EditTarget->bModified)
	{
		return;
	}

	const FConstSharedStruct SharedStruct = DataContainer->Get<FPCGDeltaCollection>(EditTarget->StorageKey);
	const FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<const FPCGDeltaCollection>() : nullptr;
	if (!Collection || !Collection->Find(EditTarget->DeltaKey))
	{
		ResetSelection();
	}
}

void FPCGManualEditController::SetSelection(FEditState&& NewSelection)
{
	IPCGDeltaViewportExtension* Extension = NewSelection.ActiveExtension;
	EditTarget.Emplace(MoveTemp(NewSelection));
	RefreshKeyBindings(Extension);
	SelectionChangedEvent.Broadcast();
}

void FPCGManualEditController::ResetSelection()
{
	EditTarget.Reset();
	SelectionChangedEvent.Broadcast();
}

void FPCGManualEditController::RefreshKeyBindings(IPCGDeltaViewportExtension* Extension)
{
	ActiveKeyBindings.Empty();

	if (Extension)
	{
		ActiveKeyBindings = Extension->GetKeyBindings();
	}
}

#undef LOCTEXT_NAMESPACE
