// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UnrealCanvasProxyTypes.h"
#include "UnrealCanvasSpatialAnnotationTypes.h"
#include "JsonDomBuilder.h"
#include "Stats/Stats.h"

DECLARE_STATS_GROUP(TEXT("UnrealCanvasAnnotations"), STATGROUP_UnrealCanvasAnnotations, STATCAT_Advanced);
DECLARE_CYCLE_STAT_EXTERN(TEXT("TickGather Total"), STAT_UnrealCanvasAnnotationTickGather, STATGROUP_UnrealCanvasAnnotations, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Annotation Gather"), STAT_UnrealCanvasAnnotationGather, STATGROUP_UnrealCanvasAnnotations, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Annotations Found"), STAT_UnrealCanvasAnnotationsFound, STATGROUP_UnrealCanvasAnnotations, );

class UWorld;
class FSceneView;
// GLOBAL forward declarations for engine types referenced via `class X*` parameters INSIDE
// namespace UnrealCanvasSpatialAnnotation below (AActor, FLevelEditorViewportClient). Without them, the
// elaborated-type-specifier in a parameter declares a namespace-LOCAL phantom type instead of the
// engine's global one — order-dependent, so a unity build masks it (a blob neighbour declares the
// global first) while a non-unity / farm build binds to the phantom and fails.
class AActor;
class FLevelEditorViewportClient;
class AUnrealCanvasSpatialAnnotationActor;
class UUnrealCanvasSpatialAnnotationComponent;
struct FUnrealCanvasStencilColorEntry;

namespace UnrealCanvasSpatialAnnotation
{
	struct FGroupState
	{
		EUnrealCanvasAnnotationGroup ActiveGroup = EUnrealCanvasAnnotationGroup::Group1;
		bool Visible[UnrealCanvasAnnotationGroups::Count] = { true, true, true, true, true, true, true, true };
	};
	FGroupState& GroupState();

	// Solo one colour group (1-8) and make it active; a number outside 1-8 hides every group.
	void IsolateAnnotationGroup(int32 GroupNumber);

	// True restores every group; FALSE HIDES THEM ALL, blanking the overlay and the matte.
	void SetAllAnnotationGroupsVisible(bool bVisible);

	// Show only the listed groups (1-8); ids outside it match nothing. A hidden active group moves to
	// the lowest visible one, or stays put when the call leaves nothing visible.
	void SetVisibleAnnotationGroups(const TArray<int32>& GroupNumbers);

	UWorld* GetEditorWorld();

	void CollectAnnotations(UWorld* World, TArray<UUnrealCanvasSpatialAnnotationComponent*>& Out);

	UUnrealCanvasSpatialAnnotationComponent* FindAnnotationById(UWorld* World, const FGuid& Id);

	int32 AllocateObjectId(UWorld* World);

	void EnsureObjectIdsAssigned(UWorld* World);
	void EnsureObjectIdsAssigned(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All);

	UUnrealCanvasSpatialAnnotationComponent* AnnotateExistingActor(
		class AActor* Target, const FString& Prompt, const FLinearColor& Color, bool bShowLabel = true);

	int32 AnnotateSelectedActors(UWorld* World, const FString& Prompt, const FLinearColor& Color);

	int32 TagSelectedActors(UWorld* World);

	AUnrealCanvasSpatialAnnotationActor* PlaceProxy(
		UWorld* World,
		const FVector& Location,
		const FRotator& Rotation,
		const FString& Prompt,
		const FLinearColor& Color,
		double ScaleCm,
		bool bSelect,
		EUnrealCanvasAnnotationShape Shape = EUnrealCanvasAnnotationShape::Cube);

	FVector DefaultSpawnLocation(class FLevelEditorViewportClient* ViewportClient = nullptr);

	// PlaceProxy plus the group and full scale, in one undo step. An unset Group uses the active one.
	UUnrealCanvasSpatialAnnotationComponent* PlaceAnnotation(
		UWorld* World,
		const FTransform& Transform,
		const FString& Prompt,
		TOptional<EUnrealCanvasAnnotationGroup> Group,
		EUnrealCanvasAnnotationShape Shape);

	// Recolours the annotation and its proxy and re-derives the stencil. Callers own Modify and the transaction.
	void ApplyGroup(UUnrealCanvasSpatialAnnotationComponent* C, EUnrealCanvasAnnotationGroup Group);

	// Changes whichever of prompt and group is set, in one undo step. Only a persisted annotation dirties the level.
	void UpdateAnnotation(UUnrealCanvasSpatialAnnotationComponent* C, const TOptional<FString>& Prompt, TOptional<EUnrealCanvasAnnotationGroup> Group);

	// Swaps a placed proxy's mesh, in one undo step. False when C is on a scene actor, which has no shape of its own.
	bool SetAnnotationShape(UUnrealCanvasSpatialAnnotationComponent* C, EUnrealCanvasAnnotationShape Shape);

	void AssignStencilId(UUnrealCanvasSpatialAnnotationComponent* C);

	// The inverse: takes the owner's primitives back off CustomDepth.
	void ClearStencilId(class AActor* Owner);

	// Re-derives every annotation's stencil id from its group. Idempotent, so TickGather can call it.
	void EnsureStencilIdsAssigned(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All);

	// Removes one annotation, taking a proxy actor with it. NOT transacted - callers own that.
	bool RemoveAnnotation(UUnrealCanvasSpatialAnnotationComponent* C);

	int32 DestroyAllAnnotations(UWorld* World);

	// Removes every annotation the actors carry, skipping actors outside World. The inverse of annotating them.
	int32 RemoveAnnotationsFromActors(UWorld* World, TConstArrayView<AActor*> Actors);

	// Removes every annotation carried by the selected actors. The inverse of AnnotateSelectedActors.
	int32 RemoveAnnotationsFromSelectedActors(UWorld* World);

	int32 PersistAnnotations(UWorld* World);

	// Whether annotations created from now on are saved with the level (the user setting).
	bool ShouldPersistNewAnnotations();

	// True for an annotation that was created as scratch work, so nothing about it may reach the level.
	bool IsAnnotationTransient(const UUnrealCanvasSpatialAnnotationComponent* C);

	// Recomputed by the gather tick from the list it already holds; the panel polls the cached count
	// rather than sweeping the world on every paint.
	void RefreshTransientAnnotationCount(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All);
	int32 TransientAnnotationCount();

	// Lifts every trace of the transient annotations out of World so a level save cannot record them,
	// then puts it back. Paired: call Restore for each Scrub.
	void ScrubTransientAnnotationsForSave(UWorld* World);
	void RestoreTransientAnnotationsAfterSave();

	// Undoes a scrub whose save bailed before its Restore. Call from the gather tick, never mid-save.
	void ReconcileAbandonedSaveScrub();

	void CollectProxyInstances(UWorld* World, TArray<FUnrealCanvasProxyInstance>& Out, bool bShowInViewport = false);
	void CollectProxyInstances(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All, TArray<FUnrealCanvasProxyInstance>& Out, bool bShowInViewport = false);

	void BuildAnnotationStencilColorMap(UWorld* World, TArray<FUnrealCanvasStencilColorEntry>& Out);
	void BuildAnnotationStencilColorMap(const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All, TArray<FUnrealCanvasStencilColorEntry>& Out);

	// Pixels are relative to the rendered frame (View->UnscaledViewRect), not the viewport.
	bool ProjectBoxToScreen(const FSceneView* View, const FBox& WorldBox, FBox2D& OutPixelRect);

	FString GatherVisibleAnnotationsJson(UWorld* World);
	FString GatherVisibleAnnotationsJson(UWorld* World, const TArray<UUnrealCanvasSpatialAnnotationComponent*>& All);

	// Emits the core per-annotation JSON fields (id, objectId, prompt, color{r,g,b,a},
	// colorName, group). Callers append any extra fields afterwards.
	void WriteAnnotationCoreJson(const UUnrealCanvasSpatialAnnotationComponent* C, FJsonDomBuilder::FObject& OutObj);
}
