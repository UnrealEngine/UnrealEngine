// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PlatformWriteMonitorProvider.h"

#define UE_API PLATFORMWRITEMONITOR_API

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
		Unthrottled, // use this with great care because it bypasses both byte and ops write rate pacing entirely... hard byte/ops budget limits are still enforced
	};

	struct FSubscriberConfig
	{
		// Throttle this subscriber to this write rate instead of the provider's live advised rate, in bytes/sec. Only affects this subscriber. MAX_uint64 = use the live rate.
		uint64 FixedWriteBytesPerSec = MAX_uint64;

		// Throttle this subscriber to this ops rate instead of the provider's live advised rate, in ops/min. Only affects this subscriber. MAX_uint32 = use the live rate.
		uint32 FixedOpsPerMin = MAX_uint32;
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

	// Register a subscriber by unique name; returns a handle.
	virtual FSubscriberHandle RegisterWriteSubscriber(const TCHAR* Name, const FSubscriberConfig& Config) = 0;

	// Unregister and clear Handle. No-op if Handle is InvalidSubscriberHandle.
	virtual void UnregisterWriteSubscriber(FSubscriberHandle& Handle) = 0;

	// Set urgency for this subscriber. No-op if unchanged.
	virtual void UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency) = 0;

	// Request permission to write MinBytes..MaxByte.
	virtual FWritePermission TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes) = 0;

	// Notify write completion. Returns suggested delay ms before next write. AdditionalBytesWritten reports a second distinct write from the same operation (e.g. a journal commit).
	virtual uint32 EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 AdditionalBytesWritten = 0) = 0;

#if !UE_BUILD_SHIPPING

	static constexpr int32 DebugHistoryMinutes = 10;

	struct FMinuteSample
	{
		int64  MinuteIndex  = INDEX_NONE;
		uint64 BytesWritten = 0;
		uint32 OpsCount     = 0;
	};

	using FMinuteHistory = TArray<FMinuteSample, TInlineAllocator<DebugHistoryMinutes>>;

	struct FSubscriberDebugInfo
	{
		FString       Name;
		bool          bIsRegistered     = true;
		EWriteUrgency Urgency           = EWriteUrgency::Normal;

		EWriteUrgency LastUrgency       = EWriteUrgency::Normal;
		uint32        LastWrittenBytes  = 0;
		double        LastBytesPerSec   = 0.0;
		double        LastOpsPerMin     = 0.0;
		float         LastWriteSeconds  = 0.0f;
		int64         NextAllowedCycles = 0;
		const TCHAR*  DelayReasonMsg    = nullptr;

		FMinuteHistory PerMinuteHistory;
	};


	struct FDebugInfo
	{
		// per-subscriber debug info.
		TArray<FSubscriberDebugInfo> Subscribers;

		// platform-wide per-minute history of all bytes & ops
		FMinuteHistory TotalPerMinuteHistory;

		// Time spent in each quota state
		float ByteQuotaCautionSeconds  = 0.0f;
		float ByteQuotaExceededSeconds = 0.0f;
		float OpsQuotaCautionSeconds   = 0.0f;
		float OpsQuotaExceededSeconds  = 0.0f;
	};

	// Get a snapshot of the current debug information
	virtual void GetDebugInfo(FDebugInfo& OutInfo) const = 0;

#endif // !UE_BUILD_SHIPPING
};


UE_API const TCHAR* LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency);
UE_API const TCHAR* LexToString(EPlatformWriteQuota Quota);

#undef UE_API
