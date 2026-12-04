// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "Inputs/IWaterInput.h"
#include "Inputs/WaterInputRegistration.h"

#include "WaterInputComponent.generated.h"

/** Optional base/common class for water input actor components that includes some common settings logic to respond to user editing. */
UCLASS(Abstract, ClassGroup = (Water), meta = (BlueprintSpawnableComponent))
class UWaterInputComponent
	: public USceneComponent
	, public IWaterInput
{
	GENERATED_BODY()

public:
	UWaterInputComponent(const FObjectInitializer& ObjectInitializer);

	/** Updates the authored weight and marks the registered input for republication. */
	UFUNCTION(BlueprintSetter, Category = "Settings")
	WATER_API void SetWeight(float InWeight);

	// Begin UActorComponent interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	// End UActorComponent interface

	// Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif
	// End UObject interface

	// Begin IWaterInput interface
	virtual FWaterInputProxy* CreateWaterInputProxy() const override { return nullptr; }
	// End IWaterInput interface
	
protected:
	virtual void OnUpdateTransform(EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport = ETeleportType::None) override;

	virtual void RegisterInput();
	virtual void UnregisterInput();

	void DirtyRenderState();

protected:
	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bActive = true;

	UPROPERTY(EditAnywhere, Interp, BlueprintReadWrite, BlueprintSetter = SetWeight, Category = "Settings", meta = (UIMin = "0.0", UIMax = "1.0", EditCondition="bActive"))
	float Weight = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bActive"))
	float Feather = 600.0f;

	/** Larger priority draws later. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bActive"))
	int32 Priority = 0;

private:
	/** Retains registration until this component unregisters. */
	FWaterInputHandle InputHandle;
};
