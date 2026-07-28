// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Math/Color.h"
#include "AmbientLightingVolumeComponent.generated.h"

class FAmbientLightingVolumeSceneProxy;

UENUM()
enum class UAmbientLightingVolumeComponentShape : uint8
{
	Box = 0,
	Sphere = 1,
};

UCLASS(ClassGroup = Rendering, collapsecategories, hidecategories = (Object, Mobility, Activation, "Components|Activation"), editinlinenew, meta = (BlueprintSpawnableComponent, DevelopmentStatus = "Experimental"), MinimalAPI)
class UAmbientLightingVolumeComponent : public USceneComponent
{
	GENERATED_UCLASS_BODY()

	~UAmbientLightingVolumeComponent();

	/** Shape of the ambient lighting volume. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering")
	UAmbientLightingVolumeComponentShape VolumeShape = UAmbientLightingVolumeComponentShape::Box;

	/** Tint applied to the sky lighting contribution of this volume. 1 is neutral, below 1 darkens and above 1 brightens. Values above 1 are allowed but not recommended. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering", meta = (ClampMin = 0.0, UIMin = 0.0, UIMax = 2.0, HideAlphaChannel))
	FLinearColor Tint = FLinearColor::Gray;

	/** The distance over which the volume's influence transitions from full to zero. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering", meta = (UIMin = 0.1, UIMax = 1000, ClampMin = 0.1, SliderExponent = 2.0))
	float SoftTransitionDistance = 50.0f;

	/** The priority can be used as a way to override the sorting by distance. A lower value means the volume will be considered further away, i.e. it will draw behind the one with a higher priority value. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sorting", meta = (UIMin = "-127", UIMax = "127", ClampMin = -127, ClampMax = 127))
	int32 VolumeSortPriority = 0;

	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetTint(FLinearColor NewValue);

public:

	//~ Begin UObject Interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End UObject Interface

	/** Callback to create the rendering thread mirror. */
	ENGINE_API FAmbientLightingVolumeSceneProxy* CreateSceneProxy();

	// Tint is not restricted to [0,1]  but a large finite is still enforced as a sanity bound.
	static constexpr float MaxTint = 65504.0f; // Largest finite half float value.

protected:
	//~ Begin UActorComponent Interface.
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void SendRenderTransform_Concurrent() override;
	virtual void DestroyRenderState_Concurrent() override;
	//~ End UActorComponent Interface.

	void SendRenderTransformCommand();

private:

	FAmbientLightingVolumeSceneProxy* AmbientLightingVolumeSceneProxy;
};
