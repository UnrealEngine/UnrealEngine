// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "NavigationPolygonRecordingMessages.h"
#include "Templates/Function.h"

class FText;
class IRewindDebugger;

enum class ENavigationPolygonControlState : uint8
{
	Unknown,
	Pending,
	On,
	Off,
	Armed,
	Unsupported,
	Failed,
	TimedOut
};

/** Actual readback and the user's latest preference are independent. */
struct FNavigationPolygonControlStatus
{
	ENavigationPolygonControlState State = ENavigationPolygonControlState::Unknown;
	ENavigationPolygonRecordingReason Reason = ENavigationPolygonRecordingReason::None;
	bool bDesiredEnabled = false;
	bool bConfirmed = false;
	bool bEnabled = false;
	bool bPending = false;
	FGuid InstanceId;
	FGuid SessionId;
	FGuid RuntimeId;
	FGuid RequestId;
	uint64 StateRevision = 0;
	uint64 ControlEpoch = 0;
};

/** Game-thread protocol state with injected transport and monotonic clock. */
class FNavigationPolygonControlClient
{
public:
	using FSend = TFunction<void(const FNavigationPolygonRecordingRequestMessage&)>;
	FNavigationPolygonControlClient(TFunction<double()> InClock, FSend InSend);
	void Select(FGuid InstanceId);
	void TransportChanged(bool bAvailable);
	bool SetDesired(bool bEnabled);
	/** Coalesces changed limits with the latest enablement preference, preserving retries. */
	void SetRecordingLimits(int32 WindowTiles, int32 BytesPerSecond);
	void Query(bool bReapplyDesired = false);
	void Tick();
	void Receive(const FNavigationPolygonRecordingStatusMessage& Message, uint64 ExpectedGeneration);
	const FNavigationPolygonControlStatus& GetStatus() const;
	uint64 GetGeneration() const;
	void Shutdown();

private:
	void Begin(bool bMutation, bool bLimitsOnly = false);
	void Send();
	void Invalidate();
	TFunction<double()> Clock;
	FSend SendRequest;
	FNavigationPolygonControlStatus Status;
	FNavigationPolygonRecordingRequestMessage Pending;
	FGuid MutationRequestId;
	FGuid ControlClientId = FGuid::NewGuid();
	uint64 MutationSequence = 0;
	uint64 PreferenceRevision = 0;
	uint64 PendingPreferenceRevision = 0;
	uint64 PendingStateRevision = 0;
	ENavigationPolygonControlState ConfirmedState = ENavigationPolygonControlState::Unknown;
	bool bConfirmedReadback = false;
	bool bConfirmedEnabled = false;
	uint64 Generation = 0;
	double StartedAt = 0.;
	int32 Sends = 0;
	int32 PolygonWindowTiles = 5;
	int32 PolygonBytesPerSecond = 262144;
	bool bTransportAvailable = false;
	bool bNeedsMutation = false;
	bool bHasPreference = false;
	bool bRecoveryRequired = false;
	bool bShutdown = false;
};

/** Sends the level editor camera to the selected runtime as one more polygon recording viewpoint; game thread only. */
class FNavigationCameraViewpointSender
{
public:
	using FSend = TFunction<void(const FNavigationPolygonRecordingViewpointMessage&)>;

	/** Controller cadence also bounds the shortest supported viewpoint interval. */
	static constexpr double ControllerTickInterval = 0.25;
	/** Smallest camera move, in centimeters, that sends a new location before a refresh is due. */
	static constexpr double MinimumMove = 100.;
	/** Intervals an unmoved camera waits before it sends its location again, so the runtime keeps it. */
	static constexpr int32 RefreshIntervals = 3;
	/** Intervals the runtime keeps a viewpoint without a newer message. */
	static constexpr int32 LifetimeIntervals = 5;

	explicit FNavigationCameraViewpointSender(FSend InSend);
	/** Releases the last viewpoint while its transport is still available. */
	void Release();
	/**
	 * Call on each controller tick. Sends only while the status is On, Interval is positive and a camera exists,
	 * at most once per effective interval, after movement or a refresh. A target or interval change sends at once.
	 */
	void Tick(double Now, double Interval, const FNavigationPolygonControlStatus& Status,
		const TOptional<FVector>& CameraLocation);

private:
	FSend SendViewpoint;
	FGuid TargetInstanceId;
	FGuid TargetSessionId;
	FGuid TargetRuntimeId;
	FVector SentLocation = FVector::ZeroVector;
	double SentAt = 0.;
	double SentInterval = 0.;
	bool bSent = false;
};

/** Shared control path for the Details toggle and console-driven validation. */
class FNavigationRecordingControl
{
public:
	static void Initialize();
	static void Shutdown();
	static void ObserveSelection(IRewindDebugger* Debugger);
	/** Returns request acceptance, never remote completion. */
	static bool SetPolygonsEnabled(bool bEnabled);
	static FNavigationPolygonControlStatus GetStatus();
	/** Explains the polygon recording toggle in the Details panel and viewport bar. */
	static FText GetPolygonsRecordingTooltip();
	/** Seconds between camera viewpoint messages from NavigationRewind.CameraViewpointInterval; 0 disables them. */
	static double GetCameraViewpointInterval();
	/** Play viewports use player viewpoints; editor and Simulate retain the editor camera. */
	static bool ShouldRecordEditorCamera(bool bPlayViewportActive, bool bSimulating);
};
