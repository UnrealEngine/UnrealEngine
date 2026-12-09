// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "NavigationPolygonRecordingMessages.generated.h"

UENUM()
enum class ENavigationPolygonRecordingResult : uint8
{
	Accepted,
	Rejected,
	Unavailable
};

UENUM()
enum class ENavigationPolygonRecordingReason : uint8
{
	None,
	AwaitingRecording,
	IdentityMismatch,
	ChannelUnavailable,
	RecordingUnavailable,
	ApplyFailed,
	SessionReset,
	ControlCapacity,
	InvalidMutation
};

/** Controls one concrete Rewind runtime; read-only queries can bootstrap its session identity. */
USTRUCT(MinimalAPI)
struct FNavigationPolygonRecordingRequestMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid RequestId;

	UPROPERTY()
	FGuid SessionId;

	UPROPERTY()
	FGuid InstanceId;

	/** Mutations name the process identity returned by its latest status readback. */
	UPROPERTY()
	FGuid RuntimeId;

	/** Sending control client; its sequence makes delayed mutation retries harmless. */
	UPROPERTY()
	FGuid ControlClientId;

	/** Monotonically increases for new mutations from ControlClientId, never for retries. */
	UPROPERTY()
	uint64 MutationSequence = 0;

	/** Replay-protection generation obtained from the runtime's latest readback. */
	UPROPERTY()
	uint64 ControlEpoch = 0;

	UPROPERTY()
	bool bSetEnabled = true;

	UPROPERTY()
	bool bEnabled = false;

	/** Applies the sending editor's limits with this ordered mutation (or standalone when bSetEnabled is false). */
	UPROPERTY()
	bool bSetRecordingLimits = false;

	/** Side length of each polygon recording area, in tiles. */
	UPROPERTY()
	int32 PolygonWindowTiles = 5;

	/** Shared polygon recording allowance, in bytes per second. */
	UPROPERTY()
	int32 PolygonBytesPerSecond = 262144;
};

/** Reports actual channel readback separately from the preference armed for a later recording. */
USTRUCT(MinimalAPI)
struct FNavigationPolygonRecordingStatusMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid RequestId;

	UPROPERTY()
	FGuid SessionId;

	UPROPERTY()
	FGuid InstanceId;

	/** Identifies this runtime process even when command-line application IDs are reused. */
	UPROPERTY()
	FGuid RuntimeId;

	UPROPERTY()
	uint64 StateRevision = 0;

	/** Mutations from earlier generations are rejected after bounded client tracking rotates. */
	UPROPERTY()
	uint64 ControlEpoch = 0;

	UPROPERTY()
	ENavigationPolygonRecordingResult Result = ENavigationPolygonRecordingResult::Unavailable;

	UPROPERTY()
	ENavigationPolygonRecordingReason Reason = ENavigationPolygonRecordingReason::RecordingUnavailable;

	UPROPERTY()
	bool bDesiredEnabled = false;

	UPROPERTY()
	bool bChannelAvailable = false;

	UPROPERTY()
	bool bChannelEnabled = false;

	UPROPERTY()
	bool bRecordingStarted = false;

	/** True when the next recording will record polygons by default (no explicit UI preference overrides the runtime default). */
	UPROPERTY()
	bool bRecordPolygonsByDefault = false;

	/** Active controller area size, or zero when this runtime uses its local limits. */
	UPROPERTY()
	int32 PolygonWindowTiles = 0;

	/** Active controller allowance in bytes per second, or zero when local limits apply. */
	UPROPERTY()
	int32 PolygonBytesPerSecond = 0;
};

/**
 * Editor camera location that one concrete runtime adds as a polygon recording viewpoint while it records polygons.
 * The runtime sends no reply and ignores it in every other state.
 */
USTRUCT(MinimalAPI)
struct FNavigationPolygonRecordingViewpointMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid SessionId;

	UPROPERTY()
	FGuid InstanceId;

	/** Target process identity returned by the recording status. */
	UPROPERTY()
	FGuid RuntimeId;

	/** The runtime keeps one viewpoint per sending editor instance. */
	UPROPERTY()
	FGuid EditorInstanceId;

	UPROPERTY()
	FVector Location = FVector::ZeroVector;

	/** Seconds the runtime keeps the viewpoint; zero removes this editor's retained viewpoint. */
	UPROPERTY()
	float LifetimeSeconds = 0.f;
};

