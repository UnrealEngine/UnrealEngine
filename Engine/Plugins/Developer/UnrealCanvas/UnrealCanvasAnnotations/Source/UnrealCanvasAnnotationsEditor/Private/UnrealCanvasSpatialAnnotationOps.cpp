// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationOps.h"
#include "UnrealCanvasSpatialAnnotationActor.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "UnrealCanvasSpatialAnnotationRegistry.h"
#include "UnrealCanvasSpatialAnnotationsSettings.h"

#include "Editor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/World.h"
#include "LevelEditorViewport.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "SceneView.h"
#include "Selection.h"
#include "UObject/Package.h"
#include "SceneCaptureService.h"
#include "UnrealCanvasGBufferCapture.h"
#include "JsonDomBuilder.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ScopedTransaction.h"
#include "Engine/Engine.h"
#include "Misc/ScopeExit.h"

#define LOCTEXT_NAMESPACE "UnrealCanvasSpatialAnnotation"

DEFINE_STAT(STAT_UnrealCanvasAnnotationTickGather);
DEFINE_STAT(STAT_UnrealCanvasAnnotationGather);
DEFINE_STAT(STAT_UnrealCanvasAnnotationsFound);

namespace UnrealCanvasSpatialAnnotation
{
	FGroupState& GroupState()
	{
		static FGroupState State;
		return State;
	}

	// ActiveGroup is stamped onto new annotations, so a hidden one makes the next annotation invisible.
	void ReconcileActiveGroup(FGroupState& State)
	{
		const int32 ActiveIdx = static_cast<int32>(State.ActiveGroup);
		if (ActiveIdx >= 0 && ActiveIdx < UnrealCanvasAnnotationGroups::Count && State.Visible[ActiveIdx])
		{
			return;
		}
		for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
		{
			if (State.Visible[i])
			{
				State.ActiveGroup = static_cast<EUnrealCanvasAnnotationGroup>(i);
				return;
			}
		}
		// Nothing visible: leave ActiveGroup alone -- the caller must show something before annotating.
	}

	void IsolateAnnotationGroup(int32 GroupNumber)
	{
		FGroupState& State = GroupState();
		for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
		{
			State.Visible[i] = (i + 1 == GroupNumber);
		}
		ReconcileActiveGroup(State);
	}

	void SetAllAnnotationGroupsVisible(bool bVisible)
	{
		FGroupState& State = GroupState();
		for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
		{
			State.Visible[i] = bVisible;
		}
		ReconcileActiveGroup(State);
	}

	void SetVisibleAnnotationGroups(const TArray<int32>& GroupNumbers)
	{
		FGroupState& State = GroupState();
		for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
		{
			State.Visible[i] = GroupNumbers.Contains(i + 1);
		}
		ReconcileActiveGroup(State);
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	void CollectAnnotations(UWorld* World, TArray<UUnrealCanvasSpatialAnnotationComponent*>& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvasAnnotationGather);
		SCOPE_CYCLE_COUNTER(STAT_UnrealCanvasAnnotationGather);

		// The editor points the world context at a level before InitWorld creates its subsystems, and a
		// viewport repaint in that window reaches the label draw.
		if (!World || !World->IsInitialized())
		{
			return;
		}
		if (UUnrealCanvasSpatialAnnotationRegistry* Registry = World->GetSubsystem<UUnrealCanvasSpatialAnnotationRegistry>())
		{
			Registry->GetAnnotations(Out);
		}
	}

	UUnrealCanvasSpatialAnnotationComponent* FindAnnotationById(UWorld* World, const FGuid& Id)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (C && C->Id == Id)
			{
				return C;
			}
		}
		return nullptr;
	}

	int32 AllocateObjectId(UWorld* World)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		TSet<int32> Used;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (C && C->ObjectId > 0)
			{
				Used.Add(C->ObjectId);
			}
		}
		int32 Candidate = 1;
		while (Used.Contains(Candidate))
		{
			++Candidate;
		}
		return Candidate;
	}

	void EnsureObjectIdsAssigned(UWorld* World)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		EnsureObjectIdsAssigned(All);
	}

	void EnsureObjectIdsAssigned(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All)
	{
		TSet<int32> Used;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (C && C->ObjectId > 0)
			{
				Used.Add(C->ObjectId);
			}
		}
		int32 Next = 1;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (C && C->ObjectId <= 0)
			{
				while (Used.Contains(Next))
				{
					++Next;
				}
				C->ObjectId = Next;
				Used.Add(Next);
			}
		}
	}

	FVector DefaultSpawnLocation(FLevelEditorViewportClient* ViewportClient)
	{
		FLevelEditorViewportClient* VC = ViewportClient ? ViewportClient : GCurrentLevelEditingViewportClient;
		if (VC && VC->IsPerspective())
		{
			return VC->GetViewLocation() + VC->GetViewRotation().Vector() * 300.0f;
		}
		return FVector::ZeroVector;
	}

	void AssignStencilId(UUnrealCanvasSpatialAnnotationComponent* C)
	{
		AActor* Owner = C ? C->GetOwner() : nullptr;
		if (!Owner)
		{
			return;
		}
		const int32 StencilId = (C->RenderPath == EUnrealCanvasAnnotationRenderPath::SceneStencil)
			? UnrealCanvasAnnotationGroups::StencilValue(C->Group)
			: 0;
		TInlineComponentArray<UPrimitiveComponent*> Primitives(Owner);
		for (UPrimitiveComponent* Primitive : Primitives)
		{
			// Free to call every tick: both setters early-out on an unchanged value.
			if (Primitive)
			{
				Primitive->SetRenderCustomDepth(true);
				Primitive->SetCustomDepthStencilValue(StencilId);
			}
		}
	}

	void ClearStencilId(AActor* Owner)
	{
		if (!Owner)
		{
			return;
		}
		TInlineComponentArray<UPrimitiveComponent*> Primitives(Owner);
		for (UPrimitiveComponent* Primitive : Primitives)
		{
			if (Primitive)
			{
				Primitive->SetRenderCustomDepth(false);
				Primitive->SetCustomDepthStencilValue(0);
			}
		}
	}

	void EnsureStencilIdsAssigned(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All)
	{
		// Re-derived every tick so a Group change in the details panel updates the stencil id.
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			AssignStencilId(C);
		}
	}

	void BuildAnnotationStencilColorMap(UWorld* World, TArray<FUnrealCanvasStencilColorEntry>& Out)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		BuildAnnotationStencilColorMap(All, Out);
	}

	void BuildAnnotationStencilColorMap(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All, TArray<FUnrealCanvasStencilColorEntry>& Out)
	{
		Out.Reset();

		const bool bAnnotatedAlwaysOnTop = GetDefault<UUnrealCanvasSpatialAnnotationsSettings>()->bAnnotatedAlwaysOnTop;
		bool  GroupUsed[UnrealCanvasAnnotationGroups::Count]    = {};
		float GroupOpacity[UnrealCanvasAnnotationGroups::Count];
		for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i) { GroupOpacity[i] = 0.6f; }

		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (!C || C->RenderPath != EUnrealCanvasAnnotationRenderPath::SceneStencil)
			{
				continue;
			}
			const int32 GroupIndex = static_cast<int32>(C->Group);
			if (GroupIndex < 0 || GroupIndex >= UnrealCanvasAnnotationGroups::Count)
			{
				continue;
			}
			if (!GroupUsed[GroupIndex])
			{
				GroupUsed[GroupIndex]    = true;
				GroupOpacity[GroupIndex] = FMath::Clamp(C->FillOpacity, 0.0f, 1.0f);
			}
		}

		const FGroupState& GroupStateRef = GroupState();
		for (int32 GroupIndex = 0; GroupIndex < UnrealCanvasAnnotationGroups::Count; ++GroupIndex)
		{
			if (!GroupUsed[GroupIndex])
			{
				continue;
			}
			const EUnrealCanvasAnnotationGroup Group = static_cast<EUnrealCanvasAnnotationGroup>(GroupIndex);
			const FColor GroupColor = UnrealCanvasAnnotationGroups::GroupColorSRGB(Group);
			FUnrealCanvasStencilColorEntry Entry;
			Entry.StencilId    = static_cast<uint8>(UnrealCanvasAnnotationGroups::StencilValue(Group));
			Entry.R            = GroupColor.R;
			Entry.G            = GroupColor.G;
			Entry.B            = GroupColor.B;
			Entry.bVisible     = GroupStateRef.Visible[GroupIndex];
			Entry.bAlwaysOnTop = bAnnotatedAlwaysOnTop;
			Entry.Opacity      = GroupOpacity[GroupIndex];
			Out.Add(Entry);
		}
	}

	UUnrealCanvasSpatialAnnotationComponent* AnnotateExistingActor(AActor* Target, const FString& Prompt, const FLinearColor& Color, bool bShowLabel)
	{
		if (!Target)
		{
			return nullptr;
		}

		UUnrealCanvasSpatialAnnotationComponent* C = Target->FindComponentByClass<UUnrealCanvasSpatialAnnotationComponent>();
		// Re-annotating keeps the persistence the annotation was created with; only a new one reads the setting.
		const bool bPersist = C ? !IsAnnotationTransient(C) : ShouldPersistNewAnnotations();

		// A scratch annotation must leave the level it is borrowing clean, undirtied included.
		Target->Modify(/*bAlwaysMarkDirty*/ bPersist);

		if (!C)
		{
			C = NewObject<UUnrealCanvasSpatialAnnotationComponent>(
				Target, NAME_None, bPersist ? RF_Transactional : (RF_Transactional | RF_Transient));
			if (!C)
			{
				return nullptr;
			}
			if (USceneComponent* Root = Target->GetRootComponent())
			{
				C->SetupAttachment(Root);
			}
			C->RegisterComponent();
			if (!Target->GetInstanceComponents().Contains(C))
			{
				Target->AddInstanceComponent(C);
			}
		}

		// The actor's Modify above does not snapshot the component, so re-annotating would not undo.
		C->Modify(/*bAlwaysMarkDirty*/ bPersist);
		C->Prompt      = Prompt;
		C->bShowLabel  = bShowLabel;
		C->Group      = GroupState().ActiveGroup;
		C->ApplyGroupColor();
		C->RenderPath = EUnrealCanvasAnnotationRenderPath::SceneStencil;
		if (C->ObjectId <= 0)
		{
			C->ObjectId = AllocateObjectId(Target->GetWorld());
		}
		AssignStencilId(C);

		if (bPersist)
		{
			Target->MarkPackageDirty();
		}
		return C;
	}

	static int32 ApplyToSelectedActors(const FString& Prompt, bool bShowLabel, const FText& TransactionLabel)
	{
		if (!GEditor)
		{
			return 0;
		}
		USelection* Selection = GEditor->GetSelectedActors();
		if (!Selection)
		{
			return 0;
		}
		TArray<AActor*> Selected;
		Selection->GetSelectedObjects<AActor>(Selected);
		if (Selected.Num() == 0)
		{
			return 0;
		}
		const FScopedTransaction Transaction(TransactionLabel);
		int32 Count = 0;
		for (AActor* A : Selected)
		{
			if (!A || A->IsA(AUnrealCanvasSpatialAnnotationActor::StaticClass()))
			{
				continue;
			}
			if (AnnotateExistingActor(A, Prompt, FLinearColor::White, bShowLabel))
			{
				++Count;
			}
		}
		if (Count > 0 && GEditor)
		{
			GEditor->NoteSelectionChange();
		}
		return Count;
	}

	int32 AnnotateSelectedActors(UWorld* World, const FString& Prompt, const FLinearColor& Color)
	{
		return ApplyToSelectedActors(Prompt, /*bShowLabel*/ true, LOCTEXT("AnnotateSelected", "Annotate Selected Actors"));
	}

	int32 TagSelectedActors(UWorld* World)
	{
		return ApplyToSelectedActors(FString(), /*bShowLabel*/ false, LOCTEXT("TagSelected", "Tag Selected Actors"));
	}

	bool RemoveAnnotation(UUnrealCanvasSpatialAnnotationComponent* C)
	{
		if (!C)
		{
			return false;
		}
		// Removing scratch work must no more dirty the level than adding it did, and both DestroyActor
		// and DestroyComponent dirty unconditionally -- so the flag is restored rather than withheld.
		const bool bPersisted = !IsAnnotationTransient(C);
		UPackage* OwnerPackage = C->GetOwner() ? C->GetOwner()->GetPackage() : nullptr;
		const bool bWasDirty = OwnerPackage && OwnerPackage->IsDirty();
		ON_SCOPE_EXIT
		{
			if (!bPersisted && OwnerPackage && !bWasDirty)
			{
				OwnerPackage->SetDirtyFlag(false);
			}
		};

		// A custom-placed annotation owns its actor; one on an existing actor must undo its stencil.
		if (AUnrealCanvasSpatialAnnotationActor* Proxy = Cast<AUnrealCanvasSpatialAnnotationActor>(C->GetOwner()))
		{
			Proxy->SetFlags(RF_Transactional);
			Proxy->Modify(/*bAlwaysMarkDirty*/ bPersisted);
			// Destroy() does not deselect, and a second Remove Selected would report them removed again.
			if (GEditor)
			{
				GEditor->SelectActor(Proxy, /*bInSelected*/ false, /*bNotify*/ false);
			}
			return Proxy->Destroy();
		}
		if (AActor* Owner = C->GetOwner())
		{
			Owner->Modify(/*bAlwaysMarkDirty*/ bPersisted);
			ClearStencilId(Owner);
			C->DestroyComponent();
			if (bPersisted)
			{
				Owner->MarkPackageDirty();
			}
			return true;
		}
		C->DestroyComponent();
		return true;
	}

	int32 DestroyAllAnnotations(UWorld* World)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		if (All.Num() == 0)
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("ClearAnnotations", "Clear Unreal Canvas Annotations"));
		int32 Count = 0;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (RemoveAnnotation(C))
			{
				++Count;
			}
		}
		// RemoveAnnotation deselects without notifying, so a batch costs one refresh, not one each.
		if (Count > 0 && GEditor)
		{
			GEditor->NoteSelectionChange();
		}
		return Count;
	}

	static int32 RemoveAnnotationsFromActors(UWorld* World, TConstArrayView<AActor*> Actors, const FText& TransactionLabel)
	{
		// Gather first: removing a proxy destroys the actor being iterated, and may destroy a sibling.
		TArray<TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>> Doomed;
		for (AActor* A : Actors)
		{
			// A null World removes nothing, not everything.
			if (!A || !World || A->GetWorld() != World)
			{
				continue;
			}
			TInlineComponentArray<UUnrealCanvasSpatialAnnotationComponent*> Components(A);
			for (UUnrealCanvasSpatialAnnotationComponent* C : Components)
			{
				if (C)
				{
					Doomed.Add(C);
				}
			}
		}
		if (Doomed.Num() == 0)
		{
			return 0;
		}

		const FScopedTransaction Transaction(TransactionLabel);
		int32 Count = 0;
		for (const TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>& Weak : Doomed)
		{
			if (RemoveAnnotation(Weak.Get()))
			{
				++Count;
			}
		}
		// RemoveAnnotation deselects without notifying, so a batch costs one refresh, not one each.
		if (Count > 0 && GEditor)
		{
			GEditor->NoteSelectionChange();
		}
		return Count;
	}

	int32 RemoveAnnotationsFromActors(UWorld* World, TConstArrayView<AActor*> Actors)
	{
		return RemoveAnnotationsFromActors(World, Actors, LOCTEXT("RemoveActorAnnotations", "Remove Unreal Canvas Annotations From Actors"));
	}

	int32 RemoveAnnotationsFromSelectedActors(UWorld* World)
	{
		if (!GEditor)
		{
			return 0;
		}
		USelection* Selection = GEditor->GetSelectedActors();
		if (!Selection)
		{
			return 0;
		}
		TArray<AActor*> Selected;
		Selection->GetSelectedObjects<AActor>(Selected);
		// The selection is global; the World check inside scopes it.
		return RemoveAnnotationsFromActors(World, Selected, LOCTEXT("RemoveSelectedAnnotations", "Remove Unreal Canvas Annotations From Selection"));
	}

	int32 PersistAnnotations(UWorld* World)
	{
		if (!World)
		{
			return 0;
		}
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		if (All.Num() == 0)
		{
			return 0;
		}

		const FScopedTransaction Transaction(LOCTEXT("PersistAnnotations", "Persist Unreal Canvas Annotations"));
		int32 Count = 0;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (!C)
			{
				continue;
			}
			AActor* Owner = C->GetOwner();
			// Already committed ones would only be re-dirtied for no state change.
			if (!Owner || !IsAnnotationTransient(C))
			{
				continue;
			}

			if (AUnrealCanvasSpatialAnnotationActor* Proxy = Cast<AUnrealCanvasSpatialAnnotationActor>(Owner))
			{
				Proxy->Modify();
				Proxy->ClearFlags(RF_Transient);
				Proxy->SetFlags(RF_Transactional);
				Proxy->SetListedInSceneOutliner(true);
				TInlineComponentArray<UActorComponent*> Comps(Proxy);
				for (UActorComponent* Comp : Comps)
				{
					if (Comp)
					{
						Comp->ClearFlags(RF_Transient);
						Comp->SetFlags(RF_Transactional);
					}
				}
				Proxy->MarkPackageDirty();
			}
			else
			{
				Owner->Modify();
				C->ClearFlags(RF_Transient);
				C->SetFlags(RF_Transactional);
				if (!Owner->GetInstanceComponents().Contains(C))
				{
					Owner->AddInstanceComponent(C);
				}
				Owner->MarkPackageDirty();
			}
			++Count;
		}

		if (Count > 0 && GEngine)
		{
			GEngine->BroadcastLevelActorListChanged();
		}
		return Count;
	}

	bool ShouldPersistNewAnnotations()
	{
		return GetDefault<UUnrealCanvasSpatialAnnotationsSettings>()->bPersistNewAnnotationsToLevel;
	}

	bool IsAnnotationTransient(const UUnrealCanvasSpatialAnnotationComponent* C)
	{
		const AActor* Owner = C ? C->GetOwner() : nullptr;
		if (!Owner)
		{
			return false;
		}
		// A proxy is transient with the actor it owns; on an existing actor only the component is ours.
		return Owner->IsA<AUnrealCanvasSpatialAnnotationActor>()
			? Owner->HasAnyFlags(RF_Transient)
			: C->HasAnyFlags(RF_Transient);
	}

	static int32 GTransientAnnotationCount = 0;

	void RefreshTransientAnnotationCount(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All)
	{
		int32 Count = 0;
		for (const UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (IsAnnotationTransient(C))
			{
				++Count;
			}
		}
		GTransientAnnotationCount = Count;
	}

	int32 TransientAnnotationCount()
	{
		return GTransientAnnotationCount;
	}

	// Components lifted off their owners by the last Scrub, in the order they were lifted.
	static TArray<TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>> GScrubbedForSave;
	static int32 GScrubDepth = 0;

	void ScrubTransientAnnotationsForSave(UWorld* World)
	{
		// A One File Per Actor save brackets the world save inside itself, so restoring on the inner
		// pair would put the stencil back before the actor packages are written. Only the outermost wins.
		if (GScrubDepth++ > 0)
		{
			return;
		}
		GScrubbedForSave.Reset();
		if (!World)
		{
			return;
		}
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			AActor* Owner = C ? C->GetOwner() : nullptr;
			// A transient proxy actor is skipped by the save wholesale, so only annotated actors need this.
			if (!Owner || !IsAnnotationTransient(C) || Owner->IsA<AUnrealCanvasSpatialAnnotationActor>())
			{
				continue;
			}
			Owner->RemoveInstanceComponent(C);
			// bRenderCustomDepth/CustomDepthStencilValue live on the SAVED actor's meshes, so a scratch
			// annotation would otherwise leave its stencil baked into the level.
			ClearStencilId(Owner);
			GScrubbedForSave.Add(C);
		}
	}

	void RestoreTransientAnnotationsAfterSave()
	{
		GScrubDepth = FMath::Max(0, GScrubDepth - 1);
		if (GScrubDepth > 0)
		{
			return;
		}
		// Deliberately unfiltered by world: during a sublevel save AActor::GetWorld() reports the
		// PERSISTENT world, so a world check here would skip -- and then discard -- every entry.
		for (const TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>& Weak : GScrubbedForSave)
		{
			UUnrealCanvasSpatialAnnotationComponent* C = Weak.Get();
			AActor* Owner = C ? C->GetOwner() : nullptr;
			if (!Owner)
			{
				continue;
			}
			Owner->AddInstanceComponent(C);
			AssignStencilId(C);
		}
		GScrubbedForSave.Reset();
	}

	void ReconcileAbandonedSaveScrub()
	{
		// A failed autosave returns between the two external-actor broadcasts, so the Post half never
		// fires and the depth would stay up, silently disabling scrubbing. The gather tick cannot run
		// mid-save, so any depth still standing when it does belongs to an abandoned bracket.
		if (GScrubDepth == 0)
		{
			return;
		}
		GScrubDepth = 1;
		RestoreTransientAnnotationsAfterSave();
	}

	void CollectProxyInstances(UWorld* World, TArray<FUnrealCanvasProxyInstance>& Out, bool bShowInViewport)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		CollectProxyInstances(All, Out, bShowInViewport);
	}

	void CollectProxyInstances(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All, TArray<FUnrealCanvasProxyInstance>& Out, bool bShowInViewport)
	{
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (!C || C->RenderPath != EUnrealCanvasAnnotationRenderPath::ProxyPass)
			{
				continue;
			}
			{
				// Out of range is skipped, not just hidden: it would land as the white fallback.
				const int32 GroupIdx = static_cast<int32>(C->Group);
				if (GroupIdx < 0 || GroupIdx >= UnrealCanvasAnnotationGroups::Count || !GroupState().Visible[GroupIdx])
				{
					continue;
				}
			}
			AUnrealCanvasSpatialAnnotationActor* Actor = Cast<AUnrealCanvasSpatialAnnotationActor>(C->GetOwner());
			if (!Actor || !Actor->ProxyMesh)
			{
				continue;
			}
			Actor->ProxyMesh->SetRenderInMainPass(false);

			FBufferRHIRef ProxyPositionVB;
			FBufferRHIRef ProxyIndexBuffer;
			uint32 ProxyNumVertices = 0;
			uint32 ProxyNumIndices  = 0;
			if (const UStaticMesh* StaticMesh = Actor->ProxyMesh->GetStaticMesh())
			{
				if (const FStaticMeshRenderData* RenderData = StaticMesh->GetRenderData())
				{
					if (RenderData->LODResources.Num() > 0)
					{
						// Co-own the LOD0 GPU buffers (ref-held) rather than caching a raw
						// FStaticMeshLODResources*, which would dangle if the user-swappable proxy mesh is
						// GC'd / streamed before the render-thread draw. Read on the game thread — safe for the
						// non-streaming meshes used as proxies (a streamable proxy would need a render-command grab).
						const FStaticMeshLODResources& LOD = RenderData->LODResources[0];
						ProxyPositionVB  = LOD.VertexBuffers.PositionVertexBuffer.VertexBufferRHI;
						ProxyIndexBuffer = LOD.IndexBuffer.IndexBufferRHI;
						ProxyNumVertices = LOD.VertexBuffers.PositionVertexBuffer.GetNumVertices();
						ProxyNumIndices  = LOD.IndexBuffer.GetNumIndices();
					}
				}
			}
			if (!ProxyPositionVB.IsValid() || !ProxyIndexBuffer.IsValid() || ProxyNumVertices < 3 || ProxyNumIndices < 3)
			{
				continue;
			}

			const FColor MatteSRGB = UnrealCanvasAnnotationGroups::GroupColorSRGB(C->Group);

			FUnrealCanvasProxyInstance Instance;
			Instance.LocalToWorld = FMatrix44f(Actor->ProxyMesh->GetComponentTransform().ToMatrixWithScale());
			Instance.ColorAlpha   = FVector4f(C->Color.R, C->Color.G, C->Color.B, FMath::Clamp(C->FillOpacity, 0.0f, 1.0f));
			// Same bytes StencilCS writes for this group, so both matte paths land on one value.
			Instance.MatteColor   = FVector4f(
				static_cast<float>(MatteSRGB.R) / 255.0f,
				static_cast<float>(MatteSRGB.G) / 255.0f,
				static_cast<float>(MatteSRGB.B) / 255.0f,
				1.0f);
			Instance.Params       = FVector4f(
				static_cast<float>(FMath::Clamp(C->ObjectId, 1, 65535)),
				C->DepthMode == EUnrealCanvasAnnotationDepthMode::AlwaysOnTop ? 1.0f : 0.0f,
				0.0f, 0.0f);
			Instance.PositionVertexBuffer = MoveTemp(ProxyPositionVB);
			Instance.IndexBuffer          = MoveTemp(ProxyIndexBuffer);
			Instance.NumVertices          = ProxyNumVertices;
			Instance.NumIndices           = ProxyNumIndices;
			Out.Add(MoveTemp(Instance));
		}
	}

	// Frame-relative: the captured frame crops the aspect-ratio bars, so the rect origin must not survive.
	bool ProjectBoxToScreen(const FSceneView* View, const FBox& WorldBox, FBox2D& OutPixelRect)
	{
		if (!View || !WorldBox.IsValid)
		{
			return false;
		}
		const FMatrix   WorldToClip = View->ViewMatrices.GetWorldToClip();
		const FIntRect  ViewRect    = View->UnscaledViewRect;
		const FVector2D ViewOrigin(ViewRect.Min);

		const FVector BoxMin = WorldBox.Min;
		const FVector BoxMax = WorldBox.Max;
		const FVector Corners[8] = {
			FVector(BoxMin.X, BoxMin.Y, BoxMin.Z), FVector(BoxMax.X, BoxMin.Y, BoxMin.Z),
			FVector(BoxMin.X, BoxMax.Y, BoxMin.Z), FVector(BoxMax.X, BoxMax.Y, BoxMin.Z),
			FVector(BoxMin.X, BoxMin.Y, BoxMax.Z), FVector(BoxMax.X, BoxMin.Y, BoxMax.Z),
			FVector(BoxMin.X, BoxMax.Y, BoxMax.Z), FVector(BoxMax.X, BoxMax.Y, BoxMax.Z),
		};

		bool bAnyProjected = false;
		for (const FVector& Corner : Corners)
		{
			FVector2D ScreenPoint;
			if (FSceneView::ProjectWorldToScreen(Corner, ViewRect, WorldToClip, ScreenPoint))
			{
				const FVector2D FramePoint = ScreenPoint - ViewOrigin;
				if (!bAnyProjected)
				{
					OutPixelRect = FBox2D(FramePoint, FramePoint);
					bAnyProjected = true;
				}
				else
				{
					OutPixelRect += FramePoint;
				}
			}
		}
		return bAnyProjected;
	}

	AUnrealCanvasSpatialAnnotationActor* PlaceProxy(
		UWorld* World,
		const FVector& Location,
		const FRotator& Rotation,
		const FString& Prompt,
		const FLinearColor& Color,
		double ScaleCm,
		bool bSelect,
		EUnrealCanvasAnnotationShape Shape)
	{
		if (!World)
		{
			return nullptr;
		}

		const bool bPersist = ShouldPersistNewAnnotations();

		// SpawnActor only records the level when a transaction is open, so without this the placement
		// of what is now a saved actor is not undoable and Ctrl+Z hits the user's previous edit instead.
		const FScopedTransaction Transaction(LOCTEXT("PlaceAnnotation", "Place Unreal Canvas Annotation"));

		FActorSpawnParameters SpawnParams;
		if (!bPersist)
		{
			SpawnParams.ObjectFlags |= RF_Transient;
		}
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		AUnrealCanvasSpatialAnnotationActor* Actor = World->SpawnActor<AUnrealCanvasSpatialAnnotationActor>(
			AUnrealCanvasSpatialAnnotationActor::StaticClass(), Location, Rotation, SpawnParams);
		if (!Actor || !Actor->Annotation)
		{
			return nullptr;
		}

		if (ScaleCm > 0.0)
		{
			Actor->SetActorScale3D(FVector(ScaleCm / 100.0));
		}

		Actor->SetShapeMesh(Shape);

		UUnrealCanvasSpatialAnnotationComponent* C = Actor->Annotation;
		C->Prompt     = Prompt;
		C->ObjectId   = AllocateObjectId(World);
		C->RenderPath = EUnrealCanvasAnnotationRenderPath::ProxyPass;
		C->Group      = GroupState().ActiveGroup;
		C->ApplyGroupColor();
		Actor->SetColor(C->Color);

		if (Actor->ProxyMesh)
		{
			Actor->ProxyMesh->SetRenderInMainPass(false);
		}

		AssignStencilId(C);

		if (bPersist)
		{
			// The outliner filters on this flag when OnLevelActorAdded fires, which SpawnActor already
			// broadcast -- so setting it now needs its own refresh or the actor never shows up.
			Actor->SetListedInSceneOutliner(true);
			Actor->MarkPackageDirty();
			if (GEngine)
			{
				GEngine->BroadcastLevelActorListChanged();
			}
		}

		if (bSelect && GEditor)
		{
			GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
			GEditor->SelectActor(Actor, /*bInSelected*/ true, /*bNotify*/ true);
		}

		return Actor;
	}

	UUnrealCanvasSpatialAnnotationComponent* PlaceAnnotation(
		UWorld* World,
		const FTransform& Transform,
		const FString& Prompt,
		TOptional<EUnrealCanvasAnnotationGroup> Group,
		EUnrealCanvasAnnotationShape Shape)
	{
		// Encloses PlaceProxy's own transaction so the group lands in the same undo step as the spawn;
		// applied after it closed, a redo brought the annotation back in the wrong group.
		const FScopedTransaction Transaction(LOCTEXT("PlaceAnnotationTx", "Place Unreal Canvas Annotation"));

		AUnrealCanvasSpatialAnnotationActor* Actor = PlaceProxy(
			World, Transform.GetLocation(), Transform.Rotator(), Prompt, FLinearColor::White, /*ScaleCm*/ 0.0, /*bSelect*/ false, Shape);
		if (!Actor || !Actor->Annotation)
		{
			return nullptr;
		}
		if (!Transform.GetScale3D().Equals(FVector::OneVector))
		{
			Actor->SetActorScale3D(Transform.GetScale3D());
		}
		if (Group.IsSet())
		{
			ApplyGroup(Actor->Annotation, Group.GetValue());
		}
		return Actor->Annotation;
	}

	void ApplyGroup(UUnrealCanvasSpatialAnnotationComponent* C, EUnrealCanvasAnnotationGroup Group)
	{
		if (!C)
		{
			return;
		}
		C->Group = Group;
		C->ApplyGroupColor();
		if (AUnrealCanvasSpatialAnnotationActor* Proxy = Cast<AUnrealCanvasSpatialAnnotationActor>(C->GetOwner()))
		{
			Proxy->SetColor(C->Color);
		}
		AssignStencilId(C);
	}

	void UpdateAnnotation(UUnrealCanvasSpatialAnnotationComponent* C, const TOptional<FString>& Prompt, TOptional<EUnrealCanvasAnnotationGroup> Group)
	{
		if (!C)
		{
			return;
		}
		// Editing a persisted annotation has to dirty the level, or the change is lost on reload.
		const bool bPersist = !IsAnnotationTransient(C);
		const FScopedTransaction Transaction(LOCTEXT("UpdateAnnotationTx", "Update Unreal Canvas Annotation"));
		AActor* Owner = C->GetOwner();
		C->Modify(/*bAlwaysMarkDirty*/ bPersist);
		if (Owner)
		{
			Owner->Modify(/*bAlwaysMarkDirty*/ bPersist);
		}
		if (Prompt.IsSet())
		{
			C->Prompt = Prompt.GetValue();
		}
		if (Group.IsSet())
		{
			ApplyGroup(C, Group.GetValue());
		}
		if (bPersist && Owner)
		{
			Owner->MarkPackageDirty();
		}
	}

	bool SetAnnotationShape(UUnrealCanvasSpatialAnnotationComponent* C, EUnrealCanvasAnnotationShape Shape)
	{
		AUnrealCanvasSpatialAnnotationActor* Proxy = C ? Cast<AUnrealCanvasSpatialAnnotationActor>(C->GetOwner()) : nullptr;
		if (!Proxy || !Proxy->ProxyMesh)
		{
			return false;
		}
		const bool bPersist = !IsAnnotationTransient(C);
		const FScopedTransaction Transaction(LOCTEXT("SetAnnotationShapeTx", "Change Unreal Canvas Annotation Shape"));
		Proxy->Modify(/*bAlwaysMarkDirty*/ bPersist);
		Proxy->ProxyMesh->Modify(/*bAlwaysMarkDirty*/ bPersist);
		Proxy->SetShapeMesh(Shape);
		if (bPersist)
		{
			Proxy->MarkPackageDirty();
		}
		return true;
	}

	static FString DescribeScreenRegion_Local(float X, float Y)
	{
		const TCHAR* Horizontal = X < 0.34f ? TEXT("left") : (X > 0.66f ? TEXT("right") : TEXT("center"));
		const TCHAR* Vertical = Y < 0.34f ? TEXT("top")  : (Y > 0.66f ? TEXT("bottom") : TEXT("middle"));
		const bool bHorizontalCenter = (FCString::Strcmp(Horizontal, TEXT("center")) == 0);
		const bool bVerticalMiddle = (FCString::Strcmp(Vertical, TEXT("middle")) == 0);
		if (bHorizontalCenter && bVerticalMiddle) { return TEXT("center"); }
		if (bVerticalMiddle)        { return FString(Horizontal); }
		if (bHorizontalCenter)        { return FString(Vertical); }
		return FString::Printf(TEXT("%s-%s"), Vertical, Horizontal);
	}

	void WriteAnnotationCoreJson(const UUnrealCanvasSpatialAnnotationComponent* C, FJsonDomBuilder::FObject& OutObj)
	{
		OutObj.Set(TEXT("id"),       C->Id.ToString(EGuidFormats::DigitsWithHyphens));
		OutObj.Set(TEXT("objectId"), C->ObjectId);
		OutObj.Set(TEXT("prompt"),   C->Prompt);

		FJsonDomBuilder::FObject ColorObj;
		ColorObj.Set(TEXT("r"), C->Color.R);
		ColorObj.Set(TEXT("g"), C->Color.G);
		ColorObj.Set(TEXT("b"), C->Color.B);
		ColorObj.Set(TEXT("a"), C->Color.A);
		OutObj.Set(TEXT("color"), ColorObj);

		OutObj.Set(TEXT("colorName"), FString(UnrealCanvasAnnotationGroups::GroupName(C->Group)));
		OutObj.Set(TEXT("group"),     static_cast<int32>(C->Group) + 1);
	}

	FString GatherVisibleAnnotationsJson(UWorld* World)
	{
		TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
		CollectAnnotations(World, All);
		return GatherVisibleAnnotationsJson(World, All);
	}

	FString GatherVisibleAnnotationsJson(UWorld* World, const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvas::GatherAnnotationsJson);
		if (!World)
		{
			return FString();
		}

		if (All.Num() == 0)
		{
			// Viewport size: with no coordinates to be relative to, naming the frame is not worth a CalcSceneView per tick.
			FIntPoint EmptyViewSize(0, 0);
			if (const FLevelEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
				ViewportClient && ViewportClient->Viewport)
			{
				EmptyViewSize = ViewportClient->Viewport->GetSizeXY();
			}
			FJsonDomBuilder::FObject Empty;
			Empty.Set(TEXT("stencilActive"), FSceneCaptureService::Get().IsCaptureActive());
			Empty.Set(TEXT("matteCount"),    0);
			FJsonDomBuilder::FObject EmptyViewSizeObj;
			EmptyViewSizeObj.Set(TEXT("w"), EmptyViewSize.X); EmptyViewSizeObj.Set(TEXT("h"), EmptyViewSize.Y);
			Empty.Set(TEXT("viewSize"), EmptyViewSizeObj);
			// 'viewRect' absent: naming the frame needs a scene view, and the viewport under that name would be wrong.
			Empty.Set(TEXT("annotations"), FJsonDomBuilder::FArray());

			FString EmptyOut;
			TSharedRef<TJsonWriter<>> EmptyWriter = TJsonWriterFactory<>::Create(&EmptyOut);
			FJsonSerializer::Serialize(Empty.AsJsonObject(), EmptyWriter);
			return EmptyOut;
		}

		// Stencil ids are re-asserted every gather (GOAL B could not be removed: Group is
		// EditAnywhere and the component's PostEditChangeProperty does not call AssignStencilId,
		// so a details-panel Group edit would otherwise leave a stale stencil value). Reuse the
		// already-collected list instead of re-sweeping the world (equivalent to AssignAllStencilIds).
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			AssignStencilId(C);
		}

		TArray<uint8> VisibleIds;
		FSceneCaptureService::Get().GetVisibleStencilIds(VisibleIds);
		const bool        bStreaming = FSceneCaptureService::Get().IsCaptureActive();
		const TSet<uint8> VisibleSet(VisibleIds);

		FLevelEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
		FSceneView* View = nullptr;
		// The rendered frame, not the viewport: every pixel value below is relative to this.
		FIntPoint   FrameSize(0, 0);
		FIntRect    FrameRect(0, 0, 0, 0);
		TUniquePtr<FSceneViewFamilyContext> ViewFamily;
		if (ViewportClient && ViewportClient->Viewport)
		{
			ViewFamily = MakeUnique<FSceneViewFamilyContext>(FSceneViewFamily::ConstructionValues(
				ViewportClient->Viewport, ViewportClient->GetScene(), ViewportClient->EngineShowFlags).SetRealtimeUpdate(ViewportClient->IsRealtime()));
			View = ViewportClient->CalcSceneView(ViewFamily.Get());
			FrameRect = View
				? View->UnscaledViewRect
				: FIntRect(FIntPoint::ZeroValue, ViewportClient->Viewport->GetSizeXY());
			FrameSize = FrameRect.Size();
		}

		FJsonDomBuilder::FArray Annotations;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (!C || !C->bShowLabel)
			{
				continue;
			}
			AActor* Owner = C->GetOwner();

			FJsonDomBuilder::FObject AnnotationObj;
			WriteAnnotationCoreJson(C, AnnotationObj);

			const FString ColorName = UnrealCanvasAnnotationGroups::GroupName(C->Group);

			bool bInView = false;
			if (View && Owner && FrameSize.X > 0 && FrameSize.Y > 0)
			{
				FBox2D PixelRect(ForceInit);
				if (ProjectBoxToScreen(View, Owner->GetComponentsBoundingBox(true), PixelRect))
				{
					const float NormMinX = PixelRect.Min.X / FrameSize.X, NormMinY = PixelRect.Min.Y / FrameSize.Y;
					const float NormMaxX = PixelRect.Max.X / FrameSize.X, NormMaxY = PixelRect.Max.Y / FrameSize.Y;

					FJsonDomBuilder::FObject Rect;
					Rect.Set(TEXT("x0"), NormMinX); Rect.Set(TEXT("y0"), NormMinY);
					Rect.Set(TEXT("x1"), NormMaxX); Rect.Set(TEXT("y1"), NormMaxY);
					AnnotationObj.Set(TEXT("screenRect"), Rect);

					const float NormCenterX = (NormMinX + NormMaxX) * 0.5f;
					const float NormCenterY = (NormMinY + NormMaxY) * 0.5f;
					FJsonDomBuilder::FObject Center;
					Center.Set(TEXT("x"), NormCenterX);
					Center.Set(TEXT("y"), NormCenterY);
					AnnotationObj.Set(TEXT("screenCenter"), Center);

					FJsonDomBuilder::FObject RectPx;
					RectPx.Set(TEXT("x0"), PixelRect.Min.X); RectPx.Set(TEXT("y0"), PixelRect.Min.Y);
					RectPx.Set(TEXT("x1"), PixelRect.Max.X); RectPx.Set(TEXT("y1"), PixelRect.Max.Y);
					AnnotationObj.Set(TEXT("screenRectPx"), RectPx);

					FJsonDomBuilder::FObject CenterPx;
					CenterPx.Set(TEXT("x"), NormCenterX * FrameSize.X);
					CenterPx.Set(TEXT("y"), NormCenterY * FrameSize.Y);
					AnnotationObj.Set(TEXT("screenCenterPx"), CenterPx);

					bInView = (NormMaxX > 0.f && NormMinX < 1.f && NormMaxY > 0.f && NormMinY < 1.f);

					const FString Region = DescribeScreenRegion_Local(NormCenterX, NormCenterY);
					AnnotationObj.Set(TEXT("screenRegion"), Region);
					const FString ContextPrompt = C->Prompt.IsEmpty()
						? FString::Printf(TEXT("(%s, %s of view)"), *ColorName, *Region)
						: FString::Printf(TEXT("%s (%s, %s of view)"), *C->Prompt, *ColorName, *Region);
					AnnotationObj.Set(TEXT("contextPrompt"), ContextPrompt);
				}
			}

			const int32 StencilVal = (C->RenderPath == EUnrealCanvasAnnotationRenderPath::SceneStencil)
				? UnrealCanvasAnnotationGroups::StencilValue(C->Group)
				: 0;
			const bool bInStencil = StencilVal > 0 && VisibleSet.Contains(static_cast<uint8>(StencilVal));
			const int32 GroupIdx  = static_cast<int32>(C->Group);
			// Out of range is not visible: 'visible' has to agree with the render.
			const bool bGroupVisible = GroupIdx >= 0 && GroupIdx < UnrealCanvasAnnotationGroups::Count
				&& GroupState().Visible[GroupIdx];
			// 'visible' = in frustum AND its group shown; a hidden group gets visible=false, which the WebUI uses to omit it from the prompt/list (matching the render). 'visibleStencil' is separate (occlusion).
			const bool bVisible   = bInView && bGroupVisible;

			AnnotationObj.Set(TEXT("inView"),         bInView);
			AnnotationObj.Set(TEXT("visibleStencil"), bInStencil);
			AnnotationObj.Set(TEXT("visible"),        bVisible);
			Annotations.Add(AnnotationObj);
		}

		// Annotations in a visible group; both render paths can reach the matte.
		int32 MatteCount = 0;
		for (UUnrealCanvasSpatialAnnotationComponent* C : All)
		{
			if (!C)
			{
				continue;
			}
			const int32 GroupIdx = static_cast<int32>(C->Group);
			if (GroupIdx >= 0 && GroupIdx < UnrealCanvasAnnotationGroups::Count && GroupState().Visible[GroupIdx])
			{
				++MatteCount;
			}
		}

		FJsonDomBuilder::FObject Result;
		Result.Set(TEXT("stencilActive"), bStreaming);
		Result.Set(TEXT("matteCount"),    MatteCount);
		// Frame size, so screenCenterPx == screenCenter * viewSize holds.
		FJsonDomBuilder::FObject ViewSizeObj;
		ViewSizeObj.Set(TEXT("w"), FrameSize.X); ViewSizeObj.Set(TEXT("h"), FrameSize.Y);
		Result.Set(TEXT("viewSize"), ViewSizeObj);

		// Same rect, viewport-absolute; omitted without a view rather than passing the viewport off as the frame.
		if (View)
		{
			FJsonDomBuilder::FObject ViewRectObj;
			ViewRectObj.Set(TEXT("x"), FrameRect.Min.X);  ViewRectObj.Set(TEXT("y"), FrameRect.Min.Y);
			ViewRectObj.Set(TEXT("w"), FrameRect.Width()); ViewRectObj.Set(TEXT("h"), FrameRect.Height());
			Result.Set(TEXT("viewRect"), ViewRectObj);
		}

		Result.Set(TEXT("annotations"), Annotations);

		FString Out;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Result.AsJsonObject(), Writer);
		return Out;
	}
}

#undef LOCTEXT_NAMESPACE
