// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimeManagement/DisplayClusterCustomTimeStep.h"

#include "Cluster/IDisplayClusterClusterManager.h"
#include "Engine/Engine.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "TimeManagement/IDisplayClusterTimeManagementFacade.h"

#include "DisplayClusterEnums.h"
#include "DisplayClusterTimeManagementLog.h"
#include "IDisplayCluster.h"
#include "IDisplayClusterTimeManagementModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DisplayClusterCustomTimeStep)


namespace UE::nDisplay::TimeManagement::Private
{
	/** FFrameRate::IsValid() accepts a zero numerator, which would make the frame period infinite. */
	static bool IsUsableFrameRate(const FFrameRate& FrameRate)
	{
		return FrameRate.IsValid() && FrameRate.Numerator > 0;
	}

	/** How long the primary looks for a frame rate before it warns: long enough for the media provider, which binds on
	 *  the first rendered frame, to have answered even after a slow first frame. */
	static constexpr double NoFrameRateWarningSeconds = 5.0;
	static constexpr int32 NoFrameRateWarningUpdates = 30;
}


UDisplayClusterCustomTimeStep::UDisplayClusterCustomTimeStep()
	: bUseExplicitFrameRate(false)
	, ExplicitFrameRate(24, 1)
	, MaxFrameDrift(1)
{
}

FString UDisplayClusterCustomTimeStep::GetDisplayName() const
{
	return GetName();
}

bool UDisplayClusterCustomTimeStep::Initialize(class UEngine* InEngine)
{
	bRunningCluster  = false;
	CurrentSyncState = ECustomTimeStepSynchronizationState::Error;

	// Some safety
	if (!IsValid(InEngine) || !IDisplayCluster::IsAvailable())
	{
		UE_LOGF(LogDisplayClusterTimeManagement, Warning, "DCCustomTimeStep: Couldn't initialize - invalid engine or DisplayCluster module unavailable");
		return false;
	}

	// Make sure we're in cluster mode
	bRunningCluster = (IDisplayCluster::Get().GetOperationMode() == EDisplayClusterOperationMode::Cluster);
	if (!bRunningCluster)
	{
		UE_LOGF(LogDisplayClusterTimeManagement, Warning, "DCCustomTimeStep: Couldn't initialize - invalid operation mode");
		return false;
	}

	// Detection is in progress. The actual frame rate will be determined later when data becomes available.
	CurrentSyncState     = ECustomTimeStepSynchronizationState::Synchronizing;
	SynchronizingSince   = FPlatformTime::Seconds();
	SynchronizingUpdates = 0;
	bWarnedNoFrameRate   = false;

	UE_LOGF(LogDisplayClusterTimeManagement, Log, "DCCustomTimeStep: Initializing...");

	return true;
}

void UDisplayClusterCustomTimeStep::Shutdown(class UEngine* InEngine)
{
	bRunningCluster   = false;
	CurrentSyncState  = ECustomTimeStepSynchronizationState::Closed;
	ActiveFrameRate   = FFrameRate();
}

bool UDisplayClusterCustomTimeStep::UpdateTimeStep(class UEngine* InEngine)
{
	// If not cluster mode, then let the engine manage the time step
	if (!bRunningCluster)
	{
		return true;
	}

	// If in an error state, then let engine perform time management
	if (CurrentSyncState == ECustomTimeStepSynchronizationState::Error)
	{
		return true;
	}

	// Detect the frame rate on every node, so secondary nodes report the same synchronization state and
	// fixed frame rate as the primary instead of staying in Synchronizing for the whole session.
	if (CurrentSyncState == ECustomTimeStepSynchronizationState::Synchronizing)
	{
		DetectFrameRate();
	}

	// If not primary node, then nothing else to do. The primary node will propagate the actual time data.
	const IDisplayClusterClusterManager* const ClusterMgr = IDisplayCluster::Get().GetClusterMgr();
	if (!ClusterMgr || !ClusterMgr->IsPrimary())
	{
		return true;
	}

	// If it's already detected, then update engine time
	if (CurrentSyncState == ECustomTimeStepSynchronizationState::Synchronized)
	{
		// Update and return false, so the engine won't calculate on its own
		return UpdateEngineTime(ActiveFrameRate);
	}

	// Only the primary's frame rate paces the cluster, so until it finds one the whole cluster is on the engine's own time
	// step. Say so once rather than let the configured time step do nothing silently.
	if (!bWarnedNoFrameRate
		&& ++SynchronizingUpdates >= UE::nDisplay::TimeManagement::Private::NoFrameRateWarningUpdates
		&& FPlatformTime::Seconds() - SynchronizingSince >= UE::nDisplay::TimeManagement::Private::NoFrameRateWarningSeconds)
	{
		bWarnedNoFrameRate = true;
		UE_LOGF(LogDisplayClusterTimeManagement, Warning,
			"DCCustomTimeStep: No frame rate yet from the GPU or media output synchronization after %.1f s (%d frames), so the cluster runs on the engine's own time step until one reports it. "
			"A media output still starting reports it once it captures. Turn on Use Explicit Frame Rate in the nDisplay TimeStep to pace the cluster regardless.",
			FPlatformTime::Seconds() - SynchronizingSince, SynchronizingUpdates);
	}

	// Being here means we couldn't update the time step. Let the engine do that.
	return true;
}

ECustomTimeStepSynchronizationState UDisplayClusterCustomTimeStep::GetSynchronizationState() const
{
	return CurrentSyncState;
}

FFrameRate UDisplayClusterCustomTimeStep::GetFixedFrameRate() const
{
	if (CurrentSyncState == ECustomTimeStepSynchronizationState::Synchronized)
	{
		return ActiveFrameRate;
	}
	else
	{
		return FFrameRate(0, 0); // invalid value
	}
}

void UDisplayClusterCustomTimeStep::DetectFrameRate()
{
	// If explicit frame rate requested, use it
	if (bUseExplicitFrameRate)
	{
		if (UE::nDisplay::TimeManagement::Private::IsUsableFrameRate(ExplicitFrameRate))
		{
			ActiveFrameRate  = ExplicitFrameRate;
			CurrentSyncState = ECustomTimeStepSynchronizationState::Synchronized;
			UE_LOGF(LogDisplayClusterTimeManagement, Log, "DCCustomTimeStep: Using explicit frame rate - [%d/%d], MaxFrameDrift=%d",
				ExplicitFrameRate.Numerator, ExplicitFrameRate.Denominator, MaxFrameDrift);
		}
		else
		{
			UE_LOGF(LogDisplayClusterTimeManagement, Warning, "DCCustomTimeStep: Forced to use invalid frame rate - [%d/%d]", ExplicitFrameRate.Numerator, ExplicitFrameRate.Denominator);
			CurrentSyncState = ECustomTimeStepSynchronizationState::Error;
		}

		return;
	}

	// Make sure the time management module is up and running
	if (!IDisplayClusterTimeManagementModule::IsAvailable())
	{
		UE_LOGF(LogDisplayClusterTimeManagement, Error, "DCCustomTimeStep: DCTM module is unavailable");
		CurrentSyncState = ECustomTimeStepSynchronizationState::Error;
		return;
	}

	namespace UETM = UE::nDisplay::TimeManagement;

	// Time management facade API
	UETM::IDisplayClusterTimeManagementFacade& TMFacade = IDisplayClusterTimeManagementModule::Get().GetTimeManagementFacade();

	// Build the providers list sorted by priority.
	const UETM::FFrameRateDetectionDelegate* const FrameRateDetectors[] =
	{
		&TMFacade.GetFrameRateDetectionDelegate(UETM::EFrameRateDetectorType::GPU),
		&TMFacade.GetFrameRateDetectionDelegate(UETM::EFrameRateDetectorType::Media),
	};

	// Use the highest-priority provider that reports a usable frame rate. A bound provider without one
	// (no data yet, or none it can give) must not hide the next one.
	for (const UETM::FFrameRateDetectionDelegate* Provider : FrameRateDetectors)
	{
		if (!Provider || !Provider->IsBound())
		{
			continue;
		}

		UETM::FDCFrameRateDetectionInfo FrameRateInfo;
		Provider->Execute(FrameRateInfo);

		if (FrameRateInfo.FrameRate.IsSet() && UETM::Private::IsUsableFrameRate(FrameRateInfo.FrameRate.GetValue()))
		{
			CurrentSyncState = ECustomTimeStepSynchronizationState::Synchronized;
			ActiveFrameRate  = FrameRateInfo.FrameRate.GetValue();

			UE_LOGF(LogDisplayClusterTimeManagement, Log, "DCCustomTimeStep: Detected synchronized output frame rate [%d/%d], MaxFrameDrift=%d",
				ActiveFrameRate.Numerator, ActiveFrameRate.Denominator, MaxFrameDrift);
			return;
		}
	}

	// No usable rate yet. Keep trying: the media provider is only bound once media initializes
	// on the first rendered frame, which comes after the first time step update.
	CurrentSyncState = ECustomTimeStepSynchronizationState::Synchronizing;
}

bool UDisplayClusterCustomTimeStep::UpdateEngineTime(const FFrameRate& FrameRate)
{
	if (!UE::nDisplay::TimeManagement::Private::IsUsableFrameRate(FrameRate))
	{
		return true;
	}

	// Move "CurrentTime" from the previous frame to "LastTime" of the current one
	UpdateApplicationLastTime();

	// This is our "LastTime" of the current frame
	const double LastTime = FApp::GetLastTime();

	// The real (platform) time
	const double CurrentTime = FPlatformTime::Seconds();

	// Fixed frame duration based on the frame rate we've detected
	const double TargetPeriod = FrameRate.AsInterval();

	// Next simulation time if no catch up required. It might be changed while catching up.
	double DesiredNextTime = LastTime + TargetPeriod;

	// Difference between real time and simulation time.
	// * Positive - the simulation is running behind and needs to catch up.
	// * Negative - the simulation is running ahead and should wait for wall-clock time.
	const double DriftTime = CurrentTime - DesiredNextTime;

	// Absolute time drift to compare with the threshold
	const double DriftTimeAbs = FMath::Abs(DriftTime);

	// The time drift expressed in complete frames
	const int32 DriftFrames = FMath::FloorToInt(DriftTimeAbs / TargetPeriod);

	// Delta time to use on this frame. By default, it uses our fixed time step. However, it might
	// be changed if we need to catch up.
	double DeltaTime = TargetPeriod;

	// Idle time used to catch up with real time
	double IdleTime = 0;

	// Idle overshoot time
	double IdleOvershootTime = 0;

	// If overperforming, always sync to real time in order to properly sample input/tracking data
	if (DriftTime < 0)
	{
		// Sleep whole drift time to align the simulation time line with the real one
		IdleTime = DriftTimeAbs;
		FPlatformProcess::SleepNoStats(IdleTime);

		// Calculate oversleep
		IdleOvershootTime = FMath::Max(0.0, FPlatformTime::Seconds() - DesiredNextTime);

		UE_LOGF(LogDisplayClusterTimeManagement, VeryVerbose, "DCCustomTimeStep: Catching up from ahead (%d frames) - DriftTime=%f, IdleTime=%f, IdleOvershootTime=%f",
			DriftFrames, DriftTime, IdleTime, IdleOvershootTime);
	}
	// If underperforming, see if it's time to catch up with real time
	else if (DriftFrames > MaxFrameDrift)
	{
		// Step over the drifted frames as well as the current one, so the simulation ends up less than one frame behind real time.
		DeltaTime = (DriftFrames + 1) * TargetPeriod;
		// Also, recalculate the simulation time according to the new delta
		DesiredNextTime = LastTime + DeltaTime;

		UE_LOGF(LogDisplayClusterTimeManagement, Warning, "DCCustomTimeStep: Catching up from behind (%d frames) - DriftTime=%f, DeltaTime=%f",
			DriftFrames, DriftTime, DeltaTime);
	}

	UE_LOGF(LogDisplayClusterTimeManagement, VeryVerbose, "DCCustomTimeStep: LastTime=%f, NewCurTime=%f, DeltaTime=%f, PlatformTime=%f",
		LastTime, DesiredNextTime, DeltaTime, FPlatformTime::Seconds());

	// Update engine time according to our calculations
	FApp::SetCurrentTime(DesiredNextTime);
	FApp::SetDeltaTime(DeltaTime);
	FApp::SetIdleTime(IdleTime);
	FApp::SetIdleTimeOvershoot(IdleOvershootTime);

	// Returns false so the Engine won't have to perform TimeStep on its side.
	return false;
}
