// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NameTypes.h"

#include "MTFStatePushMessages.generated.h"

// One snapshot of a worker state channel (see MTFStateChannels.h).
USTRUCT()
struct FMTFStatePushPayload
{
	GENERATED_BODY()

	UPROPERTY()
	FName Channel;

	// Per worker process and channel, +1 per snapshot and never reused, so the controller drops replays and finds gaps.
	UPROPERTY()
	int64 Sequence = 0;

	// GFrameCounter at the snapshot (the same counter as FMTFOpReply::RanAtFrame and RepliedAtFrame); int64 because uint64 zeroes through MessageBus.
	UPROPERTY()
	int64 WorkerFrame = 0;

	UPROPERTY()
	double WorkerSeconds = 0.0;

	// The channel struct, marshalled like an op return value.
	UPROPERTY()
	TArray<uint8> Payload;

	// Payload holds values only (unversioned property serialization), not tagged properties; the reader follows the writer.
	UPROPERTY()
	bool bUnversioned = false;

	// UE::MTF::GetStateSchemaHash of the channel struct; the controller rejects an unversioned Payload whose struct layout differs from its own.
	UPROPERTY()
	uint32 SchemaHash = 0;
};

// All state channel snapshots of one worker frame, sent reliably to the controller that set the channels.
// Without States it is a keep-alive: the worker's push stream sent nothing for MTF.E2E.StateKeepAliveSeconds.
USTRUCT()
struct FMTFWorkerStatePush
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid SessionGuid;

	UPROPERTY()
	FName RoleTag;

	// Per push stream (one worker, one controller): 1 for the first message of a session, +1 per message with States, so the controller finds lost messages and asks the worker for them.
	// A keep-alive carries the last one without counting, so a lost last message shows up. int64 never wraps in practice (~1e9 years at 240 messages a second).
	// Compare only with UE::MTF::IsMessageSequenceNewer.
	UPROPERTY()
	int64 MessageSequence = 0;

	UPROPERTY()
	TArray<FMTFStatePushPayload> States;
};

namespace UE::MTF
{
	// Wrap-safe: true when Candidate is after Reference in message sequence order.
	inline bool IsMessageSequenceNewer(int64 Candidate, int64 Reference)
	{
		return static_cast<int64>(static_cast<uint64>(Candidate) - static_cast<uint64>(Reference)) > 0;
	}
}
