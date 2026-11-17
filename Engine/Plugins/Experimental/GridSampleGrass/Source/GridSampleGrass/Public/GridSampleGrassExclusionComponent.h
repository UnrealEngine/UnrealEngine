// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "GridSampleGrassExclusionComponent.generated.h"

class FTimerManager;
class UMeshComponent;
class USceneComponent;

/** Where a grass exclusion gets its shape from. */
UENUM(BlueprintType)
enum class EGridSampleGrassExclusionShape : uint8
{
	/** Computed from the meshes whenever they change. Right for anything that tumbles. */
	MeshFootprint,
	/** The authored outline points, carried along with the actor. Right for props that slide and turn on the ground. */
	CustomOutline,
};

/** Remove grass beneath this actor's visible meshes, including each instance of an instanced mesh. */
UCLASS(MinimalAPI, ClassGroup = Rendering, meta = (BlueprintSpawnableComponent, DisplayName = "Grid Sample Grass Exclusion"))
class UGridSampleGrassExclusionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** Turn off to keep grass beneath this actor, even if its Blueprint enables exclusion by default. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	bool bEnabled = true;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetEnabled(bool bInEnabled);

	/** Expand the mesh footprint, or shrink it with a negative value. At zero the grass stops at the shape itself. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (Units = "cm"))
	float EdgeOffsetCm = 0.0f;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetEdgeOffsetCm(float InEdgeOffsetCm);

	/** Mesh Footprint computes the shape from the meshes. Custom Outline uses the outline points. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	EGridSampleGrassExclusionShape Shape = EGridSampleGrassExclusionShape::MeshFootprint;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetShape(EGridSampleGrassExclusionShape InShape);

	/** No longer used, mesh footprints always follow the visible meshes. Kept so saved content and Blueprints still load. */
	UPROPERTY(BlueprintReadOnly, Category = "Grass Exclusion", meta = (DeprecatedProperty, DeprecationMessage = "Mesh footprints always follow the visible meshes. This setting has no effect."))
	bool bTightFootprint = true;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion", meta = (DeprecatedFunction, DeprecationMessage = "Mesh footprints always follow the visible meshes. This call has no effect."))
	GRIDSAMPLEGRASS_API void SetTightFootprint(bool bInTightFootprint);

	/** Custom closed outline in the actor's local XY plane. Needs three or more points, until then the mesh footprint stays in use. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (DisplayName = "Outline Points (cm)", EditCondition = "Shape == EGridSampleGrassExclusionShape::CustomOutline", EditConditionHides))
	TArray<FVector2D> OutlinePoints;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetOutlinePoints(const TArray<FVector2D>& InOutlinePoints);

	/** Switch to the custom outline and fill it from the real shape of this actor's meshes seen from above, as a starting point to edit. */
	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion", meta = (DisplayName = "Reset To Mesh Footprint"))
	GRIDSAMPLEGRASS_API void FitOutlineToMesh();

	/** Clear grass only when the mesh bottom is within Max Ground Gap of the ground, leaving grass under elevated props. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	bool bOnlyNearGround = false;

	/** Maximum gap between the mesh bottom and the ground under it that still clears grass. Landscape fields measure to the lowest loaded collision under the outline, plane fields to the grass plane. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (EditCondition = "bOnlyNearGround", ClampMin = "0", Units = "cm"))
	float MaxGroundGapCm = 50.0f;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetOnlyNearGround(bool bInOnlyNearGround, float InMaxGroundGapCm);

	/** Call after adding, removing, showing or hiding meshes, changing mesh instances or geometry, or setting exclusion properties directly from C++. */
	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void RefreshExclusion();

protected:
	virtual void OnRegister() override;
	virtual void BeginPlay() override;
	virtual void OnUnregister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	/** Listen for movement on every mesh of the owner, since each mesh's own transform places its footprint. */
	void UpdateMovementSubscriptions();
	void ClearMovementSubscriptions();
	/** Subscribe and update again next tick, after meshes added later this frame have registered. */
	void RefreshOnNextTick(FTimerManager& TimerManager);

	TArray<TWeakObjectPtr<UMeshComponent>> ObservedMeshes;
	/** Watched when the root is not a mesh, so a custom outline follows an actor that has no meshes. */
	TWeakObjectPtr<USceneComponent> ObservedRoot;
};
