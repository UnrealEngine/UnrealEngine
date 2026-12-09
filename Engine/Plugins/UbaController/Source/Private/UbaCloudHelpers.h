// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "UbaHost.h"
#include <atomic>

/**
 * UE 5.9: UBA Cloud helpers for the editor's and cooker's shader compiles. When a `Uba.Provider.Cloud*` provider
 * is configured in [UbaController] Providers (or -UBACloudProvider= is on the command line), UbaController starts
 * `RunUBT.bat -Mode=UbaCloudHelpers` with pipes, so the cloud provisioning code exists once, in UBT. This side owns the
 * session key (sent as the first stdin line, never on a command line), reports the remote demand (`target <cores>`), and
 * calls NetworkServer_AddClient for each `helper <ip> <port>` line; destroying it sends `quit`, and UBT terminates every
 * helper. Inert unless a cloud provider is configured.
 * R5 (2026-10-31): the pipe is pumped by a thread of its own (the job loop sleeps up to MaxTimeWithoutTasks, 100 s, so
 * announcements and retries stalled, helpers hit their -listenTimeout and UBT's stdout pipe could fill), and the end of a
 * session no longer blocks the job thread for up to 120 s: `quit` is sent and the wait for UBT's teardown runs on a
 * background thread.
 */
class FUbaCloudHelpers
{
public:
	/** True when the configuration asks for UBA Cloud helpers. */
	static bool IsConfigured();

	explicit FUbaCloudHelpers(uba::NetworkServer* InServer);
	~FUbaCloudHelpers();

	/** Report the remote demand (the pump thread sends it and adds announced helpers); call from the job processor's loop. */
	void Tick(int32 InTargetCores);

	/** Helpers added so far. */
	int32 GetHelperCount() const { return HelpersAdded.load(); }

private:
	void Start();
	void Pump();
	void Send(const FString& Line);
	void ReadLines();
	bool TryAdd(const FString& Ip, int32 Port);
	void RetryPending();

	struct FPendingHelper
	{
		FString Ip;
		int32 Port = 0;
		int32 Attempts = 0;
		double NextTry = 0.0;
	};
	TArray<FPendingHelper> PendingHelpers; // announced before their agent listened (a fresh VM boots for a while)
	TSet<FString> Announced; // R5: "ip:port" seen once; UBT repeats `helper` lines until it reads `added`

	uba::NetworkServer* Server = nullptr;
	FProcHandle Process;
	void* StdinRead = nullptr;
	void* StdinWrite = nullptr;
	void* StdoutRead = nullptr;
	void* StdoutWrite = nullptr;
	FString Crypto;
	FString Pending;
	int32 LastTarget = -1;
	std::atomic<int32> TargetCores{ -1 };
	std::atomic<int32> HelpersAdded{ 0 };
	std::atomic<bool> bStopPump{ false };
	FThread PumpThread;
	bool bFailed = false;
};
