// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "HAL/PreprocessorHelpers.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectMacros.h"
#include "ChaosLog.h"
#include "StructUtils/InstancedStruct.h"
#include "NetworkPhysicsActionPayload.generated.h"

USTRUCT()
struct FNetworkPhysicsActionPayload
{
	GENERATED_BODY()

	virtual ~FNetworkPhysicsActionPayload() = default;

	enum EActionAuthorStyle : uint8
	{
		Authority = 0, // Performed server-side, replicated and applied to clients
		Predicted = 1, // Predicted and applied client-side, performed server-side, replicated to clients where the predicted action gets overwritten
		PredictedAutonomousOnly = 2, // Predicted and applied on the autonomous client, performed server-side, replicated to clients where the predicted action gets overwritten
		Proposed = 3, // Predicted and applied client-side, replicated to server, performed server-side and compared with the proposed action from the autonomous proxy and if close enough the server uses the clients proposed action, then replicated to where the proposed action gets overwritten
		ProposedAutonomousOnly = 4 // Predicted and applied on the autonomous client, replicated to server, performed server-side and compared with the proposed action from the autonomous proxy and if close enough the server uses the clients proposed action, then replicated to where the proposed action gets overwritten
	};
	virtual const EActionAuthorStyle GetAuthorStyle() const { return EActionAuthorStyle::Authority; };

	UPROPERTY()
	int32 ServerFrame = INDEX_NONE;

	UPROPERTY()
	uint32 SourceId = 0u;

	UPROPERTY()
	uint16 ActionId = 0u;

	virtual bool IsNearlyEqual(const FNetworkPhysicsActionPayload& Other) const
	{
		ensureMsgf(false, TEXT("FNetworkPhysicsActionPayload::IsNearlyEqual is not overridden for an action."));
		return false;
	}

	virtual void DebugAction() const { UE_LOGF(LogChaos, Log, "		DEBUG || ActionPayload || DebugAction() Not Implemented!"); }

	/**
	 * Client: when true, a predicted copy of this action stays active after it is applied, and applies again in a resimulation that starts before its frame.
	 * It is retired when the server confirms it, or when server state for its frame arrives without a confirmation. A producer that enqueues the action
	 * again in each resimulation (for example from a physics thread simulation) does not need this. Gated by np2.Resim.NetworkedActions.ReplayUnconfirmedPredicted.
	 */
	virtual bool ShouldReplayUnconfirmedPrediction() const { return false; }
};

// Physics Thread Action Handler Interface API
class INetworkPhysicsActionHandler_Internal
{
protected:
	virtual ~INetworkPhysicsActionHandler_Internal() = default;

public:
	virtual void ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance) = 0;
};