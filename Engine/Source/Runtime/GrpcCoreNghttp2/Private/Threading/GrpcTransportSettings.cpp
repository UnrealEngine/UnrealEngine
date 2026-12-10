// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Threading/GrpcTransportSettings.h"

#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Threading/GrpcTransportThread.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{
namespace
{
TOptional<bool> GPlatformHasSocketWaitOverride;
// One bit per (reason, mode) already logged.
std::atomic<uint32> GLoggedDecisions{0};

int32 GGrpcTransportThreadCVar = -1;
FAutoConsoleVariableRef CVarGrpcTransportThread(
	TEXT("Grpc.TransportThread"),
	GGrpcTransportThreadCVar,
	TEXT("gRPC nghttp2 transport threading. -1 = use the channel policy (default), 0 = force game-thread mode, ")
	TEXT("1 = force the dedicated transport thread. The command-line switch -GrpcTransportThread=<0|1> overrides this. ")
	TEXT("Read when a transport is created, so a change affects new channels only (rebuild the channel or restart)."),
	ECVF_Default);

// Polling loop only (no readiness wait): the interval while the loop has activity. Default: see FGrpcTransportThread.
float GPollIntervalMsCVar = FGrpcTransportThread::DefaultPollIntervalMs;
FAutoConsoleVariableRef CVarGrpcTransportThreadPollIntervalMs(
	TEXT("Grpc.TransportThread.PollIntervalMs"),
	GPollIntervalMsCVar,
	TEXT("gRPC nghttp2 transport thread polling loop: interval in ms while connections are active (1-50). Only used ")
	TEXT("where the thread has no socket readiness wait (or after the wake socket failed). Default 5 on a ")
	TEXT("platform without poll()/select(), else 1. The idle interval stays 50 ms. Read on every loop pass, so a change ")
	TEXT("applies at once."),
	ECVF_Default);
}

double ClampPollIntervalMs(double Ms)
{
	if (Ms != Ms) // NaN
	{
		return FGrpcTransportThread::DefaultPollIntervalMs;
	}
	return FMath::Clamp(Ms, FGrpcTransportThread::MinPollIntervalMs, FGrpcTransportThread::MaxPollIntervalMs);
}

double GetPollingActiveIntervalSeconds()
{
	return ClampPollIntervalMs(GPollIntervalMsCVar) * 0.001;
}

FTransportThreadDecision ResolveTransportThread(EGrpcThreadPolicy Policy, const TCHAR* CommandLine,
	bool bSupportsMultithreading, int32 ConsoleVariableValue, bool bPlatformHasSocketWait)
{
	FTransportThreadDecision Decision;
	if (!bSupportsMultithreading)
	{
		Decision.Reason = ETransportThreadReason::NoMultithreading;
		return Decision;
	}

	int32 ThreadSwitch = 0;
	if (CommandLine && FParse::Value(CommandLine, TEXT("GrpcTransportThread="), ThreadSwitch))
	{
		Decision.bUseTransportThread = ThreadSwitch != 0;
		Decision.Reason = ETransportThreadReason::CommandLine;
		return Decision;
	}

	if (ConsoleVariableValue >= 0) // 0 forces GameThread, 1 (or more) forces TransportThread; negative: policy
	{
		Decision.bUseTransportThread = ConsoleVariableValue > 0;
		Decision.Reason = ETransportThreadReason::ConsoleVariable;
		return Decision;
	}
	Decision.bUseTransportThread = Policy == EGrpcThreadPolicy::TransportThread;
	// Without a readiness wait the transport thread runs its polling loop: still TransportThread.
	Decision.Reason = (Decision.bUseTransportThread && !bPlatformHasSocketWait) ? ETransportThreadReason::PolicyPolling
		: ETransportThreadReason::Policy;
	return Decision;
}

bool ShouldUseTransportThread(EGrpcThreadPolicy Policy, const TCHAR* CommandLine, bool bSupportsMultithreading,
	int32 ConsoleVariableValue)
{
	return ResolveTransportThread(Policy, CommandLine, bSupportsMultithreading, ConsoleVariableValue, true).bUseTransportThread;
}

void SetPlatformHasSocketWaitOverrideForTesting(TOptional<bool> bOverride)
{
	GPlatformHasSocketWaitOverride = bOverride;
}

bool ShouldUseTransportThread(EGrpcThreadPolicy Policy)
{
	const FTransportThreadDecision Decision = ResolveTransportThread(Policy, FCommandLine::Get(),
		FPlatformProcess::SupportsMultithreading(), GGrpcTransportThreadCVar,
		GPlatformHasSocketWaitOverride.Get(FGrpcTransportThread::bPlatformHasSocketWait));

	const uint32 Bit = 1u << (uint32(Decision.Reason) * 2u + (Decision.bUseTransportThread ? 1u : 0u));
	if ((GLoggedDecisions.fetch_or(Bit) & Bit) == 0)
	{
		const TCHAR* Mode = Decision.bUseTransportThread ? TEXT("TransportThread") : TEXT("GameThread");
		const TCHAR* Why = TEXT("");
		switch (Decision.Reason)
		{
		case ETransportThreadReason::NoMultithreading: Why = TEXT("multithreading is not supported"); break;
		case ETransportThreadReason::CommandLine: Why = TEXT("forced by -GrpcTransportThread"); break;
		case ETransportThreadReason::ConsoleVariable: Why = TEXT("forced by the Grpc.TransportThread console variable"); break;
		case ETransportThreadReason::Policy: Why = TEXT("channel policy"); break;
		case ETransportThreadReason::PolicyPolling: Why = TEXT("channel policy"); break;
		}
		// Display where the transport thread polls (no socket readiness wait: a visible cost), Log otherwise.
		if (Decision.Reason == ETransportThreadReason::PolicyPolling)
		{
			UE_LOGF(LogGrpcNghttp2, Display, "gRPC nghttp2 transport mode: %ls (%ls); this platform has no socket readiness wait, so the transport thread uses the polling loop at %.0f ms while active (Grpc.TransportThread.PollIntervalMs)",
				Mode, Why, GetPollingActiveIntervalSeconds() * 1000.0);
		}
		else
		{
			UE_LOGF(LogGrpcNghttp2, Log, "gRPC nghttp2 transport mode: %ls (%ls)", Mode, Why);
		}
	}
	return Decision.bUseTransportThread;
}

namespace
{
FTransportModuleLoadOverride GModuleLoadOverride;
}

void SetTransportModuleLoadOverride(const FTransportModuleLoadOverride& Override)
{
	GModuleLoadOverride = Override;
}

void ResetTransportModuleLoadOverride()
{
	GModuleLoadOverride = FTransportModuleLoadOverride();
}

bool WouldFirstLoadTransportModulesOffGameThread(bool bNeedsSsl)
{
	const bool bOffGameThread = GModuleLoadOverride.bOffGameThread.Get(!IsInGameThread());
	if (!bOffGameThread)
	{
		return false;
	}
	// GetModule honors bIsReady (IsModuleLoaded does not) and is safe off the game thread.
	FModuleManager& ModuleManager = FModuleManager::Get();
	const bool bSocketsLoaded = GModuleLoadOverride.bSocketsLoaded.Get(ModuleManager.GetModule(TEXT("Sockets")) != nullptr);
	if (!bSocketsLoaded)
	{
		return true;
	}
	if (bNeedsSsl)
	{
#if WITH_SSL
		const bool bSslLoadedReal = ModuleManager.GetModule(TEXT("SSL")) != nullptr;
#else
		const bool bSslLoadedReal = true; // no SSL module in this build: nothing to first-load
#endif
		if (!GModuleLoadOverride.bSslLoaded.Get(bSslLoadedReal))
		{
			return true;
		}
	}
	return false;
}
}
