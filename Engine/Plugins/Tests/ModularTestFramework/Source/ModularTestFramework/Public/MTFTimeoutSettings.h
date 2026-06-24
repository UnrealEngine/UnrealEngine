// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MTFTimeoutSettings.generated.h"

UCLASS(config = Engine, defaultconfig, meta = (DisplayName = "Modular Test Framework Timeouts", MinimalAPI))
class UMTFTimeoutSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(config, EditAnywhere, Category = "Timeouts")
	double TestTotalSeconds = 600.0;

	UPROPERTY(config, EditAnywhere, Category = "Timeouts")
	double TickUntilDefaultSeconds = 10.0;

	UPROPERTY(config, EditAnywhere, Category = "Timeouts")
	double OpDispatchSeconds = 60.0;

	// Backend-init waits do not participate in deadline propagation; pre-test, no budget exists yet.
	UPROPERTY(config, EditAnywhere, Category = "Timeouts|BackendInit")
	double HandshakeSeconds = 30.0;

	// Read by FMTFE2EWarmPool::Tick to drop slots whose process is alive but never advertised on MessageBus
	// (firewall, wrong adapter, CRT crash before bus init). Sized for a heavy cooked dedicated-server cold
	// boot; -MTF.NoTimeouts bypasses via the AreTimeoutsSuppressed gate.
	UPROPERTY(config, EditAnywhere, Category = "Timeouts|BackendInit")
	double WorkerSilentSeconds = 240.0;

	UPROPERTY(config, EditAnywhere, Category = "Timeouts|BackendInit")
	double OverallCeilingSeconds = 450.0;

	// Cap on the InProcess pre-start phases (drain wait + RequestPlaySession -> PostPIEStarted).
	UPROPERTY(config, EditAnywhere, Category = "Timeouts|BackendInit")
	double InProcessStartupSeconds = 60.0;

	// Delay between "all workers resolved" and the first handshake send.
	UPROPERTY(config, EditAnywhere, Category = "Timeouts|BackendInit")
	double BusSettleSeconds = 2.0;

	// Multiplied into every per-stage cap. The off switch is -MTF.NoTimeouts (AreTimeoutsSuppressed); this stays finite.
	UPROPERTY(config, EditAnywhere, Category = "Timeouts")
	double Scale = 1.0;

	UMTFTimeoutSettings();

	static MODULARTESTFRAMEWORK_API const UMTFTimeoutSettings* Get();
};
