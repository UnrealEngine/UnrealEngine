// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

/** How often the grass is updated while an exclusion moves. The two frame choices count rendered frames, so they follow the frame rate of each platform. */
UENUM(BlueprintType)
enum class EGridSampleGrassExclusionUpdateRate : uint8
{
	/** At most one update every 0.25 seconds, on every platform. Right for props that rarely move. */
	FourTimesPerSecond,
	/** One update every second frame, which is 30 a second at 60 FPS and 15 a second at 30 FPS. Half the cost of Every Frame. */
	EverySecondFrame,
	/** One update every frame, which is 60 a second at 60 FPS and 30 a second at 30 FPS. Right for fast things the player watches, like a ball. */
	EveryFrame,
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

	/** Gap between the mesh bottom and the ground where the cut starts as a point. It grows as the mesh comes down and reaches full size at Max Ground Gap. At 0, or any value not above Max Ground Gap, the grass switches off at once, and so do outlines that bend around their own middle, like a U shape. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (EditCondition = "bOnlyNearGround", ClampMin = "0", Units = "cm"))
	float FadeStartGapCm = 0.0f;

	/** Maximum gap between the mesh bottom and the ground under it that still clears grass. Landscape fields measure to the lowest loaded collision under the outline, plane fields to the grass plane. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (EditCondition = "bOnlyNearGround", ClampMin = "0", Units = "cm"))
	float MaxGroundGapCm = 50.0f;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetOnlyNearGround(bool bInOnlyNearGround, float InMaxGroundGapCm);

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetFadeStartGap(float InFadeStartGapCm);

	/** How often the grass is updated while this actor moves: 4 times a second, every second frame, or every frame. Each update redraws every exclusion in the level, so use the two frame choices only for the few things that need them. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	EGridSampleGrassExclusionUpdateRate UpdateRate = EGridSampleGrassExclusionUpdateRate::FourTimesPerSecond;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetUpdateRate(EGridSampleGrassExclusionUpdateRate InUpdateRate);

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
	/** Movement asks for an update at the chosen rate. */
	void OnOwnerMoved();
	/** Subscribe and update again next tick, after meshes added later this frame have registered. */
	void RefreshOnNextTick(FTimerManager& TimerManager);

	TArray<TWeakObjectPtr<UMeshComponent>> ObservedMeshes;
	/** Watched when the root is not a mesh, so a custom outline follows an actor that has no meshes. */
	TWeakObjectPtr<USceneComponent> ObservedRoot;
};
