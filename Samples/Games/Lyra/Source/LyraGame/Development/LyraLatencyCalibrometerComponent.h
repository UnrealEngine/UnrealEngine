// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ControllerComponent.h"

#include "LyraLatencyCalibrometerComponent.generated.h"

namespace EEndPlayReason { enum Type : int; }

class APlayerController;
class IConsoleVariable;
class ULyraLatencyCalibrometerWidget;

/**
 * Controller component that owns the input-to-display latency calibrometer: a square in the bottom-right of the
 * screen that turns white while a test key is held. Self-contained — it manages the widget lifecycle, the
 * input.latency.calibrometer CVar subscription, and the raw key binding that drives the square. Added to
 * ALyraPlayerController in non-shipping builds; stays inert unless the owning controller is local and the CVar
 * is enabled.
 */
UCLASS()
class ULyraLatencyCalibrometerComponent : public UControllerComponent
{
	GENERATED_BODY()

public:
	ULyraLatencyCalibrometerComponent(const FObjectInitializer& ObjectInitializer);

	//~UControllerComponent interface
	/** Forwarded by the owning player controller once its input system is up; the test key is bound here. */
	virtual void ReceivedPlayer() override;
	//~End of UControllerComponent interface

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	/** Fired when input.latency.calibrometer changes so the widget can be shown/hidden at runtime. */
	void OnCalibrometerCVarChanged(IConsoleVariable* Variable);

	/** Creates or removes the calibrometer widget to match the CVar and local-controller state. */
	void UpdateCalibrometerWidget();

	/** Binds the test key on the player controller's own input component; the binding is torn down with the controller. */
	void BindCalibrometerInput();

	/** Test-key handlers that turn the square white while held and black on release. */
	void OnCalibrometerInputPressed();
	void OnCalibrometerInputReleased();

	/** Square latency-calibration widget; only exists while the CVar is on and the controller is local. */
	UPROPERTY(Transient)
	TObjectPtr<ULyraLatencyCalibrometerWidget> CalibrometerWidget = nullptr;

	FDelegateHandle CalibrometerCVarChangedHandle;

	/** Guards against binding the test key more than once. */
	bool bInputBound = false;
};
