// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionModifierComponent.h"
#include "WaterBrushActorInterface.h"
#include "MeshPartitionWaterModifier.generated.h"

#define UE_API MESHPARTITIONWATER_API

class UWaterBodyComponent;
class UWaterSplineComponent;
class AWaterBody;

namespace UE::MeshPartition
{
/**
* Base MegaMeshModifierComponent for all Water-MegaMesh interactions.
*/
UCLASS(MinimalAPI, Abstract, meta=(BlueprintSpawnableComponent))
class UWaterModifier : public MeshPartition::UModifierComponent
{
	GENERATED_BODY()

public:
	UE_API UWaterModifier();

	// UObject
	UE_API virtual void Serialize(FArchive& Ar) override;

	// USceneComponent Implementation
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	UE_API virtual void CheckForErrors() override;
	// End USceneComponent Implementation

	// Begin MeshPartition::UModifierComponent Implementation
	UE_API virtual TArray<FBox> ComputeBounds() const override;
	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const override;
	UE_API virtual void PostProcessSection(AActor* InSection) override;
	UE_API virtual void DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const override;
	// End MeshPartition::UModifierComponent Implementation

	UE_API bool IsEnabled() const;

	void SetMaxZDistance(const double InMaxZDistance) { MaxZDistance = InMaxZDistance; }
	double GetMaxZDistance() const { return MaxZDistance; }
	
protected:

	UE_API void OnWaterBodyChanged(const IWaterBrushActorInterface::FWaterBrushActorChangedEventParams& OnBrushActorChanged);

	static UE_API float CalculateVertexFalloffHeight(float& InOutInternalBlendWeight, bool bIsInside, float WaterHeight, float DistanceFromSpline, float TargetHeight, float MeshZ, const FWaterBodyHeightmapSettings& HeightmapSettings, const FWaterCurveSettings& CurveSettings);
	// helper to calculate basic weightmap alpha (not accounting for ModulationTexture)
	static UE_API float CalculateVertexWeight(bool bIsInside, float DistanceFromSpline, const FWaterBodyWeightmapSettings& WeightmapSettings);
	// helper to register water weightmaps
	static UE_API void RegisterWaterWeightmaps(const TMap<FName, FWaterBodyWeightmapSettings>& WeightMaps, FInstanceInfo& Instance);
	/** @return Max horizontal distance outside the water shape affected by the height or weightmap falloffs */
	UE_API double GetMaxFalloffDistance(const UWaterBodyComponent& WaterBodyComponent) const;
	/** Affected box in the water body component's local space */
	UE_API FBox ComputeLocalBounds(const UWaterBodyComponent& WaterBodyComponent) const;

	/** Utilities functions to retrieve water components from the parent water body actor */
	UE_API AWaterBody* GetWaterBodyActor() const;
	UE_API UWaterBodyComponent* GetWaterBodyComponent() const;
	UE_API UWaterSplineComponent* GetWaterSpline() const;

protected:
	/* The maximum vertical distance this modifier will affect the terrain */
	UPROPERTY(EditAnywhere, Category = Terrain)
	double MaxZDistance = 10000.;

	UPROPERTY(EditAnywhere, Category = Terrain, meta = (InlineEditConditionToggle))
	bool bWarnOnLargeAngleFalloffBounds = true;

	/* Map check warns when angle falloff expands the bounds by more than this multiple of the water body's size */
	UPROPERTY(EditAnywhere, Category = Terrain, meta = (EditCondition = "bWarnOnLargeAngleFalloffBounds", ClampMin = "0"))
	float AngleFalloffBoundsWarningScale = 1.f;

	/** When true, draws the affected area as a box aligned to the water body */
	UPROPERTY(EditAnywhere, Category = "Modifier|Visualization")
	bool bDrawLocalBounds = true;

	/** When true, draws the affected area as an axis-aligned box */
	UPROPERTY(EditAnywhere, Category = "Modifier|Visualization")
	bool bDrawWorldBounds = false;

	/* Name of the weight channel used to pass height blend info between overlapping water modifiers */
	static UE_API FName InternalWaterWeightChannelName;
};
} // namespace UE::MeshPartition

#undef UE_API
