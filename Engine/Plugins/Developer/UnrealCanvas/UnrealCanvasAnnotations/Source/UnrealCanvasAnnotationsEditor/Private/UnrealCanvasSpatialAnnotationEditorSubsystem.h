// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/ObjectPtr.h"

#include "UnrealCanvasSpatialAnnotationTypes.h"
#include "UnrealCanvasSpatialAnnotationsSettings.h"

#include "UnrealCanvasSpatialAnnotationEditorSubsystem.generated.h"

class AActor;
class UUnrealCanvasSpatialAnnotationComponent;

/** A 3D spatial annotation in the editor level. */
USTRUCT(BlueprintType)
struct FUnrealCanvasSpatialAnnotationInfo
{
	GENERATED_BODY()

	/** The handle the subsystem's other functions take. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	TObjectPtr<UUnrealCanvasSpatialAnnotationComponent> Annotation;

	/** Stable across saves; the `id` the MCP annotation tools report. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	FGuid Id;

	/** The annotation's value in the object-id matte. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	int32 ObjectId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	FString Prompt;

	/** Colour group 1-8: 1 red, 2 blue, 3 green, 4 orange, 5 pink, 6 purple, 7 cyan, 8 lime. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	int32 Group = 1;

	/** The placed proxy actor, or the scene actor the annotation marks. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	TObjectPtr<AActor> Owner;

	/** True for a placed proxy region, false for an annotation on a scene actor. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	bool bIsProxy = false;

	/** Saved with the level; false for scratch work, which leaves no trace in it. */
	UPROPERTY(BlueprintReadOnly, Category = "Unreal Canvas|Annotations")
	bool bPersisted = false;
};

/**
 * Places, edits and removes the 3D spatial annotations in the editor level, and controls how they display.
 *
 * An annotation is either a placed proxy region (a shape that only draws into the annotation passes) or an
 * annotation on a scene actor, whose meshes are marked in the matte. Each carries a prompt and a colour group.
 * Creating and editing follow the "Persist New Annotations To Level" setting: scratch annotations never
 * dirty or reach the level.
 *
 * Functions that take a group number accept 1-8 (1 red, 2 blue, 3 green, 4 orange, 5 pink, 6 purple, 7 cyan,
 * 8 lime). The level editor must be up: an app without a level has nothing to annotate.
 */
UCLASS()
class UUnrealCanvasSpatialAnnotationEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}

	virtual UObject* ResolveToolDispatchTarget() const override;

	/**
	 * Place a proxy region carrying a prompt.
	 *
	 * @param Prompt The edit instruction for the region; may be empty for a region that only masks.
	 * @param Transform World transform. Scale 1 is a 100 cm shape.
	 * @param Group Colour group 1-8, or 0 for the active group (see GetActiveGroup).
	 * @param Shape The proxy's shape.
	 * @return The new annotation.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	FUnrealCanvasSpatialAnnotationInfo PlaceAnnotation(
		const FString& Prompt,
		const FTransform& Transform,
		int32 Group = 0,
		EUnrealCanvasAnnotationShape Shape = EUnrealCanvasAnnotationShape::Cube);

	/**
	 * Annotate a scene actor, so its meshes are marked in the matte. Annotating it again replaces the prompt.
	 *
	 * @param Actor An actor with at least one primitive component, in the editor level. Not a proxy region.
	 * @param Prompt The edit instruction; empty tags the actor without one.
	 * @param Group Colour group 1-8, or 0 for the active group.
	 * @param bShowLabel Whether the viewport shows the prompt label.
	 * @return The actor's annotation.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	FUnrealCanvasSpatialAnnotationInfo AnnotateActor(AActor* Actor, const FString& Prompt, int32 Group = 0, bool bShowLabel = true);

	/** List every annotation in the editor level, proxies and annotated actors alike. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	TArray<FUnrealCanvasSpatialAnnotationInfo> GetAnnotations() const;

	/** Find an annotation by the id an MCP tool or GetAnnotations reported. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	FUnrealCanvasSpatialAnnotationInfo FindAnnotation(const FGuid& Id) const;

	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetAnnotationPrompt(UUnrealCanvasSpatialAnnotationComponent* Annotation, const FString& Prompt);

	/** Recolour an annotation into another group, 1-8. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetAnnotationGroup(UUnrealCanvasSpatialAnnotationComponent* Annotation, int32 Group);

	/** Change a proxy region's shape. An annotation on a scene actor takes the actor's own shape and is refused. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetAnnotationShape(UUnrealCanvasSpatialAnnotationComponent* Annotation, EUnrealCanvasAnnotationShape Shape);

	/** Remove an annotation. A proxy region is deleted; a scene actor stays and loses its matte marking. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void RemoveAnnotation(UUnrealCanvasSpatialAnnotationComponent* Annotation);

	/**
	 * Remove every annotation the actors carry: the inverse of annotating them.
	 *
	 * @return How many annotations were removed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	int32 RemoveAnnotationsFromActors(const TArray<AActor*>& Actors);

	/** @return How many annotations were removed. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	int32 RemoveAllAnnotations();

	/** The colour groups shown in the viewport overlay and the matte, in ascending order. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	TArray<int32> GetVisibleGroups() const;

	/**
	 * Show only these colour groups. If the active group ends up hidden it moves to the lowest visible one.
	 *
	 * @param Groups At least one group, each 1-8. ShowAllGroups restores every group.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetVisibleGroups(const TArray<int32>& Groups);

	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void ShowAllGroups();

	/** Show only this group, 1-8, and make it the active group. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void IsolateGroup(int32 Group);

	/** The group, 1-8, that new annotations join when no group is given. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	int32 GetActiveGroup() const;

	/** Set the group, 1-8, that new annotations join. It must be visible, or they would not show. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetActiveGroup(int32 Group);

	/** Whether the viewport draws the prompt labels. Each annotation can also hide its own (bShowLabel). */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	bool AreLabelsVisible() const;

	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetLabelsVisible(bool bVisible);

	/** Whether the viewport draws the coloured annotation overlay. The matte and passes do not depend on it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	bool IsOverlayVisible() const;

	/** Show or hide the viewport overlay. It turns on again when a level that had no annotations gets one. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetOverlayVisible(bool bVisible);

	/**
	 * Save every scratch annotation with the level from now on.
	 *
	 * @return How many annotations were scratch work before the call.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	int32 PersistAnnotations();

	/** Whether new annotations are saved with the level (the default) or are scratch work. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	bool ShouldPersistNewAnnotations() const;

	/** For this editor session; Project Settings > Plugins > Unreal Canvas Spatial Annotations saves it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetPersistNewAnnotations(bool bPersist);

	/** Whether annotated scene actors draw through occluders, which also makes the matte ignore occlusion. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	bool AreAnnotatedActorsAlwaysOnTop() const;

	/** For this editor session; Project Settings saves it. Proxies use their own DepthMode instead. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetAnnotatedActorsAlwaysOnTop(bool bAlwaysOnTop);

	/** Where in the frame the viewport capture reads colour. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Unreal Canvas|Annotations")
	EUnrealCanvasAnnotationCaptureStage GetCaptureStage() const;

	/** For this editor session; Project Settings saves it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Unreal Canvas|Annotations")
	void SetCaptureStage(EUnrealCanvasAnnotationCaptureStage Stage);
};
