// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "PerceptionDrawing.h"
#include "Subsystems/WorldSubsystem.h"

#include "PerceptionDebugDrawSubsystem.generated.h"

class FLevelEditorViewportClient;

namespace verse
{
	class component;
	class sight_detector_component;
}

/** Ownerless primitive holding the latest perception snapshot; its proxy draws only in views with the Perception show flag unless told to ignore it. */
UCLASS(Transient, NotBlueprintable)
class UPerceptionDebugDrawComponent final : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	/** Configures the component to draw only: no collision, shadows, navigation or selection. */
	UPerceptionDebugDrawComponent();

	/** Recreates the render state only when the snapshot differs from the current one, and returns whether it did. */
	bool SetDrawData(TArray<UE::VersePerception::Editor::FSightConeDrawData>&& InCones, TArray<UE::VersePerception::Editor::FVolumeDrawData>&& InVolumes,
		TArray<UE::VersePerception::Editor::FLineDrawData>&& InLines = {}, TArray<UE::VersePerception::Editor::FMarkerDrawData>&& InMarkers = {});

	/** Sets whether the proxy draws in every view, regardless of the Perception show flag. */
	void SetIgnoreShowFlag(bool bInIgnoreShowFlag);

	//~ Begin UPrimitiveComponent Interface
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	//~ End UPrimitiveComponent Interface

private:
	/** Sight cones in the current snapshot. */
	TArray<UE::VersePerception::Editor::FSightConeDrawData> Cones;

	/** Spatial volumes in the current snapshot. */
	TArray<UE::VersePerception::Editor::FVolumeDrawData> Volumes;

	/** Line segments in the current snapshot. */
	TArray<UE::VersePerception::Editor::FLineDrawData> Lines;

	/** Point markers in the current snapshot. */
	TArray<UE::VersePerception::Editor::FMarkerDrawData> Markers;

	/** Whether the proxy draws regardless of the Perception show flag. */
	bool bIgnoreShowFlag = false;

	/** Union of every shape's bounds; invalid when the snapshot is empty. */
	FBox DrawBounds = FBox(ForceInit);
};

/** Draws perception in editor worlds, gathering only while a viewport shows the Perception flag. */
UCLASS()
class UPerceptionDebugDrawSubsystem final : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem Interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface

	//~ Begin FTickableGameObject Interface
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return true; }
	//~ End FTickableGameObject Interface

	/** Stops drawing while suspended, so another overlay can draw this world alone. */
	void SetSuspended(bool bInSuspended);

private:
	/** Level viewports on this world whose rendered show flags include Perception. */
	TArray<FLevelEditorViewportClient*> GetPerceptionViewports() const;

	/** Re-collects the sight detectors and spatial participants in this world. */
	void RefreshTrackedComponents();

	/** Returns the draw component, creating and registering it on first use. */
	UPerceptionDebugDrawComponent& GetOrCreateDrawComponent();

	/** Component the snapshot is drawn through. */
	UPROPERTY(Transient)
	TObjectPtr<UPerceptionDebugDrawComponent> DrawComponent;

	/** Sight detectors found by the last refresh. */
	TArray<TWeakObjectPtr<verse::sight_detector_component>> Detectors;

	/** Spatial emitters and detectors found by the last refresh. */
	TArray<TWeakObjectPtr<verse::component>> SpatialParticipants;

	/** Time, in FPlatformTime seconds, of the next RefreshTrackedComponents. */
	double NextRefreshTime = 0.0;

	/** Whether any viewport showed Perception on the previous tick. */
	bool bWasShown = false;

	/** Whether drawing is suspended by SetSuspended. */
	bool bSuspended = false;
};
