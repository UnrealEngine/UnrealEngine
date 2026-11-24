// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DisplayClusterConfigurationTypes_TimeManagement.h"

#include "DisplayClusterCustomTimeStep.generated.h"

struct FFrameRate;


/**
 * nDisplay custom timestep implementation.
 *
 * Philosophy:
 *
 *   * Uses quantized time steps derived from the current frame output synchronization.
 *   * Maintains fixed time step simulation across nDisplay nodes and minimizes media playback issues.
 *   * Corrects excessive drift between simulation time and physical time.
 *   * Supports fixed, explicitly specified time steps.
 *
 * Script: use_explicit_frame_rate, explicit_frame_rate and max_frame_drift are read/write attributes. The runtime
 * synchronization state and active frame rate (GetSynchronizationState, GetFixedFrameRate) are C++ only.
 */
UCLASS(editinlinenew, DisplayName = "nDisplay TimeStep")
class DISPLAYCLUSTERTIMEMANAGEMENT_API UDisplayClusterCustomTimeStep
	: public UDisplayClusterCustomTimeStepBase
{
	GENERATED_BODY()

public:

	/** Default constructor */
	UDisplayClusterCustomTimeStep();

public:

	//~ Begin UEngineCustomTimeStep
	virtual FString GetDisplayName() const override;
	virtual bool Initialize(class UEngine* InEngine) override;
	virtual void Shutdown(class UEngine* InEngine) override;
	virtual bool UpdateTimeStep(class UEngine* InEngine) override;
	virtual ECustomTimeStepSynchronizationState GetSynchronizationState() const override;
	//~ End UEngineCustomTimeStep

public:

	//~ Begin UFixedFrameRateCustomTimeStep
	virtual FFrameRate GetFixedFrameRate() const override;
	//~ End UFixedFrameRateCustomTimeStep

protected:

	/**
	 * Tries to detect the actual cluster frame rate. Also updates the current
	 * synchronization state based on the detection results.
	 */
	virtual void DetectFrameRate();

	/**
	 * Updates engine time according to the provided frame rate.
	 *
	 * @param FrameRate Frame rate used to calculate the time step.
	 * @return true if the Engine's TimeStep should also be performed; false otherwise.
	 */
	virtual bool UpdateEngineTime(const FFrameRate& FrameRate);

public:

	/** Whether an explicit frame rate should be used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (DisplayName = "Use Explicit Frame Rate"))
	bool bUseExplicitFrameRate;

	/** Frame rate used when an explicit frame rate is specified. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (DisplayName = "Explicit Frame Rate", EditCondition = "bUseExplicitFrameRate"))
	FFrameRate ExplicitFrameRate;

	/** Maximum allowed drift from physical time, expressed in frame periods (frames). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "9", UIMin = "0", UIMax = "9"))
	int32 MaxFrameDrift;

private:

	/** Whether we're running nDisplay in cluster operation mode */
	bool bRunningCluster = false;

	/** Current synchronization state */
	ECustomTimeStepSynchronizationState CurrentSyncState = ECustomTimeStepSynchronizationState::Closed;

	/** Frame rate based on the runtime cluster synchronization */
	FFrameRate ActiveFrameRate = FFrameRate(24, 1);

	/** Platform time when detection started, and how many primary updates have found no frame rate since */
	double SynchronizingSince = 0.0;
	int32 SynchronizingUpdates = 0;

	/** Whether the primary has warned that no frame rate was found */
	bool bWarnedNoFrameRate = false;
};
