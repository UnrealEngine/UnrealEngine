// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Components/SceneComponent.h"

#include "HoldoutCompositeViewProjectionComponent.generated.h"

class UCameraComponent;
class UMaterialParameterCollection;
class UWorld;

UCLASS(HideCategories = (Activation, Transform, Lighting, Rendering, Tags, Cooking, Physics, LOD, AssetUserData, Navigation), editinlinenew, meta = (BlueprintSpawnableComponent, DisplayName = "Camera View Projection"))
class HOLDOUTCOMPOSITE_API UHoldoutCompositeViewProjectionComponent : public UActorComponent
{
	GENERATED_UCLASS_BODY()

public:
	//~ Begin UObject interface
	virtual void PostInitProperties() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostEditImport() override;
	virtual void PostLoad() override;
	//~ End UObject interface

	//~ Begin UActorComponent interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~ End UActorComponent interface

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif //WITH_EDITOR

	/* Whether or not the component activates the view-projection matrix Material Parameter Collection update. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CameraProjection")
	bool bIsEnabled = true;

	/** The Material Parameter Collection in which the view-projection matrix should be stored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CameraProjection")
	TObjectPtr<UMaterialParameterCollection> MaterialParameterCollection;

	/** Parameter name of the first element of the transform in the Material Parameter Collection set above.  Requires space for 4 vectors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CameraProjection")
	FName MatrixParameterName;

	/** The CineCameraComponent whose view-projection matrix is used. */
	UPROPERTY(EditInstanceOnly, AdvancedDisplay, Category = "CameraProjection", meta = (UseComponentPicker, AllowedClasses = "/Script/Engine.CameraComponent, /Script/CinematicCamera.CineCameraComponent"))
	FComponentReference TargetCameraComponent;

	/** Force update the Material Parameter Collection this frame. */
	UFUNCTION(BlueprintCallable, Category = "CameraProjection")
	void ForceUpdate();

private:
	/** If TargetCameraComponent is not set, initialize it to the first CineCameraComponent on the same actor as this component */
	void InitDefaultCamera();
	
	/** Update the Material Parameter Collection with the camera view transform information. */
	void UpdateProjection(UWorld* InWorld) const;

	/** Cached most recent target camera, used to clean up the old camera when the user changes the target */
	UPROPERTY()
	TObjectPtr<UCameraComponent> LastCameraComponent = nullptr;

	/** Cached view projection matrix, to avoid needless MPC updates. */
	mutable FMatrix LastViewProjectionMatrix = FMatrix::Identity;

	/* Post-viewport update callback. */
	FDelegateHandle OnWorldPreSendAllEndOfFrameUpdatesHandle;
};

