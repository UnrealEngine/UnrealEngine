// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "GridSampleGrassExclusionComponent.generated.h"

class FTimerManager;
class UMeshComponent;

/** Remove grass beneath this actor's meshes, including each instance of an instanced mesh. */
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

	/** Expand the mesh footprint, or shrink it with a negative value. The coverage sampling margin is added on top. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (Units = "cm"))
	float EdgeOffsetCm = 0.0f;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetEdgeOffsetCm(float InEdgeOffsetCm);

	/** Build footprints from simple collision. Use mesh bounds when disabled or when simple collision is unavailable. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	bool bTightFootprint = true;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetTightFootprint(bool bInTightFootprint);

	/** Clear grass only when the mesh bottom is within Max Ground Gap of the ground, leaving grass under elevated props. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion")
	bool bOnlyNearGround = false;

	/** Maximum gap between the mesh bottom and the ground under it that still clears grass. Landscape fields measure to the lowest loaded collision under the outline, plane fields to the grass plane. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass Exclusion", meta = (EditCondition = "bOnlyNearGround", ClampMin = "0", Units = "cm"))
	float MaxGroundGapCm = 50.0f;

	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void SetOnlyNearGround(bool bInOnlyNearGround, float InMaxGroundGapCm);

	/** Call after adding or removing meshes, changing mesh instances or geometry, or setting exclusion properties directly from C++. */
	UFUNCTION(BlueprintCallable, Category = "Grass Exclusion")
	GRIDSAMPLEGRASS_API void RefreshExclusion();

protected:
	virtual void OnRegister() override;
	virtual void BeginPlay() override;
	virtual void OnUnregister() override;

private:
	/** Listen for movement on every mesh of the owner, since each mesh's own transform places its footprint. */
	void UpdateMovementSubscriptions();
	void ClearMovementSubscriptions();
	/** Subscribe and update again next tick, after meshes added later this frame have registered. */
	void RefreshOnNextTick(FTimerManager& TimerManager);

	TArray<TWeakObjectPtr<UMeshComponent>> ObservedMeshes;
};
