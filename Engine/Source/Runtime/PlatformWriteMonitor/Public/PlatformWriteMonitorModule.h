// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PlatformWriteMonitorProvider.h"

class IPlatformWriteMonitorProvider;

class IPlatformWriteMonitorModule : public IModuleInterface
{
public:
	static IPlatformWriteMonitorModule& Get()
	{
		return FModuleManager::GetModuleChecked<IPlatformWriteMonitorModule>("PlatformWriteMonitor");
	}

	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("PlatformWriteMonitor");
	}

	// Returns the active platform provider, or nullptr if none is registered.
	virtual IPlatformWriteMonitorProvider* GetProvider() const = 0;

	// Returns the most recent write data
	virtual FPlatformWriteInfo GetLatestWriteInfo() const = 0;


	// ...write throttling support...

	enum class EWriteUrgency : uint8
	{
		Idle,        // low demand; smaller writes may not get permission
		Normal,      // generally writes at recommended rate
		Burst,       // used when a write is critical (i.e. buffer is nearly full)... eligible for a short duration of additional write rate
		Unthrottled, // use this with great care because it bypasses most write limit guardrails... only ops rate is honored and the byte write rate is ignored
	};

	struct FSubscriberConfig
	{
		// nothing yet - future-proofing
	};

	struct FWritePermission
	{
		uint32 AllowedBytes       = 0;          // when this is 0, write is denied and the caller should wait DeferMs
		uint32 DeferMs            = 0;          // suggested retry delay when denied
		uint64 AdvisedBytesPerSec = MAX_uint64; // subscriber's allocated rate; MAX_uint64 = unconstrained (if the caller wishes to manage writes themselves)
		uint32 AdvisedOpsPerMin   = 0;          // subscriber's allocated ops rate; 0 = unconstrained (if the caller wishes to manage writes themselves)
	};

	using FSubscriberHandle = int32;
	static constexpr FSubscriberHandle InvalidSubscriberHandle = INDEX_NONE;

	// special value for TryBeginWrite/EndWrite's estimated ops, requesting that the ops count is estimated internally instead of trusting the caller's guess.
	static constexpr uint32 EstimateOpsFromProvider = MAX_uint32;

	// Register a subscriber; returns a handle. Name is for logging only.
	virtual FSubscriberHandle RegisterWriteSubscriber(const TCHAR* Name, const FSubscriberConfig& Config) = 0;

	// Unregister and clear Handle. No-op if Handle is InvalidSubscriberHandle.
	virtual void UnregisterWriteSubscriber(FSubscriberHandle& Handle) = 0;

	// Set urgency for this subscriber. No-op if unchanged.
	virtual void UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency) = 0;

	// Request permission to write MinBytes..MaxBytes. EstimatedOps includes any flush ops that will follow.
	virtual FWritePermission TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes, uint32 EstimatedOps = EstimateOpsFromProvider) = 0;

	// Notify write completion. Returns suggested delay ms before next write. RevisedEstimatedOps is never the verified true ops count, just a (possibly better-informed) estimate.
	virtual uint32 EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 RevisedEstimatedOps = EstimateOpsFromProvider) = 0;
};
