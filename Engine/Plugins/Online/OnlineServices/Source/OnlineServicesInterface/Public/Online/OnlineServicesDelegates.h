// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Online/CoreOnline.h"
#include "Online/OnlineError.h"

namespace UE::Online {

class FOnlineError;
class IOnlineServices;

/**
 * Online services delegates that are more external to the online services themselves
 */

/**
 * Notification that a new online subsystem instance has been created
 *
 * @param NewSubsystem the new instance created
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnOnlineServicesCreated, TSharedRef<class IOnlineServices> /*NewServices*/);
extern ONLINESERVICESINTERFACE_API FOnOnlineServicesCreated OnOnlineServicesCreated;

// Notification params of OnAsyncOpCompleted delegate
struct FOnAsyncOpCompletedParams
{
	// The name of completed operation
	FString OpName;
	// The name of interface
	FString InterfaceName;
	// The OnlineServices instance
	TWeakPtr<IOnlineServices> OnlineServices;
	// The result of completed operation
	TOptional<UE::Online::FOnlineError> OnlineError;
	// The wall-clock duration of the operation from construction to completion; -1.0 until the op completes.
	double DurationInSeconds = -1.0;
	// Time spent waiting in the queue, from enqueue to processing start; 0.0 if the op was never queued.
	// This plus TimeProcessing need not equal DurationInSeconds: any pre-enqueue setup is excluded from both.
	double TimeInQueue = 0.0;
	// Time spent actively processing after leaving the queue; 0.0 if the op completed before processing began.
	double TimeProcessing = 0.0;
	// Opt-in per-step timings (name -> seconds) in the order steps resolved; empty unless the op recorded steps.
	// By convention callers record the failing step last when OnlineError is set, but this is not enforced here.
	TArray<TPair<FString, double>> ExplicitStepTimings;
};

/**
 * Notification that an online operation has completed
 *
 * !!!NOTE!!! The notification can happen on off-game threads, make sure the callbacks are thread-safe
 *
 * @param Params the struct FOnAsyncOpCompletedParams which contains related info
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnAsyncOpCompleted, const FOnAsyncOpCompletedParams& Params);
extern ONLINESERVICESINTERFACE_API FOnAsyncOpCompleted OnAsyncOpCompleted;

/* UE::Online */ }
