// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneComponent.h"
#include "Inputs/IWaterInput.h"
#include "Inputs/WaterInputRegistration.h"
#include "Math/Box2D.h"
#include "UObject/SoftObjectPtr.h"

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

	/** Recompute ownership after geometry changes, including runtime edits to sibling bounds components. Availability changes preserve a saved assignment. */
	WATER_API virtual void UpdateWaterZone(bool bReassign = true);

	// Begin UActorComponent interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;
	// End UActorComponent interface

	// Begin UObject interface
#if WITH_EDITOR
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif
	// End UObject interface

	// Begin IWaterInput interface
	virtual FWaterInputProxy* CreateWaterInputProxy() const override { return nullptr; }
	WATER_API virtual AWaterZone* GetWaterZone() const override;
	// End IWaterInput interface
	
protected:
	virtual FBox2D GetWaterInputZoneBounds() const;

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
	friend class UWaterInputsSubsystem;
	void UpdateWaterZoneFromNotification(bool bReassign);
	void OnWaterZonesChanged(bool bReassign, const FSoftObjectPath& DeletedZone);

	/** Authored ownership survives loading, cooking and temporary zone unavailability. */
	UPROPERTY(TextExportTransient)
	TSoftObjectPtr<AWaterZone> OwningWaterZone;

	/** Registration itself updates transforms; only subsequent transforms are deliberate geometry edits. */
	bool bCanUpdateZoneFromTransform = false;

	/** Retains registration until this component unregisters. */
	FWaterInputHandle InputHandle;
};
